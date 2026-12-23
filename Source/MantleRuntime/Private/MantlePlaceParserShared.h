// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceParser.h"
#include "MantlePlaceTypes.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

/**
 * What the place reader's files share: the error list, the small property readers, and the readers and rules FMantlePlaceParser::ParseFromString
 * calls in order. MantlePlaceParser.cpp holds the entry points and the document's own sections, ...Settings.cpp the settings, ...Entities.cpp,
 * ...Crowd.cpp and ...World.cpp (terrain, voxels, scatter, water) the objects, ...Rules.cpp the rules that span entities, and ...Prefabs.cpp prefabs and cells.
 * Named, not anonymous: MantleRuntime builds as a unity build.
 */
namespace MantlePlaceParserPrivate
{
	/** Accumulates errors with a JSON-pointer-style path, matching the Python validator's output. */
	class FParseContext
	{
	public:
		TArray<FMantleParseError> Errors;

		/** An offline preview's bundle: a VehicleSpawn may carry the draft form, a raw uploaded vehicle id the bundle holds. */
		bool bAcceptDraftVehicleIds = false;

		void Fail(const FString& Path, const FString& Message)
		{
			Errors.Add(FMantleParseError{ Path, Message });
		}
	};

	// The small readers (MantlePlaceParserShared.cpp).

	FString Join(const FString& Path, const FString& Key);
	FString Index(const FString& Path, int32 Idx);
	void RequireNoUnknownKeys(
		FParseContext& Ctx,
		const TSharedPtr<FJsonObject>& Obj,
		std::initializer_list<const TCHAR*> Known,
		const FString& Path);
	bool RequireString(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, FString& Out);
	void OptionalString(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, FString& Out);
	bool RequireNumber(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, double& Out);
	void OptionalNumber(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, double& Out);
	void OptionalBool(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, bool& Out);
	void RangeCheck(FParseContext& Ctx, double Value, double Min, double Max, const FString& Path);
	void RequirePositive(FParseContext& Ctx, double Value, const FString& Path);
	bool ReadNumberArray(
		FParseContext& Ctx,
		const TSharedPtr<FJsonObject>& Obj,
		const TCHAR* Key,
		int32 Expected,
		const FString& Path,
		TArray<double>& Out);
	bool ReadColor(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, FLinearColor& Out);
	bool ReadTransform(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Parent, const FString& Path, FTransform& Out);
	void ReadStringArray(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, TArray<FString>& Out);
	void ReadMaterialSlots(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, TArray<FString>& Out);
	void ReadOptionalRange(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path,
		double Min, double Max, double& Out);
	bool IsPrefixedId(const FString& Value, const TCHAR* Prefix, int32 Digits, bool bHex);
	bool ReadBoundedInt(FParseContext& Ctx, double Value, int64 Min, int64 Max, const FString& Path, int32& Out);
	bool ReadRangePair(
		FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path,
		double Lo, double Hi, bool bIntegers, double& OutMin, double& OutMax);
	void ReadSurface(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, EMantleSurface& Out);
	void ReadStrictOptionalBool(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, bool& Out);
	void OptionalChoice(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path,
		TConstArrayView<const TCHAR*> Names, int32& Out);
	void OptionalWhole(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, int32 Min, int32 Max, int32& Out);
	bool ReadOptionalVector(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path, FVector& Out);
	void ReadProbeNumber(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path,
		double Min, double Max, double& Out);
	bool IsAssetIdShape(const FString& Value);

	// One object, or one part of it.

	void ParseCrowdSpawner(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleCrowdSpawnerProps& P);
	void ParseTerrain(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleTerrainProps& P);
	void ParseVoxelWorld(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleVoxelWorldProps& P);
	void ParseScatter(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleScatterParams& P);
	void ParseWaterBody(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleWaterBodyProps& P);
	void ReadWaterZone(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, TOptional<FMantleWaterZone>& Out);
	void ParseEntity(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantlePlace& Place);

	// The sections and whole-place rules, in the order ParseFromString runs them. The order is the order errors are reported in.

	void ReadRevision(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadMetadata(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadLocalization(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadAudience(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	bool ReadScriptApi(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadAssets(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadCellsKey(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadEntities(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void CheckInstanceTotal(FParseContext& Ctx, const FMantlePlace& Place);
	void CheckVoxelWorlds(FParseContext& Ctx, const FMantlePlace& Place);
	void CheckTerrains(FParseContext& Ctx, const FMantlePlace& Place);
	void ReadScripts(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, const bool bHasScriptApi, FMantlePlace& Place);
	void ReadUIDocuments(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadStorage(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void ReadAvatarStorage(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place);
	void CheckStorageItems(FParseContext& Ctx, const TArray<FString>& DiskScriptPackages, const FMantlePlace& Place);
	void CheckEntityIds(FParseContext& Ctx, const FMantlePlace& Place, TSet<FString>& EntityIds, TMap<FString, const FMantleEntity*>& EntityById);
	void ReadSeats(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, const TSet<FString>& EntityIds, FMantlePlace& Place);
	void CheckParentsExist(FParseContext& Ctx, const FMantlePlace& Place, const TSet<FString>& EntityIds);
	void CheckInteractableReferences(FParseContext& Ctx, const FMantlePlace& Place, const TSet<FString>& EntityIds);
	void CheckParentChains(FParseContext& Ctx, const FMantlePlace& Place, const TMap<FString, const FMantleEntity*>& EntityById);
	void ReadPrefabs(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, const TSet<FString>& EntityIds, FMantlePlace& Place);
	void CheckCrowds(FParseContext& Ctx, const FMantlePlace& Place, const TMap<FString, const FMantleEntity*>& EntityById);
	void CheckPhysicsTotal(FParseContext& Ctx, const FMantlePlace& Place);
	void CheckObjectBudgets(FParseContext& Ctx, const FMantlePlace& Place);
	void CheckScatterTotals(FParseContext& Ctx, const FMantlePlace& Place);
	void CheckConstraints(FParseContext& Ctx, const FMantlePlace& Place, const TMap<FString, const FMantleEntity*>& EntityById);
}
