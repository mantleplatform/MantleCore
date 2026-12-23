// Copyright Joshua Eger. All Rights Reserved.
#include "MantleMeshLumenData.h"
#include "MantleCookedPacking.h"
#include "MantleDistanceFieldMips.h"
#include "MantleEngineTag.h"

#include "DistanceFieldAtlas.h"
#include "MeshCardBuild.h"
#include "HAL/PlatformTime.h"
#include "Misc/EngineVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#include <atomic>

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleMeshLumenDataPrivate
{
	constexpr uint32 FormatVersion = 1;

	/** No mesh's file comes near this; a count past it is a damaged file, not a big mesh. */
	constexpr int64 MaxMipBytes = 256LL * 1024 * 1024;

	/** FMantleMeshLumenFile::GetReadCount. */
	std::atomic<int64> ReadsDone{ 0 };

	/** One card as the engine writes it: its box (five FVector3f) and its direction byte. */
	constexpr int64 CardBytes = 5 * 3 * sizeof(float) + sizeof(uint8);

	/** FMeshCardsBuildData as the engine's operator<< writes it, refusing a card count the bytes left cannot hold (the engine's array read trusts it). */
	bool ReadCards(FArchive& Ar, FMeshCardsBuildData& Cards)
	{
		Ar << Cards.Bounds << Cards.bMostlyTwoSided;
		int32 Num = 0;
		Ar << Num;
		if (Ar.IsError() || Num < 0 || static_cast<int64>(Num) * CardBytes > Ar.TotalSize() - Ar.Tell())
		{
			return false;
		}
		Cards.CardBuildData.SetNum(Num);
		for (FLumenCardBuildData& Card : Cards.CardBuildData)
		{
			Ar << Card;
		}
		return !Ar.IsError() && !Cards.ContainsNaN();
	}

	void SetReason(FString* OutReason, const FString& Reason)
	{
		if (OutReason)
		{
			*OutReason = Reason;
		}
	}
}

struct FMantlePreparedMeshLumen
{
	FString Engine;
	FString MeshTag;
	FBox3f Bounds = FBox3f(ForceInit);
	bool bMostlyTwoSided = false;
	FSparseDistanceFieldMip Mips[DistanceField::NumMips];

	/** The bytes of the mip that stays loaded (the last). */
	TArray<uint8> Resident;

	/** The bytes of the others (null when there are none to stream). */
	TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Streamed;
	FMeshCardsBuildData Cards;
	double RougherMs = 0.0;
};

FMantleMeshLumenData::FMantleMeshLumenData() = default;
FMantleMeshLumenData::~FMantleMeshLumenData() = default;
FMantleMeshLumenData::FMantleMeshLumenData(FMantleMeshLumenData&&) = default;
FMantleMeshLumenData& FMantleMeshLumenData::operator=(FMantleMeshLumenData&&) = default;

int64 FMantleMeshLumenData::GetAllocatedBytes() const
{
	int64 Bytes = 0;
	if (DistanceField)
	{
		Bytes += static_cast<int64>(DistanceField->GetResourceSizeBytes());
	}
	if (StreamedMips)
	{
		Bytes += StreamedMips->Num();
	}
	if (Cards)
	{
		Bytes += static_cast<int64>(Cards->GetResourceSizeBytes());
	}
	return Bytes;
}

FString FMantleMeshLumenFile::EngineTag()
{
	return MantleEngineTag::Current();
}

TArray<uint8> FMantleMeshLumenFile::Write(const FString& MeshTag, const FDistanceFieldVolumeData& DistanceField, const FCardRepresentationData& Cards)
{
	using namespace MantleMeshLumenDataPrivate;

	TArray<uint8> Bytes;
	if (!DistanceField.IsValid())
	{
		return Bytes;
	}
	FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
	uint8 Magic[4] = { 'M', 'L', 'D', '1' };
	Writer.Serialize(Magic, 4);
	uint32 Version = FormatVersion;
	Writer << Version;
	FString Engine = EngineTag();
	FString Mesh = MeshTag;
	Writer << Engine << Mesh;

	// One mip, the finest: the client makes the rougher ones from it (Prepare). The finest is mip 0, in the streamed bytes;
	// a field with no streamed bytes keeps its resident mip.
	FDistanceFieldVolumeData& Field = const_cast<FDistanceFieldVolumeData&>(DistanceField);
	FSparseDistanceFieldMip Mip = Field.Mips[DistanceField::NumMips - 1];
	TArray<uint8> MipBytes = Field.AlwaysLoadedMip;
	const int64 StreamedBytes = Field.StreamableMips.GetBulkDataSize();
	if (StreamedBytes > 0 && Field.Mips[0].BulkSize > 0 && static_cast<int64>(Field.Mips[0].BulkOffset) + Field.Mips[0].BulkSize <= StreamedBytes)
	{
		Mip = Field.Mips[0];
		MipBytes.Reset();
		MipBytes.Append(static_cast<const uint8*>(Field.StreamableMips.LockReadOnly()) + Mip.BulkOffset, Mip.BulkSize);
		Field.StreamableMips.Unlock();
	}
	Mip.BulkOffset = 0;
	Mip.BulkSize = MipBytes.Num();
	Writer << Field.LocalSpaceMeshBounds << Field.bMostlyTwoSided << Mip << MipBytes;
	Writer << const_cast<FCardRepresentationData&>(Cards);
	return Bytes;
}

bool FMantleMeshLumenFile::ReadHeader(const TConstArrayView<uint8> Bytes, FString& OutEngine, FString& OutMeshTag)
{
	using namespace MantleMeshLumenDataPrivate;

	OutEngine.Reset();
	OutMeshTag.Reset();
	if (Bytes.Num() < 8 || FMemory::Memcmp(Bytes.GetData(), "MLD1", 4) != 0)
	{
		return false;
	}
	const TArray<uint8> Copy(Bytes.GetData(), FMath::Min<int32>(Bytes.Num(), 4096));
	FMemoryReader Reader(Copy, /*bIsPersistent*/ true);
	Reader.Seek(4);
	uint32 Version = 0;
	Reader << Version << OutEngine << OutMeshTag;
	return !Reader.IsError() && Version == FormatVersion && !OutEngine.IsEmpty() && !OutMeshTag.IsEmpty();
}

TSharedPtr<const FMantlePreparedMeshLumen, ESPMode::ThreadSafe> FMantleMeshLumenFile::Prepare(const TConstArrayView<uint8> Bytes, FString* OutReason)
{
	using namespace MantleMeshLumenDataPrivate;

	if (Bytes.Num() < 8 || FMemory::Memcmp(Bytes.GetData(), "MLD1", 4) != 0)
	{
		SetReason(OutReason, TEXT("is not an MLD1"));
		return nullptr;
	}
	FMemoryReaderView Reader(MakeMemoryView(Bytes), /*bIsPersistent*/ true);
	Reader.Seek(4);
	uint32 Version = 0;
	Reader << Version;
	if (Version != FormatVersion)
	{
		SetReason(OutReason, FString::Printf(TEXT("is MLD1 version %u (this client reads %u)"), Version, FormatVersion));
		return nullptr;
	}
	const TSharedRef<FMantlePreparedMeshLumen, ESPMode::ThreadSafe> Out = MakeShared<FMantlePreparedMeshLumen, ESPMode::ThreadSafe>();
	Reader << Out->Engine << Out->MeshTag;
	if (Reader.IsError() || !MantleEngineTag::Matches(Out->Engine, EngineTag()))
	{
		SetReason(OutReason, FString::Printf(TEXT("was baked by engine %s (this client is %s)"), *Out->Engine, *EngineTag()));
		return nullptr;
	}

	FSparseDistanceFieldMip Fine;
	int32 FineBytes = 0;
	Reader << Out->Bounds << Out->bMostlyTwoSided << Fine << FineBytes;
	if (Reader.IsError() || Out->Bounds.ContainsNaN() || FineBytes <= 0 || FineBytes > MaxMipBytes || FineBytes > Reader.TotalSize() - Reader.Tell() || Fine.BulkSize != static_cast<uint32>(FineBytes))
	{
		SetReason(OutReason, TEXT("has a damaged distance field"));
		return nullptr;
	}
	const TConstArrayView<uint8> FineView = Bytes.Slice(static_cast<int32>(Reader.Tell()), FineBytes);
	Reader.Seek(Reader.Tell() + FineBytes);
	// The renderer uploads a mip by its brick counts and indices without looking at them, so one that does not add up must not reach it.
	if (!FMantleDistanceFieldMips::IsWellFormed(Fine, FineView))
	{
		SetReason(OutReason, TEXT("has a damaged distance field"));
		return nullptr;
	}
	if (!ReadCards(Reader, Out->Cards) || Reader.Tell() != Reader.TotalSize())
	{
		SetReason(OutReason, TEXT("is damaged"));
		return nullptr;
	}

	// Mip 0 is the finest; the last is the one the renderer always keeps loaded. The others are streamed from Streamed, where their bulk ranges are.
	const double StartedAt = FPlatformTime::Seconds();
	constexpr int32 Last = DistanceField::NumMips - 1;
	const TSharedRef<TArray<uint8>, ESPMode::ThreadSafe> Streamed = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
	Fine.BulkOffset = 0;
	Out->Mips[0] = Fine;
	bool bRougher = FMantleDistanceFieldMips::MakeRougher(Out->Bounds, Fine, FineView, Last, Out->Mips[Last], Out->Resident);
	for (int32 Index = 1; bRougher && Index < Last; ++Index)
	{
		TArray<uint8> MipBytes;
		bRougher = FMantleDistanceFieldMips::MakeRougher(Out->Bounds, Fine, FineView, Index, Out->Mips[Index], MipBytes);
		Out->Mips[Index].BulkOffset = FineBytes + Streamed->Num();
		Streamed->Append(MipBytes);
	}
	if (bRougher)
	{
		Streamed->Insert(FineView.GetData(), FineBytes, 0);
		Streamed->Shrink();
		Out->Streamed = Streamed;
	}
	else
	{
		// A field whose numbers are not the engine's own for its bounds: its finest mip stays loaded. The others describe the same field with no bytes behind them, and the renderer
		// only asks for a mip whose BulkSize is not 0.
		for (int32 Index = 0; Index <= Last; ++Index)
		{
			Out->Mips[Index] = Fine;
			Out->Mips[Index].BulkSize = Index == Last ? FineBytes : 0;
		}
		Out->Resident.Reset();
		Out->Resident.Append(FineView.GetData(), FineBytes);
	}
	Out->RougherMs = (FPlatformTime::Seconds() - StartedAt) * 1000.0;
	return Out;
}

bool FMantleMeshLumenFile::Take(const FMantlePreparedMeshLumen& Prepared, const FString& MeshTag, FMantleMeshLumenData& OutData, FString* OutReason)
{
	using namespace MantleMeshLumenDataPrivate;

	OutData = FMantleMeshLumenData();
	if (Prepared.MeshTag != MeshTag)
	{
		SetReason(OutReason, FString::Printf(TEXT("belongs to mesh %s"), *Prepared.MeshTag));
		return false;
	}
	OutData.DistanceField = MakeUnique<FDistanceFieldVolumeData>();
	OutData.DistanceField->LocalSpaceMeshBounds = Prepared.Bounds;
	OutData.DistanceField->bMostlyTwoSided = Prepared.bMostlyTwoSided;
	for (int32 Index = 0; Index < DistanceField::NumMips; ++Index)
	{
		OutData.DistanceField->Mips[Index] = Prepared.Mips[Index];
	}
	OutData.DistanceField->AlwaysLoadedMip = Prepared.Resident;
	OutData.StreamedMips = Prepared.Streamed;
	OutData.Cards = MakeUnique<FCardRepresentationData>();
	OutData.Cards->MeshCardsBuildData = Prepared.Cards;
	++ReadsDone;
	return true;
}

bool FMantleMeshLumenFile::Read(const TConstArrayView<uint8> Bytes, const FString& MeshTag, FMantleMeshLumenData& OutData, FString* OutReason)
{
	OutData = FMantleMeshLumenData();
	const TSharedPtr<const FMantlePreparedMeshLumen, ESPMode::ThreadSafe> Prepared = Prepare(Bytes, OutReason);
	return Prepared.IsValid() && Take(*Prepared, MeshTag, OutData, OutReason);
}

FString FMantleMeshLumenFile::Describe(const FMantlePreparedMeshLumen& Prepared)
{
	return FString::Printf(TEXT("MLD1, engine %s, %.1f KB of distance field loaded, %.1f KB streamed near the camera, rougher mips made in %.1f ms"), *Prepared.Engine,
		Prepared.Resident.Num() / 1024.0, Prepared.Streamed.IsValid() ? Prepared.Streamed->Num() / 1024.0 : 0.0, Prepared.RougherMs);
}

bool FMantleMeshLumenFile::Unpack(const TConstArrayView<uint8> Bytes, TArray<uint8>& Out, FString* OutReason)
{
	return MantleCookedPacking::UnpackEnvelope(Bytes, "MLD3", MaxBytes, Out, OutReason);
}

bool FMantleMeshLumenFile::IsPacked(const TConstArrayView<uint8> Bytes)
{
	return MantleCookedPacking::HasMagic(Bytes, "MLD3");
}

int64 FMantleMeshLumenFile::GetReadCount()
{
	using namespace MantleMeshLumenDataPrivate;

	return ReadsDone.load();
}
