// Copyright Joshua Eger. All Rights Reserved.
//
// Maintainer command: Mantle.Dev.NailFit <Nails> <AuthoringBody> <Directory> [avatar item id...] [quit]
// Measures and pictures nails as uploaded (on AuthoringBody) and on catalog avatars as the client fits them. Each avatar is
// resolved and downloaded through the fit preview (FMantleCosmeticPreviewSession::RequestAvatar: the creator's sign-in, the asset
// store) and the nails are fitted the client's way (FMantleCatalogGarmentFit::ComputeField and Fit). For each nail: where it sits
// along its finger, measured from the fingertip (MeasureFingertip on the skin bound to the nail's bone): how
// far its base is behind the tip and how far its free edge reaches past it, and its lowest gap to the skin. Logged as
// MANTLE_NAILFIT lines and written to <Directory>/nailfit.json. Pictures go through the catalog capture (FMantleCosmeticThumbnail,
// NailsSubject's framing, 30 settle frames): <Nails>_thumbnail.png (the item's catalog thumbnail), authored_<view>.png and
// <avatar>_<view>.png. Saves and uploads nothing. With quit, the editor exits when done.
#include "MantleAvatarContract.h"
#include "MantleCatalogGarmentFit.h"
#include "MantleCosmeticExport.h"
#include "MantleCosmeticItem.h"
#include "MantleCosmeticPreview.h"
#include "MantleCosmeticThumbnail.h"
#include "MantleGarmentFitter.h"
#include "MantleNailSeating.h"
#include "MantlePng.h"
#include "MantleRuntimeSkeletalMeshBuilder.h"
#include "MantleSkinnedMesh.h"
#include "MantleAssetStore.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogMantleNailFit, Log, All);

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleDevNailFitPrivate
{
	/** A fingertip: the end of the finger on its axis, the axis (parent joint to distal joint) and the finger's thickness there. */
	struct FFingertip
	{
		FVector3f Tip = FVector3f::ZeroVector;
		FVector3f Axis = FVector3f::ForwardVector;
		float RadiusCm = 0.0f;
	};

	/** Thumb, index, middle, ring and pinky _03 (either side): the bones fingertips are measured on. */
	bool IsDistalFingerBone(const FName& Bone)
	{
		const FString Name = Bone.ToString();
		return (Name.EndsWith(TEXT("_03_l")) || Name.EndsWith(TEXT("_03_r")))
			&& (Name.StartsWith(TEXT("thumb_")) || Name.StartsWith(TEXT("index_")) || Name.StartsWith(TEXT("middle_"))
				|| Name.StartsWith(TEXT("ring_")) || Name.StartsWith(TEXT("pinky_")));
	}

	/** The fingertip of Skin (bound mainly to a distal finger bone at Joint, its parent at ParentJoint); false for under 8 vertices. */
	bool MeasureFingertip(TConstArrayView<FVector3f> Skin, const FVector3f& Joint, const FVector3f& ParentJoint, FFingertip& Out)
	{
		const FVector3f Axis = (Joint - ParentJoint).GetSafeNormal();
		if (Skin.Num() < 8 || Axis.IsNearlyZero())
		{
			return false;
		}
		float Farthest = -TNumericLimits<float>::Max();
		TArray<float> Radii;
		for (const FVector3f& P : Skin)
		{
			const float Along = FVector3f::DotProduct(P - Joint, Axis);
			Farthest = FMath::Max(Farthest, Along);
			Radii.Add((P - Joint - Along * Axis).Size());
		}
		Radii.Sort();
		Out.Axis = Axis;
		Out.Tip = Joint + Axis * Farthest;
		Out.RadiusCm = Radii[Radii.Num() / 2];
		return true;
	}

	/** Each bone's component-space reference transform. */
	TArray<FTransform> ComponentPose(const FMantleSkinnedMesh& Mesh)
	{
		TArray<FTransform> Out;
		Out.SetNum(Mesh.Bones.Num());
		for (int32 Bone = 0; Bone < Mesh.Bones.Num(); ++Bone)
		{
			const FTransform Local = Mesh.ReferencePose.IsValidIndex(Bone) ? Mesh.ReferencePose[Bone] : FTransform::Identity;
			const int32 Parent = Mesh.Bones[Bone].ParentIndex;
			Out[Bone] = Parent == INDEX_NONE ? Local : Local * Out[Parent];
		}
		return Out;
	}

	/** A vertex's strongest bone (an index into the mesh's bone table). */
	int32 StrongestBone(const FMantleSkinnedMeshLOD& LOD, const int32 Vertex)
	{
		int32 Best = INDEX_NONE;
		uint8 BestWeight = 0;
		for (int32 Slot = 0; Slot < LOD.NumInfluences; ++Slot)
		{
			const int32 Index = Vertex * LOD.NumInfluences + Slot;
			if (LOD.InfluenceWeights.IsValidIndex(Index) && LOD.InfluenceWeights[Index] > BestWeight)
			{
				BestWeight = LOD.InfluenceWeights[Index];
				Best = LOD.InfluenceBones[Index];
			}
		}
		return Best;
	}

	/** The fingertips of a body's LOD0 by distal bone name, in its reference pose. */
	TMap<FName, FFingertip> FingertipsOf(const FMantleSkinnedMesh& Body)
	{
		TMap<FName, FFingertip> Out;
		if (Body.LODs.Num() == 0 || Body.ReferencePose.Num() != Body.Bones.Num())
		{
			return Out;
		}
		const TArray<FTransform> Pose = ComponentPose(Body);
		const FMantleSkinnedMeshLOD& LOD = Body.LODs[0];
		TMap<int32, TArray<FVector3f>> SkinOf;
		for (int32 Vertex = 0; Vertex < LOD.NumVertices(); ++Vertex)
		{
			const int32 Bone = StrongestBone(LOD, Vertex);
			if (Body.Bones.IsValidIndex(Bone) && IsDistalFingerBone(Body.Bones[Bone].Name))
			{
				SkinOf.FindOrAdd(Bone).Add(LOD.Positions[Vertex]);
			}
		}
		for (const TPair<int32, TArray<FVector3f>>& Pair : SkinOf)
		{
			const int32 Parent = Body.Bones[Pair.Key].ParentIndex;
			FFingertip Tip;
			if (Parent != INDEX_NONE && MeasureFingertip(Pair.Value, FVector3f(Pose[Pair.Key].GetLocation()), FVector3f(Pose[Parent].GetLocation()), Tip))
			{
				Out.Add(Body.Bones[Pair.Key].Name, Tip);
			}
		}
		return Out;
	}

	/**
	 * Per nail (an island of the nails' LOD0, by its strongest bone): its base behind the fingertip and its reach past it (cm,
	 * along the finger), and its lowest gap to the skin (nearest skin vertex, along that vertex's normal).
	 */
	TSharedRef<FJsonObject> Measure(const TCHAR* Label, const FMantleSkinnedMesh& Nails, const FMantleSkinnedMesh& Body)
	{
		const TMap<FName, FFingertip> Tips = FingertipsOf(Body);
		const FMantleSkinnedMeshLOD& LOD = Nails.LODs[0];
		const FMantleSkinnedMeshLOD& Skin = Body.LODs[0];
		TArray<int32> Island;
		const int32 NumIslands = FMantleNailSeating::FindIslands(LOD.Indices, LOD.NumVertices(), Island);
		TArray<TMap<int32, int32>> Votes;
		Votes.SetNum(NumIslands);
		for (int32 Vertex = 0; Vertex < LOD.NumVertices(); ++Vertex)
		{
			if (Island[Vertex] != INDEX_NONE)
			{
				Votes[Island[Vertex]].FindOrAdd(StrongestBone(LOD, Vertex))++;
			}
		}
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (int32 Index = 0; Index < NumIslands; ++Index)
		{
			int32 Bone = INDEX_NONE;
			int32 Count = 0;
			for (const TPair<int32, int32>& Pair : Votes[Index])
			{
				if (Pair.Value > Count)
				{
					Count = Pair.Value;
					Bone = Pair.Key;
				}
			}
			const FName Name = Nails.Bones.IsValidIndex(Bone) ? Nails.Bones[Bone].Name : NAME_None;
			const FFingertip* Tip = Tips.Find(Name);
			if (!Tip)
			{
				continue;
			}
			float Behind = 0.0f;
			float Reach = -TNumericLimits<float>::Max();
			float Gap = TNumericLimits<float>::Max();
			for (int32 Vertex = 0; Vertex < LOD.NumVertices(); ++Vertex)
			{
				if (Island[Vertex] != Index)
				{
					continue;
				}
				const FVector3f P = LOD.Positions[Vertex];
				const float Along = FVector3f::DotProduct(P - Tip->Tip, Tip->Axis);
				Behind = FMath::Max(Behind, -Along);
				Reach = FMath::Max(Reach, Along);
				int32 Nearest = 0;
				float NearestSquared = TNumericLimits<float>::Max();
				for (int32 S = 0; S < Skin.NumVertices(); ++S)
				{
					const float D = FVector3f::DistSquared(P, Skin.Positions[S]);
					if (D < NearestSquared)
					{
						NearestSquared = D;
						Nearest = S;
					}
				}
				Gap = FMath::Min(Gap, FVector3f::DotProduct(P - Skin.Positions[Nearest], Skin.Normals[Nearest].GetSafeNormal()));
			}
			UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT %s %s: base %.2f cm behind the tip, reaches %.2f cm past it, lowest gap %.3f cm, finger %.2f cm thick"),
				Label, *Name.ToString(), Behind, Reach, Gap, Tip->RadiusCm * 2.0f);
			TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("bone"), Name.ToString());
			Row->SetNumberField(TEXT("baseBehindTipCm"), Behind);
			Row->SetNumberField(TEXT("reachPastTipCm"), Reach);
			Row->SetNumberField(TEXT("lowestGapCm"), Gap);
			Row->SetNumberField(TEXT("fingerThicknessCm"), Tip->RadiusCm * 2.0f);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetArrayField(TEXT("nails"), Rows);
		return Out;
	}

	bool SaveShot(const FMantleThumbnailSubject& Shot, const int32 Size, const FString& File)
	{
		TArray<FColor> Pixels;
		FString Error;
		if (!FMantleCosmeticThumbnail::Capture(Shot, Size, Pixels, Error) || !FFileHelper::SaveArrayToFile(FMantlePng::EncodeRGBA8(Size, Size, Pixels), *File))
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT picture %s failed: %s"), *File, *Error);
			return false;
		}
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT picture %s"), *File);
		return true;
	}

	/** Close-ups of the nails on a body: the catalog framing, then turned to each side, from above and from below. */
	void SaveViews(USkeletalMesh* Nails, USkeletalMesh* Body, const FString& Prefix)
	{
		const FMantleThumbnailSubject Base = FMantleCosmeticThumbnail::NailsSubject(Nails, Body);
		const TPair<const TCHAR*, FRotator> Turns[] = {
			{ TEXT("catalog"), FRotator::ZeroRotator },
			{ TEXT("left"), FRotator(0.0, -40.0, 0.0) },
			{ TEXT("right"), FRotator(0.0, 40.0, 0.0) },
			{ TEXT("above"), FRotator(-35.0, 0.0, 0.0) },
			{ TEXT("below"), FRotator(30.0, 0.0, 0.0) },
		};
		for (const TPair<const TCHAR*, FRotator>& Turn : Turns)
		{
			FMantleThumbnailSubject Shot = Base;
			Shot.View = FRotator(FMath::Clamp(Base.View.Pitch + Turn.Value.Pitch, -85.0, 85.0), Base.View.Yaw + Turn.Value.Yaw, 0.0);
			Shot.SettleFrames = 30;
			SaveShot(Shot, 1024, FString::Printf(TEXT("%s_%s.png"), *Prefix, Turn.Key));
		}
		// At game distance: the hand small in the picture, so the meshes draw their lower detail levels, as a player sees them across a room.
		FMantleThumbnailSubject Far = Base;
		Far.Frame = FBox::BuildAABB(Base.Frame.GetCenter(), Base.Frame.GetExtent() * 10.0);
		Far.SettleFrames = 30;
		SaveShot(Far, 1024, FString::Printf(TEXT("%s_far.png"), *Prefix));
	}

	/** One run: the inputs, the session and the avatars still to do. Lives until the ticker returns false. */
	struct FRun
	{
		TStrongObjectPtr<USkeletalMesh> Nails;
		TStrongObjectPtr<USkeletalMesh> Body;
		FString Directory;
		TArray<FString> Avatars;
		int32 Next = 0;
		bool bQuit = false;
		bool bWaiting = false;
		double Started = 0.0;
		FMantlePreviewGarment Garment;
		TSharedPtr<FMantleBodyShape> Shape;
		TSharedPtr<FMantleCosmeticPreviewSession> Session;
		TSharedRef<FJsonObject> Report = MakeShared<FJsonObject>();
		TArray<TStrongObjectPtr<USkeletalMesh>> KeepAlive;
	};

	void Finish(FRun& Run)
	{
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		FJsonSerializer::Serialize(Run.Report, Writer);
		FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Run.Directory, TEXT("nailfit.json")));
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT done"));
		if (Run.bQuit)
		{
			FPlatformMisc::RequestExit(false, TEXT("Mantle.Dev.NailFit"));
		}
	}

	/** The avatar Run.Session shows is ready: fit the client's way, measure, picture. */
	void FitOnAvatar(FRun& Run, const FString& AvatarId, USkeletalMesh* WearerMesh)
	{
		FMantleSkinnedMesh Wearer;
		FString Error;
		if (!FMantleSkinnedMesh::ExtractFromSkeletalMesh(WearerMesh, Wearer, &Error) || Wearer.LODs.Num() == 0
			|| Wearer.LODs[0].NumVertices() != Run.Shape->Positions.Num())
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: the wearer cannot be read at the reference topology (%s)"), *AvatarId, *Error);
			return;
		}
		const TSharedPtr<const FMantleWarpField> Field = FMantleCatalogGarmentFit::ComputeField(*Run.Shape, Wearer, Error);
		FMantleSkinnedMesh Fitted;
		if (!Field.IsValid() || !FMantleCatalogGarmentFit::Fit(*Run.Garment.Garment, *Field, Wearer, nullptr, Fitted, &Error))
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: the fit failed: %s"), *AvatarId, *Error);
			return;
		}
		Run.Report->SetObjectField(AvatarId, Measure(*AvatarId, Fitted, Wearer));

		FMantleSkinnedMeshBuildParams Params;
		Params.Skeleton = WearerMesh->GetSkeleton();
		Params.ReferencePose = &WearerMesh->GetRefSkeleton();
		Params.bAllowMissingHelperBones = true;
		Params.Materials = Run.Garment.Materials;
		USkeletalMesh* Built = FMantleRuntimeSkeletalMeshBuilder::Build(Fitted, Params, &Error);
		if (!Built)
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: building the fit failed: %s"), *AvatarId, *Error);
			return;
		}
		Run.KeepAlive.Emplace(Built);
		SaveViews(Built, WearerMesh, FPaths::Combine(Run.Directory, AvatarId));
	}

	bool Tick(const TSharedRef<FRun>& Run)
	{
		Run->Session->Pump();
		if (Run->bWaiting)
		{
			const FMantlePreviewView& View = Run->Session->GetView();
			const FString& Id = Run->Avatars[Run->Next];
			if (View.State == EMantlePreviewState::Ready && View.Body)
			{
				FitOnAvatar(*Run, Id, View.Body);
			}
			else if (View.State != EMantlePreviewState::Failed && FPlatformTime::Seconds() - Run->Started < 300.0)
			{
				return true;
			}
			else
			{
				UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: the avatar did not load: %s"), *Id, *View.Status);
			}
			Run->bWaiting = false;
			++Run->Next;
		}
		if (Run->Next >= Run->Avatars.Num())
		{
			Finish(*Run);
			return false;
		}
		Run->Session->RequestAvatar(FMantlePreviewTarget::Catalog(Run->Avatars[Run->Next]));
		Run->bWaiting = true;
		Run->Started = FPlatformTime::Seconds();
		return true;
	}

	void Start(const TArray<FString>& Args)
	{
		TArray<FString> Rest;
		bool bQuit = false;
		for (const FString& Arg : Args)
		{
			if (Arg.Equals(TEXT("quit"), ESearchCase::IgnoreCase))
			{
				bQuit = true;
			}
			else
			{
				Rest.Add(Arg);
			}
		}
		auto Stop = [bQuit]()
		{
			if (bQuit)
			{
				FPlatformMisc::RequestExit(false, TEXT("Mantle.Dev.NailFit"));
			}
		};
		if (Rest.Num() < 3)
		{
			UE_LOG(LogMantleNailFit, Error, TEXT("Usage: Mantle.Dev.NailFit <Nails> <AuthoringBody> <Directory> [avatar item id...] [quit]"));
			Stop();
			return;
		}
		TSharedRef<FRun> Run = MakeShared<FRun>();
		Run->Nails.Reset(LoadObject<USkeletalMesh>(nullptr, *Rest[0]));
		Run->Body.Reset(LoadObject<USkeletalMesh>(nullptr, *Rest[1]));
		Run->Directory = Rest[2];
		Run->bQuit = bQuit;
		for (int32 Index = 3; Index < Rest.Num(); ++Index)
		{
			Run->Avatars.Add(Rest[Index]);
		}
		FString Error;
		const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
		if (Run->Nails.IsValid() && Run->Body.IsValid() && Contract
			&& FMantleCosmeticExport::FindReferenceLOD(Run->Body.Get(), *Contract) == INDEX_NONE)
		{
			// Not a Mantle body (the hands a pack came with): the same close-ups, for the original look side by side.
			IFileManager::Get().MakeDirectory(*Run->Directory, true);
			SaveViews(Run->Nails.Get(), Run->Body.Get(), FPaths::Combine(Run->Directory, TEXT("original")));
			UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT done (pictures only: %s is not a Mantle body)"), *Run->Body->GetName());
			Stop();
			return;
		}
		if (!Run->Nails.IsValid() || !Run->Body.IsValid() || !Contract
			|| !FMantlePreviewGarment::FromAssets(Run->Nails.Get(), Run->Body.Get(), TEXT("nails"), *Contract, Run->Garment, Error))
		{
			UE_LOG(LogMantleNailFit, Error, TEXT("MANTLE_NAILFIT cannot start: %s"), Error.IsEmpty() ? TEXT("the nails or the body did not load") : *Error);
			Stop();
			return;
		}
		Run->Shape = MakeShared<FMantleBodyShape>(*Run->Garment.SourceShape);
		if (!Run->Shape->HasWeights() && !FMantleGarmentFitter::ComputeSourceWeights(*Run->Shape, Contract->WarpPointCount, Contract->TopologyVertexCount, &Error))
		{
			UE_LOG(LogMantleNailFit, Error, TEXT("MANTLE_NAILFIT the shape's weights failed: %s"), *Error);
			Stop();
			return;
		}
		IFileManager::Get().MakeDirectory(*Run->Directory, true);

		// As uploaded: on the authoring body, and the catalog thumbnail exactly as the upload makes it.
		FMantleSkinnedMesh AuthoringBody;
		if (FMantleSkinnedMesh::ExtractFromSkeletalMesh(Run->Body.Get(), AuthoringBody, &Error))
		{
			Run->Report->SetObjectField(TEXT("authored"), Measure(TEXT("authored"), *Run->Garment.Garment, AuthoringBody));
		}
		const FMantleThumbnailSubject Thumbnail = FMantleCosmeticThumbnail::NailsSubject(Run->Nails.Get(), Run->Body.Get());
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT thumbnail %s"), *Thumbnail.Describe);
		SaveShot(Thumbnail, 512, FPaths::Combine(Run->Directory, Run->Nails->GetName() + TEXT("_thumbnail.png")));
		SaveViews(Run->Nails.Get(), Run->Body.Get(), FPaths::Combine(Run->Directory, TEXT("authored")));

		if (Run->Avatars.Num() == 0)
		{
			Finish(*Run);
			return;
		}
		FMantleCosmeticPreviewSettings Settings;
		Settings.SourceBodyMesh = Run->Body.Get();
		Run->Session = FMantleCosmeticPreviewSession::Create(Settings, MantleCosmetic::CreateApiResolver(), FMantleAssetStore::Get().AsShared());
		Run->Session->SetSourceMeshes(Run->Body.Get(), nullptr);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(Run); }), 0.0f);
	}

	FAutoConsoleCommand GMantleDevNailFitCommand(
		TEXT("Mantle.Dev.NailFit"),
		TEXT("Mantle.Dev.NailFit <Nails> <AuthoringBody> <Directory> [avatar item id...] [quit] -- measures where each nail sits on its finger (base behind the tip, ")
		TEXT("reach past it, gap to the skin) as uploaded and on each catalog avatar as the client fits it (nailfit.json), and pictures them close up with the catalog capture. Saves and uploads nothing."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Start));
}
