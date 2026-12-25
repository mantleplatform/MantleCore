// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCoverage.h"
#include "MantleExportedEntities.h"
#include "MantlePlaceExporter.h"
#include "MantlePlaceValidator.h"
#include "MantlePlaceWorldPartition.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextRenderActor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

#if WITH_DEV_AUTOMATION_TESTS

// Unreal marks everything inside a loaded Level Instance RF_Transient, so an export that takes the flag for "not part of the level" loses
// instanced meshes, texts, and the parts of an actor there without a word. These tests save a real level, place it as a Level Instance,
// load it as Publish does, and hold that it publishes the same things as when its actors are in the open level; and that an
// instanced component Export does leave out is named, with its count.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleLevelInstanceContentTestPrivate
{
	const TCHAR* const CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* const ConePath = TEXT("/Engine/BasicShapes/Cone.Cone");
	constexpr int32 CrateCount = 7;

	/** An editor world for one test, destroyed with it. */
	struct FTestWorld
	{
		UWorld* World = nullptr;

		explicit FTestWorld(UPackage* Package = nullptr, const FName Name = NAME_None)
		{
			World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false,
				Name.IsNone() ? FName(*FString::Printf(TEXT("MantleLevelInstanceTestWorld_%s"), *FGuid::NewGuid().ToString())) : Name, Package);
		}

		~FTestWorld()
		{
			if (World)
			{
				World->DestroyWorld(/*bInformEngineOfWorld*/ false);
				if (World->IsRooted())
				{
					World->RemoveFromRoot();
				}
			}
		}
	};

	/** The level file a Level Instance reads, deleted with the object. */
	struct FSavedLevel
	{
		FString PackageName = FString::Printf(TEXT("/Game/MantleAutomation/_LevelInstance_%s/District"), *FGuid::NewGuid().ToString());
		FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetMapPackageExtension());

		~FSavedLevel()
		{
			IFileManager::Get().Delete(*File, false, true, true);
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(File), false, true);
		}

		TSoftObjectPtr<UWorld> Asset() const { return TSoftObjectPtr<UWorld>(FSoftObjectPath(PackageName + TEXT(".District"))); }

		bool Save(void (*Build)(UWorld*))
		{
			UPackage* Package = CreatePackage(*PackageName);
			FTestWorld Source(Package, TEXT("District"));
			if (!Source.World)
			{
				return false;
			}
			Source.World->SetFlags(RF_Public | RF_Standalone);
			Package->ThisContainsMap();
			Build(Source.World);
			Package->MarkPackageDirty();
			FSavePackageArgs Args;
			Args.TopLevelFlags = RF_Public | RF_Standalone;
			Args.SaveFlags = SAVE_NoError;
			const bool bSaved = UPackage::Save(Package, Source.World, *File, Args).IsSuccessful();
			Source.World->ClearFlags(RF_Public | RF_Standalone);
			return bSaved;
		}
	};

	/** A component added to a placed actor the way the Details panel and the editor's Python (SubobjectDataSubsystem) add one. */
	template <typename T>
	T* AddInstanceSubobject(AActor* Actor, const TCHAR* Name)
	{
		T* Component = NewObject<T>(Actor, Name, RF_Transactional);
		if (!Actor->GetRootComponent())
		{
			Actor->SetRootComponent(Component);
		}
		else
		{
			Component->SetupAttachment(Actor->GetRootComponent());
		}
		Actor->AddInstanceComponent(Component);
		Component->OnComponentCreated();
		Component->RegisterComponent();
		return Component;
	}

	/** A plain Actor with a scene root and one instanced component, as RP City's crates, hedges and warehouse shelves were made. */
	UInstancedStaticMeshComponent* SpawnCrates(UWorld* World, const TCHAR* Label, const TCHAR* MeshPath, const int32 Count)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		if (!Actor)
		{
			return nullptr;
		}
		Actor->SetActorLabel(Label);
		AddInstanceSubobject<USceneComponent>(Actor, TEXT("DefaultSceneRoot"));
		UInstancedStaticMeshComponent* Crates = AddInstanceSubobject<UInstancedStaticMeshComponent>(Actor, TEXT("InstancedStaticMesh"));
		Crates->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, MeshPath));
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Crates->AddInstance(FTransform(FVector(300.0 * Index, 0.0, 0.0)));
		}
		return Crates;
	}

	/** One of each kind of content the exporter asks the flag about, and a mesh actor, which it never lost. */
	void BuildDistrict(UWorld* World)
	{
		SpawnCrates(World, TEXT("Crates"), CubePath, CrateCount);

		if (AStaticMeshActor* Wall = World->SpawnActor<AStaticMeshActor>(FVector(0.0, 1000.0, 0.0), FRotator::ZeroRotator))
		{
			Wall->SetActorLabel(TEXT("Wall"));
			Wall->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, CubePath));
		}
		if (AActor* Stall = World->SpawnActor<AActor>())
		{
			Stall->SetActorLabel(TEXT("Stall"));
			AddInstanceSubobject<USceneComponent>(Stall, TEXT("DefaultSceneRoot"));
			AddInstanceSubobject<UStaticMeshComponent>(Stall, TEXT("Counter"))->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, CubePath));
			AddInstanceSubobject<UStaticMeshComponent>(Stall, TEXT("Roof"))->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, ConePath));
			AddInstanceSubobject<UPointLightComponent>(Stall, TEXT("Lamp"));
		}
		if (ATextRenderActor* Sign = World->SpawnActor<ATextRenderActor>(FVector(0.0, 2000.0, 0.0), FRotator::ZeroRotator))
		{
			Sign->SetActorLabel(TEXT("Sign"));
		}
	}

	TMap<EMantleEntityType, int32> CountTypes(const FMantleExportResult& Result)
	{
		TMap<EMantleEntityType, int32> Counts;
		for (const FMantleEntity* Entity : MantleExportedEntities::All(Result))
		{
			++Counts.FindOrAdd(Entity->Type);
		}
		return Counts;
	}

	int64 CountInstances(const FMantleExportResult& Result)
	{
		int64 Count = 0;
		for (const FMantleEntity* Entity : MantleExportedEntities::All(Result))
		{
			if (const FMantleInstancedMeshProps* Props = Entity->Props.TryGet<FMantleInstancedMeshProps>())
			{
				Count += Props->Instances.Num();
			}
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleLevelInstanceContentTest,
	"Mantle.Editor.LevelInstanceContent.PublishesWhatTheLevelHolds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleLevelInstanceContentTest::RunTest(const FString& Parameters)
{
	using namespace MantleLevelInstanceContentTestPrivate;

	// The same actors in the open level: what the Level Instance has to match.
	FTestWorld Open;
	if (!TestNotNull(TEXT("the open level was made"), Open.World))
	{
		return false;
	}
	BuildDistrict(Open.World);
	const FMantleExportResult Expected = FMantlePlaceExporter::Export(Open.World, FMantleExportOptions());
	TestEqual(TEXT("the open level publishes every crate"), CountInstances(Expected), static_cast<int64>(CrateCount));

	FSavedLevel District;
	if (!TestTrue(TEXT("the district level saved"), District.Save(&BuildDistrict)))
	{
		return false;
	}
	FTestWorld City;
	ALevelInstance* Placed = City.World ? City.World->SpawnActor<ALevelInstance>(FVector(5000.0, 0.0, 0.0), FRotator::ZeroRotator) : nullptr;
	if (!TestNotNull(TEXT("the Level Instance was placed"), Placed) || !TestTrue(TEXT("and takes the level"), Placed->SetWorldAsset(District.Asset())))
	{
		return false;
	}
	FMantlePlaceWorldPartition::FLoadResult Loaded;
	FMantlePlaceWorldPartition::LoadLevelInstances(City.World, Loaded);
	if (!TestEqual(TEXT("Publish loads it"), Loaded.LevelInstances.Num(), 1))
	{
		return false;
	}

	// The premise: the engine marked the crates transient, and they are still part of the level. If this fails the engine changed.
	const TArray<UInstancedStaticMeshComponent*> Sources = FMantlePlaceExporter::CollectInstanceSources(City.World);
	if (TestEqual(TEXT("the crates' component is a source"), Sources.Num(), 1))
	{
		TestTrue(TEXT("though Unreal marked it transient"), Sources[0]->HasAnyFlags(RF_Transient));
		TestFalse(TEXT("which is not temporary there"), FMantlePlaceExporter::IsTemporary(Sources[0]));
	}

	const FMantleExportResult Result = FMantlePlaceExporter::Export(City.World, FMantleExportOptions());
	TestEqual(TEXT("every crate in the Level Instance publishes"), CountInstances(Result), static_cast<int64>(CrateCount));
	TestEqual(TEXT("and none is counted as left out"), Result.InstancesLeftOut, static_cast<int64>(0));

	// Everything else too: the same number of each kind of entity, and as many errors.
	const TMap<EMantleEntityType, int32> ExpectedTypes = CountTypes(Expected);
	const TMap<EMantleEntityType, int32> Types = CountTypes(Result);
	TestEqual(TEXT("as many kinds of entity"), Types.Num(), ExpectedTypes.Num());
	for (const TPair<EMantleEntityType, int32>& Pair : ExpectedTypes)
	{
		TestEqual(*FString::Printf(TEXT("as many entities of type %d"), static_cast<int32>(Pair.Key)), Types.FindRef(Pair.Key), Pair.Value);
	}
	TestEqual(TEXT("as many errors"), Result.Errors.Num(), Expected.Errors.Num());

	FMantlePlaceWorldPartition::ReleaseLoaded(City.World, Loaded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleInstanceLossesTest,
	"Mantle.Editor.LevelInstanceContent.LeftOutInstancesAreCounted",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleInstanceLossesTest::RunTest(const FString& Parameters)
{
	using namespace MantleLevelInstanceContentTestPrivate;
	FTestWorld Fixture;
	if (!TestNotNull(TEXT("the world was made"), Fixture.World))
	{
		return false;
	}
	UInstancedStaticMeshComponent* Kept = SpawnCrates(Fixture.World, TEXT("Kept"), CubePath, 4);
	UInstancedStaticMeshComponent* Preview = SpawnCrates(Fixture.World, TEXT("Preview"), CubePath, 5);
	UInstancedStaticMeshComponent* Marked = SpawnCrates(Fixture.World, TEXT("Marked"), ConePath, 6);
	UInstancedStaticMeshComponent* Hidden = SpawnCrates(Fixture.World, TEXT("Hidden"), ConePath, 8);
	if (!TestTrue(TEXT("the crates were made"), Kept && Preview && Marked && Hidden))
	{
		return false;
	}
	Preview->SetFlags(RF_Transient);
	Marked->bIsEditorOnly = true;
	// Nothing a player would miss: hidden, and solid to nothing.
	Hidden->SetHiddenInGame(true);
	Hidden->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	const FMantleInstanceLosses Losses = FMantlePlaceExporter::CollectInstanceLosses(Fixture.World);
	TestEqual(TEXT("two components are left out"), Losses.Components.Num(), 2);
	TestEqual(TEXT("with eleven copies"), Losses.Instances, static_cast<int64>(11));

	const FMantleExportResult Result = FMantlePlaceExporter::Export(Fixture.World, FMantleExportOptions());
	TestEqual(TEXT("the saved ones publish"), CountInstances(Result), static_cast<int64>(4));
	TestEqual(TEXT("the export counts the rest"), Result.InstancesLeftOut, static_cast<int64>(11));
	TestEqual(TEXT("and the coverage report does"),
		Result.Coverage.Count(MantleCoverageCategory::InstancedMeshes, EMantleCoverageOutcome::Dropped), static_cast<int64>(11));

	const FMantleValidationResult Validation = FMantlePlaceValidator::Validate(Fixture.World);
	TestTrue(TEXT("Check warns, with the count"), Validation.Issues.ContainsByPredicate([](const FMantleValidationIssue& Issue)
	{
		return Issue.Severity == EMantleIssueSeverity::Warning && Issue.Problem.StartsWith(TEXT("11 instanced mesh copies"));
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
