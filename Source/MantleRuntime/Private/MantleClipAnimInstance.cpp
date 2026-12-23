// Copyright Joshua Eger. All Rights Reserved.
#include "MantleClipAnimInstance.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNodeBase.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "MantleAnimClip.h"
#include "MantleClipSampling.h"
#include "MantleCustomAvatarLibrary.h"
#include "MantleSlotClipAnimInstance.h"

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleClipAnimInstancePrivate
{
	/**
	 * The one node of UMantleClipAnimInstance: the clip and its time are copied from the instance on
	 * the game thread (PreUpdate), and the pose is sampled on the worker (Evaluate) with the tracks bound to
	 * compact bones once per (clip, bone container).
	 */
	struct FMantleClipAnimProxy : public FAnimInstanceProxy
	{
		explicit FMantleClipAnimProxy(UAnimInstance* InInstance)
			: FAnimInstanceProxy(InInstance)
		{
		}

		virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override
		{
			FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
			const UMantleClipAnimInstance* Instance = Cast<UMantleClipAnimInstance>(InAnimInstance);
			Clip = Instance ? Instance->GetClip() : nullptr;
			Time = Instance && Clip.IsValid() ? Instance->GetClipTime() : 0.0f;
			bApplyRootTranslation = !Instance || Instance->GetApplyRootTranslation();
		}

		virtual bool Evaluate(FPoseContext& Output) override
		{
			Output.ResetToRefPose();
			if (!Clip.IsValid())
			{
				return true;
			}
			Bound.Bind(Clip, Output.Pose.GetBoneContainer());
			MantleClipSampling::SampleInto(Bound, Time, Output.Pose, 1.0f, nullptr, bApplyRootTranslation);
			return true;
		}

	private:
		TSharedPtr<const FMantleAnimClip> Clip;
		float Time = 0.0f;
		/** Copied from the instance each update (an NPC's body keeps its root on the capsule). */
		bool bApplyRootTranslation = true;
		MantleClipSampling::FBoundTracks Bound;
	};
}

float FMantleClipPlayback::TimeAt(const double ServerSeconds, const float Duration) const
{
	return MantleClipSecondsAt(ServerSeconds, Duration, StartServerSeconds, StartOffset, PlayRate, bLoop, LoopStart);
}

void UMantleClipAnimInstance::SetClip(TSharedPtr<const FMantleAnimClip> InClip, const FMantleClipPlayback& InPlayback)
{
	Clip = MoveTemp(InClip);
	Playback = InPlayback;
	Playback.LoopStart = Clip.IsValid() ? FMantleLoadedCustomAvatar::MarkerTime(*Clip, FName(TEXT("loop_start"))) : -1.0f;
}

double UMantleClipAnimInstance::GetServerSeconds() const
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

float UMantleClipAnimInstance::GetClipTime() const
{
	return Clip.IsValid() ? Playback.TimeAt(GetServerSeconds(), Clip->GetDuration()) : 0.0f;
}

TSharedPtr<const FMantleAnimClip> UMantleClipAnimInstance::ReadEmoteClipFile(const FString& FilePath, FString& OutError)
{
	FMantleAnimClipReadResult Read = FMantleAnimClipReader::ReadFromFile(FilePath);
	if (!Read.bSuccess)
	{
		OutError = Read.Error;
		return nullptr;
	}
	if (Read.Clip.HasSkeleton())
	{
		OutError = TEXT("it is a place clip, not an emote on the UEFN skeleton");
		return nullptr;
	}
	return MakeShared<FMantleAnimClip>(MoveTemp(Read.Clip));
}

FAnimInstanceProxy* UMantleClipAnimInstance::CreateAnimInstanceProxy()
{
	return new MantleClipAnimInstancePrivate::FMantleClipAnimProxy(this);
}

void UMantleClipAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
	delete InProxy;
}
