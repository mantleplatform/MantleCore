// Copyright Joshua Eger. All Rights Reserved.
#include "Engine/StaticMesh.h"
#include "MantleHeightfieldReader.h"
#include "MantleRuntimeStaticMeshBuilder.h"
#include "MantleTerrainBuilder.h"
#include "MantleTestMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Misc/AutomationTest.h"

// The game fills a mesh's drawing data itself, on a worker, in place of the engine's UStaticMesh::BuildFromMeshDescription on the game thread. Every array it makes must be
// the engine's, byte for byte.
namespace MantleStaticMeshFillTestPrivate
{
	/** The engine's way, kept here as the reference: its fast build of each LOD, then the UVs cut to the authored channels and the vertex buffers given their CPU-copy flag. */
	void TrimAsBefore(FStaticMeshVertexBuffers& Buffers, const int32 AuthoredChannels, const bool bCPU)
	{
		FStaticMeshVertexBuffer& Buffer = Buffers.StaticMeshVertexBuffer;
		const uint32 Vertices = Buffer.GetNumVertices();
		const uint32 Keep = FMath::Min(Buffer.GetNumTexCoords(), static_cast<uint32>(FMath::Max(1, AuthoredChannels)));
		TArray<uint8> Tangents;
		Tangents.Append(static_cast<const uint8*>(Buffer.GetTangentData()), Buffer.GetTangentSize());
		TArray<FVector2f> UVs;
		for (uint32 Vertex = 0; Vertex < Vertices; ++Vertex)
		{
			for (uint32 Channel = 0; Channel < Keep; ++Channel)
			{
				UVs.Add(Buffer.GetVertexUV(Vertex, Channel));
			}
		}
		const bool bFullPrecision = Buffer.GetUseFullPrecisionUVs();
		Buffer.CleanUp();
		Buffer.SetUseFullPrecisionUVs(bFullPrecision);
		Buffer.Init(Vertices, Keep, bCPU);
		FMemory::Memcpy(Buffer.GetTangentData(), Tangents.GetData(), Tangents.Num());
		for (uint32 Vertex = 0; Vertex < Vertices; ++Vertex)
		{
			for (uint32 Channel = 0; Channel < Keep; ++Channel)
			{
				Buffer.SetVertexUV(Vertex, Channel, UVs[Vertex * Keep + Channel]);
			}
		}

		TArray<FVector3f> Positions;
		TArray<FColor> Colors;
		for (uint32 Vertex = 0; Vertex < Vertices; ++Vertex)
		{
			Positions.Add(Buffers.PositionVertexBuffer.VertexPosition(Vertex));
			Colors.Add(Buffers.ColorVertexBuffer.VertexColor(Vertex));
		}
		Buffers.PositionVertexBuffer.Init(Positions, bCPU);
		Buffers.ColorVertexBuffer.InitFromColorArray(Colors.GetData(), Vertices, sizeof(FColor), bCPU);
	}

	TUniquePtr<FStaticMeshRenderData> EngineRenderData(const TConstArrayView<const FMeshDescription*> Descriptions, const TConstArrayView<int32> Channels,
		const TConstArrayView<FName> SlotNames, const FMantleRenderFill& Fill)
	{
		const TStrongObjectPtr<UStaticMesh> Mesh(NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient));
		for (const FName& Slot : SlotNames)
		{
			Mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, Slot));
		}
		TUniquePtr<FStaticMeshRenderData> Data = MakeUnique<FStaticMeshRenderData>();
		Data->AllocateLODResources(Descriptions.Num());
		for (int32 LODIndex = 0; LODIndex < Descriptions.Num(); ++LODIndex)
		{
			FStaticMeshLODResources& LOD = Data->LODResources[LODIndex];
			LOD.IndexBuffer.TrySetAllowCPUAccess(Fill.bIndexCPUAccess);
			LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(Fill.bFullPrecisionUVs);
			Mesh->BuildFromMeshDescription(*Descriptions[LODIndex], LOD);
			TrimAsBefore(LOD.VertexBuffers, Channels.IsValidIndex(LODIndex) ? Channels[LODIndex] : 1, Fill.bVertexCPUCopies);
		}
		Data->Bounds = Descriptions[0]->GetBounds();
		return Data;
	}

	bool SameBytes(const void* A, const void* B, const int64 Size)
	{
		return Size == 0 || (A && B && FMemory::Memcmp(A, B, Size) == 0);
	}

	void CompareIndices(FAutomationTestBase& Test, const FString& What, const FRawStaticIndexBuffer& Expected, const FRawStaticIndexBuffer& Actual)
	{
		TArray<uint32> A;
		TArray<uint32> B;
		Expected.GetCopy(A);
		Actual.GetCopy(B);
		Test.TestTrue(*(What + TEXT(": the same indices")), A == B);
		Test.TestTrue(*(What + TEXT(": the same width")), Actual.Is32Bit() == Expected.Is32Bit());
		Test.TestTrue(*(What + TEXT(": the same CPU copy")), Actual.GetAllowCPUAccess() == Expected.GetAllowCPUAccess());
	}

	void CompareData(FAutomationTestBase& Test, const FString& Case, const FStaticMeshRenderData& Expected, const FStaticMeshRenderData& Actual)
	{
		if (!Test.TestEqual(*(Case + TEXT(": LODs")), Actual.LODResources.Num(), Expected.LODResources.Num()))
		{
			return;
		}
		Test.TestTrue(*(Case + TEXT(": bounds")), Actual.Bounds.Origin == Expected.Bounds.Origin && Actual.Bounds.BoxExtent == Expected.Bounds.BoxExtent
			&& Actual.Bounds.SphereRadius == Expected.Bounds.SphereRadius);
		for (int32 LODIndex = 0; LODIndex < Expected.LODResources.Num(); ++LODIndex)
		{
			const FString What = FString::Printf(TEXT("%s, LOD%d"), *Case, LODIndex);
			const FStaticMeshLODResources& E = Expected.LODResources[LODIndex];
			const FStaticMeshLODResources& A = Actual.LODResources[LODIndex];

			if (Test.TestEqual(*(What + TEXT(": sections")), A.Sections.Num(), E.Sections.Num()))
			{
				for (int32 Index = 0; Index < E.Sections.Num(); ++Index)
				{
					const FStaticMeshSection& ES = E.Sections[Index];
					const FStaticMeshSection& AS = A.Sections[Index];
					Test.TestTrue(*FString::Printf(TEXT("%s: section %d"), *What, Index), AS.FirstIndex == ES.FirstIndex && AS.NumTriangles == ES.NumTriangles
						&& AS.MinVertexIndex == ES.MinVertexIndex && AS.MaxVertexIndex == ES.MaxVertexIndex && AS.MaterialIndex == ES.MaterialIndex
						&& AS.bEnableCollision == ES.bEnableCollision && AS.bCastShadow == ES.bCastShadow);
				}
			}

			const FStaticMeshVertexBuffers& EV = E.VertexBuffers;
			const FStaticMeshVertexBuffers& AV = A.VertexBuffers;
			if (!Test.TestTrue(*(What + TEXT(": vertices")), AV.PositionVertexBuffer.GetNumVertices() == EV.PositionVertexBuffer.GetNumVertices())
				|| !Test.TestTrue(*(What + TEXT(": UV channels")), AV.StaticMeshVertexBuffer.GetNumTexCoords() == EV.StaticMeshVertexBuffer.GetNumTexCoords())
				|| !Test.TestEqual(*(What + TEXT(": tangent bytes")), AV.StaticMeshVertexBuffer.GetTangentSize(), EV.StaticMeshVertexBuffer.GetTangentSize())
				|| !Test.TestEqual(*(What + TEXT(": UV bytes")), AV.StaticMeshVertexBuffer.GetTexCoordSize(), EV.StaticMeshVertexBuffer.GetTexCoordSize())
				|| !Test.TestTrue(*(What + TEXT(": colors")), AV.ColorVertexBuffer.GetNumVertices() == EV.ColorVertexBuffer.GetNumVertices()))
			{
				continue;
			}
			const int64 Vertices = EV.PositionVertexBuffer.GetNumVertices();
			Test.TestTrue(*(What + TEXT(": positions")), SameBytes(AV.PositionVertexBuffer.GetVertexData(), EV.PositionVertexBuffer.GetVertexData(),
				Vertices * EV.PositionVertexBuffer.GetStride()));
			Test.TestTrue(*(What + TEXT(": tangents")), SameBytes(AV.StaticMeshVertexBuffer.GetTangentData(), EV.StaticMeshVertexBuffer.GetTangentData(),
				EV.StaticMeshVertexBuffer.GetTangentSize()));
			Test.TestTrue(*(What + TEXT(": UVs")), SameBytes(AV.StaticMeshVertexBuffer.GetTexCoordData(), EV.StaticMeshVertexBuffer.GetTexCoordData(),
				EV.StaticMeshVertexBuffer.GetTexCoordSize()));
			Test.TestTrue(*(What + TEXT(": color values")), SameBytes(AV.ColorVertexBuffer.GetVertexData(), EV.ColorVertexBuffer.GetVertexData(),
				static_cast<int64>(EV.ColorVertexBuffer.GetNumVertices()) * sizeof(FColor)));
			Test.TestTrue(*(What + TEXT(": UV precision")), AV.StaticMeshVertexBuffer.GetUseFullPrecisionUVs() == EV.StaticMeshVertexBuffer.GetUseFullPrecisionUVs());
			Test.TestTrue(*(What + TEXT(": tangent precision")), AV.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis()
				== EV.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis());
			Test.TestTrue(*(What + TEXT(": position copy")), AV.PositionVertexBuffer.GetAllowCPUAccess() == EV.PositionVertexBuffer.GetAllowCPUAccess());
			Test.TestTrue(*(What + TEXT(": tangent and UV copy")), AV.StaticMeshVertexBuffer.GetAllowCPUAccess() == EV.StaticMeshVertexBuffer.GetAllowCPUAccess());
			Test.TestTrue(*(What + TEXT(": color copy")), AV.ColorVertexBuffer.GetAllowCPUAccess() == EV.ColorVertexBuffer.GetAllowCPUAccess());

			CompareIndices(Test, What + TEXT(", indices"), E.IndexBuffer, A.IndexBuffer);
			CompareIndices(Test, What + TEXT(", depth only"), E.DepthOnlyIndexBuffer, A.DepthOnlyIndexBuffer);
			if (Test.TestTrue(*(What + TEXT(": additional index buffers")), (A.AdditionalIndexBuffers != nullptr) == (E.AdditionalIndexBuffers != nullptr))
				&& E.AdditionalIndexBuffers)
			{
				CompareIndices(Test, What + TEXT(", reversed"), E.AdditionalIndexBuffers->ReversedIndexBuffer, A.AdditionalIndexBuffers->ReversedIndexBuffer);
				CompareIndices(Test, What + TEXT(", reversed depth only"), E.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer,
					A.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer);
			}
			Test.TestTrue(*(What + TEXT(": flags")), A.bHasDepthOnlyIndices == E.bHasDepthOnlyIndices && A.bHasReversedIndices == E.bHasReversedIndices
				&& A.bHasReversedDepthOnlyIndices == E.bHasReversedDepthOnlyIndices && A.bHasColorVertexData == E.bHasColorVertexData
				&& A.bHasWireframeIndices == E.bHasWireframeIndices && A.DepthOnlyNumTriangles == E.DepthOnlyNumTriangles);
		}
	}

	/** One case: the engine's arrays against the game's, from the same descriptions. */
	void CompareFill(FAutomationTestBase& Test, const FString& Case, const TConstArrayView<const FMeshDescription*> Descriptions, const TConstArrayView<int32> Channels,
		const TConstArrayView<FName> SlotNames, const FMantleRenderFill& Fill)
	{
		const TUniquePtr<FStaticMeshRenderData> Expected = EngineRenderData(Descriptions, Channels, SlotNames, Fill);
		const TUniquePtr<FStaticMeshRenderData> Actual = FMantleRuntimeStaticMeshBuilder::MakeRenderData(Descriptions, Channels, SlotNames, Fill);
		if (Test.TestTrue(*(Case + TEXT(": filled")), Actual.IsValid()))
		{
			CompareData(Test, Case, *Expected, *Actual);
		}
	}

	/** An MRM2: its descriptions, then both ways, with the settings a build with these params would use. */
	void CompareMesh(FAutomationTestBase& Test, const FString& Case, const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params)
	{
		TArray<FMeshDescription> Descriptions;
		FMantleStaticMeshSlots Slots;
		TArray<int32> Channels;
		int32 Dropped = 0;
		FString Error;
		if (!Test.TestTrue(*(Case + TEXT(": described")), FMantleRuntimeStaticMeshBuilder::Describe(Mesh, Params.bBuildLowerLODs, Descriptions, Slots, Channels, Dropped, &Error)))
		{
			Test.AddError(Error);
			return;
		}
		TArray<const FMeshDescription*> Pointers;
		for (const FMeshDescription& Description : Descriptions)
		{
			Pointers.Add(&Description);
		}
		CompareFill(Test, Case, Pointers, Channels, Slots.SlotNames, FMantleRuntimeStaticMeshBuilder::RenderFillFor(Mesh, Params));
	}

	/** A Size x Size grid of vertices with varied heights, normals, tangent signs and UVs, in two sections. */
	FMantleStaticMeshData MakeGrid(const int32 Size)
	{
		TArray<FVector3f> Positions;
		TArray<uint32> Indices;
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				Positions.Add(FVector3f(X * 10.0f, Y * 10.0f, FMath::Sin(X * 0.3f) * 25.0f));
			}
		}
		for (int32 Y = 0; Y + 1 < Size; ++Y)
		{
			for (int32 X = 0; X + 1 < Size; ++X)
			{
				const uint32 A = Y * Size + X;
				Indices.Append({ A, A + Size, A + 1, A + 1, A + Size, A + Size + 1 });
			}
		}
		FMantleStaticMeshData Mesh = MantleTestMesh::MakeMesh(Positions, Indices);
		for (int32 Vertex = 0; Vertex < Positions.Num(); ++Vertex)
		{
			Mesh.Normals[Vertex] = FVector3f(FMath::Sin(Vertex * 0.11f) * 0.4f, 0.1f, 1.0f).GetSafeNormal();
			Mesh.Tangents[Vertex] = FVector4f(1.0f, FMath::Cos(Vertex * 0.07f) * 0.2f, 0.05f, (Vertex % 3) ? 1.0f : -1.0f);
		}
		const int32 Half = (Indices.Num() / 6) * 3;
		Mesh.Sections[0].IndexCount = Half;
		Mesh.Sections[0].MaterialIndex = 1;
		Mesh.Sections[0].MaterialName = TEXT("B");
		FMantleSkinnedMeshSection& Second = Mesh.Sections.AddDefaulted_GetRef();
		Second.FirstIndex = Half;
		Second.IndexCount = Indices.Num() - Half;
		Second.MaterialIndex = 0;
		Second.MaterialName = TEXT("A");
		return Mesh;
	}

	/** Colors, a second UV set, two lower LODs and a triangle that names a vertex twice (dropped by the description). */
	FMantleStaticMeshData MakeRich()
	{
		FMantleStaticMeshData Mesh = MakeGrid(20);
		for (int32 Vertex = 0; Vertex < Mesh.Positions.Num(); ++Vertex)
		{
			Mesh.UV1s.Add(FVector2f(Vertex * 0.001f, 1.0f - Vertex * 0.002f));
			Mesh.Colors.Add(FColor(static_cast<uint8>(Vertex), static_cast<uint8>(Vertex * 7), static_cast<uint8>(255 - Vertex), static_cast<uint8>(Vertex * 3)));
		}
		Mesh.Indices[1] = Mesh.Indices[0];
		for (const int32 Size : { 10, 5 })
		{
			Mesh.LowerLODs.Add(static_cast<const FMantleStaticMeshLOD&>(MakeGrid(Size)));
		}
		Mesh.ScreenSizes = { 1.0f, 0.4f, 0.1f };
		return Mesh;
	}

	/** Two quads that share an edge's vertices, each corner its own instance on that vertex, and a group no slot is named for: what a converted water mesh looks like. */
	void MakeSharedVertexDescription(FMeshDescription& Description)
	{
		FStaticMeshAttributes Attributes(Description);
		Attributes.Register();
		Attributes.GetVertexInstanceUVs().SetNumChannels(MAX_STATIC_TEXCOORDS);
		TArray<FVertexID> Vertices;
		for (const FVector3f& Position : { FVector3f(0, 0, 0), FVector3f(100, 0, 0), FVector3f(0, 100, 0), FVector3f(100, 100, 0) })
		{
			Vertices.Add(Description.CreateVertex());
			Attributes.GetVertexPositions()[Vertices.Last()] = Position;
		}
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		for (const TArray<int32>& Triangle : { TArray<int32>{ 0, 2, 1 }, TArray<int32>{ 1, 2, 3 } })
		{
			TArray<FVertexInstanceID> Corners;
			for (const int32 Corner : Triangle)
			{
				Corners.Add(Description.CreateVertexInstance(Vertices[Corner]));
				Attributes.GetVertexInstanceNormals()[Corners.Last()] = FVector3f(0, 0, 1);
				Attributes.GetVertexInstanceTangents()[Corners.Last()] = FVector3f(1, 0, 0);
				Attributes.GetVertexInstanceBinormalSigns()[Corners.Last()] = 1.0f;
				for (int32 Channel = 0; Channel < MAX_STATIC_TEXCOORDS; ++Channel)
				{
					Attributes.GetVertexInstanceUVs().Set(Corners.Last(), Channel, FVector2f(Corners.Last().GetValue() * 0.1f, Channel * 0.1f));
				}
			}
			Description.CreateTriangle(Group, Corners);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleStaticMeshFillTest,
	"Mantle.Runtime.StaticMesh.FillMatchesEngine",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleStaticMeshFillTest::RunTest(const FString& Parameters)
{
	using namespace MantleStaticMeshFillTestPrivate;

	FMantleStaticMeshBuildParams Picture;
	FMantleStaticMeshBuildParams Solid;
	Solid.bComplexCollision = true;
	// A server's: no render resources, so every copy is kept.
	FMantleStaticMeshBuildParams Server = Solid;
	Server.bInitRenderResources = false;
	Server.bBuildLowerLODs = false;

	CompareMesh(*this, TEXT("box"), MantleTestMesh::MakeBox(50.0f), Picture);
	CompareMesh(*this, TEXT("box with collision"), MantleTestMesh::MakeBox(50.0f), Solid);
	CompareMesh(*this, TEXT("colors, UV1, lower LODs, a dropped triangle"), MakeRich(), Picture);
	CompareMesh(*this, TEXT("the same on a server"), MakeRich(), Server);
	{
		FMantleStaticMeshData White = MakeGrid(8);
		White.Colors.Init(FColor::White, White.Positions.Num());
		CompareMesh(*this, TEXT("all colors white"), White, Picture);
	}
	// 257 x 257 = 66,049 vertices: past what 16-bit indices name.
	CompareMesh(*this, TEXT("over 65,535 vertices"), MakeGrid(257), Solid);

	{
		FMeshDescription Shared;
		MakeSharedVertexDescription(Shared);
		const FMeshDescription* Pointers[] = { &Shared };
		const FName Slots[] = { FName(TEXT("Unmatched")) };
		CompareFill(*this, TEXT("shared vertices"), Pointers, {}, Slots, FMantleRenderFill());
	}

	// Terrain: full-precision UVs, and the arrays PrepareChunk made on its worker.
	{
		FMantleHeightfield Field;
		Field.Width = Field.Height = 33;
		Field.SpacingX = Field.SpacingY = 100.0f;
		Field.HeightScale = 1.0f;
		Field.HeightOffset = 0.0f;
		for (int32 Sample = 0; Sample < Field.Width * Field.Height; ++Sample)
		{
			Field.Heights.Add(static_cast<uint16>((Sample * 37) % 500));
		}
		const FMantleTerrainBuildParams Params;
		FMantleTerrainPreparedChunk Chunk;
		Async(EAsyncExecution::Thread, [&]() { FMantleTerrainBuilder::PrepareChunk(Field, Params, 0, 0, EMantleTerrainChunkDetail::Full, Chunk); }).Wait();
		if (TestTrue(TEXT("the chunk's arrays were made with it"), Chunk.RenderData.IsValid()))
		{
			TArray<const FMeshDescription*> Pointers;
			for (const FMeshDescription& Description : Chunk.Descriptions)
			{
				Pointers.Add(&Description);
			}
			const FName Slots[] = { FName(FMantleTerrainBuilder::MaterialSlotName) };
			FMantleRenderFill Fill;
			Fill.bFullPrecisionUVs = true;
			Fill.bVertexCPUCopies = FMantleRuntimeStaticMeshBuilder::KeepsVertexCPUCopies(false, Params.bInitRenderResources);
			const TUniquePtr<FStaticMeshRenderData> Expected = EngineRenderData(Pointers, {}, Slots, Fill);
			CompareData(*this, TEXT("terrain"), *Expected, *Chunk.RenderData);
		}
	}

	// Prepare makes the same arrays on a worker, and a build asked for other settings than it was prepared for refuses.
	{
		const FMantleStaticMeshData Mesh = MakeRich();
		FMantlePreparedStaticMesh Prepared;
		bool bOnGameThread = true;
		bool bPrepared = false;
		Async(EAsyncExecution::Thread, [&]()
		{
			bOnGameThread = IsInGameThread();
			bPrepared = FMantleRuntimeStaticMeshBuilder::Prepare(Mesh, Picture, Prepared, nullptr);
		}).Wait();
		TestFalse(TEXT("prepared off the game thread"), bOnGameThread);
		if (TestTrue(TEXT("prepared"), bPrepared) && TestTrue(TEXT("with its render data"), Prepared.RenderData.IsValid()))
		{
			TestEqual(TEXT("three LODs"), Prepared.RenderData->LODResources.Num(), 3);
			TestTrue(TEXT("its bytes are counted"), Prepared.GetAllocatedBytes() > Mesh.Positions.Num() * static_cast<int64>(sizeof(FVector3f)));
			AddExpectedError(TEXT("MANTLE_STATICMESH FAIL"), EAutomationExpectedErrorFlags::Contains, 1);
			FString Error;
			TestNull(TEXT("a build with collision refuses picture data"), FMantleRuntimeStaticMeshBuilder::BuildPrepared(Mesh, MoveTemp(Prepared), Solid, &Error));
			TestTrue(TEXT("with the reason"), Error.Contains(TEXT("prepared for")));
		}
	}
	return true;
}
#endif
