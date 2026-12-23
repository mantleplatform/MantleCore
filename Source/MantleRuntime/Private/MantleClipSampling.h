// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "MantleAnimClip.h"
#include "ReferenceSkeleton.h"

/** What the two clip players (UMantleClipAnimInstance for an entity, UMantleSlotClipAnimInstance for a body) share: binding a MAN1 clip to bones and sampling it. */
namespace MantleClipSampling
{
	/** One clip's tracks bound to a bone container's compact indices, rebound when the clip or container changes. */
	struct FBoundTracks
	{
		/** Held, not only compared, so a new clip can never reuse the address of the one bound. */
		TSharedPtr<const FMantleAnimClip> Clip;
		uint16 Serial = 0;
		int32 BoneCount = INDEX_NONE;
		TArray<FCompactPoseBoneIndex> TrackToCompact;
		int32 RootTrack = INDEX_NONE;

		void Bind(const TSharedPtr<const FMantleAnimClip>& InClip, const FBoneContainer& Bones)
		{
			if (Clip == InClip && Serial == Bones.GetSerialNumber() && BoneCount == Bones.GetCompactPoseNumBones())
			{
				return;
			}
			Clip = InClip;
			Serial = Bones.GetSerialNumber();
			BoneCount = Bones.GetCompactPoseNumBones();
			const int32 NumTracks = InClip.IsValid() ? InClip->Tracks.Num() : 0;
			TrackToCompact.Init(FCompactPoseBoneIndex(INDEX_NONE), NumTracks);
			RootTrack = INDEX_NONE;
			if (!InClip.IsValid() || !Bones.IsValid())
			{
				return;
			}
			// Names to the mesh's bone indices, then those to compact indices through the required-bone list.
			const FReferenceSkeleton& RefSkeleton = Bones.GetReferenceSkeleton();
			const FMantleAnimClipBinding Binding = InClip->Bind(RefSkeleton);
			RootTrack = Binding.RootTrack;
			TArray<int32> MeshToCompact;
			MeshToCompact.Init(INDEX_NONE, RefSkeleton.GetNum());
			const TArray<FBoneIndexType>& Required = Bones.GetBoneIndicesArray();
			for (int32 CompactIndex = 0; CompactIndex < Required.Num(); ++CompactIndex)
			{
				const int32 MeshIndex = static_cast<int32>(Required[CompactIndex]);
				if (MeshToCompact.IsValidIndex(MeshIndex))
				{
					MeshToCompact[MeshIndex] = CompactIndex;
				}
			}
			for (int32 TrackIndex = 0; TrackIndex < NumTracks && TrackIndex < Binding.TrackToBone.Num(); ++TrackIndex)
			{
				const int32 MeshIndex = Binding.TrackToBone[TrackIndex];
				if (MeshToCompact.IsValidIndex(MeshIndex) && MeshToCompact[MeshIndex] != INDEX_NONE)
				{
					TrackToCompact[TrackIndex] = FCompactPoseBoneIndex(MeshToCompact[MeshIndex]);
				}
			}
		}
	};

	/** The clip's sampled bones (rotation and translation; the root's translation only with bRootTranslation) into Pose where Mask allows (null: every bone), blended by Weight. */
	inline void SampleInto(const FBoundTracks& Bound, const float Time, FCompactPose& Pose, const float Weight, const TBitArray<>* Mask, const bool bRootTranslation)
	{
		if (!Bound.Clip.IsValid() || Weight <= 0.0f)
		{
			return;
		}
		FMantleAnimClipSampleOptions Options;
		Options.bLoop = false; // Time is already wrapped or clamped.
		const int32 NumPoseBones = Pose.GetNumBones();
		for (int32 TrackIndex = 0; TrackIndex < Bound.TrackToCompact.Num(); ++TrackIndex)
		{
			const FCompactPoseBoneIndex BoneIndex = Bound.TrackToCompact[TrackIndex];
			if (BoneIndex.GetInt() == INDEX_NONE || BoneIndex.GetInt() >= NumPoseBones || (Mask && !(*Mask)[BoneIndex.GetInt()]))
			{
				continue;
			}
			FQuat4f Rotation = FQuat4f::Identity;
			FVector3f Translation = FVector3f::ZeroVector;
			bool bHasTranslation = false;
			if (!Bound.Clip->SampleTrack(TrackIndex, Time, Rotation, Translation, bHasTranslation, Options))
			{
				continue;
			}
			FTransform& Bone = Pose[BoneIndex];
			const FQuat Sampled = FQuat(Rotation).GetNormalized();
			Bone.SetRotation(Weight >= 1.0f ? Sampled : FQuat::Slerp(Bone.GetRotation(), Sampled, Weight).GetNormalized());
			if (bHasTranslation && (bRootTranslation || TrackIndex != Bound.RootTrack))
			{
				const FVector Target(Translation);
				Bone.SetTranslation(Weight >= 1.0f ? Target : FMath::Lerp(Bone.GetTranslation(), Target, static_cast<double>(Weight)));
			}
		}
	}
}
