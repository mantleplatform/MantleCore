// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleApiClient.h"
#include "MantlePlaceTypes.h"
#include "Dom/JsonObject.h"

/** What FMantleAvatarStorage::PlanAdd decided. */
enum class EMantleAvatarAdd : uint8
{
	/** Entry may be appended. */
	Added,
	/** The item is already stored (a place stores each item at one version): ExistingIndex says where. */
	AlreadyStored,
	/** The place already stores the most entries it may (1,000, Joshua's cap). */
	Full,
	/** The item cannot be stored: Message says why. */
	Invalid,
};

struct FMantleAvatarAddPlan
{
	EMantleAvatarAdd Result = EMantleAvatarAdd::Invalid;
	FMantleAvatarStorageEntry Entry;
	int32 ExistingIndex = INDEX_NONE;
	FString Message;
};

/** One stored entry the owner resolve route could not resolve (L5b): why it cannot be used. */
struct FMantleAvatarMissing
{
	FString Kind;
	FString Item;
	int32 Version = 0;
	/** not_found, not_held, place_off, taken_down, no_approved_version or version_not_found; empty from an older backend. */
	FString Reason;
};

/**
 * The rules for a place's avatarStorage list (mantle#296), apart from Slate and the level so they are tested headless. The
 * schema's own rules (names, one entry per item, the 1,000 cap) are FMantleStorage::CheckAvatarEntries; this picks a legal name,
 * says why an add is refused, and moves a pin. The list is built generically: Kind avatarItem, customAvatar (#326) or animPack (#333).
 */
struct FMantleAvatarStorage
{
	/** The Kind of an avatar item entry. */
	static const TCHAR* KindItem() { return TEXT("avatarItem"); }

	/**
	 * The avatarStorage kind a Library card goes in as: avatarItem for an avatar item's card, customAvatar and animPack for those
	 * library kinds. Empty for a card plain Storage holds (vehicles, weapons, wheels, script packages).
	 */
	static FString EntryKindFor(const FString& CardKind);

	/** The line after an add: how scripts use the entry, by its kind and storage name. */
	static FString UseLine(const FString& EntryKind, const FString& EntryName);

	/** What a finished publish of a Custom avatar or an animation pack tells the creator: both are stored in Avatar Storage. */
	static FString PublishedMessage(const FString& Name, bool bPublic, int32 Version);

	/** The index of the entry that stores ItemId (case-sensitive), or INDEX_NONE. */
	static int32 FindItem(const TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId);

	/** The index of the entry that stores ItemId at a version below LatestVersion, or INDEX_NONE when absent or current. */
	static int32 FindUpdatable(const TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId, int32 LatestVersion);

	/**
	 * Whether {unique name from ItemName, ItemId, Version} may be appended: refused (with why) for a bad id or version, an item
	 * already stored at any version, an item that is not active, a full list, and anything CheckAvatarEntries would name.
	 */
	static FMantleAvatarAddPlan PlanAdd(const TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId, const FString& ItemName,
		int32 Version, const FString& Status, const FString& Kind = FString());

	/** Moves the entry that stores ItemId to NewVersion (only up). False with why in OutMessage when it cannot. */
	static bool Repin(TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId, int32 NewVersion, FString& OutMessage);

	/** The POST /places/{id}/avatar-storage/resolve body: {"entries":[{kind,item,version}]}. */
	static FString MakeResolveBody(const TArray<FMantleAvatarStorageEntry>& Entries);

	/** The "missing" entries of that route's answer, each with its reason. Empty when the answer has none or is not that shape. */
	static TArray<FMantleAvatarMissing> ParseMissing(const FString& Json);

	/** One sentence naming the entry (by its storage name) and why it cannot be used, in plain words. */
	static FString DescribeMissing(const TArray<FMantleAvatarStorageEntry>& Entries, const FMantleAvatarMissing& Missing);

	/** What to do about that reason. */
	static FString MissingRemedy(const FString& Reason);

	/** The sentence shown when the list is over the cap: how many to remove. Empty when within it. */
	static FString OverCapWarning(int32 Count);

};

/**
 * One avatar item (a body, hair, clothing or emote) as the Library browser shows it (mantle#296). It is read from two lists:
 * GET /library/avatar-items (everything offered publicly for place use, a catalog card) and GET /me/avatar/creations (the
 * caller's own items in any status, with each use's offer).
 */
struct FMantleAvatarLibraryItem
{
	FString Id;
	FString Slot;
	/** The item's kind: "avatar", "garment", "hair", ... as the backend names it. */
	FString Kind;
	FString Name;
	FString Description;
	/** Where the card image downloads; empty on the caller's own list (it carries none). */
	FString ThumbnailUrl;
	FString CreatorName;
	bool bCreatorOfficial = false;
	TArray<FString> Tags;

	/** The newest version, and the one served to everyone else (0 until a version has passed screening). */
	int32 Version = 0;
	int32 ApprovedVersion = 0;

	/** A catalog card: the caller holds the item for place use, or made it with place use on. */
	bool bOwned = false;

	/** A held item of someone else's that its creator retired: the caller keeps it, but it is not offered any more (the held list's `retired`). */
	bool bHeldRetired = false;

	/** The caller's own item list: set on items read from it. */
	bool bMine = false;
	/** "approved", "retired", "delisted" or a screening state; own list only. */
	FString Status;
	/** "off", "owner" or "public" for each use; own list only. */
	FString WearOffer;
	FString PlaceOffer;
	/** A raise to public that waits for screening to pass; own list only, empty when none. */
	FString WearOfferNext;
	FString PlaceOfferNext;

	bool IsRetired() const { return Status == TEXT("retired"); }
	bool IsDelisted() const { return Status == TEXT("delisted"); }
};

/** The Library's avatar-item calls and wording, apart from Slate so they are tested headless. */
struct FMantleAvatarLibrary
{
	/** The Kind value the Library panel's filter uses for avatar items. */
	static const TCHAR* KindFilter() { return TEXT("avatar"); }

	/**
	 * The list route: GET /library/avatar-items (everything offered publicly for place use), or GET /me/avatar/creations when
	 * bMine (the caller's own, any status). Slot, a comma-separated tag filter (every tag must match; not on the own list), Search
	 * (q, not on the own list), Cursor and Limit are left out when empty. Tags are lowercased and trimmed as the backend does.
	 */
	static FString MakeListPath(bool bMine, const FString& Slot, const TArray<FString>& Tags, const FString& Search, const FString& Cursor, int32 Limit, bool bHeld = false);

	/** Reads {"items": [...], "nextCursor"?} from either list. False with a sentence when the answer is not that. */
	static bool ParsePage(const FString& Json, bool bCreations, TArray<FMantleAvatarLibraryItem>& OutItems, FString& OutNextCursor, FString& OutError);

	/** One item of a catalog or own list. */
	static bool ParseItem(const TSharedPtr<FJsonObject>& Object, bool bCreation, FMantleAvatarLibraryItem& OutItem);

	/**
	 * The item as the panel's card: Kind "avatar", the version a place pins (the approved one), and only an approved item "active" (a
	 * place stores only those). A retired item keeps the status "retired" so it shows as held, not offered.
	 */
	static FMantleLibraryCard ToCard(const FMantleAvatarLibraryItem& Item);

	/** POST /me/avatar/items/{id}?use=place: Get, which gives place use and never wearing. */
	static FString GetPath(const FString& ItemId);

	/** PATCH /avatar/items/{id}: only the offers named (empty is left out), plus the rights declaration for a raise to public. */
	static FString MakeOfferPatch(const FString& WearOffer, const FString& PlaceOffer, const FString& RightsDeclarationVersion);

	/** "Off", "Only me" or "Public". */
	static FString OfferWord(const FString& Offer);

	/** "off", "owner", "public" ordered low to high; INDEX_NONE for anything else. */
	static int32 OfferRank(const FString& Offer);

	/** True when going From to To takes something away from others (public to Only me or Off, Only me to Off). */
	static bool IsLowering(const FString& From, const FString& To);

	/** True when To is public and From is not: screening and the rights declaration. */
	static bool IsRaisingToPublic(const FString& From, const FString& To);

	/** Why the offers cannot be sent: both off, or a value that is not an offer. Empty when fine. */
	static FString OffersProblem(const FString& WearOffer, const FString& PlaceOffer);

	/** The one plain line shown before a creator confirms lowering a use: nobody new can get it, and everyone who has it keeps it. */
	static FString LoweringLine(const FString& UseWord);

	/** The line shown when raising a use to public: it is screened first and needs the rights declaration. */
	static FString RaisingLine(const FString& UseWord);

	/** The question for Retire or delete: an item nobody else holds is deleted; once another account holds it, it is retired. */
	static FString RetireOrDeleteQuestion(const FString& ItemName);

	/** What happened after DELETE /avatar/items/{id}, from the item's status read back (empty: the item is gone). */
	static FString DescribeRetireResult(const FString& ItemName, const FString& StatusAfter);

	/** What Get gives: place use only. */
	static FString GetNote();

	/** The tile's line about the item's offers and status, such as "Wear: Public. Place use: Only me." or "Retired: players who have it keep it." */
	static FString OffersLine(const FMantleAvatarLibraryItem& Item);
};
