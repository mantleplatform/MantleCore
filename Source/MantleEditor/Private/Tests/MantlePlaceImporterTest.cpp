// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCrowdSpawner.h"
#include "MantlePlaceImporter.h"
#include "MantlePlaceParser.h"
#include "MantlePlaceTypes.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// The import puts what the runtime builder does not keep back on the level's actors: tags, mobility and the actors a crowd's
// points of interest name. On a transient editor world, from the new-place template plus a crowd spawner.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceImporterRestoresTest,
	"Mantle.Editor.PlaceImporter.TagsMobilityAndCrowdTargetsAreRestored",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceImporterRestoresTest::RunTest(const FString& Parameters)
{
	FMantleParseResult Parsed = FMantlePlaceParser::ParseFromFile(FMantlePlaceImporter::TemplatePath());
	if (!TestTrue(FString::Printf(TEXT("the template parses (%s)"), *Parsed.ErrorSummary()), Parsed.bSuccess))
	{
		return false;
	}

	FMantleCrowdLane Lane;
	Lane.Points = { FVector::ZeroVector, FVector(500.0, 0.0, 0.0) };
	FMantleCrowdPointOfInterest AtSpawn;
	AtSpawn.EntityId = TEXT("ent_spawn");
	FMantleCrowdPointOfInterest AtNothing;
	AtNothing.EntityId = TEXT("ent_missing");
	FMantleCrowdSpawnerProps Props;
	Props.Lanes.Add(Lane);
	Props.Count = 1;
	Props.PointsOfInterest = { AtSpawn, AtNothing };
	FMantleEntity& Crowd = Parsed.Place.Entities.AddDefaulted_GetRef();
	Crowd.Id = TEXT("ent_crowd");
	Crowd.Type = EMantleEntityType::CrowdSpawner;
	Crowd.Name = TEXT("Crowd");
	Crowd.Tags = { TEXT("walkers"), TEXT("busy") };
	Crowd.bDynamic = true;
	Crowd.Props.Set<FMantleCrowdSpawnerProps>(Props);

	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false, TEXT("MantlePlaceImporterTestWorld"));
	if (!TestNotNull(TEXT("a test world"), World))
	{
		return false;
	}
	const FMantleBuildResult Result = FMantlePlaceImporter::Import(World, Parsed.Place);

	const AActor* Ground = Result.FindActor(TEXT("ent_baseplate"));
	if (TestNotNull(TEXT("the baseplate"), Ground))
	{
		TestEqual(TEXT("it has its one tag"), Ground->Tags.Num(), 1);
		TestTrue(TEXT("which is the place file's"), Ground->ActorHasTag(TEXT("ground")));
		TestTrue(TEXT("it is static"), Ground->GetRootComponent() && Ground->GetRootComponent()->Mobility == EComponentMobility::Static);
	}
	const AMantleCrowdSpawner* Spawner = Cast<AMantleCrowdSpawner>(Result.FindActor(TEXT("ent_crowd")));
	const AActor* Spawn = Result.FindActor(TEXT("ent_spawn"));
	if (TestNotNull(TEXT("the crowd spawner"), Spawner) && TestNotNull(TEXT("the spawn point"), Spawn))
	{
		TestTrue(TEXT("it has both tags"), Spawner->Tags.Num() == 2 && Spawner->ActorHasTag(TEXT("walkers")) && Spawner->ActorHasTag(TEXT("busy")));
		TestTrue(TEXT("a dynamic entity stays movable"), Spawner->GetRootComponent() && Spawner->GetRootComponent()->Mobility == EComponentMobility::Movable);
		if (TestEqual(TEXT("both points of interest"), Spawner->PointsOfInterest.Num(), 2))
		{
			TestTrue(TEXT("the first is the spawn point's actor"), Spawner->PointsOfInterest[0].Actor.Get() == Spawn);
			TestTrue(TEXT("one that names nothing has no actor"), Spawner->PointsOfInterest[1].Actor.IsNull());
		}
	}

	World->DestroyWorld(/*bInformEngineOfWorld*/ false);
	if (World->IsRooted())
	{
		World->RemoveFromRoot();
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
