// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "SMantleClipSlots.h"
#include "UObject/StrongObjectPtr.h"

class UAnimSequence;
struct FMantleBuilderPoint;
class UMantleWeaponSource;
class USkeletalMesh;

/**
 * Build an item's Animations screen (mantle #333 P2): the shared Clips control's four slots (Hold, Use, Equip, Put away) bound to the
 * source's clip fields, what is wrong with a picked clip, and the preview of a clip as Mantle will play it.
 */
struct FMantleItemClips
{
	/** The four slots, each optional and holding one clip, retargeted to Mantle's character. */
	static TSharedRef<FMantleClipSlotsModel> MakeModel();

	/** The model's clips from the source's fields. Does not call OnChanged. */
	static void ReadSource(FMantleClipSlotsModel& Model, const UMantleWeaponSource& Source);

	/** The source's fields from the model's clips. */
	static void WriteSource(const FMantleClipSlotsModel& Model, UMantleWeaponSource& Source);

	/** Why the picked clips cannot be published (a skeleton Mantle cannot retarget, a clip over the limits), one sentence per line; empty when fine. */
	static FString Problems(const FMantleClipSlotsModel& Model);

	/**
	 * Clip as it plays on every player: a UEFN clip on a UEFN body as it is, a MetaHuman, UE5 or UE4 Mannequin clip retargeted onto the
	 * built-in UEFN mannequin (the copy lives in Kept until the next preview). InOutBody becomes the body it plays on. Null with OutError,
	 * a sentence for the creator, when it cannot be shown. Game thread.
	 */
	static UAnimSequence* MakePreview(UAnimSequence* Clip, USkeletalMesh*& InOutBody, TStrongObjectPtr<UAnimSequence>& Kept, FString& OutError);

	/**
	 * The grip the creator moved themself, the last of the name; null while it is the builder's guess. A consumable's and a usable item's
	 * document has a grip only then: without one the game holds the item at its default (MantleHandAttach::DefaultGripInMesh).
	 */
	static const FMantleBuilderPoint* PlacedGrip(const TArray<FMantleBuilderPoint>& Points);

	/**
	 * The creator's model as Body holds it in the preview: its grip (placed, or the default) in the palm of the left hand, placed as the game places it
	 * (MantleHandAttach::FindPalm), at the fitted size and direction the export bakes in. Holds nothing without a model, a body or a grip point.
	 * The model must stay alive while it is held. Game thread.
	 */
	static FMantlePreviewHeldItem HeldItem(const UMantleWeaponSource& Source, UObject* Model, const USkeletalMesh* Body);
};
