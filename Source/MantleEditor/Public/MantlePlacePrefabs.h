// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FMantleCoverage;
class UWorld;

/**
 * One prefab of the place file's top-level prefabs array (mantleplatform/mantle#357 gaps 30 and 31): a level from the Prefabs/
 * folder beside the place's level, written as ordinary entities a server script spawns with Assets:SpawnLevel.
 *
 * Entities[0] is the prefab's root Group, the pivot (the prefab level's origin), with the identity transform; every other entity
 * is under it, with its transform relative to its parent as everywhere in a place.
 */
struct FMantleExportedPrefab
{
	/** "pfb_" and 32 hex digits of a hash of the name (FMantlePlacePrefabs::PrefabId): the same across republishes. */
	FString Id;

	/** The level asset's name, as a script passes it to Assets:SpawnLevel. */
	FString Name;

	/** The level's long package name, for messages. */
	FString Level;

	TArray<FMantleEntity> Entities;
};

/**
 * Prefabs (level-instance-plan v3, section 5): every level in the Prefabs/ folder beside the place's level (as Scripts/ and UI/
 * are) publishes as one prefab named after its asset. Export loads each one into a world of its own (Load), exports it as it
 * exports a place, with repeated meshes nothing names or tags packed into InstancedMesh entities, and turns the result into a
 * prefab (Lift): one root Group, ids unique across the place and every prefab, a Player Start as an empty named Group (never a
 * respawn spot), and the entity types a copy may not hold refused.
 *
 * Level Instances and Packed Level Actors placed in the place's own level still flatten into it as before.
 */
class MANTLEEDITOR_API FMantlePlacePrefabs
{
public:
	/**
	 * The plan's caps (section 3a, "Limits"), approved by Joshua on 2026-12-01. The game's validator holds the same numbers.
	 */
	static constexpr int32 MaxPiecesPerPrefab = 1024;
	static constexpr int32 MaxPiecesPerPlace = 8000;
	static constexpr int32 MaxPrefabsPerPlace = 64;

	/** The client feature (MantleClientFeatures) a game build reads prefabs with. Test Locally leaves prefabs out for a client without it. */
	static const TCHAR* const ClientFeature;

	/** The folder's name beside the level. */
	static const TCHAR* const FolderName;

	/** "/Game/Foo/Prefabs" for the level /Game/Foo/MyLevel; empty for a level never saved (a scratch world, every test world). */
	static FString PrefabsPackagePath(const UWorld* World);

	/** Every level (world asset) under PrefabsPackagePath, in its subfolders too, sorted by package name. Empty when there is none. */
	static TArray<FSoftObjectPath> FindPrefabLevels(const UWorld* World);

	/** "pfb_" and 32 lowercase hex digits of the md5 of Name in lower case. */
	static FString PrefabId(const FString& Name);

	/** The root Group's id: "ent_" and 32 hex digits of a hash of "prefab-root|" and Name in lower case. */
	static FString RootEntityId(const FString& Name);

	/**
	 * A piece's id: "ent_" and 32 hex digits of a hash of Name in lower case, "|" and the id the piece had in the prefab level's own
	 * export. A prefab level placed in the place as a Level Instance too gives its actors the same guids there, so the prefab's
	 * pieces are never the place's ids.
	 */
	static FString PieceEntityId(const FString& Name, const FString& LocalId);

	/** Whether a prefab may hold an entity of Type (plan section 3a, "What a copy may hold"). A PlayerStart is written as a Group first. */
	static bool IsAllowedType(EMantleEntityType Type);

	/**
	 * Makes Out, the prefab named Name, from Entities, the export of its level: a root Group first, every entity without a parent
	 * put under it, ids made with PieceEntityId (suffixed, as Export does, when one is in InOutUsedIds, which gets every id this
	 * writes), a PlayerStart made an empty Group of the same name, and every entity of a type IsAllowedType refuses named in
	 * OutErrors and left out, as is a mesh that simulates physics (a child of a refused entity goes under its nearest kept ancestor, where it was). Every other entity id
	 * an entity names (an interactable's part anchors and highlights) follows the new ids; one naming a refused entity names none.
	 * Seats (Mantle Seats on the level's props) are refused too: a prefab has none. False when it added an error.
	 */
	static bool Lift(const FString& Name, const FString& Level, const TArray<FMantleEntity>& Entities, int32 Seats,
		TSet<FString>& InOutUsedIds, FMantleExportedPrefab& Out, TArray<FMantleParseError>& OutErrors);

	/** The number of pieces a prefab counts for the caps: every entity in it, its root Group included. */
	static int32 CountPieces(const FMantleExportedPrefab& Prefab) { return Prefab.Entities.Num(); }

	/**
	 * What a place refuses about its prefabs as a whole: more than MaxPrefabsPerPlace, a prefab over MaxPiecesPerPrefab, all of them
	 * over MaxPiecesPerPlace. Names are checked before loading (CheckNames).
	 */
	static void CheckCounts(const TArray<FMantleExportedPrefab>& Prefabs, TArray<FMantleParseError>& OutErrors);

	/**
	 * What a place refuses about its prefabs' names, from the levels' names alone: two that are the same ignoring case (in
	 * different subfolders of Prefabs/), or a name longer than an entity's name may be. Returns the names that may publish.
	 */
	static TArray<FString> CheckNames(const TArray<FSoftObjectPath>& Levels, TArray<FMantleParseError>& OutErrors);

	/** The coverage line for one published prefab: "publishes as prefab 'X' with N pieces; spawn it with Assets:SpawnLevel". */
	static FString DescribePublished(const FMantleExportedPrefab& Prefab);

	/**
	 * Adds From (a prefab level's own export coverage) to To, every name prefixed with the prefab's name, leaving out the Sub-levels
	 * line for the prefab level itself (SkipSubLevel: it is how the level was loaded, not something of it).
	 */
	static void AppendCoverage(const FString& PrefabName, const FString& SkipSubLevel, const FMantleCoverage& From, FMantleCoverage& To);

	/** The total InstancedMesh instances of Prefabs: they count toward the place's MaxInstancesPerPlace (once each, not per copy). */
	static int64 CountInstances(const TArray<FMantleExportedPrefab>& Prefabs);

	/** One prefab level loaded for export: its own world, with the level (and the Level Instances inside it) loaded at the origin. */
	struct FLoaded
	{
		FString Name;
		FSoftObjectPath Level;

		/** Null when it would not load (Problem says why). */
		TWeakObjectPtr<UWorld> World;

		/** The loaded copy's package's short name: the Sub-levels line AppendCoverage leaves out. */
		FString InstanceName;

		/** Why it can't be exported, in words that follow "Prefab 'X' ", with the fix; empty when it loaded. */
		FString Problem;

		/** The level has changes in the editor that are not saved: the saved level is what publishes. */
		bool bUnsaved = false;
	};

	/**
	 * The prefab levels of PlaceWorld, each loaded into its own world, in FindPrefabLevels order, names checked (CheckNames: a
	 * refused name is in OutErrors and not loaded). Loaded once and kept while the level's file on disk is unchanged, so Gather,
	 * Export and Check see the same objects. Editor only; game thread.
	 */
	static TArray<FLoaded> Load(const UWorld* PlaceWorld, TArray<FMantleParseError>& OutErrors);

	/** Lets go of every loaded prefab level (Publish calls it when it ends; Load lets go of the ones a place no longer has). */
	static void ReleaseAll();
};
