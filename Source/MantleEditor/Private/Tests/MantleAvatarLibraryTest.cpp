// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarLibrary.h"
#include "MantleAvatarConverter.h"
#include "MantleBulkUpload.h"
#include "MantleBulkUploadWork.h"
#include "MantleEditorActions.h"
#include "MantleParametricOutfit.h"
#include "MantleCosmeticPackage.h"
#include "MantleCosmeticUpload.h"
#include "MantleAvatarContract.h"
#include "MantlePlaceLimits.h"
#include "MantlePreviewClient.h"
#include "MantlePreviewExport.h"
#include "MantlePlaceStorage.h"
#include "MantleSha256.h"

#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// mantle#296 phase 1, C1: the two-use upload body, the place-use asset flag, offer changes, the avatar-item list, the place's
// avatarStorage rules (add, re-pin, the 1,000 cap) and the resumable bulk upload. Pure: no network, no editor level.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleAvatarLibraryTestPrivate
{
	TSharedPtr<FJsonObject> Read(const FString& Json)
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
		return Object;
	}

	/** A clothing-like accessory package with the offers given. */
	FMantleCosmeticPackage MakeItem(const TCHAR* Wear, const TCHAR* Place, const bool bDeclared)
	{
		FMantleCosmeticPackage Package;
		Package.Class = EMantleCosmeticClass::Accessory;
		Package.Slot = TEXT("hat");
		Package.Name = TEXT("Test hat");
		Package.Description = TEXT("A hat.");
		Package.WearOffer = Wear;
		Package.PlaceOffer = Place;
		Package.RightsDeclarationVersion = bDeclared ? FString(MantleRights::DeclarationVersion) : FString();
		Package.ThumbnailKey = TEXT("thumbnail");
		Package.MeshKey = TEXT("mesh");
		Package.Materials.AddDefaulted_GetRef().AlbedoKey = TEXT("albedo");
		const auto AddAsset = [&Package](const TCHAR* Key, const TCHAR* Kind, uint8 Seed)
		{
			FMantleCosmeticUploadAsset& Asset = Package.Assets.AddDefaulted_GetRef();
			Asset.Key = Key;
			Asset.Label = Key;
			Asset.Options.Kind = Kind;
			Asset.Bytes.Init(Seed, 64);
			Asset.Hash = FMantleSha256::AssetHash(Asset.Bytes);
		};
		AddAsset(TEXT("thumbnail"), TEXT("texture"), 1);
		AddAsset(TEXT("mesh"), TEXT("mesh"), 2);
		AddAsset(TEXT("albedo"), TEXT("texture"), 3);
		return Package;
	}

	TMap<FString, FString> Ids(const FMantleCosmeticPackage& Package)
	{
		TMap<FString, FString> Result;
		int32 Next = 1;
		for (const FMantleCosmeticUploadAsset& Asset : Package.Assets)
		{
			Result.Add(Asset.Key, FString::Printf(TEXT("ast_u%032x"), Next++));
		}
		return Result;
	}

	FMantleApiResult Ok(const FString& Body)
	{
		FMantleApiResult Result;
		Result.bSuccess = true;
		Result.StatusCode = 200;
		Result.Body = Body;
		return Result;
	}

	/** A Mantle that takes everything and notes how each file was sent. */
	class FRecordingMantle : public IMantleUploadTransport
	{
	public:
		TArray<bool> PlaceFlags;
		TMap<FString, FString> IdByHash;
		FString CreatedBody;

		virtual void Send(const FMantleUploadCallRequest& Request, FMantleApiCallback OnDone) override
		{
			Pending.Emplace(Answer(Request), OnDone);
		}

		void Flush()
		{
			TArray<TPair<FMantleApiResult, FMantleApiCallback>> Batch = MoveTemp(Pending);
			Pending.Reset();
			for (TPair<FMantleApiResult, FMantleApiCallback>& Item : Batch)
			{
				Item.Value.ExecuteIfBound(Item.Key);
			}
		}

	private:
		TArray<TPair<FMantleApiResult, FMantleApiCallback>> Pending;

		static FString AssetJson(const FString& Id, const FString& Hash, const FString& Kind, const bool bCreated)
		{
			return FString::Printf(TEXT("{\"id\":\"%s\",\"hash\":\"%s\",\"kind\":\"%s\",\"status\":\"approved\",\"cookState\":\"passed\",\"moderationState\":\"passed\",\"created\":%s}"),
				*Id, *Hash, *Kind, bCreated ? TEXT("true") : TEXT("false"));
		}

		FMantleApiResult Answer(const FMantleUploadCallRequest& Request)
		{
			switch (Request.Call)
			{
			case EMantleUploadCall::DiffAssets:
				{
					FString Unknown;
					for (const FString& Hash : Request.Hashes)
					{
						Unknown += FString::Printf(TEXT("%s\"%s\""), Unknown.IsEmpty() ? TEXT("") : TEXT(","), *Hash);
					}
					return Ok(FString::Printf(TEXT("{\"known\":[],\"unknown\":[%s]}"), *Unknown));
				}
			case EMantleUploadCall::UploadAsset:
				{
					PlaceFlags.Add(Request.bPlaceUse);
					const FString Hash = Request.Bytes ? FMantleSha256::AssetHash(*Request.Bytes) : FString();
					const FString Id = FString::Printf(TEXT("ast_u%032x"), IdByHash.Num() + 1);
					IdByHash.Add(Hash, Id);
					return Ok(AssetJson(Id, Hash, Request.Options.Kind, true));
				}
			case EMantleUploadCall::CreateItem:
				CreatedBody = Request.Json;
				return Ok(TEXT("{\"id\":\"itm_u000000000000000000000000000000b1\",\"status\":\"approved\",\"moderationState\":\"passed\"}"));
			default:
				return Ok(TEXT("{\"id\":\"itm_u000000000000000000000000000000b1\",\"status\":\"approved\",\"moderationState\":\"passed\"}"));
			}
		}
	};

	bool RunToEnd(const FMantleCosmeticPackage& Package, const TSharedRef<FRecordingMantle>& Mantle)
	{
		double Now = 1000.0;
		const TSharedRef<FMantleCosmeticUploadSession> Session = MakeShared<FMantleCosmeticUploadSession>(Package, Mantle, FString(), [&Now] { return Now; });
		Session->Start();
		for (int32 Step = 0; Step < 2000 && !Session->IsFinished(); ++Step)
		{
			Mantle->Flush();
			Session->Tick();
			Now += 0.5;
		}
		return Session->Succeeded();
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// 1. The upload body.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleAvatarUploadBodyTest, "Mantle.Library.AvatarItems.UploadBody",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarUploadBodyTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarLibraryTestPrivate;
	FString Json;
	FString Error;

	// Both uses public: each offer is sent on its own, with the declaration, and the old visibility is gone.
	FMantleCosmeticPackage Both = MakeItem(TEXT("public"), TEXT("public"), true);
	Both.Tags = FMantleCosmeticPackage::ParseTags(TEXT(" Red Hat, vintage,RED HAT ,"));
	if (TestTrue(TEXT("both public is made"), Both.MakeItemJson(Ids(Both), Json, Error)))
	{
		const TSharedPtr<FJsonObject> Item = Read(Json);
		TestEqual(TEXT("wearOffer"), Item->GetStringField(TEXT("wearOffer")), FString(TEXT("public")));
		TestEqual(TEXT("placeOffer"), Item->GetStringField(TEXT("placeOffer")), FString(TEXT("public")));
		TestFalse(TEXT("no visibility field"), Item->HasField(TEXT("visibility")));
		TestEqual(TEXT("the declaration"), Item->GetStringField(TEXT("rightsDeclarationVersion")), FString(MantleRights::DeclarationVersion));
		const TArray<TSharedPtr<FJsonValue>>& Tags = Item->GetArrayField(TEXT("tags"));
		TestEqual(TEXT("tags are lowercased and deduplicated"), Tags.Num(), 2);
		TestEqual(TEXT("first tag"), Tags[0]->AsString(), FString(TEXT("red hat")));
	}

	// Only me for wearing, public for place use: still needs the declaration, because one use is public.
	const FMantleCosmeticPackage Mixed = MakeItem(TEXT("owner"), TEXT("public"), false);
	TestFalse(TEXT("a public place offer needs the declaration"), Mixed.MakeItemJson(Ids(Mixed), Json, Error));

	// Private both ways: no declaration is sent.
	const FMantleCosmeticPackage Quiet = MakeItem(TEXT("owner"), TEXT("off"), false);
	if (TestTrue(TEXT("Only me and off is made"), Quiet.MakeItemJson(Ids(Quiet), Json, Error)))
	{
		const TSharedPtr<FJsonObject> Item = Read(Json);
		TestFalse(TEXT("no declaration"), Item->HasField(TEXT("rightsDeclarationVersion")));
		TestEqual(TEXT("place use off"), Item->GetStringField(TEXT("placeOffer")), FString(TEXT("off")));
	}

	// At least one use must be on, and nothing is pre-selected.
	const FMantleCosmeticPackage BothOff = MakeItem(TEXT("off"), TEXT("off"), false);
	TestFalse(TEXT("both off is refused"), BothOff.MakeItemJson(Ids(BothOff), Json, Error));
	const FMantleCosmeticPackage Unchosen = MakeItem(TEXT(""), TEXT("owner"), false);
	TestFalse(TEXT("an unchosen use is refused"), Unchosen.MakeItemJson(Ids(Unchosen), Json, Error));

	// Tags: at most 8, 24 characters, letters digits space - and _.
	FMantleCosmeticPackage TooMany = MakeItem(TEXT("owner"), TEXT("off"), false);
	TooMany.Tags = FMantleCosmeticPackage::ParseTags(TEXT("a,b,c,d,e,f,g,h,i"));
	TestFalse(TEXT("nine tags are refused"), TooMany.MakeItemJson(Ids(TooMany), Json, Error));
	TestTrue(TEXT("eight are fine"), FMantleCosmeticPackage::TagsError(FMantleCosmeticPackage::ParseTags(TEXT("a,b,c,d,e,f,g,h"))).IsEmpty());
	TestFalse(TEXT("25 characters are refused"), FMantleCosmeticPackage::TagsError(FMantleCosmeticPackage::ParseTags(FString::ChrN(25, TEXT('a')))).IsEmpty());
	TestTrue(TEXT("24 are fine"), FMantleCosmeticPackage::TagsError(FMantleCosmeticPackage::ParseTags(FString::ChrN(24, TEXT('a')))).IsEmpty());
	TestFalse(TEXT("a symbol is refused"), FMantleCosmeticPackage::TagsError(FMantleCosmeticPackage::ParseTags(TEXT("hat!"))).IsEmpty());
	TestFalse(TEXT("two spaces in a row are refused"), FMantleCosmeticPackage::TagsError(FMantleCosmeticPackage::ParseTags(TEXT("red  hat"))).IsEmpty());

	// A new version leaves who can use the item alone: a draft with fresh picks (or none at all) cannot lower a public item.
	for (const bool bPublicDraft : { false, true })
	{
		FMantleCosmeticPackage Version = bPublicDraft ? MakeItem(TEXT("public"), TEXT("public"), true) : MakeItem(TEXT("owner"), TEXT("off"), false);
		Version.Tags = FMantleCosmeticPackage::ParseTags(TEXT("red"));
		if (TestTrue(TEXT("the version body is made"), Version.MakeItemPatchJson(Ids(Version), Json, Error)))
		{
			const TSharedPtr<FJsonObject> Item = Read(Json);
			TestFalse(TEXT("no wearOffer is sent"), Item->HasField(TEXT("wearOffer")));
			TestFalse(TEXT("no placeOffer is sent"), Item->HasField(TEXT("placeOffer")));
			TestFalse(TEXT("no tags are sent"), Item->HasField(TEXT("tags")));
			TestFalse(TEXT("no declaration is sent or cleared"), Item->HasField(TEXT("rightsDeclarationVersion")));
			TestTrue(TEXT("the new files are"), Item->HasField(TEXT("thumbnailAssetId")));
		}
	}
	// Even a draft that never picked an offer makes a version body: the picks are not read.
	FMantleCosmeticPackage Unpicked = MakeItem(TEXT("owner"), TEXT("off"), false);
	Unpicked.WearOffer.Reset();
	Unpicked.PlaceOffer.Reset();
	TestTrue(TEXT("a version with no offers picked is made"), Unpicked.MakeItemPatchJson(Ids(Unpicked), Json, Error));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// 1b. Files of an item with place use on go to the place upload bucket.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleAvatarPlaceUseFlagTest, "Mantle.Library.AvatarItems.PlaceUseFlag",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarPlaceUseFlagTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarLibraryTestPrivate;
	const TSharedRef<FRecordingMantle> WithPlaceUse = MakeShared<FRecordingMantle>();
	if (!TestTrue(TEXT("an item with place use uploads"), RunToEnd(MakeItem(TEXT("owner"), TEXT("owner"), false), WithPlaceUse)))
	{
		return false;
	}
	TestEqual(TEXT("all three files were sent"), WithPlaceUse->PlaceFlags.Num(), 3);
	TestFalse(TEXT("every file carries the place-use flag"), WithPlaceUse->PlaceFlags.Contains(false));
	TestTrue(TEXT("the item was created with both offers"), WithPlaceUse->CreatedBody.Contains(TEXT("\"placeOffer\":\"owner\"")));

	const TSharedRef<FRecordingMantle> WearOnly = MakeShared<FRecordingMantle>();
	TestTrue(TEXT("a wear-only item uploads"), RunToEnd(MakeItem(TEXT("owner"), TEXT("off"), false), WearOnly));
	TestEqual(TEXT("its files were sent"), WearOnly->PlaceFlags.Num(), 3);
	TestFalse(TEXT("none carries the place-use flag"), WearOnly->PlaceFlags.Contains(true));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// 2. Changing an offer.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleAvatarOfferChangeTest, "Mantle.Library.AvatarItems.OfferChange",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarOfferChangeTest::RunTest(const FString& Parameters)
{
	// Only the use being changed is in the body.
	const TSharedPtr<FJsonObject> Place = MantleAvatarLibraryTestPrivate::Read(FMantleAvatarLibrary::MakeOfferPatch(FString(), TEXT("owner"), FString()));
	TestFalse(TEXT("wear is left alone"), Place->HasField(TEXT("wearOffer")));
	TestEqual(TEXT("place use is set"), Place->GetStringField(TEXT("placeOffer")), FString(TEXT("owner")));
	TestFalse(TEXT("no declaration for a lowering"), Place->HasField(TEXT("rightsDeclarationVersion")));
	const TSharedPtr<FJsonObject> Raise = MantleAvatarLibraryTestPrivate::Read(FMantleAvatarLibrary::MakeOfferPatch(TEXT("public"), FString(), TEXT("2026-10-06")));
	TestEqual(TEXT("a raise sends the declaration"), Raise->GetStringField(TEXT("rightsDeclarationVersion")), FString(TEXT("2026-10-06")));

	TestTrue(TEXT("Public to Only me lowers"), FMantleAvatarLibrary::IsLowering(TEXT("public"), TEXT("owner")));
	TestTrue(TEXT("Public to Off lowers"), FMantleAvatarLibrary::IsLowering(TEXT("public"), TEXT("off")));
	TestTrue(TEXT("Only me to Off lowers"), FMantleAvatarLibrary::IsLowering(TEXT("owner"), TEXT("off")));
	TestFalse(TEXT("Off to Only me does not lower"), FMantleAvatarLibrary::IsLowering(TEXT("off"), TEXT("owner")));
	TestTrue(TEXT("Only me to Public raises"), FMantleAvatarLibrary::IsRaisingToPublic(TEXT("owner"), TEXT("public")));
	TestFalse(TEXT("Public to Public does not"), FMantleAvatarLibrary::IsRaisingToPublic(TEXT("public"), TEXT("public")));

	TestFalse(TEXT("both off is a problem"), FMantleAvatarLibrary::OffersProblem(TEXT("off"), TEXT("off")).IsEmpty());
	TestTrue(TEXT("one on is fine"), FMantleAvatarLibrary::OffersProblem(TEXT("off"), TEXT("public")).IsEmpty());

	// The line before the creator confirms says nobody new, and that holders keep it.
	const FString Line = FMantleAvatarLibrary::LoweringLine(TEXT("place use"));
	TestTrue(TEXT("nobody new"), Line.Contains(TEXT("Nobody new")));
	TestTrue(TEXT("holders keep it"), Line.Contains(TEXT("keeps it")) && Line.Contains(TEXT("places that store it")));

	// Retire or delete: the backend decides, and the answer says which.
	TestTrue(TEXT("retired is said"), FMantleAvatarLibrary::DescribeRetireResult(TEXT("Hat"), TEXT("retired")).Contains(TEXT("retired")));
	TestTrue(TEXT("deleted is said"), FMantleAvatarLibrary::DescribeRetireResult(TEXT("Hat"), FString()).Contains(TEXT("deleted")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// 3. The browser's list and Get.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleAvatarLibraryListTest, "Mantle.Library.AvatarItems.List",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarLibraryListTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("all items, first page"), FMantleAvatarLibrary::MakeListPath(false, FString(), {}, FString(), FString(), 24),
		FString(TEXT("/library/avatar-items?limit=24")));
	TestEqual(TEXT("a slot, tags and a cursor"), FMantleAvatarLibrary::MakeListPath(false, TEXT("Top"), { TEXT(" Red "), TEXT("vintage") }, FString(), TEXT("abc"), 10),
		FString(TEXT("/library/avatar-items?limit=10&slot=top&tags=red%2Cvintage&cursor=abc")));
	TestEqual(TEXT("the caller's own items take no tag filter"), FMantleAvatarLibrary::MakeListPath(true, FString(), { TEXT("red") }, TEXT("hat"), FString(), 24),
		FString(TEXT("/me/avatar/creations?limit=24")));
	TestEqual(TEXT("Get is for place use"), FMantleAvatarLibrary::GetPath(TEXT("itm_u00000000000000000000000000000001")),
		FString(TEXT("/me/avatar/items/itm_u00000000000000000000000000000001?use=place")));

	TArray<FMantleAvatarLibraryItem> Items;
	FString Next;
	FString Error;
	const FString Catalog = TEXT("{\"items\":[{\"id\":\"itm_u00000000000000000000000000000001\",\"slot\":\"top\",\"kind\":\"garment\",\"name\":\"Red jacket\",\"description\":\"\",")
		TEXT("\"thumbnailUrl\":\"/assets/x\",\"version\":3,\"owned\":false,\"tags\":[\"red\",\"vintage\"],\"creator\":{\"displayName\":\"Pat\",\"official\":false}}],\"nextCursor\":\"n1\"}");
	if (!TestTrue(TEXT("a catalog page is read"), FMantleAvatarLibrary::ParsePage(Catalog, false, Items, Next, Error)) || !TestEqual(TEXT("one item"), Items.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("next cursor"), Next, FString(TEXT("n1")));
	TestEqual(TEXT("tags"), Items[0].Tags.Num(), 2);
	TestEqual(TEXT("creator"), Items[0].CreatorName, FString(TEXT("Pat")));
	const FMantleLibraryCard Card = FMantleAvatarLibrary::ToCard(Items[0]);
	TestFalse(TEXT("not got: Get is offered"), Card.CanUse());
	TestEqual(TEXT("a place pins the served version"), Card.LatestVersion, 3);
	TestEqual(TEXT("active"), Card.Status, FString(TEXT("active")));
	TestTrue(TEXT("Get says it gives place use only"), FMantleAvatarLibrary::GetNote().Contains(TEXT("place use only")));

	const FString Mine = TEXT("{\"items\":[{\"id\":\"itm_u00000000000000000000000000000002\",\"slot\":\"hair\",\"name\":\"Bob\",\"version\":2,\"approvedVersion\":1,")
		TEXT("\"status\":\"retired\",\"wearOffer\":\"public\",\"placeOffer\":\"owner\",\"placeOfferNext\":\"public\",\"tags\":[]}]}");
	if (TestTrue(TEXT("the own list is read"), FMantleAvatarLibrary::ParsePage(Mine, true, Items, Next, Error)) && TestEqual(TEXT("one item"), Items.Num(), 1))
	{
		TestTrue(TEXT("it is the caller's"), Items[0].bMine);
		TestTrue(TEXT("retired is read"), Items[0].IsRetired());
		const FMantleLibraryCard MineCard = FMantleAvatarLibrary::ToCard(Items[0]);
		TestFalse(TEXT("a retired item is not usable: held, not offered"), MineCard.Status == TEXT("active"));
		TestEqual(TEXT("the pin is the approved version"), MineCard.LatestVersion, 1);
		TestTrue(TEXT("the line says retired and held"), FMantleAvatarLibrary::OffersLine(Items[0]).Contains(TEXT("Retired")));
	}
	TestFalse(TEXT("an answer that is not a list is refused"), FMantleAvatarLibrary::ParsePage(TEXT("{}"), false, Items, Next, Error));

	// L5b: the held list, with retired items marked; the own list's thumbnails.
	TestEqual(TEXT("the held list asks for place use"), FMantleAvatarLibrary::MakeListPath(false, FString(), { TEXT("red") }, TEXT("hat"), FString(), 24, true),
		FString(TEXT("/me/avatar/items?use=place&limit=24")));
	const FString Held = TEXT("{\"items\":[{\"id\":\"itm_u00000000000000000000000000000003\",\"slot\":\"top\",\"name\":\"Old tee\",\"version\":2,\"owned\":true,\"retired\":true,\"tags\":[]},")
		TEXT("{\"id\":\"itm_u00000000000000000000000000000004\",\"slot\":\"top\",\"name\":\"Tee\",\"version\":1,\"owned\":true,\"tags\":[]}]}");
	if (TestTrue(TEXT("the held list is read"), FMantleAvatarLibrary::ParsePage(Held, false, Items, Next, Error)) && TestEqual(TEXT("two held items"), Items.Num(), 2))
	{
		TestTrue(TEXT("the retired one is marked"), Items[0].bHeldRetired);
		TestFalse(TEXT("the other is not"), Items[1].bHeldRetired);
		TestTrue(TEXT("held, not offered is said"), FMantleAvatarLibrary::OffersLine(Items[0]).Contains(TEXT("not offered")));
		TestTrue(TEXT("a held retired item can still go in a place"), FMantleAvatarLibrary::ToCard(Items[0]).Status == TEXT("active"));
	}
	const FString WithPicture = TEXT("{\"items\":[{\"id\":\"itm_u00000000000000000000000000000005\",\"slot\":\"hair\",\"name\":\"Bob\",\"version\":1,\"approvedVersion\":1,")
		TEXT("\"status\":\"approved\",\"wearOffer\":\"owner\",\"placeOffer\":\"owner\",\"thumbnailUrl\":\"/assets/t.png\"}]}");
	if (TestTrue(TEXT("the own list with a picture is read"), FMantleAvatarLibrary::ParsePage(WithPicture, true, Items, Next, Error)) && TestEqual(TEXT("one"), Items.Num(), 1))
	{
		TestEqual(TEXT("the own item has its picture"), FMantleAvatarLibrary::ToCard(Items[0]).ThumbnailUrl, FString(TEXT("/assets/t.png")));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// 4. The place's avatarStorage: add, re-pin and the 1,000 cap.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleAvatarStorageRulesTest, "Mantle.Library.AvatarItems.AvatarStorage",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarStorageRulesTest::RunTest(const FString& Parameters)
{
	const auto ItemId = [](const int32 Number) { return FString::Printf(TEXT("itm_u%032x"), Number); };
	TArray<FMantleAvatarStorageEntry> Entries;

	// Add: a name from the item's, pinned at the current version, kind avatarItem.
	FMantleAvatarAddPlan Plan = FMantleAvatarStorage::PlanAdd(Entries, ItemId(1), TEXT("Red jacket"), 3, TEXT("active"));
	if (!TestTrue(TEXT("an active item is added"), (Plan.Result) == EMantleAvatarAdd::Added))
	{
		return false;
	}
	TestEqual(TEXT("the name"), Plan.Entry.Name, FString(TEXT("Red_jacket")));
	TestEqual(TEXT("the kind"), Plan.Entry.Kind, FString(TEXT("avatarItem")));
	TestEqual(TEXT("pinned at the current version"), Plan.Entry.Version, 3);
	Entries.Add(Plan.Entry);

	// The same item again is not a second entry; another item with the same name gets a number.
	TestTrue(TEXT("the same item is already stored"), (FMantleAvatarStorage::PlanAdd(Entries, ItemId(1), TEXT("Red jacket"), 4, TEXT("active")).Result) == EMantleAvatarAdd::AlreadyStored);
	Plan = FMantleAvatarStorage::PlanAdd(Entries, ItemId(2), TEXT("red jacket"), 1, TEXT("active"));
	TestTrue(TEXT("a second item with that name"), (Plan.Result) == EMantleAvatarAdd::Added);
	TestEqual(TEXT("gets a number, ignoring case"), Plan.Entry.Name, FString(TEXT("red_jacket_2")));
	TestTrue(TEXT("a retired or unapproved item is not added"), (FMantleAvatarStorage::PlanAdd(Entries, ItemId(9), TEXT("Old"), 1, TEXT("retired")).Result) == EMantleAvatarAdd::Invalid);
	TestTrue(TEXT("an item with no approved version is not added"), (FMantleAvatarStorage::PlanAdd(Entries, ItemId(9), TEXT("New"), 0, TEXT("active")).Result) == EMantleAvatarAdd::Invalid);

	// Re-pin: only when the creator moves it, and only up.
	TestEqual(TEXT("a newer version is found"), FMantleAvatarStorage::FindUpdatable(Entries, ItemId(1), 5), 0);
	TestEqual(TEXT("the same version is not"), FMantleAvatarStorage::FindUpdatable(Entries, ItemId(1), 3), static_cast<int32>(INDEX_NONE));
	FString Message;
	TestEqual(TEXT("nothing moves by itself"), Entries[0].Version, 3);
	TestTrue(TEXT("moving it up works"), FMantleAvatarStorage::Repin(Entries, ItemId(1), 5, Message));
	TestEqual(TEXT("it is now v5"), Entries[0].Version, 5);
	TestFalse(TEXT("moving it back does not"), FMantleAvatarStorage::Repin(Entries, ItemId(1), 4, Message));
	TestFalse(TEXT("an item that is not stored does not"), FMantleAvatarStorage::Repin(Entries, ItemId(7), 2, Message));

	// The cap: 1,000 entries (Joshua's), checked on add and by the schema's rules.
	TArray<FMantleAvatarStorageEntry> Full;
	for (int32 Index = 0; Index < FMantlePlaceLimits::MaxAvatarStorageEntries; ++Index)
	{
		FMantleAvatarStorageEntry Entry;
		Entry.Name = FString::Printf(TEXT("Item_%d"), Index);
		Entry.Kind = TEXT("avatarItem");
		Entry.Item = ItemId(1000 + Index);
		Entry.Version = 1;
		Full.Add(Entry);
	}
	TestEqual(TEXT("the cap is 1,000"), FMantlePlaceLimits::MaxAvatarStorageEntries, 1000);
	TestEqual(TEXT("1,000 entries are valid"), FMantleStorage::CheckAvatarEntries(Full).Num(), 0);
	TestTrue(TEXT("the 1,001st is refused"), (FMantleAvatarStorage::PlanAdd(Full, ItemId(5000), TEXT("One more"), 1, TEXT("active")).Result) == EMantleAvatarAdd::Full);
	TArray<FMantleAvatarStorageEntry> Over = Full;
	FMantleAvatarStorageEntry Extra;
	Extra.Name = TEXT("Extra");
	Extra.Kind = TEXT("avatarItem");
	Extra.Item = ItemId(5001);
	Over.Add(Extra);
	TestTrue(TEXT("a list of 1,001 is a problem the validator names"), FMantleStorage::CheckAvatarEntries(Over).Num() > 0);
	TestTrue(TEXT("the warning says how many to remove"), FMantleAvatarStorage::OverCapWarning(1001).Contains(TEXT("remove 1")));
	TestTrue(TEXT("no warning within the cap"), FMantleAvatarStorage::OverCapWarning(1000).IsEmpty());

	// L5b: the owner resolve's reasons name each unusable entry, in plain words.
	const FString ResolveAnswer = FString::Printf(TEXT("{\"items\":[],\"missing\":[{\"kind\":\"avatarItem\",\"item\":\"%s\",\"version\":3,\"reason\":\"not_held\"},")
		TEXT("{\"kind\":\"avatarItem\",\"item\":\"%s\",\"version\":9,\"reason\":\"version_not_found\"},{\"kind\":\"customAvatar\",\"item\":\"%s\",\"version\":1,\"reason\":\"not_found\"}]}"),
		*ItemId(1), *ItemId(2), *ItemId(3));
	const TArray<FMantleAvatarMissing> Missing = FMantleAvatarStorage::ParseMissing(ResolveAnswer);
	if (TestEqual(TEXT("three missing entries are read"), Missing.Num(), 3))
	{
		TestEqual(TEXT("the reason"), Missing[0].Reason, FString(TEXT("not_held")));
		TestTrue(TEXT("not_held names the entry"), FMantleAvatarStorage::DescribeMissing(Entries, Missing[0]).Contains(TEXT("\"Red_jacket\" is not in your library for place use")));
		TestTrue(TEXT("version_not_found names the version"), FMantleAvatarStorage::DescribeMissing(Entries, Missing[1]).Contains(TEXT("version 9")));
		TestTrue(TEXT("a custom avatar is said plainly"), FMantleAvatarStorage::DescribeMissing(Entries, Missing[2]).Contains(TEXT("custom avatar")));
	}
	// not_found covers a private, taken-down, never-approved or missing item: the sentence claims none of those.
	const FString NotFound = FMantleAvatarStorage::DescribeMissing(Entries, FMantleAvatarMissing{ TEXT("avatarItem"), ItemId(1), 1, TEXT("not_found") });
	TestTrue(TEXT("not_found says not found or not available"), NotFound.Contains(TEXT("was not found, or is not available to you")));
	TestFalse(TEXT("and does not say deleted, taken down or private"), NotFound.Contains(TEXT("deleted")) || NotFound.Contains(TEXT("taken down")) || NotFound.Contains(TEXT("private")) || NotFound.Contains(TEXT("exist")));
	TestFalse(TEXT("not_held is not worded as not_found"), FMantleAvatarStorage::DescribeMissing(Entries, Missing[0]).Contains(TEXT("not found")));
	TestEqual(TEXT("an answer with nothing missing reads empty"), FMantleAvatarStorage::ParseMissing(TEXT("{\"items\":[],\"missing\":[]}")).Num(), 0);
	TestTrue(TEXT("every reason has its own sentence"), FMantleAvatarStorage::DescribeMissing(Entries, FMantleAvatarMissing{ TEXT("avatarItem"), ItemId(1), 1, TEXT("taken_down") }).Contains(TEXT("taken down"))
		&& FMantleAvatarStorage::DescribeMissing(Entries, FMantleAvatarMissing{ TEXT("avatarItem"), ItemId(1), 1, TEXT("place_off") }).Contains(TEXT("no longer offered"))
		&& FMantleAvatarStorage::DescribeMissing(Entries, FMantleAvatarMissing{ TEXT("avatarItem"), ItemId(1), 1, TEXT("no_approved_version") }).Contains(TEXT("no approved version")));
	const TSharedPtr<FJsonObject> ResolveBody = MantleAvatarLibraryTestPrivate::Read(FMantleAvatarStorage::MakeResolveBody(Entries));
	TestTrue(TEXT("the resolve body carries every entry"), ResolveBody.IsValid() && ResolveBody->GetArrayField(TEXT("entries")).Num() == Entries.Num());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// 6. The resumable bulk upload.

namespace MantleAvatarLibraryTestPrivate
{
	/** A worker the test controls: each Start takes the next scripted outcome, and the run finishes after Ticks ticks. */
	class FScriptedWork : public IMantleBulkWork
	{
	public:
		struct FShared
		{
			TArray<FString> Started;
			/** Outcomes by start order: "ok", "fail", "limit". Past the end: ok. */
			TArray<FString> Outcomes;
		};
		explicit FScriptedWork(TSharedRef<FShared> InShared) : Shared(InShared) {}

		virtual bool Start(const FMantleBulkJob& Job, FString& OutError) override
		{
			Outcome = Shared->Outcomes.IsValidIndex(Shared->Started.Num()) ? Shared->Outcomes[Shared->Started.Num()] : FString(TEXT("ok"));
			Shared->Started.Add(Job.AssetPath);
			ItemId = FString::Printf(TEXT("itm_u%032x"), Shared->Started.Num());
			return true;
		}
		virtual void Tick() override { ++Ticks; }
		virtual FMantleBulkWorkStatus GetStatus() const override
		{
			FMantleBulkWorkStatus Status;
			Status.bFinished = Ticks >= 2;
			Status.bSucceeded = Status.bFinished && Outcome == TEXT("ok");
			Status.bRateLimited = Status.bFinished && Outcome == TEXT("limit");
			Status.ItemId = Status.bSucceeded ? ItemId : FString();
			Status.Message = Status.bFinished && !Status.bSucceeded ? FString(TEXT("It did not go.")) : FString(TEXT("Uploading"));
			return Status;
		}
		virtual void Cancel() override {}

	private:
		TSharedRef<FShared> Shared;
		FString Outcome;
		FString ItemId;
		int32 Ticks = 0;
	};

	FMantleBulkJob MakeJob(const int32 Number)
	{
		FMantleBulkJob Job;
		Job.AssetPath = FString::Printf(TEXT("/Game/Clothes/Top_%d.Top_%d"), Number, Number);
		Job.ClassName = TEXT("garment");
		Job.Slot = TEXT("top");
		Job.Name = FString::Printf(TEXT("Top %d"), Number);
		Job.WearOffer = TEXT("owner");
		Job.PlaceOffer = TEXT("owner");
		return Job;
	}

	void Drive(FMantleBulkRunner& Runner, double& Now, const int32 Steps)
	{
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			Runner.Tick();
			Now += 1.0;
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBulkUploadResumeTest, "Mantle.Library.AvatarItems.BulkUploadResumes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBulkUploadResumeTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarLibraryTestPrivate;
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Mantle") / TEXT("Tests") / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("-bulk.json")));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
	const TSharedRef<FScriptedWork::FShared> Shared = MakeShared<FScriptedWork::FShared>();
	double Now = 100.0;
	const auto MakeRunner = [&]() { return MakeShared<FMantleBulkRunner>(File, [Shared]() -> TSharedRef<IMantleBulkWork> { return MakeShared<FScriptedWork>(Shared); }, [&Now] { return Now; }); };

	// Five items queued, and the run is stopped after two have finished (the editor closes).
	{
		const TSharedRef<FMantleBulkRunner> Runner = MakeRunner();
		FString Error;
		for (int32 Number = 1; Number <= 5; ++Number)
		{
			if (!TestTrue(*FString::Printf(TEXT("job %d is added (%s)"), Number, *Error), Runner->Add(MakeJob(Number), Error)))
			{
				return false;
			}
		}
		FString Duplicate;
		TestFalse(TEXT("the same asset and slot twice is refused"), Runner->Add(MakeJob(3), Duplicate));
		Runner->Start();
		// Each job: one tick to start, two to finish.
		while (Runner->GetList().Count(EMantleBulkJobState::Done) < 2)
		{
			Drive(*Runner, Now, 1);
		}
		// Mid-job when the editor goes away: the third job is Running on disk.
		Drive(*Runner, Now, 1);
		TestEqual(TEXT("two are done"), Runner->GetList().Count(EMantleBulkJobState::Done), 2);
	}
	const int32 StartedBeforeRestart = Shared->Started.Num();

	// The editor starts again: the list is on disk, the interrupted job goes back to waiting, finished jobs stay finished.
	const TSharedRef<FMantleBulkRunner> Resumed = MakeRunner();
	FString LoadError;
	if (!TestTrue(*FString::Printf(TEXT("the saved list loads (%s)"), *LoadError), Resumed->LoadSaved(LoadError)))
	{
		return false;
	}
	TestEqual(TEXT("five jobs came back"), Resumed->GetList().Jobs.Num(), 5);
	TestEqual(TEXT("two are still done"), Resumed->GetList().Count(EMantleBulkJobState::Done), 2);
	TestEqual(TEXT("none is running"), Resumed->GetList().Count(EMantleBulkJobState::Running), 0);
	TestEqual(TEXT("three wait"), Resumed->GetList().Count(EMantleBulkJobState::Waiting), 3);
	Resumed->Start();
	Drive(*Resumed, Now, 40);
	TestEqual(TEXT("all five are done"), Resumed->GetList().Count(EMantleBulkJobState::Done), 5);
	// Adding a finished one again is refused, so a folder added twice does not upload every item twice.
	FString AgainError;
	TestFalse(TEXT("a finished asset and slot added again is refused"), Resumed->Add(MakeJob(1), AgainError));
	TestTrue(TEXT("and it says it was already uploaded"), AgainError.Contains(TEXT("already uploaded")));
	TestEqual(TEXT("the list did not grow"), Resumed->GetList().Count(EMantleBulkJobState::Done), 5);

	// Nothing finished before the restart was sent again.
	TArray<FString> Counted;
	for (const FString& Path : Shared->Started)
	{
		Counted.Add(Path);
	}
	TestEqual(TEXT("the finished ones were not started again"), Shared->Started.Num() - StartedBeforeRestart, 3);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		TestEqual(*FString::Printf(TEXT("job %d was started once"), Index + 1), Counted.FilterByPredicate([&](const FString& Path) { return Path == MakeJob(Index + 1).AssetPath; }).Num(), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBulkUploadFailAndLimitTest, "Mantle.Library.AvatarItems.BulkUploadRetryAndLimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBulkUploadFailAndLimitTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarLibraryTestPrivate;
	const TSharedRef<FScriptedWork::FShared> Shared = MakeShared<FScriptedWork::FShared>();
	// Job 1 fails, job 2 hits the hourly limit once and then goes, job 3 goes.
	Shared->Outcomes = { TEXT("fail"), TEXT("limit"), TEXT("ok"), TEXT("ok") };
	double Now = 100.0;
	FMantleBulkRunner Runner(FString(), [Shared]() -> TSharedRef<IMantleBulkWork> { return MakeShared<FScriptedWork>(Shared); }, [&Now] { return Now; });
	Runner.RateLimitWait = 600.0f;
	FString Error;
	for (int32 Number = 1; Number <= 3; ++Number)
	{
		Runner.Add(MakeJob(Number), Error);
	}
	Runner.Start();
	Drive(Runner, Now, 12);
	TestTrue(TEXT("job 1 failed"), (Runner.GetList().Jobs[0].State) == EMantleBulkJobState::Failed);
	TestTrue(TEXT("with its reason"), Runner.GetList().Jobs[0].Message.Contains(TEXT("did not go")));

	// Job 2 waits out the limit: shown as a wait, not a failure, and nothing else starts meanwhile.
	TestTrue(TEXT("job 2 is waiting, not failed"), (Runner.GetList().Jobs[1].State) == EMantleBulkJobState::Waiting);
	TestTrue(TEXT("and says why"), Runner.GetList().Jobs[1].Message.Contains(TEXT("hourly upload limit")));
	TestTrue(TEXT("job 3 has not started"), (Runner.GetList().Jobs[2].State) == EMantleBulkJobState::Waiting);
	TestEqual(TEXT("two started so far"), Shared->Started.Num(), 2);

	Now += 700.0;
	Drive(Runner, Now, 12);
	TestTrue(TEXT("job 2 went after the wait"), (Runner.GetList().Jobs[1].State) == EMantleBulkJobState::Done);
	TestTrue(TEXT("job 3 went"), (Runner.GetList().Jobs[2].State) == EMantleBulkJobState::Done);

	// Retry puts the failed one back, and the run takes it.
	Runner.RetryFailed();
	TestTrue(TEXT("job 1 waits again"), (Runner.GetList().Jobs[0].State) == EMantleBulkJobState::Waiting);
	Runner.Start();
	Drive(Runner, Now, 8);
	TestTrue(TEXT("job 1 is done on the retry"), (Runner.GetList().Jobs[0].State) == EMantleBulkJobState::Done);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBulkPrepareDraftTest, "Mantle.Library.AvatarItems.BulkDraftIsPreparedLikeThePanels",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBulkPrepareDraftTest::RunTest(const FString& Parameters)
{
	// A bulk body job's draft gets its publication mode the way the panel's does (PrepareCosmeticBuild for the body's route), so the
	// two cannot drift: without it a body went up with no mode.
	USkeletalMesh* Converted = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMesh* AsIs = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	AsIs->GetPackage()->GetMetaData().SetValue(AsIs, FMantleAvatarConverter::RouteKey, LexToString(EMantleAvatarRoute::AsIs));

	const auto Prepared = [](UObject* Source, const EMantleCosmeticClass Class, const bool bThroughBulk)
	{
		FMantleCosmeticDraft Draft;
		Draft.Class = Class;
		Draft.Source = Source;
		TArray<FMantleCosmeticIssue> Blockers;
		if (bThroughBulk)
		{
			MantleBulkUploadWork::PrepareDraft(Draft, Blockers);
		}
		else
		{
			FMantleEditorActions::PrepareCosmeticBuild(Draft, FMantleEditorActions::CosmeticRouteOf(Source), Blockers);
		}
		return Draft.AvatarPublicationMode;
	};
	for (USkeletalMesh* Body : { Converted, AsIs })
	{
		const FString Panel = Prepared(Body, EMantleCosmeticClass::Avatar, false);
		TestEqual(TEXT("a bulk body gets the panel's publication mode"), Prepared(Body, EMantleCosmeticClass::Avatar, true), Panel);
		TestFalse(TEXT("and it has one"), Panel.IsEmpty());
	}
	TestEqual(TEXT("a converted body is published converted"), Prepared(Converted, EMantleCosmeticClass::Avatar, true), FString(TEXT("converted")));
	TestEqual(TEXT("an as-is body is published as-is"), Prepared(AsIs, EMantleCosmeticClass::Avatar, true), FString(TEXT("as_is")));
	TestTrue(TEXT("hair has none"), Prepared(Converted, EMantleCosmeticClass::Hair, true).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBulkAuthoredOnTest, "Mantle.Library.AvatarItems.BulkJobsCarryAuthoredOn",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBulkAuthoredOnTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarLibraryTestPrivate;
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Mantle") / TEXT("Tests") / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("-authored.json")));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
	const TSharedRef<FScriptedWork::FShared> Shared = MakeShared<FScriptedWork::FShared>();
	Shared->Outcomes = { TEXT("fail") };
	double Now = 100.0;
	const auto MakeRunner = [&]() { return MakeShared<FMantleBulkRunner>(File, [Shared]() -> TSharedRef<IMantleBulkWork> { return MakeShared<FScriptedWork>(Shared); }, [&Now] { return Now; }); };

	// A job carries the panel's Authored on body, and it survives a restart.
	const FString Body = TEXT("/Game/Bodies/SK_Body.SK_Body");
	{
		const TSharedRef<FMantleBulkRunner> Runner = MakeRunner();
		FMantleBulkJob Job = MakeJob(1);
		Job.AuthoredOn = Body;
		FString Error;
		TestTrue(TEXT("the job is added"), Runner->Add(Job, Error));
		Runner->Start();
		Drive(*Runner, Now, 8);
		TestTrue(TEXT("the job failed"), Runner->GetList().Jobs[0].State == EMantleBulkJobState::Failed);
		// The creator changes Authored on for the failed job, then retries it.
		const FString Other = TEXT("/Game/Bodies/SK_Other.SK_Other");
		TestTrue(TEXT("a failed job's Authored on can be changed"), Runner->SetAuthoredOn(0, Other));
		Runner->RetryOne(0);
		TestTrue(TEXT("and it is waiting again"), Runner->GetList().Jobs[0].State == EMantleBulkJobState::Waiting);
		TestEqual(TEXT("with the new body"), Runner->GetList().Jobs[0].AuthoredOn, Other);
		// The run stopped when nothing was left to do; a retry starts it again.
		Runner->Start();
		Drive(*Runner, Now, 8);
		TestTrue(TEXT("the retry went through"), Runner->GetList().Jobs[0].State == EMantleBulkJobState::Done);
		TestFalse(TEXT("a done job's Authored on is not changed"), Runner->SetAuthoredOn(0, Body));
		TestFalse(TEXT("nor one that is not in the list"), Runner->SetAuthoredOn(7, Body));
	}
	{
		const TSharedRef<FMantleBulkRunner> Resumed = MakeRunner();
		FString LoadError;
		TestTrue(TEXT("the list loads again"), Resumed->LoadSaved(LoadError));
		TestEqual(TEXT("Authored on was saved with the job"), Resumed->GetList().Jobs.Num() == 1 ? Resumed->GetList().Jobs[0].AuthoredOn : FString(), FString(TEXT("/Game/Bodies/SK_Other.SK_Other")));
	}

	// The draft takes it: an unknown body is refused in plain words; a real one is the draft's body.
	FMantleBulkJob Cube;
	Cube.AssetPath = TEXT("/Engine/BasicShapes/Cube.Cube");
	Cube.ClassName = LexToString(EMantleCosmeticClass::Accessory);
	Cube.Slot = TEXT("hat");
	Cube.WearOffer = TEXT("owner");
	Cube.PlaceOffer = TEXT("off");
	if (FMantleAvatarContract::Get() && LoadObject<UObject>(nullptr, *Cube.AssetPath))
	{
		FMantleCosmeticDraft Draft;
		FString Error;
		Cube.AuthoredOn = TEXT("/Game/NoSuchBody.NoSuchBody");
		TestFalse(TEXT("an unknown Authored on body is refused"), MantleBulkUploadWork::MakeDraft(Cube, Draft, Error));
		TestTrue(TEXT("naming Authored on"), Error.Contains(TEXT("Authored on")));
		const FString Skeletal = TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube");
		if (LoadObject<USkeletalMesh>(nullptr, *Skeletal))
		{
			Cube.AuthoredOn = Skeletal;
			FMantleCosmeticDraft WithBody;
			if (TestTrue(TEXT("a known body is accepted"), MantleBulkUploadWork::MakeDraft(Cube, WithBody, Error)))
			{
				TestTrue(TEXT("and is the draft's Authored on"), WithBody.AuthoringBody.IsValid() && WithBody.AuthoringBody->GetPathName() == Skeletal);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBulkOutfitFitBodiesTest, "Mantle.Library.AvatarItems.BulkOutfitGarmentGetsTheStandardFitBodies",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBulkOutfitFitBodiesTest::RunTest(const FString& Parameters)
{
	// Clothing from an Outfit uploads in sizes: the draft a bulk job makes gets the same fit bodies the panel's draft does
	// (MakeCosmeticDraft). Bulk once built a bare draft, and such clothing went up in one size. Both cases need their assets in
	// the project (the MantleAvatars project) and skip with a warning elsewhere.
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	if (!Contract)
	{
		AddWarning(TEXT("SKIPPED, not passed: the avatar contract is not available"));
		return true;
	}
	const auto BulkDraftOf = [this](const FString& Path, FMantleCosmeticDraft& OutDraft)
	{
		FMantleBulkJob Job;
		Job.AssetPath = Path;
		Job.ClassName = LexToString(EMantleCosmeticClass::Garment);
		Job.Slot = TEXT("top");
		Job.WearOffer = TEXT("owner");
		Job.PlaceOffer = TEXT("off");
		FString Error;
		const bool bMade = MantleBulkUploadWork::MakeDraft(Job, OutDraft, Error);
		TestTrue(*FString::Printf(TEXT("the bulk draft is made (%s)"), *Error), bMade);
		return bMade;
	};

	// A true parametric Outfit: the draft itself carries the standard fit bodies.
	const FString OutfitPath = TEXT("/Game/Girl/Mesh/Separated/Converted/SK_Girl_Body_Outfit/OA_SK_Clothes_Shirt.OA_SK_Clothes_Shirt");
	if (UObject* Outfit = LoadObject<UObject>(nullptr, *OutfitPath))
	{
		const FMantleCosmeticDraft Panel = FMantleEditorActions::MakeCosmeticDraft(EMantleCosmeticClass::Garment, Outfit, TEXT("top"), FString(), *Contract, EMantleFitSex::Auto);
		FMantleCosmeticDraft Bulk;
		if (BulkDraftOf(OutfitPath, Bulk))
		{
			TestTrue(TEXT("the panel's Outfit draft has fit bodies"), Panel.OutfitTargets.Num() > 0);
			TestEqual(TEXT("the bulk Outfit draft has the same fit bodies"), Bulk.OutfitTargets.Num(), Panel.OutfitTargets.Num());
		}
	}
	else
	{
		AddWarning(TEXT("SKIPPED, not passed: the OA_ Outfit is not in this project"));
	}

	// A plain skinned shirt is not a parametric Outfit: its sizes come from the standard-body route at check time (PrepareWrapped), not
	// from the draft's own fit bodies. So the same draft must give the same sizes whichever of the two made it.
	const FString ShirtPath = TEXT("/Game/Montana/SKM_M_LSleeveShirt.SKM_M_LSleeveShirt");
	if (USkeletalMesh* Shirt = LoadObject<USkeletalMesh>(nullptr, *ShirtPath))
	{
		const FMantleCosmeticDraft Panel = FMantleEditorActions::MakeCosmeticDraft(EMantleCosmeticClass::Garment, Shirt, TEXT("top"), FString(), *Contract, EMantleFitSex::Auto);
		FMantleCosmeticDraft Bulk;
		if (BulkDraftOf(ShirtPath, Bulk))
		{
			const auto Sizes = [&Contract](const FMantleCosmeticDraft& Draft, FString& OutWhy)
			{
				FMantleCosmeticDraft Wrapped;
				TArray<TStrongObjectPtr<UObject>> KeepAlive;
				TSharedPtr<void> Lease;
				FString RouteId, Note;
				const bool bWrapped = FMantleParametricOutfit::PrepareWrapped(Draft, *Contract, Wrapped, KeepAlive, Lease, OutWhy, nullptr, &RouteId, &Note);
				return bWrapped ? Wrapped.OutfitTargets.Num() : -1;
			};
			FString PanelWhy, BulkWhy;
			const int32 PanelSizes = Sizes(Panel, PanelWhy);
			const int32 BulkSizes = Sizes(Bulk, BulkWhy);
			TestTrue(*FString::Printf(TEXT("the panel's shirt draft is made in sizes (%s)"), *PanelWhy), PanelSizes > 0);
			TestEqual(*FString::Printf(TEXT("the bulk shirt draft is made in the same sizes (%s)"), *BulkWhy), BulkSizes, PanelSizes);
			TestEqual(TEXT("and has the same fit bodies of its own"), Bulk.OutfitTargets.Num(), Panel.OutfitTargets.Num());
		}
	}
	else
	{
		AddWarning(TEXT("The Montana shirt is not in this project; that case is skipped"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantlePreviewPlaceIdTest, "Mantle.Library.AvatarItems.TestLocallyCarriesTheRealPlaceId",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePreviewPlaceIdTest::RunTest(const FString& Parameters)
{
	// The client resolves a preview's stored avatar items only for a real place id (a uuid), so a published level's local export
	// carries its own id; a level never published keeps the preview's.
	const FString Real = TEXT("3f2b8c1e-9a4d-4e57-8b6a-1c2d3e4f5a6b");
	TestEqual(TEXT("the level's real id is written when known"), FMantlePreviewExport::ExportPlaceId(Real), Real);
	TestEqual(TEXT("an upper-case id is written as the client reads it"), FMantlePreviewExport::ExportPlaceId(Real.ToUpper()), Real);
	TestEqual(TEXT("the plc_ form of a place id is written as its uuid"), FMantlePreviewExport::ExportPlaceId(TEXT("plc_3f2b8c1e9a4d4e578b6a1c2d3e4f5a6b")), Real);
	TestEqual(TEXT("no id keeps the preview's own"), FMantlePreviewExport::ExportPlaceId(FString()), FString(TEXT("plc_preview01")));
	TestEqual(TEXT("something that is not a place id keeps the preview's own"), FMantlePreviewExport::ExportPlaceId(TEXT("plc_abc")), FString(TEXT("plc_preview01")));

	// What Test Locally says: nothing when there is nothing stored, or when the items will load; else one plain line.
	TestTrue(TEXT("no stored items: nothing to say"), FMantlePreviewExport::DescribeStoredAvatarItems(0, true, false).IsEmpty());
	TestTrue(TEXT("published and signed in: they load, nothing to say"), FMantlePreviewExport::DescribeStoredAvatarItems(3, true, true).IsEmpty());
	TestTrue(TEXT("never published: says they load after the first publish"), FMantlePreviewExport::DescribeStoredAvatarItems(3, true, false).Contains(TEXT("after its first publish")));
	TestTrue(TEXT("signed out: says to sign in"), FMantlePreviewExport::DescribeStoredAvatarItems(3, false, true).Contains(TEXT("Sign in")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantlePreviewTokenHandoffTest, "Mantle.Library.AvatarItems.PreviewTokenIsOnlyInTheChildEnvironment",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePreviewTokenHandoffTest::RunTest(const FString& Parameters)
{
	const FString Token = TEXT("secret-test-token-1234567890");
	TMap<FString, FString> Environment;
	Environment.Add(MantlePreviewClient::AvatarResolveTokenVariable, Token);

	// The variable is there inside the scope (a child created now inherits it) and gone after it, however the scope is left.
	TestTrue(TEXT("unset before"), FPlatformMisc::GetEnvironmentVariable(MantlePreviewClient::AvatarResolveTokenVariable).IsEmpty());
	{
		const MantlePreviewClient::FScopedChildEnvironment Scope(Environment);
		TestEqual(TEXT("set inside the scope"), FPlatformMisc::GetEnvironmentVariable(MantlePreviewClient::AvatarResolveTokenVariable), Token);
	}
	TestTrue(TEXT("unset after the scope"), FPlatformMisc::GetEnvironmentVariable(MantlePreviewClient::AvatarResolveTokenVariable).IsEmpty());

	// A launch that fails (the client does not exist) leaves nothing behind either.
	FMantlePreviewClientInfo Missing;
	Missing.Executable = TEXT("C:/NoSuchFolder/NoSuchClient.exe");
	FString Error;
	TestFalse(TEXT("the launch of a missing client fails"), MantlePreviewClient::Launch(Missing, TEXT("C:/NoSuchFolder/manifest.json"), TEXT("Level"), Error, Environment));
	TestTrue(TEXT("and the token is not left in the editor's environment"), FPlatformMisc::GetEnvironmentVariable(MantlePreviewClient::AvatarResolveTokenVariable).IsEmpty());

	// The API base is handed over as the client accepts it.
	TestEqual(TEXT("https host"), MantlePreviewClient::PreviewApiOrigin(TEXT("https://api.example")), FString(TEXT("https://api.example")));
	TestEqual(TEXT("a trailing slash is trimmed"), MantlePreviewClient::PreviewApiOrigin(TEXT("https://api.example/")), FString(TEXT("https://api.example")));
	TestEqual(TEXT("http on localhost with a port"), MantlePreviewClient::PreviewApiOrigin(TEXT("http://127.0.0.1:8089/")), FString(TEXT("http://127.0.0.1:8089")));
	TestEqual(TEXT("http on localhost"), MantlePreviewClient::PreviewApiOrigin(TEXT("http://localhost")), FString(TEXT("http://localhost")));
	TestTrue(TEXT("http on another host is refused"), MantlePreviewClient::PreviewApiOrigin(TEXT("http://api.example")).IsEmpty());
	TestTrue(TEXT("a path is refused, not cut"), MantlePreviewClient::PreviewApiOrigin(TEXT("https://api.example/v1")).IsEmpty());
	TestTrue(TEXT("no scheme is refused"), MantlePreviewClient::PreviewApiOrigin(TEXT("api.example")).IsEmpty());

	// The command line has the manifest and user folder, never the token.
	FMantlePreviewClientInfo Client;
	Client.Executable = TEXT("C:/Mantle/Client.exe");
	const FString Arguments = MantlePreviewClient::MakeLaunchArguments(Client, TEXT("C:/Bundle/manifest.json"), TEXT("C:/User"));
	TestTrue(TEXT("the command line names the preview"), Arguments.Contains(TEXT("-MantlePreview=")));
	TestFalse(TEXT("and does not carry the token"), Arguments.Contains(Token));
	const FString WithApi = MantlePreviewClient::MakeLaunchArguments(Client, TEXT("C:/Bundle/manifest.json"), TEXT("C:/User"), TEXT("https://api.example"));
	TestTrue(TEXT("the address the token belongs to is on the command line when given"), WithApi.Contains(TEXT("-MantleApi=https://api.example")));
	TestFalse(TEXT("and is not there when not given"), Arguments.Contains(TEXT("-MantleApi")));
	TestFalse(TEXT("nor the variable's name"), Arguments.Contains(MantlePreviewClient::AvatarResolveTokenVariable));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
