// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FCardRepresentationData;
class FDistanceFieldVolumeData;

/** A Lumen file read and made ready off the game thread (FMantleMeshLumenFile::Prepare). */
struct FMantlePreparedMeshLumen;

/**
 * #149: a place mesh's Lumen data, the mesh distance field and the Lumen card representation the
 * editor's MeshUtilities bakes (GenerateSignedDistanceFieldVolumeData, GenerateCardRepresentationData).
 * A runtime-built mesh has neither, and a cooked client cannot make them (both builders are editor only),
 * so the plugin bakes them at publish from the cooked mesh it ships and the client attaches them to LOD0.
 */
struct MANTLERUNTIME_API FMantleMeshLumenData
{
	TUniquePtr<FDistanceFieldVolumeData> DistanceField;
	TUniquePtr<FCardRepresentationData> Cards;

	/** The bytes of the mips the distance field streams (what their bulk ranges are in), shared by every mesh made from the file; null when it streams none. */
	TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> StreamedMips;

	FMantleMeshLumenData();
	~FMantleMeshLumenData();
	FMantleMeshLumenData(FMantleMeshLumenData&&);
	FMantleMeshLumenData& operator=(FMantleMeshLumenData&&);

	/** What it holds in memory (the streamed mips included). */
	int64 GetAllocatedBytes() const;
};

/**
 * MLD1, the optional side file of one cooked mesh:
 *   "MLD1", uint32 format version (1),
 *   FString engine tag (FMantleMeshLumenFile::EngineTag: the engine's serialized layout is the format, so the
 *     release of the editor that baked it must be one the client reads (MantleEngineTag::Matches), the changelist aside),
 *   FString the mesh tag: the hash of the mesh upload it was baked from ("sha256:<hex>", the place file's assets[].hash),
 *   the distance field: local bounds, bMostlyTwoSided, its finest mip (FSparseDistanceFieldMip) and that mip's
 *     bytes. The client makes the two rougher mips from it (FMantleDistanceFieldMips): the roughest is always
 *     loaded, and the renderer streams the other two in near the camera (FMantleDistanceFieldSource),
 *   the card representation (FCardRepresentationData's own operator<<).
 * Anything else, a different engine or another mesh's file, reads as "not present": the mesh builds without.
 *
 * The plugin uploads the MLD1; the backend stores it as MLD3 (#189 step 5a), the MLD1 in an Oodle Kraken
 * envelope (MantleCookedPacking.h), which a place unpacks in its decode task (Unpack). Read and ReadHeader read
 * the MLD1.
 */
class MANTLERUNTIME_API FMantleMeshLumenFile
{
public:
	/** The engine release the file's layout belongs to ("5.8.3", see MantleEngineTag: the changelist is not part of it). */
	static FString EngineTag();

	/** The file for the mesh MeshTag names. Empty when the distance field is not valid (a mesh too thin or empty to have one). */
	static TArray<uint8> Write(const FString& MeshTag, const FDistanceFieldVolumeData& DistanceField, const FCardRepresentationData& Cards);

	/**
	 * Reads an MLD1 whole and makes the distance field's rougher mips: too long for the game thread, so a place does it in its decode task. Null, with the reason, when Bytes is
	 * not an MLD1 from this engine or is damaged. Any thread.
	 */
	static TSharedPtr<const FMantlePreparedMeshLumen, ESPMode::ThreadSafe> Prepare(TConstArrayView<uint8> Bytes, FString* OutReason = nullptr);

	/** One mesh's own copy of what Prepare made (the streamed mips are shared). False, with the reason, when it is another mesh's. Any thread. */
	static bool Take(const FMantlePreparedMeshLumen& Prepared, const FString& MeshTag, FMantleMeshLumenData& OutData, FString* OutReason = nullptr);

	/** Prepare and Take. False, with the reason, when Bytes is not an MLD1 for MeshTag's mesh from this engine (an MLD3 is Unpacked first). Any thread. */
	static bool Read(TConstArrayView<uint8> Bytes, const FString& MeshTag, FMantleMeshLumenData& OutData, FString* OutReason = nullptr);

	/**
	 * #189: an MLD3's MLD1, unpacked into Out (any thread: a place unpacks it in its decode task, then Prepares it). False, with the reason and Out empty, when Bytes is not an MLD3 that unpacks to at most MaxBytes.
	 */
	static bool Unpack(TConstArrayView<uint8> Bytes, TArray<uint8>& Out, FString* OutReason = nullptr);

	/** True when Bytes start as an MLD3. */
	static bool IsPacked(TConstArrayView<uint8> Bytes);

	/** For tests: how many Takes (so Reads) succeeded in this process. */
	static int64 GetReadCount();

	/**
	 * The header alone: the engine tag and the mesh tag. False when Bytes does not start as an MLD1 of this format
	 * version. What a publish checks before it uploads, and what the place file's lumen entry repeats.
	 */
	static bool ReadHeader(TConstArrayView<uint8> Bytes, FString& OutEngine, FString& OutMeshTag);

	/** The most an MLD1 may be: what the API accepts for an upload of kind "lumen" (backend lumen.MaxBytes). */
	static constexpr int64 MaxBytes = 8LL * 1024 * 1024;

	/** For the log: the engine that baked it, what stays loaded, what is streamed, and how long the rougher mips took to make. */
	static FString Describe(const FMantlePreparedMeshLumen& Prepared);
};
