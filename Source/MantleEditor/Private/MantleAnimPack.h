// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleCreatorClips.h"

class UAnimSequence;
class USkeletalMesh;

/**
 * mantle #333 G10: an animation pack, a library item of kind animPack that holds named clips for any skeleton (a creator's own
 * rig as well as the UEFN mannequin). Its document lists {name, asset, skeleton}: asset is the uploaded animclip id, skeleton is
 * "uefn" for a clip converted to the UEFN mannequin, else the skeleton hash of the mesh the clip was sampled over. The clips are the
 * item's dependencies (at most MaxDependencies); the same item id takes a new version on republish. Pure editor code, no Slate.
 */
struct FMantleAnimPack
{
	static const TCHAR* DocumentFormat() { return TEXT("mantle.animpack/1"); }
	static const TCHAR* LibraryKind() { return TEXT("animPack"); }
	/** The asset kind the document is uploaded as (like a Custom avatar's "customavatar"). */
	static const TCHAR* DocumentKind() { return TEXT("animpack"); }

	/** The most clips a pack holds: an item's dependency limit (MaxDependencies). */
	static constexpr int32 MaxClips = 64;

	struct FEntry
	{
		FString Name;
		/** The uploaded animclip id. */
		FString AssetId;
		/** "uefn", or a skeleton hash (skel_...). */
		FString Skeleton;
	};

	/**
	 * One clip of a pack, converted. OwnMesh null: a clip made on the UEFN, MetaHuman, UE5 or UE4 Mannequin skeleton, as an item's clip
	 * is (FMantleCreatorClips::ConvertToUefn), and Skeleton is "uefn". OwnMesh given: sampled over that mesh's own bones
	 * (ConvertOnOwnMesh) and Skeleton is the clip's skeleton hash. OutSkeleton is the document's skeleton field.
	 */
	static bool ConvertClip(UAnimSequence* Sequence, USkeletalMesh* OwnMesh, FMantleCreatorClip& Out, FString& OutSkeleton, FString& OutError);

	/** A clip's name as the backend takes it (and scripts play it): a letter, then letters, digits or _, at most 64. */
	static bool IsNameValid(const FString& Name);

	/** A valid clip name made from an animation's asset name (lower case, other characters as _); "clip" when nothing is left. */
	static FString NameFrom(const FString& AssetName);

	/** Why a pack cannot be published, in plain words, one line each; empty when it can: no clips, over MaxClips, a missing, unusable or repeated name. */
	static TArray<FString> CheckPack(TConstArrayView<FString> Names);

	/**
	 * What a finished publish tells the creator. A place stores a pack in Avatar Storage on Mantle Place Settings (plain Storage
	 * refuses it), by hand: the Library window does not add packs.
	 */
	static FString PublishedMessage(const FString& Name, bool bPublic, int32 Version, const FString& ItemId);

	/** The document's JSON text (compact), the entries in the order given. */
	static FString WriteDocument(TConstArrayView<FEntry> Entries);
};
