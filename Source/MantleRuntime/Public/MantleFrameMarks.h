// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * Holds one kind of log line to PerMinute in any 60 seconds, and counts what it held back so the next line written can say it.
 */
struct MANTLERUNTIME_API FMantleLogLimit
{
	static constexpr int32 PerMinute = 20;

	/** Whether a line wanted at Now (seconds) is written; OutHeldBack is then how many were held back since the last one written. */
	bool Take(double Now, int32& OutHeldBack);

private:
	/** When the last PerMinute lines were written, oldest at Next. */
	double Written[PerMinute] = {};
	int32 Count = 0;
	int32 Next = 0;
	int32 Held = 0;
};

/** The ground markers' two limited kinds of line. */
enum class EMantleGroundLine : uint8 { Wait, Ready };

/** Each kind of ground marker line has a limit of its own; with everything wanted there is none, and a process that draws nothing writes none. */
struct MANTLERUNTIME_API FMantleGroundLineLimit
{
	bool Take(EMantleGroundLine Kind, double Now, bool bEverything, bool bDraws, int32& OutHeldBack);

private:
	FMantleLogLimit Limits[2];
};

/**
 * What happened in one game frame, so a slow one can say it. The streamer and the loader add to the current frame; garbage collection is watched through the engine's own
 * delegates. At the end of each frame, one over 50 ms logs one MANTLE_FRAME_SLOW line, at most FMantleLogLimit::PerMinute a minute. With -MantleFrameMarksAll (our test runs) a
 * frame over 1.5x the middle of the last frames logs one too, with no limit. A process that draws nothing (the dedicated server) never logs it. Game thread only.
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
	int32 SolidStarts = 0;
	int32 SolidAttaches = 0;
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
	// Time.
	double TickSeconds = 0.0;
	double RemoveSeconds = 0.0;
	double BuildSeconds = 0.0;
	double PumpSeconds = 0.0;
	/** Where the streaming view was. */
	FVector At = FVector::ZeroVector;

	/** The frame in progress. The first call starts the watching. */
	static FMantleFrameWork& Current();

	/**
	 * Whether a loading step that took Seconds (already past the caller's own threshold) writes its MANTLE_PLACE_ASSETS_PUMP line, under the same rules as a frame:
	 * over 50 ms and limited, or every one with -MantleFrameMarksAll. OutHeldBack as in FMantleLogLimit::Take.
	 */
	static bool TakeLoadingLine(double Seconds, int32& OutHeldBack);

	/** -MantleFrameMarksAll (our test runs). */
	static bool MarksAll();

	/** Whether this process writes a ground marker line of Kind now (FMantleGroundLineLimit). */
	static bool TakeGroundLine(EMantleGroundLine Kind, int32& OutHeldBack);
};
