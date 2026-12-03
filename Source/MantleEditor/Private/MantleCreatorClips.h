// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceAssets.h"
#include "UObject/StrongObjectPtr.h"

class UAnimSequence;
class USkeletalMesh;
struct FMantleValidationIssue;

/**
 * One creator clip as it is uploaded (mantle #333): MAN1 bytes sampled over a mesh's bones (a place clip, with its skeleton
 * block), and what the checks and the notes need to say about it.
 */
struct FMantleCreatorClip
{
	TArray<uint8> Bytes;
	/** FMantleSha256::AssetHash of Bytes. */
	FString Hash;
	/** FMantleSkeletonHash of the mesh the clip was sampled over (the skeleton block's hash). */
	FString SkeletonHash;
	int32 Frames = 0;
	int32 Tracks = 0;
	int32 Bones = 0;
	double Seconds = 0.0;
	/** What was done, for the log and the creator's notes ("retargeted from ue5mannequin ..."). */
	FString Note;
};

/**
 * The shared conversion for a creator's own clips (usable items and consumables, mantle #333 P1; Custom avatars use the
 * own-mesh route). Pure editor code, no Slate.
 */
struct FMantleCreatorClips
{
	/**
	 * A clip made on the UEFN, MetaHuman, UE5 or UE4 Mannequin skeleton, as the UEFN clip Mantle plays on every player:
	 * a UEFN clip is sampled as it is; the others are retargeted to the UEFN mannequin the way emotes are
	 * (FMantleEmoteRetarget::RetargetAndUse); either way it is sampled over the UEFN mannequin's bones at the place clip
	 * rate (FMantleAnimClipWriter::SampleOnMesh) and encoded as a place clip. Any other skeleton is refused with OutError, a
	 * sentence for the creator. PickedBody: the body a retargeted clip is played on, when its own preview mesh says none.
	 * Game thread.
	 */
	static bool ConvertToUefn(UAnimSequence* Sequence, FMantleCreatorClip& Out, FString& OutError, USkeletalMesh* PickedBody = nullptr);

	/** A clip made for Mesh's own skeleton (Custom avatars), sampled over Mesh's bones as a place does. */
	static bool ConvertOnOwnMesh(const UAnimSequence* Sequence, const USkeletalMesh* Mesh, FMantleCreatorClip& Out, FString& OutError);

	/**
	 * Clip as it plays on every player, for a preview: a UEFN clip on a UEFN body as it is, a MetaHuman, UE5 or UE4 Mannequin clip
	 * retargeted onto the built-in UEFN mannequin (the copy lives in Kept until the next preview). InOutBody becomes the body it plays on.
	 * Null with OutError, a sentence for the creator, when it cannot be shown. Game thread.
	 */
	static UAnimSequence* MakePreview(UAnimSequence* Clip, USkeletalMesh*& InOutBody, TStrongObjectPtr<UAnimSequence>& Kept, FString& OutError);

	/**
	 * The place clip limits that a clip is checked against before it is converted (its length) and after (its cooked
	 * size and bone count). Appends to OutIssues; true when no error was added.
	 */
	static bool CheckClip(const FString& Name, const UAnimSequence* Sequence, const FMantleCreatorClip* Converted, const FMantlePlaceAssetLimits& Limits,
		TArray<FMantleValidationIssue>& OutIssues);

	/** All of one item's clips together: at most MaxItemClipBytes cooked. Appends an error to OutIssues when over; true when it fits. */
	static bool CheckItemTotal(TConstArrayView<const FMantleCreatorClip*> Clips, TArray<FMantleValidationIssue>& OutIssues);

	/** The slots of an item's `clips` block, in the order the Clips control shows them: hold, use, equip, putAway. */
	static TConstArrayView<const TCHAR*> ItemSlotNames();

	/** mantle #333: all of one item's clips together, cooked. */
	static constexpr int64 MaxItemClipBytes = 8 << 20;
};
