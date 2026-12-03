// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
struct FMantleAnimClip;

/**
 * The Custom avatar's pure rules (#326): its document, the facts a dedicated server holds of it, the slot names and
 * their fallbacks, the capsule fitted to its body, and the ground-speed choices. No UObjects: usable on a dedicated
 * server, a client and in tests.
 */

/** Slot names and the rules the plugin's preview and the game share (step1.md "Looping by slot name"). */
struct MANTLERUNTIME_API FMantleCustomAvatarSlots
{
	/** idle, walk, run, jump, fall, land. */
	static const TArray<FName>& Required();

	/** Whether a slot's clip loops (idle, walk, ... fall); the others play once (death holds its last pose). extras: false. */
	static bool Loops(FName Slot);

	/** The slot to play when Slot has no clip (crouch_idle -> idle, sprint -> run, ...); NAME_None when there is none. */
	static FName FallbackOf(FName Slot);

	/** Whether a locomotion slot's clip is played faster or slower with the ground speed (walk, run, sprint, crouch_walk, the side steps, swim). */
	static bool MatchesSpeed(FName Slot);

	/** A slot name with an optional ":index" ("attack:2"): the slot, and the index (INDEX_NONE for none). */
	static FName SplitIndex(const FString& Name, int32& OutIndex);

	/** Above this ground speed (cm/s) a clip with no measured speed switches from walk to run. */
	static constexpr float RunAboveSpeed = 275.0f;

	/** Below this speed (cm/s) a body idles. */
	static constexpr float IdleBelowSpeed = 10.0f;

	/** The crossfade between two clips, seconds. */
	static constexpr float BlendSeconds = 0.2f;
};

/** The body's fitted capsule, cm. */
struct MANTLERUNTIME_API FMantleCustomCapsule
{
	float HalfHeight = 0.0f;
	float Radius = 0.0f;

	/** Where the body mesh's origin sits relative to the driver mesh (the driver hangs DriverHangs below the capsule's centre). */
	float BodyOffsetZ = 0.0f;

	bool IsValid() const { return HalfHeight > 0.0f && Radius > 0.0f; }

	/** half-height = height / 2, radius = narrower side / 2 capped at the half-height, both at least 15 cm (Fable, step 1). */
	static FMantleCustomCapsule Fit(const FVector3f& Min, const FVector3f& Max, float DriverHangs);

	/**
	 * Step 6: how far back and how high a third-person camera sits compared with a human's: this capsule's height over the default capsule's,
	 * kept between 0.35 and 3 so a mouse-sized or a house-sized creature still has a usable view.
	 */
	static float CameraScale(float HalfHeight, float DefaultHalfHeight);

	/** The step height a Custom body may climb: the engine's own, but never more than the half-height. */
	float ClampStepHeight(float StepHeight) const { return FMath::Min(StepHeight, HalfHeight); }
};

/** The document a version's primary asset is ("mantle.customavatar/1", plain JSON; backend/internal/cook/customavatar.go). */
struct MANTLERUNTIME_API FMantleCustomAvatarDoc
{
	FString Mesh;
	TArray<FString> Materials;
	TMap<FName, TArray<FString>> Clips;
	TMap<FName, FString> Extras;
	TMap<FName, float> Speeds;
	FName EyeBone;
	FName HeadBone;
	FName JawBone;
	FName UpperBodyBone;

	/** Reads and checks the shape. False with the reason. */
	static bool Read(TConstArrayView<uint8> Bytes, FMantleCustomAvatarDoc& OutDoc, FString& OutError);
	static bool FromJson(const FJsonObject& Root, FMantleCustomAvatarDoc& OutDoc, FString& OutError);

	/** Every asset id the document names: the body, its materials and every clip, each once. */
	TArray<FString> NamedIds() const;
};

/** One clip as a dedicated server knows it: its length and marker times, no keys. */
struct MANTLERUNTIME_API FMantleCustomClipFact
{
	FString Asset;
	float DurationSeconds = 0.0f;
	/** footstep_l, footstep_r, impact, loop_start with their times, sorted. */
	TArray<TPair<FName, float>> Markers;

	/** The first marker of that name, or a negative number. */
	float MarkerTime(FName Name) const;
};

/** One clip of an animation pack (#333): the name scripts play it by ("<pack>/<name>"), its asset, the skeleton it was made on, length and markers. */
struct MANTLERUNTIME_API FMantleAnimPackClipFact : public FMantleCustomClipFact
{
	FString Name;
	FString Skeleton;
};

/**
 * What the backend's check route and owner resolve answer for an animation pack version (#333 G10, cook.AnimPackFacts): its clips in the
 * document's order. A dedicated server times a pack clip from these and loads none.
 */
struct MANTLERUNTIME_API FMantleAnimPackFacts
{
	FString Document;
	TArray<FMantleAnimPackClipFact> Clips;

	/** {document, clips: [{name, asset, skeleton, durationSeconds, markers?}]}; false with a reason when a clip lacks any of them. */
	static bool FromJson(const FJsonObject& Facts, FMantleAnimPackFacts& OutFacts, FString& OutError);

	/** The clip named Name (names are unique ignoring case), or null. */
	const FMantleAnimPackClipFact* Find(const FString& Name) const;
};

/**
 * What the backend's check route and owner resolve answer for a Custom avatar version (cook.CustomAvatarFacts): enough for a
 * dedicated server to size the capsule and time ClipEnded and impact without loading a clip.
 */
struct MANTLERUNTIME_API FMantleCustomAvatarFacts
{
	FString Document;
	FString Mesh;
	FString Skeleton;
	FVector3f Min = FVector3f::ZeroVector;
	FVector3f Max = FVector3f::ZeroVector;
	TMap<FName, TArray<FMantleCustomClipFact>> Slots;
	TMap<FName, FMantleCustomClipFact> Extras;
	TMap<FName, float> Speeds;
	FName UpperBodyBone;

	static bool FromJson(const FJsonObject& Facts, FMantleCustomAvatarFacts& OutFacts, FString& OutError);

	/** The capsule this body fits, DriverHangs the driver mesh's depth under the capsule's centre. */
	FMantleCustomCapsule Capsule(float DriverHangs) const { return FMantleCustomCapsule::Fit(Min, Max, DriverHangs); }

	/** Bounds checks the version already passed; the capsule and 250 cm box must be positive and finite. */
	bool IsUsable() const;

	/** How many clips a slot has (no fallbacks): the attack and hit clips an NPC cycles through. */
	int32 Count(FName Slot) const;

	/** The clip fact of "slot" or "slot:index" or an extra's name, with the slot fallbacks; null when there is none. */
	const FMantleCustomClipFact* Find(const FString& Name, FName* OutSlot = nullptr) const;
};

/**
 * Picks the locomotion slot from what a body does. Pure, so the server (which only needs the slot's clip length) and
 * the clients choose the same thing.
 */
struct MANTLERUNTIME_API FMantleCustomLocomotion
{
	float Speed = 0.0f;
	bool bFalling = false;
	bool bCrouched = false;
	bool bSwimming = false;
	bool bSeated = false;
	bool bSprinting = false;
	/** Signed ground-movement direction relative to the facing: 0 forward, 90 right, -90 left, 180 back. */
	float DirectionDegrees = 0.0f;
	bool bPlayer = false;

	/** The slot to play, NAME_None for none; Has says whether the avatar has a slot (Has itself applies the fallbacks). */
	FName ChooseSlot(const TFunctionRef<bool(FName)>& Has, float WalkSpeed, float RunSpeed) const;
};
