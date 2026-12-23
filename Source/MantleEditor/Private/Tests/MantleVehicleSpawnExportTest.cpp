// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceExporter.h"
#include "MantlePlaceTypes.h"
#include "MantleVehicleSpawnPoint.h"

#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

// A vehicle spawn's Abandoned Seconds and Abandoned Distance: written only when they differ from the defaults, and refused at their own field.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleVehicleSpawnExportAbandonedTest,
	"Mantle.Editor.VehicleSpawnExport.Abandoned",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleVehicleSpawnExportAbandonedTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false, TEXT("MantleVehicleSpawnExportTestWorld"));
	if (!TestNotNull(TEXT("a world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		if (World->IsRooted())
		{
			World->RemoveFromRoot();
		}
	};
	AMantleVehicleSpawnPoint* Spawn = World->SpawnActor<AMantleVehicleSpawnPoint>();
	if (!TestNotNull(TEXT("a vehicle spawn"), Spawn))
	{
		return false;
	}
	Spawn->SetActorLabel(TEXT("Truck"));
	Spawn->StorageItem = TEXT("Truck");

	const auto Json = [World]
	{
		return FMantlePlaceExporter::ToJson(FMantlePlaceExporter::Export(World, FMantleExportOptions()).Place);
	};
	const auto HasErrorAt = [World](const TCHAR* Suffix)
	{
		return FMantlePlaceExporter::Export(World, FMantleExportOptions()).Errors.ContainsByPredicate(
			[Suffix](const FMantleParseError& Error) { return Error.Path.EndsWith(Suffix); });
	};

	const FString Usual = Json();
	TestTrue(TEXT("the spawn is in the file"), Usual.Contains(TEXT("\"storageItem\"")));
	TestFalse(TEXT("the usual values are left out"), Usual.Contains(TEXT("abandoned")));

	Spawn->AbandonedSeconds = 0.0;
	const FString Never = Json();
	TestTrue(TEXT("never is written"), Never.Contains(TEXT("\"abandonedSeconds\"")));
	TestFalse(TEXT("without the distance"), Never.Contains(TEXT("\"abandonedDistance\"")));
	Spawn->AbandonedDistance = 500.0;
	TestTrue(TEXT("a changed distance is written"), Json().Contains(TEXT("\"abandonedDistance\"")));
	TestFalse(TEXT("neither is refused"), HasErrorAt(TEXT("/properties/abandonedSeconds")) || HasErrorAt(TEXT("/properties/abandonedDistance")));

	Spawn->AbandonedSeconds = -1.0;
	TestTrue(TEXT("a bad time is refused at its field"), HasErrorAt(TEXT("/properties/abandonedSeconds")));
	Spawn->AbandonedSeconds = 60.0;
	Spawn->AbandonedDistance = -1.0;
	TestTrue(TEXT("a bad distance is refused at its field"), HasErrorAt(TEXT("/properties/abandonedDistance")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
