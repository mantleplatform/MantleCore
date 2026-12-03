// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarLibrary.h"
#include "MantleLibraryPanel.h"
#include "MantlePlaceSettingsActor.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Widgets/SBoxPanel.h"

#if WITH_DEV_AUTOMATION_TESTS

/** Reaches into the Library panel (a friend of SMantleLibraryPanel). */
struct FMantleLibraryAddTestAccess
{
	static void Add(SMantleLibraryPanel& Panel, const FMantleLibraryCard& Card) { Panel.OnAddClicked(Card); }
	static FString Note(const SMantleLibraryPanel& Panel) { return Panel.StorageNote.Text; }
	static bool NoteIsError(const SMantleLibraryPanel& Panel) { return Panel.StorageNote.bError; }
	/** The avatar storage rows drawn with nothing known about their items: which lookup each item is sent to. */
	static void UnknownRows(SMantleLibraryPanel& Panel, TArray<FString>& OutAvatar, TArray<FString>& OutLibrary)
	{
		Panel.Known.Reset();
		Panel.RefreshStorageSnapshot();
		Panel.StorageBox->ClearChildren();
		Panel.AddAvatarStorageRows(OutAvatar, OutLibrary);
	}
};

// mantle #326, #333: Add to place on a Custom avatar's or an animation pack's card stores it in the level's Avatar Storage under its own
// kind (plain Storage refuses both at publish); a vehicle still goes in Storage. Update moves the avatar storage pin.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleLibraryAddRoutesTest, "Mantle.Editor.LibraryAdd.CustomAvatarsAndAnimPacksGoInAvatarStorage",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleLibraryAddRoutesTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("an avatar item's card"), FMantleAvatarStorage::EntryKindFor(TEXT("avatar")), FString(TEXT("avatarItem")));
	TestEqual(TEXT("a Custom avatar's"), FMantleAvatarStorage::EntryKindFor(TEXT("customAvatar")), FString(TEXT("customAvatar")));
	TestEqual(TEXT("an animation pack's"), FMantleAvatarStorage::EntryKindFor(TEXT("animPack")), FString(TEXT("animPack")));
	for (const TCHAR* Plain : { TEXT("vehicle"), TEXT("weapon"), TEXT("wheel"), TEXT("script"), TEXT("") })
	{
		TestTrue(FString::Printf(TEXT("'%s' stays in plain storage"), Plain), FMantleAvatarStorage::EntryKindFor(Plain).IsEmpty());
	}
	TestEqual(TEXT("the finished publish points at Add to place"), FMantleAvatarStorage::PublishedMessage(TEXT("Tricks"), false, 2),
		FString(TEXT("'Tricks' is in your library (private, version 2). To use it in a place, open Tools > Mantle > Library and press Add to place on it: it goes into the place's Avatar Storage.")));

	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("a new level"), World))
	{
		return false;
	}
	// The panel's filter toggles ask for a style of another type and the engine says so for each (older than this test).
	AddExpectedErrorPlain(TEXT("The Slate Widget Style 'ToggleButton' is not of the desired type"), EAutomationExpectedErrorFlags::Contains, 0);
	const TSharedRef<SMantleLibraryPanel> Panel = SNew(SMantleLibraryPanel);
	const auto MakeCard = [](const int32 Number, const TCHAR* Kind, const TCHAR* Name)
	{
		FMantleLibraryCard Card;
		Card.Id = FString::Printf(TEXT("itm_u%032x"), Number);
		Card.Kind = Kind;
		Card.Name = Name;
		Card.Status = TEXT("active");
		Card.LatestVersion = 1;
		Card.bOwned = true;
		return Card;
	};
	FMantleLibraryCard Avatar = MakeCard(1, TEXT("customAvatar"), TEXT("Wolf"));
	const FMantleLibraryCard Pack = MakeCard(2, TEXT("animPack"), TEXT("Tricks"));
	const FMantleLibraryCard Car = MakeCard(3, TEXT("vehicle"), TEXT("Van"));

	FMantleLibraryAddTestAccess::Add(*Panel, Avatar);
	TestFalse(TEXT("the Custom avatar is added"), FMantleLibraryAddTestAccess::NoteIsError(*Panel));
	TestTrue(TEXT("and says how scripts use it"), FMantleLibraryAddTestAccess::Note(*Panel).Contains(TEXT("SetAvatar(\"Wolf\")")));
	FMantleLibraryAddTestAccess::Add(*Panel, Pack);
	TestFalse(TEXT("the animation pack is added"), FMantleLibraryAddTestAccess::NoteIsError(*Panel));
	TestTrue(TEXT("and says how scripts play it"), FMantleLibraryAddTestAccess::Note(*Panel).Contains(TEXT("\"Tricks/<clip name>\"")));
	FMantleLibraryAddTestAccess::Add(*Panel, Car);

	const AMantlePlaceSettingsActor* Settings = AMantlePlaceSettingsActor::Find(World);
	if (!TestNotNull(TEXT("the level has place settings"), Settings))
	{
		return false;
	}
	if (!TestEqual(TEXT("two entries in Avatar Storage"), Settings->AvatarStorage.Num(), 2)
		|| !TestEqual(TEXT("only the vehicle in Storage"), Settings->Storage.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("the Custom avatar's kind"), Settings->AvatarStorage[0].Kind, FString(TEXT("customAvatar")));
	TestEqual(TEXT("its item"), Settings->AvatarStorage[0].Item, Avatar.Id);
	TestEqual(TEXT("the pack's kind"), Settings->AvatarStorage[1].Kind, FString(TEXT("animPack")));
	TestEqual(TEXT("its item"), Settings->AvatarStorage[1].Item, Pack.Id);
	TestEqual(TEXT("the vehicle"), Settings->Storage[0].Item, Car.Id);

	// A newer version: the same button moves the pin, adding nothing.
	Avatar.LatestVersion = 3;
	FMantleLibraryAddTestAccess::Add(*Panel, Avatar);
	TestFalse(TEXT("the update works"), FMantleLibraryAddTestAccess::NoteIsError(*Panel));
	TestEqual(TEXT("still two entries"), Settings->AvatarStorage.Num(), 2);
	TestEqual(TEXT("pinned at v3"), Settings->AvatarStorage[0].Version, 3);

	// A stored Custom avatar or pack not seen yet is looked up as a library item.
	TArray<FString> AvatarLookups;
	TArray<FString> LibraryLookups;
	FMantleLibraryAddTestAccess::UnknownRows(*Panel, AvatarLookups, LibraryLookups);
	TestEqual(TEXT("none through the avatar item route"), AvatarLookups.Num(), 0);
	TestEqual(TEXT("both through the library"), LibraryLookups.Num(), 2);

	// Leave no made-up level behind for the next test.
	FAutomationEditorCommonUtils::CreateNewMap();
	return true;
}

#endif
