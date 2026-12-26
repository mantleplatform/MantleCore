// Copyright Joshua Eger. All Rights Reserved.
#include "MantleClientFeatures.h"
#include "MantleDrawDistance.h"
#include "MantleMinimap.h"
#include "MantlePlaceExporter.h"
#include "MantlePlaceLimits.h"
#include "MantlePlaceValidator.h"
#include "MantleTargetFeatures.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

// A mesh made with Unreal's fast build option (the default of BuildFromStaticMeshDescriptions in Blueprint and Python) can have any
// size saved in it: the engine's fast path never sets the render data's bounds when it builds the mesh again. What publishing
// makes of the size has to come from the mesh's points then, and a size that is right has to stay exactly as it is saved.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleMeshBoundsTestPrivate
{
	/**
	 * A closed box of Size cm with its low corner at the origin, made with the fast build option on or off. bLoosePoint leaves a point
	 * 9 m above it that no triangle uses, as deleting triangles does; a fast build keeps it.
	 */
	UStaticMesh* MakeBox(const FVector3f& Size, const bool bFastBuild, const bool bLoosePoint = false)
	{
		FMeshDescription Description;
		FStaticMeshAttributes Attributes(Description);
		Attributes.Register();
		Attributes.GetVertexInstanceUVs().SetNumChannels(1);
		const FName Slot(TEXT("Slot0"));
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames()[Group] = Slot;
		TArray<FVertexID> Corners;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVertexID Vertex = Description.CreateVertex();
			Attributes.GetVertexPositions()[Vertex] = FVector3f((Corner & 1) ? Size.X : 0.f, (Corner & 2) ? Size.Y : 0.f, (Corner & 4) ? Size.Z : 0.f);
			Corners.Add(Vertex);
		}
		const auto Quad = [&](const int32 A, const int32 B, const int32 C, const int32 D, const FVector3f& Normal)
		{
			const auto Instance = [&](const int32 Corner)
			{
				const FVertexInstanceID Id = Description.CreateVertexInstance(Corners[Corner]);
				Attributes.GetVertexInstanceNormals()[Id] = Normal;
				Attributes.GetVertexInstanceTangents()[Id] = FMath::Abs(Normal.X) > 0.5f ? FVector3f(0, 1, 0) : FVector3f(1, 0, 0);
				Attributes.GetVertexInstanceBinormalSigns()[Id] = 1.f;
				return Id;
			};
			Description.CreateTriangle(Group, { Instance(A), Instance(B), Instance(C) });
			Description.CreateTriangle(Group, { Instance(A), Instance(C), Instance(D) });
		};
		Quad(0, 1, 3, 2, FVector3f(0, 0, -1));
		Quad(4, 6, 7, 5, FVector3f(0, 0, 1));
		Quad(0, 4, 5, 1, FVector3f(0, -1, 0));
		Quad(2, 3, 7, 6, FVector3f(0, 1, 0));
		Quad(0, 2, 6, 4, FVector3f(-1, 0, 0));
		Quad(1, 5, 7, 3, FVector3f(1, 0, 0));
		if (bLoosePoint)
		{
			const FVertexID Loose = Description.CreateVertex();
			Attributes.GetVertexPositions()[Loose] = FVector3f(0.f, 0.f, Size.Z + 900.f);
			Description.CreateVertexInstance(Loose);
		}

		UPackage* Transient = GetTransientPackage();
		UStaticMesh* Mesh = NewObject<UStaticMesh>(Transient, MakeUniqueObjectName(Transient, UStaticMesh::StaticClass(), TEXT("BoundsBox")), RF_Transient);
		Mesh->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), Slot, Slot));
		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bMarkPackageDirty = false;
		Params.bAllowCpuAccess = true;
		Params.bFastBuild = bFastBuild;
		Mesh->BuildFromMeshDescriptions({ &Description }, Params);
		FStaticMeshCompilingManager::Get().FinishCompilation({ Mesh });
		return Mesh;
	}

	FBoxSphereBounds Sized(const FVector& Origin, const FVector& Extent, const double Radius)
	{
		FBoxSphereBounds Bounds(ForceInit);
		Bounds.Origin = Origin;
		Bounds.BoxExtent = Extent;
		Bounds.SphereRadius = Radius;
		return Bounds;
	}

	struct FWrongSize
	{
		const TCHAR* Name;
		FBoxSphereBounds Bounds;
	};

	/** The kinds of size found in RP City's models, and the ones the same uninitialized memory can hold. */
	TArray<FWrongSize> WrongSizes()
	{
		const double NaN = std::numeric_limits<double>::quiet_NaN();
		const double Impossible = -4611686018427387904.0; // as read from SM_PaveFill_* in RP City
		return {
			{ TEXT("zero"), Sized(FVector::ZeroVector, FVector::ZeroVector, 0.0) },
			{ TEXT("negative and huge"), Sized(FVector(Impossible), FVector(Impossible), Impossible) },
			{ TEXT("huge"), Sized(FVector::ZeroVector, FVector(3.0e9), 5.2e9) },
			{ TEXT("not a number"), Sized(FVector(NaN), FVector(NaN), NaN) },
			{ TEXT("a number that happens to be small"), Sized(FVector(3.0, 1.0, 2.0), FVector(4.0, 5.0, 6.0), 8.0) },
			{ TEXT("the right size in the wrong place"), Sized(FVector(90000.0, 0.0, 0.0), FVector(200.0, 10.0, 150.0), 250.2) },
			{ TEXT("a right box with a wrong radius"), Sized(FVector(200.0, 10.0, 150.0), FVector(200.0, 10.0, 150.0), 900000.0) },
		};
	}

	UStaticMeshComponent* ComponentOf(UStaticMesh* Mesh)
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetTransientPackage());
		Component->SetStaticMesh(Mesh);
		return Component;
	}

	double PublishedDrawDistance(const FMantleDrawDistanceSource& Source)
	{
		FMantleStaticMeshProps Props;
		FMantleDrawDistance::Apply(Source, FMantleTargetFeatures::All(), Props);
		return Props.DrawDistance;
	}

	/** An empty editor world for one test, destroyed with it. */
	struct FTestWorld
	{
		UWorld* World = nullptr;

		FTestWorld() { World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false, TEXT("MantleMeshBoundsTestWorld")); }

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

		AStaticMeshActor* Spawn(UStaticMesh* Mesh, const TCHAR* Label, const FVector& Location) const
		{
			AStaticMeshActor* Actor = World ? World->SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator) : nullptr;
			if (Actor)
			{
				Actor->SetActorLabel(Label);
				Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
				Actor->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));
				Actor->GetStaticMeshComponent()->UpdateBounds();
			}
			return Actor;
		}
	};

	/** The findings that name Mesh and say its saved size is wrong. */
	int32 WrongSizeWarnings(const FMantleValidationResult& Result, const UStaticMesh* Mesh)
	{
		int32 Count = 0;
		for (const FMantleValidationIssue& Issue : Result.Issues)
		{
			Count += Issue.Problem.Contains(Mesh->GetName()) && Issue.Problem.Contains(TEXT("wrong size saved in it")) ? 1 : 0;
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshBoundsWrongSizeTest,
	"Mantle.Editor.MeshBounds.AWrongSizeIsWorkedOutFromThePoints",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshBoundsWrongSizeTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshBoundsTestPrivate;

	// A wall module, 4 x 0.2 x 3 m: no cut-off of its own, in its cell.
	UStaticMesh* Good = MakeBox(FVector3f(400, 20, 300), /*bFastBuild*/ false);
	UStaticMesh* Wall = MakeBox(FVector3f(400, 20, 300), /*bFastBuild*/ true);
	const FMantleDrawDistanceSource Want = FMantleDrawDistance::ReadComponent(ComponentOf(Good));
	TestEqual(TEXT("the good wall's radius"), Want.SphereRadius, FVector(200, 10, 150).Size(), 0.1);
	TestEqual(TEXT("the good wall has no cut-off of its own"), PublishedDrawDistance(Want), FMantleDrawDistance::NoCutOff);

	for (const FWrongSize& Wrong : WrongSizes())
	{
		Wall->SetExtendedBounds(Wrong.Bounds);
		const FMantleDrawDistanceSource Read = FMantleDrawDistance::ReadComponent(ComponentOf(Wall));
		TestEqual(FString::Printf(TEXT("%s: the radius is the points'"), Wrong.Name), Read.SphereRadius, Want.SphereRadius, 0.1);
		TestEqual(FString::Printf(TEXT("%s: so is the footprint"), Wrong.Name), Read.FootprintRadius, Want.FootprintRadius, 0.1);
		TestEqual(FString::Printf(TEXT("%s: it publishes with the good wall's draw distance"), Wrong.Name), PublishedDrawDistance(Read), PublishedDrawDistance(Want));
	}

	// A size that no mesh can have is not believed either once the option is gone from the mesh.
	Good->SetExtendedBounds(Sized(FVector::ZeroVector, FVector::ZeroVector, 0.0));
	TestEqual(TEXT("a zero size without the option"), FMantleDrawDistance::ReadComponent(ComponentOf(Good)).SphereRadius, Want.SphereRadius, 0.1);
	const double Impossible = -4611686018427387904.0;
	Good->SetExtendedBounds(Sized(FVector(Impossible), FVector(Impossible), Impossible));
	TestEqual(TEXT("an impossible one without the option"), FMantleDrawDistance::ReadComponent(ComponentOf(Good)).SphereRadius, Want.SphereRadius, 0.1);

	Good->MarkAsGarbage();
	Wall->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshBoundsGoodSizeTest,
	"Mantle.Editor.MeshBounds.ARightSizeIsKeptAsSaved",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshBoundsGoodSizeTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshBoundsTestPrivate;
	const FVector Extent(200, 10, 150);

	// Right as built, with the option: to the last bit.
	UStaticMesh* Fast = MakeBox(FVector3f(400, 20, 300), /*bFastBuild*/ true);
	const FBoxSphereBounds Built = Fast->GetBounds();
	TestEqual(TEXT("built right"), Built.BoxExtent, Extent, 0.01);
	TestTrue(TEXT("a right size is kept to the last bit"), FMantleDrawDistance::ReadComponent(ComponentOf(Fast)).SphereRadius == Built.SphereRadius);

	// Inside the margin (1 cm, or 1% of the longest side: 4 cm here) it is still the saved one, not the points'.
	const FBoxSphereBounds Near = Sized(Extent, Extent + FVector(3.0), (Extent + FVector(3.0)).Size());
	Fast->SetExtendedBounds(Near);
	TestTrue(TEXT("3 cm off is kept"), FMantleDrawDistance::ReadComponent(ComponentOf(Fast)).SphereRadius == Near.SphereRadius);

	// Past it, the points'.
	Fast->SetExtendedBounds(Sized(Extent, Extent + FVector(10.0), (Extent + FVector(10.0)).Size()));
	TestEqual(TEXT("10 cm off is not"), FMantleDrawDistance::ReadComponent(ComponentOf(Fast)).SphereRadius, Extent.Size(), 0.1);

	// Without the option any size a mesh can have is the creator's business (a reduced LOD 0, a Nanite fallback): never touched.
	UStaticMesh* Plain = MakeBox(FVector3f(400, 20, 300), /*bFastBuild*/ false);
	const FBoxSphereBounds Bigger = Sized(Extent, FVector(900.0), FVector(900.0).Size());
	Plain->SetExtendedBounds(Bigger);
	TestTrue(TEXT("a bigger size without the option is kept"), FMantleDrawDistance::ReadComponent(ComponentOf(Plain)).SphereRadius == Bigger.SphereRadius);

	// Made bigger on purpose (Positive and Negative Bounds Extension): kept when it is right, and still added when the size is not.
	Fast->SetPositiveBoundsExtension(FVector(0, 0, 500));
	Fast->SetNegativeBoundsExtension(FVector(100, 0, 0));
	const FVector Extended(250, 10, 400);
	const FBoxSphereBounds WithExtension = Sized(FVector(150, 10, 400), Extended, Extended.Size());
	Fast->SetExtendedBounds(WithExtension);
	TestTrue(TEXT("a right extended size is kept"), FMantleDrawDistance::ReadComponent(ComponentOf(Fast)).SphereRadius == WithExtension.SphereRadius);
	for (const FWrongSize& Wrong : WrongSizes())
	{
		Fast->SetExtendedBounds(Wrong.Bounds);
		TestEqual(FString::Printf(TEXT("%s: worked out with the extension"), Wrong.Name),
			FMantleDrawDistance::ReadComponent(ComponentOf(Fast)).SphereRadius, WithExtension.SphereRadius, 0.1);
	}

	// A point no triangle uses is not part of the size: the right one is kept, and a wrong one is worked out without it.
	UStaticMesh* Loose = MakeBox(FVector3f(400, 20, 300), /*bFastBuild*/ true, /*bLoosePoint*/ true);
	TestEqual(TEXT("the fast build keeps the loose point"), Loose->GetRenderData()->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices(), 37u);
	const FBoxSphereBounds Drawn = Sized(Extent, Extent, Extent.Size());
	Loose->SetExtendedBounds(Drawn);
	TestTrue(TEXT("a right size is kept beside a loose point"), FMantleDrawDistance::ReadComponent(ComponentOf(Loose)).SphereRadius == Drawn.SphereRadius);
	for (const FWrongSize& Wrong : WrongSizes())
	{
		Loose->SetExtendedBounds(Wrong.Bounds);
		TestEqual(FString::Printf(TEXT("%s: worked out without the loose point"), Wrong.Name),
			FMantleDrawDistance::ReadComponent(ComponentOf(Loose)).SphereRadius, Drawn.SphereRadius, 0.1);
	}
	Loose->MarkAsGarbage();

	// Small clutter stays small clutter: the 60 m band is not lost by looking at the points.
	UStaticMesh* Can = MakeBox(FVector3f(8, 8, 12), /*bFastBuild*/ true);
	TestEqual(TEXT("a can has the small band"), PublishedDrawDistance(FMantleDrawDistance::ReadComponent(ComponentOf(Can))), FMantleDrawDistance::Bands()[0].Draw);
	Can->SetExtendedBounds(Sized(FVector::ZeroVector, FVector(3.0e9), 5.2e9));
	TestEqual(TEXT("and with a huge saved size too"), PublishedDrawDistance(FMantleDrawDistance::ReadComponent(ComponentOf(Can))), FMantleDrawDistance::Bands()[0].Draw);

	Fast->MarkAsGarbage();
	Plain->MarkAsGarbage();
	Can->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshBoundsMapTest,
	"Mantle.Editor.MeshBounds.AWrongSizeDoesNotStretchTheMap",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshBoundsMapTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshBoundsTestPrivate;
	FTestWorld Level;
	UStaticMesh* Floor = MakeBox(FVector3f(4000, 4000, 20), /*bFastBuild*/ false);
	UStaticMesh* Wall = MakeBox(FVector3f(400, 20, 300), /*bFastBuild*/ true);
	Level.Spawn(Floor, TEXT("Floor"), FVector::ZeroVector);
	AStaticMeshActor* One = Level.Spawn(Wall, TEXT("Wall"), FVector(3900, 0, 20));
	// With a mesh of its own: a mesh actor without one is not published, and what hangs on it with it.
	AStaticMeshActor* Many = Level.Spawn(Floor, TEXT("Walls"), FVector(0, 0, 20));
	if (!TestNotNull(TEXT("the wall"), One) || !TestNotNull(TEXT("the walls"), Many))
	{
		return false;
	}
	UInstancedStaticMeshComponent* Instances = NewObject<UInstancedStaticMeshComponent>(Many);
	Instances->SetStaticMesh(Wall);
	Instances->SetCollisionProfileName(TEXT("BlockAll"));
	Instances->AttachToComponent(Many->GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform);
	Instances->RegisterComponentWithWorld(Level.World);
	Instances->AddInstance(FTransform(FVector(0, 0, 0)));
	Instances->AddInstance(FTransform(FVector(0, 5000, 0)));
	Instances->UpdateBounds();

	const FBox Want = FMantleMinimap::Area(Level.World);
	TestEqual(TEXT("the area reaches the wall"), Want.Max.X, 4300.0, 1.0);
	TestEqual(TEXT("and the far instance"), Want.Max.Y, 5020.0, 1.0);

	// 1 km of nothing: under the size the map already leaves out (5 km), so it used to stretch the map.
	for (const FBoxSphereBounds& Bad : { Sized(FVector::ZeroVector, FVector(100000.0), 173205.0), Sized(FVector::ZeroVector, FVector::ZeroVector, 0.0) })
	{
		Wall->SetExtendedBounds(Bad);
		One->GetStaticMeshComponent()->UpdateBounds();
		Instances->UpdateBounds();
		const FBox Got = FMantleMinimap::Area(Level.World);
		TestEqual(FString::Printf(TEXT("extent %g: the area starts where it did"), Bad.BoxExtent.X), Got.Min, Want.Min, 1.0);
		TestEqual(FString::Printf(TEXT("extent %g: and ends where it did"), Bad.BoxExtent.X), Got.Max, Want.Max, 1.0);
	}

	Floor->MarkAsGarbage();
	Wall->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshBoundsCheckTest,
	"Mantle.Editor.MeshBounds.CheckNamesTheMeshOnce",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshBoundsCheckTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshBoundsTestPrivate;
	FTestWorld Level;
	UStaticMesh* Wall = MakeBox(FVector3f(400, 20, 300), /*bFastBuild*/ true);
	Level.Spawn(Wall, TEXT("Wall A"), FVector::ZeroVector);
	Level.Spawn(Wall, TEXT("Wall B"), FVector(1000, 0, 0));
	TestEqual(TEXT("a right size says nothing, option or not"), WrongSizeWarnings(FMantlePlaceValidator::Validate(Level.World), Wall), 0);

	const auto OtherErrors = [](const FMantleValidationResult& Result)
	{
		int32 Count = 0;
		for (const FMantleValidationIssue& Issue : Result.Issues)
		{
			Count += Issue.Severity == EMantleIssueSeverity::Error ? 1 : 0;
		}
		return Count;
	};
	const int32 ErrorsBefore = OtherErrors(FMantlePlaceValidator::Validate(Level.World));
	for (const FWrongSize& Wrong : WrongSizes())
	{
		Wall->SetExtendedBounds(Wrong.Bounds);
		const FMantleValidationResult Result = FMantlePlaceValidator::Validate(Level.World);
		TestEqual(FString::Printf(TEXT("%s: named once for its two actors"), Wrong.Name), WrongSizeWarnings(Result, Wall), 1);
		TestEqual(FString::Printf(TEXT("%s: a warning, never a refusal"), Wrong.Name), OtherErrors(Result), ErrorsBefore);
	}
	Wall->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
