// Copyright Joshua Eger. All Rights Reserved.
#include "MantleGlbWriter.h"
#include "MantlePlaceAssets.h"
#include "MantleServerMemoryEstimate.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// The server memory estimate's mesh bytes before conversion: a mesh's size as the converter will upload it (its render LODs as
// FMantleGlbWriter lays them out), not its package file, which for a Nanite mesh holds the full-detail source and the Nanite data.

namespace MantleServerEstimateMeshBytesTestPrivate
{
	/** A Grid x Grid vertex sheet with a tangent, a UV and (optionally) a second UV set and colors: one primitive. */
	FMantleGlbMesh GridMesh(const int32 Grid, const bool bUV1, const bool bColors)
	{
		FMantleGlbMesh Mesh;
		Mesh.Name = TEXT("Grid");
		for (int32 Y = 0; Y < Grid; ++Y)
		{
			for (int32 X = 0; X < Grid; ++X)
			{
				Mesh.Positions.Add(FVector3f(X * 10.0f, Y * 10.0f, FMath::Sin(X * 0.3f) * 5.0f));
				Mesh.Normals.Add(FVector3f(0.0f, 0.0f, 1.0f));
				Mesh.Tangents.Add(FVector4f(1.0f, 0.0f, 0.0f, 1.0f));
				Mesh.UVs.Add(FVector2f(static_cast<float>(X) / Grid, static_cast<float>(Y) / Grid));
				if (bUV1)
				{
					Mesh.UV1s.Add(FVector2f(static_cast<float>(Y) / Grid, static_cast<float>(X) / Grid));
				}
				if (bColors)
				{
					Mesh.Colors.Add(FColor(X % 256, Y % 256, 7, 255));
				}
			}
		}
		Mesh.MaterialNames.Add(TEXT("Mat"));
		FMantleGlbPrimitive& Primitive = Mesh.Primitives.AddDefaulted_GetRef();
		Primitive.FirstVertex = 0;
		Primitive.NumVertices = Mesh.Positions.Num();
		for (int32 Y = 0; Y + 1 < Grid; ++Y)
		{
			for (int32 X = 0; X + 1 < Grid; ++X)
			{
				const uint32 A = Y * Grid + X;
				const uint32 B = A + 1;
				const uint32 C = A + Grid;
				const uint32 D = C + 1;
				Primitive.Indices.Append({ A, C, B, B, C, D });
			}
		}
		return Mesh;
	}

	FMantleGlbLODSize SizeOf(const FMantleGlbMesh& Mesh)
	{
		FMantleGlbLODSize Size;
		Size.Vertices = Mesh.Positions.Num();
		Size.Triangles = Mesh.Primitives[0].Indices.Num() / 3;
		Size.Primitives = Mesh.Primitives.Num();
		Size.bUV1 = Mesh.UV1s.Num() > 0;
		Size.bColors = Mesh.Colors.Num() > 0;
		return Size;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleServerEstimateMeshBytesGlbTest,
	"Mantle.Check.ServerEstimate.MeshBytesMatchTheConvertedGlb",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleServerEstimateMeshBytesGlbTest::RunTest(const FString& Parameters)
{
	using namespace MantleServerEstimateMeshBytesTestPrivate;

	struct FCase { const TCHAR* Name; bool bUV1; bool bColors; };
	const FCase Cases[] = { { TEXT("a plain mesh"), false, false }, { TEXT("a mesh with a lightmap UV and painted colors"), true, true } };
	for (const FCase& Case : Cases)
	{
		const FMantleGlbMesh Mesh = GridMesh(150, Case.bUV1, Case.bColors);
		TArray<uint8> Glb;
		FString Error;
		if (!TestTrue(*FString::Printf(TEXT("%s is written (%s)"), Case.Name, *Error),
				FMantleGlbWriter::WriteStatic(MakeArrayView(&Mesh, 1), FMantleGlbStaticExtras(), Glb, Error)))
		{
			continue;
		}
		const int64 Estimated = FMantlePlaceAssets::EstimateStaticMeshGlbBytes({ SizeOf(Mesh) });
		const double Ratio = static_cast<double>(Estimated) / static_cast<double>(Glb.Num());
		AddInfo(FString::Printf(TEXT("%s: estimated %lld bytes, written %d bytes (ratio %.3f)"), Case.Name, Estimated, Glb.Num(), Ratio));
		TestTrue(*FString::Printf(TEXT("%s is estimated within 25%% of its GLB"), Case.Name), FMath::Abs(Ratio - 1.0) <= 0.25);
	}

	// The same mesh with two LODs: each LOD's streams are counted.
	{
		TArray<FMantleGlbMesh> LODs;
		LODs.Add(GridMesh(150, false, false));
		LODs.Add(GridMesh(75, false, false));
		TArray<uint8> Glb;
		FString Error;
		if (TestTrue(TEXT("two LODs are written"), FMantleGlbWriter::WriteStatic(LODs, FMantleGlbStaticExtras(), Glb, Error)))
		{
			const int64 Estimated = FMantlePlaceAssets::EstimateStaticMeshGlbBytes({ SizeOf(LODs[0]), SizeOf(LODs[1]) });
			const double Ratio = static_cast<double>(Estimated) / static_cast<double>(Glb.Num());
			AddInfo(FString::Printf(TEXT("two LODs: estimated %lld bytes, written %d bytes (ratio %.3f)"), Estimated, Glb.Num(), Ratio));
			TestTrue(TEXT("two LODs are estimated within 25% of their GLB"), FMath::Abs(Ratio - 1.0) <= 0.25);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleServerEstimateNaniteMeshBytesTest,
	"Mantle.Check.ServerEstimate.NaniteMeshCountsItsFallbackNotItsSource",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleServerEstimateNaniteMeshBytesTest::RunTest(const FString& Parameters)
{
	using namespace MantleServerEstimateMeshBytesTestPrivate;

	// A City Sample building: 7.3 M source triangles and a package of hundreds of MB, but its render LOD 0 (the Nanite fallback) is what
	// uploads. The estimate depends on that LOD's counts only, so it is the same size as a plain mesh of the same render LOD.
	FMantleGlbLODSize Fallback;
	Fallback.Vertices = 40000;
	Fallback.Triangles = 60000;
	Fallback.Primitives = 3;
	const int64 NaniteBytes = FMantlePlaceAssets::EstimateStaticMeshGlbBytes({ Fallback });
	const int64 PlainBytes = FMantlePlaceAssets::EstimateStaticMeshGlbBytes({ Fallback });
	const int64 SourcePackageBytes = 380ll << 20;
	TestEqual(TEXT("a Nanite mesh weighs the same as a plain mesh of its fallback"), NaniteBytes, PlainBytes);
	TestTrue(TEXT("a few MB, not its 380 MB package"), NaniteBytes > (2ll << 20) && NaniteBytes < (4ll << 20));

	// Fed to the server estimate, a place of 1000 such meshes is counted at the uploaded size, not the package's.
	FMantleServerMemoryCounts Uploaded;
	Uploaded.Meshes = 1000;
	Uploaded.MeshBytes = NaniteBytes * 1000;
	FMantleServerMemoryCounts FromSources = Uploaded;
	FromSources.MeshBytes = SourcePackageBytes * 1000;
	const double UploadedMB = FMantleServerMemoryEstimate::Of(Uploaded).ReadyMB;
	const double SourcesMB = FMantleServerMemoryEstimate::Of(FromSources).ReadyMB;
	AddInfo(FString::Printf(TEXT("1000 such meshes: %.0f MB by upload size, %.0f MB by package size"), UploadedMB, SourcesMB));
	TestTrue(TEXT("sized by upload, the place is far smaller than sized by package"), UploadedMB * 10.0 < SourcesMB);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
