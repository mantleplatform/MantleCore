// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarCheck.h"
#include "MantleApiClient.h"
#include "MantleConnection.h"
#include "MantleCosmeticItem.h"
#include "MantlePlaceLimits.h"
#include "MantlePlaceTypes.h"
#include "MantlePlaceParser.h"
#include "MantlePlaceStorage.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// #296 L6: the place file's avatarStorage (parser and rules), the lookups by storage name or item id, the avatar check's
// answer, and the Batch place path (the body naming the seated place, the owner resolve route's answer for a local run).

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleAvatarStorageTestPrivate
{
	const TCHAR* const ItemBody = TEXT("itm_u0123456789abcdef0123456789abcdef");
	const TCHAR* const ItemShirt = TEXT("itm_u11111111111111111111111111111111");
	const TCHAR* const ItemHat = TEXT("itm_u22222222222222222222222222222222");

	FString Entry(const TCHAR* Name, const TCHAR* Kind, const TCHAR* Item, const int32 Version)
	{
		return FString::Printf(TEXT("{\"name\":\"%s\",\"kind\":\"%s\",\"item\":\"%s\",\"version\":%d}"), Name, Kind, Item, Version);
	}

	FString PlaceJson(const FString& AvatarStorage)
	{
		return FString::Printf(
			TEXT("{\"schemaVersion\":1,\"placeId\":\"plc_avatar_storage_test\",\"revision\":{\"number\":1,\"state\":\"draft\"},")
				TEXT("\"metadata\":{\"name\":\"Avatar storage test\",\"authorId\":\"usr_test\"},\"settings\":{},\"assets\":[],\"entities\":[],")
				TEXT("\"avatarStorage\":%s}"),
			*AvatarStorage);
	}

	bool HasErrorAt(const FMantleParseResult& Result, const FString& Path)
	{
		return Result.Errors.ContainsByPredicate([&Path](const FMantleParseError& Error)
		{
			return Error.Path.Equals(Path, ESearchCase::CaseSensitive);
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAvatarStoragePreloadTest,
	"Mantle.AvatarStorage.Preload.ParsesAndLimits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

// #326: an avatarStorage entry may ask to be loaded when a player joins ("preload": true), for at most 8 entries of a place.
bool FMantleAvatarStoragePreloadTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarStorageTestPrivate;
	const auto WithPreload = [](const int32 Index, const TCHAR* Value)
	{
		return FString::Printf(TEXT("{\"name\":\"Item%d\",\"kind\":\"avatarItem\",\"item\":\"itm_u%032x\",\"version\":1,\"preload\":%s}"), Index, Index + 1, Value);
	};
	const auto List = [&WithPreload](const int32 Count)
	{
		TArray<FString> Entries;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Entries.Add(WithPreload(Index, TEXT("true")));
		}
		return TEXT("[") + FString::Join(Entries, TEXT(",")) + TEXT("]");
	};

	const FMantleParseResult Eight = FMantlePlaceParser::ParseFromString(PlaceJson(List(8)));
	if (!TestTrue(TEXT("eight preload entries parse"), Eight.bSuccess))
	{
		AddError(Eight.ErrorSummary());
		return false;
	}
	TestTrue(TEXT("the flag is read"), Eight.Place.AvatarStorage.Num() == 8 && Eight.Place.AvatarStorage[7].bPreload);
	const FMantleParseResult Off = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("[") + WithPreload(0, TEXT("false")) + TEXT(",") + Entry(TEXT("Plain"), TEXT("avatarItem"), ItemBody, 1) + TEXT("]")));
	TestTrue(TEXT("preload false and none parse"), Off.bSuccess && !Off.Place.AvatarStorage[0].bPreload && !Off.Place.AvatarStorage[1].bPreload);

	const FMantleParseResult Nine = FMantlePlaceParser::ParseFromString(PlaceJson(List(9)));
	TestFalse(TEXT("nine preload entries are refused"), Nine.bSuccess);
	TestTrue(TEXT("at the ninth entry's preload"), HasErrorAt(Nine, TEXT("/avatarStorage/8/preload")));
	const FMantleParseResult NotBoolean = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("[") + WithPreload(0, TEXT("\"yes\"")) + TEXT("]")));
	TestFalse(TEXT("a preload that is not a boolean is refused"), NotBoolean.bSuccess);
	TestTrue(TEXT("and named"), HasErrorAt(NotBoolean, TEXT("/avatarStorage/0/preload")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAvatarStorageParserTest,
	"Mantle.AvatarStorage.Parser.ReadsAndRefuses",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarStorageParserTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarStorageTestPrivate;
	const FString Good = TEXT("[") + Entry(TEXT("Body"), TEXT("avatarItem"), ItemBody, 2) + TEXT(",") + Entry(TEXT("Shirt"), TEXT("avatarItem"), ItemShirt, 1)
		+ TEXT(",") + Entry(TEXT("Hat"), TEXT("customAvatar"), ItemHat, 5) + TEXT("]");
	const FMantleParseResult Result = FMantlePlaceParser::ParseFromString(PlaceJson(Good));
	if (!TestTrue(TEXT("a place with avatarStorage parses"), Result.bSuccess))
	{
		AddError(Result.ErrorSummary());
		return false;
	}
	if (TestEqual(TEXT("three entries"), Result.Place.AvatarStorage.Num(), 3))
	{
		TestEqual(TEXT("name"), Result.Place.AvatarStorage[0].Name, FString(TEXT("Body")));
		TestEqual(TEXT("kind"), Result.Place.AvatarStorage[0].Kind, FString(TEXT("avatarItem")));
		TestTrue(TEXT("item"), Result.Place.AvatarStorage[0].Item.Equals(ItemBody, ESearchCase::CaseSensitive));
		TestEqual(TEXT("version"), Result.Place.AvatarStorage[0].Version, 2);
		TestEqual(TEXT("custom avatars are kept by kind"), Result.Place.AvatarStorage[2].Kind, FString(TEXT("customAvatar")));
	}
	TestEqual(TEXT("Storage stays a namespace of its own"), Result.Place.Storage.Num(), 0);

	// #333: an animation pack is an avatarStorage entry kind too.
	const FMantleParseResult Pack = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("[") + Entry(TEXT("Gestures"), TEXT("animPack"), ItemBody, 1) + TEXT("]")));
	TestTrue(TEXT("an animation pack entry parses and is kept by kind"),
		Pack.bSuccess && Pack.Place.AvatarStorage.Num() == 1 && Pack.Place.AvatarStorage[0].Kind == TEXT("animPack"));

	// A place with none, and an empty array, are valid.
	TestTrue(TEXT("an empty array parses"), FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("[]"))).bSuccess);

	auto Refused = [this](const TCHAR* What, const FString& Entries, const FString& Path)
	{
		const FMantleParseResult Bad = FMantlePlaceParser::ParseFromString(PlaceJson(Entries));
		TestFalse(*FString::Printf(TEXT("%s is refused"), What), Bad.bSuccess);
		TestTrue(*FString::Printf(TEXT("%s is named at %s"), What, *Path), HasErrorAt(Bad, Path));
	};
	Refused(TEXT("a repeated name"),
		TEXT("[") + Entry(TEXT("Body"), TEXT("avatarItem"), ItemBody, 1) + TEXT(",") + Entry(TEXT("Body"), TEXT("avatarItem"), ItemShirt, 1) + TEXT("]"),
		TEXT("/avatarStorage/1/name"));
	Refused(TEXT("an item stored twice"),
		TEXT("[") + Entry(TEXT("Body"), TEXT("avatarItem"), ItemBody, 1) + TEXT(",") + Entry(TEXT("Other"), TEXT("avatarItem"), ItemBody, 2) + TEXT("]"),
		TEXT("/avatarStorage/1/item"));
	Refused(TEXT("an unknown kind"), TEXT("[") + Entry(TEXT("Body"), TEXT("vehicle"), ItemBody, 1) + TEXT("]"), TEXT("/avatarStorage/0/kind"));
	Refused(TEXT("version 0"), TEXT("[") + Entry(TEXT("Body"), TEXT("avatarItem"), ItemBody, 0) + TEXT("]"), TEXT("/avatarStorage/0/version"));
	Refused(TEXT("a malformed item id"), TEXT("[") + Entry(TEXT("Body"), TEXT("avatarItem"), TEXT("itm_uNOPE"), 1) + TEXT("]"), TEXT("/avatarStorage/0/item"));
	Refused(TEXT("a name that is not a name"), TEXT("[") + Entry(TEXT("1Body"), TEXT("avatarItem"), ItemBody, 1) + TEXT("]"), TEXT("/avatarStorage/0/name"));

	// The 1,000-entry cap: 1,001 entries are refused at the array itself.
	TArray<FMantleAvatarStorageEntry> Many;
	for (int32 Index = 0; Index <= FMantlePlaceLimits::MaxAvatarStorageEntries; ++Index)
	{
		FMantleAvatarStorageEntry Stored;
		Stored.Name = FString::Printf(TEXT("Item%d"), Index);
		Stored.Kind = TEXT("avatarItem");
		Stored.Item = FString::Printf(TEXT("itm_u%032x"), Index + 1);
		Many.Add(MoveTemp(Stored));
	}
	const TArray<FMantleStorageProblem> Problems = FMantleStorage::CheckAvatarEntries(Many);
	TestTrue(TEXT("1,001 entries are one too many"), Problems.ContainsByPredicate([](const FMantleStorageProblem& Problem)
	{
		return Problem.Path == TEXT("/avatarStorage");
	}));
	Many.SetNum(FMantlePlaceLimits::MaxAvatarStorageEntries);
	TestEqual(TEXT("1,000 entries are fine"), FMantleStorage::CheckAvatarEntries(Many).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAvatarStorageFindTest,
	"Mantle.AvatarStorage.FindsByNameOrItemId",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarStorageFindTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarStorageTestPrivate;
	const FMantleParseResult Result = FMantlePlaceParser::ParseFromString(PlaceJson(
		TEXT("[") + Entry(TEXT("Body"), TEXT("avatarItem"), ItemBody, 2) + TEXT(",") + Entry(TEXT("body"), TEXT("avatarItem"), ItemShirt, 7) + TEXT("]")));
	if (!TestTrue(TEXT("parses"), Result.bSuccess))
	{
		return false;
	}
	const FMantleAvatarStorageEntry* ByName = FMantleStorage::FindAvatarEntry(Result.Place, TEXT("Body"));
	if (TestNotNull(TEXT("a name"), ByName))
	{
		TestEqual(TEXT("resolves to the stored version"), ByName->Version, 2);
	}
	const FMantleAvatarStorageEntry* ByItem = FMantleStorage::FindAvatarEntry(Result.Place, ItemShirt);
	if (TestNotNull(TEXT("an item id"), ByItem))
	{
		TestEqual(TEXT("resolves to the same stored version"), ByItem->Version, 7);
		TestEqual(TEXT("and its name"), ByItem->Name, FString(TEXT("body")));
	}
	const FMantleAvatarStorageEntry* Lower = FMantleStorage::FindAvatarEntry(Result.Place, TEXT("body"));
	if (TestNotNull(TEXT("names are case-sensitive: 'body' is its own entry"), Lower))
	{
		TestEqual(TEXT("its version"), Lower->Version, 7);
	}
	TestNull(TEXT("an item the place does not store is not found"), FMantleStorage::FindAvatarEntry(Result.Place, ItemHat));
	TestNull(TEXT("nor a name it does not have"), FMantleStorage::FindAvatarEntry(Result.Place, TEXT("Hat")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAvatarCheckAnswerTest,
	"Mantle.AvatarStorage.Check.ReadsTheAnswerAndKeepsItPerName",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarCheckAnswerTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarStorageTestPrivate;
	// The request names an id as item and anything else as name.
	const FString Body = FMantleApiClient::MakeAvatarCheckBody({ ItemBody, TEXT("Shirt") });
	TestTrue(TEXT("an id goes as item"), Body.Contains(FString::Printf(TEXT("\"item\":\"%s\""), ItemBody)));
	TestTrue(TEXT("a name goes as name"), Body.Contains(TEXT("\"name\":\"Shirt\"")));

	const TArray<FString> Keys = { ItemBody, TEXT("Shirt"), TEXT("Gone") };
	const FString Answer = FString::Printf(
		TEXT("{\"results\":[")
			TEXT("{\"item\":\"%s\",\"allowed\":true,\"version\":2,\"kind\":\"avatarItem\",\"slot\":\"avatar\",\"skeleton\":\"metahuman\"},")
			TEXT("{\"name\":\"Shirt\",\"item\":\"%s\",\"allowed\":true,\"version\":3,\"kind\":\"avatarItem\",\"slot\":\"top\"},")
			TEXT("{\"name\":\"Gone\",\"allowed\":false}],\"globalLook\":null}"),
		ItemBody, ItemShirt);
	TArray<FMantleAvatarCheckEntry> Entries;
	FString WhyNot;
	if (!TestTrue(TEXT("the answer reads"), FMantleAvatarCheck::ParseResponse(Answer, Keys, Entries, WhyNot)) || !TestEqual(TEXT("three answers"), Entries.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("the body is allowed at its version"), Entries[0].bAllowed && Entries[0].Version == 2);
	TestEqual(TEXT("a name resolves to the item id"), Entries[1].Item, FString(ItemShirt));
	TestEqual(TEXT("with its slot"), Entries[1].Slot, FString(TEXT("top")));
	TestFalse(TEXT("a refusal is a refusal"), Entries[2].bAllowed);
	TestFalse(TEXT("a different number of answers than asked is refused"), FMantleAvatarCheck::ParseResponse(Answer, { ItemBody }, Entries, WhyNot));
	TestFalse(TEXT("so is text that is not an answer"), FMantleAvatarCheck::ParseResponse(TEXT("nope"), Keys, Entries, WhyNot));

	// The cache keeps each key apart, 'Shirt' and 'shirt' included, and knows what it was told.
	FMantleAvatarCheck& Cache = FMantleAvatarCheck::Get();
	Cache.ResetForTesting();
	TestFalse(TEXT("nothing is known at first"), Cache.AreKnown(Keys));
	TestTrue(TEXT("the answer reads again"), FMantleAvatarCheck::ParseResponse(Answer, Keys, Entries, WhyNot));
	Cache.Record(Entries);
	TestTrue(TEXT("then every key is"), Cache.AreKnown(Keys));
	if (const FMantleAvatarCheckEntry* Shirt = Cache.Find(TEXT("Shirt")))
	{
		TestEqual(TEXT("the stored version is kept"), Shirt->Version, 3);
	}
	else
	{
		AddError(TEXT("Shirt is cached"));
	}
	TestNull(TEXT("a name in another case is another name"), Cache.Find(TEXT("shirt")));
	bool bAnswered = false;
	Cache.Ask(Keys, [&bAnswered]() { bAnswered = true; });
	TestTrue(TEXT("asking for known keys sends nothing and answers at once"), bAnswered);
	Cache.ResetForTesting();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAvatarBatchPlacePathTest,
	"Mantle.AvatarStorage.Batch.PlacePathAndPinnedItems",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarBatchPlacePathTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarStorageTestPrivate;
	MantleCosmetic::SetBatchPlaceId(FString());
	const FString Plain = MantleCosmetic::BuildItemBatchBody({ ItemBody });
	TestFalse(TEXT("with no seat the batch is the plain path"), Plain.Contains(TEXT("placeId")));

	MantleCosmetic::SetBatchPlaceId(TEXT("plc_seated"));
	TestTrue(TEXT("seated, the batch names the place"), MantleCosmetic::BuildItemBatchBody({ ItemBody }).Contains(TEXT("\"placeId\":\"plc_seated\"")));
	TestFalse(TEXT("a caller that wants the latest (the editor) leaves it off"),
		MantleCosmetic::BuildItemBatchBody({ ItemBody }, /*bPlacePath*/ false).Contains(TEXT("placeId")));
	MantleCosmetic::SetBatchPlaceId(FString());

	TestEqual(TEXT("an unversioned key is the id"), MantleCosmetic::ItemKey(ItemBody, 0), FString(ItemBody));
	TestEqual(TEXT("a versioned key names the version"), MantleCosmetic::ItemKey(ItemBody, 3), FString(ItemBody) + TEXT("@3"));
	TestNotEqual(TEXT("two versions of an item are two keys"), MantleCosmetic::ItemKey(ItemBody, 2), MantleCosmetic::ItemKey(ItemBody, 3));

	// The owner resolve route's answer: items in the batch's shape, and pins that did not resolve.
	const FString Hash = TEXT("blake3:") + FString::ChrN(64, TEXT('a'));
	const FString Answer = FString::Printf(
		TEXT("{\"items\":[{\"id\":\"%s\",\"slot\":\"top\",\"kind\":\"skinned\",\"version\":3,")
			TEXT("\"mesh\":{\"url\":\"https://example.test/mesh\",\"cookedHash\":\"%s\"},")
			TEXT("\"materials\":[{\"role\":\"other\",\"albedo\":{\"url\":\"https://example.test/albedo\",\"cookedHash\":\"%s\"}}]}],")
			TEXT("\"missing\":[{\"kind\":\"avatarItem\",\"item\":\"%s\",\"version\":1}]}"),
		ItemShirt, *Hash, *Hash, ItemHat);
	TArray<FMantleCosmeticItem> Items;
	TArray<FString> Missing;
	FString WhyNot;
	if (!TestTrue(TEXT("the owner route's answer reads"), MantleCosmetic::ParseAvatarStorageResolve(Answer, Items, Missing, WhyNot)))
	{
		AddError(WhyNot);
		return false;
	}
	if (TestEqual(TEXT("one item"), Items.Num(), 1))
	{
		TestEqual(TEXT("at its pinned version"), Items[0].Version, 3);
	}
	TestTrue(TEXT("and the unresolved pin is named"), Missing.Contains(FString(ItemHat)));

	MantleCosmetic::ClearPinnedItemsForTesting();
	FMantleCosmeticItem Found;
	TestFalse(TEXT("nothing is pinned at first"), MantleCosmetic::FindPinnedItem(ItemShirt, Found));
	MantleCosmetic::RegisterPinnedItems(Items);
	if (TestTrue(TEXT("a registered item is found for the resolver"), MantleCosmetic::FindPinnedItem(ItemShirt, Found)))
	{
		TestEqual(TEXT("at the pinned version"), Found.Version, 3);
	}
	MantleCosmetic::ClearPinnedItemsForTesting();
	return true;
}

// #296 L9-fix: a place file's plc_ id maps to the uuid the owner route takes; a preview resolves only with its creator token.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceIdToUuidTest, "Mantle.Place.PlaceIdToUuid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FMantlePlaceIdToUuidTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("plc_ and 32 hex digits map to the dashed uuid"),
		MantlePlaceIdToUuid(TEXT("plc_01dc70fc79ac4342b3af2fd9b4f7aac0")), FString(TEXT("01dc70fc-79ac-4342-b3af-2fd9b4f7aac0")));
	TestEqual(TEXT("upper-case hex is lowered"),
		MantlePlaceIdToUuid(TEXT("plc_01DC70FC79AC4342B3AF2FD9B4F7AAC0")), FString(TEXT("01dc70fc-79ac-4342-b3af-2fd9b4f7aac0")));
	TestEqual(TEXT("a uuid passes through unchanged"),
		MantlePlaceIdToUuid(TEXT("01dc70fc-79ac-4342-b3af-2fd9b4f7aac0")), FString(TEXT("01dc70fc-79ac-4342-b3af-2fd9b4f7aac0")));
	TestEqual(TEXT("an upper-case uuid passes through unchanged"),
		MantlePlaceIdToUuid(TEXT("01DC70FC-79AC-4342-B3AF-2FD9B4F7AAC0")), FString(TEXT("01DC70FC-79AC-4342-B3AF-2FD9B4F7AAC0")));
	TestTrue(TEXT("plc_unassigned gives nothing"), MantlePlaceIdToUuid(TEXT("plc_unassigned")).IsEmpty());
	TestTrue(TEXT("plc_preview01 gives nothing"), MantlePlaceIdToUuid(TEXT("plc_preview01")).IsEmpty());
	TestTrue(TEXT("a short plc_ id gives nothing"), MantlePlaceIdToUuid(TEXT("plc_0123456789abcdef")).IsEmpty());
	TestTrue(TEXT("non-hex digits give nothing"), MantlePlaceIdToUuid(TEXT("plc_zzdc70fc79ac4342b3af2fd9b4f7aac0")).IsEmpty());
	TestTrue(TEXT("a path gives nothing"), MantlePlaceIdToUuid(TEXT("../places/x")).IsEmpty());
	TestTrue(TEXT("empty gives nothing"), MantlePlaceIdToUuid(FString()).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleLocalAvatarResolvePlanTest, "Mantle.Place.LocalAvatarResolvePlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FMantleLocalAvatarResolvePlanTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarStorageTestPrivate;
	const FString Uuid = TEXT("01dc70fc-79ac-4342-b3af-2fd9b4f7aac0");
	const auto PlaceWith = [](const TCHAR* PlaceId, const bool bStores)
	{
		FMantlePlace Place;
		Place.PlaceId = PlaceId;
		if (bStores)
		{
			FMantleAvatarStorageEntry Entry;
			Entry.Name = TEXT("Body");
			Entry.Kind = TEXT("avatarItem");
			Entry.Item = ItemBody;
			Entry.Version = 1;
			Place.AvatarStorage.Add(Entry);
		}
		return Place;
	};
	FString PlaceUuid;
	FString PreviewToken;

	TestTrue(TEXT("a signed-in local run with a plc_ id resolves, by the uuid"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(TEXT("plc_01dc70fc79ac4342b3af2fd9b4f7aac0"), true), false, TEXT("token"), FString(), PlaceUuid, PreviewToken));
	TestEqual(TEXT("it calls the route with the uuid"), PlaceUuid, Uuid);
	TestTrue(TEXT("and no preview token is used"), PreviewToken.IsEmpty());

	TestTrue(TEXT("a uuid place id resolves"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(*Uuid, true), false, TEXT("token"), FString(), PlaceUuid, PreviewToken));
	TestEqual(TEXT("unchanged"), PlaceUuid, Uuid);

	TestFalse(TEXT("no sign-in: no resolve"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(*Uuid, true), false, FString(), FString(), PlaceUuid, PreviewToken));
	TestFalse(TEXT("plc_unassigned: no resolve"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(TEXT("plc_unassigned"), true), false, TEXT("token"), FString(), PlaceUuid, PreviewToken));
	TestFalse(TEXT("a place storing nothing: no resolve"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(*Uuid, false), false, TEXT("token"), FString(), PlaceUuid, PreviewToken));

	TestTrue(TEXT("a preview with the creator token resolves"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(TEXT("plc_01dc70fc79ac4342b3af2fd9b4f7aac0"), true), true, FString(), TEXT("creator"), PlaceUuid, PreviewToken));
	TestEqual(TEXT("by the uuid"), PlaceUuid, Uuid);
	TestEqual(TEXT("with the preview token as the bearer"), PreviewToken, FString(TEXT("creator")));
	TestFalse(TEXT("a preview without the variable does not resolve (offline, as before)"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(*Uuid, true), true, FString(), FString(), PlaceUuid, PreviewToken));
	TestFalse(TEXT("a preview ignores a signed-in token it should not have"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(*Uuid, true), true, TEXT("token"), FString(), PlaceUuid, PreviewToken));
	TestFalse(TEXT("a preview with a place id that is not a uuid: no resolve"),
		FMantleStorage::PlanLocalAvatarResolve(PlaceWith(TEXT("plc_preview01"), true), true, FString(), TEXT("creator"), PlaceUuid, PreviewToken));

	// The preview token is read only in a preview, trimmed, and blank means none.
	TestEqual(TEXT("in a preview the value is trimmed"), FMantleConnection::PreviewCreatorTokenFor(true, TEXT("  abc \n")), FString(TEXT("abc")));
	TestTrue(TEXT("in a preview a blank value is none"), FMantleConnection::PreviewCreatorTokenFor(true, TEXT("   ")).IsEmpty());
	TestTrue(TEXT("outside a preview the variable is ignored"), FMantleConnection::PreviewCreatorTokenFor(false, TEXT("abc")).IsEmpty());
	FPlatformMisc::SetEnvironmentVar(TEXT("MANTLE_PREVIEW_CREATOR_TOKEN"), TEXT("abc"));
	TestTrue(TEXT("this process is not a preview, so the variable is not read"), FMantleConnection::ResolvePreviewCreatorToken().IsEmpty());
	FPlatformMisc::SetEnvironmentVar(TEXT("MANTLE_PREVIEW_CREATOR_TOKEN"), TEXT(""));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
