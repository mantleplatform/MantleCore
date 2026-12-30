// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "MantleSlotClipAnimInstance.generated.h"

struct FCompactPose;
struct FMantleAnimClip;
class USkeletalMeshComponent;

/** One clip playing: which, when it started on the server clock, how fast, whether it loops. */
struct MANTLERUNTIME_API FMantleSlotClipPlay
{
	TSharedPtr<const FMantleAnimClip> Clip;

	bool bLoop = true;

	/** Clip seconds per server second. */
	double Rate = 1.0;

	/** The server time this started, and the seconds into the clip then (a late joiner starts in phase from these). */
	double StartServerSeconds = 0.0;
	double StartOffset = 0.0;

	/** loop_start: where a loop wraps back to (seconds); negative: the start. */
	float LoopStart = -1.0f;

	/** The hands do nothing in it: they are at rest (IMantleClipHands) rather than as the clip has them. Never set for a creator's own clip. */
	bool bRestHands = false;

	/** Seconds into the clip at ServerSeconds: looped (past LoopStart once the first pass is done) or clamped to the last frame. */
	float TimeAt(double ServerSeconds) const;

	bool IsValid() const { return Clip.IsValid(); }

	/** Whether a one-shot has played to its end at ServerSeconds. */
	bool HasEnded(double ServerSeconds) const;
};

/**
 * Seconds into a clip of Duration at ServerSeconds, the one rule both clip players follow: StartOffset + (ServerSeconds - StartServerSeconds) x Rate,
 * the first frame held while the clock is behind the start, a loop wrapped (back to LoopStart once past the end, when it is inside the clip), a one-shot
 * clamped to its last frame.
 */
MANTLERUNTIME_API float MantleClipSecondsAt(double ServerSeconds, float Duration, double StartServerSeconds, double StartOffset, double Rate, bool bLoop, float LoopStart);

/** Whether a clip that moved from From to Time (both MantleClipSecondsAt) passed EventTime. Time < From is a loop's wrap: the end, then from LoopStart. */
MANTLERUNTIME_API bool MantleClipEventCrossed(float EventTime, float From, float Time, float LoopStart);

/** A play of Clip for Slot (its looping rule and loop_start marker) starting at Start on the server clock. Shared by Custom players and NPCs. */
MANTLERUNTIME_API FMantleSlotClipPlay MakeSlotClipPlay(const TSharedPtr<const FMantleAnimClip>& Clip, FName Slot, double Start, double Rate);

/**
 * How long the clip player fades between clips (#326 step 9B, #333's BlendIn and BlendOut): a duration in seconds, 0 (switch at once) to 2, and 0.2 when a caller
 * names none (a negative number). Pure, so a test drives it.
 */
struct FMantleSlotBlend
{
	static constexpr float DefaultSeconds = 0.2f;
	static constexpr float MaxSeconds = 2.0f;

	static float Clamp(const double Seconds)
	{
		return Seconds < 0.0 || !FMath::IsFinite(Seconds) ? DefaultSeconds : static_cast<float>(FMath::Min(Seconds, static_cast<double>(MaxSeconds)));
	}

	/** The blend's progress (0 to 1) after DeltaSeconds more of a fade lasting Seconds; a fade of no length is over at once. */
	static float Advance(const float Alpha, const float DeltaSeconds, const float Seconds)
	{
		return Seconds <= 0.0f ? 1.0f : FMath::Min(1.0f, Alpha + DeltaSeconds / Seconds);
	}
};

/** A footstep marker (footstep_l or footstep_r) the base clip crossed. */
DECLARE_MULTICAST_DELEGATE_OneParam(FMantleFootstepSignature, FName /*Marker*/);

/** The hands of a body whose clip leaves them at rest. The game module has the pose (FMantleClipRestingHands), this one only knows when. */
class IMantleClipHands
{
public:
	virtual ~IMantleClipHands() = default;
	/** Game thread, while nothing evaluates Body. */
	virtual void Update(const USkeletalMeshComponent& Body, bool bAtRest, double Seconds) = 0;
	/** Worker thread, on the finished pose. */
	virtual void Apply(FCompactPose& Pose) const = 0;
};

/**
 * The one clip player for every Custom body and every NPC body (#326, Joshua December 1): it plays MAN1 clips straight
 * on a skeletal mesh, samples with FMantleAnimClip::SampleTrack like UMantleClipAnimInstance and the driver's AnimNode_MantleClip,
 * crossfades two clips over 0.2 s, and plays an optional overlay (an attack or a hit) on one bone and its children, over the
 * base clip, so feet do not slide while a body moves. Root translation is never applied: the capsule carries the body.
 *
 * Time comes from the server's clock (as UMantleClipAnimInstance does), so a clip started with a server start time is in phase on
 * every machine however late it hears of it. The class decides nothing about what to play: the character or NPC presenter picks
 * a slot and calls Play. footstep_l and footstep_r markers the base clip crosses are reported through OnFootstep (a local sound
 * and dust). Gameplay events (impact, ClipEnded) never come from here: the server times those from stored lengths.
 */
UCLASS(Transient, NotBlueprintable)
class MANTLERUNTIME_API UMantleSlotClipAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/** Plays Base, fading out of what played before over FMantleCustomAvatarSlots::BlendSeconds. The same looping clip again only changes the rate, unless bForceRestart (a script's clip, which brings its own start time). */
	void PlayBase(const FMantleSlotClipPlay& Play, bool bForceRestart = false, double BlendSeconds = -1.0);

	/** Changes the base clip's rate without a jump (the phase is kept). */
	void SetBaseRate(double Rate);

	/** Plays Play on Bone and its children over the base clip; fades in and out over 0.1 s. */
	void PlayOverlay(const FMantleSlotClipPlay& Play, FName Bone, double BlendIn = -1.0, double BlendOut = -1.0);
	void StopOverlay(double BlendOut = -1.0);

	/**
	 * #326 step 6: two small turns put on top of the clips, each only while its bone is named and the bone exists. The jaw's is a rotation in the bone's own frame
	 * (voice opens the mouth); the head's is a rotation in mesh space about the head (a look at someone). The character works them out each frame.
	 */
	void SetJawTurn(FName Bone, const FQuat& LocalDelta) { JawBone = Bone; JawDelta = LocalDelta; }
	void SetHeadTurn(FName Bone, const FQuat& MeshDelta) { HeadBone = Bone; HeadDelta = MeshDelta; }
	FName GetJawBone() const { return JawBone; }
	const FQuat& GetJawDelta() const { return JawDelta; }
	FName GetHeadBone() const { return HeadBone; }
	const FQuat& GetHeadDelta() const { return HeadDelta; }

	/** Who poses the hands of a clip that leaves them at rest (FMantleSlotClipPlay::bRestHands). None: every clip has its own hands. */
	void SetHands(TSharedPtr<IMantleClipHands> InHands) { Hands = MoveTemp(InHands); }
	const TSharedPtr<IMantleClipHands>& GetHands() const { return Hands; }

	const FMantleSlotClipPlay& GetBase() const { return Base; }
	const FMantleSlotClipPlay& GetOverlay() const { return Overlay; }
	bool IsOverlayPlaying() const { return Overlay.IsValid() && OverlayWeight > 0.0f; }

	/** Seconds into the base clip now (0 without one). */
	float GetBaseTime() const;

	/** Replaces the clock; an unset function restores the world's server time. */
	void SetTimeSource(TFunction<double()> InTimeSource) { TimeSource = MoveTemp(InTimeSource); }
	double GetServerSeconds() const;

	/** footstep_l or footstep_r crossed by the base clip. Game thread. */
	FMantleFootstepSignature OnFootstep;

	// Read by the proxy on the game thread.
	const FMantleSlotClipPlay& GetPrevious() const { return Previous; }
	float GetBlendAlpha() const { return BlendAlpha; }
	float GetOverlayWeight() const { return OverlayWeight; }
	bool IsBaseFadingFromHeld() const { return bBaseFromHeld && BlendAlpha < 1.0f; }
	uint32 GetBaseHoldSerial() const { return BaseHoldSerial; }
	uint32 GetOverlayHoldSerial() const { return OverlayHoldSerial; }
	float GetOverlayHeldAlpha() const { return OverlayHeldAlpha; }
	FName GetOverlayBone() const { return OverlayBone; }

protected:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;

private:
	void FireFootsteps(double ServerSeconds);

	FMantleSlotClipPlay Base;
	FMantleSlotClipPlay Previous;
	/** 0 shows the previous clip, 1 the base clip. */
	float BlendAlpha = 1.0f;

	/** A fade that starts in the middle of another goes from the pose on show: the proxy holds it when a serial changes. */
	bool bBaseFromHeld = false;
	uint32 BaseHoldSerial = 0;
	uint32 OverlayHoldSerial = 0;
	float OverlayHeldAlpha = 1.0f;

	/** How long the fade into the base clip takes (FMantleSlotBlend), and the overlay's fades in and out (0.1 s unless the caller named them). */
	float BaseBlendSeconds = FMantleSlotBlend::DefaultSeconds;
	float OverlayInSeconds = 0.1f;
	float OverlayOutSeconds = 0.1f;

	FMantleSlotClipPlay Overlay;
	FName OverlayBone;
	float OverlayWeight = 0.0f;
	bool bOverlayStopping = false;

	FName JawBone;
	FQuat JawDelta = FQuat::Identity;
	FName HeadBone;
	FQuat HeadDelta = FQuat::Identity;

	TSharedPtr<IMantleClipHands> Hands;

	TFunction<double()> TimeSource;
	float LastBaseTime = -1.0f;
	TSharedPtr<const FMantleAnimClip> LastBaseClip;
};
