// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCoverage.h"
#include "MantlePlaceExporter.h"
#include "MantlePlacePrefabs.h"

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// Prefabs (mantleplatform/mantle#357 gaps 30 and 31, level-instance-plan v3 section 5): a level of the place's Prefabs/ folder
// publishes as one prefab of ordinary entities under a root Group. Repeated plain meshes pack into an InstancedMesh, a mesh the
// place's scripts name stays a StaticMesh, a Player Start becomes an empty named Group, a type a copy may not hold is refused,
// and the place file carries a prefabs array only when there is one. A real Prefabs/ folder needs levels on disk, so loading one
// is exercised by the headless export of a test place; these tests build the prefab level in a transient editor world.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantlePlacePrefabsTestPrivate
{
	const TCHAR* const CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* const CylinderPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const TCHAR* const ConePath = TEXT("/Engine/BasicShapes/Cone.Cone");

	/** An empty editor world for one test, destroyed with it. */
	struct FPrefabWorld
	{
		UWorld* World = nullptr;

		FPrefabWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false,
				FName(*FString::Printf(TEXT("MantlePrefabTestWorld_%s"), *FGuid::NewGuid().ToString())));
		}

		~FPrefabWorld()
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

	AStaticMeshActor* SpawnMesh(UWorld* World, const TCHAR* Label, const TCHAR* MeshPath, const FVector& Location)
	{
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator);
		if (Actor)
		{
			Actor->SetActorLabel(Label);
			Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, MeshPath));
		}
		return Actor;
	}

	/** An apartment shell: four walls alike, a door, two pillars a script names, a lamp, and a Player Start "Inside". */
	void BuildApartment(UWorld* World)
	{
		SpawnMesh(World, TEXT("Wall1"), CubePath, FVector(0.0, 0.0, 0.0));
		SpawnMesh(World, TEXT("Wall2"), CubePath, FVector(400.0, 0.0, 0.0));
		SpawnMesh(World, TEXT("Wall3"), CubePath, FVector(0.0, 400.0, 0.0));
		SpawnMesh(World, TEXT("Wall4"), CubePath, FVector(400.0, 400.0, 0.0));
		SpawnMesh(World, TEXT("Door"), CylinderPath, FVector(200.0, 0.0, 0.0));
		SpawnMesh(World, TEXT("Pillar"), ConePath, FVector(100.0, 100.0, 0.0));
		SpawnMesh(World, TEXT("Pillar"), ConePath, FVector(300.0, 300.0, 0.0));
		if (APointLight* Lamp = World->SpawnActor<APointLight>(FVector(200.0, 200.0, 250.0), FRotator::ZeroRotator))
		{
			Lamp->SetActorLabel(TEXT("Lamp"));
		}
		if (APlayerStart* Start = World->SpawnActor<APlayerStart>(FVector(200.0, 200.0, 100.0), FRotator(0.0, 90.0, 0.0)))
		{
			Start->SetActorLabel(TEXT("Inside"));
		}
	}

	FMantleExportResult ExportAsPrefab(UWorld* World, const TSet<FString>& Quoted)
	{
		FMantleExportOptions Options;
		Options.bPrefab = true;
		Options.PrefabQuotedNames = &Quoted;
		return FMantlePlaceExporter::Export(World, Options);
	}

	TArray<const FMantleEntity*> OfType(const FMantleExportedPrefab& Prefab, const EMantleEntityType Type)
	{
		TArray<const FMantleEntity*> Found;
		for (const FMantleEntity& Entity : Prefab.Entities)
		{
			if (Entity.Type == Type)
			{
				Found.Add(&Entity);
			}
		}
		return Found;
	}

	FMantleEntity MakeEntity(const TCHAR* Id, const EMantleEntityType Type, const TCHAR* Name, const TCHAR* Parent = TEXT(""))
	{
		FMantleEntity Entity;
		Entity.Id = Id;
		Entity.Type = Type;
		Entity.Name = Name;
		Entity.Parent = Parent;
		Entity.Props.Set<FMantleEmptyProps>(FMantleEmptyProps{});
		return Entity;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePrefabExportPacksTest,
	"Mantle.Editor.Prefabs.LevelExportsAsPackedPrefab",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePrefabExportPacksTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlacePrefabsTestPrivate;
	FPrefabWorld Fixture;
	if (!TestNotNull(TEXT("the world was made"), Fixture.World))
	{
		return false;
	}
	BuildApartment(Fixture.World);

	// The place's scripts quote "Pillar" (FindFirst("Pillar")): those meshes stay findable by their name.
	const TSet<FString> Quoted = { TEXT("Pillar") };
	const FMantleExportResult Exported = ExportAsPrefab(Fixture.World, Quoted);
	TestEqual(TEXT("the prefab level exports without errors"), Exported.Errors.Num(), 0);
	for (const FMantleParseError& Error : Exported.Errors)
	{
		AddInfo(Error.ToString());
	}
	TestEqual(TEXT("a prefab level's export has no scripts"), Exported.Place.Scripts.Num(), 0);
	TestEqual(TEXT("and no cells"), Exported.Cells.Num(), 0);

	TSet<FString> Used;
	FMantleExportedPrefab Prefab;
	TArray<FMantleParseError> Errors;
	TestTrue(TEXT("Lift takes every entity"), FMantlePlacePrefabs::Lift(TEXT("Apartment_A"), TEXT("/Game/Test/Prefabs/Apartment_A"),
		Exported.Place.Entities, Exported.Place.Seats.Num(), Used, Prefab, Errors));
	TestEqual(TEXT("with no errors"), Errors.Num(), 0);

	TestEqual(TEXT("the prefab is named after its level"), Prefab.Name, FString(TEXT("Apartment_A")));
	TestEqual(TEXT("its id is pfb_ and 32 hex digits"), Prefab.Id.Len(), 36);
	TestTrue(TEXT("its id starts pfb_"), Prefab.Id.StartsWith(TEXT("pfb_")));
	TestEqual(TEXT("its id is the same on every export"), Prefab.Id, FMantlePlacePrefabs::PrefabId(TEXT("apartment_a")));

	if (!TestTrue(TEXT("the prefab has entities"), Prefab.Entities.Num() > 0))
	{
		return false;
	}
	const FMantleEntity& Root = Prefab.Entities[0];
	TestTrue(TEXT("the first entity is the root Group"), Root.Type == EMantleEntityType::Group);
	TestTrue(TEXT("the root has no parent"), Root.Parent.IsEmpty());
	TestTrue(TEXT("the root is the pivot: the identity"), Root.Transform.Equals(FTransform::Identity));
	TestEqual(TEXT("the root is named after the prefab"), Root.Name, FString(TEXT("Apartment_A")));

	TSet<FString> Ids;
	for (int32 Index = 1; Index < Prefab.Entities.Num(); ++Index)
	{
		const FMantleEntity& Piece = Prefab.Entities[Index];
		TestFalse(*FString::Printf(TEXT("'%s' has a parent"), *Piece.Name), Piece.Parent.IsEmpty());
		TestTrue(*FString::Printf(TEXT("'%s' has an ent_ id"), *Piece.Name), Piece.Id.StartsWith(TEXT("ent_")));
		TestFalse(*FString::Printf(TEXT("'%s' is not the place's own id"), *Piece.Name),
			Exported.Place.Entities.ContainsByPredicate([&Piece](const FMantleEntity& Entity) { return Entity.Id == Piece.Id; }));
		Ids.Add(Piece.Id);
	}
	Ids.Add(Root.Id);
	TestEqual(TEXT("every id is unique"), Ids.Num(), Prefab.Entities.Num());
	TestTrue(TEXT("and every id is taken"), Used.Includes(Ids));

	// The four walls alike pack into one InstancedMesh under the root, instances relative to the pivot.
	const TArray<const FMantleEntity*> Packed = OfType(Prefab, EMantleEntityType::InstancedMesh);
	if (TestEqual(TEXT("the walls are one InstancedMesh"), Packed.Num(), 1))
	{
		const FMantleInstancedMeshProps& Instances = Packed[0]->Props.Get<FMantleInstancedMeshProps>();
		TestEqual(TEXT("with four instances"), Instances.Instances.Num(), 4);
		TestEqual(TEXT("under the root"), Packed[0]->Parent, Root.Id);
		bool bFoundWall = false;
		for (const FTransform& Instance : Instances.Instances)
		{
			bFoundWall |= (Instance * Packed[0]->Transform).GetLocation().Equals(FVector(400.0, 400.0, 0.0), 0.1);
		}
		TestTrue(TEXT("a wall is where it was, relative to the pivot"), bFoundWall);
	}

	const TArray<const FMantleEntity*> Meshes = OfType(Prefab, EMantleEntityType::StaticMesh);
	TestTrue(TEXT("the door stays a StaticMesh"), Meshes.ContainsByPredicate([](const FMantleEntity* Entity) { return Entity->Name == TEXT("Door"); }));
	TestEqual(TEXT("both pillars a script names stay StaticMesh"),
		Meshes.FilterByPredicate([](const FMantleEntity* Entity) { return Entity->Name == TEXT("Pillar"); }).Num(), 2);
	TestEqual(TEXT("the lamp is a PointLight"), OfType(Prefab, EMantleEntityType::PointLight).Num(), 1);
	TestEqual(TEXT("no Player Start"), OfType(Prefab, EMantleEntityType::PlayerStart).Num(), 0);

	const FMantleEntity* Inside = Prefab.Entities.FindByPredicate([](const FMantleEntity& Entity) { return Entity.Name == TEXT("Inside"); });
	if (TestNotNull(TEXT("the Player Start is a piece named Inside"), Inside))
	{
		TestTrue(TEXT("an empty Group"), Inside->Type == EMantleEntityType::Group);
		TestTrue(TEXT("with no properties"), Inside->Props.IsType<FMantleEmptyProps>());
		TestTrue(TEXT("at the Player Start's spot"), Inside->Transform.GetLocation().Equals(FVector(200.0, 200.0, 100.0), 0.1));
	}

	// Without the quoted names, the pillars pack too: two alike are enough in a prefab.
	const FMantleExportResult Unquoted = ExportAsPrefab(Fixture.World, TSet<FString>());
	FMantleExportedPrefab PrefabUnquoted;
	TSet<FString> UsedUnquoted;
	FMantlePlacePrefabs::Lift(TEXT("Apartment_A"), FString(), Unquoted.Place.Entities, 0, UsedUnquoted, PrefabUnquoted, Errors);
	TestEqual(TEXT("unnamed, the pillars pack as well"), OfType(PrefabUnquoted, EMantleEntityType::InstancedMesh).Num(), 2);
	TestEqual(TEXT("and the ids are the same on every export"), PrefabUnquoted.Entities[0].Id, Root.Id);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePrefabRefusalsTest,
	"Mantle.Editor.Prefabs.RefusesWhatACopyMayNotHold",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePrefabRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlacePrefabsTestPrivate;

	// A sun belongs to the whole place: a prefab level with one is refused, saying which.
	{
		FPrefabWorld Fixture;
		SpawnMesh(Fixture.World, TEXT("Floor"), CubePath, FVector::ZeroVector);
		if (ADirectionalLight* Sun = Fixture.World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator::ZeroRotator))
		{
			Sun->SetActorLabel(TEXT("Sun"));
		}
		const FMantleExportResult Exported = ExportAsPrefab(Fixture.World, TSet<FString>());
		TSet<FString> Used;
		FMantleExportedPrefab Prefab;
		TArray<FMantleParseError> Errors;
		TestFalse(TEXT("Lift refuses a DirectionalLight"), FMantlePlacePrefabs::Lift(TEXT("Shell"), FString(), Exported.Place.Entities, 0, Used, Prefab, Errors));
		TestTrue(TEXT("the error names it"), Errors.ContainsByPredicate([](const FMantleParseError& Error)
		{
			return Error.Message.Contains(TEXT("'Sun'")) && Error.Message.Contains(TEXT("DirectionalLight"));
		}));
		TestFalse(TEXT("and leaves it out"), Prefab.Entities.ContainsByPredicate([](const FMantleEntity& Entity) { return Entity.Name == TEXT("Sun"); }));
	}

	// The types the plan refuses, by type; a child of a refused parent stays, under the pivot.
	{
		TArray<FMantleEntity> Entities;
		Entities.Add(MakeEntity(TEXT("ent_spawn"), EMantleEntityType::VehicleSpawn, TEXT("Car")));
		Entities.Add(MakeEntity(TEXT("ent_child"), EMantleEntityType::Group, TEXT("Child"), TEXT("ent_spawn")));
		Entities.Add(MakeEntity(TEXT("ent_point"), EMantleEntityType::ScriptPoint, TEXT("Point")));
		FMantleEntity Ball = MakeEntity(TEXT("ent_ball"), EMantleEntityType::StaticMesh, TEXT("Ball"));
		FMantleStaticMeshProps BallMesh;
		BallMesh.Mesh = TEXT("ast_sphere");
		BallMesh.Physics.Emplace();
		Ball.Props.Set<FMantleStaticMeshProps>(BallMesh);
		Entities.Add(Ball);
		TSet<FString> Used;
		FMantleExportedPrefab Prefab;
		TArray<FMantleParseError> Errors;
		FMantlePlacePrefabs::Lift(TEXT("Garage"), FString(), Entities, /*Seats*/ 1, Used, Prefab, Errors);
		TestEqual(TEXT("a vehicle spawn, a script point, a physics ball and the seat are refused"), Errors.Num(), 4);
		TestEqual(TEXT("the root and the child are left"), Prefab.Entities.Num(), 2);
		if (Prefab.Entities.Num() == 2)
		{
			TestEqual(TEXT("the child is under the pivot"), Prefab.Entities[1].Parent, Prefab.Entities[0].Id);
		}
	}

	// Every type the plan allows is allowed; the place-wide ones are not.
	for (const EMantleEntityType Type : { EMantleEntityType::StaticMesh, EMantleEntityType::InstancedMesh, EMantleEntityType::SkeletalMesh,
		EMantleEntityType::Group, EMantleEntityType::PointLight, EMantleEntityType::SpotLight, EMantleEntityType::RectLight,
		EMantleEntityType::TriggerVolume, EMantleEntityType::SoundEmitter, EMantleEntityType::Decal, EMantleEntityType::Text,
		EMantleEntityType::Effect, EMantleEntityType::ReflectionProbe })
	{
		TestTrue(*FString::Printf(TEXT("%s is allowed"), MantleEntityTypeToString(Type)), FMantlePlacePrefabs::IsAllowedType(Type));
	}
	for (const EMantleEntityType Type : { EMantleEntityType::PlayerStart, EMantleEntityType::DirectionalLight, EMantleEntityType::VehicleSpawn,
		EMantleEntityType::ItemSpawn, EMantleEntityType::WeaponSpawn, EMantleEntityType::CrowdSpawner, EMantleEntityType::ScriptPoint,
		EMantleEntityType::Terrain, EMantleEntityType::WaterBody, EMantleEntityType::VoxelWorld, EMantleEntityType::Scatter, EMantleEntityType::Constraint })
	{
		TestFalse(*FString::Printf(TEXT("%s is refused"), MantleEntityTypeToString(Type)), FMantlePlacePrefabs::IsAllowedType(Type));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePrefabReferencesTest,
	"Mantle.Editor.Prefabs.IdReferencesFollowTheNewIds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePrefabReferencesTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlacePrefabsTestPrivate;

	// An interactable door whose parts name its handle (anchor) and its panel and a refused spawn (highlights).
	TArray<FMantleEntity> Entities;
	FMantleEntity Door = MakeEntity(TEXT("ent_door"), EMantleEntityType::Group, TEXT("Door"));
	FMantleInteractableSpec Interactable;
	FMantleInteractablePartSpec& Part = Interactable.Parts.AddDefaulted_GetRef();
	Part.Id = TEXT("handle");
	Part.AnchorEntity = TEXT("ent_handle");
	Part.HighlightEntities = { TEXT("ent_panel"), TEXT("ent_spawn") };
	Door.Interactable = Interactable;
	Entities.Add(Door);
	Entities.Add(MakeEntity(TEXT("ent_handle"), EMantleEntityType::Group, TEXT("Handle"), TEXT("ent_door")));
	Entities.Add(MakeEntity(TEXT("ent_panel"), EMantleEntityType::Group, TEXT("Panel"), TEXT("ent_door")));

	// A kept Group, a refused spawn under it, a refused point under that, and a child of the point: the child goes under the kept
	// Group (the nearest kept ancestor), with both refused transforms composed in.
	FMantleEntity Shelf = MakeEntity(TEXT("ent_shelf"), EMantleEntityType::Group, TEXT("Shelf"));
	FMantleEntity Spawn = MakeEntity(TEXT("ent_spawn"), EMantleEntityType::VehicleSpawn, TEXT("Car"), TEXT("ent_shelf"));
	Spawn.Transform = FTransform(FVector(100.0, 0.0, 0.0));
	FMantleEntity Point = MakeEntity(TEXT("ent_point"), EMantleEntityType::ScriptPoint, TEXT("Point"), TEXT("ent_spawn"));
	Point.Transform = FTransform(FVector(0.0, 10.0, 0.0));
	FMantleEntity Cup = MakeEntity(TEXT("ent_cup"), EMantleEntityType::Group, TEXT("Cup"), TEXT("ent_point"));
	Cup.Transform = FTransform(FVector(0.0, 0.0, 1.0));
	Entities.Append({ Shelf, Spawn, Point, Cup });

	TSet<FString> Used;
	FMantleExportedPrefab Prefab;
	TArray<FMantleParseError> Errors;
	FMantlePlacePrefabs::Lift(TEXT("Room"), FString(), Entities, 0, Used, Prefab, Errors);
	TestEqual(TEXT("the spawn and the point are refused"), Errors.Num(), 2);

	auto Find = [&Prefab](const TCHAR* Name) { return Prefab.Entities.FindByPredicate([Name](const FMantleEntity& Entity) { return Entity.Name == Name; }); };
	const FMantleEntity* NewDoor = Find(TEXT("Door"));
	const FMantleEntity* NewHandle = Find(TEXT("Handle"));
	const FMantleEntity* NewPanel = Find(TEXT("Panel"));
	if (!TestTrue(TEXT("the door and its parts are kept"), NewDoor && NewHandle && NewPanel && NewDoor->Interactable.IsSet()))
	{
		return false;
	}
	const FMantleInteractablePartSpec& NewPart = NewDoor->Interactable.GetValue().Parts[0];
	TestEqual(TEXT("the part's anchor is the handle's new id"), NewPart.AnchorEntity, NewHandle->Id);
	TestTrue(TEXT("its highlight is the panel's new id, and the refused spawn is dropped"), NewPart.HighlightEntities == TArray<FString>({ NewPanel->Id }));

	const FMantleEntity* NewShelf = Find(TEXT("Shelf"));
	const FMantleEntity* NewCup = Find(TEXT("Cup"));
	if (TestTrue(TEXT("the shelf and the cup are kept"), NewShelf && NewCup))
	{
		TestEqual(TEXT("the cup is under the nearest kept ancestor"), NewCup->Parent, NewShelf->Id);
		TestTrue(TEXT("where it was under the refused ones"), NewCup->Transform.GetLocation().Equals(FVector(100.0, 10.0, 1.0), 1.0e-6));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePrefabNamesAndCountsTest,
	"Mantle.Editor.Prefabs.NamesAndCounts",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePrefabNamesAndCountsTest::RunTest(const FString& Parameters)
{
	// Two levels of one name in different subfolders: a script couldn't tell them apart.
	TArray<FMantleParseError> Errors;
	const TArray<FString> Names = FMantlePlacePrefabs::CheckNames({
		FSoftObjectPath(TEXT("/Game/City/Prefabs/Apartment.Apartment")),
		FSoftObjectPath(TEXT("/Game/City/Prefabs/Old/apartment.apartment")),
		FSoftObjectPath(TEXT("/Game/City/Prefabs/Shop.Shop")) }, Errors);
	TestEqual(TEXT("the clash is refused"), Errors.Num(), 1);
	TestEqual(TEXT("one name per level"), Names.Num(), 3);
	if (Names.Num() == 3)
	{
		TestEqual(TEXT("the first keeps its name"), Names[0], FString(TEXT("Apartment")));
		TestTrue(TEXT("the second does not publish"), Names[1].IsEmpty());
		TestEqual(TEXT("the third is fine"), Names[2], FString(TEXT("Shop")));
	}

	// Pieces: a prefab over its cap, and the place over its own.
	FMantleExportedPrefab Big;
	Big.Name = TEXT("Big");
	Big.Entities.SetNum(FMantlePlacePrefabs::MaxPiecesPerPrefab + 1);
	Errors.Reset();
	FMantlePlacePrefabs::CheckCounts({ Big }, Errors);
	TestEqual(TEXT("a prefab over its pieces is refused"), Errors.Num(), 1);

	FMantleExportedPrefab Fits;
	Fits.Name = TEXT("Fits");
	Fits.Entities.SetNum(FMantlePlacePrefabs::MaxPiecesPerPrefab);
	TArray<FMantleExportedPrefab> Many;
	for (int32 Index = 0; Index * FMantlePlacePrefabs::MaxPiecesPerPrefab <= FMantlePlacePrefabs::MaxPiecesPerPlace; ++Index)
	{
		Many.Add(Fits);
	}
	Errors.Reset();
	FMantlePlacePrefabs::CheckCounts(Many, Errors);
	TestEqual(TEXT("prefabs over the place's pieces are refused once"), Errors.Num(), 1);

	Errors.Reset();
	FMantlePlacePrefabs::CheckCounts({ Fits }, Errors);
	TestEqual(TEXT("one that fits is fine"), Errors.Num(), 0);
	TestTrue(TEXT("its coverage line says how to spawn it"), FMantlePlacePrefabs::DescribePublished(Fits).Contains(TEXT("Assets:SpawnLevel")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePrefabJsonTest,
	"Mantle.Editor.Prefabs.PlaceFileCarriesPrefabs",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePrefabJsonTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlacePrefabsTestPrivate;
	FPrefabWorld Fixture;
	BuildApartment(Fixture.World);
	const FMantleExportResult Exported = ExportAsPrefab(Fixture.World, TSet<FString>());
	TSet<FString> Used;
	FMantleExportedPrefab Prefab;
	TArray<FMantleParseError> Errors;
	FMantlePlacePrefabs::Lift(TEXT("Apartment_A"), FString(), Exported.Place.Entities, 0, Used, Prefab, Errors);

	FMantlePlace Place;
	Place.SchemaVersion = MANTLE_PLACE_SCHEMA_VERSION;
	Place.PlaceId = TEXT("plc_prefab_test");
	Place.Metadata.Name = TEXT("Prefab test");
	Place.Metadata.AuthorId = TEXT("usr_test");

	const FString Without = FMantlePlaceExporter::ToJson(Place);
	TestFalse(TEXT("a place without prefabs writes no prefabs key"), Without.Contains(TEXT("\"prefabs\"")));
	const TArray<FMantleExportedPrefab> None;
	TestEqual(TEXT("and an empty list writes the same bytes"), FMantlePlaceExporter::ToJson(Place, nullptr, &None), Without);

	const TArray<FMantleExportedPrefab> One = { Prefab };
	const FString With = FMantlePlaceExporter::ToJson(Place, nullptr, &One);
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("the place file parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(With), Root) && Root.IsValid()))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Prefabs = nullptr;
	if (!TestTrue(TEXT("it has a top-level prefabs array"), Root->TryGetArrayField(TEXT("prefabs"), Prefabs) && Prefabs && Prefabs->Num() == 1))
	{
		return false;
	}
	const TSharedPtr<FJsonObject> First = (*Prefabs)[0]->AsObject();
	TestEqual(TEXT("the prefab's id"), First->GetStringField(TEXT("id")), Prefab.Id);
	TestEqual(TEXT("its name"), First->GetStringField(TEXT("name")), FString(TEXT("Apartment_A")));
	const TArray<TSharedPtr<FJsonValue>>* Entities = nullptr;
	TestTrue(TEXT("its entities, each written as the place's are"), First->TryGetArrayField(TEXT("entities"), Entities) && Entities && Entities->Num() == Prefab.Entities.Num());
	if (Entities && Entities->Num() > 0)
	{
		const TSharedPtr<FJsonObject> RootEntity = (*Entities)[0]->AsObject();
		TestEqual(TEXT("the root is a Group"), RootEntity->GetStringField(TEXT("type")), FString(TEXT("Group")));
		TestTrue(TEXT("with a null parent"), RootEntity->HasTypedField<EJson::Null>(TEXT("parent")));
	}
	const FString ArrayOnly = FMantlePlaceExporter::PrefabsToJson(One);
	TestTrue(TEXT("PrefabsToJson writes the same array"), With.Contains(ArrayOnly.Mid(1, ArrayOnly.Len() - 2)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePrefabCoverageTest,
	"Mantle.Editor.Prefabs.CoverageNamesThePrefab",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePrefabCoverageTest::RunTest(const FString& Parameters)
{
	FMantleCoverage From;
	From.Add(MantleCoverageCategory::StaticMeshes, EMantleCoverageOutcome::Dropped, TEXT("Vase"), TEXT("left out: reasons."));
	From.Add(MantleCoverageCategory::SubLevels, EMantleCoverageOutcome::Kept, TEXT("Apartment_A_LevelInstance_3"), TEXT("loaded in the editor."));
	From.Add(MantleCoverageCategory::SubLevels, EMantleCoverageOutcome::Kept, TEXT("Kitchen"), TEXT("loaded in the editor."));
	FMantleCoverage To;
	FMantlePlacePrefabs::AppendCoverage(TEXT("Apartment_A"), TEXT("Apartment_A_LevelInstance_3"), From, To);
	TestEqual(TEXT("the drop is kept"), To.Count(MantleCoverageCategory::StaticMeshes, EMantleCoverageOutcome::Dropped), int64(1));
	const FMantleCoverageCategory* Meshes = To.Find(MantleCoverageCategory::StaticMeshes);
	TestTrue(TEXT("named after its prefab"), Meshes && Meshes->Get(EMantleCoverageOutcome::Dropped).Examples.Num() == 1
		&& Meshes->Get(EMantleCoverageOutcome::Dropped).Examples[0].Name == TEXT("Prefab 'Apartment_A': Vase"));
	TestEqual(TEXT("the prefab level's own load is not a sub-level line; a nested one is"),
		To.Count(MantleCoverageCategory::SubLevels, EMantleCoverageOutcome::Kept), int64(1));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
