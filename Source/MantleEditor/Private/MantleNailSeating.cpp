// Copyright Joshua Eger. All Rights Reserved.
#include "MantleNailSeating.h"

#include "MantleGarmentClearance.h"

#include "AnimationRuntime.h"
#include "Engine/SkeletalMesh.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "SkeletalMeshAttributes.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleNailSeatingPrivate
{
	int32 NailFindRoot(TArray<int32>& Parent, int32 Vertex)
	{
		while (Parent[Vertex] != Vertex)
		{
			Parent[Vertex] = Parent[Parent[Vertex]];
			Vertex = Parent[Vertex];
		}
		return Vertex;
	}
}

int32 FMantleNailSeating::FindIslands(TConstArrayView<uint32> Indices, const int32 NumVertices, TArray<int32>& OutIsland)
{
	using namespace MantleNailSeatingPrivate;
	TArray<int32> Parent;
	Parent.SetNumUninitialized(NumVertices);
	TBitArray<> Used(false, NumVertices);
	for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
	{
		Parent[Vertex] = Vertex;
	}
	for (int32 Corner = 0; Corner + 2 < Indices.Num(); Corner += 3)
	{
		const int32 A = static_cast<int32>(Indices[Corner]);
		const int32 B = static_cast<int32>(Indices[Corner + 1]);
		const int32 C = static_cast<int32>(Indices[Corner + 2]);
		if (A >= NumVertices || B >= NumVertices || C >= NumVertices)
		{
			continue;
		}
		Used[A] = true;
		Used[B] = true;
		Used[C] = true;
		const int32 RootA = NailFindRoot(Parent, A);
		Parent[NailFindRoot(Parent, B)] = RootA;
		Parent[NailFindRoot(Parent, C)] = RootA;
	}
	OutIsland.Init(INDEX_NONE, NumVertices);
	TMap<int32, int32> IslandOfRoot;
	for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
	{
		if (!Used[Vertex])
		{
			continue;
		}
		const int32 Root = NailFindRoot(Parent, Vertex);
		int32* Found = IslandOfRoot.Find(Root);
		if (!Found)
		{
			const int32 Next = IslandOfRoot.Num();
			Found = &IslandOfRoot.Add(Root, Next);
		}
		OutIsland[Vertex] = *Found;
	}
	return IslandOfRoot.Num();
}

FVector3f FMantleNailSeating::ThinAxis(TConstArrayView<FVector3f> Points)
{
	if (Points.Num() < 3)
	{
		return FVector3f::ZeroVector;
	}
	FVector Mean = FVector::ZeroVector;
	for (const FVector3f& Point : Points)
	{
		Mean += FVector(Point);
	}
	Mean /= static_cast<double>(Points.Num());
	// The covariance (symmetric, positive semi-definite).
	double Cov[3][3] = {};
	for (const FVector3f& Point : Points)
	{
		const FVector D = FVector(Point) - Mean;
		const double V[3] = { D.X, D.Y, D.Z };
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Col = 0; Col < 3; ++Col)
			{
				Cov[Row][Col] += V[Row] * V[Col];
			}
		}
	}
	const double Trace = Cov[0][0] + Cov[1][1] + Cov[2][2];
	if (Trace <= UE_DOUBLE_SMALL_NUMBER)
	{
		return FVector3f::ZeroVector;
	}
	// trace*I - Cov has the same axes with the order of the spreads reversed, so its largest axis (power iteration) is
	// Cov's smallest. The start is arbitrary and not on any axis a nail is likely to have.
	double B[3][3];
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Col = 0; Col < 3; ++Col)
		{
			B[Row][Col] = (Row == Col ? Trace : 0.0) - Cov[Row][Col];
		}
	}
	FVector Axis(0.5773, 0.4113, 0.7071);
	Axis.Normalize();
	for (int32 Iteration = 0; Iteration < 200; ++Iteration)
	{
		const FVector Next(B[0][0] * Axis.X + B[0][1] * Axis.Y + B[0][2] * Axis.Z,
			B[1][0] * Axis.X + B[1][1] * Axis.Y + B[1][2] * Axis.Z,
			B[2][0] * Axis.X + B[2][1] * Axis.Y + B[2][2] * Axis.Z);
		const double Length = Next.Size();
		if (Length <= UE_DOUBLE_SMALL_NUMBER)
		{
			break;
		}
		Axis = Next / Length;
	}
	return FVector3f(Axis);
}

bool FMantleNailSeating::Seat(TArray<FVector3f>& Positions, TConstArrayView<uint32> Indices, const FMantleSkinnedMeshLOD& Body,
	FMantleNailSeatingResult& Out, FString& OutError)
{
	Out = FMantleNailSeatingResult();
	if (Positions.Num() == 0 || Indices.Num() < 3 || Indices.Num() % 3 != 0 || Body.NumVertices() == 0 || Body.NumTriangles() == 0)
	{
		OutError = FString::Printf(TEXT("nail seating needs a nail mesh and a body surface (%d vertices, %d indices, a body of %d vertices and %d triangles)"),
			Positions.Num(), Indices.Num(), Body.NumVertices(), Body.NumTriangles());
		return false;
	}
	for (const uint32 Index : Indices)
	{
		if (static_cast<int32>(Index) >= Positions.Num())
		{
			OutError = TEXT("a nail triangle names a vertex the mesh does not have");
			return false;
		}
	}
	TArray<int32> Island;
	Out.NumIslands = FindIslands(Indices, Positions.Num(), Island);
	TArray<TArray<int32>> Members;
	Members.SetNum(Out.NumIslands);
	for (int32 Vertex = 0; Vertex < Island.Num(); ++Vertex)
	{
		if (Island[Vertex] != INDEX_NONE)
		{
			Members[Island[Vertex]].Add(Vertex);
		}
	}

	const TArray<FVector3f> Start = Positions;
	TArray<bool> bSeated;
	bSeated.Init(false, Out.NumIslands);
	FMantleGarmentClearance Clearance;
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		if (!FMantleGarmentClearance::Compute(Positions, Body, Clearance, SearchCm, &OutError))
		{
			return false;
		}
		for (int32 Shell = 0; Shell < Out.NumIslands; ++Shell)
		{
			const TArray<int32>& Vertices = Members[Shell];
			float Closest = TNumericLimits<float>::Max();
			FVector3f SkinNormal = FVector3f::ZeroVector;
			TArray<FVector3f> Points;
			Points.Reserve(Vertices.Num());
			for (const int32 Vertex : Vertices)
			{
				Points.Add(Positions[Vertex]);
				float Distance = 0.0f;
				FVector3f Normal = FVector3f::ZeroVector;
				if (Clearance.IsTracked(Vertex) && Clearance.Measure(Vertex, Positions[Vertex], Body.Positions, Distance, Normal))
				{
					Closest = FMath::Min(Closest, Distance);
					SkinNormal += Normal;
				}
			}
			if (Closest == TNumericLimits<float>::Max())
			{
				continue;
			}
			FVector3f Axis = ThinAxis(Points);
			if (Axis.IsNearlyZero())
			{
				continue;
			}
			// Away from the skin under it.
			if (FVector3f::DotProduct(Axis, SkinNormal) < 0.0f)
			{
				Axis = -Axis;
			}
			const FVector3f Move = Axis * (SeatCm - Closest);
			for (const int32 Vertex : Vertices)
			{
				Positions[Vertex] += Move;
			}
			bSeated[Shell] = true;
		}
	}

	// What it came to.
	if (!FMantleGarmentClearance::Compute(Positions, Body, Clearance, SearchCm, &OutError))
	{
		return false;
	}
	Out.LowestClearanceCm = TNumericLimits<float>::Max();
	Out.HighestClearanceCm = -TNumericLimits<float>::Max();
	for (int32 Shell = 0; Shell < Out.NumIslands; ++Shell)
	{
		if (!bSeated[Shell])
		{
			continue;
		}
		++Out.NumSeated;
		float Closest = TNumericLimits<float>::Max();
		for (const int32 Vertex : Members[Shell])
		{
			Out.MaxMoveCm = FMath::Max(Out.MaxMoveCm, FVector3f::Dist(Positions[Vertex], Start[Vertex]));
			float Distance = 0.0f;
			FVector3f Normal = FVector3f::ZeroVector;
			if (Clearance.IsTracked(Vertex) && Clearance.Measure(Vertex, Positions[Vertex], Body.Positions, Distance, Normal))
			{
				Closest = FMath::Min(Closest, Distance);
			}
		}
		if (Closest != TNumericLimits<float>::Max())
		{
			Out.LowestClearanceCm = FMath::Min(Out.LowestClearanceCm, Closest);
			Out.HighestClearanceCm = FMath::Max(Out.HighestClearanceCm, Closest);
		}
	}
	if (Out.NumSeated == 0 || Out.LowestClearanceCm > Out.HighestClearanceCm)
	{
		Out.LowestClearanceCm = 0.0f;
		Out.HighestClearanceCm = 0.0f;
	}
	return true;
}

bool FMantleNailSeating::SeatMeshDescription(FMeshDescription& Mesh, const FMantleSkinnedMeshLOD& Body, FMantleNailSeatingResult& Out, FString& OutError)
{
	FSkeletalMeshAttributes Attributes(Mesh);
	TVertexAttributesRef<FVector3f> MeshPositions = Attributes.GetVertexPositions();
	if (!MeshPositions.IsValid())
	{
		OutError = TEXT("the nail mesh has no vertex positions");
		return false;
	}
	TArray<FVertexID> VertexIds;
	TMap<int32, int32> IndexOf;
	TArray<FVector3f> Positions;
	for (const FVertexID Vertex : Mesh.Vertices().GetElementIDs())
	{
		IndexOf.Add(Vertex.GetValue(), Positions.Num());
		VertexIds.Add(Vertex);
		Positions.Add(MeshPositions.Get(Vertex));
	}
	TArray<uint32> Indices;
	for (const FTriangleID Triangle : Mesh.Triangles().GetElementIDs())
	{
		for (const FVertexInstanceID Instance : Mesh.GetTriangleVertexInstances(Triangle))
		{
			Indices.Add(static_cast<uint32>(IndexOf.FindChecked(Mesh.GetVertexInstanceVertex(Instance).GetValue())));
		}
	}
	if (!Seat(Positions, Indices, Body, Out, OutError))
	{
		return false;
	}
	for (int32 Index = 0; Index < VertexIds.Num(); ++Index)
	{
		MeshPositions.Set(VertexIds[Index], Positions[Index]);
	}
	return true;
}

bool FMantleNailSeating::ReadBodySurface(const USkeletalMesh& Body, const int32 LODIndex, FMantleSkinnedMeshLOD& Out, FString& OutError)
{
	Out = FMantleSkinnedMeshLOD();
	if (Body.HasMeshDescription(LODIndex))
	{
		if (const FMeshDescription* Description = Body.GetMeshDescription(LODIndex))
		{
			FSkeletalMeshConstAttributes Attributes(*Description);
			TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
			TVertexInstanceAttributesConstRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
			if (Positions.IsValid() && Normals.IsValid())
			{
				TMap<int32, int32> IndexOf;
				for (const FVertexID Vertex : Description->Vertices().GetElementIDs())
				{
					IndexOf.Add(Vertex.GetValue(), Out.Positions.Num());
					Out.Positions.Add(Positions.Get(Vertex));
				}
				Out.Normals.Init(FVector3f::ZeroVector, Out.Positions.Num());
				for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
				{
					for (const FVertexInstanceID Instance : Description->GetTriangleVertexInstances(Triangle))
					{
						const int32 Vertex = IndexOf.FindChecked(Description->GetVertexInstanceVertex(Instance).GetValue());
						Out.Indices.Add(static_cast<uint32>(Vertex));
						Out.Normals[Vertex] += Normals.Get(Instance);
					}
				}
				for (FVector3f& Normal : Out.Normals)
				{
					Normal = Normal.GetSafeNormal();
				}
				if (Out.NumVertices() > 0 && Out.NumTriangles() > 0)
				{
					return true;
				}
			}
		}
	}
	// The imported model: render-order vertices (position and tangent Z) and the LOD's index buffer.
	const FSkeletalMeshModel* Imported = Body.GetImportedModel();
	if (Imported && Imported->LODModels.IsValidIndex(LODIndex))
	{
		const FSkeletalMeshLODModel& Model = Imported->LODModels[LODIndex];
		Out = FMantleSkinnedMeshLOD();
		Out.Positions.SetNumZeroed(static_cast<int32>(Model.NumVertices));
		Out.Normals.SetNumZeroed(static_cast<int32>(Model.NumVertices));
		for (const FSkelMeshSection& Section : Model.Sections)
		{
			for (int32 Local = 0; Local < Section.SoftVertices.Num(); ++Local)
			{
				const int32 Vertex = static_cast<int32>(Section.BaseVertexIndex) + Local;
				if (Out.Positions.IsValidIndex(Vertex))
				{
					Out.Positions[Vertex] = Section.SoftVertices[Local].Position;
					Out.Normals[Vertex] = Section.SoftVertices[Local].TangentZ;
				}
			}
		}
		Out.Indices = Model.IndexBuffer;
		if (Out.NumVertices() > 0 && Out.NumTriangles() > 0)
		{
			return true;
		}
	}
	OutError = FString::Printf(TEXT("the body %s has no readable surface for LOD %d"), *Body.GetName(), LODIndex);
	return false;
}

bool FMantleNailSeating::IsDistalFingerBone(const FName& Bone)
{
	const FString Name = Bone.ToString();
	if (!Name.EndsWith(TEXT("_03_l")) && !Name.EndsWith(TEXT("_03_r")))
	{
		return false;
	}
	return Name.StartsWith(TEXT("thumb_")) || Name.StartsWith(TEXT("index_")) || Name.StartsWith(TEXT("middle_"))
		|| Name.StartsWith(TEXT("ring_")) || Name.StartsWith(TEXT("pinky_"));
}

bool FMantleNailSeating::MeasureFingertip(TConstArrayView<FVector3f> Skin, const FVector3f& Joint, const FVector3f& ParentJoint, FMantleFingertip& Out)
{
	const FVector3f Axis = (Joint - ParentJoint).GetSafeNormal();
	if (Skin.Num() < MinFingertipVertices || Axis.IsNearlyZero())
	{
		return false;
	}
	float Farthest = -TNumericLimits<float>::Max();
	TArray<float> Radii;
	Radii.Reserve(Skin.Num());
	for (const FVector3f& P : Skin)
	{
		const FVector3f Offset = P - Joint;
		const float Along = FVector3f::DotProduct(Offset, Axis);
		Farthest = FMath::Max(Farthest, Along);
		Radii.Add((Offset - Along * Axis).Size());
	}
	Radii.Sort();
	Out.Axis = Axis;
	Out.Joint = Joint;
	Out.Tip = Joint + Axis * Farthest;
	Out.RadiusCm = Radii[Radii.Num() / 2];
	return Out.RadiusCm > KINDA_SMALL_NUMBER;
}

float FMantleNailSeating::MoveBetweenFingertips(TArrayView<FVector3f> Points, const FMantleFingertip& From, const FMantleFingertip& To)
{
	const float Scale = From.RadiusCm > KINDA_SMALL_NUMBER
		? FMath::Clamp(To.RadiusCm / From.RadiusCm, MinFingertipScale, MaxFingertipScale) : 1.0f;
	const FQuat4f Turn = FQuat4f::FindBetweenNormals(From.Axis, To.Axis);
	for (FVector3f& P : Points)
	{
		P = To.Tip + Turn.RotateVector(P - From.Tip) * Scale;
	}
	return Scale;
}

namespace MantleNailSeatingPrivate
{
	/** Per bone index of a description's skin weights, the reference skeleton's bone (INDEX_NONE when it has none); empty when the indices are the skeleton's own. */
	TArray<int32> ReferenceBonesOf(const FSkeletalMeshConstAttributes& Attributes, const FReferenceSkeleton& Reference)
	{
		TArray<int32> RefOfBone;
		if (Attributes.HasBoneNameAttribute() && Attributes.GetNumBones() > 0)
		{
			const FSkeletalMeshAttributes::FBoneNameAttributesConstRef BoneNames = Attributes.GetBoneNames();
			RefOfBone.Init(INDEX_NONE, Attributes.Bones().GetArraySize());
			for (const FBoneID Bone : Attributes.Bones().GetElementIDs())
			{
				RefOfBone[Bone.GetValue()] = Reference.FindBoneIndex(BoneNames.Get(Bone));
			}
		}
		return RefOfBone;
	}

	int32 ToReference(const TArray<int32>& RefOfBone, const int32 Bone, const FReferenceSkeleton& Reference)
	{
		const int32 Ref = RefOfBone.Num() > 0 ? (RefOfBone.IsValidIndex(Bone) ? RefOfBone[Bone] : INDEX_NONE) : Bone;
		return Ref >= 0 && Ref < Reference.GetRawBoneNum() ? Ref : INDEX_NONE;
	}
}

bool FMantleNailSeating::ReadFingertips(const USkeletalMesh& Mesh, const int32 LODIndex, const FReferenceSkeleton* CarryTo,
	TMap<FName, FMantleFingertip>& Out, FString& OutError)
{
	using namespace MantleNailSeatingPrivate;
	Out.Reset();
	const FMeshDescription* Description = Mesh.HasMeshDescription(LODIndex) ? Mesh.GetMeshDescription(LODIndex) : nullptr;
	if (!Description)
	{
		OutError = FString::Printf(TEXT("%s has no mesh description at LOD %d to find its fingertips on"), *Mesh.GetName(), LODIndex);
		return false;
	}
	FSkeletalMeshConstAttributes Attributes(*Description);
	const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
	const FSkinWeightsVertexAttributesConstRef Weights = Attributes.GetVertexSkinWeights();
	if (!Positions.IsValid() || !Weights.IsValid())
	{
		OutError = FString::Printf(TEXT("%s has no skin weights at LOD %d to find its fingertips by"), *Mesh.GetName(), LODIndex);
		return false;
	}
	const FReferenceSkeleton& Reference = Mesh.GetRefSkeleton();
	const TArray<int32> RefOfBone = ReferenceBonesOf(Attributes, Reference);

	// Each bone's move from this pose to CarryTo's (identity without CarryTo, or for a bone CarryTo lacks: then it is skipped).
	TMap<int32, FTransform> MoveOf;
	auto Move = [&](const int32 Bone, FTransform& OutMove)
	{
		if (const FTransform* Found = MoveOf.Find(Bone))
		{
			OutMove = *Found;
			return true;
		}
		FTransform Result = FTransform::Identity;
		if (CarryTo)
		{
			const int32 Target = CarryTo->FindBoneIndex(Reference.GetBoneName(Bone));
			if (Target == INDEX_NONE)
			{
				return false;
			}
			Result = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference, Bone).Inverse() * FAnimationRuntime::GetComponentSpaceTransformRefPose(*CarryTo, Target);
		}
		MoveOf.Add(Bone, Result);
		OutMove = Result;
		return true;
	};

	// Each vertex's strongest bone; the fingers are the distal bones, and each one's skin reaches into its parent's segment.
	TMap<int32, int32> FingerOfBone;
	for (int32 Bone = 0; Bone < Reference.GetRawBoneNum(); ++Bone)
	{
		if (IsDistalFingerBone(Reference.GetBoneName(Bone)))
		{
			FingerOfBone.Add(Bone, Bone);
			const int32 Parent = Reference.GetParentIndex(Bone);
			if (Parent != INDEX_NONE)
			{
				FingerOfBone.Add(Parent, Bone);
			}
		}
	}
	TMap<int32, int32> BoneOfVertex;
	for (const FVertexID Vertex : Description->Vertices().GetElementIDs())
	{
		int32 Best = INDEX_NONE;
		float BestWeight = 0.0f;
		for (const UE::AnimationCore::FBoneWeight Influence : Weights.Get(Vertex))
		{
			if (Influence.GetWeight() > BestWeight)
			{
				BestWeight = Influence.GetWeight();
				Best = Influence.GetBoneIndex();
			}
		}
		const int32 Ref = Best == INDEX_NONE ? INDEX_NONE : ToReference(RefOfBone, Best, Reference);
		if (Ref != INDEX_NONE && FingerOfBone.Contains(Ref))
		{
			BoneOfVertex.Add(Vertex.GetValue(), Ref);
		}
	}

	struct FFingerSkin
	{
		TArray<FVector3f> Distal;
		TArray<FVector3f> Positions;
		TArray<uint32> Indices;
		TMap<int32, int32> LocalOf;
	};
	TMap<int32, FFingerSkin> Skins;
	auto LocalVertex = [&](FFingerSkin& Skin, const int32 Vertex, const int32 Bone, int32& OutLocal)
	{
		if (const int32* Found = Skin.LocalOf.Find(Vertex))
		{
			OutLocal = *Found;
			return true;
		}
		FTransform BoneMove;
		if (!Move(Bone, BoneMove))
		{
			return false;
		}
		OutLocal = Skin.Positions.Add(FVector3f(BoneMove.TransformPosition(FVector(Positions.Get(FVertexID(Vertex))))));
		Skin.LocalOf.Add(Vertex, OutLocal);
		return true;
	};
	for (const TPair<int32, int32>& Pair : BoneOfVertex)
	{
		if (IsDistalFingerBone(Reference.GetBoneName(Pair.Value)))
		{
			Skins.FindOrAdd(Pair.Value).Distal.Add(Positions.Get(FVertexID(Pair.Key)));
		}
	}
	for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
	{
		int32 Corners[3];
		int32 Bones[3];
		int32 Finger = INDEX_NONE;
		bool bSame = true;
		const TArrayView<const FVertexInstanceID> Instances = Description->GetTriangleVertexInstances(Triangle);
		for (int32 Corner = 0; Corner < 3 && bSame; ++Corner)
		{
			Corners[Corner] = Description->GetVertexInstanceVertex(Instances[Corner]).GetValue();
			const int32* Bone = BoneOfVertex.Find(Corners[Corner]);
			const int32 ThisFinger = Bone ? FingerOfBone.FindChecked(*Bone) : INDEX_NONE;
			Bones[Corner] = Bone ? *Bone : INDEX_NONE;
			bSame = ThisFinger != INDEX_NONE && (Finger == INDEX_NONE || Finger == ThisFinger);
			Finger = ThisFinger;
		}
		if (!bSame)
		{
			continue;
		}
		FFingerSkin& Skin = Skins.FindOrAdd(Finger);
		int32 Local[3];
		if (LocalVertex(Skin, Corners[0], Bones[0], Local[0]) && LocalVertex(Skin, Corners[1], Bones[1], Local[1]) && LocalVertex(Skin, Corners[2], Bones[2], Local[2]))
		{
			Skin.Indices.Append({ static_cast<uint32>(Local[0]), static_cast<uint32>(Local[1]), static_cast<uint32>(Local[2]) });
		}
	}

	for (TPair<int32, FFingerSkin>& Pair : Skins)
	{
		const int32 Parent = Reference.GetParentIndex(Pair.Key);
		FTransform BoneMove;
		if (Parent == INDEX_NONE || !Move(Pair.Key, BoneMove))
		{
			continue;
		}
		const FTransform Joint = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference, Pair.Key);
		const FVector ParentJoint = FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference, Parent).GetLocation();
		FMantleFingertip Tip;
		if (!MeasureFingertip(Pair.Value.Distal, FVector3f(Joint.GetLocation()), FVector3f(ParentJoint), Tip))
		{
			continue;
		}
		// Carried as the distal bone moves, as a nail bound to it moves.
		Tip.Tip = FVector3f(BoneMove.TransformPosition(FVector(Tip.Tip)));
		Tip.Joint = FVector3f(BoneMove.TransformPosition(FVector(Tip.Joint)));
		Tip.Axis = FVector3f(BoneMove.TransformVectorNoScale(FVector(Tip.Axis))).GetSafeNormal();
		Tip.SkinPositions = MoveTemp(Pair.Value.Positions);
		Tip.SkinIndices = MoveTemp(Pair.Value.Indices);
		Out.Add(Reference.GetBoneName(Pair.Key), MoveTemp(Tip));
	}
	return true;
}

bool FMantleNailSeating::ReshapeOntoFingertip(TArrayView<FVector3f> Points, const FMantleFingertip& From, const FMantleFingertip& To)
{
	const int32 FromTriangles = From.SkinIndices.Num() / 3;
	const int32 ToTriangles = To.SkinIndices.Num() / 3;
	const float FromLength = FVector3f::DotProduct(From.Tip - From.Joint, From.Axis);
	const float ToLength = FVector3f::DotProduct(To.Tip - To.Joint, To.Axis);
	if (FromTriangles == 0 || ToTriangles == 0 || FromLength <= KINDA_SMALL_NUMBER || ToLength <= KINDA_SMALL_NUMBER
		|| From.RadiusCm <= KINDA_SMALL_NUMBER || To.RadiusCm <= KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const float LengthScale = FMath::Clamp(ToLength / FromLength, 1.0f / MaxFingertipLengthScale, MaxFingertipLengthScale);
	const FQuat4f Turn = FQuat4f::FindBetweenNormals(From.Axis, To.Axis);
	// Rays from the axis (or, on the rounded end, from the middle of its round) reach the skin within this (cm).
	const float Reach = 10.0f;
	TArray<FVector3f> Moved;
	Moved.SetNumUninitialized(Points.Num());
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const FVector P(Points[Index]);
		// Its place on From's skin: the closest point there, and its height above it.
		double Best = TNumericLimits<double>::Max();
		FVector Closest = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
		for (int32 Triangle = 0; Triangle < FromTriangles; ++Triangle)
		{
			const FVector A(From.SkinPositions[From.SkinIndices[Triangle * 3]]);
			const FVector B(From.SkinPositions[From.SkinIndices[Triangle * 3 + 1]]);
			const FVector C(From.SkinPositions[From.SkinIndices[Triangle * 3 + 2]]);
			const FVector Q = FMath::ClosestPointOnTriangleToPoint(P, A, B, C);
			const double DistSquared = FVector::DistSquared(P, Q);
			if (DistSquared < Best)
			{
				Best = DistSquared;
				Closest = Q;
				Normal = ((B - A) ^ (C - A)).GetSafeNormal();
			}
		}
		const FVector3f Q(Closest);
		const float Along = FVector3f::DotProduct(Q - From.Tip, From.Axis);
		const FVector3f FromOrigin = From.Tip + From.Axis * FMath::Min(Along, -From.RadiusCm);
		const FVector3f Direction = (Q - FromOrigin).GetSafeNormal();
		FVector3f FromNormal(Normal);
		if (FVector3f::DotProduct(FromNormal, Direction) < 0.0f)
		{
			FromNormal = -FromNormal;
		}
		const float Height = FVector3f::DotProduct(Points[Index] - Q, FromNormal);
		if (Direction.IsNearlyZero())
		{
			return false;
		}

		// The same place on To's skin.
		const FVector3f ToOrigin = To.Tip + To.Axis * FMath::Min(Along * LengthScale, -To.RadiusCm);
		const FVector3f ToDirection = Turn.RotateVector(Direction);
		const FVector Start(ToOrigin);
		const FVector End(ToOrigin + ToDirection * Reach);
		double Nearest = TNumericLimits<double>::Max();
		FVector Hit = FVector::ZeroVector;
		FVector HitNormal = FVector::ZeroVector;
		for (int32 Triangle = 0; Triangle < ToTriangles; ++Triangle)
		{
			FVector Point;
			FVector TriangleNormal;
			if (FMath::SegmentTriangleIntersection(Start, End, FVector(To.SkinPositions[To.SkinIndices[Triangle * 3]]),
				FVector(To.SkinPositions[To.SkinIndices[Triangle * 3 + 1]]), FVector(To.SkinPositions[To.SkinIndices[Triangle * 3 + 2]]), Point, TriangleNormal))
			{
				const double Distance = FVector::DistSquared(Start, Point);
				if (Distance < Nearest)
				{
					Nearest = Distance;
					Hit = Point;
					HitNormal = TriangleNormal;
				}
			}
		}
		if (Nearest == TNumericLimits<double>::Max())
		{
			// Along an edge or through a gap: the skin closest to where the ray would meet it at the finger's radius.
			const FVector Guess(ToOrigin + ToDirection * To.RadiusCm);
			for (int32 Triangle = 0; Triangle < ToTriangles; ++Triangle)
			{
				const FVector A(To.SkinPositions[To.SkinIndices[Triangle * 3]]);
				const FVector B(To.SkinPositions[To.SkinIndices[Triangle * 3 + 1]]);
				const FVector C(To.SkinPositions[To.SkinIndices[Triangle * 3 + 2]]);
				const FVector Point = FMath::ClosestPointOnTriangleToPoint(Guess, A, B, C);
				const double Distance = FVector::DistSquared(Guess, Point);
				if (Distance < Nearest)
				{
					Nearest = Distance;
					Hit = Point;
					HitNormal = ((B - A) ^ (C - A)).GetSafeNormal();
				}
			}
			if (Nearest > FMath::Square(static_cast<double>(To.RadiusCm)))
			{
				return false;
			}
		}
		FVector3f ToNormal(HitNormal.GetSafeNormal());
		if (FVector3f::DotProduct(ToNormal, ToDirection) < 0.0f)
		{
			ToNormal = -ToNormal;
		}
		Moved[Index] = FVector3f(Hit) + ToNormal * Height;
	}
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		Points[Index] = Moved[Index];
	}
	return true;
}

bool FMantleNailSeating::MatchFingertipsMeshDescription(FMeshDescription& Mesh, const FReferenceSkeleton& Bones, const FMantleNailFingertips& Fingertips,
	FMantleFingertipMatchResult& Out, FString& OutError)
{
	using namespace MantleNailSeatingPrivate;
	Out = FMantleFingertipMatchResult();
	FSkeletalMeshAttributes Attributes(Mesh);
	TVertexAttributesRef<FVector3f> MeshPositions = Attributes.GetVertexPositions();
	const FSkeletalMeshConstAttributes ConstAttributes(Mesh);
	const FSkinWeightsVertexAttributesConstRef Weights = ConstAttributes.GetVertexSkinWeights();
	if (!MeshPositions.IsValid() || !Weights.IsValid())
	{
		OutError = TEXT("the nail mesh has no vertex positions or skin weights");
		return false;
	}
	const TArray<int32> RefOfBone = ReferenceBonesOf(ConstAttributes, Bones);
	TArray<FVertexID> VertexIds;
	TMap<int32, int32> IndexOf;
	TArray<FVector3f> Positions;
	for (const FVertexID Vertex : Mesh.Vertices().GetElementIDs())
	{
		IndexOf.Add(Vertex.GetValue(), Positions.Num());
		VertexIds.Add(Vertex);
		Positions.Add(MeshPositions.Get(Vertex));
	}
	TArray<uint32> Indices;
	for (const FTriangleID Triangle : Mesh.Triangles().GetElementIDs())
	{
		for (const FVertexInstanceID Instance : Mesh.GetTriangleVertexInstances(Triangle))
		{
			Indices.Add(static_cast<uint32>(IndexOf.FindChecked(Mesh.GetVertexInstanceVertex(Instance).GetValue())));
		}
	}
	TArray<int32> Island;
	Out.NumIslands = FindIslands(Indices, Positions.Num(), Island);
	TArray<TArray<int32>> Members;
	Members.SetNum(Out.NumIslands);
	TArray<TMap<int32, float>> BoneWeight;
	BoneWeight.SetNum(Out.NumIslands);
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		if (Island[Index] == INDEX_NONE)
		{
			continue;
		}
		Members[Island[Index]].Add(Index);
		for (const UE::AnimationCore::FBoneWeight Influence : Weights.Get(VertexIds[Index]))
		{
			const int32 Ref = ToReference(RefOfBone, Influence.GetBoneIndex(), Bones);
			if (Ref != INDEX_NONE)
			{
				BoneWeight[Island[Index]].FindOrAdd(Ref) += Influence.GetWeight();
			}
		}
	}
	Out.MinScale = TNumericLimits<float>::Max();
	Out.MaxScale = 0.0f;
	for (int32 Index = 0; Index < Out.NumIslands; ++Index)
	{
		int32 Strongest = INDEX_NONE;
		float StrongestWeight = 0.0f;
		for (const TPair<int32, float>& Pair : BoneWeight[Index])
		{
			if (Pair.Value > StrongestWeight)
			{
				StrongestWeight = Pair.Value;
				Strongest = Pair.Key;
			}
		}
		if (Strongest == INDEX_NONE)
		{
			continue;
		}
		const FName Name = Bones.GetBoneName(Strongest);
		const FMantleFingertip* From = Fingertips.From.Find(Name);
		const FMantleFingertip* To = Fingertips.To.Find(Name);
		if (!From || !To)
		{
			continue;
		}
		TArray<FVector3f> Points;
		for (const int32 Member : Members[Index])
		{
			Points.Add(Positions[Member]);
		}
		float Scale = 1.0f;
		if (ReshapeOntoFingertip(Points, *From, *To))
		{
			++Out.NumReshaped;
		}
		else
		{
			Scale = MoveBetweenFingertips(Points, *From, *To);
		}
		for (int32 Point = 0; Point < Points.Num(); ++Point)
		{
			const int32 Member = Members[Index][Point];
			Out.MaxMoveCm = FMath::Max(Out.MaxMoveCm, FVector3f::Dist(Points[Point], Positions[Member]));
			Positions[Member] = Points[Point];
		}
		++Out.NumMatched;
		Out.MinScale = FMath::Min(Out.MinScale, Scale);
		Out.MaxScale = FMath::Max(Out.MaxScale, Scale);
	}
	if (Out.NumMatched == 0)
	{
		Out.MinScale = 1.0f;
		Out.MaxScale = 1.0f;
	}
	for (int32 Index = 0; Index < VertexIds.Num(); ++Index)
	{
		MeshPositions.Set(VertexIds[Index], Positions[Index]);
	}
	return true;
}
