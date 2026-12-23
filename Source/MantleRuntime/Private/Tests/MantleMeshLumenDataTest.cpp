// Copyright Joshua Eger. All Rights Reserved.
#include "DistanceFieldAtlas.h"
#include "Engine/StaticMesh.h"
#include "MantleDistanceFieldMips.h"
#include "MantleDistanceFieldRefresh.h"
#include "MantleDistanceFieldSource.h"
#include "MantleMeshLumenData.h"
#include "MeshCardBuild.h"

#include "HAL/PlatformProcess.h"
#include "IO/IoDispatcher.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// #149: the MLD1 side file reads back what was written, for its own mesh only, and anything else reads as "not
// present". The bake itself is editor only (MeshUtilities); this builds a small field by hand.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleMeshLumenDataTestPrivate
{
	constexpr int32 Unique = DistanceField::UniqueDataBrickSize;
	constexpr int32 Side = DistanceField::BrickSize;
	constexpr int32 BrickBytes = Side * Side * Side;

	/** The distance to the surface of a shape at a point, negative inside it. */
	using FShape = TFunctionRef<float(const FVector3f&)>;

	/** One mip of Shape as the engine builds it: each sample measured from the shape itself, and one deeper than half the band counted as outside, as the engine's rays have it behind a wall. */
	TArray<uint8> MeasureMip(const FBox3f& Bounds, const FIntVector& Dimensions, const FShape Shape, FSparseDistanceFieldMip& OutMip)
	{
		OutMip = FSparseDistanceFieldMip();
		FMantleDistanceFieldMips::SetMipNumbers(Bounds, Dimensions, OutMip);
		const float LocalToVolume = 1.0f / Bounds.GetExtent().GetMax();
		const FBox3f Volume = Bounds.ExpandBy(Bounds.GetSize() / FVector3f(Dimensions * Unique - FIntVector(2)));
		const FVector3f Voxel = Volume.GetSize() / FVector3f(Dimensions * Unique);
		TArray<uint32> Index;
		TArray<uint8> Bricks;
		for (int32 Z = 0; Z < Dimensions.Z; ++Z)
		{
			for (int32 Y = 0; Y < Dimensions.Y; ++Y)
			{
				for (int32 X = 0; X < Dimensions.X; ++X)
				{
					uint8 Brick[BrickBytes];
					uint8 Lowest = 255;
					uint8 Highest = 0;
					for (int32 Sample = 0; Sample < BrickBytes; ++Sample)
					{
						const FVector3f Grid(static_cast<float>(X * Unique + Sample % Side), static_cast<float>(Y * Unique + Sample / Side % Side), static_cast<float>(Z * Unique + Sample / (Side * Side)));
						const float Signed = Shape(Volume.Min + Grid * Voxel) * LocalToVolume;
						const float Distance = Signed < 0.25f * -OutMip.DistanceFieldToVolumeScaleBias.X ? -Signed : Signed;
						const float Stored = (Distance - OutMip.DistanceFieldToVolumeScaleBias.Y) / OutMip.DistanceFieldToVolumeScaleBias.X;
						Brick[Sample] = static_cast<uint8>(FMath::Clamp(FMath::FloorToInt(Stored * 255.0f + 0.5f), 0, 255));
						Lowest = FMath::Min(Lowest, Brick[Sample]);
						Highest = FMath::Max(Highest, Brick[Sample]);
					}
					const bool bKept = Lowest < 255 && Highest > 0;
					Index.Add(bKept ? OutMip.NumDistanceFieldBricks++ : DistanceField::InvalidBrickIndex);
					if (bKept)
					{
						Bricks.Append(Brick, BrickBytes);
					}
				}
			}
		}
		TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Index.GetData()), Index.Num() * sizeof(uint32));
		Bytes.Append(Bricks);
		OutMip.BulkSize = Bytes.Num();
		return Bytes;
	}

	/** A 100 cm ball's field with its finest mip measured, as a publish bakes it: what Write takes. */
	void MakeBallField(FDistanceFieldVolumeData& Field)
	{
		Field.LocalSpaceMeshBounds = FBox3f(FVector3f(-50.0f), FVector3f(50.0f));
		const TArray<uint8> Bytes = MeasureMip(Field.LocalSpaceMeshBounds, FIntVector(5, 5, 5), [](const FVector3f& At) { return At.Size() - 45.0f; }, Field.Mips[0]);
		// Not at the start, so a reader that forgets the offset is caught.
		Field.Mips[0].BulkOffset = 16;
		Field.StreamableMips.Lock(LOCK_READ_WRITE);
		uint8* const Streamed = static_cast<uint8*>(Field.StreamableMips.Realloc(Bytes.Num() + 16));
		FMemory::Memset(Streamed, 0x11, 16);
		FMemory::Memcpy(Streamed + 16, Bytes.GetData(), Bytes.Num());
		Field.StreamableMips.Unlock();
	}

	/**
	 * The largest and the mean difference of two mips' distances (without their signs), in hundredths of the band they store, and how many samples nearer the surface than 0.4 of the band
	 * are on the wrong side of it. Only samples either keeps count.
	 */
	void Compare(const FSparseDistanceFieldMip& MipA, const TConstArrayView<uint8> A, const FSparseDistanceFieldMip& MipB, const TConstArrayView<uint8> B, float& OutWorst, float& OutMean, int32& OutWrongSide)
	{
		const int32 Cells = MipA.IndirectionDimensions.X * MipA.IndirectionDimensions.Y * MipA.IndirectionDimensions.Z;
		double Sum = 0.0;
		int64 Count = 0;
		OutWorst = 0.0f;
		OutWrongSide = 0;
		const auto Read = [Cells](const TConstArrayView<uint8> Bytes, const int32 Cell, const int32 Sample)
		{
			// A brick that is not kept is past the band, outside.
			const uint32 Brick = reinterpret_cast<const uint32*>(Bytes.GetData())[Cell];
			return Brick == DistanceField::InvalidBrickIndex ? 100.0f : Bytes[Cells * sizeof(uint32) + Brick * BrickBytes + Sample] / 127.5f * 100.0f - 100.0f;
		};
		for (int32 Cell = 0; Cell < Cells; ++Cell)
		{
			for (int32 Sample = 0; Sample < BrickBytes; ++Sample)
			{
				const float ValueA = Read(A, Cell, Sample);
				const float ValueB = Read(B, Cell, Sample);
				if (ValueA == 100.0f && ValueB == 100.0f)
				{
					continue;
				}
				const float Difference = FMath::Abs(FMath::Abs(ValueA) - FMath::Abs(ValueB));
				OutWorst = FMath::Max(OutWorst, Difference);
				Sum += Difference;
				++Count;
				OutWrongSide += FMath::Abs(ValueA) < 40.0f && ValueA * ValueB < 0.0f && FMath::Abs(ValueA - ValueB) > 8.0f ? 1 : 0;
			}
		}
		OutMean = Count > 0 ? static_cast<float>(Sum / Count) : 0.0f;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleDistanceFieldRefreshTest,
	"Mantle.Runtime.StaticMesh.DistanceFieldRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FMantleDistanceFieldRefreshTest::RunTest(const FString& Parameters)
{
	// Steps of 0.25 s for Seconds, the camera moving at Speed (m/s); mips stream in for the first StreamSeconds. Returns when the first refresh came (-1: none) and how many.
	const auto Run = [](FMantleDistanceFieldRefresh& Refresh, double& Now, FVector& Camera, int64& Served, const double Seconds, const double Speed, const double StreamSeconds, int32& OutCount)
	{
		double First = -1.0;
		OutCount = 0;
		for (double At = 0.25; At <= Seconds; At += 0.25)
		{
			Now += 0.25;
			Camera.X += Speed * 25.0;
			Served += At <= StreamSeconds ? 3 : 0;
			if (Refresh.Step(Now, Camera, Served))
			{
				First = First < 0.0 ? At : First;
				++OutCount;
			}
		}
		return First;
	};
	FMantleDistanceFieldRefresh Refresh;
	double Now = 100.0;
	FVector Camera(5.0e6, 0.0, 0.0);
	int64 Served = 0;
	int32 Count = 0;
	Run(Refresh, Now, Camera, Served, 30.0, 0.0, 10.0, Count);
	TestEqual(TEXT("Standing, with fields streaming in, refreshes nothing"), Count, 0);
	Run(Refresh, Now, Camera, Served, 60.0, 40.0, 60.0, Count);
	TestEqual(TEXT("Nor does driving at 40 m/s"), Count, 0);

	Camera.Y += 13000.0;
	const double Jump = Run(Refresh, Now, Camera, Served, 30.0, 0.0, 2.0, Count);
	TestEqual(TEXT("A jump refreshes once"), Count, 1);
	TestTrue(*FString::Printf(TEXT("after the mips are in (%.2f s)"), Jump), Jump >= 2.5 && Jump <= 3.0);

	Camera.Y += 13000.0;
	const double Endless = Run(Refresh, Now, Camera, Served, 30.0, 0.0, 30.0, Count);
	TestEqual(TEXT("A jump into a place that streams without end refreshes once"), Count, 1);
	TestTrue(*FString::Printf(TEXT("after five seconds (%.2f s)"), Endless), Endless >= 5.0 && Endless <= 5.5);

	Run(Refresh, Now, Camera, Served, 20.0, 120.0, 20.0, Count);
	TestEqual(TEXT("Flying at 120 m/s refreshes nothing on the way"), Count, 0);
	Run(Refresh, Now, Camera, Served, 10.0, 5.0, 1.0, Count);
	TestEqual(TEXT("and once after slowing down"), Count, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleDistanceFieldRougherMipsTest,
	"Mantle.Runtime.StaticMesh.DistanceFieldRougherMips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleDistanceFieldRougherMipsTest::RunTest(const FString& Parameters)
{
	using namespace MantleMeshLumenDataTestPrivate;

	// The rougher mips made from the finest one are the ones measured from the shape, within a few hundredths of the band, and never on the wrong side of the surface.
	const auto Ball = [](const FVector3f& At) { return At.Size() - 180.0f; };
	const auto Block = [](const FVector3f& At)
	{
		const FVector3f Out = At.GetAbs() - FVector3f(390.0f, 190.0f, 90.0f);
		return FVector3f::Max(Out, FVector3f::ZeroVector).Size() + FMath::Min(Out.GetMax(), 0.0f);
	};
	// A room: a hollow block with walls 30 cm thick, so there is a far outside, a far inside and something solid between.
	const auto Room = [](const FVector3f& At)
	{
		const FVector3f Out = At.GetAbs() - FVector3f(375.0f, 375.0f, 285.0f);
		return FMath::Abs(FVector3f::Max(Out, FVector3f::ZeroVector).Size() + FMath::Min(Out.GetMax(), 0.0f)) - 15.0f;
	};
	struct FCase
	{
		const TCHAR* Name;
		FBox3f Bounds;
		FIntVector Dimensions;
		TFunction<float(const FVector3f&)> Shape;
	};
	const FCase Cases[] = {
		{ TEXT("ball"), FBox3f(FVector3f(-200.0f), FVector3f(200.0f)), FIntVector(12, 12, 12), Ball },
		{ TEXT("block"), FBox3f(FVector3f(-400.0f, -200.0f, -100.0f), FVector3f(400.0f, 200.0f, 100.0f)), FIntVector(18, 9, 5), Block },
		{ TEXT("room"), FBox3f(FVector3f(-390.0f, -390.0f, -300.0f), FVector3f(390.0f, 390.0f, 300.0f)), FIntVector(18, 18, 14), Room } };
	for (const FCase& Case : Cases)
	{
		FSparseDistanceFieldMip Fine;
		const TArray<uint8> FineBytes = MeasureMip(Case.Bounds, Case.Dimensions, Case.Shape, Fine);
		for (int32 MipIndex = 1; MipIndex < DistanceField::NumMips; ++MipIndex)
		{
			const FIntVector Dimensions(FMath::DivideAndRoundUp(Case.Dimensions.X, 1 << MipIndex), FMath::DivideAndRoundUp(Case.Dimensions.Y, 1 << MipIndex), FMath::DivideAndRoundUp(Case.Dimensions.Z, 1 << MipIndex));
			FSparseDistanceFieldMip Measured;
			const TArray<uint8> MeasuredBytes = MeasureMip(Case.Bounds, Dimensions, Case.Shape, Measured);
			FSparseDistanceFieldMip Made;
			TArray<uint8> MadeBytes;
			if (!TestTrue(*FString::Printf(TEXT("%s mip %d is made"), Case.Name, MipIndex), FMantleDistanceFieldMips::MakeRougher(Case.Bounds, Fine, FineBytes, MipIndex, Made, MadeBytes)))
			{
				continue;
			}
			TestEqual(TEXT("its grid is the engine's"), Made.IndirectionDimensions, Dimensions);
			TestTrue(TEXT("it is laid out as the renderer reads it"), FMantleDistanceFieldMips::IsWellFormed(Made, MadeBytes) && Made.BulkSize == static_cast<uint32>(MadeBytes.Num()));
			float Worst = 0.0f;
			float Mean = 0.0f;
			int32 WrongSide = 0;
			Compare(Measured, MeasuredBytes, Made, MadeBytes, Worst, Mean, WrongSide);
			AddInfo(FString::Printf(TEXT("%s mip %d: %d bricks made, %d measured (finest %d); difference %.2f%% of the band mean, %.2f%% worst, %d samples on the wrong side"),
				Case.Name, MipIndex, Made.NumDistanceFieldBricks, Measured.NumDistanceFieldBricks, Fine.NumDistanceFieldBricks, Mean, Worst, WrongSide));
			TestTrue(*FString::Printf(TEXT("%s mip %d: the mean difference is small (%.2f%%)"), Case.Name, MipIndex, Mean), Mean < 1.5f);
			TestTrue(*FString::Printf(TEXT("%s mip %d: the worst difference is small (%.2f%%)"), Case.Name, MipIndex, Worst), Worst < 12.0f);
			TestEqual(*FString::Printf(TEXT("%s mip %d: nothing is on the wrong side"), Case.Name, MipIndex), WrongSide, 0);
		}
	}

	// A mesh of one brick has the same mip three times, as the engine's has.
	FSparseDistanceFieldMip Small;
	const FBox3f SmallBounds(FVector3f(-10.0f), FVector3f(10.0f));
	TArray<uint8> SmallBytes = MeasureMip(SmallBounds, FIntVector(1, 1, 1), [](const FVector3f& At) { return At.Size() - 8.0f; }, Small);
	FSparseDistanceFieldMip Made;
	TArray<uint8> MadeBytes;
	TestTrue(TEXT("one brick stays one brick"), FMantleDistanceFieldMips::MakeRougher(SmallBounds, Small, SmallBytes, 2, Made, MadeBytes) && MadeBytes == SmallBytes);

	// What does not add up is refused, not read past its end.
	TestFalse(TEXT("a cut mip"), FMantleDistanceFieldMips::IsWellFormed(Small, TConstArrayView<uint8>(SmallBytes).LeftChop(1)));
	reinterpret_cast<uint32*>(SmallBytes.GetData())[0] = 7;
	TestFalse(TEXT("an index past the bricks"), FMantleDistanceFieldMips::IsWellFormed(Small, SmallBytes));
	TestFalse(TEXT("makes nothing"), FMantleDistanceFieldMips::MakeRougher(SmallBounds, Small, SmallBytes, 1, Made, MadeBytes));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleDistanceFieldSourceTest,
	"Mantle.Runtime.StaticMesh.DistanceFieldSource",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleDistanceFieldSourceTest::RunTest(const FString& Parameters)
{
	// The renderer reads a streamed mip through the I/O dispatcher into its own buffer, and uploads what is there whether or not the read worked.
	FMantleDistanceFieldSource& Source = FMantleDistanceFieldSource::Get();
	const TSharedRef<TArray<uint8>, ESPMode::ThreadSafe> Bytes = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
	for (int32 Index = 0; Index < 4096; ++Index)
	{
		Bytes->Add(static_cast<uint8>(Index * 7 + Index / 256));
	}
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage());
	const FIoChunkId ChunkId = Source.Register(Bytes, Mesh);
	const FMantleDistanceFieldStats Before = Source.GetStats();

	const auto Read = [this](const FIoChunkId& Id, const uint64 Offset, const uint64 Size, TArray<uint8>& Out)
	{
		Out.Init(0x5A, Size);
		FIoReadOptions Options(Offset, Size);
		Options.SetTargetVa(Out.GetData());
		FIoBatch Batch;
		FIoRequest Request = Batch.Read(Id, Options, IoDispatcherPriority_Low);
		Batch.Issue();
		const double Limit = FPlatformTime::Seconds() + 10.0;
		while (!Request.Status().IsCompleted() && FPlatformTime::Seconds() < Limit)
		{
			FPlatformProcess::Sleep(0.001f);
		}
		TestTrue(TEXT("the read finishes"), Request.Status().IsCompleted());
		return Request.Status().IsOk();
	};
	TArray<uint8> Out;
	TestTrue(TEXT("a range inside is read"), Read(ChunkId, 1000, 2000, Out));
	TestTrue(TEXT("as it is held"), FMemory::Memcmp(Out.GetData(), Bytes->GetData() + 1000, 2000) == 0);
	TArray<uint8> Empty;
	Empty.Init(0xFF, 2000);
	TestFalse(TEXT("a range past the end fails"), Read(ChunkId, 3000, 2000, Out));
	TestTrue(TEXT("and reads as an empty field"), Out == Empty);

	Source.Prune();
	TestTrue(TEXT("a living mesh's field is kept"), Read(ChunkId, 0, 4096, Out) && Out == *Bytes);
	Mesh->MarkAsGarbage();
	Source.Prune();
	TestTrue(TEXT("one that just went is still answered"), Read(ChunkId, 0, 4096, Out) && Out == *Bytes);
	TestTrue(TEXT("and is dropped at the next look"), Source.Prune() >= 1);
	TestFalse(TEXT("then its reads fail"), Read(ChunkId, 0, 2000, Out));
	TestTrue(TEXT("as an empty field"), Out == Empty);
	const FMantleDistanceFieldStats After = Source.GetStats();
	TestEqual(TEXT("reads answered"), After.Served - Before.Served, 3ll);
	TestEqual(TEXT("reads refused"), After.Refused - Before.Refused, 2ll);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMeshLumenFileTest,
	"Mantle.Runtime.StaticMesh.LumenFile",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMeshLumenFileTest::RunTest(const FString& Parameters)
{
	const FString Mesh = TEXT("sha256:") + FString::ChrN(64, TEXT('a'));
	const FString Other = TEXT("sha256:") + FString::ChrN(64, TEXT('b'));

	FDistanceFieldVolumeData Field;
	MantleMeshLumenDataTestPrivate::MakeBallField(Field);
	Field.bMostlyTwoSided = true;
	FCardRepresentationData Cards;
	Cards.MeshCardsBuildData.Bounds = FBox(FVector(-50.0), FVector(50.0));
	Cards.MeshCardsBuildData.CardBuildData.AddDefaulted(2);
	for (FLumenCardBuildData& Card : Cards.MeshCardsBuildData.CardBuildData)
	{
		// The engine leaves a default card's box unset.
		Card.OBB.Reset();
		Card.AxisAlignedDirectionIndex = 0;
	}

	const TArray<uint8> File = FMantleMeshLumenFile::Write(Mesh, Field, Cards);
	TestTrue(TEXT("a valid field writes a file"), File.Num() > 0);

	FMantleMeshLumenData Read;
	FString Reason;
	if (!TestTrue(TEXT("its own mesh reads it"), FMantleMeshLumenFile::Read(File, Mesh, Read, &Reason)))
	{
		AddInfo(Reason);
		return false;
	}
	TestEqual(TEXT("bounds"), Read.DistanceField->LocalSpaceMeshBounds, Field.LocalSpaceMeshBounds);
	TestTrue(TEXT("two-sided"), Read.DistanceField->bMostlyTwoSided);
	// The roughest mip is the resident one, and the finest and the one between are streamed from one block of bytes.
	constexpr int32 Last = DistanceField::NumMips - 1;
	const FDistanceFieldVolumeData& Got = *Read.DistanceField;
	TestEqual(TEXT("the finest mip's grid"), Got.Mips[0].IndirectionDimensions, FIntVector(5, 5, 5));
	TestEqual(TEXT("the resident mip's grid"), Got.Mips[Last].IndirectionDimensions, FIntVector(2, 2, 2));
	TestTrue(TEXT("the resident mip is whole"), FMantleDistanceFieldMips::IsWellFormed(Got.Mips[Last], Got.AlwaysLoadedMip) && Got.Mips[Last].BulkSize == static_cast<uint32>(Got.AlwaysLoadedMip.Num()));
	TestTrue(TEXT("and far smaller than the finest"), Got.Mips[Last].NumDistanceFieldBricks * 4 < Got.Mips[0].NumDistanceFieldBricks);
	if (TestTrue(TEXT("the others are streamed"), Read.StreamedMips.IsValid()))
	{
		for (int32 Index = 0; Index < Last; ++Index)
		{
			const FSparseDistanceFieldMip& Mip = Got.Mips[Index];
			TestTrue(*FString::Printf(TEXT("mip %d's range is in them and whole"), Index), static_cast<int64>(Mip.BulkOffset) + Mip.BulkSize <= Read.StreamedMips->Num()
				&& FMantleDistanceFieldMips::IsWellFormed(Mip, TConstArrayView<uint8>(*Read.StreamedMips).Slice(Mip.BulkOffset, Mip.BulkSize)));
		}
		TestTrue(TEXT("the finest is as it was baked"), FMemory::Memcmp(Read.StreamedMips->GetData() + Got.Mips[0].BulkOffset,
			static_cast<const uint8*>(Field.StreamableMips.LockReadOnly()) + 16, Got.Mips[0].BulkSize) == 0);
		Field.StreamableMips.Unlock();
	}
	TestTrue(TEXT("still a valid field"), Read.DistanceField->IsValid());
	TestEqual(TEXT("cards"), Read.Cards->MeshCardsBuildData.CardBuildData.Num(), 2);

	TestFalse(TEXT("another mesh's file is not present"), FMantleMeshLumenFile::Read(File, Other, Read, &Reason));
	TestFalse(TEXT("nothing is left behind"), Read.DistanceField.IsValid() || Read.Cards.IsValid());
	TArray<uint8> Cut = File;
	Cut.SetNum(Cut.Num() - 5);
	TestFalse(TEXT("a cut file is not present"), FMantleMeshLumenFile::Read(Cut, Mesh, Read, &Reason));
	TArray<uint8> Engine = File;
	Engine[12] ^= 0x01; // inside the engine tag's characters (after magic, version and the string's length)
	TestFalse(TEXT("another engine's file is not present"), FMantleMeshLumenFile::Read(Engine, Mesh, Read, &Reason));
	// This engine is a 5.8 patch of the checked family (MantleEngineTag.cpp), so byte 16 is its patch digit.
	Engine = File;
	Engine[16] = FMantleMeshLumenFile::EngineTag().EndsWith(TEXT(".4")) ? '0' : '4';
	TestTrue(TEXT("a file another patch of the family baked reads"), FMantleMeshLumenFile::Read(Engine, Mesh, Read, &Reason));
	Engine[16] = '9';
	TestFalse(TEXT("an unchecked patch's file is not present"), FMantleMeshLumenFile::Read(Engine, Mesh, Read, &Reason));
	TestFalse(TEXT("an empty file is not present"), FMantleMeshLumenFile::Read(TArray<uint8>(), Mesh, Read, &Reason));

	// A field whose numbers are not the engine's for its bounds has its finest mip loaded and nothing to stream, as every field had before the rougher mips were made.
	FDistanceFieldVolumeData Odd;
	MantleMeshLumenDataTestPrivate::MakeBallField(Odd);
	Odd.Mips[0].DistanceFieldToVolumeScaleBias.X *= 2.0f;
	TestTrue(TEXT("an odd field reads"), FMantleMeshLumenFile::Read(FMantleMeshLumenFile::Write(Mesh, Odd, Cards), Mesh, Read, &Reason));
	TestTrue(TEXT("with its finest mip loaded"), Read.DistanceField.IsValid() && !Read.StreamedMips.IsValid() && Read.DistanceField->Mips[0].BulkSize == 0
		&& Read.DistanceField->AlwaysLoadedMip.Num() == static_cast<int32>(Odd.Mips[0].BulkSize));
	Odd.Mips[0].NumDistanceFieldBricks += 1;
	TestFalse(TEXT("one whose bricks do not add up is not present"), FMantleMeshLumenFile::Read(FMantleMeshLumenFile::Write(Mesh, Odd, Cards), Mesh, Read, &Reason));

	// A card count the file cannot hold is refused before anything is allocated for it: with no cards, the count is the last 4 bytes.
	const FCardRepresentationData NoCards;
	TArray<uint8> Huge = FMantleMeshLumenFile::Write(Mesh, Field, NoCards);
	const int32 HugeCount = MAX_int32;
	FMemory::Memcpy(Huge.GetData() + Huge.Num() - sizeof(int32), &HugeCount, sizeof(int32));
	TestFalse(TEXT("a huge card count is not present"), FMantleMeshLumenFile::Read(Huge, Mesh, Read, &Reason));

	FCardRepresentationData BadCards;
	BadCards.MeshCardsBuildData = Cards.MeshCardsBuildData;
	BadCards.MeshCardsBuildData.Bounds.Max.X = FMath::Sqrt(-1.0f);
	TestFalse(TEXT("card bounds that are not numbers are not present"), FMantleMeshLumenFile::Read(FMantleMeshLumenFile::Write(Mesh, Field, BadCards), Mesh, Read, &Reason));

	FDistanceFieldVolumeData Empty;
	TestEqual(TEXT("a mesh with no field gets no file"), FMantleMeshLumenFile::Write(Mesh, Empty, Cards).Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
