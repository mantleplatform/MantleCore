// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceTypes.h"

/**
 * Parses and validates Mantle place files.
 *
 * Validation is strict by design: unknown entity types, unknown properties, missing
 * required fields and out-of-range values are all rejected rather than ignored. That
 * strictness is what makes a published place a lossless record of its own content.
 *
 * All errors are collected, not just the first, so creators see everything wrong at once.
 */
class MANTLERUNTIME_API FMantlePlaceParser
{
public:
	/** Parse from a JSON string. */
	static FMantleParseResult ParseFromString(const FString& Json);

	/**
	 * ParseFromString, except that a ScriptPoint whose storageItem names none of the place's storage entries
	 * is accepted when it names one of DiskScriptPackages exactly (case-sensitive): the Packages/<Name>/ folders
	 * beside a local -MantlePlace file (FMantlePlaceLoader::LoadFromFile), which the disk script catalog mounts.
	 * Every other rule is unchanged; a published place is never parsed this way.
	 */
	static FMantleParseResult ParseFromString(const FString& Json, const TArray<FString>& DiskScriptPackages);

	/**
	 * The same, and with bAcceptDraftVehicleIds a VehicleSpawn may name a raw uploaded vehicle ("vehicle") instead of a
	 * storageItem. Only an offline preview's bundle (Test Locally) is parsed this way: it holds the level's converted vehicle,
	 * where a published place only parks stored ones.
	 */
	static FMantleParseResult ParseFromString(const FString& Json, const TArray<FString>& DiskScriptPackages, bool bAcceptDraftVehicleIds);

	/**
	 * #169: a Scatter's properties object read and checked exactly as a place file's is (the schema's keys, every limit, the
	 * instance count). Out is the defaults plus the keys given. False, with each problem at its path under "/properties"
	 * in OutErrors (as the parser words it in a place), when anything is refused. Server scripts that change a Scatter use it,
	 * so a value is refused with the very message publish gives.
	 */
	static bool ParseScatterProperties(const TSharedPtr<FJsonObject>& Properties, FMantleScatterParams& Out, TArray<FMantleParseError>& OutErrors);

	/**
	 * Large places, stage 1: the entities of one cell file (MCF1, inflated), read with the place parser's own entity rules plus the cell rules of
	 * cells-format.md section 6.2. RootAssets is the place's manifest (id to kind): a cell names assets by id only. False, with each problem at its
	 * path in OutErrors, when anything is refused.
	 */
	static bool ParseCellEntities(const FString& Json, const TMap<FString, EMantleAssetKind>& RootAssets, TArray<FMantleEntity>& OutEntities, TArray<FMantleParseError>& OutErrors);

	/** Parse from a file on disk. */
	static FMantleParseResult ParseFromFile(const FString& FilePath);

	/** ParseFromFile with ParseFromString's DiskScriptPackages exception and bAcceptDraftVehicleIds. */
	static FMantleParseResult ParseFromFile(const FString& FilePath, const TArray<FString>& DiskScriptPackages, bool bAcceptDraftVehicleIds);

	/**
	 * A string's length as JSON Schema's maxLength, and the backend, count it: in code points.
	 * FString::Len() counts UTF-16 units, so an emoji would count twice. Shared so the editor's
	 * validator measures names and tags exactly as the parser does.
	 */
	static int32 CodePointLength(const FString& Value);

	/**
	 * Whether a prefab (#357 gaps 30 and 31) may hold an entity of Type: what can be built into a place that already stands. The rest hook
	 * into place-load systems or are place-wide (a Player Start is exported as an empty Group). validate.py's PREFAB_ENTITY_TYPES and the
	 * backend's prefabEntityTypes list the same.
	 */
	static bool IsPrefabEntityType(EMantleEntityType Type);
};
