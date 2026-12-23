// Copyright Joshua Eger. All Rights Reserved.
#include "MantleHeightfieldReader.h"
#include "MantleScatter.h"
#include "MantleScatterCells.h"
#include "MantleScatterVolume.h"
#include "MantleShadowDistance.h"
#include "MantleTerrainGrass.h"
#include "MantleTerrainSurface.h"
#include "MantleTestView.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#include "Scalability.h"
#include "Tasks/Task.h"

#if WITH_DEV_AUTOMATION_TESTS

// What stands around a view that moves: terrain grass and Scatter cells under a full live-instance limit, grass on a scaled terrain, a mesh's
// shadow past its shadow distance; and which Scatters stand again when the Foliage setting changes. Each runs the real component in a game world.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleViewWalkTestPrivate
{
	UStaticMesh* EngineCube()
	{
		return LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	}

	TArray<FMantleGrassEntryAssets> CubeLooks()
	{
		TArray<FMantleGrassEntryAssets> Looks;
		Looks.AddDefaulted_GetRef().Mesh = EngineCube();
		return Looks;
	}

	int32 FoliageQuality()
	{
		return Scalability::GetQualityLevels().FoliageQuality;
	}

	/** A flat strip of 16 of a sparse grass's 32 m cells along X, one deep. */
	TSharedPtr<const FMantleHeightfield> GrassStrip()
	{
		TSharedRef<FMantleHeightfield> Field = MakeShared<FMantleHeightfield>();
		Field->Width = 257;
		Field->Height = 17;
		Field->SpacingX = 200.0f;
		Field->SpacingY = 200.0f;
		Field->HeightScale = 1.0f;
		Field->HeightOffset = 0.0f;
		Field->Heights.Init(0, Field->Width * Field->Height);
		return Field;
	}

	/** A grass map that is full everywhere, so a cell holds every instance it asks for. */
	TSharedPtr<const FMantleTerrainWeights> FullGrassMap()
	{
		TArray<FColor> Pixels;
		Pixels.Init(FColor(255, 0, 0, 0), 16);
		TSharedRef<FMantleTerrainWeights> Map = MakeShared<FMantleTerrainWeights>();
		FMantleTerrainWeights::FromPixels(4, 4, Pixels, *Map, /*bKeepPixels*/ true);
		return Map;
	}

	/** A quarter of an instance a square meter, drawn to ReachCm once this machine's Foliage setting has had its share. */
	FMantleTerrainGrass SparseGrass(const double ReachCm)
	{
		FMantleTerrainGrass Entry;
		Entry.Density = 0.25;
		Entry.Channel = 0;
		Entry.CullStart = 0.0;
		Entry.CullEnd = ReachCm / FMantleScatter::FoliageTierDistance(FoliageQuality());
		return Entry;
	}

	/** The strip's cells on Owner, for Entry at this machine's Foliage setting. */
	MantleTestView::FCellRow GrassRow(AActor* Owner, const FMantleHeightfield& Field, const FMantleTerrainGrass& Entry)
	{
		MantleTestView::FCellRow Row;
		Row.Owner = Owner;
		Row.Side = FMantleTerrainGrassGenerator::CellSizeCm(Entry);
		Row.Counts.Init(FMantleTerrainGrassGenerator::CandidateCount(Entry, FMantleScatter::FoliageTierDensity(FoliageQuality())),
			FMantleTerrainGrassGenerator::CellCount(Field, Row.Side).X);
		return Row;
	}

	UMantleTerrainGrassComponent* AddGrass(AActor* Owner, const TSharedPtr<const FMantleHeightfield>& Field, const FMantleTerrainGrass& Entry)
	{
		UMantleTerrainGrassComponent* Grass = NewObject<UMantleTerrainGrassComponent>(Owner);
		Grass->Init(Field, { Entry }, CubeLooks(), { FullGrassMap() });
		Grass->RegisterComponent();
		return Grass;
	}

	TWeakObjectPtr<UInstancedStaticMeshComponent> OnlyInstances(const AActor* Owner)
	{
		TArray<UInstancedStaticMeshComponent*> Found;
		Owner->GetComponents(Found);
		return Found.Num() == 1 ? Found[0] : nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleTerrainGrassWalkTest,
	"Mantle.Runtime.TerrainGrass.WalkUnderALimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleTerrainGrassWalkTest::RunTest(const FString& Parameters)
{
	using namespace MantleViewWalkTestPrivate;
	using namespace MantleTestView;

	FViewWorld View;
	if (!TestTrue(TEXT("a world with a view"), View.HasView()) || !TestNotNull(TEXT("the cube"), EngineCube()))
	{
		return false;
	}
	AActor* Owner = View.SpawnOwner();
	const TSharedPtr<const FMantleHeightfield> Field = GrassStrip();
	const double Reach = 8.0 * FMantleTerrainGrassGenerator::BaseCellCm;
	const FMantleTerrainGrass Entry = SparseGrass(Reach);
	const FCellRow Row = GrassRow(Owner, *Field, Entry);
	if (!TestEqual(TEXT("sixteen cells"), Row.Counts.Num(), 16) || !TestTrue(TEXT("that hold grass"), Row.Counts[0] > 0))
	{
		return false;
	}

	// Once for the whole walk, however often a cell is turned away, and once for the second terrain below.
	AddExpectedError(TEXT("the live grass limit"), EAutomationExpectedErrorFlags::Contains, 2);
	const int32 Cap = Row.Counts[0] * 11 / 2;
	const FConsoleValue Limit(TEXT("mantle.Grass.MaxLiveInstances"), Cap);
	if (!TestTrue(TEXT("the limit's console variable"), Limit.IsValid()))
	{
		return false;
	}
	UMantleTerrainGrassComponent* Grass = AddGrass(Owner, Field, Entry);
	WalkUnderALimit(*this, View, *Grass, Row, Row.Side * 0.5, Reach, Cap, Limit);

	View.MoveView(FVector(1.0e7, 0.0, 200.0));
	TestEqual(TEXT("far away, nothing stands"), Settle(*Grass, Row, {}).Num(), 0);
	Grass->DestroyComponent();

	// The limit is shared by every terrain: another one, after the first is gone, has all of it to itself again.
	Limit.Set(Cap);
	View.MoveView(FVector(Row.Middle(2), Row.Side * 0.5, 200.0));
	UMantleTerrainGrassComponent* Second = AddGrass(Owner, Field, Entry);
	const TArray<int32> Standing = Settle(*Second, Row, { 1, 2, 3 });
	TestEqual(TEXT("a second terrain's grass fills the limit"), Standing.Num(), 5);
	Second->DestroyComponent();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleTerrainGrassScaledReachTest,
	"Mantle.Runtime.TerrainGrass.ScaledTerrainKeepsItsDrawDistance",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleTerrainGrassScaledReachTest::RunTest(const FString& Parameters)
{
	using namespace MantleViewWalkTestPrivate;
	using namespace MantleTestView;

	FViewWorld View;
	if (!TestTrue(TEXT("a world with a view"), View.HasView()) || !TestNotNull(TEXT("the cube"), EngineCube()))
	{
		return false;
	}
	const TSharedPtr<const FMantleHeightfield> Field = GrassStrip();
	// Four cells of world distance: four cells of a plain terrain, two of one twice the size, eight of one half the size.
	const double ReachCm = 4.0 * FMantleTerrainGrassGenerator::BaseCellCm;
	const FMantleTerrainGrass Entry = SparseGrass(ReachCm);
	for (const double Scale : { 1.0, 2.0, 0.5 })
	{
		AActor* Owner = View.SpawnOwner(FVector(Scale));
		const FCellRow Row = GrassRow(Owner, *Field, Entry);
		View.MoveView(FVector(Row.Middle(7), Row.Side * 0.5, 0.0) * Scale);
		UMantleTerrainGrassComponent* Grass = AddGrass(Owner, Field, Entry);
		const TArray<int32> Expected = Row.Within(Row.Middle(7), ReachCm / Scale);
		const TArray<int32> Standing = Settle(*Grass, Row, Expected);
		TestTrue(*FString::Printf(TEXT("at scale %g the grass in reach stands and no more (%s, expected %s)"), Scale, *CellList(Standing), *CellList(Expected)),
			Standing == Expected);
		Grass->DestroyComponent();
		Owner->Destroy();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleScatterCellsWalkTest,
	"Mantle.Runtime.Scatter.Cells.WalkUnderALimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleScatterCellsWalkTest::RunTest(const FString& Parameters)
{
	using namespace MantleViewWalkTestPrivate;
	using namespace MantleTestView;

	FViewWorld View;
	if (!TestTrue(TEXT("a world with a view"), View.HasView()) || !TestNotNull(TEXT("the cube"), EngineCube()))
	{
		return false;
	}

	// A strip 1.5 km long and 4 m wide: 6,000 instances in a row of 90 m cells.
	FMantleScatterParams Params;
	Params.Seed = 189;
	Params.HalfExtent = FVector(1000.0, 1000.0, 0.0);
	Params.Shape = EMantleScatterShape::Path;
	Params.Path = { FVector2D(0.0, 0.0), FVector2D(150000.0, 0.0) };
	Params.Width = 400.0;
	Params.Density = 1.0;
	Params.DrawDistance = 100000.0;
	Params.Meshes.AddDefaulted_GetRef().MeshId = TEXT("ast_cube");
	FString Error;
	const TSharedPtr<const FMantleScatterCellIndex> Index = FMantleScatter::BuildCellIndex(Params, Error);
	if (!TestTrue(*FString::Printf(TEXT("the index builds (%s)"), *Error), Index.IsValid())
		|| !TestEqual(TEXT("one row of cells"), Index->CellsY, 1) || !TestTrue(TEXT("a dozen or more of them"), Index->CellsX >= 12))
	{
		return false;
	}

	FCellRow Row;
	Row.Owner = View.SpawnOwner();
	Row.Origin = Index->CellBoundsCm(FIntPoint(0, 0)).Min.X;
	Row.Side = static_cast<double>(Index->CellMm) * 0.1;
	int32 Most = 0;
	for (int32 Cell = 0; Cell < Index->CellsX; ++Cell)
	{
		TArray<FMantleScatterInstance> Instances;
		FMantleScatter::GenerateCell(Params, *Index, FIntPoint(Cell, 0), Instances, Error, FMantleScatterGenerateOptions());
		Row.Counts.Add(Instances.Num());
		Most = FMath::Max(Most, Instances.Num());
	}

	// Other Scatters may stand in this process: the limit is shared, so it is set above them.
	const int64 Before = UMantleScatterCellsComponent::GetWorldLiveInstances();
	const int64 Cap = static_cast<int64>(Most) * 11 / 2;
	// Once for the whole walk, however often a cell is turned away.
	AddExpectedError(TEXT("the live instance limit"), EAutomationExpectedErrorFlags::Contains, 1);
	const FConsoleValue Limit(TEXT("mantle.Scatter.MaxLiveInstances"), static_cast<int32>(Before + Cap));
	if (!TestTrue(TEXT("the limit's console variable"), Limit.IsValid()))
	{
		return false;
	}

	const double Reach = 8.0 * Row.Side;
	UMantleScatterCellsComponent* Cells = NewObject<UMantleScatterCellsComponent>(Row.Owner);
	Cells->Init(Params, FMantleScatterGenerateOptions(), CubeLooks(), Reach, UE::Tasks::Launch(TEXT("MantleViewWalkTestIndex"), [Index]() { return Index; }));
	Cells->RegisterComponent();
	WalkUnderALimit(*this, View, *Cells, Row, 0.0, Reach, Cap, Limit);
	TestTrue(TEXT("nothing is left to do"), Cells->IsSettled());
	TestEqual(TEXT("the component counts what stands"), Cells->GetLiveInstances(), Row.StandingInstances());
	TestEqual(TEXT("and so does the shared count"), UMantleScatterCellsComponent::GetWorldLiveInstances(), Before + Row.StandingInstances());

	View.MoveView(FVector(1.0e7, 0.0, 200.0));
	TestEqual(TEXT("far away, nothing stands"), Settle(*Cells, Row, {}).Num(), 0);
	TestEqual(TEXT("and nothing is counted"), Cells->GetLiveInstances(), static_cast<int64>(0));

	// Taken down while it stands, it leaves no component on the actor and nothing in the shared count.
	View.MoveView(FVector(Row.Middle(5), 0.0, 200.0));
	TestTrue(TEXT("it stands again"), HasAll(Settle(*Cells, Row, { 4, 5, 6 }), { 4, 5, 6 }));
	Cells->DestroyComponent();
	TestEqual(TEXT("destroyed, it takes its cells along"), Row.Standing().Num(), 0);
	TestEqual(TEXT("and gives its share of the limit back"), UMantleScatterCellsComponent::GetWorldLiveInstances(), Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleScatterClumpSpacingTest,
	"Mantle.Runtime.Scatter.Cells.AClumpWithSpacingFinishes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleScatterClumpSpacingTest::RunTest(const FString& Parameters)
{
	// 250,000 candidates in one 5 m clump, 1 m apart: without the thinning and the early stop each is checked against thousands of neighbors.
	FMantleScatterParams Params;
	Params.Seed = 189;
	Params.HalfExtent = FVector(5000.0, 5000.0, 0.0);
	Params.Density = 25.0;
	Params.DrawDistance = 3000.0;
	Params.ClusterCount = 1;
	Params.ClusterRadius = 500.0;
	Params.MinSpacing = 100.0;
	Params.Meshes.AddDefaulted_GetRef().MeshId = TEXT("ast_cube");

	const double Start = FPlatformTime::Seconds();
	FString Error;
	TArray<FMantleScatterInstance> Whole;
	TArray<FMantleScatterInstance> ByCells;
	const TSharedPtr<const FMantleScatterCellIndex> Index = FMantleScatter::BuildCellIndex(Params, Error);
	if (!TestTrue(*FString::Printf(TEXT("it generates (%s)"), *Error), FMantleScatter::Generate(Params, Whole, Error)) || !TestTrue(TEXT("and indexes"), Index.IsValid()))
	{
		return false;
	}
	FMantleScatter::GenerateAllByCells(Params, *Index, ByCells, Error, FMantleScatterGenerateOptions());
	const double Seconds = FPlatformTime::Seconds() - Start;
	TestTrue(*FString::Printf(TEXT("the whole build, the index and every cell took %.2f s"), Seconds), Seconds < 10.0);

	// A 5 m disc has room for about 60 packed at random a meter apart.
	TestTrue(*FString::Printf(TEXT("the clump is full (%d)"), Whole.Num()), Whole.Num() > 30 && Whole.Num() < 120);
	TestTrue(TEXT("read in cells it is the same clump"), ByCells == Whole);
	int32 TooClose = 0;
	for (int32 A = 0; A < Whole.Num(); ++A)
	{
		for (int32 B = 0; B < A; ++B)
		{
			const int64 Dx = static_cast<int64>(Whole[A].X) - Whole[B].X;
			const int64 Dy = static_cast<int64>(Whole[A].Y) - Whole[B].Y;
			TooClose += Dx * Dx + Dy * Dy < 1000 * 1000 ? 1 : 0;
		}
	}
	TestEqual(TEXT("pairs closer than the spacing"), TooClose, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleScatterFoliageChangeTest,
	"Mantle.Runtime.Scatter.FoliageChangeRebuildsOnlyVisualScatter",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleScatterFoliageChangeTest::RunTest(const FString& Parameters)
{
	using namespace MantleViewWalkTestPrivate;

	MantleTestView::FViewWorld View;
	UStaticMesh* Cube = EngineCube();
	if (!TestNotNull(TEXT("a world"), View.World) || !TestNotNull(TEXT("the cube"), Cube))
	{
		return false;
	}
	AMantleScatterVolume* Volume = View.World->SpawnActor<AMantleScatterVolume>();
	if (!TestNotNull(TEXT("the volume"), Volume))
	{
		return false;
	}
	Volume->Meshes.AddDefaulted_GetRef().Mesh = Cube;
	Volume->HalfExtent = FVector(1000.0, 1000.0, 0.0);
	Volume->Density = 0.5;

	// Says the Foliage setting changed to another tier, as the engine does, without changing this machine's settings.
	auto SayFoliageIs = [](const int32 Quality)
	{
		Scalability::FQualityLevels Levels = Scalability::GetQualityLevels();
		Levels.FoliageQuality = Quality;
		Scalability::OnScalabilitySettingsChanged.Broadcast(Levels);
	};

	FString Error;
	TestTrue(*FString::Printf(TEXT("a visual scatter builds (%s)"), *Error), Volume->RefreshScatter(Error));
	const TWeakObjectPtr<UInstancedStaticMeshComponent> Visual = OnlyInstances(Volume);
	if (!TestTrue(TEXT("with its instances"), Visual.IsValid()))
	{
		return false;
	}
	SayFoliageIs(Volume->GetBuiltFoliageQuality());
	TestTrue(TEXT("the same tier leaves it standing"), OnlyInstances(Volume) == Visual && Visual.IsValid());
	SayFoliageIs(Volume->GetBuiltFoliageQuality() == 0 ? 1 : 0);
	TestFalse(TEXT("another tier stands it again"), Visual.IsValid());
	TestTrue(TEXT("with its instances once"), OnlyInstances(Volume).IsValid());

	// Made solid, the same volume listens no more: its bodies are the same at every tier.
	Volume->bCollision = true;
	TestTrue(*FString::Printf(TEXT("a solid scatter builds (%s)"), *Error), Volume->RefreshScatter(Error));
	const TWeakObjectPtr<UInstancedStaticMeshComponent> Solid = OnlyInstances(Volume);
	if (!TestTrue(TEXT("with its bodies"), Solid.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("and every instance"), Solid->GetInstanceCount(), 200);
	SayFoliageIs(0);
	TestTrue(TEXT("a Foliage change leaves a solid scatter standing"), Solid.IsValid());

	// And back.
	Volume->bCollision = false;
	TestTrue(TEXT("made visual again it builds"), Volume->RefreshScatter(Error));
	const TWeakObjectPtr<UInstancedStaticMeshComponent> Again = OnlyInstances(Volume);
	SayFoliageIs(Volume->GetBuiltFoliageQuality() == 0 ? 1 : 0);
	TestFalse(TEXT("and follows the setting again"), Again.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleShadowDistanceWalkTest,
	"Mantle.Runtime.DrawDistance.ShadowFollowsTheView",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleShadowDistanceWalkTest::RunTest(const FString& Parameters)
{
	using namespace MantleViewWalkTestPrivate;

	MantleTestView::FViewWorld View;
	UStaticMesh* Cube = EngineCube();
	if (!TestTrue(TEXT("a world with a view"), View.HasView()) || !TestNotNull(TEXT("the cube"), Cube))
	{
		return false;
	}
	UMantleShadowDistanceSubsystem* Shadows = View.World->GetSubsystem<UMantleShadowDistanceSubsystem>();
	if (!TestNotNull(TEXT("the shadow distances"), Shadows))
	{
		return false;
	}
	// 1 leaves every shadow on; the share itself is a fraction, so it is set by hand below.
	const MantleTestView::FConsoleValue Share(TEXT("mantle.Place.ShadowDistanceFraction"), 1);
	IConsoleVariable* Fraction = IConsoleManager::Get().FindConsoleVariable(TEXT("mantle.Place.ShadowDistanceFraction"));
	if (!TestNotNull(TEXT("its console variable"), Fraction))
	{
		return false;
	}
	Fraction->Set(0.5f, ECVF_SetByCode);

	// The engine's cube reaches 50 cm from the origin, so the view at X is X - 50 from it. Drawn to 60 m it casts to 30 m, and again within 27 m.
	AActor* Owner = View.SpawnOwner();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Owner);
	Mesh->SetMobility(EComponentMobility::Movable); // a Static one cannot be attached to a movable root
	Mesh->SetStaticMesh(Cube);
	Mesh->SetupAttachment(Owner->GetRootComponent());
	Mesh->RegisterComponent();
	Shadows->Track(Mesh, 6000.0);
	auto CastsAt = [&View, Shadows, Mesh](const double X)
	{
		View.MoveView(FVector(X, 0.0, 0.0));
		// A pass over the meshes starts at most every quarter of a second.
		FPlatformProcess::Sleep(0.3f);
		Shadows->Tick(0.3f);
		return static_cast<bool>(Mesh->CastShadow);
	};
	TestTrue(TEXT("near, it casts"), CastsAt(500.0));
	TestTrue(TEXT("just inside its shadow distance it still does"), CastsAt(3000.0));
	TestFalse(TEXT("past it, no more"), CastsAt(3100.0));
	TestFalse(TEXT("nor just back inside, so it does not flicker at the edge"), CastsAt(2900.0));
	TestTrue(TEXT("within nine tenths it casts again"), CastsAt(2700.0));
	TestTrue(TEXT("and goes on to the shadow distance"), CastsAt(2900.0));
	TestFalse(TEXT("then stops again"), CastsAt(5000.0));
	Fraction->Set(1.0f, ECVF_SetByCode);
	TestTrue(TEXT("a share of 1 puts the shadow back"), CastsAt(5000.0));

	TestEqual(TEXT("one mesh is followed"), Shadows->NumTracked(), 1);
	Mesh->DestroyComponent();
	FPlatformProcess::Sleep(0.3f);
	Shadows->Tick(0.3f);
	TestEqual(TEXT("and dropped once it is gone"), Shadows->NumTracked(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
