// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "IO/IoChunkId.h"

class FDistanceFieldVolumeData;
class UStaticMesh;

/** What the source has done since the process began. */
struct FMantleDistanceFieldStats
{
	/** Mips handed to the engine, and their bytes. */
	int64 Served = 0;
	int64 BytesServed = 0;

	/** Reads of a field this source no longer holds, or past its end: answered with an empty field. */
	int64 Refused = 0;

	/** Fields held now, and their bytes (in ordinary memory, not on the card). */
	int32 Fields = 0;
	int64 BytesHeld = 0;
};

/**
 * Where the engine streams the finer distance field mips of a place's meshes from. The renderer reads a streamed mip through the I/O dispatcher by (chunk, offset, size) and never from
 * memory (FDistanceFieldSceneData::AsyncUpdate), and a mesh made at runtime has no package, so this is a backend of that dispatcher, as FMantleNanitePageSource is for the Nanite pages.
 * The bytes are already in memory (the unpacked Lumen file), so a read is a copy.
 *
 * The renderer does not look at whether a read worked: it uploads what is in the buffer. So a read this source cannot answer is filled with 0xFF, which is a field with no bricks.
 */
class FMantleDistanceFieldSource
{
public:
	using FBytes = TSharedRef<const TArray<uint8>, ESPMode::ThreadSafe>;
	struct FState;

	static FMantleDistanceFieldSource& Get();

	/**
	 * Makes Field's StreamableMips read from Bytes, which its mips' bulk ranges are in, for as long as Mesh lives. Game thread, before the mesh's render resources are made. An editor
	 * build's renderer reads the bulk data itself, so there it is given the bytes instead.
	 */
	void Attach(FDistanceFieldVolumeData& Field, const FBytes& Bytes, UStaticMesh* Mesh);

	/** Holds Bytes for Mesh and returns the chunk id that reads them. Mounts the backend on the first call. Game thread. */
	FIoChunkId Register(const FBytes& Bytes, UStaticMesh* Mesh);

	/** Drops the fields whose mesh was already gone at the last Prune (so one still being drawn out is never cut off). Returns how many. Game thread; also runs every few seconds. */
	int32 Prune();

	FMantleDistanceFieldStats GetStats() const;

private:
	FMantleDistanceFieldSource();

	TSharedRef<FState, ESPMode::ThreadSafe> State;
};
