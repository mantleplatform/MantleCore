// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarRefitFixer.h"
#include "MantleCatalogGarmentFit.h"
#include "MantleNailSeating.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// Shaped nails: the seating step on a synthetic body (a flat sheet) and nails (small flat patches), and the
// slot rules that keep nails on the warp-only fit. No paid assets.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleNailSeatingTestPrivate
{
	/** A flat sheet in z = 0 from -10 to 10 cm, one cm cells, normals +Z, triangles counter-clockwise seen from +Z. */
	FMantleSkinnedMeshLOD NailTestSheet()
	{
		FMantleSkinnedMeshLOD Sheet;
		constexpr int32 Side = 21;
		for (int32 Y = 0; Y < Side; ++Y)
		{
			for (int32 X = 0; X < Side; ++X)
			{
				Sheet.Positions.Add(FVector3f(static_cast<float>(X - 10), static_cast<float>(Y - 10), 0.0f));
				Sheet.Normals.Add(FVector3f(0.0f, 0.0f, 1.0f));
				Sheet.UVs.Add(FVector2f(0.0f, 0.0f));
			}
		}
		for (int32 Y = 0; Y + 1 < Side; ++Y)
		{
			for (int32 X = 0; X + 1 < Side; ++X)
			{
				const uint32 A = static_cast<uint32>(Y * Side + X);
				const uint32 B = A + 1;
				const uint32 C = A + Side;
				const uint32 D = C + 1;
				Sheet.Indices.Append({ A, B, D, A, D, C });
			}
		}
		return Sheet;
	}

	/** A 3 x 3 vertex patch, 1 cm by 2 cm, tilted TiltDegrees about X, centered at Center. */
	void NailTestPatch(const FVector3f& Center, const float TiltDegrees, TArray<FVector3f>& Positions, TArray<uint32>& Indices)
	{
		const uint32 First = static_cast<uint32>(Positions.Num());
		const FQuat Tilt(FVector(1.0, 0.0, 0.0), FMath::DegreesToRadians(static_cast<double>(TiltDegrees)));
		for (int32 Y = 0; Y < 3; ++Y)
		{
			for (int32 X = 0; X < 3; ++X)
			{
				const FVector Local(0.5 * (X - 1), 1.0 * (Y - 1), 0.0);
				Positions.Add(Center + FVector3f(Tilt.RotateVector(Local)));
			}
		}
		for (uint32 Y = 0; Y < 2; ++Y)
		{
			for (uint32 X = 0; X < 2; ++X)
			{
				const uint32 A = First + Y * 3 + X;
				Indices.Append({ A, A + 1, A + 4, A, A + 4, A + 3 });
			}
		}
	}

	/** The closest vertex of Positions[First, First + 9) over the sheet (z of the sheet is 0). */
	float NailTestLowest(const TArray<FVector3f>& Positions, const int32 First)
	{
		float Lowest = TNumericLimits<float>::Max();
		for (int32 Index = First; Index < First + 9; ++Index)
		{
			Lowest = FMath::Min(Lowest, Positions[Index].Z);
		}
		return Lowest;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleNailSeatingTest,
	"Mantle.Editor.NailSeating.SeatsSunkAndFloatingNails",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleNailSeatingTest::RunTest(const FString& Parameters)
{
	using namespace MantleNailSeatingTestPrivate;
	const FMantleSkinnedMeshLOD Sheet = NailTestSheet();

	TArray<FVector3f> Positions;
	TArray<uint32> Indices;
	NailTestPatch(FVector3f(-4.0f, 0.0f, -0.30f), 10.0f, Positions, Indices); // sunk and tilted
	NailTestPatch(FVector3f(4.0f, 0.0f, 1.0f), 0.0f, Positions, Indices);     // floating
	const TArray<FVector3f> Authored = Positions;

	TArray<int32> Island;
	TestEqual(TEXT("two separate patches are two islands"), FMantleNailSeating::FindIslands(Indices, Positions.Num(), Island), 2);
	TestEqual(TEXT("the first patch's vertices are island 0"), Island[0], 0);
	TestEqual(TEXT("the second patch's vertices are island 1"), Island[9], 1);

	TArray<FVector3f> FirstPatch;
	for (int32 Index = 0; Index < 9; ++Index)
	{
		FirstPatch.Add(Positions[Index]);
	}
	const FVector3f Thin = FMantleNailSeating::ThinAxis(FirstPatch);
	TestTrue(TEXT("a flat patch's thin axis is its normal, tilted 10 degrees from Z"), FMath::Abs(Thin.Z) > FMath::Cos(FMath::DegreesToRadians(10.5f)));

	FMantleNailSeatingResult Result;
	FString Error;
	if (!TestTrue(TEXT("the nails seat on the sheet"), FMantleNailSeating::Seat(Positions, Indices, Sheet, Result, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("both nails are seated"), Result.NumSeated, 2);
	TestTrue(TEXT("the sunk nail's closest vertex is 0.05 cm above the sheet"), FMath::IsNearlyEqual(NailTestLowest(Positions, 0), FMantleNailSeating::SeatCm, 0.01f));
	TestTrue(TEXT("the floating nail comes down to 0.05 cm"), FMath::IsNearlyEqual(NailTestLowest(Positions, 9), FMantleNailSeating::SeatCm, 0.01f));
	TestTrue(TEXT("the reported clearance is the seat"), FMath::IsNearlyEqual(Result.LowestClearanceCm, FMantleNailSeating::SeatCm, 0.01f)
		&& FMath::IsNearlyEqual(Result.HighestClearanceCm, FMantleNailSeating::SeatCm, 0.01f));

	// Rigid: every edge keeps its length, and the whole island moved by one vector.
	for (int32 Corner = 0; Corner < Indices.Num(); Corner += 3)
	{
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const int32 A = static_cast<int32>(Indices[Corner + Edge]);
			const int32 B = static_cast<int32>(Indices[Corner + (Edge + 1) % 3]);
			if (!FMath::IsNearlyEqual(FVector3f::Dist(Positions[A], Positions[B]), FVector3f::Dist(Authored[A], Authored[B]), 1.e-4f))
			{
				AddError(TEXT("a nail edge changed length: the seat is not rigid"));
				return false;
			}
		}
	}
	const FVector3f FirstMove = Positions[0] - Authored[0];
	for (int32 Index = 1; Index < 9; ++Index)
	{
		TestTrue(TEXT("a nail moves as one piece"), (Positions[Index] - Authored[Index]).Equals(FirstMove, 1.e-4f));
	}

	// Seated again, nothing moves.
	TArray<FVector3f> Again = Positions;
	FMantleNailSeatingResult Second;
	TestTrue(TEXT("seating again works"), FMantleNailSeating::Seat(Again, Indices, Sheet, Second, Error));
	TestTrue(TEXT("seating again moves nothing"), Second.MaxMoveCm < 0.005f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleNailSlotRulesTest,
	"Mantle.Editor.NailSeating.NailsStayOnTheWarpOnlyFitAndNeedNoSpine",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleNailSlotRulesTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("nails do not track the body (they take the warp-only fit)"), FMantleCatalogGarmentFit::TracksBody(TEXT("nails")));
	TestTrue(TEXT("tops still do"), FMantleCatalogGarmentFit::TracksBody(TEXT("top")));
	TestTrue(TEXT("nails are an overlay slot"), FMantleAvatarRefit::IsOverlaySlot(TEXT("nails")));
	TestFalse(TEXT("tops are not"), FMantleAvatarRefit::IsOverlaySlot(TEXT("top")));
	TestFalse(TEXT("slot ids are case-sensitive"), FMantleAvatarRefit::IsOverlaySlot(TEXT("Nails")));

	// A hand-only skeleton: no spine, no neck, no head.
	const TArray<FName> BodyBones = { FName(TEXT("pelvis")), FName(TEXT("spine_01")), FName(TEXT("spine_02")), FName(TEXT("spine_03")),
		FName(TEXT("spine_04")), FName(TEXT("spine_05")), FName(TEXT("neck_01")), FName(TEXT("head")), FName(TEXT("hand_l")), FName(TEXT("index_03_l")) };
	const TArray<FName> HandBones = { FName(TEXT("hand_l")), FName(TEXT("index_03_l")) };
	const TArray<FName> Weighted = { FName(TEXT("index_03_l")) };
	FString Error;
	TestFalse(TEXT("a body piece without the spine is refused"), FMantleAvatarRefit::CheckBones(HandBones, Weighted, BodyBones, Error));
	TestTrue(TEXT("the refusal names the first missing bone"), Error.Contains(TEXT("pelvis")));
	TestTrue(TEXT("a nail piece without the spine is accepted"), FMantleAvatarRefit::CheckBones(HandBones, Weighted, BodyBones, Error, /*bOverlay*/ true));

	// Every weighted bone must still be on the MetaHuman skeleton.
	const TArray<FName> Stray = { FName(TEXT("index_03_l")), FName(TEXT("nail_helper_01")) };
	TestFalse(TEXT("a weighted bone the body lacks is refused for nails too"),
		FMantleAvatarRefit::CheckBones(Stray, Stray, BodyBones, Error, /*bOverlay*/ true));
	TestTrue(TEXT("the refusal names it"), Error.Contains(TEXT("nail_helper_01")));
	// The body still needs its own spine.
	const TArray<FName> ShortBody = { FName(TEXT("hand_l")), FName(TEXT("index_03_l")) };
	TestFalse(TEXT("the overlay rule skips the garment's spine, not the body's"),
		FMantleAvatarRefit::CheckBones(HandBones, Weighted, ShortBody, Error, /*bOverlay*/ true));

	// A garment's weighted bone the body lacks folds into its nearest ancestor the body has; one with none does not.
	const TArray<FName> ShirtBones = { FName(TEXT("pelvis")), FName(TEXT("spine_04")), FName(TEXT("breast_l")), FName(TEXT("breast_tip_l")),
		FName(TEXT("loose_helper")) };
	const TArray<int32> ShirtParents = { INDEX_NONE, 0, 1, 2, INDEX_NONE };
	const TArray<FName> ShirtWeighted = { FName(TEXT("spine_04")), FName(TEXT("breast_tip_l")), FName(TEXT("loose_helper")) };
	const TArray<FMantleFoldedBone> Folded = FMantleAvatarRefit::FoldBones(ShirtBones, ShirtParents, ShirtWeighted, BodyBones);
	TestEqual(TEXT("one bone folds"), Folded.Num(), 1);
	TestTrue(TEXT("past an unweighted extra, into the body's bone"),
		Folded.Num() == 1 && Folded[0].Bone == FName(TEXT("breast_tip_l")) && Folded[0].Into == FName(TEXT("spine_04")));

	// Nails follow their finger bones, however far the source arm was posed: the whole-piece move cap is not theirs.
	FMantleRefitPlan Plan;
	Plan.MaxMoveCm = FMantleAvatarRefit::MaxMoveCm + 20.0;
	TestTrue(TEXT("a body piece that moves too far is capped"), Plan.ExceedsMoveCap());
	Plan.bOnBones = true;
	TestFalse(TEXT("a nail carried on its finger bone is not"), Plan.ExceedsMoveCap());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleNailFingertipTest,
	"Mantle.Editor.NailSeating.NailKeepsItsPlaceFromTheFingertip",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleNailFingertipTest::RunTest(const FString& Parameters)
{
	// Two last finger segments along X from a joint at the origin (parent at x -3): the hands the nail was made on are 0.6 cm thick
	// and end 2.0 cm past the joint; the body's are 0.75 cm thick and end 2.6 cm past it (a longer, thicker fingertip).
	auto Segment = [](const float Radius, const float Length)
	{
		TArray<FVector3f> Skin;
		for (int32 Ring = 0; Ring <= 8; ++Ring)
		{
			for (int32 Step = 0; Step < 12; ++Step)
			{
				const float Angle = 2.0f * UE_PI * Step / 12.0f;
				Skin.Add(FVector3f(Length * Ring / 8.0f, Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle)));
			}
		}
		return Skin;
	};
	const FVector3f Joint(0.0f, 0.0f, 0.0f);
	const FVector3f Parent(-3.0f, 0.0f, 0.0f);
	FMantleFingertip Hands;
	FMantleFingertip Body;
	if (!TestTrue(TEXT("the hands' fingertip is measured"), FMantleNailSeating::MeasureFingertip(Segment(0.6f, 2.0f), Joint, Parent, Hands))
		|| !TestTrue(TEXT("the body's fingertip is measured"), FMantleNailSeating::MeasureFingertip(Segment(0.75f, 2.6f), Joint, Parent, Body)))
	{
		return false;
	}
	TestTrue(TEXT("the tip is at the segment's end, on its axis"), Hands.Tip.Equals(FVector3f(2.0f, 0.0f, 0.0f), 1e-4f));
	TestEqual(TEXT("the radius is the segment's"), Hands.RadiusCm, 0.6f, 1e-4f);
	TestTrue(TEXT("the axis points from the parent to the joint"), Hands.Axis.Equals(FVector3f(1.0f, 0.0f, 0.0f), 1e-4f));
	TestFalse(TEXT("too little skin is no fingertip"), FMantleNailSeating::MeasureFingertip(TArray<FVector3f>{ Joint }, Joint, Parent, Hands));

	// A nail on top of the hands' fingertip: its cuticle 1.2 cm behind the tip, its free edge 0.5 cm past it, 0.05 cm above the skin.
	TArray<FVector3f> Nail = { FVector3f(0.8f, 0.0f, 0.65f), FVector3f(2.5f, 0.0f, 0.65f) };
	const float Scale = FMantleNailSeating::MoveBetweenFingertips(Nail, Hands, Body);
	TestEqual(TEXT("the nail grows with the thicker finger"), Scale, 0.75f / 0.6f, 1e-4f);
	TestTrue(TEXT("its cuticle keeps its place from the body's tip"), Nail[0].Equals(FVector3f(2.6f - 1.2f * Scale, 0.0f, 0.65f * Scale), 1e-4f));
	TestTrue(TEXT("its free edge keeps its reach past the tip"), Nail[1].Equals(FVector3f(2.6f + 0.5f * Scale, 0.0f, 0.65f * Scale), 1e-4f));

	// A much thicker finger does not blow the nail up past the clamp.
	FMantleFingertip Thick = Body;
	Thick.RadiusCm = 3.0f;
	TArray<FVector3f> Again = { FVector3f(0.8f, 0.0f, 0.65f) };
	TestEqual(TEXT("the size change is clamped"), FMantleNailSeating::MoveBetweenFingertips(Again, Hands, Thick), FMantleNailSeating::MaxFingertipScale);

	TestTrue(TEXT("index_03_r is a distal finger bone"), FMantleNailSeating::IsDistalFingerBone(FName(TEXT("index_03_r"))));
	TestTrue(TEXT("thumb_03_l is too"), FMantleNailSeating::IsDistalFingerBone(FName(TEXT("thumb_03_l"))));
	TestFalse(TEXT("index_02_r is not"), FMantleNailSeating::IsDistalFingerBone(FName(TEXT("index_02_r"))));
	TestFalse(TEXT("ball_03_r is not a finger"), FMantleNailSeating::IsDistalFingerBone(FName(TEXT("ball_03_r"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleNailReshapeTest,
	"Mantle.Editor.NailSeating.NailTakesTheBodysNailBed",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleNailReshapeTest::RunTest(const FString& Parameters)
{
	// Two fingertips along X, the distal joint at the origin: a tube of radius R from x -3 to L - R, closed by a rounded end to a
	// tip at x L. The hands the nail was made on: R 0.6, L 2.0. The body: R 0.75, L 2.6 (longer and thicker).
	auto Finger = [](const float Radius, const float Length)
	{
		FMantleFingertip Tip;
		Tip.Axis = FVector3f(1.0f, 0.0f, 0.0f);
		Tip.Joint = FVector3f::ZeroVector;
		Tip.Tip = FVector3f(Length, 0.0f, 0.0f);
		Tip.RadiusCm = Radius;
		constexpr int32 Around = 12;
		TArray<TPair<float, float>> Rings;
		for (int32 Ring = 0; Ring <= 12; ++Ring)
		{
			Rings.Add({ -3.0f + (Length - Radius + 3.0f) * Ring / 12.0f, Radius });
		}
		for (const float Degrees : { 22.5f, 45.0f, 67.5f })
		{
			const float A = FMath::DegreesToRadians(Degrees);
			Rings.Add({ Length - Radius + Radius * FMath::Sin(A), Radius * FMath::Cos(A) });
		}
		for (const TPair<float, float>& Ring : Rings)
		{
			for (int32 Step = 0; Step < Around; ++Step)
			{
				const float Angle = 2.0f * UE_PI * Step / Around;
				Tip.SkinPositions.Add(FVector3f(Ring.Key, Ring.Value * FMath::Cos(Angle), Ring.Value * FMath::Sin(Angle)));
			}
		}
		for (int32 Ring = 0; Ring + 1 < Rings.Num(); ++Ring)
		{
			for (int32 Step = 0; Step < Around; ++Step)
			{
				const uint32 A = Ring * Around + Step;
				const uint32 B = Ring * Around + (Step + 1) % Around;
				Tip.SkinIndices.Append({ A, A + Around, B, B, A + Around, B + Around });
			}
		}
		const uint32 End = Tip.SkinPositions.Add(Tip.Tip);
		const uint32 Last = (Rings.Num() - 1) * Around;
		for (int32 Step = 0; Step < Around; ++Step)
		{
			Tip.SkinIndices.Append({ Last + Step, End, Last + (Step + 1) % Around });
		}
		return Tip;
	};
	const FMantleFingertip Hands = Finger(0.6f, 2.0f);
	const FMantleFingertip Body = Finger(0.75f, 2.6f);

	// A nail point on top of the hands' finger, 1.2 cm behind the tip, 0.05 cm above the skin: on the body it is 1.2 x 1.3 cm behind
	// the body's tip (the fingertip is 1.3 times as long) on top of its thicker finger, still 0.05 cm above the skin.
	TArray<FVector3f> Nail = { FVector3f(0.8f, 0.0f, 0.65f) };
	if (!TestTrue(TEXT("the nail is reshaped"), FMantleNailSeating::ReshapeOntoFingertip(Nail, Hands, Body)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("it lands on the body's nail bed (%s)"), *Nail[0].ToString()), Nail[0].Equals(FVector3f(2.6f - 1.56f, 0.0f, 0.80f), 0.02f));

	// A sideways point keeps its way round the finger.
	TArray<FVector3f> Side = { FVector3f(0.8f, 0.65f, 0.0f) };
	FMantleNailSeating::ReshapeOntoFingertip(Side, Hands, Body);
	TestTrue(FString::Printf(TEXT("a point on the side stays on the side (%s)"), *Side[0].ToString()), FMath::Abs(Side[0].Z) < 0.02f && Side[0].Y > 0.75f);

	// No skin to land on: unchanged, and false.
	FMantleFingertip Bare = Body;
	Bare.SkinIndices.Reset();
	TArray<FVector3f> Kept = { FVector3f(0.8f, 0.0f, 0.65f) };
	TestFalse(TEXT("no skin, no reshape"), FMantleNailSeating::ReshapeOntoFingertip(Kept, Hands, Bare));
	TestTrue(TEXT("and the point is left alone"), Kept[0].Equals(FVector3f(0.8f, 0.0f, 0.65f)));
	return true;
}

#endif
