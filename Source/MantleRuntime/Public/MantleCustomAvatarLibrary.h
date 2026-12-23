// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleCustomAvatar.h"

class FMantlePlaceAssets;
struct FMantleAnimClip;
struct FMantlePlaceAssetSettings;
class UMaterialInterface;
class USkeletalMesh;

/** One loaded Custom avatar version: its document, body, materials and clips, held while it is in use. */
struct MANTLERUNTIME_API FMantleLoadedCustomAvatar
{
	FString DocumentId;
	FMantleCustomAvatarDoc Doc;

	/** The set that built the parts; it holds them (FGCObject) for as long as this lives. */
	TSharedPtr<FMantlePlaceAssets> Set;

	/** The body on its own transient skeleton, and one material per slot (null where a slot has none). */
	TWeakObjectPtr<USkeletalMesh> Body;
	TArray<TWeakObjectPtr<UMaterialInterface>> Materials;

	/** Each slot's decoded clips in the creator's order, and each extra by name. */
	TMap<FName, TArray<TSharedPtr<const FMantleAnimClip>>> Slots;
	TMap<FName, TSharedPtr<const FMantleAnimClip>> Extras;

	/** The first marker time named Name on a clip (a footstep, impact...), negative when none. */
	static float MarkerTime(const FMantleAnimClip& Clip, FName Name);

	/** "slot", "slot:index" or an extra's name, with the slot fallbacks; null with no clip. OutSlot says which slot it came from. */
	TSharedPtr<const FMantleAnimClip> FindClip(const FString& Name, FName* OutSlot = nullptr) const;
	bool HasSlot(FName Slot) const;

	/** The facts the check route would give for this avatar, worked out from what loaded (a Test Locally run has no backend to ask). */
	TSharedRef<FMantleCustomAvatarFacts> ToFacts() const;
};

/**
 * Loads Custom avatars on first use (#326): given a document's asset id, reads the document, then the body, materials and clips it
 * names through an on-demand FMantlePlaceAssets set, and calls back once they are built. One load per document id however many
 * players or NPCs wear it. A dedicated server never loads one: it works from the version's facts.
 *
 * Game thread. The preview (Test Locally) supplies its own settings (a bundle resolver and store) with SetSettingsProvider.
 */
class MANTLERUNTIME_API FMantleCustomAvatarLibrary
{
public:
	static FMantleCustomAvatarLibrary& Get();

	/** The loaded avatar for a document id, or null while it loads or after it failed. */
	TSharedPtr<const FMantleLoadedCustomAvatar> Find(const FString& DocumentId) const;

	/** Seconds until a failed load may be tried again: 0 when it may now (or nothing failed). The wait doubles with each failure, 5 s to 5 minutes. */
	double SecondsUntilRetry(const FString& DocumentId) const;

	/** True when the last load of this document failed (OutError says why). */
	bool HasFailed(const FString& DocumentId, FString* OutError = nullptr) const;

	/** Starts the load when none is running; OnReady runs once on the game thread with the avatar, or null on failure (at once
	 *  while a failure's wait is still on). */
	void Request(const FString& DocumentId, TFunction<void(TSharedPtr<const FMantleLoadedCustomAvatar>)> OnReady);

	/** The settings a load uses; the default is this process's. Returns false (the load fails) when they cannot be had. */
	void SetSettingsProvider(TFunction<bool(FMantlePlaceAssetSettings&, FString&)> Provider);

	/** Forgets every load (tests, and leaving a place). */
	void Reset();

private:
	struct FEntry
	{
		TSharedPtr<FMantleLoadedCustomAvatar> Loaded;
		FString Error;
		bool bDone = false;
		int32 Failures = 0;
		double RetryAt = 0.0;
		TArray<TFunction<void(TSharedPtr<const FMantleLoadedCustomAvatar>)>> Waiters;
	};

	void Finish(const FString& DocumentId, TSharedPtr<FMantleLoadedCustomAvatar> Loaded, const FString& Error);
	void StartParts(const FString& DocumentId, TSharedPtr<FMantleLoadedCustomAvatar> Loaded, const FMantlePlaceAssetSettings& Settings);

	TMap<FString, FEntry> Entries;
	TFunction<bool(FMantlePlaceAssetSettings&, FString&)> SettingsProvider;
};
