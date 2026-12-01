// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarLibrary.h"

#include "MantleCosmeticPackage.h"
#include "MantleLibraryPanel.h"
#include "MantlePlaceLimits.h"
#include "MantlePlaceStorage.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Guid.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "GenericPlatform/GenericPlatformHttp.h"

FString FMantleAvatarLibrary::MakeListPath(const bool bMine, const FString& Slot, const TArray<FString>& Tags, const FString& Search,
	const FString& Cursor, const int32 Limit, const bool bHeld)
{
	FString Path = bHeld ? FString(TEXT("/me/avatar/items")) : bMine ? FString(TEXT("/me/avatar/creations")) : FString(TEXT("/library/avatar-items"));
	TArray<FString> Query;
	if (bHeld)
	{
		// The place-use items the caller holds from other creators, retired ones included (marked retired).
		Query.Add(TEXT("use=place"));
	}
	if (Limit > 0)
	{
		Query.Add(FString::Printf(TEXT("limit=%d"), FMath::Clamp(Limit, 1, 50)));
	}
	const FString CleanSlot = Slot.TrimStartAndEnd().ToLower();
	if (!CleanSlot.IsEmpty())
	{
		Query.Add(TEXT("slot=") + FGenericPlatformHttp::UrlEncode(CleanSlot));
	}
	if (!bMine && !bHeld)
	{
		TArray<FString> Clean;
		for (const FString& Tag : Tags)
		{
			const FString One = Tag.TrimStartAndEnd().ToLower();
			if (!One.IsEmpty())
			{
				Clean.AddUnique(One);
			}
		}
		if (!Clean.IsEmpty())
		{
			Query.Add(TEXT("tags=") + FGenericPlatformHttp::UrlEncode(FString::Join(Clean, TEXT(","))));
		}
		const FString CleanSearch = Search.TrimStartAndEnd();
		if (!CleanSearch.IsEmpty())
		{
			Query.Add(TEXT("q=") + FGenericPlatformHttp::UrlEncode(CleanSearch));
		}
	}
	if (!Cursor.IsEmpty())
	{
		Query.Add(TEXT("cursor=") + FGenericPlatformHttp::UrlEncode(Cursor));
	}
	return Query.IsEmpty() ? Path : Path + TEXT("?") + FString::Join(Query, TEXT("&"));
}

bool FMantleAvatarLibrary::ParseItem(const TSharedPtr<FJsonObject>& Object, const bool bCreation, FMantleAvatarLibraryItem& OutItem)
{
	if (!Object.IsValid() || !Object->TryGetStringField(TEXT("id"), OutItem.Id) || OutItem.Id.IsEmpty())
	{
		return false;
	}
	OutItem.bMine = bCreation;
	Object->TryGetStringField(TEXT("slot"), OutItem.Slot);
	Object->TryGetStringField(TEXT("kind"), OutItem.Kind);
	Object->TryGetStringField(TEXT("name"), OutItem.Name);
	Object->TryGetStringField(TEXT("description"), OutItem.Description);
	Object->TryGetStringField(TEXT("thumbnailUrl"), OutItem.ThumbnailUrl);
	double Number = 0.0;
	if (Object->TryGetNumberField(TEXT("version"), Number))
	{
		OutItem.Version = static_cast<int32>(Number);
	}
	if (bCreation)
	{
		if (Object->TryGetNumberField(TEXT("approvedVersion"), Number))
		{
			OutItem.ApprovedVersion = static_cast<int32>(Number);
		}
		Object->TryGetStringField(TEXT("status"), OutItem.Status);
		Object->TryGetStringField(TEXT("wearOffer"), OutItem.WearOffer);
		Object->TryGetStringField(TEXT("placeOffer"), OutItem.PlaceOffer);
		Object->TryGetStringField(TEXT("wearOfferNext"), OutItem.WearOfferNext);
		Object->TryGetStringField(TEXT("placeOfferNext"), OutItem.PlaceOfferNext);
		OutItem.bOwned = true;
	}
	else
	{
		// A catalog card's version is the served one.
		OutItem.ApprovedVersion = OutItem.Version;
		Object->TryGetBoolField(TEXT("owned"), OutItem.bOwned);
		Object->TryGetBoolField(TEXT("retired"), OutItem.bHeldRetired);
		const TSharedPtr<FJsonObject>* Creator = nullptr;
		if (Object->TryGetObjectField(TEXT("creator"), Creator) && Creator->IsValid())
		{
			(*Creator)->TryGetStringField(TEXT("displayName"), OutItem.CreatorName);
			(*Creator)->TryGetBoolField(TEXT("official"), OutItem.bCreatorOfficial);
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Tags = nullptr;
	if (Object->TryGetArrayField(TEXT("tags"), Tags))
	{
		for (const TSharedPtr<FJsonValue>& Tag : *Tags)
		{
			FString Text;
			if (Tag.IsValid() && Tag->TryGetString(Text) && !Text.IsEmpty())
			{
				OutItem.Tags.Add(Text);
			}
		}
	}
	return true;
}

bool FMantleAvatarLibrary::ParsePage(const FString& Json, const bool bCreations, TArray<FMantleAvatarLibraryItem>& OutItems, FString& OutNextCursor, FString& OutError)
{
	OutItems.Reset();
	OutNextCursor.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || !Root->TryGetArrayField(TEXT("items"), Values))
	{
		OutError = TEXT("Mantle's list of avatar items was not in the shape this plugin expects. Update the plugin.");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		FMantleAvatarLibraryItem Item;
		if (!ParseItem(Value.IsValid() ? Value->AsObject() : nullptr, bCreations, Item))
		{
			OutError = TEXT("Mantle sent an avatar item with no id.");
			return false;
		}
		OutItems.Add(MoveTemp(Item));
	}
	Root->TryGetStringField(TEXT("nextCursor"), OutNextCursor);
	return true;
}

FMantleLibraryCard FMantleAvatarLibrary::ToCard(const FMantleAvatarLibraryItem& Item)
{
	FMantleLibraryCard Card;
	Card.Id = Item.Id;
	Card.Kind = KindFilter();
	Card.Name = Item.Name;
	Card.Description = Item.Description;
	Card.ThumbnailUrl = Item.ThumbnailUrl;
	Card.CreatorName = Item.CreatorName;
	Card.bCreatorOfficial = Item.bCreatorOfficial;
	// A place pins the version everyone else is served; an item that has none yet has nothing to pin.
	Card.LatestVersion = Item.ApprovedVersion;
	Card.bOwned = Item.bMine;
	Card.bAcquired = !Item.bMine && Item.bOwned;
	Card.Visibility = Item.bMine && Item.PlaceOffer != TEXT("public") ? TEXT("private") : TEXT("public");
	if (Item.bMine)
	{
		Card.Status = Item.Status == TEXT("approved") ? FString(TEXT("active")) : Item.Status;
	}
	else
	{
		// A retired item someone holds can still be stored: it is held, not offered (the tile says so).
		Card.Status = TEXT("active");
	}
	return Card;
}

FString FMantleAvatarLibrary::GetPath(const FString& ItemId)
{
	return TEXT("/me/avatar/items/") + FGenericPlatformHttp::UrlEncode(ItemId) + TEXT("?use=place");
}

FString FMantleAvatarLibrary::MakeOfferPatch(const FString& WearOffer, const FString& PlaceOffer, const FString& RightsDeclarationVersion)
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	if (!WearOffer.IsEmpty())
	{
		Body->SetStringField(TEXT("wearOffer"), WearOffer);
	}
	if (!PlaceOffer.IsEmpty())
	{
		Body->SetStringField(TEXT("placeOffer"), PlaceOffer);
	}
	if (!RightsDeclarationVersion.IsEmpty())
	{
		Body->SetStringField(TEXT("rightsDeclarationVersion"), RightsDeclarationVersion);
	}
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Body, Writer);
	return Out;
}

FString FMantleAvatarLibrary::OfferWord(const FString& Offer)
{
	if (Offer == TEXT("public")) return TEXT("Public");
	if (Offer == TEXT("owner")) return TEXT("Only me");
	if (Offer == TEXT("off")) return TEXT("Off");
	return TEXT("Not set");
}

int32 FMantleAvatarLibrary::OfferRank(const FString& Offer)
{
	if (Offer == TEXT("off")) return 0;
	if (Offer == TEXT("owner")) return 1;
	if (Offer == TEXT("public")) return 2;
	return INDEX_NONE;
}

bool FMantleAvatarLibrary::IsLowering(const FString& From, const FString& To)
{
	const int32 Before = OfferRank(From);
	const int32 After = OfferRank(To);
	return Before != INDEX_NONE && After != INDEX_NONE && After < Before;
}

bool FMantleAvatarLibrary::IsRaisingToPublic(const FString& From, const FString& To)
{
	return To == TEXT("public") && From != TEXT("public");
}

FString FMantleAvatarLibrary::OffersProblem(const FString& WearOffer, const FString& PlaceOffer)
{
	if (OfferRank(WearOffer) == INDEX_NONE || OfferRank(PlaceOffer) == INDEX_NONE)
	{
		return TEXT("Choose Off, Only me or Public for wearing and for place use.");
	}
	if (WearOffer == TEXT("off") && PlaceOffer == TEXT("off"))
	{
		return TEXT("Turn at least one use on.");
	}
	return FString();
}

FString FMantleAvatarLibrary::LoweringLine(const FString& UseWord)
{
	return FString::Printf(TEXT("Nobody new can get this item for %s after this. Everyone who already has it keeps it, and so do their looks, saved outfits and the places that store it."), *UseWord);
}

FString FMantleAvatarLibrary::RaisingLine(const FString& UseWord)
{
	return FString::Printf(TEXT("Offering this item publicly for %s sends it to be screened again, and needs the rights declaration. It stays as it is until it passes."), *UseWord);
}

FString FMantleAvatarLibrary::RetireOrDeleteQuestion(const FString& ItemName)
{
	return FString::Printf(TEXT("Remove \"%s\"?\n\nIf nobody else has it, it is deleted for good. If another account has it, it is retired instead: nobody new can get it, and everyone who has it keeps it."), *ItemName);
}

FString FMantleAvatarLibrary::DescribeRetireResult(const FString& ItemName, const FString& StatusAfter)
{
	if (StatusAfter == TEXT("retired"))
	{
		return FString::Printf(TEXT("\"%s\" is retired. Nobody new can get it; everyone who has it keeps it."), *ItemName);
	}
	return FString::Printf(TEXT("\"%s\" is deleted."), *ItemName);
}

FString FMantleAvatarLibrary::GetNote()
{
	return TEXT("Get gives you this item for place use only. To wear it, get it from the avatar Catalog.");
}

FString FMantleAvatarLibrary::OffersLine(const FMantleAvatarLibraryItem& Item)
{
	if (Item.bHeldRetired)
	{
		return TEXT("Held, not offered: its creator retired it. You keep it, and places that store it keep working.");
	}
	if (!Item.bMine)
	{
		return FString();
	}
	if (Item.IsRetired())
	{
		return TEXT("Retired: players who have it keep it. It is not offered.");
	}
	if (Item.IsDelisted())
	{
		return TEXT("Deleted.");
	}
	FString Line = FString::Printf(TEXT("Wear: %s. Place use: %s."), *OfferWord(Item.WearOffer), *OfferWord(Item.PlaceOffer));
	if (!Item.WearOfferNext.IsEmpty() || !Item.PlaceOfferNext.IsEmpty())
	{
		Line += TEXT(" A change to Public is waiting for screening.");
	}
	return Line;
}

// ---------------------------------------------------------------------------------------------------------------------
// The place's avatarStorage rules.

int32 FMantleAvatarStorage::FindItem(const TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId)
{
	return Entries.IndexOfByPredicate([&ItemId](const FMantleAvatarStorageEntry& Entry) { return Entry.Item.Equals(ItemId, ESearchCase::CaseSensitive); });
}

int32 FMantleAvatarStorage::FindUpdatable(const TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId, const int32 LatestVersion)
{
	const int32 Index = FindItem(Entries, ItemId);
	return Index != INDEX_NONE && Entries[Index].Version < LatestVersion ? Index : INDEX_NONE;
}

FMantleAvatarAddPlan FMantleAvatarStorage::PlanAdd(const TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId, const FString& ItemName,
	const int32 Version, const FString& Status, const FString& Kind)
{
	FMantleAvatarAddPlan Plan;
	if (!FMantlePlaceLimits::IsLibraryItemId(ItemId))
	{
		Plan.Message = TEXT("Mantle gave this item an id this plugin cannot store.");
		return Plan;
	}
	if (Version < 1)
	{
		Plan.Message = TEXT("This item has no approved version yet, so a place cannot store it.");
		return Plan;
	}
	if (Status != TEXT("active"))
	{
		Plan.Message = FString::Printf(TEXT("This item is %s, so a place cannot store it."), Status.IsEmpty() ? TEXT("not available") : *Status);
		return Plan;
	}
	const int32 Existing = FindItem(Entries, ItemId);
	if (Existing != INDEX_NONE)
	{
		Plan.Result = EMantleAvatarAdd::AlreadyStored;
		Plan.ExistingIndex = Existing;
		Plan.Message = FString::Printf(TEXT("This place already stores it as \"%s\" at v%d."), *Entries[Existing].Name, Entries[Existing].Version);
		return Plan;
	}
	if (Entries.Num() >= FMantlePlaceLimits::MaxAvatarStorageEntries)
	{
		Plan.Result = EMantleAvatarAdd::Full;
		Plan.Message = FString::Printf(TEXT("This place already stores %d avatar items, the most it can. Remove some first."), FMantlePlaceLimits::MaxAvatarStorageEntries);
		return Plan;
	}
	// A name from the item's, made unique ignoring case (the schema allows 'Hat' and 'hat', but two like that confuse).
	const FString Base = FMantleLibraryStorage::SanitizeName(ItemName);
	FString Name = Base;
	for (int32 Suffix = 2; Entries.ContainsByPredicate([&Name](const FMantleAvatarStorageEntry& Entry) { return Entry.Name.Equals(Name, ESearchCase::IgnoreCase); }); ++Suffix)
	{
		const FString Tail = FString::Printf(TEXT("_%d"), Suffix);
		Name = Base.Left(FMantleLibraryStorage::MaxNameLength - Tail.Len()) + Tail;
	}
	Plan.Entry.Name = Name;
	Plan.Entry.Kind = Kind.IsEmpty() ? FString(KindItem()) : Kind;
	Plan.Entry.Item = ItemId;
	Plan.Entry.Version = Version;
	TArray<FMantleAvatarStorageEntry> After = Entries;
	After.Add(Plan.Entry);
	const TArray<FMantleStorageProblem> Problems = FMantleStorage::CheckAvatarEntries(After);
	if (Problems.Num() > 0)
	{
		Plan.Message = Problems[0].Message;
		return Plan;
	}
	Plan.Result = EMantleAvatarAdd::Added;
	Plan.Message = FString::Printf(TEXT("Added \"%s\" at v%d."), *Name, Version);
	return Plan;
}

bool FMantleAvatarStorage::Repin(TArray<FMantleAvatarStorageEntry>& Entries, const FString& ItemId, const int32 NewVersion, FString& OutMessage)
{
	const int32 Index = FindItem(Entries, ItemId);
	if (Index == INDEX_NONE)
	{
		OutMessage = TEXT("This place does not store that item.");
		return false;
	}
	if (NewVersion < 1 || Entries[Index].Version >= NewVersion)
	{
		OutMessage = FString::Printf(TEXT("\"%s\" is already at v%d."), *Entries[Index].Name, Entries[Index].Version);
		return false;
	}
	Entries[Index].Version = NewVersion;
	OutMessage = FString::Printf(TEXT("\"%s\" now pinned at v%d. Publish again to bring it into the place."), *Entries[Index].Name, NewVersion);
	return true;
}

FString FMantleAvatarStorage::OverCapWarning(const int32 Count)
{
	if (Count <= FMantlePlaceLimits::MaxAvatarStorageEntries)
	{
		return FString();
	}
	return FString::Printf(TEXT("This place stores %d avatar items. A place may store at most %d, so it cannot be published until you remove %d."),
		Count, FMantlePlaceLimits::MaxAvatarStorageEntries, Count - FMantlePlaceLimits::MaxAvatarStorageEntries);
}

FString FMantleAvatarStorage::DescribeUnheld(const TArray<FMantleAvatarStorageEntry>& Entries, const TArray<FString>& MissingItemIds)
{
	TArray<FString> Names;
	for (const FString& Id : MissingItemIds)
	{
		const int32 Index = FindItem(Entries, Id);
		Names.Add(Index != INDEX_NONE ? FString::Printf(TEXT("\"%s\""), *Entries[Index].Name) : FString::Printf(TEXT("an item (%s)"), *Id));
	}
	if (Names.IsEmpty())
	{
		return FString();
	}
	return FString::Printf(TEXT("%s %s not in your library for place use. Get %s from the Library (Avatar items), or remove %s from this place's avatar storage."),
		*FString::Join(Names, TEXT(", ")), Names.Num() == 1 ? TEXT("is") : TEXT("are"), Names.Num() == 1 ? TEXT("it") : TEXT("them"), Names.Num() == 1 ? TEXT("it") : TEXT("them"));
}

FString FMantleAvatarStorage::DescribeGateIssue(const TArray<FMantleAvatarStorageEntry>& Entries, const FString& Path)
{
	// "/avatarStorage/<index>/item"
	const FString Prefix = TEXT("/avatarStorage/");
	if (!Path.StartsWith(Prefix))
	{
		return FString();
	}
	FString Rest = Path.Mid(Prefix.Len());
	FString IndexText;
	FString Field;
	if (!Rest.Split(TEXT("/"), &IndexText, &Field) || !IndexText.IsNumeric())
	{
		return FString();
	}
	const int32 Index = FCString::Atoi(*IndexText);
	if (!Entries.IsValidIndex(Index))
	{
		return FString();
	}
	return FString::Printf(TEXT("\"%s\" is not available to you for place use."), *Entries[Index].Name);
}

FString FMantleAvatarStorage::MakeResolveBody(const TArray<FMantleAvatarStorageEntry>& Entries)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FMantleAvatarStorageEntry& Entry : Entries)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("kind"), Entry.Kind);
		Object->SetStringField(TEXT("item"), Entry.Item);
		Object->SetNumberField(TEXT("version"), Entry.Version);
		Values.Add(MakeShared<FJsonValueObject>(Object));
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetArrayField(TEXT("entries"), Values);
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Body, Writer);
	return Out;
}

TArray<FMantleAvatarMissing> FMantleAvatarStorage::ParseMissing(const FString& Json)
{
	TArray<FMantleAvatarMissing> Result;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() || !Root->TryGetArrayField(TEXT("missing"), Values))
	{
		return Result;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!Object.IsValid())
		{
			continue;
		}
		FMantleAvatarMissing One;
		Object->TryGetStringField(TEXT("kind"), One.Kind);
		Object->TryGetStringField(TEXT("item"), One.Item);
		Object->TryGetStringField(TEXT("reason"), One.Reason);
		double Version = 0.0;
		Object->TryGetNumberField(TEXT("version"), Version);
		One.Version = static_cast<int32>(Version);
		Result.Add(MoveTemp(One));
	}
	return Result;
}

FString FMantleAvatarStorage::DescribeMissing(const TArray<FMantleAvatarStorageEntry>& Entries, const FMantleAvatarMissing& Missing)
{
	const int32 Index = FindItem(Entries, Missing.Item);
	const FString Name = Index != INDEX_NONE ? FString::Printf(TEXT("\"%s\""), *Entries[Index].Name) : FString::Printf(TEXT("An item (%s)"), *Missing.Item);
	const FString& Reason = Missing.Reason;
	if (Reason == TEXT("not_held"))
	{
		return Name + TEXT(" is not in your library for place use.");
	}
	if (Reason == TEXT("place_off"))
	{
		return Name + TEXT(" is no longer offered for place use by its creator.");
	}
	if (Reason == TEXT("taken_down"))
	{
		return Name + TEXT(" was taken down.");
	}
	if (Reason == TEXT("no_approved_version"))
	{
		return Name + TEXT(" has no approved version yet.");
	}
	if (Reason == TEXT("version_not_found"))
	{
		return FString::Printf(TEXT("%s is pinned at version %d, which does not exist."), *Name, Missing.Version);
	}
	if (Reason == TEXT("not_found"))
	{
		// Mantle reads not_found for an item that is private, taken down, never approved or missing, so nothing more is claimed.
		return Name + (Missing.Kind == TEXT("customAvatar") ? TEXT(" is a custom avatar, which places cannot store yet.") : TEXT(" was not found, or is not available to you."));
	}
	return Name + TEXT(" cannot be used in this place.");
}

FString FMantleAvatarStorage::MissingRemedy(const FString& Reason)
{
	if (Reason == TEXT("not_held"))
	{
		return TEXT("Get it from Tools > Mantle > Library (Avatar items), or remove it from the place's avatar storage.");
	}
	if (Reason == TEXT("version_not_found") || Reason == TEXT("no_approved_version"))
	{
		return TEXT("Remove it and add it again from the Library so it is pinned to a version that exists.");
	}
	return TEXT("Remove it from the place's avatar storage, then publish again.");
}
