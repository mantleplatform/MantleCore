// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * What happened in one game frame, so a slow one can say it. The streamer and the loader add to the current frame; garbage collection is watched through the engine's own
 * delegates. At the end of each frame, one over 50 ms, or over 1.5x the middle of the last frames, logs one MANTLE_FRAME_SLOW line. Game thread only.
 */
struct MANTLERUNTIME_API FMantleFrameWork
{
	// Built.
	int64 CellsBuilt = 0;
	int64 PiecesBuilt = 0;
	int64 FarSetsBuilt = 0;
	int32 ModelBuilds = 0;
	// Released or taken down.
	int64 CellsReleased = 0;
	int64 ActorsRemoved = 0;
	int64 FarSetsReleased = 0;
	int32 RecordDrops = 0;
	// Collision.
	int64 SolidsBuilt = 0;
	int32 RebuildStarts = 0;
	int32 RebuildFinishes = 0;
	int32 CollisionCooked = 0;
	// Streaming reads.
	int32 CellFiles = 0;
	int32 Fetches = 0;
	int32 Decodes = 0;
	int32 Answers = 0;
	// Textures: full-detail swaps and the pass that decides them (the engine's own streamer is read at the end of the frame).
	int32 TextureSwaps = 0;
	double TextureDetailSeconds = 0.0;
	// Terrain chunks: builds started and finished, swapped in and out.
	int32 TerrainBuilds = 0;
	int32 TerrainSwapsIn = 0;
	int32 TerrainSwapsOut = 0;
	double TerrainSeconds = 0.0;
	// Searches for a record's name (IsRecordNamed), in the rebuild loop and while letting go, and their time.
	int32 RebuildSearches = 0;
	int32 DropSearches = 0;
	double RebuildSearchSeconds = 0.0;
	double DropSearchSeconds = 0.0;
	// Time.
	double TickSeconds = 0.0;
	double RemoveSeconds = 0.0;
	double BuildSeconds = 0.0;
	double PumpSeconds = 0.0;
	/** Where the streaming view was. */
	FVector At = FVector::ZeroVector;

	/** The frame in progress. The first call starts the watching. */
	static FMantleFrameWork& Current();
};
