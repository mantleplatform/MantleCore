// Copyright Joshua Eger. All Rights Reserved.
#include "MantleBodyShapeReader.h"

#include "MantleBodyTopologyData.h"
#include "Misc/AutomationTest.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

// A body shape file is downloaded content a stranger uploaded. The test writes small MBS1 files itself (the layout of
// backend/internal/cook/bodyshape.go) and then breaks them one way at a time: cut short, claiming huge counts, holding numbers
// that are not finite. Both readers must refuse every one of them, for the reason that was broken.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleBodyShapeReaderTestPrivate
{
	struct FBytes
	{
		TArray<uint8> Data;

		template <typename ValueType>
		void Raw(const ValueType& Value)
		{
			Data.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
		}
		void U32(const uint32 Value) { Raw(Value); }
		void I32(const int32 Value) { Raw(Value); }
		void F32(const float Value) { Raw(Value); }
		void Vector(const FVector3f& Value) { F32(Value.X); F32(Value.Y); F32(Value.Z); }
		void Tag(const char (&Text)[5]) { Data.Append(reinterpret_cast<const uint8*>(Text), 4); }
		void String(const char* Text)
		{
			const uint16 Length = static_cast<uint16>(FCStringAnsi::Strlen(Text));
			Raw(Length);
			Data.Append(reinterpret_cast<const uint8*>(Text), Length);
		}
	};

	/** What one file says. The defaults are a good file; a case changes one thing. The counts are the real ones unless set. */
	struct FShapeFile
	{
		uint32 Version = 1;
		uint32 Flags = 1;
		TOptional<uint32> VertexCount;
		TOptional<uint32> BoneCount;
		TOptional<uint32> SampleCount;
		TOptional<uint32> Hash;
		TOptional<uint32> ExtensionCount;
		TOptional<uint32> NeckLength;
		TOptional<uint32> NeckCount;
		TOptional<uint32> NeckSampleCount;
		FVector3f Min = FVector3f(0.0f, 0.0f, 0.0f);
		FVector3f Max = FVector3f(10.0f, 10.0f, 10.0f);
		int32 SecondParent = 0;
		FVector3f SecondTranslation = FVector3f(0.0f, 0.0f, 5.0f);
		TArray<FVector3f> Positions = { FVector3f(0.0f, 0.0f, 0.0f), FVector3f(10.0f, 0.0f, 0.0f), FVector3f(0.0f, 10.0f, 0.0f), FVector3f(0.0f, 0.0f, 10.0f) };
		TArray<uint32> Samples = { 2, 0 };
		float LastWeight = 0.5f;
		TArray<uint32> NeckIds = { 4, 9 };
		TArray<FVector3f> NeckPositions = { FVector3f(1.0f, 1.0f, 12.0f), FVector3f(2.0f, 1.0f, 12.0f) };
		TArray<uint32> NeckSamples = { 1, 5 };
		float LastNeckWeight = 0.25f;
		TArray<uint8> Trailing;

		static void WriteWeights(FBytes& Out, const int32 NumSamples, const float Last)
		{
			const int32 Count = (NumSamples + 4) * (NumSamples + 4);
			for (int32 Index = 0; Index + 1 < Count; ++Index)
			{
				Out.F32(static_cast<float>(Index));
			}
			Out.F32(Last);
		}

		TArray<uint8> Write() const
		{
			FBytes Out;
			Out.Tag("MBS1");
			Out.U32(Version);
			Out.U32(Flags);
			Out.U32(VertexCount.Get(static_cast<uint32>(Positions.Num())));
			Out.U32(BoneCount.Get(2));
			Out.U32(0x1234abcd);
			Out.U32(Hash.Get(UMantleBodyTopologyData::ComputePositionsHash(Positions)));
			Out.Vector(Min);
			Out.Vector(Max);
			Out.String("metahuman");
			Out.String("root");
			Out.I32(INDEX_NONE);
			Out.String("pelvis");
			Out.I32(SecondParent);
			for (int32 Bone = 0; Bone < 2; ++Bone)
			{
				Out.Vector(Bone == 0 ? FVector3f::ZeroVector : SecondTranslation);
				Out.F32(0.0f);
				Out.F32(0.0f);
				Out.F32(0.0f);
				Out.F32(1.0f);
				Out.Vector(FVector3f::OneVector);
			}
			for (const FVector3f& Position : Positions)
			{
				Out.Vector(Position);
			}
			if ((Flags & 1) != 0)
			{
				Out.U32(SampleCount.Get(static_cast<uint32>(Samples.Num())));
				for (const uint32 Sample : Samples)
				{
					Out.U32(Sample);
				}
				WriteWeights(Out, Samples.Num(), LastWeight);
			}

			// Two blocks: one this build does not know, and the neck.
			Out.U32(ExtensionCount.Get(2));
			Out.Tag("ABCD");
			Out.U32(3);
			Out.Data.Append({ 7, 8, 9 });
			FBytes Neck;
			Neck.U32(1);
			Neck.U32(NeckCount.Get(static_cast<uint32>(NeckIds.Num())));
			for (const uint32 Id : NeckIds)
			{
				Neck.U32(Id);
			}
			for (const FVector3f& Position : NeckPositions)
			{
				Neck.Vector(Position);
			}
			Neck.U32(NeckSampleCount.Get(static_cast<uint32>(NeckSamples.Num())));
			for (const uint32 Sample : NeckSamples)
			{
				Neck.U32(Sample);
			}
			WriteWeights(Neck, NeckSamples.Num(), LastNeckWeight);
			Out.Tag("NECK");
			Out.U32(NeckLength.Get(static_cast<uint32>(Neck.Data.Num())));
			Out.Data.Append(Neck.Data);
			Out.Data.Append(Trailing);
			return Out.Data;
		}
	};

	constexpr float NotANumber = std::numeric_limits<float>::quiet_NaN();
	constexpr float Infinite = std::numeric_limits<float>::infinity();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleBodyShapeReaderTest,
	"Mantle.Runtime.BodyShapeReader.RefusesBrokenFiles",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBodyShapeReaderTest::RunTest(const FString& Parameters)
{
	using namespace MantleBodyShapeReaderTestPrivate;

	// A good file is read whole, so the refusals below are for what each case broke.
	const TArray<uint8> Good = FShapeFile().Write();
	{
		const FMantleBodyShapeReadResult Read = FMantleBodyShapeReader::Read(Good);
		if (!TestTrue(*FString::Printf(TEXT("a good file reads: %s"), *Read.Error), Read.bSuccess))
		{
			return false;
		}
		TestTrue(TEXT("its positions"), Read.Shape.Positions == FShapeFile().Positions);
		TestEqual(TEXT("its skeleton"), Read.Header.Skeleton, FString(TEXT("metahuman")));
		TestTrue(TEXT("its bones"), Read.Shape.ReferencePose.Num() == 2 && Read.Shape.ReferencePose.Bones[1].Name == FName(TEXT("pelvis"))
			&& Read.Shape.ReferencePose.LocalTransforms[1].GetTranslation().Equals(FVector(0.0, 0.0, 5.0)));
		TestTrue(TEXT("its warp samples, with their positions looked up"), Read.Shape.Weights.SampleIndices == TArray<int32>({ 2, 0 })
			&& Read.Shape.Weights.SampleRestPositions == TArray<FVector3f>({ FVector3f(0.0f, 10.0f, 0.0f), FVector3f(0.0f, 0.0f, 0.0f) }));
		TestTrue(TEXT("its warp weights to the last"), Read.Shape.Weights.InterpolationWeights.Num() == 36 && Read.Shape.Weights.InterpolationWeights.Last() == 0.5f);
		TestTrue(TEXT("its neck, sampled past the body"), Read.Shape.Neck.Ids == TArray<int32>({ 4, 9 }) && Read.Shape.Neck.Weights.SampleRestPositions.Num() == 2
			&& Read.Shape.Neck.Weights.SampleRestPositions[1] == FVector3f(2.0f, 1.0f, 12.0f));
		TestTrue(TEXT("the block it does not know is skipped"), Read.Header.SkippedExtensions == TArray<FString>({ TEXT("ABCD") }));

		const FMantleBodyShapeCandidateReadResult Candidate = FMantleBodyShapeReader::ReadCandidate(Good, 4);
		TestTrue(*FString::Printf(TEXT("the candidate reader takes it too: %s"), *Candidate.Error), Candidate.bSuccess && Candidate.Positions == FShapeFile().Positions);
		TestFalse(TEXT("but not for a body with another vertex count"), FMantleBodyShapeReader::ReadCandidate(Good, 5).bSuccess);
	}

	// Cut short anywhere: refused, by both.
	int32 ReadAnyway = 0;
	for (int32 Length = 0; Length < Good.Num(); ++Length)
	{
		// Its own allocation, so a read past the end is past the end of the memory too.
		const TArray<uint8> Cut(Good.GetData(), Length);
		ReadAnyway += FMantleBodyShapeReader::Read(Cut).bSuccess ? 1 : 0;
		ReadAnyway += FMantleBodyShapeReader::ReadCandidate(Cut).bSuccess ? 1 : 0;
	}
	TestEqual(TEXT("files cut short that were read anyway"), ReadAnyway, 0);

	const auto Refused = [this](const TCHAR* What, const TFunctionRef<void(FShapeFile&)> Break, const TCHAR* Why)
	{
		FShapeFile File;
		Break(File);
		const TArray<uint8> Data = File.Write();
		const FMantleBodyShapeReadResult Read = FMantleBodyShapeReader::Read(Data);
		TestFalse(What, Read.bSuccess);
		TestTrue(*FString::Printf(TEXT("%s: the reason: %s"), What, *Read.Error), Read.Error.Contains(Why));
		const FMantleBodyShapeCandidateReadResult Candidate = FMantleBodyShapeReader::ReadCandidate(Data);
		TestFalse(*FString::Printf(TEXT("%s, as a candidate"), What), Candidate.bSuccess);
		TestTrue(*FString::Printf(TEXT("%s, as a candidate: the reason: %s"), What, *Candidate.Error), Candidate.Error.Contains(Why));
	};

	// Counts far past the bytes that are there. Under the cap as well as over it: nothing may be sized from the claim alone.
	Refused(TEXT("four billion vertices"), [](FShapeFile& File) { File.VertexCount = MAX_uint32; }, TEXT("vertices (1 to"));
	Refused(TEXT("one vertex over the cap"), [](FShapeFile& File) { File.VertexCount = FMantleBodyShapeReader::MaxVertices + 1; }, TEXT("vertices (1 to"));
	Refused(TEXT("a million vertices in a small file"), [](FShapeFile& File) { File.VertexCount = FMantleBodyShapeReader::MaxVertices; }, TEXT("pose and positions"));
	Refused(TEXT("no vertices"), [](FShapeFile& File) { File.VertexCount = 0; }, TEXT("vertices (1 to"));
	Refused(TEXT("too many bones"), [](FShapeFile& File) { File.BoneCount = FMantleBodyShapeReader::MaxBones + 1; }, TEXT("bones (1 to"));
	Refused(TEXT("2,048 bones in a small file"), [](FShapeFile& File) { File.BoneCount = FMantleBodyShapeReader::MaxBones; }, TEXT("bone table"));
	Refused(TEXT("more warp samples than vertices"), [](FShapeFile& File) { File.SampleCount = 5; }, TEXT("warp samples (1 to"));
	Refused(TEXT("four billion warp samples"), [](FShapeFile& File) { File.SampleCount = MAX_uint32; }, TEXT("warp samples (1 to"));
	Refused(TEXT("too many extension blocks"), [](FShapeFile& File) { File.ExtensionCount = 65; }, TEXT("65 extension blocks"));
	Refused(TEXT("a neck block longer than the file"), [](FShapeFile& File) { File.NeckLength = MAX_uint32; }, TEXT("extension block 1 is truncated"));
	Refused(TEXT("too many neck samples"), [](FShapeFile& File) { File.NeckCount = FMantleBodyShapeReader::MaxNeckSamples + 1; }, TEXT("its neck claims"));
	Refused(TEXT("more neck warp samples than positions"), [](FShapeFile& File) { File.NeckSampleCount = 7; }, TEXT("warp samples (1 to"));

	// Numbers that are not finite. The hash is the broken positions' own, so only the check on the number can catch them.
	Refused(TEXT("a position that is not a number"), [](FShapeFile& File) { File.Positions[3].Y = NotANumber; }, TEXT("not a finite number"));
	Refused(TEXT("an infinite position"), [](FShapeFile& File) { File.Positions[0].X = Infinite; }, TEXT("not a finite number"));
	Refused(TEXT("bounds that are not a number"), [](FShapeFile& File) { File.Max.Z = NotANumber; }, TEXT("invalid bounds"));
	Refused(TEXT("bounds inside out"), [](FShapeFile& File) { File.Min.X = 20.0f; }, TEXT("invalid bounds"));
	Refused(TEXT("a bone that is nowhere"), [](FShapeFile& File) { File.SecondTranslation.X = NotANumber; }, TEXT("non-finite transform"));
	Refused(TEXT("a warp weight that is not a number"), [](FShapeFile& File) { File.LastWeight = NotANumber; }, TEXT("not finite"));
	Refused(TEXT("a neck position that is not a number"), [](FShapeFile& File) { File.NeckPositions[1].Z = NotANumber; }, TEXT("neck position is not finite"));
	Refused(TEXT("an infinite neck weight"), [](FShapeFile& File) { File.LastNeckWeight = Infinite; }, TEXT("not finite"));

	// Whole files that do not agree with themselves.
	Refused(TEXT("another version"), [](FShapeFile& File) { File.Version = 2; }, TEXT("newer version"));
	Refused(TEXT("an unknown flag"), [](FShapeFile& File) { File.Flags = 3; }, TEXT("flags"));
	Refused(TEXT("another shape's hash"), [](FShapeFile& File) { File.Hash = 1; }, TEXT("the file says 00000001"));
	Refused(TEXT("bytes after the end"), [](FShapeFile& File) { File.Trailing = { 0 }; }, TEXT("bytes follow its end"));
	Refused(TEXT("a warp sample past the vertices"), [](FShapeFile& File) { File.Samples[1] = 4; }, TEXT("out of range or repeated"));
	Refused(TEXT("a warp sample twice"), [](FShapeFile& File) { File.Samples[1] = 2; }, TEXT("out of range or repeated"));
	Refused(TEXT("a neck sample past the neck"), [](FShapeFile& File) { File.NeckSamples[1] = 6; }, TEXT("out of range or repeated"));
	Refused(TEXT("neck ids out of order"), [](FShapeFile& File) { File.NeckIds[1] = 4; }, TEXT("id out of range"));
	Refused(TEXT("a bone that is its own parent"), [](FShapeFile& File) { File.SecondParent = 1; }, TEXT("parent-first"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
