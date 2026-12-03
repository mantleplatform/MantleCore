// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "MantleAnimClipWriter.h"
#include "ReferenceSkeleton.h"

class FMantleAvatarContract;
class UAnimSequence;
class USkeletalMesh;

/**
 * #326: one slot of a Custom avatar's movement set. A creator tags clips with these; the game plays the slot's clip when the
 * avatar does what the slot names, and (by slot name alone, no flag in the document) loops it or plays it once.
 */
struct MANTLEEDITOR_API FMantleCustomSlot
{
	FName Name;

	/** The words the creator sees. */
	FText Label;

	/** What the clip is for, one plain sentence. */
	FText Hint;

	/** The most clips the slot holds: 1 for most, 4 for hit, death and fidget, 8 for attack and emote. */
	int32 MaxClips = 1;

	/** Idle, walk, run, jump, fall and land: without a clip in each of them the avatar is refused. */
	bool bRequired = false;

	/** Looped by the game (the list in mantle's status/step1.md); every other slot plays once. */
	bool bLoops = false;

	/** A move across the floor, so a speed (cm/s) means something for it: walk, run, sprint, crouch_walk, swim, walk_left/right/back. */
	bool bLocomotion = false;

	/** The air time of a jump: its baked height is taken out (jump, fall, land). */
	bool bAirborne = false;
};

/**
 * #326 Custom avatars (the plugin side): the slot table, the size rule, the clips' conversion and the document the library item
 * names. Everything here is pure or reads only the assets it is given, so the tests run it without the panel.
 */
class MANTLEEDITOR_API FMantleCustomAvatar
{
public:
	/** The document's format string. */
	static const TCHAR* DocumentFormat() { return TEXT("mantle.customavatar/1"); }

	/** The library item kind and avatarStorage kind (#296), and the cook kind of the document. */
	static const TCHAR* LibraryKind() { return TEXT("customAvatar"); }
	static const TCHAR* CookKind() { return TEXT("customavatar"); }

	/** Every slot, in the order the list shows them (required first). */
	static const TArray<FMantleCustomSlot>& Slots();
	static const FMantleCustomSlot* FindSlot(FName Name);

	/** Marker names a clip may carry (limits.json contentLimits.emote events), at most this many per clip. */
	static bool IsMarkerAllowed(const FString& Name);
	static constexpr int32 MaxMarkersPerClip = 64;

	/** Extras are named [a-z0-9_]{1,32} and may not be a slot's name. */
	static bool IsExtraNameValid(const FString& Name);

	/** The 250 cm box (x, y and z) a Custom avatar fits at its chosen size. */
	static constexpr double MaxBoxCm = 250.0;

	/**
	 * The uniform scale that takes a body with these bind-pose Extents (cm) to ChosenHeightCm tall (ChosenHeightCm <= 0 keeps its
	 * own size), then shrinks it further, if it needs, so no side is longer than BoxCm. 1 for extents that are not positive numbers.
	 * Pure (tested).
	 */
	static double ScaleFor(const FVector& Extents, double ChosenHeightCm, double BoxCm = MaxBoxCm);

	/** The slot an animation named AssetName most likely is for (whole-word match on the slot's words); NAME_None when none. Pure (tested). */
	static FName GuessSlot(const FString& AssetName);

	/** Whether Sequence was made for Mesh's skeleton: the hash of its skeleton's bone table (FMantleSkeletonHash) equals the body's, which the version check also demands. */
	static bool SkeletonMatches(const UAnimSequence& Sequence, const USkeletalMesh& Mesh);

	/** What auto-find found for a body: candidates by slot (shortest name first), and animations on its skeleton that no slot's words matched. */
	struct FFound
	{
		TMap<FName, TArray<FAssetData>> BySlot;
		TArray<FAssetData> Unmatched;
	};

	/** Every animation sequence in the project made for Mesh's skeleton (asset registry; the skeleton hash is checked when one is picked), sorted into slots by name (GuessSlot). */
	static FFound AutoFind(const USkeletalMesh& Mesh);

	/** What AutoPick chose: each slot's clips (at most the slot's count, the skeleton hash checked), and the names of the animations it left out. */
	struct FPicked
	{
		TArray<TPair<FName, TArray<FSoftObjectPath>>> Slots;
		TArray<FString> Left;
	};

	/** AutoFind, then the first clips of each slot that were made for Mesh's exact skeleton; a name a slot has no room for, or that matches none, goes in Left. */
	static FPicked AutoPick(const USkeletalMesh& Mesh);

	/** The name an animation would have as an extra clip: lower case, non-letters and digits as "_", at most 32 characters; empty when nothing is left. */
	static FString ExtraNameFor(const FString& AssetName);

	// ---- the clips ----

	/** What converting one clip needs to know. */
	struct FClipRequest
	{
		const UAnimSequence* Sequence = nullptr;
		/** The converted avatar body the clip is sampled on. */
		const USkeletalMesh* Mesh = nullptr;
		FName Slot;
		/** The scale the size step applied to the body (the clip's translations are scaled by it). */
		double Scale = 1.0;
		/** The Z the body was scaled about (its feet, before the scale): the root's keys move with its reference, by FeetZ * (1 - Scale) up. */
		double FeetZ = 0.0;
		/** The standing height of the pelvis (up axis, cm, at the body's size) a jump, fall or land clip returns to; unset reads it from the body's reference pose. */
		TOptional<double> StandingUpCm;
		/** Markers (name, seconds) added after the notifies are read, under the same names and limit (a script that cannot name a notify gives them). */
		TArray<TPair<FString, float>> ExtraMarkers;
		/** An attack: with no impact marker typed or made by a notify, one is put where AutoImpact finds the blow. */
		bool bAutoImpact = false;
	};

	/** The per-clip and total limits (limits.json), from the contract. */
	struct FLimits
	{
		double MaxClipSeconds = 60.0;
		double MaxClipFrameRate = 60.0;
		int64 MaxClipBytes = 8388608;
		int64 MaxTotalBytes = 134217728;
		int32 MaxClips = 55;
		int32 MaxBones = 256;
		static FLimits FromContract(const FMantleAvatarContract& Contract);
	};

	/** One clip, converted. */
	struct FClipResult
	{
		FMantleAnimClipData Clip;
		TArray<uint8> Bytes;

		/** The frame rate it was finally sampled at (lowered from the source's to fit the limits when needed). */
		float FrameRate = 30.0f;

		/** The speed measured from the root's travel before it was taken out (cm/s at the body's size), when there was any. */
		TOptional<double> SpeedCmS;

		/** The pelvis rise (cm) removed from a jump, fall or land clip; 0 for other slots or none found. */
		double RemovedRiseCm = 0.0;

		/** Plain-words notes for the creator: root motion removed, rate lowered, markers dropped. */
		TArray<FString> Notes;

		/** Where an attack's impact marker came from ("typed", "from notify Hit", "auto: fastest swing", ...); empty for a clip with none. */
		FString ImpactSource;
	};

	/**
	 * Samples the request's clip on the body and converts it: the markers from its notifies, its translations scaled, the speed
	 * measured, the root's travel taken out, a jump, fall or land's baked height removed, translations at the reference dropped, then
	 * MAN1 bytes. A clip over Limits' size is sampled again at 30, 20 and 15 fps (never shortened) before it is refused. False with
	 * OutError in plain words when it cannot be made or still does not fit.
	 */
	static bool ConvertClip(const FClipRequest& Request, const FLimits& Limits, FClipResult& OutResult, FString& OutError);

	// The steps ConvertClip takes, public so the tests can run them on a clip they build.

	/** Multiplies every translation key by K. Pure (tested). */
	static void ScaleTranslations(FMantleAnimClipData& Clip, double K);

	/**
	 * The distance (cm) the clip's first bone travels across the floor: its largest horizontal distance from its first key; 0 when
	 * it has no translation keys. Pure (tested).
	 */
	static double MeasureRootTravelCm(const FMantleAnimClipData& Clip, FName Root);

	/** The height bone of Mesh (HeightBone) by name, and the direction "up" is in the space its translation keys are in; false for a mesh with no bones. */
	static bool HeightBoneOf(const USkeletalMesh& Mesh, FName& OutBone, FVector& OutUp);

	/**
	 * The bone that carries a body's height (the pelvis): the child of bone 0 whose subtree holds the most bones when it holds at
	 * least half of the skeleton, else bone 0 itself. INDEX_NONE for no bones. Pure (tested).
	 */
	static int32 HeightBone(TConstArrayView<int32> Parents);

	/**
	 * Takes the part of the height bone's up-axis position that is above StandingUpCm out of every key (a rise baked into a jump's
	 * pelvis), the lowest it ever goes kept so a crouch stays. Up is UpAxis in the bone's parent space. Returns the largest rise
	 * removed (cm); 0 when none. Pure (tested).
	 */
	static double RemoveBakedHeight(FMantleAnimClipData& Clip, FName HeightBone, const FVector& UpAxis, double StandingUpCm);

	/** The mean of the height bone's position on UpAxis over the clip (cm); unset when the bone has no translation keys. Pure (tested). */
	static TOptional<double> MeanUpCm(const FMantleAnimClipData& Clip, FName HeightBone, const FVector& UpAxis);

	/**
	 * For a rig whose root is its hips: takes the straight-line drift across the floor (first key to last, perpendicular to Up) out of
	 * Bone's keys, so the clip plays on the spot but keeps its sway. Returns the drift (cm). Pure (tested).
	 */
	static double RemoveHorizontalDrift(FMantleAnimClipData& Clip, FName Bone, const FVector& Up);

	/**
	 * Makes sure each of Bones has a rotation and a translation key in Clip (its reference ones when SampleOnMesh left them out as being at
	 * the reference), so a move of the root onto its children (MoveRootOntoChildren) reaches them. DropReferencePose takes the ones that
	 * stay at the reference out again.
	 */
	static void EnsureKeys(FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference, TConstArrayView<FName> Bones);

	/**
	 * Drops a translation that never leaves its bone's reference translation (0.01 cm) and then a whole track that also never
	 * leaves its reference rotation, as SampleOnMesh does, but against the converted (scaled) body. Pure (tested).
	 */
	static void DropReferencePose(FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference);

	/** Reads the allowed markers from the sequence's notifies into the clip; the names it dropped go in OutDropped. */
	static void ReadMarkers(const UAnimSequence& Sequence, FMantleAnimClipData& Clip, TArray<FString>& OutDropped);

	/**
	 * Adds markers a creator typed (name, seconds), clamped to the clip's length, under the same names and limit as the notifies. A typed
	 * "impact" replaces the impact the clip's own notify made. Names not allowed go to OutDropped. Pure (tested).
	 */
	static void ApplyExtraMarkers(FMantleAnimClipData& Clip, TConstArrayView<TPair<FString, float>> Markers, TArray<FString>& OutDropped);

	/** When a blow lands, and where that number came from ("from notify Hit", "from curve Damage", "auto: fastest swing", "auto: 40%", "typed"). */
	struct FImpactFound
	{
		double Seconds = 0.0;
		FString Source;
	};

	/** Whether an animation notify or curve name says a blow lands: it contains hit, impact, damage, strike or attack_hit, in any case. Pure (tested). */
	static bool IsImpactName(const FString& Name);

	/**
	 * The time a clip says its blow lands: the first notify (a notify state counts from its start) or, else, curve whose name IsImpactName
	 * (a curve from where it first reaches half its peak). Unset when the clip has none.
	 */
	static TOptional<FImpactFound> FindImpactIn(const UAnimSequence& Sequence);

	/**
	 * The time the fastest-moving end bone is at its peak speed: the hands and feet when the body has them, else the leaf bone
	 * farthest from the root, in the model's space, from the local keys (a missing translation key is the reference pose's). Unset when
	 * no bone moves or there is nothing to measure. Pure on the clip and the reference skeleton (tested).
	 */
	static TOptional<double> FastestSwingSeconds(const FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference);

	/** The impact for a clip: what it says (FindImpactIn), else the fastest swing, else 40% of its length. */
	static FImpactFound AutoImpact(const UAnimSequence& Sequence, const FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference);

	// ---- the document ----

	/** One slot's clips, by their uploaded ids, in the order the creator gave them. */
	struct FDocumentSlot
	{
		FName Slot;
		TArray<FString> ClipIds;
	};

	struct FDocumentExtra
	{
		FString Name;
		FString ClipId;
	};

	struct FDocument
	{
		FString MeshId;
		TArray<FString> MaterialIds;
		TArray<FDocumentSlot> Clips;
		TArray<FDocumentExtra> Extras;
		TMap<FName, double> Speeds;
		FName EyeBone;
		FName HeadBone;
		FName JawBone;
		FName UpperBodyBone;
	};

	/** The document's JSON text (compact; slots in table order, extras in the order given). */
	static FString WriteDocument(const FDocument& Document);

	/**
	 * Why a movement set cannot be published, in plain words, one line each; empty when it can: a required slot without a clip, a slot
	 * over its count, a bad extra name or one named like a slot, more clips than Limits.MaxClips. ClipCount counts slots' clips and extras.
	 */
	static TArray<FString> CheckSet(const TMap<FName, int32>& ClipsPerSlot, const TArray<FString>& ExtraNames, const FLimits& Limits);

	/**
	 * Why a converted body cannot be a Custom avatar, in plain words; empty when it can: over the bone, triangle, section or texture
	 * limits, or outside the box. Reads the mesh's LOD 0.
	 */
	static TArray<FString> CheckBody(const USkeletalMesh& Mesh, const FMantleAvatarContract& Contract);
};
