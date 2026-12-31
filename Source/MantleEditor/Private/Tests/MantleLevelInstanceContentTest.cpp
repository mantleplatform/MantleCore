// Copyright Joshua Eger. All Rights Reserved.
#include "MantleBrushBake.h"
#include "MantleCoverage.h"
#include "MantleExportedEntities.h"
#include "MantleHeadlessPublish.h"
#include "MantlePlaceExporter.h"
#include "MantlePlaceValidator.h"
#include "MantlePlaceWorldPartition.h"

#include "Builders/CubeBuilder.h"
#include "Camera/CameraComponent.h"
#include "Components/BrushComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Brush.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Polys.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextRenderActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Model.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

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

	/** Check's findings about the level's actors, without those about the Level Instance actor itself, in an order that can be compared. */
	TArray<FString> CheckFindings(UWorld* World, const AActor* Wrapper = nullptr)
	{
		TArray<FString> Out;
		for (const FMantleValidationIssue& Issue : FMantlePlaceValidator::Validate(World).Issues)
		{
			if (!Wrapper || Issue.Actor != Wrapper->GetActorLabel())
			{
				Out.Add(FString::Printf(TEXT("%s | %s | %s"), Issue.Severity == EMantleIssueSeverity::Error ? TEXT("error") : TEXT("warning"), *Issue.Actor, *Issue.Problem));
			}
		}
		Out.Sort();
		return Out;
	}

	/** The place file's settings, the look of the place among them, as text. */
	FString SettingsOf(const FMantleExportResult& Result)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedPtr<FJsonObject>* Settings = nullptr;
		FString Out;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FMantlePlaceExporter::ToJson(Result.Place)), Root) && Root
			&& Root->TryGetObjectField(TEXT("settings"), Settings))
		{
			FJsonSerializer::Serialize(Settings->ToSharedRef(), TJsonWriterFactory<>::Create(&Out));
		}
		return Out;
	}

	/** The level file a Level Instance reads, deleted with the object. Declare it before the world that places it, so that world goes first. */
	struct FSavedLevel
	{
		FAutomationTestBase& Test;
		FString PackageName = FString::Printf(TEXT("/Game/MantleAutomation/_LevelInstance_%s/District"), *FGuid::NewGuid().ToString());
		FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetMapPackageExtension());

		explicit FSavedLevel(FAutomationTestBase& InTest) : Test(InTest) {}
		FSavedLevel(const FSavedLevel&) = delete;
		FSavedLevel& operator=(const FSavedLevel&) = delete;

		~FSavedLevel()
		{
			// Every package read from the file, a loaded Level Instance's among them, keeps it open through its linker, and Windows
			// does not delete an open file.
			const FPackagePath Path = FPackagePath::FromLocalPath(File);
			TArray<UObject*> Readers;
			ForEachObjectOfClass(UPackage::StaticClass(), [&Path, &Readers](UObject* Object)
			{
				const FLinkerLoad* Linker = FLinkerLoad::FindExistingLinkerForPackage(CastChecked<UPackage>(Object));
				if (Linker && Linker->GetPackagePath() == Path)
				{
					Readers.Add(Object);
				}
			});
			ResetLoaders(Readers);

			IFileManager& Files = IFileManager::Get();
			const FString Folder = FPaths::GetPath(File);
			Files.Delete(*File, false, true, true);
			Files.DeleteDirectory(*Folder, false, true);
			// The folder the tests share goes too when this was the last thing in it.
			Files.DeleteDirectory(*FPaths::GetPath(Folder), false, false);
			if (Files.FileExists(*File))
			{
				Test.AddError(FString::Printf(TEXT("the test left its level behind in the project: %s"), *File));
			}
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

	ATextRenderActor* SpawnSign(UWorld* World, const TCHAR* Label, const TCHAR* Text, const double Y)
	{
		ATextRenderActor* Sign = World->SpawnActor<ATextRenderActor>(FVector(0.0, Y, 0.0), FRotator::ZeroRotator);
		if (Sign)
		{
			Sign->SetActorLabel(Label);
			Sign->GetTextRender()->SetText(FText::FromString(Text));
		}
		return Sign;
	}

	/** Gives a brush the shape of a cube, as the editor's builder brush has. */
	void ShapeBrush(UWorld* World, ABrush* Brush, const EBrushType Type)
	{
		if (!Brush->Brush)
		{
			Brush->Brush = NewObject<UModel>(Brush, NAME_None, RF_Transactional);
			Brush->Brush->Initialize(Brush, /*InRootOutside*/ true);
			Brush->GetBrushComponent()->Brush = Brush->Brush;
		}
		Brush->BrushType = Type;
		UCubeBuilder* Builder = NewObject<UCubeBuilder>();
		Builder->X = Builder->Y = Builder->Z = 256.0f;
		Builder->Build(World, Brush);
	}

	/** What a level holds that a player never meets: its builder brush, a copy of one, a camera's editor mesh, PCG's debug output, and texts with nothing to read. */
	void BuildEditorOnlyThings(UWorld* World)
	{
		if (ABrush* Builder = World->GetDefaultBrush())
		{
			ShapeBrush(World, Builder, Brush_Default);
		}
		if (ABrush* Copied = World->SpawnActor<ABrush>())
		{
			Copied->SetActorLabel(TEXT("Copied builder brush"));
			ShapeBrush(World, Copied, Brush_Default);
		}
		if (AActor* Rig = World->SpawnActor<AActor>())
		{
			Rig->SetActorLabel(TEXT("Rig"));
			AddInstanceSubobject<USceneComponent>(Rig, TEXT("DefaultSceneRoot"));
			AddInstanceSubobject<UStaticMeshComponent>(Rig, TEXT("Tripod"))->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, ConePath));
			AddInstanceSubobject<UCameraComponent>(Rig, TEXT("Camera"));
			UStaticMeshComponent* Guide = AddInstanceSubobject<UStaticMeshComponent>(Rig, TEXT("Guide"));
			Guide->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, CubePath));
			Guide->bIsEditorOnly = true;
		}
		if (UInstancedStaticMeshComponent* Debug = SpawnCrates(World, TEXT("Debug"), ConePath, 9))
		{
			Debug->ComponentTags.Add(TEXT("PCG Generated Debug Component"));
		}
		SpawnSign(World, TEXT("Blank sign"), TEXT("   "), 3000.0);
		if (ATextRenderActor* Hidden = SpawnSign(World, TEXT("Hidden sign"), TEXT("Closed"), 4000.0))
		{
			Hidden->GetTextRender()->SetHiddenInGame(true);
		}
	}

	/** One of each kind of content the exporter asks the flag about, a mesh actor, which it never lost, and what must stay out. */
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
		SpawnSign(World, TEXT("Sign"), TEXT("Warehouse 9"), 2000.0);
		BuildEditorOnlyThings(World);
	}

	/** The names the coverage report gives Outcome in Category, with their reasons. */
	TArray<FString> Reasons(const FMantleExportResult& Result, const FString& Category, const EMantleCoverageOutcome Outcome)
	{
		TArray<FString> Out;
		if (const FMantleCoverageCategory* Found = Result.Coverage.Find(Category))
		{
			for (const FMantleCoverageExample& Example : Found->Get(Outcome).Examples)
			{
				Out.Add(Example.Name + TEXT(": ") + Example.Detail);
			}
		}
		Out.Sort();
		return Out;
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

	FSavedLevel District(*this);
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
	// The debug output beside them is not a source.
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

	// Check says the same about the actors as in the open level: no new warnings for a place made of many Level Instances.
	Placed->SetActorLabel(TEXT("Placed district"));
	const TArray<FString> OpenFindings = CheckFindings(Open.World);
	const TArray<FString> Findings = CheckFindings(City.World, Placed);
	if (!TestTrue(TEXT("Check finds the same"), Findings == OpenFindings))
	{
		AddInfo(TEXT("open level:\n") + FString::Join(OpenFindings, TEXT("\n")));
		AddInfo(TEXT("Level Instance:\n") + FString::Join(Findings, TEXT("\n")));
	}

	// Text: the sign publishes once; the blank and the hidden one are left out, for the reason they are in the open level.
	TestEqual(TEXT("one text"), Types.FindRef(EMantleEntityType::Text), 1);
	const TArray<FString> DroppedTexts = Reasons(Result, MantleCoverageCategory::Text, EMantleCoverageOutcome::Dropped);
	TestEqual(TEXT("two texts are left out"), DroppedTexts.Num(), 2);
	TestTrue(TEXT("for the open level's reasons"), DroppedTexts == Reasons(Expected, MantleCoverageCategory::Text, EMantleCoverageOutcome::Dropped));

	// No builder brush becomes a mesh, the level's own or the copy.
	int32 Brushes = 0;
	for (TActorIterator<ABrush> It(City.World); It; ++It)
	{
		++Brushes;
		TestFalse(*FString::Printf(TEXT("%s is not baked"), *It->GetActorLabel()), FMantleBrushBake::IsBakeSource(*It));
	}
	TestTrue(TEXT("the Level Instance brought its builder brush and the copy"), Brushes >= 3);

	// What is made in the loaded Level Instance and never saved (a preview, a tool's output) stays out, and leaves the rest as it was.
	AActor* Stall = nullptr;
	for (TActorIterator<AActor> It(City.World); It; ++It)
	{
		Stall = It->GetActorLabel() == TEXT("Stall") ? *It : Stall;
	}
	if (TestNotNull(TEXT("the stall is in the city"), Stall))
	{
		// A component its class makes as transient is temporary though the level's file held its actor: stood in for by the class default's flag.
		if (const UPointLightComponent* Lamp = Stall->FindComponentByClass<UPointLightComponent>(); TestNotNull(TEXT("the stall's lamp"), Lamp))
		{
			TestFalse(TEXT("the lamp is part of the level"), FMantlePlaceExporter::IsTemporary(Lamp));
			UObject* Archetype = Lamp->GetArchetype();
			Archetype->SetFlags(RF_Transient);
			ON_SCOPE_EXIT { Archetype->ClearFlags(RF_Transient); };
			TestTrue(TEXT("one its class makes as transient is not"), FMantlePlaceExporter::IsTemporary(Lamp));
		}

		UStaticMeshComponent* Preview = NewObject<UStaticMeshComponent>(Stall, TEXT("Preview"), RF_Transient);
		Preview->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, ConePath));
		Preview->SetupAttachment(Stall->GetRootComponent());
		Preview->RegisterComponent();
		UInstancedStaticMeshComponent* PreviewCrates = NewObject<UInstancedStaticMeshComponent>(Stall, TEXT("PreviewCrates"), RF_Transient);
		PreviewCrates->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, ConePath));
		PreviewCrates->SetupAttachment(Stall->GetRootComponent());
		PreviewCrates->RegisterComponent();
		PreviewCrates->AddInstance(FTransform::Identity);
		PreviewCrates->AddInstance(FTransform(FVector(300.0, 0.0, 0.0)));
		TestTrue(TEXT("a preview mesh there is temporary"), FMantlePlaceExporter::IsTemporary(Preview));

		const FMantleExportResult WithPreview = FMantlePlaceExporter::Export(City.World, FMantleExportOptions());
		TestTrue(TEXT("the same entities publish"), CountTypes(WithPreview).OrderIndependentCompareEqual(Types));
		TestEqual(TEXT("and the same crates"), CountInstances(WithPreview), static_cast<int64>(CrateCount));
		TestEqual(TEXT("and the preview's two copies are counted as left out"), WithPreview.InstancesLeftOut, static_cast<int64>(2));
	}

	FMantlePlaceWorldPartition::ReleaseLoaded(City.World, Loaded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleLevelInstancePublishAsyncTest,
	"Mantle.Editor.LevelInstanceContent.PublishAsyncKeepsItLoaded",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleLevelInstancePublishAsyncTest::RunTest(const FString& Parameters)
{
	using namespace MantleLevelInstanceContentTestPrivate;

	FSavedLevel District(*this);
	const bool bSaved = District.Save(&BuildDistrict);
	FTestWorld City;
	ALevelInstance* Placed = City.World ? City.World->SpawnActor<ALevelInstance>() : nullptr;
	if (!TestTrue(TEXT("the district level saved"), bSaved) || !TestNotNull(TEXT("the Level Instance was placed"), Placed)
		|| !TestTrue(TEXT("and takes the level"), Placed->SetWorldAsset(District.Asset())))
	{
		return false;
	}
	FMantlePlaceWorldPartition::FLoadResult Loaded;
	FMantlePlaceWorldPartition::LoadLevelInstances(City.World, Loaded);
	const TArray<UInstancedStaticMeshComponent*> Crates = FMantlePlaceExporter::CollectInstanceSources(City.World);
	ULevelInstanceSubsystem* Subsystem = City.World->GetSubsystem<ULevelInstanceSubsystem>();
	if (!TestEqual(TEXT("Publish loads it"), Loaded.LevelInstances.Num(), 1) || !TestEqual(TEXT("with its crates"), Crates.Num(), 1)
		|| !TestNotNull(TEXT("the world has Unreal's Level Instance subsystem"), Subsystem))
	{
		return false;
	}
	const FMantleExportResult Before = FMantlePlaceExporter::Export(City.World, FMantleExportOptions());
	TestEqual(TEXT("every crate publishes before"), CountInstances(Before), static_cast<int64>(CrateCount));

	// What Mantle.PublishAsync does before conversion.
	const TArray<TWeakObjectPtr<AActor>> ToUnregister = FMantleHeadlessPublish::ActorsToUnregister(City.World);
	TestFalse(TEXT("the Level Instance is not unregistered"), ToUnregister.Contains(TWeakObjectPtr<AActor>(Placed)));
	for (const TWeakObjectPtr<AActor>& Actor : ToUnregister)
	{
		if (Actor.IsValid())
		{
			Actor->UnregisterAllComponents();
		}
	}
	TestFalse(TEXT("what is inside it is, like the rest of the level"), Crates[0]->IsRegistered());

	// The editor's next frame, on which Unreal unloads the level of a Level Instance that was unregistered.
	Subsystem->Tick();
	if (!TestTrue(TEXT("its level is still loaded for the export"), Placed->IsLoaded()))
	{
		return false;
	}
	const FMantleExportResult After = FMantlePlaceExporter::Export(City.World, FMantleExportOptions());
	TestEqual(TEXT("every crate still publishes"), CountInstances(After), static_cast<int64>(CrateCount));
	TestEqual(TEXT("and none is counted as left out"), After.InstancesLeftOut, static_cast<int64>(0));
	TestTrue(TEXT("and so does everything else"), CountTypes(After).OrderIndependentCompareEqual(CountTypes(Before)));

	FMantlePlaceWorldPartition::ReleaseLoaded(City.World, Loaded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleLevelInstanceLookTest,
	"Mantle.Editor.LevelInstanceContent.ItsSkyDoesNotSetTheLook",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleLevelInstanceLookTest::RunTest(const FString& Parameters)
{
	using namespace MantleLevelInstanceContentTestPrivate;

	FSavedLevel District(*this);
	const bool bSaved = District.Save([](UWorld* World)
	{
		SpawnCrates(World, TEXT("Crates"), CubePath, CrateCount);
		if (ASkyAtmosphere* Sky = World->SpawnActor<ASkyAtmosphere>())
		{
			Sky->SetActorLabel(TEXT("District sky"));
		}
		if (ASkyLight* SkyLight = World->SpawnActor<ASkyLight>())
		{
			SkyLight->SetActorLabel(TEXT("District sky light"));
			SkyLight->GetLightComponent()->Intensity = 7.0f;
		}
		if (AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>())
		{
			Fog->SetActorLabel(TEXT("District fog"));
			Fog->GetComponent()->FogDensity = 0.5f;
		}
		if (APostProcessVolume* Grade = World->SpawnActor<APostProcessVolume>())
		{
			Grade->SetActorLabel(TEXT("District grade"));
			Grade->bUnbound = true;
			Grade->Settings.bOverride_BloomIntensity = true;
			Grade->Settings.BloomIntensity = 5.0f;
		}
	});
	FTestWorld City;
	ALevelInstance* Placed = City.World ? City.World->SpawnActor<ALevelInstance>() : nullptr;
	if (!TestTrue(TEXT("the district level saved"), bSaved) || !TestNotNull(TEXT("the Level Instance was placed"), Placed)
		|| !TestTrue(TEXT("and takes the level"), Placed->SetWorldAsset(District.Asset())))
	{
		return false;
	}
	const FString Before = SettingsOf(FMantlePlaceExporter::Export(City.World, FMantleExportOptions()));
	FMantlePlaceWorldPartition::FLoadResult Loaded;
	FMantlePlaceWorldPartition::LoadLevelInstances(City.World, Loaded);
	if (!TestEqual(TEXT("Publish loads it"), Loaded.LevelInstances.Num(), 1))
	{
		return false;
	}
	const FMantleExportResult Result = FMantlePlaceExporter::Export(City.World, FMantleExportOptions());
	TestEqual(TEXT("the level is read: its crates publish"), CountInstances(Result), static_cast<int64>(CrateCount));
	TestFalse(TEXT("the place has settings to compare"), Before.IsEmpty());
	TestEqual(TEXT("and the look of the place is as it was without it"), SettingsOf(Result), Before);
	TestEqual(TEXT("its sky and sky light are named as left out"),
		Reasons(Result, MantleCoverageCategory::Sky, EMantleCoverageOutcome::Dropped).FilterByPredicate([](const FString& Line) { return Line.StartsWith(TEXT("District sky")); }).Num(), 2);
	TestEqual(TEXT("its fog is"), Result.Coverage.Count(MantleCoverageCategory::Fog, EMantleCoverageOutcome::Dropped), static_cast<int64>(1));
	TestEqual(TEXT("and its post process"), Result.Coverage.Count(MantleCoverageCategory::PostProcess, EMantleCoverageOutcome::Dropped), static_cast<int64>(1));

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
