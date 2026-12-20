// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * When to have the engine make its global distance field anew, after the camera jumped (a respawn, a teleport) or went faster than the finest mips stream in.
 *
 * The engine merges the meshes' fields into clipmaps around the camera once and keeps them while nothing moves. A clipmap merged while a mesh had only its roughest mip is made again when
 * the streaming is done, but one merged from the middle mip is not (CullObjectsToClipmapCS flags NumMips == 1 only). So after a jump of some hundred meters, where the buildings already had
 * their middle mips, the clipmaps keep them: thin walls are lost in those, and the sky lights the rooms (RP City, 2026-12-19, hardware ray tracing off).
 */
struct FMantleDistanceFieldRefresh
{
	/** The finest mips are asked for 50 m around the camera (clipmap 1 of Lumen's 25 m): a camera that crosses that in a second may have the clipmaps merged before they arrive. */
	static constexpr double FastMetersPerSecond = 50.0;

	/** The mips have arrived when none has been streamed for this long. */
	static constexpr double QuietSeconds = 0.5;

	/** Not waited for longer than this (a place whose fields do not fit streams without end). */
	static constexpr double MostSeconds = 5.0;

	/** Served: how many mips have been streamed so far. True when the global field is to be made anew now. */
	bool Step(double Now, const FVector& Camera, int64 Served);

private:
	FVector LastCamera = FVector::ZeroVector;
	double LastAt = -1.0;
	double SlowSince = 0.0;
	double ServedAt = 0.0;
	int64 LastServed = 0;
	bool bPending = false;
};
