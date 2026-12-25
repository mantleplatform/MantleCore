// Copyright Joshua Eger. All Rights Reserved.
#include "Async/TaskGraphInterfaces.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "MantleMergedInstancesComponent.h"
#include "MantleMeshCollisionSource.h"
#include "MantleRuntimeStaticMeshBuilder.h"
#include "MantleStaticMeshReader.h"
#include "MantleTestMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// ---- A mesh made solid after it was built (UMantleMeshCollisionSource) must collide exactly as one built solid ----

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleCollisionPartTestPrivate
{
	/**
	 * The mesh's triangles in two sections whose file order is not their slot order (slot 1, "B", first), with a triangle that names a vertex twice in each, so both the
	 * engine's reader and PrepareCollision have something to drop.
	 */
	FMantleStaticMeshData TwoSections(const TArray<FVector3f>& Positions, const TArray<uint32>& Indices)
	{
		const int32 FirstHalf = (Indices.Num() / 6) * 3;
		TArray<uint32> All = { 0, 0, 1 };
		All.Append(Indices.GetData(), FirstHalf);
		const int32 Split = All.Num();
		All.Append({ 1, 2, 2 });
		All.Append(Indices.GetData() + FirstHalf, Indices.Num() - FirstHalf);

		FMantleStaticMeshData Mesh = MantleTestMesh::MakeMesh(Positions, All);
		FMantleSkinnedMeshSection B;
		B.MaterialIndex = 1;
		B.MaterialName = TEXT("B");
		B.FirstIndex = 0;
		B.IndexCount = Split;
		FMantleSkinnedMeshSection A;
		A.MaterialIndex = 0;
		A.MaterialName = TEXT("A");
		A.FirstIndex = Split;
		A.IndexCount = All.Num() - Split;
		Mesh.Sections = { B, A };
		return Mesh;
	}

	/** Cells of a grid as separate quads, their corners from Corner(column, row). Cells Skip says are left out. */
	void AddGrid(const int32 Columns, const int32 Rows, TFunctionRef<FVector3f(int32, int32)> Corner, TFunctionRef<bool(int32, int32)> Skip,
		TArray<FVector3f>& Positions, TArray<uint32>& Indices)
	{
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			for (int32 Column = 0; Column < Columns; ++Column)
			{
				if (Skip(Column, Row))
				{
					continue;
				}
				const uint32 First = static_cast<uint32>(Positions.Num());
				Positions.Append({ Corner(Column, Row), Corner(Column + 1, Row), Corner(Column, Row + 1), Corner(Column + 1, Row + 1) });
				// Named from the last vertex back for the second triangle, so first use differs from vertex order.
				Indices.Append({ First, First + 2, First + 1, First + 3, First + 1, First + 2 });
			}
		}
	}

	FMantleStaticMeshData Box()
	{
		const FMantleStaticMeshData Plain = MantleTestMesh::MakeBox(50.0f);
		return TwoSections(Plain.Positions, Plain.Indices);
	}

	/** A wall across x = 0, six cells by four, with two openings. */
	FMantleStaticMeshData Wall()
	{
		TArray<FVector3f> Positions;
		TArray<uint32> Indices;
		AddGrid(6, 4,
			[](const int32 Column, const int32 Row) { return FVector3f(0.0f, -75.0f + 25.0f * Column, -50.0f + 25.0f * Row); },
			[](const int32 Column, const int32 Row) { return (Column == 1 && Row < 2) || (Column == 4 && Row == 2); },
			Positions, Indices);
		return TwoSections(Positions, Indices);
	}

	/** A slope from z = -50 at x = -50 up to z = 50 at x = 50. */
	FMantleStaticMeshData Ramp()
	{
		TArray<FVector3f> Positions;
		TArray<uint32> Indices;
		AddGrid(4, 4,
			[](const int32 Column, const int32 Row) { return FVector3f(-50.0f + 25.0f * Column, -50.0f + 25.0f * Row, -50.0f + 25.0f * Column); },
			[](int32, int32) { return false; },
			Positions, Indices);
		return TwoSections(Positions, Indices);
	}

	/** The box with one of each of the creator's shapes. */
	FMantleStaticMeshData Shapes(const bool bSimpleAsComplex)
	{
		FMantleStaticMeshData Mesh = Box();
		FMantleStaticMeshCollision& Collision = Mesh.Collision;
		Collision.bSimpleAsComplex = bSimpleAsComplex;
		FMantleStaticMeshBox& ShapeBox = Collision.Boxes.AddDefaulted_GetRef();
		ShapeBox.Center = FVector3f(0.0f, -30.0f, 0.0f);
		ShapeBox.Size = FVector3f(30.0f, 20.0f, 60.0f);
		ShapeBox.Rotation = FQuat4f(FVector3f::UpVector, 0.3f);
		FMantleStaticMeshSphere& Sphere = Collision.Spheres.AddDefaulted_GetRef();
		Sphere.Center = FVector3f(0.0f, 25.0f, 20.0f);
		Sphere.Radius = 18.0f;
		FMantleStaticMeshCapsule& Capsule = Collision.Capsules.AddDefaulted_GetRef();
		Capsule.Center = FVector3f(0.0f, 25.0f, -30.0f);
		Capsule.Radius = 10.0f;
		Capsule.Length = 20.0f;
		FMantleStaticMeshHull& Hull = Collision.Hulls.AddDefaulted_GetRef();
		Hull.Vertices = { FVector3f(-20.0f, -5.0f, 30.0f), FVector3f(20.0f, -5.0f, 30.0f), FVector3f(0.0f, 15.0f, 30.0f), FVector3f(0.0f, 0.0f, 55.0f) };
		return Mesh;
	}

	struct FShape
	{
		const TCHAR* Name;
		FMantleStaticMeshData Mesh;
	};

	TArray<FShape> AllShapes()
	{
		return { { TEXT("box"), Box() }, { TEXT("wall with openings"), Wall() }, { TEXT("ramp"), Ramp() },
			{ TEXT("authored shapes"), Shapes(false) }, { TEXT("shapes as complex"), Shapes(true) } };
	}

	/** Built as the place loader builds it: solid (bSolid) or for its picture alone, nothing cooked in the build. */
	UStaticMesh* BuildMesh(const FMantleStaticMeshData& Data, const bool bSolid, FString& OutError)
	{
		FMantleStaticMeshBuildParams Params;
		Params.bComplexCollision = bSolid;
		Params.bCookCollisionNow = false;
		return FMantleRuntimeStaticMeshBuilder::Build(Data, Params, &OutError);
	}

	/** Runs the body's async cook as the loader does and pumps the game thread until it reports; false when it never did. OutFinishSeconds: the pump it reported in. */
	bool Cook(UBodySetup& Body, double* OutStartSeconds = nullptr, double* OutFinishSeconds = nullptr)
	{
		const TSharedRef<bool> Done = MakeShared<bool>(false);
		double Start = FPlatformTime::Seconds();
		Body.CreatePhysicsMeshesAsync(FOnAsyncPhysicsCookFinished::CreateLambda([Done](bool) { *Done = true; }));
		if (OutStartSeconds)
		{
			*OutStartSeconds = FPlatformTime::Seconds() - Start;
		}
		const double Deadline = FPlatformTime::Seconds() + 60.0;
		while (!*Done && FPlatformTime::Seconds() < Deadline)
		{
			Start = FPlatformTime::Seconds();
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			if (*Done && OutFinishSeconds)
			{
				*OutFinishSeconds = FPlatformTime::Seconds() - Start;
			}
			FPlatformProcess::Sleep(0.001f);
		}
		return *Done;
	}

	/** A picture mesh made solid as the loader will: prepared from the data alone, cooked, attached. Null when any step failed. */
	UStaticMesh* BuildLateSolid(const FMantleStaticMeshData& Data, FString& OutError)
	{
		UStaticMesh* Mesh = BuildMesh(Data, false, OutError);
		FMantlePreparedCollision Prepared;
		if (!Mesh || !FMantleRuntimeStaticMeshBuilder::PrepareCollision(Data, Prepared, &OutError))
		{
			return nullptr;
		}
		const TStrongObjectPtr<UStaticMesh> Held(Mesh);
		const TStrongObjectPtr<UMantleMeshCollisionSource> Source(FMantleRuntimeStaticMeshBuilder::MakeCollisionBody(MoveTemp(Prepared)));
		if (!Cook(*Source->Body))
		{
			OutError = TEXT("the cook never reported");
			return nullptr;
		}
		FMantleRuntimeStaticMeshBuilder::AttachCollisionBody(*Mesh, *Source.Get());
		return Mesh;
	}

	struct FPartWorld
	{
		UWorld* World = nullptr;
		AActor* Actor = nullptr;

		FPartWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, FName(*FString::Printf(TEXT("MantleCollisionPartTestWorld_%s"), *FGuid::NewGuid().ToString())));
			Actor = World ? World->SpawnActor<AActor>() : nullptr;
		}

		~FPartWorld()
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

	enum class EPiece
	{
		Scaled,
		Mirrored,
		Instanced,
		Merged
	};

	const TCHAR* PieceName(const EPiece Piece)
	{
		switch (Piece)
		{
		case EPiece::Scaled: return TEXT("scaled");
		case EPiece::Mirrored: return TEXT("mirrored");
		case EPiece::Instanced: return TEXT("instanced");
		default: return TEXT("merged");
		}
	}

	UStaticMeshComponent* AddPiece(FPartWorld& Fixture, const EPiece Piece, UStaticMesh& Mesh, const TArray<UMaterialInterface*>& Materials)
	{
		UStaticMeshComponent* Component = nullptr;
		if (Piece == EPiece::Instanced)
		{
			Component = NewObject<UInstancedStaticMeshComponent>(Fixture.Actor);
		}
		else if (Piece == EPiece::Merged)
		{
			Component = NewObject<UMantleMergedInstancesComponent>(Fixture.Actor);
		}
		else
		{
			Component = NewObject<UStaticMeshComponent>(Fixture.Actor);
		}
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetStaticMesh(&Mesh);
		for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
		{
			Component->SetMaterial(Slot, Materials[Slot]);
		}
		Component->SetCollisionProfileName(TEXT("BlockAll"));
		Component->RegisterComponent();
		const TArray<FTransform> Two = { FTransform::Identity, FTransform(FQuat(FVector::UpVector, 0.5), FVector(0.0, 220.0, 0.0), FVector(1.0, -1.0, 1.0)) };
		if (UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Component))
		{
			Instanced->AddInstances(Two, false);
		}
		else if (UMantleMergedInstancesComponent* Merged = Cast<UMantleMergedInstancesComponent>(Component))
		{
			Merged->SetInstances(Two);
		}
		else
		{
			Component->SetWorldScale3D(Piece == EPiece::Mirrored ? FVector(-1.0, 1.0, 1.0) : FVector(1.5, 0.7, 2.0));
			Component->RecreatePhysicsState();
		}
		return Component;
	}

	struct FRayAnswer
	{
		bool bHit = false;
		double Distance = 0.0;
		FVector Normal = FVector::ZeroVector;
		int32 Face = INDEX_NONE;
		int32 Item = INDEX_NONE;
		const UMaterialInterface* Material = nullptr;
	};

	/** Rays along each axis, both ways, over a grid that covers a piece and a second instance, and a few slanted ones. */
	TArray<FRayAnswer> Trace(FPartWorld& Fixture, const UStaticMeshComponent& Component, const bool bComplex)
	{
		TArray<TPair<FVector, FVector>> Rays;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			// The long side of the grid runs along Y, where the second instance stands (X for the rays along Y).
			const int32 Wide = Axis == 1 ? 0 : 1;
			const int32 Narrow = 3 - Axis - Wide;
			for (double U = -118.0; U <= 302.0; U += 14.0)
			{
				for (double V = -118.0; V <= 122.0; V += 16.0)
				{
					FVector From = FVector::ZeroVector;
					From[Wide] = U;
					From[Narrow] = V;
					FVector To = From;
					From[Axis] = -600.0;
					To[Axis] = 600.0;
					Rays.Emplace(From, To);
					Rays.Emplace(To, From);
				}
			}
		}
		for (double Offset = -40.0; Offset <= 40.0; Offset += 9.0)
		{
			Rays.Emplace(FVector(-400.0, -300.0 + Offset, -250.0), FVector(400.0, 300.0 + Offset, 250.0));
		}
		FCollisionQueryParams Query(SCENE_QUERY_STAT(MantleCollisionPartTest), bComplex);
		Query.bReturnFaceIndex = true;
		TArray<FRayAnswer> Answers;
		for (const TPair<FVector, FVector>& Ray : Rays)
		{
			FHitResult Hit;
			FRayAnswer& Answer = Answers.AddDefaulted_GetRef();
			Answer.bHit = Fixture.World->LineTraceSingleByChannel(Hit, Ray.Key, Ray.Value, ECC_Visibility, Query);
			if (Answer.bHit)
			{
				Answer.Distance = Hit.Distance;
				Answer.Normal = Hit.ImpactNormal;
				Answer.Face = Hit.FaceIndex;
				Answer.Item = Hit.Item;
				int32 Section = 0;
				Answer.Material = Component.GetMaterialFromCollisionFaceIndex(Hit.FaceIndex, Section);
			}
		}
		return Answers;
	}

	/** About the biggest model of a city place: 113,000 triangles, 227,000 vertices, 12 sections and 24 boxes, as separate quads of bumpy ground. */
	FMantleStaticMeshData WorstCase()
	{
		constexpr int32 Quads = 56500;
		constexpr int32 Side = 238;
		TArray<FVector3f> Positions;
		TArray<uint32> Indices;
		const auto Corner = [](const int32 Column, const int32 Row)
		{
			return FVector3f(Column * 20.0f, Row * 20.0f, 40.0f * FMath::Sin(Column * 0.37f) * FMath::Cos(Row * 0.23f));
		};
		for (int32 Quad = 0; Quad < Quads; ++Quad)
		{
			const int32 Column = Quad % Side;
			const int32 Row = Quad / Side;
			const uint32 First = static_cast<uint32>(Positions.Num());
			Positions.Append({ Corner(Column, Row), Corner(Column + 1, Row), Corner(Column, Row + 1), Corner(Column + 1, Row + 1) });
			Indices.Append({ First, First + 2, First + 1 });
			if (Quad < 500)
			{
				// Corners of its own for the second triangle: brings the vertices to 227,000.
				const uint32 Own = static_cast<uint32>(Positions.Num());
				Positions.Append({ Corner(Column + 1, Row), Corner(Column, Row + 1) });
				Indices.Append({ First + 3, Own, Own + 1 });
			}
			else
			{
				Indices.Append({ First + 3, First + 1, First + 2 });
			}
		}
		FMantleStaticMeshData Mesh = MantleTestMesh::MakeMesh(Positions, Indices);
		Mesh.Sections.Reset();
		const int32 PerSection = (Indices.Num() / 3 / 12) * 3;
		for (int32 Slot = 0; Slot < 12; ++Slot)
		{
			FMantleSkinnedMeshSection& Section = Mesh.Sections.AddDefaulted_GetRef();
			Section.MaterialIndex = Slot;
			Section.MaterialName = *FString::Printf(TEXT("Part%d"), Slot);
			Section.FirstIndex = Slot * PerSection;
			Section.IndexCount = Slot == 11 ? Indices.Num() - Section.FirstIndex : PerSection;
		}
		for (int32 Index = 0; Index < 24; ++Index)
		{
			FMantleStaticMeshBox& Shape = Mesh.Collision.Boxes.AddDefaulted_GetRef();
			Shape.Center = FVector3f((Index % 6) * 700.0f + 300.0f, (Index / 6) * 1000.0f + 300.0f, 100.0f);
			Shape.Size = FVector3f(400.0f, 400.0f, 200.0f);
		}
		return Mesh;
	}

	/** Prints, and asserts nothing about, what the worst model costs: today's second build against making, cooking and attaching a body. */
	void PrintCosts(FAutomationTestBase& Test)
	{
		const FMantleStaticMeshData Data = WorstCase();
		FString Error;
		const auto Ms = [](const double Seconds) { return Seconds * 1000.0; };

		double CookStart = 0.0;
		double CookFinish = 0.0;
		// As the loader builds it: the mesh descriptions on a worker (not timed), the rest on the game thread.
		FMantlePreparedStaticMesh Descriptions;
		FMantleRuntimeStaticMeshBuilder::Prepare(Data, true, Descriptions, &Error);
		FMantleStaticMeshBuildParams Params;
		Params.bComplexCollision = true;
		Params.bCookCollisionNow = false;
		double Start = FPlatformTime::Seconds();
		const TStrongObjectPtr<UStaticMesh> Solid(FMantleRuntimeStaticMeshBuilder::BuildPrepared(Data, MoveTemp(Descriptions), Params, &Error));
		const double FullBuild = FPlatformTime::Seconds() - Start;
		if (!Solid || !Cook(*Solid->GetBodySetup(), &CookStart, &CookFinish))
		{
			Test.AddInfo(FString::Printf(TEXT("MANTLE_COLLISION_PART_COST the full build failed: %s"), *Error));
			return;
		}
		Test.AddInfo(FString::Printf(TEXT("MANTLE_COLLISION_PART_COST today's second build, game thread: build %.2f ms (without the mesh descriptions), cook start %.2f ms, cook finish %.2f ms"),
			Ms(FullBuild), Ms(CookStart), Ms(CookFinish)));

		const TStrongObjectPtr<UStaticMesh> Picture(BuildMesh(Data, false, Error));
		FMantlePreparedCollision Prepared;
		Start = FPlatformTime::Seconds();
		const bool bPrepared = FMantleRuntimeStaticMeshBuilder::PrepareCollision(Data, Prepared, &Error);
		const double Prepare = FPlatformTime::Seconds() - Start;
		if (!Picture || !bPrepared)
		{
			Test.AddInfo(FString::Printf(TEXT("MANTLE_COLLISION_PART_COST the collision part failed: %s"), *Error));
			return;
		}
		const int64 Bytes = Prepared.GetAllocatedBytes();
		Start = FPlatformTime::Seconds();
		const TStrongObjectPtr<UMantleMeshCollisionSource> Source(FMantleRuntimeStaticMeshBuilder::MakeCollisionBody(MoveTemp(Prepared)));
		const double Make = FPlatformTime::Seconds() - Start;
		if (!Cook(*Source->Body, &CookStart, &CookFinish))
		{
			Test.AddInfo(TEXT("MANTLE_COLLISION_PART_COST the collision part's cook never reported"));
			return;
		}
		Start = FPlatformTime::Seconds();
		FMantleRuntimeStaticMeshBuilder::AttachCollisionBody(*Picture.Get(), *Source.Get());
		const double Attach = FPlatformTime::Seconds() - Start;
		Test.AddInfo(FString::Printf(TEXT("MANTLE_COLLISION_PART_COST the collision part, game thread: make body %.2f ms, cook start %.2f ms, cook finish %.2f ms, attach %.2f ms; on a worker: prepare %.2f ms (%lld bytes)"),
			Ms(Make), Ms(CookStart), Ms(CookFinish), Ms(Attach), Ms(Prepare), Bytes));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCollisionPartSameTrianglesTest,
	"Mantle.Runtime.Mesh.CollisionPart.SameTriangles",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCollisionPartSameTrianglesTest::RunTest(const FString& Parameters)
{
	using namespace MantleCollisionPartTestPrivate;

	for (const FShape& Shape : AllShapes())
	{
		const FString What = Shape.Name;
		FString Error;
		const TStrongObjectPtr<UStaticMesh> Solid(BuildMesh(Shape.Mesh, true, Error));
		FMantlePreparedCollision Prepared;
		if (!TestNotNull(*(What + TEXT(": the solid mesh builds")), Solid.Get())
			|| !TestTrue(*(What + TEXT(": the collision is prepared")), FMantleRuntimeStaticMeshBuilder::PrepareCollision(Shape.Mesh, Prepared, &Error)))
		{
			AddError(Error);
			return false;
		}
		const TStrongObjectPtr<UMantleMeshCollisionSource> Source(FMantleRuntimeStaticMeshBuilder::MakeCollisionBody(MoveTemp(Prepared)));
		TestEqual(*(What + TEXT(": the trace flag")), static_cast<int32>(Source->Body->CollisionTraceFlag), static_cast<int32>(Solid->GetBodySetup()->CollisionTraceFlag));
		if (Shape.Mesh.Collision.bSimpleAsComplex)
		{
			// The engine asks a mesh for no triangles then (the trace flag), so there are none to compare.
			TestFalse(*(What + TEXT(": no triangles")), Source->ContainsPhysicsTriMeshData(false));
			continue;
		}
		FTriMeshCollisionData Today;
		FTriMeshCollisionData Late;
		if (!TestTrue(*(What + TEXT(": the solid mesh has triangles")), Solid->GetPhysicsTriMeshData(&Today, false))
			|| !TestTrue(*(What + TEXT(": the source has triangles")), Source->GetPhysicsTriMeshData(&Late, false)))
		{
			return false;
		}
		TestTrue(*(What + TEXT(": the same vertices")), Late.Vertices == Today.Vertices);
		bool bSameIndices = Late.Indices.Num() == Today.Indices.Num();
		for (int32 Index = 0; bSameIndices && Index < Late.Indices.Num(); ++Index)
		{
			bSameIndices = Late.Indices[Index].v0 == Today.Indices[Index].v0 && Late.Indices[Index].v1 == Today.Indices[Index].v1 && Late.Indices[Index].v2 == Today.Indices[Index].v2;
		}
		TestTrue(*(What + TEXT(": the same indices")), bSameIndices);
		TestTrue(*(What + TEXT(": the same materials")), Late.MaterialIndices == Today.MaterialIndices);
		TestTrue(*(What + TEXT(": the same UVs")), Late.UVs == Today.UVs);
		TestEqual(*(What + TEXT(": bFlipNormals")), static_cast<bool>(Late.bFlipNormals), static_cast<bool>(Today.bFlipNormals));
		TestEqual(*(What + TEXT(": bDeformableMesh")), static_cast<bool>(Late.bDeformableMesh), static_cast<bool>(Today.bDeformableMesh));
		TestEqual(*(What + TEXT(": bFastCook")), static_cast<bool>(Late.bFastCook), static_cast<bool>(Today.bFastCook));
		TestEqual(*(What + TEXT(": bDisableActiveEdgePrecompute")), static_cast<bool>(Late.bDisableActiveEdgePrecompute), static_cast<bool>(Today.bDisableActiveEdgePrecompute));
		TestFalse(*(What + TEXT(": handed over once")), Source->ContainsPhysicsTriMeshData(false));
	}

	PrintCosts(*this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCollisionPartSameHitsTest,
	"Mantle.Runtime.Mesh.CollisionPart.SameHits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCollisionPartSameHitsTest::RunTest(const FString& Parameters)
{
	using namespace MantleCollisionPartTestPrivate;

	const TStrongObjectPtr<UMaterialInstanceDynamic> First(UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), GetTransientPackage()));
	const TStrongObjectPtr<UMaterialInstanceDynamic> Second(UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), GetTransientPackage()));
	const TArray<UMaterialInterface*> Materials = { First.Get(), Second.Get() };

	for (const FShape& Shape : AllShapes())
	{
		FString Error;
		const TStrongObjectPtr<UStaticMesh> Today(BuildMesh(Shape.Mesh, true, Error));
		if (!TestNotNull(TEXT("the solid mesh builds"), Today.Get()) || !TestTrue(TEXT("and cooks"), Cook(*Today->GetBodySetup())))
		{
			AddError(Error);
			return false;
		}
		const TStrongObjectPtr<UStaticMesh> Late(BuildLateSolid(Shape.Mesh, Error));
		if (!TestNotNull(TEXT("the late solid mesh is made"), Late.Get()))
		{
			AddError(Error);
			return false;
		}
		int32 FaceMaterials = 0;
		for (const EPiece Piece : { EPiece::Scaled, EPiece::Mirrored, EPiece::Instanced, EPiece::Merged })
		{
			FPartWorld Fixture;
			if (!TestNotNull(TEXT("a world with an actor"), Fixture.Actor))
			{
				return false;
			}
			for (const bool bComplex : { false, true })
			{
				const FString What = FString::Printf(TEXT("%s, %s, %s"), Shape.Name, PieceName(Piece), bComplex ? TEXT("complex") : TEXT("simple"));
				UStaticMeshComponent* Component = AddPiece(Fixture, Piece, *Today.Get(), Materials);
				const TArray<FRayAnswer> Expected = Trace(Fixture, *Component, bComplex);
				Component->DestroyComponent();
				Component = AddPiece(Fixture, Piece, *Late.Get(), Materials);
				const TArray<FRayAnswer> Actual = Trace(Fixture, *Component, bComplex);
				Component->DestroyComponent();

				int32 Hits = 0;
				int32 Different = 0;
				for (int32 Ray = 0; Ray < Expected.Num(); ++Ray)
				{
					const FRayAnswer& E = Expected[Ray];
					const FRayAnswer& A = Actual[Ray];
					Hits += E.bHit ? 1 : 0;
					FaceMaterials += E.Material ? 1 : 0;
					if (E.bHit != A.bHit || !FMath::IsNearlyEqual(E.Distance, A.Distance, 0.01) || !E.Normal.Equals(A.Normal, 0.001)
						|| E.Face != A.Face || E.Item != A.Item || E.Material != A.Material)
					{
						++Different;
					}
				}
				TestTrue(*(What + TEXT(": rays hit the solid mesh")), Hits > 0);
				TestEqual(*(What + TEXT(": rays that answer differently")), Different, 0);
			}
		}
		// Nothing to compare is not a difference, but it is worth knowing.
		AddInfo(FString::Printf(TEXT("%s: %d hits on the solid mesh named a face's material"), Shape.Name, FaceMaterials));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCollisionPartSameErrorsTest,
	"Mantle.Runtime.Mesh.CollisionPart.SameErrors",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCollisionPartSameErrorsTest::RunTest(const FString& Parameters)
{
	using namespace MantleCollisionPartTestPrivate;

	AddExpectedError(TEXT("MANTLE_STATICMESH FAIL"), EAutomationExpectedErrorFlags::Contains, 0);
	TArray<TPair<const TCHAR*, FMantleStaticMeshData>> Bad;
	Bad.Emplace(TEXT("an empty mesh"), FMantleStaticMeshData());
	Bad.Emplace_GetRef(TEXT("a missing normal"), Box()).Value.Normals.Pop();
	Bad.Emplace_GetRef(TEXT("a position that is not finite"), Box()).Value.Positions[3].X = NAN;
	Bad.Emplace_GetRef(TEXT("an index out of range"), Box()).Value.Indices[4] = 900;
	Bad.Emplace_GetRef(TEXT("a section with no name"), Box()).Value.Sections[0].MaterialName = NAME_None;
	Bad.Emplace_GetRef(TEXT("one slot twice"), Box()).Value.Sections[0].MaterialIndex = 0;
	Bad.Emplace_GetRef(TEXT("a section past the indices"), Box()).Value.Sections[1].IndexCount += 30;
	Bad.Emplace(TEXT("no triangle of three vertices"), MantleTestMesh::MakeMesh({ FVector3f::ZeroVector, FVector3f(1.0f, 0.0f, 0.0f) }, { 0, 0, 1, 1, 1, 0 }));

	for (const TPair<const TCHAR*, FMantleStaticMeshData>& Case : Bad)
	{
		FString BuildError;
		FString CollisionError;
		FMantlePreparedStaticMesh Prepared;
		FMantlePreparedCollision Collision;
		const FString What = Case.Key;
		TestFalse(*(What + TEXT(": Prepare refuses")), FMantleRuntimeStaticMeshBuilder::Prepare(Case.Value, false, Prepared, &BuildError));
		TestFalse(*(What + TEXT(": PrepareCollision refuses")), FMantleRuntimeStaticMeshBuilder::PrepareCollision(Case.Value, Collision, &CollisionError));
		TestFalse(*(What + TEXT(": with a reason")), CollisionError.IsEmpty());
		TestEqual(*(What + TEXT(": the same reason")), CollisionError, BuildError);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
