// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

class FSparseDistanceFieldMip;

/**
 * The rougher mips of a mesh distance field, made from its finest one. A place's Lumen file (MLD1) carries only the finest mip; the engine keeps the roughest mip of every field
 * loaded and streams the others in near the camera, so without the rougher ones the finest of every mesh in the place would stay in video memory.
 *
 * The layout and the numbers are the engine's own (MeshDistanceFieldUtilities.cpp, GenerateSignedDistanceFieldVolumeData): mip N has the brick grid of mip 0 divided by 2^N and rounded
 * up, over the same bounds. The engine measures each mip from the triangles; here the distances come from the finest mip, and past its band (it only stores distances up to four of its
 * own voxels) from the nearest surface point found next to it.
 */
struct FMantleDistanceFieldMips
{
	/** True when Bytes are a mip laid out as the renderer reads it: an index per brick cell, then the bricks, and every index names one. The renderer does not check, so a file must be. */
	static bool IsWellFormed(const FSparseDistanceFieldMip& Mip, TConstArrayView<uint8> Bytes);

	/**
	 * Mip MipIndex (1 or more) of the field whose finest mip is Fine (its BulkOffset is not looked at; OutMip's is left 0). Any thread. False when Fine is not well formed or its numbers are not the ones the engine
	 * would give a field of these bounds: there is nothing to make then, and the finest can still be used as it is.
	 */
	static bool MakeRougher(const FBox3f& Bounds, const FSparseDistanceFieldMip& Fine, TConstArrayView<uint8> FineBytes, int32 MipIndex, FSparseDistanceFieldMip& OutMip, TArray<uint8>& OutBytes);

	/** What the engine writes in a mip of this brick grid over these bounds (everything but the bricks and the bulk range). */
	static void SetMipNumbers(const FBox3f& Bounds, const FIntVector& Dimensions, FSparseDistanceFieldMip& OutMip);
};
