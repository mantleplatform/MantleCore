// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleVoxelSection.h"

class FMantleVoxelGrid;

/**
 * A block world's blocks as a file, MBW1: the uploaded VoxelWorldData asset (backend/internal/cook/voxelworld.go checks it),
 * and a world save (only the sections that differ from the place's own world). Little-endian:
 *
 *   0   "MBW1"
 *   4   u16 version (1)
 *   6   u8  look (0 blocky, 1 smooth)
 *   7   u8  flags: 1 = a save that names its block types (below); 0 in an uploaded file
 *   8   u16 size x, y, z in blocks (multiples of 16)
 *   14  u16 reserved (0)
 *   16  u32 section count
 *   20  per section, ascending index: u32 index (x + nx * (y + ny * z), in sections), u32 byte length, the section's compressed
 *       form (FMantleVoxelSection::Compress); smooth: then u32 byte length and the section's compressed densities
 *       (FMantleVoxelDensity::Compress)
 *
 * A save also holds the names of the block types its ids stood for, so a place whose type list has changed since still gets the same
 * blocks. They sit at the end of the first section's bytes, inside its byte length, after its zlib stream: u16 count, each name (ids 1, 2,
 * ...) as a u8 length and UTF-8, then the u32 size of the names. A build from before them inflates the stream, never looks past its end and
 * ignores byte 7, so it still reads the save. A save without them reads by number.
 *
 * In a world's own file a section not listed is all air; in a save it is as the world's own file has it.
 */
struct MANTLERUNTIME_API FMantleVoxelWorldFile
{
	static constexpr uint16 Version = 1;
	static constexpr int32 HeaderBytes = 20;
	static constexpr int64 MaxBytes = 64ll * 1024 * 1024;

	struct FSection
	{
		int32 Index = 0;
		FMantleVoxelSection Blocks;
		/** Smooth files only. */
		FMantleVoxelDensity Densities;
	};

	FIntVector Size = FIntVector::ZeroValue;
	bool bSmooth = false;
	TArray<FSection> Sections;
	/** Saves: the names of ids 1, 2, ... when the save was made. Empty in an uploaded file and in a save from before names. */
	TArray<FString> TypeNames;

	/** Reads and checks a whole file: header, sizes, ascending sections in range, every section's bytes. Any thread. */
	static bool Read(TConstArrayView<uint8> Bytes, FMantleVoxelWorldFile& Out, FString* OutError = nullptr);

	/** Writes Size and Sections (ascending by index). */
	void Write(TArray<uint8>& Out) const;

	/** Every section of Grid that is not all air. */
	static FMantleVoxelWorldFile FromGrid(const FMantleVoxelGrid& Grid);

	/** The given sections of Grid, whatever they hold, with its type names (a world save: the edited sections; Indices in any order). */
	static FMantleVoxelWorldFile FromGridSections(const FMantleVoxelGrid& Grid, TConstArrayView<int32> Indices);

	/**
	 * Fills an initialized grid of the same size and look. With TypeNames each block goes to the grid's type of that name,
	 * wherever it is in the list now. A block of a type the grid does not have (also one renamed since) reads as air and is counted in
	 * OutUnknownIds, its type in OutLostTypes. Only the listed sections change. False when the sizes or looks differ (grid untouched) or a section is over
	 * the grid's cap (grid partly filled).
	 */
	bool ApplyTo(FMantleVoxelGrid& Grid, int32* OutUnknownIds = nullptr, FString* OutError = nullptr, TArray<FString>* OutLostTypes = nullptr) const;
};
