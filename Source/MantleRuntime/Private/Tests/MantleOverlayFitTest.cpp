// Copyright Joshua Eger. All Rights Reserved.
#include "MantleOverlayFit.h"
#include "MantleSkinnedMesh.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// Nails on the wearer (FMantleOverlayFit) on synthetic shapes, no assets. The "body" is two fingers: closed tubes of radius 0.8 cm
// around X, 24 sides, rings 0.25 cm apart from x 0 to 6, one at y 0 and one at y 2.5 (a gap of 0.9 cm between them). A nail is a
// small curved patch 0.05 cm above the first finger's top near its end (x 4.5 to 5.5, 60 degrees around the top). The wearer is the
// body turned, grown and moved, and its second finger alone pushed sideways: a nail carried by its own fingertip must follow the
// first finger exactly and ignore the second.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleOverlayFitTestPrivate
{
	constexpr float FingerRadius = 0.8f;
	constexpr int32 Around = 24;
	constexpr float RingStep = 0.25f;
	constexpr int32 Rings = 25;

	void AddFinger(const float Y, TArray<FVector3f>& Positions, TArray<uint32>& Indices)
	{
		const int32 Base = Positions.Num();
		for (int32 Ring = 0; Ring < Rings; ++Ring)
		{
			for (int32 Step = 0; Step < Around; ++Step)
			{
				const float Angle = 2.0f * UE_PI * Step / Around;
				Positions.Add(FVector3f(Ring * RingStep, Y + FingerRadius * FMath::Cos(Angle), FingerRadius * FMath::Sin(Angle)));
			}
		}
		for (int32 Ring = 0; Ring + 1 < Rings; ++Ring)
		{
			for (int32 Step = 0; Step < Around; ++Step)
			{
				const uint32 A = Base + Ring * Around + Step;
				const uint32 B = Base + Ring * Around + (Step + 1) % Around;
				const uint32 C = A + Around;
				const uint32 D = B + Around;
				Indices.Append({A, C, B, B, C, D});
			}
		}
	}

	/** The nail: a 5 x 5 grid on the cylinder of radius FingerRadius + 0.05 around the first finger, its last column split off along a "seam". */
	FMantleSkinnedMesh MakeNail()
	{
		FMantleSkinnedMesh Mesh;
		Mesh.Bones.Add({FName(TEXT("root")), INDEX_NONE});
		FMantleSkinnedMeshLOD& LOD = Mesh.LODs.AddDefaulted_GetRef();
		const float Radius = FingerRadius + 0.05f;
		auto Point = [Radius](const int32 I, const int32 J)
		{
			const float X = 4.5f + 0.25f * I;
			const float Angle = UE_PI * 0.5f + (J - 2) * (UE_PI / 12.0f);
			return FVector3f(X, Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle));
		};
		// Columns 0..3 one block; columns 3..4 a second block whose column 3 repeats the first block's (a UV seam).
		auto AddBlock = [&LOD, &Point](const int32 FirstColumn, const int32 LastColumn)
		{
			const int32 Base = LOD.Positions.Num();
			const int32 Columns = LastColumn - FirstColumn + 1;
			for (int32 I = FirstColumn; I <= LastColumn; ++I)
			{
				for (int32 J = 0; J < 5; ++J)
				{
					const FVector3f P = Point(I, J);
					LOD.Positions.Add(P);
					LOD.Normals.Add(FVector3f(0.0f, P.Y, P.Z).GetSafeNormal());
					LOD.Tangents.Add(FVector4f(1.0f, 0.0f, 0.0f, 1.0f));
					LOD.UVs.Add(FVector2f(static_cast<float>(I), static_cast<float>(J)));
				}
			}
			for (int32 I = 0; I + 1 < Columns; ++I)
			{
				for (int32 J = 0; J + 1 < 5; ++J)
				{
					const uint32 A = Base + I * 5 + J;
					const uint32 B = A + 1;
					const uint32 C = A + 5;
					const uint32 D = C + 1;
					LOD.Indices.Append({A, C, B, B, C, D});
				}
			}
		};
		AddBlock(0, 3);
		AddBlock(3, 4);
		LOD.Sections.Add({0, 0, LOD.Indices.Num(), FName(TEXT("Nail"))});
		LOD.NumInfluences = 1;
		LOD.InfluenceBones.Init(0, LOD.NumVertices());
		LOD.InfluenceWeights.Init(255, LOD.NumVertices());
		return Mesh;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleOverlayFitSimilarityTest, "Mantle.Runtime.OverlayFit.SimilarityRecoversAMove",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleOverlayFitSimilarityTest::RunTest(const FString& Parameters)
{
	const FQuat4f Rotation = FQuat4f(FVector3f(0.3f, -0.5f, 0.8f).GetSafeNormal(), 0.7f);
	const float Scale = 1.3f;
	const FVector3f Offset(12.0f, -4.0f, 30.0f);
	TArray<FVector3f> From = { {0, 0, 0}, {1, 0, 0}, {0, 2, 0}, {0, 0, 3}, {1, 1, 1}, {-2, 0.5f, 0.2f} };
	TArray<FVector3f> To;
	for (const FVector3f& P : From)
	{
		To.Add(Rotation.RotateVector(P) * Scale + Offset);
	}
	FQuat4f FoundRotation;
	float FoundScale = 0.0f;
	FVector3f FromCenter, ToCenter;
	float ErrorCm = -1.0f;
	if (!TestTrue(TEXT("a move of six points is found"), FMantleOverlayFit::Similarity(From, To, FoundRotation, FoundScale, FromCenter, ToCenter, &ErrorCm)))
	{
		return false;
	}
	TestTrue(TEXT("the rotation is found"), FoundRotation.Equals(Rotation, 1e-4f) || FoundRotation.Equals(-Rotation, 1e-4f));
	TestEqual(TEXT("the scale is found"), FoundScale, Scale, 1e-4f);
	TestTrue(TEXT("the points fit exactly"), ErrorCm < 1e-4f);
	// A mirror is not a rotation: the move of a mirrored set is never a reflection.
	TArray<FVector3f> Mirrored;
	for (const FVector3f& P : From)
	{
		Mirrored.Add(FVector3f(-P.X, P.Y, P.Z));
	}
	if (TestTrue(TEXT("a mirrored set still gives a move"), FMantleOverlayFit::Similarity(From, Mirrored, FoundRotation, FoundScale, FromCenter, ToCenter)))
	{
		TestTrue(TEXT("the move is a proper rotation"), FMath::IsNearlyEqual(FoundRotation.Size(), 1.0f, 1e-4f));
	}
	TestFalse(TEXT("points on a line give no move"),
		FMantleOverlayFit::Similarity({ {0, 0, 0}, {1, 0, 0}, {2, 0, 0} }, { {0, 0, 0}, {0, 1, 0}, {0, 2, 0} }, FoundRotation, FoundScale, FromCenter, ToCenter));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleOverlayFitPiecesTest, "Mantle.Runtime.OverlayFit.PiecesWeldAcrossSeams",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleOverlayFitPiecesTest::RunTest(const FString& Parameters)
{
	using namespace MantleOverlayFitTestPrivate;
	const FMantleSkinnedMesh Nail = MakeNail();
	TArray<int32> Piece;
	TestEqual(TEXT("a nail split along a seam is one piece"), FMantleOverlayFit::FindPieces(Nail.LODs[0].Positions, Nail.LODs[0].Indices, Piece), 1);
	TArray<FVector3f> Two = Nail.LODs[0].Positions;
	TArray<uint32> Indices = Nail.LODs[0].Indices;
	const int32 Shift = Two.Num();
	for (int32 Vertex = 0; Vertex < Shift; ++Vertex)
	{
		Two.Add(Two[Vertex] + FVector3f(0.0f, 2.5f, 0.0f));
	}
	for (int32 Corner = 0; Corner < Nail.LODs[0].Indices.Num(); ++Corner)
	{
		Indices.Add(Nail.LODs[0].Indices[Corner] + Shift);
	}
	Two.Add(FVector3f(100.0f, 0.0f, 0.0f));
	TestEqual(TEXT("two nails apart are two pieces"), FMantleOverlayFit::FindPieces(Two, Indices, Piece), 2);
	TestEqual(TEXT("a vertex no triangle uses is in no piece"), Piece.Last(), static_cast<int32>(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleOverlayFitPlaceTest, "Mantle.Runtime.OverlayFit.NailFollowsItsFingertip",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleOverlayFitPlaceTest::RunTest(const FString& Parameters)
{
	using namespace MantleOverlayFitTestPrivate;
	TArray<FVector3f> Body;
	FMantleSkinnedMeshLOD Wearer;
	AddFinger(0.0f, Body, Wearer.Indices);
	const int32 FirstFinger = Body.Num();
	AddFinger(2.5f, Body, Wearer.Indices);

	const FQuat4f Rotation = FQuat4f(FVector3f(0.2f, 1.0f, -0.4f).GetSafeNormal(), 0.9f);
	const float Scale = 1.25f;
	const FVector3f Offset(-30.0f, 50.0f, 90.0f);
	auto Move = [&](const FVector3f& P) { return Rotation.RotateVector(P) * Scale + Offset; };
	for (int32 Vertex = 0; Vertex < Body.Num(); ++Vertex)
	{
		// The second finger is pushed 0.4 cm further sideways: a patch that reached into it would bend the nail's move.
		Wearer.Positions.Add(Move(Body[Vertex] + (Vertex >= FirstFinger ? FVector3f(0.0f, 0.4f, 0.0f) : FVector3f::ZeroVector)));
	}

	const FMantleSkinnedMesh Nail = MakeNail();
	// What the warp left: the nail unmoved, wherever that is.
	FMantleSkinnedMesh Fitted = Nail;
	FMantleOverlayFitStats Stats;
	FString Error;
	if (!TestTrue(TEXT("the nail is placed"), FMantleOverlayFit::Place(Nail, Body, Wearer, Fitted, &Stats, &Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("one piece"), Stats.NumPieces, 1);
	TestEqual(TEXT("one placed"), Stats.NumPlaced, 1);
	TestTrue(TEXT("one move fits the fingertip"), Stats.MaxPatchErrorCm < 1e-3f);
	TestEqual(TEXT("the nail grows with the finger"), Stats.MaxScale, Scale, 1e-3f);
	float Worst = 0.0f;
	float WorstNormal = 0.0f;
	for (int32 Vertex = 0; Vertex < Nail.LODs[0].NumVertices(); ++Vertex)
	{
		Worst = FMath::Max(Worst, FVector3f::Dist(Fitted.LODs[0].Positions[Vertex], Move(Nail.LODs[0].Positions[Vertex])));
		WorstNormal = FMath::Max(WorstNormal, FVector3f::Dist(Fitted.LODs[0].Normals[Vertex], Rotation.RotateVector(Nail.LODs[0].Normals[Vertex])));
	}
	TestTrue(FString::Printf(TEXT("every nail vertex sits where its fingertip took it (worst %.5f cm)"), Worst), Worst < 1e-3f);
	TestTrue(TEXT("the normals turn with the fingertip"), WorstNormal < 1e-3f);

	// A wearer that is not the reference topology is refused.
	FMantleSkinnedMeshLOD Short;
	Short.Positions = { FVector3f::ZeroVector };
	TestFalse(TEXT("another topology is refused"), FMantleOverlayFit::Place(Nail, Body, Short, Fitted, nullptr, &Error));
	return true;
}

#endif
