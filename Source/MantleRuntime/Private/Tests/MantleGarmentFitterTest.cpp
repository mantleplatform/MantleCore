// Copyright Joshua Eger. All Rights Reserved.
#include "MantleGarmentFitter.h"

#include "MantleBodyTopologyData.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// The clothing fit end to end on made-up shapes: the body is an open tube, the garment a wider tube around its middle with
// two levels of detail. Pelvis moves the body's lower half and spine_01 its upper half, the garment is uploaded all on the root,
// and the wearer's bone table has a helper bone in the middle, so every garment influence has to move to another index.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleGarmentFitterTestPrivate
{
	constexpr int32 Around = 16;
	constexpr float RingStepCm = 5.0f;
	constexpr float BodyRadiusCm = 15.0f;
	constexpr float GarmentRadiusCm = 16.0f;
	/** Rings below this height are the pelvis's. */
	constexpr float WaistCm = 30.0f;

	/** An open tube about the Z axis, Rings rings from FirstZ every StepCm, one influence slot, all bone 0. */
	FMantleSkinnedMeshLOD Tube(const float Radius, const float FirstZ, const float StepCm, const int32 Rings)
	{
		FMantleSkinnedMeshLOD LOD;
		for (int32 Ring = 0; Ring < Rings; ++Ring)
		{
			for (int32 Index = 0; Index < Around; ++Index)
			{
				const float Angle = 2.0f * UE_PI * static_cast<float>(Index) / static_cast<float>(Around);
				const FVector3f Out(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
				LOD.Positions.Add(Out * Radius + FVector3f(0.0f, 0.0f, FirstZ + StepCm * static_cast<float>(Ring)));
				LOD.Normals.Add(Out);
			}
		}
		for (int32 Ring = 0; Ring + 1 < Rings; ++Ring)
		{
			for (int32 Index = 0; Index < Around; ++Index)
			{
				const uint32 A = static_cast<uint32>(Ring * Around + Index);
				const uint32 B = static_cast<uint32>(Ring * Around + (Index + 1) % Around);
				LOD.Indices.Append({ A, B, A + Around, B, B + Around, A + Around });
			}
		}
		LOD.UVs.Init(FVector2f::ZeroVector, LOD.NumVertices());
		LOD.NumInfluences = 1;
		LOD.InfluenceBones.Init(0, LOD.NumVertices());
		LOD.InfluenceWeights.Init(255, LOD.NumVertices());
		FMantleSkinnedMeshSection& Section = LOD.Sections.AddDefaulted_GetRef();
		Section.IndexCount = LOD.Indices.Num();
		return LOD;
	}

	TArray<FMantleSkinnedMeshBone> GarmentBones()
	{
		return { { TEXT("root"), INDEX_NONE }, { TEXT("pelvis"), 0 }, { TEXT("spine_01"), 1 } };
	}

	/** The garment as uploaded: 11 rings from 5 to 55 cm, then every other one, all on the root. */
	FMantleSkinnedMesh Garment()
	{
		FMantleSkinnedMesh Mesh;
		Mesh.LODs.Add(Tube(GarmentRadiusCm, 5.0f, RingStepCm, 11));
		Mesh.LODs.Add(Tube(GarmentRadiusCm, 5.0f, 2.0f * RingStepCm, 6));
		Mesh.Bones = GarmentBones();
		return Mesh;
	}

	/** Index of the bone that moves the body at authored height Z, in the wearer's table. */
	uint16 WearerBoneAt(const float Z)
	{
		return Z < WaistCm ? 1 : 3;
	}

	/** The body, Scale times the size it was authored at: 13 rings from 0 to 60 cm, with its helper bone and its own pose. */
	FMantleSkinnedMesh Body(const float Scale)
	{
		FMantleSkinnedMesh Mesh;
		FMantleSkinnedMeshLOD& LOD = Mesh.LODs.Add_GetRef(Tube(BodyRadiusCm, 0.0f, RingStepCm, 13));
		for (int32 Vertex = 0; Vertex < LOD.NumVertices(); ++Vertex)
		{
			LOD.InfluenceBones[Vertex] = WearerBoneAt(LOD.Positions[Vertex].Z);
			LOD.Positions[Vertex] *= Scale;
		}
		Mesh.Bones = { { TEXT("root"), INDEX_NONE }, { TEXT("pelvis"), 0 }, { TEXT("hip_helper"), 1 }, { TEXT("spine_01"), 1 } };
		Mesh.ReferencePose = {
			FTransform::Identity,
			FTransform(FVector(0.0, 0.0, 15.0 * Scale)),
			FTransform(FVector(5.0 * Scale, 0.0, 0.0)),
			FTransform(FVector(0.0, 0.0, 20.0 * Scale)) };
		return Mesh;
	}

	/** The body the garment was authored on, as its upload carries it. */
	bool SourceShape(FMantleBodyShape& Out, FString& OutError)
	{
		Out = FMantleBodyShape();
		Out.Positions = Body(1.0f).LODs[0].Positions;
		Out.PositionsHash = UMantleBodyTopologyData::ComputePositionsHash(Out.Positions);
		return FMantleGarmentFitter::ComputeSourceWeights(Out, 64, Out.Positions.Num(), &OutError);
	}

	/** Farthest any vertex of Actual is from Source's times Scale. */
	float WorstMissCm(const TArray<FVector3f>& Source, const float Scale, const TArray<FVector3f>& Actual)
	{
		if (Source.Num() != Actual.Num())
		{
			return MAX_flt;
		}
		float Worst = 0.0f;
		for (int32 Vertex = 0; Vertex < Source.Num(); ++Vertex)
		{
			Worst = FMath::Max(Worst, FVector3f::Dist(Source[Vertex] * Scale, Actual[Vertex]));
		}
		return Worst;
	}

	/** Vertices whose whole weight is not on the wearer's bone at that height. */
	int32 WronglySkinned(const FMantleSkinnedMeshLOD& Authored, const FMantleSkinnedMeshLOD& Fitted)
	{
		int32 Wrong = 0;
		for (int32 Vertex = 0; Vertex < Fitted.NumVertices(); ++Vertex)
		{
			int32 OnBone = 0;
			for (int32 Slot = 0; Slot < Fitted.NumInfluences; ++Slot)
			{
				const int32 Index = Vertex * Fitted.NumInfluences + Slot;
				if (Fitted.InfluenceBones[Index] == WearerBoneAt(Authored.Positions[Vertex].Z))
				{
					OnBone += Fitted.InfluenceWeights[Index];
				}
			}
			Wrong += OnBone < 250 ? 1 : 0;
		}
		return Wrong;
	}

	/** Vertices of Fitted sitting closer to Surface than authored, by more than the restore's slack. */
	int32 TooClose(const FMantleGarmentClearance& Authored, const FMantleSkinnedMeshLOD& Fitted, const TArray<FVector3f>& Surface)
	{
		int32 Count = 0;
		for (int32 Vertex = 0; Vertex < Fitted.NumVertices(); ++Vertex)
		{
			float ClearanceCm = 0.0f;
			FVector3f Normal;
			if (!Authored.Measure(Vertex, Fitted.Positions[Vertex], Surface, ClearanceCm, Normal)
				|| ClearanceCm < Authored.ClearanceCm[Vertex] - FMantleGarmentClearance::DefaultSlackCm - 0.02f)
			{
				++Count;
			}
		}
		return Count;
	}

	/** One vertex's weight on Bone. */
	int32 WeightOn(const FMantleSkinnedMeshLOD& LOD, const int32 Vertex, const uint16 Bone)
	{
		int32 Weight = 0;
		for (int32 Slot = 0; Slot < LOD.NumInfluences; ++Slot)
		{
			const int32 Index = Vertex * LOD.NumInfluences + Slot;
			Weight += LOD.InfluenceBones[Index] == Bone ? LOD.InfluenceWeights[Index] : 0;
		}
		return Weight;
	}

	/** One triangle, two influence slots, every vertex weighted Bones[0] / Bones[1]. */
	FMantleSkinnedMesh TwoSlotTriangle(const TArray<FMantleSkinnedMeshBone>& Bones, const uint16 BoneA, const uint8 WeightA, const uint16 BoneB, const uint8 WeightB)
	{
		FMantleSkinnedMesh Mesh;
		Mesh.Bones = Bones;
		FMantleSkinnedMeshLOD& LOD = Mesh.LODs.AddDefaulted_GetRef();
		LOD.Positions = { FVector3f(0.0f, 0.0f, 0.0f), FVector3f(10.0f, 0.0f, 0.0f), FVector3f(0.0f, 10.0f, 0.0f) };
		LOD.Normals.Init(FVector3f(0.0f, 0.0f, 1.0f), 3);
		LOD.UVs.Init(FVector2f::ZeroVector, 3);
		LOD.Indices = { 0, 1, 2 };
		LOD.Sections.AddDefaulted_GetRef().IndexCount = 3;
		LOD.NumInfluences = 2;
		for (int32 Vertex = 0; Vertex < 3; ++Vertex)
		{
			LOD.InfluenceBones.Append({ BoneA, BoneB });
			LOD.InfluenceWeights.Append({ WeightA, WeightB });
		}
		return Mesh;
	}

	FMantleReferencePose PoseOf(const TArray<FMantleSkinnedMeshBone>& Bones)
	{
		FMantleReferencePose Pose;
		Pose.Bones = Bones;
		Pose.LocalTransforms.Init(FTransform(FVector(0.0, 0.0, 7.0)), Bones.Num());
		return Pose;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleGarmentFitterWearerTest,
	"Mantle.Runtime.GarmentFitter.FitToWearer",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleGarmentFitterWearerTest::RunTest(const FString& Parameters)
{
	using namespace MantleGarmentFitterTestPrivate;

	const FMantleSkinnedMesh Source = Garment();
	const FMantleSkinnedMesh SourceBody = Body(1.0f);
	const int32 NumBody = SourceBody.LODs[0].NumVertices();
	FString Error;
	FMantleBodyShape Shape;
	if (!TestTrue(TEXT("the source body gets its weights"), SourceShape(Shape, Error)))
	{
		AddError(Error);
		return false;
	}
	FMantleGarmentAuthoredClearance Authored;
	if (!TestTrue(TEXT("the authored clearance is measured"), FMantleGarmentFitter::ComputeAuthoredClearance(Source, SourceBody.LODs[0], nullptr, Authored, &Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("every garment vertex is over the body"), Authored.Body.NumTracked, Source.LODs[0].NumVertices());
	TestEqual(TEXT("on the lower level of detail too"), Authored.LowerBody.Num() == 1 ? Authored.LowerBody[0].NumTracked : -1, Source.LODs[1].NumVertices());

	const auto Dress = [&](const FMantleSkinnedMesh& Wearer, FMantleSkinnedMesh& OutFitted, FMantleGarmentFitReport& OutReport)
	{
		const TSharedPtr<const FMantleWarpField> Field = FMantleGarmentFitter::ComputeField(Shape, Wearer.LODs[0].Positions, NumBody, &Error);
		return Field.IsValid() && FMantleGarmentFitter::FitToWearer(Source, Authored, *Field, Wearer, nullptr, OutFitted, &Error, &OutReport);
	};
	const auto CheckBones = [&](const TCHAR* What, const FMantleSkinnedMesh& Wearer, const FMantleSkinnedMesh& Fitted)
	{
		FString Invalid;
		const bool bValid = Fitted.Validate(Invalid);
		TestTrue(*FString::Printf(TEXT("%s: the result is a valid mesh %s"), What, *Invalid), bValid);
		TestEqual(*FString::Printf(TEXT("%s: it has the wearer's bones"), What), Fitted.Bones.Num(), Wearer.Bones.Num());
		bool bSamePose = Fitted.ReferencePose.Num() == Wearer.ReferencePose.Num();
		for (int32 Bone = 0; bSamePose && Bone < Wearer.ReferencePose.Num(); ++Bone)
		{
			bSamePose = Fitted.ReferencePose[Bone].Equals(Wearer.ReferencePose[Bone]) && Fitted.Bones[Bone].Name == Wearer.Bones[Bone].Name;
		}
		TestTrue(*FString::Printf(TEXT("%s: and the wearer's own pose"), What), bSamePose);
		for (int32 LOD = 0; LOD < Source.LODs.Num() && LOD < Fitted.LODs.Num(); ++LOD)
		{
			TestEqual(*FString::Printf(TEXT("%s: LOD%d vertices that do not follow the body under them"), What, LOD), WronglySkinned(Source.LODs[LOD], Fitted.LODs[LOD]), 0);
		}
	};

	// The garment on the body it was made on: not one vertex moves.
	{
		const FMantleSkinnedMesh Wearer = Body(1.0f);
		FMantleSkinnedMesh Fitted;
		FMantleGarmentFitReport Report;
		if (TestTrue(TEXT("same body: it fits"), Dress(Wearer, Fitted, Report)))
		{
			TestTrue(TEXT("same body: no warp"), Report.bIdentity);
			TestTrue(TEXT("same body: the positions are exactly the authored ones"),
				Fitted.LODs[0].Positions == Source.LODs[0].Positions && Fitted.LODs[1].Positions == Source.LODs[1].Positions);
			CheckBones(TEXT("same body"), Wearer, Fitted);
		}
	}

	// A bigger body: the garment grows with it, on every level of detail, and nothing has to be pushed out.
	{
		const FMantleSkinnedMesh Wearer = Body(1.2f);
		FMantleSkinnedMesh Fitted;
		FMantleGarmentFitReport Report;
		if (TestTrue(TEXT("bigger body: it fits"), Dress(Wearer, Fitted, Report)))
		{
			TestFalse(TEXT("bigger body: warped"), Report.bIdentity);
			TestTrue(TEXT("bigger body: LOD0 is the garment at 1.2"), WorstMissCm(Source.LODs[0].Positions, 1.2f, Fitted.LODs[0].Positions) < 0.1f);
			TestTrue(TEXT("bigger body: LOD1 too"), WorstMissCm(Source.LODs[1].Positions, 1.2f, Fitted.LODs[1].Positions) < 0.1f);
			TestEqual(TEXT("bigger body: no triangle turned over"), Report.FlipsFinal.Flipped, 0);
			CheckBones(TEXT("bigger body"), Wearer, Fitted);
		}
	}

	// A body half the size: the warp alone leaves the garment half as far from the skin as authored, so it is pushed back out.
	{
		const FMantleSkinnedMesh Wearer = Body(0.5f);
		const TArray<FVector3f>& Skin = Wearer.LODs[0].Positions;
		const TSharedPtr<const FMantleWarpField> Field = FMantleGarmentFitter::ComputeField(Shape, Skin, NumBody, &Error);
		FMantleSkinnedMesh WarpOnly;
		if (TestTrue(TEXT("small body: the warp alone runs"), Field.IsValid()
			&& FMantleGarmentFitter::Fit(Source, *Field, FMantleReferencePose::FromSkinnedMesh(Wearer), WarpOnly, &Error)))
		{
			TestTrue(TEXT("small body: the warp alone sits too close"), TooClose(Authored.Body, WarpOnly.LODs[0], Skin) > 0);
		}
		FMantleSkinnedMesh Fitted;
		FMantleGarmentFitReport Report;
		if (TestTrue(TEXT("small body: it fits"), Dress(Wearer, Fitted, Report)))
		{
			TestTrue(TEXT("small body: vertices were pushed out"), Report.BodyRestore.Moved > 0);
			TestEqual(TEXT("small body: LOD0 vertices too close to the skin"), TooClose(Authored.Body, Fitted.LODs[0], Skin), 0);
			TestEqual(TEXT("small body: LOD1 vertices too close to the skin"), TooClose(Authored.LowerBody[0], Fitted.LODs[1], Skin), 0);
			TestEqual(TEXT("small body: no triangle turned over"), Report.FlipsFinal.Flipped, 0);
			CheckBones(TEXT("small body"), Wearer, Fitted);
		}
	}

	// Inputs made for something else are refused, not fitted.
	AddExpectedError(TEXT("MANTLE_GARMENTFIT FAIL"), EAutomationExpectedErrorFlags::Contains, 0);
	{
		const FMantleSkinnedMesh Wearer = Body(1.2f);
		FMantleSkinnedMesh Fitted;
		FMantleGarmentFitReport Report;
		TArray<FVector3f> ShortBody = Wearer.LODs[0].Positions;
		ShortBody.Pop();
		TestFalse(TEXT("a body with another vertex count has no field"), FMantleGarmentFitter::ComputeField(Shape, ShortBody, NumBody, &Error).IsValid());

		const TSharedPtr<const FMantleWarpField> Field = FMantleGarmentFitter::ComputeField(Shape, Wearer.LODs[0].Positions, NumBody, &Error);
		if (!TestTrue(TEXT("the field for the refusals"), Field.IsValid()))
		{
			return false;
		}
		FMantleSkinnedMesh OtherBody = Wearer;
		OtherBody.LODs[0] = Tube(BodyRadiusCm, 0.0f, RingStepCm, 12);
		TestFalse(TEXT("a wearer with another vertex count"), FMantleGarmentFitter::FitToWearer(Source, Authored, *Field, OtherBody, nullptr, Fitted, &Error));
		TestTrue(*FString::Printf(TEXT("says so: %s"), *Error), Error.Contains(TEXT("the garment's source body has")));

		FMantleSkinnedMesh NoPose = Wearer;
		NoPose.ReferencePose.Reset();
		TestFalse(TEXT("a wearer without a pose"), FMantleGarmentFitter::FitToWearer(Source, Authored, *Field, NoPose, nullptr, Fitted, &Error));
		TestTrue(*FString::Printf(TEXT("says so: %s"), *Error), Error.Contains(TEXT("no reference pose")));

		FMantleSkinnedMesh OneLOD = Source;
		OneLOD.LODs.Pop();
		TestFalse(TEXT("a clearance made for another garment"), FMantleGarmentFitter::FitToWearer(OneLOD, Authored, *Field, Wearer, nullptr, Fitted, &Error));
		TestTrue(*FString::Printf(TEXT("says so: %s"), *Error), Error.Contains(TEXT("made for another garment")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleGarmentFitterRebindTest,
	"Mantle.Runtime.GarmentFitter.Rebind",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleGarmentFitterRebindTest::RunTest(const FString& Parameters)
{
	using namespace MantleGarmentFitterTestPrivate;

	const TArray<FMantleSkinnedMeshBone> Bones = { { TEXT("root"), INDEX_NONE }, { TEXT("pelvis"), 0 }, { TEXT("skirt_01"), 1 }, { TEXT("skirt_02"), 2 }, { TEXT("spine_01"), 1 } };
	FString Error;
	// Warned about once per process, so it may or may not show here.
	AddExpectedError(TEXT("MANTLE_GARMENTFIT remapped"), EAutomationExpectedErrorFlags::Contains, -1);

	// The same table: nothing is renumbered, the pose becomes the wearer's.
	{
		FMantleSkinnedMesh Mesh = TwoSlotTriangle(Bones, 3, 200, 4, 55);
		FMantleGarmentFitStats Stats;
		TestTrue(TEXT("same table: rebinds"), FMantleGarmentFitter::Rebind(Mesh, PoseOf(Bones), &Error, &Stats));
		TestFalse(TEXT("same table: no remap"), Stats.bBonesRemapped);
		TestTrue(TEXT("same table: weights as they were"), WeightOn(Mesh.LODs[0], 0, 3) == 200 && WeightOn(Mesh.LODs[0], 0, 4) == 55);
		TestTrue(TEXT("same table: the wearer's pose"), Mesh.ReferencePose.Num() == Bones.Num() && Mesh.ReferencePose[0].GetTranslation().Equals(FVector(0.0, 0.0, 7.0)));
	}

	// The wearer has no skirt bones: a weighted one goes to its nearest ancestor there, and two slots that land on one bone are added up.
	{
		const TArray<FMantleSkinnedMeshBone> NoSkirt = { { TEXT("root"), INDEX_NONE }, { TEXT("extra"), 0 }, { TEXT("pelvis"), 0 }, { TEXT("spine_01"), 2 } };
		FMantleSkinnedMesh Mesh = TwoSlotTriangle(Bones, 3, 200, 1, 55);
		FMantleGarmentFitStats Stats;
		TestTrue(TEXT("no skirt: rebinds"), FMantleGarmentFitter::Rebind(Mesh, PoseOf(NoSkirt), &Error, &Stats));
		TestTrue(TEXT("no skirt: remapped"), Stats.bBonesRemapped);
		TestEqual(TEXT("no skirt: all three vertices' skirt weight moved to an ancestor"), Stats.AncestorRemappedInfluences, 3);
		TestEqual(TEXT("no skirt: the unweighted skirt bone is dropped"), Stats.UnusedBonesDropped, 1);
		for (int32 Vertex = 0; Vertex < 3; ++Vertex)
		{
			TestEqual(TEXT("no skirt: the pelvis has the whole weight"), WeightOn(Mesh.LODs[0], Vertex, 2), 255);
			TestEqual(TEXT("no skirt: in the first slot"), static_cast<int32>(Mesh.LODs[0].InfluenceWeights[Vertex * 2]), 255);
		}
		FString Invalid;
		TestTrue(TEXT("no skirt: still a valid mesh"), Mesh.Validate(Invalid));
	}

	// More bones than one byte counts: the influence keeps the whole index.
	{
		TArray<FMantleSkinnedMeshBone> Many = { { TEXT("root"), INDEX_NONE } };
		for (int32 Index = 0; Index < 398; ++Index)
		{
			Many.Add({ FName(TEXT("face_joint"), Index + 1), 0 });
		}
		Many.Add({ TEXT("pelvis"), 0 });
		Many.Add({ TEXT("spine_01"), 399 });
		FMantleSkinnedMesh Mesh = TwoSlotTriangle(Bones, 4, 155, 1, 100);
		TestTrue(TEXT("401 bones: rebinds"), FMantleGarmentFitter::Rebind(Mesh, PoseOf(Many), &Error));
		TestEqual(TEXT("401 bones: the spine is bone 400"), WeightOn(Mesh.LODs[0], 2, 400), 155);
		TestEqual(TEXT("401 bones: the pelvis is bone 399"), WeightOn(Mesh.LODs[0], 2, 399), 100);
	}

	AddExpectedError(TEXT("MANTLE_GARMENTFIT FAIL rebind"), EAutomationExpectedErrorFlags::Contains, 0);
	const auto Refused = [&](const TCHAR* What, const FMantleReferencePose& Wearer, const TCHAR* Why)
	{
		FMantleSkinnedMesh Mesh = TwoSlotTriangle(Bones, 3, 200, 4, 55);
		Error.Reset();
		TestFalse(What, FMantleGarmentFitter::Rebind(Mesh, Wearer, &Error));
		TestTrue(*FString::Printf(TEXT("%s: the reason: %s"), What, *Error), Error.Contains(Why));
		TestTrue(*FString::Printf(TEXT("%s: the garment is unchanged"), What), Mesh.Bones.Num() == Bones.Num() && Mesh.ReferencePose.Num() == 0
			&& WeightOn(Mesh.LODs[0], 0, 3) == 200 && WeightOn(Mesh.LODs[0], 0, 4) == 55);
	};
	Refused(TEXT("a wearer without a spine"), PoseOf({ { TEXT("root"), INDEX_NONE }, { TEXT("pelvis"), 0 } }), TEXT("spine_01"));
	Refused(TEXT("another rig"), PoseOf({ { TEXT("armature"), INDEX_NONE }, { TEXT("pelvis"), 0 }, { TEXT("spine_01"), 1 } }), TEXT("required root"));
	FMantleReferencePose ShortPose = PoseOf(Bones);
	ShortPose.LocalTransforms.Pop();
	Refused(TEXT("a pose with a transform missing"), ShortPose, TEXT("transforms for"));

	// The bone limit: an influence is a 16-bit index.
	TArray<FMantleSkinnedMeshBone> TooMany = Bones;
	TooMany.Reserve(MAX_uint16 + 1);
	while (TooMany.Num() <= MAX_uint16)
	{
		TooMany.Add({ FName(TEXT("face_joint"), TooMany.Num()), 0 });
	}
	Refused(TEXT("a wearer over the bone limit"), PoseOf(TooMany), TEXT("bones (1 to"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
