// Copyright Joshua Eger. All Rights Reserved.
#include "MantleSlotClipAnimInstance.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "MantleAnimClip.h"
#include "MantleClipSampling.h"
#include "MantleCustomAvatar.h"
#include "MantleCustomAvatarLibrary.h"
#include "ReferenceSkeleton.h"

FMantleSlotClipPlay MakeSlotClipPlay(const TSharedPtr<const FMantleAnimClip>& Clip, const FName Slot, const double Start, const double Rate)
{
	FMantleSlotClipPlay Play;
	Play.Clip = Clip;
	Play.bLoop = FMantleCustomAvatarSlots::Loops(Slot);
	Play.Rate = Rate;
	Play.StartServerSeconds = Start;
	Play.StartOffset = 0.0;
	Play.LoopStart = Clip.IsValid() ? FMantleLoadedCustomAvatar::MarkerTime(*Clip, FName(TEXT("loop_start"))) : -1.0f;
	return Play;
}

namespace MantleSlotClipPrivate
{
	constexpr float OverlayBlendSeconds = 0.1f;

	using MantleClipSampling::FBoundTracks;

	struct FSlotClipProxy : public FAnimInstanceProxy
	{
		explicit FSlotClipProxy(UAnimInstance* InInstance)
			: FAnimInstanceProxy(InInstance)
		{
		}

		virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override
		{
			FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
			const UMantleSlotClipAnimInstance* Instance = Cast<UMantleSlotClipAnimInstance>(InAnimInstance);
			Base = FMantleSlotClipPlay();
			Previous = FMantleSlotClipPlay();
			Overlay = FMantleSlotClipPlay();
			BlendAlpha = 1.0f;
			OverlayWeight = 0.0f;
			bBaseFromHeld = false;
			OverlayHeldAlpha = 1.0f;
			Hands.Reset();
			if (!Instance)
			{
				return;
			}
			// What was last shown is what a fade that starts in the middle of another goes from.
			if (BaseHoldSerial != Instance->GetBaseHoldSerial())
			{
				BaseHoldSerial = Instance->GetBaseHoldSerial();
				HeldBase = LastPose;
				HeldBaseSerial = LastPoseSerial;
			}
			if (OverlayHoldSerial != Instance->GetOverlayHoldSerial())
			{
				OverlayHoldSerial = Instance->GetOverlayHoldSerial();
				HeldOverlay = LastPose;
				HeldOverlaySerial = LastPoseSerial;
			}
			bBaseFromHeld = Instance->IsBaseFadingFromHeld();
			OverlayHeldAlpha = Instance->GetOverlayHeldAlpha();
			const double Now = Instance->GetServerSeconds();
			Base = Instance->GetBase();
			BaseTime = Base.TimeAt(Now);
			BlendAlpha = Instance->GetBlendAlpha();
			if (BlendAlpha < 1.0f)
			{
				Previous = Instance->GetPrevious();
				PreviousTime = Previous.TimeAt(Now);
			}
			JawBone = Instance->GetJawBone();
			JawDelta = Instance->GetJawDelta();
			HeadBone = Instance->GetHeadBone();
			HeadDelta = Instance->GetHeadDelta();
			OverlayWeight = Instance->GetOverlayWeight();
			if (OverlayWeight > 0.0f)
			{
				Overlay = Instance->GetOverlay();
				OverlayTime = Overlay.TimeAt(Now);
				OverlayBone = Instance->GetOverlayBone();
			}
			Hands = Instance->GetHands();
			if (const USkeletalMeshComponent* Body = Instance->GetSkelMeshComponent(); Hands.IsValid() && Body)
			{
				Hands->Update(*Body, Base.IsValid() && Base.bRestHands && !Overlay.IsValid(), DeltaSeconds);
			}
		}

		virtual bool Evaluate(FPoseContext& Output) override
		{
			Output.ResetToRefPose();
			const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
			const bool bFromHeld = bBaseFromHeld && BlendAlpha < 1.0f && Fits(HeldBase, HeldBaseSerial, Output.Pose);
			if (!bFromHeld && Previous.IsValid() && BlendAlpha < 1.0f)
			{
				BoundPrevious.Bind(Previous.Clip, Bones);
				MantleClipSampling::SampleInto(BoundPrevious, PreviousTime, Output.Pose, 1.0f, nullptr, false);
			}
			if (Base.IsValid())
			{
				BoundBase.Bind(Base.Clip, Bones);
				// Over the previous clip's pose, by the fade; over the reference pose (no previous clip, or a fade from the held pose) at full weight.
				MantleClipSampling::SampleInto(BoundBase, BaseTime, Output.Pose,
					!bFromHeld && Previous.IsValid() ? FMath::Clamp(BlendAlpha, 0.0f, 1.0f) : 1.0f, nullptr, false);
			}
			if (bFromHeld)
			{
				BlendFromHeld(HeldBase, Output.Pose, BlendAlpha, nullptr);
			}
			if (Overlay.IsValid() && OverlayWeight > 0.0f && !OverlayBone.IsNone())
			{
				BoundOverlay.Bind(Overlay.Clip, Bones);
				BuildMask(Bones);
				MantleClipSampling::SampleInto(BoundOverlay, OverlayTime, Output.Pose, FMath::Clamp(OverlayWeight, 0.0f, 1.0f), &OverlayMask, false);
				if (OverlayHeldAlpha < 1.0f && Fits(HeldOverlay, HeldOverlaySerial, Output.Pose))
				{
					BlendFromHeld(HeldOverlay, Output.Pose, OverlayHeldAlpha, &OverlayMask);
				}
			}
			LastPose.SetNumUninitialized(Output.Pose.GetNumBones());
			for (const FCompactPoseBoneIndex Index : Output.Pose.ForEachBoneIndex())
			{
				LastPose[Index.GetInt()] = Output.Pose[Index];
			}
			LastPoseSerial = Bones.GetSerialNumber();
			ApplyTurns(Output.Pose);
			if (Hands.IsValid())
			{
				Hands->Apply(Output.Pose);
			}
			return true;
		}

	private:
		/** Whether a held pose was taken on the bones Pose has (a LOD change between the two leaves it unusable). */
		static bool Fits(const TArray<FTransform>& Held, const uint16 HeldSerial, const FCompactPose& Pose)
		{
			return Held.Num() == Pose.GetNumBones() && HeldSerial == Pose.GetBoneContainer().GetSerialNumber();
		}

		/** Pose becomes Held blended into it by Alpha (0 shows Held), on the bones Mask allows (null: all). */
		static void BlendFromHeld(const TArray<FTransform>& Held, FCompactPose& Pose, const float Alpha, const TBitArray<>* Mask)
		{
			const float Weight = FMath::Clamp(Alpha, 0.0f, 1.0f);
			for (const FCompactPoseBoneIndex Index : Pose.ForEachBoneIndex())
			{
				const int32 At = Index.GetInt();
				if (Mask && !(*Mask)[At])
				{
					continue;
				}
				FTransform& Bone = Pose[Index];
				Bone.SetRotation(FQuat::Slerp(Held[At].GetRotation(), Bone.GetRotation(), Weight).GetNormalized());
				Bone.SetTranslation(FMath::Lerp(Held[At].GetTranslation(), Bone.GetTranslation(), static_cast<double>(Weight)));
			}
		}

		static FCompactPoseBoneIndex FindBone(const FBoneContainer& Bones, const FName Bone)
		{
			if (Bone.IsNone())
			{
				return FCompactPoseBoneIndex(INDEX_NONE);
			}
			const int32 MeshIndex = Bones.GetReferenceSkeleton().FindBoneIndex(Bone);
			return MeshIndex == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIndex));
		}

		/** The jaw's and the head's turns, on top of what the clips left (#326 step 6). A bone that is not there, or a turn of nothing, changes nothing. */
		void ApplyTurns(FCompactPose& Pose) const
		{
			const FBoneContainer& Bones = Pose.GetBoneContainer();
			const FCompactPoseBoneIndex Jaw = FindBone(Bones, JawBone);
			if (Jaw.GetInt() != INDEX_NONE && !JawDelta.Equals(FQuat::Identity, 1.0e-5f))
			{
				Pose[Jaw].SetRotation((Pose[Jaw].GetRotation() * JawDelta).GetNormalized());
			}
			const FCompactPoseBoneIndex Head = FindBone(Bones, HeadBone);
			if (Head.GetInt() != INDEX_NONE && !HeadDelta.Equals(FQuat::Identity, 1.0e-5f))
			{
				// The turn is in mesh space, so it goes through the parents' own rotation: local' = P^-1 * D * P * local.
				FQuat ParentToMesh = FQuat::Identity;
				for (FCompactPoseBoneIndex Up = Bones.GetParentBoneIndex(Head); Up.GetInt() != INDEX_NONE; Up = Bones.GetParentBoneIndex(Up))
				{
					ParentToMesh = Pose[Up].GetRotation() * ParentToMesh;
				}
				const FQuat Local = ParentToMesh.Inverse() * HeadDelta * ParentToMesh * Pose[Head].GetRotation();
				Pose[Head].SetRotation(Local.GetNormalized());
			}
		}

		/** The overlay bone and everything under it, as a mask over compact pose indices. */
		void BuildMask(const FBoneContainer& Bones)
		{
			if (MaskBone == OverlayBone && MaskSerial == Bones.GetSerialNumber() && MaskBoneCount == Bones.GetCompactPoseNumBones())
			{
				return;
			}
			MaskBone = OverlayBone;
			MaskSerial = Bones.GetSerialNumber();
			MaskBoneCount = Bones.GetCompactPoseNumBones();
			OverlayMask.Init(false, MaskBoneCount);
			const FReferenceSkeleton& Ref = Bones.GetReferenceSkeleton();
			const int32 Root = Ref.FindBoneIndex(OverlayBone);
			if (Root == INDEX_NONE)
			{
				return;
			}
			const TArray<FBoneIndexType>& Required = Bones.GetBoneIndicesArray();
			for (int32 CompactIndex = 0; CompactIndex < Required.Num(); ++CompactIndex)
			{
				for (int32 Bone = static_cast<int32>(Required[CompactIndex]); Bone != INDEX_NONE; Bone = Ref.GetParentIndex(Bone))
				{
					if (Bone == Root)
					{
						OverlayMask[CompactIndex] = true;
						break;
					}
				}
			}
		}

		FMantleSlotClipPlay Base;
		FMantleSlotClipPlay Previous;
		FMantleSlotClipPlay Overlay;
		TSharedPtr<IMantleClipHands> Hands;
		float BaseTime = 0.0f;
		float PreviousTime = 0.0f;
		float OverlayTime = 0.0f;
		float BlendAlpha = 1.0f;
		float OverlayWeight = 0.0f;
		FName OverlayBone;
		FName JawBone;
		FQuat JawDelta = FQuat::Identity;
		FName HeadBone;
		FQuat HeadDelta = FQuat::Identity;

		/** The pose last evaluated (before the jaw's and head's turns), and the ones held to fade from. */
		TArray<FTransform> LastPose;
		TArray<FTransform> HeldBase;
		TArray<FTransform> HeldOverlay;
		uint16 LastPoseSerial = 0;
		uint16 HeldBaseSerial = 0;
		uint16 HeldOverlaySerial = 0;
		uint32 BaseHoldSerial = 0;
		uint32 OverlayHoldSerial = 0;
		bool bBaseFromHeld = false;
		float OverlayHeldAlpha = 1.0f;

		FBoundTracks BoundBase;
		FBoundTracks BoundPrevious;
		FBoundTracks BoundOverlay;
		TBitArray<> OverlayMask;
		FName MaskBone;
		uint16 MaskSerial = 0;
		int32 MaskBoneCount = INDEX_NONE;
	};
}

float MantleClipSecondsAt(const double ServerSeconds, const float Duration, const double StartServerSeconds, const double StartOffset, const double Rate,
	const bool bLoop, const float LoopStart)
{
	const double Length = static_cast<double>(Duration);
	if (!FMath::IsFinite(ServerSeconds) || !(Length > 0.0))
	{
		return 0.0f;
	}
	if (ServerSeconds < StartServerSeconds)
	{
		// A client whose server clock is still behind the start holds the first frame; wrapping a negative time would flash the loop's end.
		return static_cast<float>(FMath::Clamp(StartOffset, 0.0, Length));
	}
	double Time = StartOffset + (ServerSeconds - StartServerSeconds) * Rate;
	if (!bLoop)
	{
		return static_cast<float>(FMath::Clamp(Time, 0.0, Length));
	}
	const double LoopFrom = (LoopStart > 0.0f && LoopStart < Length) ? static_cast<double>(LoopStart) : 0.0;
	if (Time >= Length && LoopFrom > 0.0)
	{
		// After the first pass a loop with a loop_start marker repeats the part from the marker to the end.
		Time = LoopFrom + FMath::Fmod(Time - LoopFrom, Length - LoopFrom);
	}
	else
	{
		Time = FMath::Fmod(Time, Length);
		if (Time < 0.0)
		{
			Time += Length;
		}
	}
	return static_cast<float>(Time);
}

float FMantleSlotClipPlay::TimeAt(const double ServerSeconds) const
{
	return Clip.IsValid() ? MantleClipSecondsAt(ServerSeconds, Clip->GetDuration(), StartServerSeconds, StartOffset, Rate, bLoop, LoopStart) : 0.0f;
}

bool MantleClipEventCrossed(const float EventTime, const float From, const float Time, const float LoopStart)
{
	if (Time >= From)
	{
		return EventTime > From && EventTime <= Time;
	}
	return EventTime > From || (EventTime >= LoopStart && EventTime <= Time);
}

bool FMantleSlotClipPlay::HasEnded(const double ServerSeconds) const
{
	if (!Clip.IsValid() || bLoop)
	{
		return false;
	}
	return StartOffset + (ServerSeconds - StartServerSeconds) * Rate >= static_cast<double>(Clip->GetDuration());
}

void UMantleSlotClipAnimInstance::PlayBase(const FMantleSlotClipPlay& Play, const bool bForceRestart, const double BlendSeconds)
{
	if (!bForceRestart && Base.Clip == Play.Clip && Play.IsValid() && Play.bLoop && Base.bLoop)
	{
		// The same looping clip again only changes how fast it goes, from where it is now. A one-shot (or a clip another slot shares,
		// like a fall that is also the land) starts again.
		SetBaseRate(Play.Rate);
		Base.bRestHands = Play.bRestHands;
		return;
	}
	BaseBlendSeconds = FMantleSlotBlend::Clamp(BlendSeconds);
	bBaseFromHeld = Base.IsValid() && BaseBlendSeconds > 0.0f && BlendAlpha < 1.0f;
	if (bBaseFromHeld)
	{
		++BaseHoldSerial;
	}
	if (Base.IsValid() && BaseBlendSeconds > 0.0f)
	{
		Previous = Base;
		BlendAlpha = 0.0f;
		// The outgoing clip stops at the time it had reached (a one-shot must not run past its end while it fades).
		const double Now = GetServerSeconds();
		Previous.StartOffset = Previous.TimeAt(Now);
		Previous.StartServerSeconds = Now;
	}
	else
	{
		Previous = FMantleSlotClipPlay();
		BlendAlpha = 1.0f;
	}
	Base = Play;
	LastBaseTime = -1.0f;
	LastBaseClip = Play.Clip;
}

void UMantleSlotClipAnimInstance::SetBaseRate(const double Rate)
{
	if (!Base.IsValid() || FMath::IsNearlyEqual(Base.Rate, Rate, 0.01))
	{
		return;
	}
	const double Now = GetServerSeconds();
	Base.StartOffset = Base.TimeAt(Now);
	Base.StartServerSeconds = Now;
	Base.Rate = Rate;
}

void UMantleSlotClipAnimInstance::PlayOverlay(const FMantleSlotClipPlay& Play, const FName Bone, const double BlendIn, const double BlendOut)
{
	// A new overlay over one still showing fades from the pose on show, not from the new clip at the old weight.
	if (Overlay.IsValid() && OverlayWeight > 0.0f)
	{
		++OverlayHoldSerial;
		OverlayHeldAlpha = 0.0f;
	}
	else
	{
		OverlayHeldAlpha = 1.0f;
	}
	Overlay = Play;
	OverlayBone = Bone;
	bOverlayStopping = false;
	OverlayInSeconds = BlendIn >= 0.0 ? FMantleSlotBlend::Clamp(BlendIn) : MantleSlotClipPrivate::OverlayBlendSeconds;
	OverlayOutSeconds = BlendOut >= 0.0 ? FMantleSlotBlend::Clamp(BlendOut) : MantleSlotClipPrivate::OverlayBlendSeconds;
	if (OverlayWeight <= 0.0f)
	{
		OverlayWeight = 0.001f;
	}
}

void UMantleSlotClipAnimInstance::StopOverlay(const double BlendOut)
{
	bOverlayStopping = true;
	if (BlendOut >= 0.0)
	{
		OverlayOutSeconds = FMantleSlotBlend::Clamp(BlendOut);
	}
}

float UMantleSlotClipAnimInstance::GetBaseTime() const
{
	return Base.TimeAt(GetServerSeconds());
}

double UMantleSlotClipAnimInstance::GetServerSeconds() const
{
	if (TimeSource)
	{
		return TimeSource();
	}
	const UWorld* World = GetWorld();
	if (!World)
	{
		return 0.0;
	}
	if (const AGameStateBase* GameState = World->GetGameState())
	{
		return GameState->GetServerWorldTimeSeconds();
	}
	return World->GetTimeSeconds();
}

void UMantleSlotClipAnimInstance::NativeUpdateAnimation(const float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	if (BlendAlpha < 1.0f)
	{
		BlendAlpha = FMantleSlotBlend::Advance(BlendAlpha, DeltaSeconds, BaseBlendSeconds);
		if (BlendAlpha >= 1.0f)
		{
			Previous = FMantleSlotClipPlay();
		}
	}
	const double Now = GetServerSeconds();
	if (Overlay.IsValid())
	{
		const bool bDone = Overlay.HasEnded(Now);
		const bool bFadingOut = bOverlayStopping || bDone;
		const float Seconds = bFadingOut ? OverlayOutSeconds : OverlayInSeconds;
		const float Step = Seconds <= 0.0f ? 1.0f : DeltaSeconds / Seconds;
		OverlayHeldAlpha = FMantleSlotBlend::Advance(OverlayHeldAlpha, DeltaSeconds, OverlayInSeconds);
		OverlayWeight = bFadingOut ? FMath::Max(0.0f, OverlayWeight - Step) : FMath::Min(1.0f, OverlayWeight + Step);
		if (OverlayWeight <= 0.0f && (bOverlayStopping || bDone))
		{
			Overlay = FMantleSlotClipPlay();
			OverlayWeight = 0.0f;
			bOverlayStopping = false;
		}
	}
	FireFootsteps(Now);
}

void UMantleSlotClipAnimInstance::FireFootsteps(const double ServerSeconds)
{
	if (!Base.IsValid() || !OnFootstep.IsBound())
	{
		LastBaseTime = Base.IsValid() ? Base.TimeAt(ServerSeconds) : -1.0f;
		return;
	}
	const float Time = Base.TimeAt(ServerSeconds);
	if (LastBaseClip != Base.Clip || LastBaseTime < 0.0f)
	{
		LastBaseClip = Base.Clip;
		LastBaseTime = Time;
		return;
	}
	const float Length = Base.Clip->GetDuration();
	const float From = LastBaseTime;
	LastBaseTime = Time;
	for (const FMantleAnimClipEvent& Event : Base.Clip->Events)
	{
		const bool bFootstep = Event.Name == FName(TEXT("footstep_l")) || Event.Name == FName(TEXT("footstep_r"));
		if (!bFootstep)
		{
			continue;
		}
		if (Length > 0.0f && MantleClipEventCrossed(Event.Time, From, Time, Base.LoopStart))
		{
			OnFootstep.Broadcast(Event.Name);
		}
	}
}

FAnimInstanceProxy* UMantleSlotClipAnimInstance::CreateAnimInstanceProxy()
{
	return new MantleSlotClipPrivate::FSlotClipProxy(this);
}

void UMantleSlotClipAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
	delete InProxy;
}
