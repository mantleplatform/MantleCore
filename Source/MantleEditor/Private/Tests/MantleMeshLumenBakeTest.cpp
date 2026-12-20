// Copyright Joshua Eger. All Rights Reserved.
#include "DistanceFieldAtlas.h"
#include "MantleGlbWriter.h"
#include "MantleMeshLumenBake.h"
#include "MantleMeshLumenData.h"
#include "MeshCardBuild.h"

#include "MeshUtilities.h"
#include "StaticMeshResources.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

#if WITH_DEV_AUTOMATION_TESTS

// #149: a place mesh's Lumen side file, baked by MeshUtilities from the geometry the upload carries. Each section bakes as
// its material draws it: a two-sided card (foliage, a thin sheet) is solid from both sides, a translucent mesh gets none.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleMeshLumenBakeTestPrivate
{
	const FString MeshTag = TEXT("sha256:") + FString::ChrN(64, TEXT('c'));

	/** A flat 200 cm square card in the XY plane, facing +Z: one primitive, two triangles. */
	FMantleGlbMesh MakeCard()
	{
		FMantleGlbMesh Mesh;
		Mesh.Name = TEXT("Card");
		Mesh.Positions = { FVector3f(-100, -100, 0), FVector3f(100, -100, 0), FVector3f(100, 100, 0), FVector3f(-100, 100, 0) };
		Mesh.MaterialNames = { TEXT("Leaf") };
		FMantleGlbPrimitive& Primitive = Mesh.Primitives.AddDefaulted_GetRef();
		Primitive.MaterialIndex = 0;
		Primitive.FirstVertex = 0;
		Primitive.NumVertices = 4;
		Primitive.Indices = { 0, 2, 1, 0, 3, 2 };
		return Mesh;
	}

	/** A closed 100 cm box: 8 corners, 12 triangles facing in (the engine's front is the other way round), one primitive. */
	FMantleGlbMesh MakeBox()
	{
		FMantleGlbMesh Mesh;
		Mesh.Name = TEXT("Box");
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Mesh.Positions.Add(FVector3f((Corner & 1) ? 50.f : -50.f, (Corner & 2) ? 50.f : -50.f, (Corner & 4) ? 50.f : -50.f));
		}
		Mesh.MaterialNames = { TEXT("Wall") };
		FMantleGlbPrimitive& Primitive = Mesh.Primitives.AddDefaulted_GetRef();
		Primitive.NumVertices = 8;
		Primitive.Indices = { 0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5 };
		return Mesh;
	}

	/** A box from Min to Max added to Mesh's one primitive, facing out. */
	void AddBox(FMantleGlbMesh& Mesh, const FVector3f& Min, const FVector3f& Max)
	{
		const FMantleGlbMesh Box = MakeBox();
		const uint32 First = static_cast<uint32>(Mesh.Positions.Num());
		for (const FVector3f& Corner : Box.Positions)
		{
			Mesh.Positions.Add(FVector3f(Corner.X > 0 ? Max.X : Min.X, Corner.Y > 0 ? Max.Y : Min.Y, Corner.Z > 0 ? Max.Z : Min.Z));
		}
		if (Mesh.Primitives.IsEmpty())
		{
			Mesh.MaterialNames = { TEXT("Wall") };
			Mesh.Primitives.AddDefaulted();
		}
		const TArray<uint32>& Inward = Box.Primitives[0].Indices;
		for (int32 Index = 0; Index < Inward.Num(); Index += 3)
		{
			Mesh.Primitives[0].Indices.Append({ First + Inward[Index], First + Inward[Index + 2], First + Inward[Index + 1] });
		}
		Mesh.Primitives[0].NumVertices = Mesh.Positions.Num();
	}

	/** A house 12 by 8 by 6 m with walls 25 cm thick, a doorway, a floor between its stories and a chimney. */
	FMantleGlbMesh MakeHouse()
	{
		FMantleGlbMesh Mesh;
		Mesh.Name = TEXT("House");
		AddBox(Mesh, FVector3f(0, 0, 0), FVector3f(1200, 800, 20));
		AddBox(Mesh, FVector3f(0, 0, 300), FVector3f(1200, 800, 320));
		AddBox(Mesh, FVector3f(0, 0, 580), FVector3f(1200, 800, 600));
		AddBox(Mesh, FVector3f(0, 0, 0), FVector3f(25, 800, 600));
		AddBox(Mesh, FVector3f(1175, 0, 0), FVector3f(1200, 800, 600));
		AddBox(Mesh, FVector3f(0, 775, 0), FVector3f(1200, 800, 600));
		AddBox(Mesh, FVector3f(0, 0, 0), FVector3f(500, 25, 600));
		AddBox(Mesh, FVector3f(650, 0, 0), FVector3f(1200, 25, 600));
		AddBox(Mesh, FVector3f(500, 0, 250), FVector3f(650, 25, 600));
		AddBox(Mesh, FVector3f(900, 600, 600), FVector3f(980, 680, 750));
		return Mesh;
	}

	/** A closed ball of Rings by Rings * 2 quads. */
	FMantleGlbMesh MakeBall(const float Radius, const int32 Rings)
	{
		FMantleGlbMesh Mesh;
		Mesh.Name = TEXT("Ball");
		Mesh.MaterialNames = { TEXT("Wall") };
		FMantleGlbPrimitive& Primitive = Mesh.Primitives.AddDefaulted_GetRef();
		const int32 Around = Rings * 2;
		for (int32 Ring = 0; Ring <= Rings; ++Ring)
		{
			for (int32 Step = 0; Step < Around; ++Step)
			{
				const float Down = UE_PI * Ring / Rings;
				const float Turn = UE_TWO_PI * Step / Around;
				Mesh.Positions.Add(FVector3f(FMath::Sin(Down) * FMath::Cos(Turn), FMath::Sin(Down) * FMath::Sin(Turn), FMath::Cos(Down)) * Radius);
				if (Ring < Rings)
				{
					const uint32 A = Ring * Around + Step;
					const uint32 B = Ring * Around + (Step + 1) % Around;
					Primitive.Indices.Append({ A, B, A + Around, B, B + Around, A + Around });
				}
			}
		}
		Primitive.NumVertices = Mesh.Positions.Num();
		return Mesh;
	}

	/** A mip's stored value at every sample of its grid, a brick that is not stored read as the renderer reads it (past the band, outside). */
	TArray<uint8> Unfold(const FSparseDistanceFieldMip& Mip, const uint8* Bytes)
	{
		const FIntVector Grid = Mip.IndirectionDimensions;
		const int32 Cells = Grid.X * Grid.Y * Grid.Z;
		TArray<uint8> Out;
		Out.Init(255, Cells * 512);
		for (int32 Cell = 0; Cell < Cells; ++Cell)
		{
			const uint32 Brick = reinterpret_cast<const uint32*>(Bytes)[Cell];
			if (Brick != DistanceField::InvalidBrickIndex)
			{
				FMemory::Memcpy(Out.GetData() + Cell * 512, Bytes + Cells * sizeof(uint32) + Brick * 512, 512);
			}
		}
		return Out;
	}

	/** The baked file read back, or null with the bake's reason in OutWhy. */
	TOptional<FMantleMeshLumenData> BakeAndRead(const FMantleGlbMesh& Mesh, const FMantleMeshLumenSection& Section, FString& OutWhy)
	{
		TArray<uint8> File;
		if (!FMantleMeshLumenBake::Bake(Mesh, { Section }, MeshTag, File, OutWhy))
		{
			return {};
		}
		FMantleMeshLumenData Data;
		if (!FMantleMeshLumenFile::Read(File, MeshTag, Data, &OutWhy))
		{
			return {};
		}
		return MoveTemp(Data);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshLumenBakeTwoSidedTest,
	"Mantle.Editor.Lumen.Bake.TwoSidedCard",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshLumenBakeTwoSidedTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshLumenBakeTestPrivate;

	FMantleMeshLumenSection TwoSided;
	TwoSided.BlendMode = BLEND_Masked;
	TwoSided.bTwoSided = true;
	FString Why;
	TOptional<FMantleMeshLumenData> Card = BakeAndRead(MakeCard(), TwoSided, Why);
	if (!TestTrue(TEXT("a two-sided card bakes"), Card.IsSet()))
	{
		AddError(Why);
		return false;
	}
	TestTrue(TEXT("its field is two-sided"), Card->DistanceField->bMostlyTwoSided);
	TestTrue(TEXT("its cards are two-sided"), Card->Cards->MeshCardsBuildData.bMostlyTwoSided);
	TestTrue(TEXT("its field spans the card"), Card->DistanceField->LocalSpaceMeshBounds.GetSize().X >= 200.f);

	// The same card one-sided is a sheet seen from one side only, so whatever it bakes to is not two-sided.
	TOptional<FMantleMeshLumenData> OneSided = BakeAndRead(MakeCard(), FMantleMeshLumenSection(), Why);
	TestTrue(TEXT("one-sided, it is not two-sided"), !OneSided.IsSet() || !OneSided->DistanceField->bMostlyTwoSided);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshLumenBakeSolidTest,
	"Mantle.Editor.Lumen.Bake.SolidAndTranslucent",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshLumenBakeSolidTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshLumenBakeTestPrivate;

	FString Why;
	TOptional<FMantleMeshLumenData> Box = BakeAndRead(MakeBox(), FMantleMeshLumenSection(), Why);
	if (!TestTrue(TEXT("an opaque box bakes"), Box.IsSet()))
	{
		AddError(Why);
		return false;
	}
	TestTrue(TEXT("its field is valid"), Box->DistanceField->IsValid());
	TestFalse(TEXT("its field is one-sided"), Box->DistanceField->bMostlyTwoSided);
	TestTrue(TEXT("it has cards"), Box->Cards->MeshCardsBuildData.CardBuildData.Num() > 0);
	TestTrue(TEXT("its finest mip is streamed, not kept loaded"), Box->StreamedMips.IsValid() && Box->DistanceField->Mips[0].BulkSize > 0);

	FMantleMeshLumenSection Glass;
	Glass.BlendMode = BLEND_Translucent;
	TArray<uint8> File;
	TestFalse(TEXT("a translucent box gets none"), FMantleMeshLumenBake::Bake(MakeBox(), { Glass }, MeshTag, File, Why));
	TestTrue(TEXT("and says why"), Why.Contains(TEXT("translucent")));
	return true;
}

// The client makes the rougher mips of a field from its finest (the file carries only that one). They are the ones the engine builds from the triangles, closely: the same grid and numbers,
// and at each sample near the same distance.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshLumenRougherMipsTest,
	"Mantle.Editor.Lumen.Bake.RougherMipsMatchTheEngine",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshLumenRougherMipsTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshLumenBakeTestPrivate;

	struct FCase
	{
		FMantleGlbMesh Mesh;
		bool bTwoSided = false;

		/** Its faces point into it: the side of it a sample is on means little, and only the distances are compared. */
		bool bInsideOut = false;
	};
	TArray<FCase> Cases;
	Cases.Add({ MakeBox(), false, true });
	Cases.Add({ MakeHouse() });
	Cases.Add({ MakeBall(400.0f, 24) });
	// The same ball and house turned inside out, and a sheet seen from one side: meshes that are not closed solids are common in places.
	for (FMantleGlbMesh Mesh : { MakeHouse(), MakeBall(400.0f, 24) })
	{
		Mesh.Name += TEXT("InsideOut");
		TArray<uint32>& Indices = Mesh.Primitives[0].Indices;
		for (int32 Index = 0; Index < Indices.Num(); Index += 3)
		{
			Swap(Indices[Index], Indices[Index + 1]);
		}
		Cases.Add({ Mesh, false, true });
	}
	{
		FMantleGlbMesh Sheet = MakeCard();
		Sheet.Name = TEXT("Sheet");
		for (FVector3f& Position : Sheet.Positions)
		{
			Position = FVector3f(Position.X * 5.0f, Position.Y * 5.0f, Position.X > 0.0f ? 300.0f : 0.0f);
		}
		Cases.Add({ Sheet });
	}
	FCase& Card = Cases.Add_GetRef({ MakeCard(), true });
	for (FVector3f& Position : Card.Mesh.Positions)
	{
		Position *= 5.0f;
	}
	IMeshUtilities& MeshUtilities = FModuleManager::Get().LoadModuleChecked<IMeshUtilities>(TEXT("MeshUtilities"));
	for (const FCase& Case : Cases)
	{
		// The engine's own field, built as FMantleMeshLumenBake::BakeUsing asks for it.
		FSourceMeshDataForDerivedDataTask Source;
		Source.VertexPositions = Case.Mesh.Positions;
		FStaticMeshSection& Section = Source.Sections.AddDefaulted_GetRef();
		Section.MaterialIndex = 0;
		Section.FirstIndex = 0;
		Section.NumTriangles = Case.Mesh.Primitives[0].Indices.Num() / 3;
		Section.MinVertexIndex = 0;
		Section.MaxVertexIndex = Case.Mesh.Positions.Num() - 1;
		Source.TriangleIndices = Case.Mesh.Primitives[0].Indices;
		TArray<FSignedDistanceFieldBuildSectionData> AllSections;
		FSignedDistanceFieldBuildSectionData& SectionData = AllSections.AddDefaulted_GetRef();
		SectionData.BlendMode = Case.bTwoSided ? BLEND_Masked : BLEND_Opaque;
		SectionData.bTwoSided = Case.bTwoSided;
		SectionData.bAffectDistanceFieldLighting = true;
		FMeshDataForDerivedDataTask MeshData;
		MeshData.SourceMeshData = &Source;
		MeshData.LODModel = nullptr;
		MeshData.SectionData = AllSections;
		MeshData.Bounds = FBoxSphereBounds3f(FBox3f(Case.Mesh.Positions));
		FDistanceFieldVolumeData Engine;
		MeshUtilities.GenerateSignedDistanceFieldVolumeData(Case.Mesh.Name, MeshData, 1.0f, false, Engine);

		FMantleMeshLumenData Made;
		FString Why;
		if (!TestTrue(*FString::Printf(TEXT("%s: its file reads"), *Case.Mesh.Name),
			Engine.IsValid() && FMantleMeshLumenFile::Read(FMantleMeshLumenFile::Write(MeshTag, Engine, FCardRepresentationData()), MeshTag, Made, &Why) && Made.StreamedMips.IsValid()))
		{
			AddError(Why);
			continue;
		}
		const uint8* const Streamed = static_cast<const uint8*>(Engine.StreamableMips.LockReadOnly());
		for (int32 Index = 1; Index < DistanceField::NumMips; ++Index)
		{
			const bool bLast = Index == DistanceField::NumMips - 1;
			const FSparseDistanceFieldMip& Mine = Made.DistanceField->Mips[Index];
			const FSparseDistanceFieldMip& Theirs = Engine.Mips[Index];
			TestEqual(TEXT("the same grid"), Mine.IndirectionDimensions, Theirs.IndirectionDimensions);
			TestTrue(TEXT("the same numbers"), Mine.DistanceFieldToVolumeScaleBias.Equals(Theirs.DistanceFieldToVolumeScaleBias, 1e-4f)
				&& Mine.VolumeToVirtualUVScale.Equals(Theirs.VolumeToVirtualUVScale, 1e-4f) && Mine.VolumeToVirtualUVAdd.Equals(Theirs.VolumeToVirtualUVAdd, 1e-4f));
			if (Mine.IndirectionDimensions != Theirs.IndirectionDimensions)
			{
				continue;
			}
			const TArray<uint8> A = Unfold(Mine, bLast ? Made.DistanceField->AlwaysLoadedMip.GetData() : Made.StreamedMips->GetData() + Mine.BulkOffset);
			const TArray<uint8> B = Unfold(Theirs, bLast ? Engine.AlwaysLoadedMip.GetData() : Streamed + Theirs.BulkOffset);
			double Sum = 0.0;
			int32 DeepSide = 0;
			int32 Count = 0;
			int32 Far = 0;
			int32 WrongSide = 0;
			for (int32 Sample = 0; Sample < A.Num(); ++Sample)
			{
				if (A[Sample] == 255 && B[Sample] == 255)
				{
					continue;
				}
				const float Mine100 = A[Sample] / 127.5f * 100.0f - 100.0f;
				const float Theirs100 = B[Sample] / 127.5f * 100.0f - 100.0f;
				const float Difference = FMath::Abs(FMath::Abs(Mine100) - FMath::Abs(Theirs100));
				Sum += Difference;
				++Count;
				Far += Difference > 15.0f ? 1 : 0;
				// Deep in a solid the engine's inside ends where fewer than a quarter of its rays reach a back face, which depends on the shape; no ray from outside gets there. Near the surface the side has to be right.
				const bool bOther = Mine100 * Theirs100 < 0.0f && FMath::Abs(Mine100 - Theirs100) > 8.0f;
				WrongSide += bOther && FMath::Abs(Theirs100) < 40.0f ? 1 : 0;
				DeepSide += bOther && FMath::Abs(Theirs100) >= 40.0f ? 1 : 0;
			}
			const float Mean = Count > 0 ? static_cast<float>(Sum / Count) : 0.0f;
			const float FarShare = Count > 0 ? 100.0f * Far / Count : 0.0f;
			const float WrongShare = Count > 0 ? 100.0f * WrongSide / Count : 0.0f;
			AddInfo(FString::Printf(TEXT("%s mip %d, %d x %d x %d: %d bricks made, the engine has %d; mean difference %.2f%% of the band, %.2f%% of samples off by over 15%%, %.2f%% on the other side near the surface, %.2f%% deep"),
				*Case.Mesh.Name, Index, Mine.IndirectionDimensions.X, Mine.IndirectionDimensions.Y, Mine.IndirectionDimensions.Z, Mine.NumDistanceFieldBricks, Theirs.NumDistanceFieldBricks, Mean, FarShare, WrongShare, Count > 0 ? 100.0f * DeepSide / Count : 0.0f));
			TestTrue(*FString::Printf(TEXT("%s mip %d: the mean difference is small (%.2f%%)"), *Case.Mesh.Name, Index, Mean), Mean < 1.5f);
			TestTrue(*FString::Printf(TEXT("%s mip %d: few samples are far off (%.2f%%)"), *Case.Mesh.Name, Index, FarShare), FarShare < 1.0f);
			TestTrue(*FString::Printf(TEXT("%s mip %d: few are on the other side (%.2f%%)"), *Case.Mesh.Name, Index, WrongShare), Case.bInsideOut || WrongShare < 1.0f);
		}
		Engine.StreamableMips.Unlock();
	}
	return true;
}

// The bake on worker threads makes what the bake in line makes, byte for byte, with the same reason where there is no file: several
// different meshes (more than there are workers, so the launches have to wait for a free one) baked both ways.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshLumenBakeWorkersTest,
	"Mantle.Editor.Lumen.Bake.WorkersMatchInline",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshLumenBakeWorkersTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshLumenBakeTestPrivate;

	struct FCase
	{
		FString Name;
		FMantleGlbMesh Mesh;
		FMantleMeshLumenSection Section;
	};
	TArray<FCase> Cases;
	const int32 Count = FMantleMeshLumenBake::MaxInFlight() * 2 + 3;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = FString::Printf(TEXT("case %d"), Index);
		switch (Index % 4)
		{
		case 0: // a box of a size of its own
			Case.Mesh = MakeBox();
			for (FVector3f& Position : Case.Mesh.Positions)
			{
				Position *= 1.0f + 0.37f * Index;
			}
			break;
		case 1: // a two-sided card
			Case.Mesh = MakeCard();
			Case.Section.BlendMode = BLEND_Masked;
			Case.Section.bTwoSided = true;
			for (FVector3f& Position : Case.Mesh.Positions)
			{
				Position *= 1.0f + 0.21f * Index;
			}
			break;
		case 2: // translucent: no file, and a reason
			Case.Mesh = MakeBox();
			Case.Section.BlendMode = BLEND_Translucent;
			break;
		default: // no triangles: no file, and another reason
			Case.Mesh.Name = TEXT("Empty");
			break;
		}
	}

	// In line first, then every case started before any is waited for.
	TArray<TArray<uint8>> InlineFiles;
	TArray<FString> InlineReasons;
	TArray<bool> InlineBaked;
	for (const FCase& Case : Cases)
	{
		TArray<uint8>& File = InlineFiles.AddDefaulted_GetRef();
		FString& Reason = InlineReasons.AddDefaulted_GetRef();
		InlineBaked.Add(FMantleMeshLumenBake::Bake(Case.Mesh, { Case.Section }, MeshTag, File, Reason));
	}
	TArray<TSharedRef<FMantleMeshLumenJob>> Jobs;
	for (const FCase& Case : Cases)
	{
		Jobs.Add(FMantleMeshLumenBake::Launch(FMantleGlbMesh(Case.Mesh), { Case.Section }, MeshTag));
	}
	int32 Baked = 0;
	for (int32 Index = 0; Index < Cases.Num(); ++Index)
	{
		Jobs[Index]->Wait();
		const FMantleMeshLumenResult& Result = Jobs[Index]->GetResult();
		TestEqual(*FString::Printf(TEXT("%s: baked on a worker or not as in line"), *Cases[Index].Name), Result.bBaked, InlineBaked[Index]);
		TestEqual(*FString::Printf(TEXT("%s: the same reason"), *Cases[Index].Name), Result.Reason, InlineReasons[Index]);
		TestTrue(*FString::Printf(TEXT("%s: the same bytes"), *Cases[Index].Name), Result.File == InlineFiles[Index]);
		Baked += Result.bBaked ? 1 : 0;
	}
	TestTrue(TEXT("some of the cases make a file, so the bytes were compared"), Baked > 0);
	TestTrue(TEXT("some of the cases make none, so the reasons were compared"), Baked < Cases.Num());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
