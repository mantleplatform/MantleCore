// Copyright Joshua Eger. All Rights Reserved.
//
// Maintainer commands for placing a nail set by hand (in Blender) on the body it is authored on:
//
// Mantle.Dev.NailsExport <Nails> <Body> <File.json>
//   Writes the nails (LOD 0 of the skeletal mesh, already on the body's skeleton and pose: a ConvertCosmetic refit) piece by
//   piece (FMantleNailSeating::FindIslands over its mesh description: each piece's vertices, triangles and strongest bone),
//   the body's reference LOD (positions, triangles, one UV per triangle corner) and the component-space position of every
//   finger bone of the body, all in Unreal's component space (cm). Nails "none" writes the body alone; a 4th argument picks the
//   body's LOD instead of its reference LOD (a detailed LOD, to see the nail beds by).
//
// Mantle.Dev.NailsApply <Nails> <Moves.json> <AssetName>
//   Moves.json: {"pieces": {"<index>": [16 numbers, a row-major 4x4 matrix taking a point p (row vector, Unreal convention:
//   p' = p * M) to its new place]}}. Writes a NEW skeletal mesh <AssetName> next to Nails (FMantleAvatarRepose::WriteWithPose, the
//   same reference pose): every LOD's pieces moved by their matrix (pieces are found the same way on every LOD; LOD 0's indices),
//   normals and tangents turned with them. Rigid moves and uniform scales only, so each nail keeps its shape, UVs and texture.
//   Optional "points": {"<index>": [x, y, z, ...]} (cm, the export's vertex order): LOD 0's piece takes these places one by one (a
//   nail bent lightly to the skin); its matrix still turns the normals.
//   Pieces not named stay. Nothing is saved; the editor's save writes it (or a script's).
#include "MantleAvatarReposeFixer.h"
#include "MantleCosmeticExport.h"
#include "MantleAvatarContract.h"
#include "MantleNailSeating.h"

#include "AnimationRuntime.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SkeletalMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogMantleNailEdit, Log, All);

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleDevNailEditPrivate
{
	/** A description's vertices in iteration order, its triangles over them, and each piece's vertices. */
	struct FPieces
	{
		TArray<FVertexID> Vertices;
		TArray<uint32> Indices;
		TArray<int32> PieceOf;
		int32 NumPieces = 0;
	};

	FPieces FindPieces(const FMeshDescription& Mesh)
	{
		FPieces Out;
		TMap<int32, int32> IndexOf;
		for (const FVertexID Vertex : Mesh.Vertices().GetElementIDs())
		{
			IndexOf.Add(Vertex.GetValue(), Out.Vertices.Num());
			Out.Vertices.Add(Vertex);
		}
		for (const FTriangleID Triangle : Mesh.Triangles().GetElementIDs())
		{
			for (const FVertexInstanceID Instance : Mesh.GetTriangleVertexInstances(Triangle))
			{
				Out.Indices.Add(static_cast<uint32>(IndexOf.FindChecked(Mesh.GetVertexInstanceVertex(Instance).GetValue())));
			}
		}
		Out.NumPieces = FMantleNailSeating::FindIslands(Out.Indices, Out.Vertices.Num(), Out.PieceOf);
		return Out;
	}

	TArray<TSharedPtr<FJsonValue>> Numbers(const FVector3f& V)
	{
		return { MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z) };
	}

	void Export(const TArray<FString>& Args)
	{
		if (Args.Num() < 3)
		{
			UE_LOG(LogMantleNailEdit, Error, TEXT("Usage: Mantle.Dev.NailsExport <Nails|none> <Body> <File.json> [body LOD]"));
			return;
		}
		USkeletalMesh* Nails = LoadObject<USkeletalMesh>(nullptr, *Args[0]);
		USkeletalMesh* Body = LoadObject<USkeletalMesh>(nullptr, *Args[1]);
		FString Error;
		const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
		// A 4th argument picks the body's LOD (a detailed LOD to see the nail beds by); otherwise its reference LOD.
		const int32 BodyLOD = Args.IsValidIndex(3) ? FCString::Atoi(*Args[3])
			: (Body && Contract ? FMantleCosmeticExport::FindReferenceLOD(Body, *Contract) : INDEX_NONE);
		const bool bNails = !Args[0].Equals(TEXT("none"), ESearchCase::IgnoreCase);
		const FMeshDescription* NailMesh = Nails && Nails->HasMeshDescription(0) ? Nails->GetMeshDescription(0) : nullptr;
		const FMeshDescription* BodyMesh = Body && BodyLOD != INDEX_NONE && Body->HasMeshDescription(BodyLOD) ? Body->GetMeshDescription(BodyLOD) : nullptr;
		if ((bNails && !NailMesh) || !BodyMesh)
		{
			UE_LOG(LogMantleNailEdit, Error, TEXT("MANTLE_NAILEDIT export: the nails or the body (reference LOD %d) have no mesh description"), BodyLOD);
			return;
		}
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();

		// The nails, piece by piece, with each piece's strongest bone.
		if (bNails)
		{
			FSkeletalMeshConstAttributes Attributes(*NailMesh);
			const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
			const FSkinWeightsVertexAttributesConstRef Weights = Attributes.GetVertexSkinWeights();
			const FReferenceSkeleton& Reference = Nails->GetRefSkeleton();
			TArray<FName> BoneNames;
			if (Attributes.HasBoneNameAttribute() && Attributes.GetNumBones() > 0)
			{
				const FSkeletalMeshAttributes::FBoneNameAttributesConstRef Names = Attributes.GetBoneNames();
				for (const FBoneID Bone : Attributes.Bones().GetElementIDs())
				{
					BoneNames.SetNum(FMath::Max(BoneNames.Num(), Bone.GetValue() + 1));
					BoneNames[Bone.GetValue()] = Names.Get(Bone);
				}
			}
			const FPieces Pieces = FindPieces(*NailMesh);
			TArray<TArray<int32>> Members;
			Members.SetNum(Pieces.NumPieces);
			TArray<TMap<FName, float>> Votes;
			Votes.SetNum(Pieces.NumPieces);
			for (int32 Index = 0; Index < Pieces.Vertices.Num(); ++Index)
			{
				const int32 Piece = Pieces.PieceOf[Index];
				if (Piece == INDEX_NONE)
				{
					continue;
				}
				Members[Piece].Add(Index);
				for (const UE::AnimationCore::FBoneWeight Influence : Weights.Get(Pieces.Vertices[Index]))
				{
					const int32 Bone = Influence.GetBoneIndex();
					const FName Name = BoneNames.IsValidIndex(Bone) ? BoneNames[Bone] : (Bone < Reference.GetRawBoneNum() ? Reference.GetBoneName(Bone) : NAME_None);
					Votes[Piece].FindOrAdd(Name) += Influence.GetWeight();
				}
			}
			TArray<TSharedPtr<FJsonValue>> PieceValues;
			for (int32 Piece = 0; Piece < Pieces.NumPieces; ++Piece)
			{
				TMap<int32, int32> LocalOf;
				TArray<TSharedPtr<FJsonValue>> Points;
				for (const int32 Index : Members[Piece])
				{
					LocalOf.Add(Index, LocalOf.Num());
					Points.Append(Numbers(Positions.Get(Pieces.Vertices[Index])));
				}
				TArray<TSharedPtr<FJsonValue>> Faces;
				for (int32 Corner = 0; Corner + 2 < Pieces.Indices.Num(); Corner += 3)
				{
					if (Pieces.PieceOf[Pieces.Indices[Corner]] == Piece)
					{
						for (int32 K = 0; K < 3; ++K)
						{
							Faces.Add(MakeShared<FJsonValueNumber>(LocalOf.FindChecked(static_cast<int32>(Pieces.Indices[Corner + K]))));
						}
					}
				}
				FName Strongest = NAME_None;
				float Most = 0.0f;
				for (const TPair<FName, float>& Pair : Votes[Piece])
				{
					if (Pair.Value > Most)
					{
						Most = Pair.Value;
						Strongest = Pair.Key;
					}
				}
				TSharedRef<FJsonObject> Value = MakeShared<FJsonObject>();
				Value->SetNumberField(TEXT("index"), Piece);
				Value->SetStringField(TEXT("bone"), Strongest.ToString());
				Value->SetArrayField(TEXT("points"), Points);
				Value->SetArrayField(TEXT("faces"), Faces);
				PieceValues.Add(MakeShared<FJsonValueObject>(Value));
			}
			Root->SetArrayField(TEXT("pieces"), PieceValues);
			UE_LOG(LogMantleNailEdit, Display, TEXT("MANTLE_NAILEDIT export %s: %d pieces"), *Nails->GetName(), Pieces.NumPieces);
		}

		// The body's reference LOD: positions, triangles and their corners' UVs.
		{
			FSkeletalMeshConstAttributes Attributes(*BodyMesh);
			const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
			const TVertexInstanceAttributesConstRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
			TMap<int32, int32> IndexOf;
			TArray<TSharedPtr<FJsonValue>> Points;
			for (const FVertexID Vertex : BodyMesh->Vertices().GetElementIDs())
			{
				IndexOf.Add(Vertex.GetValue(), IndexOf.Num());
				Points.Append(Numbers(Positions.Get(Vertex)));
			}
			TArray<TSharedPtr<FJsonValue>> Faces;
			TArray<TSharedPtr<FJsonValue>> CornerUVs;
			for (const FTriangleID Triangle : BodyMesh->Triangles().GetElementIDs())
			{
				for (const FVertexInstanceID Instance : BodyMesh->GetTriangleVertexInstances(Triangle))
				{
					Faces.Add(MakeShared<FJsonValueNumber>(IndexOf.FindChecked(BodyMesh->GetVertexInstanceVertex(Instance).GetValue())));
					const FVector2f UV = UVs.IsValid() ? UVs.Get(Instance, 0) : FVector2f::ZeroVector;
					CornerUVs.Add(MakeShared<FJsonValueNumber>(UV.X));
					CornerUVs.Add(MakeShared<FJsonValueNumber>(UV.Y));
				}
			}
			TSharedRef<FJsonObject> Value = MakeShared<FJsonObject>();
			Value->SetStringField(TEXT("name"), Body->GetName());
			Value->SetArrayField(TEXT("points"), Points);
			Value->SetArrayField(TEXT("faces"), Faces);
			Value->SetArrayField(TEXT("uvs"), CornerUVs);
			// The finger bones' joints (component space, reference pose).
			TSharedRef<FJsonObject> Joints = MakeShared<FJsonObject>();
			const FReferenceSkeleton& Reference = Body->GetRefSkeleton();
			for (int32 Bone = 0; Bone < Reference.GetRawBoneNum(); ++Bone)
			{
				const FString Name = Reference.GetBoneName(Bone).ToString();
				if (Name.StartsWith(TEXT("thumb_")) || Name.StartsWith(TEXT("index_")) || Name.StartsWith(TEXT("middle_")) || Name.StartsWith(TEXT("ring_"))
					|| Name.StartsWith(TEXT("pinky_")) || Name.StartsWith(TEXT("hand_")))
				{
					Joints->SetArrayField(Name, Numbers(FVector3f(FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference, Bone).GetLocation())));
				}
			}
			Value->SetObjectField(TEXT("joints"), Joints);
			Root->SetObjectField(TEXT("body"), Value);
		}

		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		FJsonSerializer::Serialize(Root, Writer);
		FFileHelper::SaveStringToFile(Text, *Args[2]);
		UE_LOG(LogMantleNailEdit, Display, TEXT("MANTLE_NAILEDIT export done %s"), *Args[2]);
	}

	void Apply(const TArray<FString>& Args)
	{
		if (Args.Num() < 3)
		{
			UE_LOG(LogMantleNailEdit, Error, TEXT("Usage: Mantle.Dev.NailsApply <Nails> <Moves.json> <AssetName>"));
			return;
		}
		USkeletalMesh* Nails = LoadObject<USkeletalMesh>(nullptr, *Args[0]);
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!Nails || !FFileHelper::LoadFileToString(Text, *Args[1]) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			UE_LOG(LogMantleNailEdit, Error, TEXT("MANTLE_NAILEDIT apply: the nails or %s did not load"), *Args[1]);
			return;
		}
		const TSharedPtr<FJsonObject>* PiecesObject = nullptr;
		TMap<int32, FMatrix44f> Moves;
		if (Root->TryGetObjectField(TEXT("pieces"), PiecesObject))
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*PiecesObject)->Values)
			{
				const TArray<TSharedPtr<FJsonValue>>& Values = Pair.Value->AsArray();
				if (Values.Num() != 16)
				{
					continue;
				}
				FMatrix44f M;
				for (int32 Index = 0; Index < 16; ++Index)
				{
					M.M[Index / 4][Index % 4] = static_cast<float>(Values[Index]->AsNumber());
				}
				Moves.Add(FCString::Atoi(*Pair.Key), M);
			}
		}
		// Optional: each piece's points placed one by one (a nail bent to the skin), in the export's order, cm; its matrix then only turns the normals.
		TMap<int32, TArray<FVector3f>> Points;
		const TSharedPtr<FJsonObject>* PointsObject = nullptr;
		if (Root->TryGetObjectField(TEXT("points"), PointsObject))
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*PointsObject)->Values)
			{
				const TArray<TSharedPtr<FJsonValue>>& Values = Pair.Value->AsArray();
				TArray<FVector3f>& Out = Points.Add(FCString::Atoi(*Pair.Key));
				for (int32 Index = 0; Index + 2 < Values.Num(); Index += 3)
				{
					Out.Add(FVector3f(static_cast<float>(Values[Index]->AsNumber()), static_cast<float>(Values[Index + 1]->AsNumber()),
						static_cast<float>(Values[Index + 2]->AsNumber())));
				}
			}
		}
		TArray<FName> Names;
		TArray<int32> Parents;
		TArray<FTransform> Local;
		FMantleAvatarRepose::ReadMesh(*Nails, Names, Parents, Local);
		FString Error;
		int32 Moved = 0;
		USkeletalMesh* Made = FMantleAvatarRepose::WriteWithPose(Nails, Local, FPackageName::GetLongPackagePath(Nails->GetOutermost()->GetName()), Args[2],
			[&Moves, &Points, &Moved](const int32 LOD, FMeshDescription& Description, FString& OutLODError)
			{
				const FPieces Pieces = FindPieces(Description);
				// Each vertex's place in its piece's list, in the export's order (the piece's vertices in description order).
				TArray<int32> Rank;
				Rank.Init(INDEX_NONE, Pieces.Vertices.Num());
				TArray<int32> Count;
				Count.Init(0, Pieces.NumPieces);
				for (int32 Index = 0; Index < Pieces.Vertices.Num(); ++Index)
				{
					if (Pieces.PieceOf[Index] != INDEX_NONE)
					{
						Rank[Index] = Count[Pieces.PieceOf[Index]]++;
					}
				}
				FSkeletalMeshAttributes Attributes(Description);
				TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
				TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
				TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
				for (int32 Index = 0; Index < Pieces.Vertices.Num(); ++Index)
				{
					const FMatrix44f* M = Pieces.PieceOf[Index] == INDEX_NONE ? nullptr : Moves.Find(Pieces.PieceOf[Index]);
					if (!M)
					{
						continue;
					}
					const FVertexID Vertex = Pieces.Vertices[Index];
					const TArray<FVector3f>* Placed = LOD == 0 ? Points.Find(Pieces.PieceOf[Index]) : nullptr;
					if (Placed && Placed->Num() != Count[Pieces.PieceOf[Index]])
					{
						OutLODError = FString::Printf(TEXT("piece %d has %d vertices and %d placed points"), Pieces.PieceOf[Index], Count[Pieces.PieceOf[Index]], Placed->Num());
						return false;
					}
					Positions.Set(Vertex, Placed ? (*Placed)[Rank[Index]] : FVector3f(M->TransformPosition(Positions.Get(Vertex))));
					for (const FVertexInstanceID Instance : Description.GetVertexVertexInstanceIDs(Vertex))
					{
						if (Normals.IsValid())
						{
							Normals.Set(Instance, M->TransformVector(Normals.Get(Instance)).GetSafeNormal());
						}
						if (Tangents.IsValid())
						{
							Tangents.Set(Instance, M->TransformVector(Tangents.Get(Instance)).GetSafeNormal());
						}
					}
					Moved += LOD == 0 ? 1 : 0;
				}
				return true;
			}, Error);
		if (!Made)
		{
			UE_LOG(LogMantleNailEdit, Error, TEXT("MANTLE_NAILEDIT apply failed: %s"), *Error);
			return;
		}
		UPackage* Package = Made->GetOutermost();
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		const bool bSaved = UPackage::SavePackage(Package, Made, *File, SaveArgs);
		UE_LOG(LogMantleNailEdit, Display, TEXT("MANTLE_NAILEDIT apply %s -> %s: %d pieces moved, %d LOD 0 vertices, saved=%d"), *Nails->GetName(), *Made->GetPathName(),
			Moves.Num(), Moved, bSaved ? 1 : 0);
	}

	FAutoConsoleCommand GMantleDevNailsExportCommand(
		TEXT("Mantle.Dev.NailsExport"),
		TEXT("Mantle.Dev.NailsExport <Nails> <Body> <File.json> -- writes the nails piece by piece and the body's reference LOD (with UVs and finger joints) for placing nails by hand."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Export));

	FAutoConsoleCommand GMantleDevNailsApplyCommand(
		TEXT("Mantle.Dev.NailsApply"),
		TEXT("Mantle.Dev.NailsApply <Nails> <Moves.json> <AssetName> -- a new skeletal mesh beside Nails with each listed piece moved by its matrix (shape, UVs and texture kept), saved."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Apply));
}
