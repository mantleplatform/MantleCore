// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * The limits schema/place.schema.json puts on values a creator controls, in one place for the
 * parser and the editor's "Check this place", so Check refuses what Publish refuses.
 *
 * The schema is the contract. The backend's TestPlaceLimitsMatchSchemaAndPlugin
 * (backend/internal/places) reads both this header and the schema, so the plugin, the parser and
 * the backend cannot drift apart. Keep each constant on one line in the form the Go test reads:
 * static constexpr <type> <Name> = <number>;
 */
struct MANTLERUNTIME_API FMantlePlaceLimits
{
	/** metadata.name: the place's name (the level's name when published from the editor), 1 to this many characters. */
	static constexpr int32 MaxPlaceNameLength = 80;

	/** revision.notes. */
	static constexpr int32 MaxRevisionNotesLength = 2000;

	/** settings.maxPlayers. */
	static constexpr int32 MaxPlayersPerServer = 100;

	/** localization.translations: the languages, the strings in one language, and the characters in one string. */
	static constexpr int32 MaxLocales = 32;
	static constexpr int32 MaxLocaleStrings = 4096;
	static constexpr int32 MaxLocaleStringLength = 2048;

	/** entities[].name. */
	static constexpr int32 MaxEntityNameLength = 80;

	/** entities[].tags[]. */
	static constexpr int32 MaxTagLength = 40;

	/** An entity's interactable block (schema/place.schema.json): the parts, the options of a list (one per key),
	 *  the entities a part's outline draws, and the ranges. */
	static constexpr int32 MaxInteractableParts = 16;
	static constexpr int32 MaxInteractableOptions = 2;
	static constexpr int32 MaxInteractableHighlights = 16;
	static constexpr double MinInteractableRange = 50.0;
	static constexpr double MaxInteractableRange = 5000.0;

	/**
	 * Parents above one entity, up to the root. Every object under a parent is placed through all of them, so a chain of thousands
	 * freezes whoever loads the place. A prefab holds no more pieces than this, so it never reaches it. Cross-entity: not in the
	 * schema itself; validate.py's MAX_PARENT_DEPTH and the backend state it too.
	 */
	static constexpr int32 MaxParentDepth = 1024;

	/** StaticMesh, InstancedMesh and SkeletalMesh materials[]. */
	static constexpr int32 MaxMaterialSlots = 64;

	/** StaticMesh and InstancedMesh drawDistance: above 0 and at most this many cm (10 km). */
	static constexpr double MaxDrawDistance = 1000000.0;

	/** SkeletalMesh playRate, 0 (hold the pose at startOffset) to this many clip seconds per server second. */
	static constexpr double MaxClipPlayRate = 10.0;

	/** SkeletalMesh startOffset, 0 to this many seconds into the clip. */
	static constexpr double MaxClipStartOffsetSeconds = 3600.0;

	/** InstancedMesh instances[], 1 to this many per entity. Export cuts larger groups into several entities. */
	static constexpr int32 MaxInstancesPerEntity = 4096;

	/**
	 * InstancedMesh instances across a whole place. The schema cannot express a place-wide
	 * total, so schema/validate.py's MAX_INSTANCES_PER_PLACE states it; the backend's Go test holds
	 * the two together. At about 55 bytes an instance this stays well inside the 16 MiB place file.
	 */
	static constexpr int32 MaxInstancesPerPlace = 100000;

	/**
	 * Prefabs (#357 gaps 30 and 31, levels in the Prefabs/ folder that a script spawns with Assets:SpawnLevel): at most this many in a place (the
	 * schema's prefabs maxItems), at most MaxPiecesPerPrefab entities in one (its entities maxItems), and at most MaxPrefabPiecesPerPlace entities
	 * in all of them together, which the schema cannot express: schema/validate.py's MAX_PREFAB_PIECES_PER_PLACE states it, and the backend's Go
	 * test holds the three together. Prefabs are inside the 16 MiB place file too; their InstancedMesh instances count toward MaxInstancesPerPlace.
	 */
	static constexpr int32 MaxPrefabsPerPlace = 64;
	static constexpr int32 MaxPiecesPerPrefab = 1024;
	static constexpr int32 MaxPrefabPiecesPerPlace = 8000;

	/**
	 * The place file's size in bytes: the backend's places.MaxPlaceFileBytes (16 MiB), which refuses a bigger
	 * file at the draft save, after every asset is uploaded. Export measures the file against it so Publish can refuse first.
	 */
	static constexpr int64 MaxPlaceFileBytes = 16 * 1024 * 1024;

	/** DirectionalLight intensity, 0 to this. */
	static constexpr double MaxDirectionalLightIntensity = 200.0;

	/** PointLight, SpotLight and RectLight intensity, 0 to this, in any intensityUnits. */
	static constexpr double MaxLocalLightIntensity = 100000.0;

	/** SpotLight innerCone and outerCone, 0 to this many degrees. */
	static constexpr double MaxSpotConeDegrees = 90.0;

	/** A light's temperature in kelvin: $defs.lightTemperature, the range FLinearColor::MakeFromColorTemperature accepts. */
	static constexpr double MinLightTemperature = 1000.0;
	static constexpr double MaxLightTemperature = 15000.0;

	/** PointLight and SpotLight sourceRadius, softSourceRadius and sourceLength, 0 to this many cm: $defs.lightSourceSize, the engine's clamp. */
	static constexpr double MaxLightSourceSize = 10000.0;

	/** RectLight sourceWidth and sourceHeight, 0 to this many cm, the engine's clamp. */
	static constexpr double MaxRectLightSourceSize = 100000.0;

	/** RectLight barnDoorAngle, 0 to this many degrees. */
	static constexpr double MaxRectLightBarnDoorAngle = 90.0;

	/** RectLight barnDoorLength, 0 to this many cm. */
	static constexpr double MaxRectLightBarnDoorLength = 100000.0;

	/** Decal sortOrder, from minus this to this. */
	static constexpr int32 MaxDecalSortOrder = 1000;

	/** CrowdSpawner count, 1 to this many NPCs. */
	static constexpr int32 MaxCrowdCount = 100;

	/** The sum of every CrowdSpawner's count in one place. Cross-entity: not in the schema itself. */
	static constexpr int32 MaxCrowdNpcsPerPlace = 200;

	/** CrowdSpawner entities in one place. Cross-entity: not in the schema itself. */
	static constexpr int32 MaxCrowdSpawnersPerPlace = 8;

	/** CrowdSpawner lanes[], 1 to this many. */
	static constexpr int32 MaxCrowdLanes = 16;

	/** One crowd lane's points[], 2 to this many. */
	static constexpr int32 MaxCrowdLanePoints = 64;

	/** A crowd lane's width, 0 to this many cm. */
	static constexpr double MaxCrowdLaneWidth = 2000.0;

	/** CrowdSpawner looks[], 0 to this many. */
	static constexpr int32 MaxCrowdLooks = 16;

	/** One crowd look's wearing[], 0 to this many. Stays 24 beside the avatar descriptor's MaxWearing of 27: it is the
	 *  place schema's and the backend's number too (they change together), and a crowd look names no acc_ring. */
	static constexpr int32 MaxCrowdLookWearing = 24;

	/** CrowdSpawner variation.skinTones[], 1 to this many. */
	static constexpr int32 MaxCrowdSkinTones = 32;

	/** CrowdSpawner walkSpeed bounds, cm/s. */
	static constexpr double MinCrowdWalkSpeed = 50.0;
	static constexpr double MaxCrowdWalkSpeed = 300.0;

	/** Crowd heightPct bounds, avatar descriptor v2's body.heightPct. */
	static constexpr int32 MinCrowdHeightPct = 95;
	static constexpr int32 MaxCrowdHeightPct = 105;

	/** CrowdSpawner seed, 0 to this. */
	static constexpr int32 MaxCrowdSeed = 2147483647;

	/** CrowdSpawner pointsOfInterest[], 0 to this many. */
	static constexpr int32 MaxCrowdPointsOfInterest = 16;

	/** A point of interest's lingerSeconds bounds, seconds. */
	static constexpr double MinCrowdPointLingerSeconds = 1.0;
	static constexpr double MaxCrowdPointLingerSeconds = 120.0;

	/** How far from a point of interest NPCs stand, 0 to this many cm. */
	static constexpr double MaxCrowdPointRadius = 1000.0;

	/**
	 * The furthest a transform's location (and an instance's) may be from the origin on each axis, cm (1000 km): far past any
	 * place, and low enough that nested values stay finite. The schema, the backend and validate.py apply the same numbers.
	 */
	static constexpr double MaxWorldCoordinate = 100000000.0;
	/**
	 * The largest scale a transform or an instance may have on any axis: the schema's scale3 maximum. Not lower: places
	 * published before the limit hold planes scaled past 10000 (a sea floor), and a server that refuses a published place
	 * never becomes ready.
	 */
	static constexpr double MaxTransformScale = 100000000.0;
	/** The largest trigger extent or decal size on any axis, cm. */
	static constexpr double MaxVolumeExtent = 100000000.0;
	/** settings.gravity, either direction, cm/s^2. */
	static constexpr double MaxSettingsGravity = 100000.0;

	/** A StaticMesh's physics.mass, this many kg to MaxPhysicsMass. The exporter clamps the editor's mass into range. */
	static constexpr double MinPhysicsMass = 0.1;
	static constexpr double MaxPhysicsMass = 100000.0;

	/** physics.linearDamping and physics.angularDamping, 0 to this. */
	static constexpr double MaxPhysicsDamping = 100.0;

	/**
	 * StaticMesh entities with a physics block in one place. Each is a server-simulated
	 * replicated actor, so this bounds server physics (the server simulates every one, wherever the players are)
	 * and the worst case a player's connection carries (every prop near one player, all awake): a place with cells
	 * sends a player only the props near their views (AMantleScriptReplicator), so a place's total does not
	 * cost every player.
	 * Cross-entity: not in the schema itself; validate.py's MAX_PHYSICS_OBJECTS_PER_PLACE and the
	 * backend state it too. "Check this place" warns past WarnPhysicsObjectsPerPlace.
	 */
	static constexpr int32 MaxPhysicsObjectsPerPlace = 750;
	static constexpr int32 WarnPhysicsObjectsPerPlace = 300;

	/** Terrain layers[], 1 to this many: two weightmap textures' four channels each. */
	static constexpr int32 MaxTerrainLayers = 8;

	/** A Terrain layer's tiling, above 0 and at most this many cm per repeat. */
	static constexpr double MaxTerrainTilingCm = 100000.0;

	/** Terrain entities in one place. Cross-entity: validate.py's MAX_TERRAINS_PER_PLACE states it. */
	static constexpr int32 MaxTerrainsPerPlace = 64;

	/**
	 * Heightfield samples (width x height) summed over every Terrain in one place: 16 x 2049 x 2049 (the largest place tested: 67.2 km2). The place file
	 * carries no grid size, so the sum reads each Terrain's heightfield bytes in the manifest (an MHF1 is a
	 * 36-byte header and 16-bit samples). Cross-entity: validate.py's MAX_TERRAIN_SAMPLES_PER_PLACE and the backend state it too.
	 */
	static constexpr int64 MaxTerrainSamplesPerPlace = 67174416;

	/** Terrain grass[], 0 to this many entries. */
	static constexpr int32 MaxTerrainGrass = 32;

	/** A Terrain grass entry's density, above 0 and at most this many instances per square meter. */
	static constexpr double MaxTerrainGrassDensity = 100.0;

	/** A Terrain grass entry's cullDistance, each at most this many cm. */
	static constexpr double MaxTerrainGrassCullDistance = 50000.0;

	/** Distinct grass maps (textures) across one Terrain's grass[]. Cross-entity: validate.py and the backend state it too. */
	static constexpr int32 MaxTerrainGrassMaps = 4;

	/** Placed pieces a place may hold at once, and so the most settings.placing.maxPieces may say. The schema and the backend state it too. */
	static constexpr int32 MaxPlacedPieces = 2000;

	/** settings.fists: the limits of the bare hands' numbers, wide only so nothing breaks. The schema and the backend state them too. */
	static constexpr double MaxFistDamage = 1000.0;
	static constexpr double MinFistReach = 30.0;
	static constexpr double MaxFistReach = 1000.0;
	static constexpr double MinFistHeavyMultiplier = 1.0;
	static constexpr double MaxFistHeavyMultiplier = 10.0;
	static constexpr double MinFistChargeSeconds = 0.1;
	static constexpr double MaxFistChargeSeconds = 10.0;

	/** settings.minimap.size, dp across: MinMinimapSize to MaxMinimapSize. The schema and the backend state it too. */
	static constexpr double MinMinimapSize = 96.0;
	static constexpr double MaxMinimapSize = 512.0;

	/** settings.minimap.range, metres of radius shown: MinMinimapRange to MaxMinimapRange. The schema and the backend state it too. */
	static constexpr double MinMinimapRange = 25.0;
	static constexpr double MaxMinimapRange = 2000.0;

	/** settings.minimap.offset, dp from the anchor: each axis within this of zero, either way. The schema and the backend state it too. */
	static constexpr double MaxMinimapOffset = 1000.0;

	/** settings.minimap.image.tiles: 1 to this many rows, each of 1 to this many tiles. The schema and the backend state it too. */
	static constexpr int32 MaxMinimapImageRows = 4;
	static constexpr int32 MaxMinimapImageColumns = 4;

	/** A StaticMesh asset's snap sockets: at most this many, each with at most MaxMeshSocketAccepts accepted kinds. */
	static constexpr int32 MaxMeshSockets = 32;
	static constexpr int32 MaxMeshSocketAccepts = 8;

	/** A socket's name and kinds: [A-Za-z0-9_], 1 to this many characters. */
	static constexpr int32 MaxMeshSocketNameLength = 32;

	/** A socket's position: each axis within this many cm of the mesh's origin. */
	static constexpr double MaxMeshSocketPosition = 100000.0;

	/** VoxelWorld entities in one place, at most one of each look. Cross-entity: validate.py and the backend state it too. */
	static constexpr int32 MaxVoxelWorldsPerPlace = 2;

	/** A VoxelWorld's size in blocks: x and y at most this, each side a multiple of VoxelSectionSize. */
	static constexpr int32 MaxVoxelWorldSizeXY = 1024;

	/** A VoxelWorld's height in blocks. */
	static constexpr int32 MaxVoxelWorldSizeZ = 256;

	/** A VoxelWorld's section side in blocks: every side of its size is a multiple of this. */
	static constexpr int32 VoxelSectionSize = 16;

	/** A VoxelWorld's blockTypes[], 1 to this many: a block is one byte and 0 is air. */
	static constexpr int32 MaxVoxelBlockTypes = 255;

	/** Distinct tile textures across one VoxelWorld's block types: one texture array. */
	static constexpr int32 MaxVoxelTileTextures = 256;

	/** A smooth VoxelWorld's block types are its ground materials: at most this many. */
	static constexpr int32 MaxVoxelSmoothMaterials = 32;

	/** A VoxelWorld block type's light and hardness ranges: light 0 to this; hardness -1 (unbreakable) or 0 to this. */
	static constexpr int32 MaxVoxelBlockLight = 15;
	static constexpr double MaxVoxelBlockHardness = 60.0;

	/** A VoxelWorld block type's name length, drops length and tags. */
	static constexpr int32 MaxVoxelBlockNameLength = 32;
	static constexpr int32 MaxVoxelBlockDropsLength = 64;
	static constexpr int32 MaxVoxelBlockTags = 8;
	static constexpr int32 MaxVoxelBlockTagLength = 32;

	/** VehicleSpawn respawnSeconds, 0 to this. */
	static constexpr double MaxVehicleRespawnSeconds = 600.0;
	/** A VehicleSpawn's abandonedSeconds and abandonedDistance (cm). */
	static constexpr double MaxVehicleAbandonedSeconds = 86400.0;
	static constexpr double MaxVehicleAbandonedDistance = 1000000.0;

	/** VehicleSpawn entities in one place: each is a simulated vehicle everywhere. Cross-entity: not in the schema itself. */
	static constexpr int32 MaxVehicleSpawnsPerPlace = 32;

	/** WeaponSpawn respawnSeconds, 0 to this. */
	static constexpr double MaxWeaponRespawnSeconds = 600.0;

	/** WeaponSpawn entities in one place. Cross-entity: the schema states it in prose. */
	static constexpr int32 MaxWeaponSpawnsPerPlace = 32;

	/** ItemSpawn: respawnSeconds from this to MaxItemSpawnRespawnSeconds, count from 1 to MaxItemSpawnCount (the most any stack holds). */
	static constexpr double MinItemSpawnRespawnSeconds = 5.0;
	static constexpr double MaxItemSpawnRespawnSeconds = 86400.0;
	static constexpr int32 MaxItemSpawnCount = 9999;

	/** An ItemSpawn's item: lowercase letters, digits and '_' (not first: that is reserved), 1 to 48 characters (the item plan's rule, a stored weapon's library id too). IsWorldItemId implements it. */
	static constexpr int32 MaxWorldItemIdLength = 48;
	static bool IsWorldItemId(const FString& Id);

	/** Seats in one place. Cross-entity: the schema states it in prose. */
	static constexpr int32 MaxSeatsPerPlace = 256;

	/** A seat's hip position, each axis in centimeters from its entity's origin. */
	static constexpr double MaxSeatOffset = 100000.0;

	/** ScriptPoint entities in one place. Cross-entity: the schema states it in prose. */
	static constexpr int32 MaxScriptPoints = 64;

	/** A ScriptPoint's parameters: at most this many keys. */
	static constexpr int32 MaxScriptPointParameters = 16;

	/** A script package manifest's dependencies: at most this many storage names, unique ignoring letter case. */
	static constexpr int32 MaxScriptPackageDependencies = 16;

	/** A ScriptPoint parameter key's length: a letter, then up to 31 more. IsScriptPointParameterName implements it. */
	static constexpr int32 MaxScriptPointParameterNameLength = 32;

	/** A ScriptPoint parameter value's length in characters. */
	static constexpr int32 MaxScriptPointParameterValueLength = 256;

	/** A ScriptPoint parameter key's pattern, as the schema and the backend write it. */
	static constexpr const TCHAR* ScriptPointParameterNamePattern = TEXT("^[A-Za-z][A-Za-z0-9_]{0,31}$");

	/** Files a stored script package may carry, as the backend caps a version; the client keeps no more. */
	static constexpr int32 MaxScriptPackageFiles = 64;

	/**
	 * A storage entry's settings: at most this many keys, each a ScriptPointParameterNamePattern name, each value
	 * at most MaxStorageSettingValueLength characters. A manifest declares at most this many settings too.
	 */
	static constexpr int32 MaxStorageSettings = 16;
	static constexpr int32 MaxStorageSettingValueLength = 256;

	/** A choice option's options list: 2 to 32 entries, each 1 to 64 characters. */
	static constexpr int32 MinScriptChoiceOptions = 2;
	static constexpr int32 MaxScriptChoiceOptions = 32;
	static constexpr int32 MaxScriptChoiceOptionLength = 64;

	/** True when Name matches ScriptPointParameterNamePattern. */
	static bool IsScriptPointParameterName(const FString& Name);

	/** A weapon document's materials[]: one name per mesh slot, at most this many. */
	static constexpr int32 MaxWeaponMaterials = 64;

	/** An Effect's size: particle size, this many cm to MaxEffectSize. */
	static constexpr double MinEffectSize = 1.0;
	static constexpr double MaxEffectSize = 1000.0;

	/** An Effect's rate, 0 to this many particles a second. With MaxEffectLifetime, at most 2000 live particles an effect. */
	static constexpr double MaxEffectRate = 200.0;

	/** An Effect's speed, 0 to this many cm/s. */
	static constexpr double MaxEffectSpeed = 5000.0;

	/** An Effect's lifetime, this many seconds to MaxEffectLifetime: how long each particle lives. */
	static constexpr double MinEffectLifetime = 0.05;
	static constexpr double MaxEffectLifetime = 10.0;

	/** Effect entities in one place: each is a particle system on every client. Cross-entity: not in the schema itself. */
	static constexpr int32 MaxEffectsPerPlace = 64;

	/** A sprites Effect's sizeMin and sizeMax: this many cm to MaxEffectSize. */
	static constexpr double MinSpriteSize = 0.1;

	/** A sprites Effect's sizeEndScale, 0 to this many times its starting size. */
	static constexpr double MaxSpriteEndScale = 10.0;

	/** A sprites Effect's velocityMin, velocityMax and acceleration, each axis -this to this cm/s or cm/s^2. */
	static constexpr double MaxSpriteVector = 5000.0;

	/** A sprites Effect's maxParticles, 1 to this many alive at once. */
	static constexpr int32 MaxSpriteParticles = 2000;

	/** A sprites Effect's subImages, each of columns and rows 1 to this many. */
	static constexpr int32 MaxSpriteSubImages = 16;

	/** A sprites Effect's spawn shape: a half extent, radius or height of at most this many cm. */
	static constexpr double MaxSpriteShapeLength = 10000.0;

	/** A Scatter's seed, 0 to this. */
	static constexpr int32 MaxScatterSeed = 2147483647;

	/** A Scatter's halfExtent: each axis at most this many cm (10 km); X and Y above 0, Z 0 or more. */
	static constexpr double MaxScatterHalfExtent = 1000000.0;

	/** A Scatter's scale [min, max]: each this to MaxScatterScale, the fixed-point scale's range (thousandths in 16 bits). */
	static constexpr double MinScatterScale = 0.001;
	static constexpr double MaxScatterScale = 65.535;

	/** A Scatter's maxTilt, 0 to this many degrees. */
	static constexpr double MaxScatterTilt = 90.0;

	/** A Scatter's meshes[], 1 to this many. */
	static constexpr int32 MaxScatterMeshes = 16;

	/** A Scatter mesh's weight, 0 to this; at least one mesh of a Scatter weighs more than 0. */
	static constexpr int32 MaxScatterMeshWeight = 1000;

	/** A Scatter's path (#169): 2 to this many [x, y] points, and its width above 0 and at most MaxScatterPathWidth cm. */
	static constexpr int32 MaxScatterPathPoints = 64;
	static constexpr double MaxScatterPathWidth = 100000.0;

	/** A Scatter's minSpacing (#190), above 0 and at most this many cm; its pathStep, MinScatterPathStep to MaxScatterCoordinate cm. */
	static constexpr double MaxScatterMinSpacing = 100000.0;
	static constexpr double MinScatterPathStep = 1.0;

	/** A Scatter's disc radius (#169), above 0 and at most this many cm. */
	static constexpr double MaxScatterRadius = 1000000.0;

	/** A Scatter's exclusion boxes (#169), at most this many. */
	static constexpr int32 MaxScatterExclusions = 16;

	/** A Scatter's clusterCount (#169), 1 to this, and clusterRadius, above 0 and at most MaxScatterClusterRadius cm. */
	static constexpr int32 MaxScatterClusters = 1000;
	static constexpr double MaxScatterClusterRadius = 100000.0;

	/** pi in millionths, the constant a Scatter disc's instance count uses (#169). */
	static constexpr int32 ScatterPiMicro = 3141593;

	/** A Scatter's path point, exclusion center or terrain height filter (#169): each at most this many cm either way. */
	static constexpr double MaxScatterCoordinate = 1000000.0;

	/**
	 * Instances one Scatter makes (#189): its footprint in square meters times its density, rounded. Cross-field (halfExtent times
	 * density), so validate.py's MAX_SCATTER_INSTANCES states it. A Scatter of up to ScatterWholeInstances is built whole when the place
	 * loads; a bigger one is built in cells near each camera (MantleScatterCells.h), so only the position index (12 bytes a candidate,
	 * 24 MB at this cap) is paid for everywhere, and what stands is held to the live-instance budget.
	 */
	static constexpr int32 MaxScatterInstances = 2000000;

	/** The most instances a Scatter built whole has: above this it is built in cells. A path step's count stays under it too (#190). */
	static constexpr int32 ScatterWholeInstances = 200000;

	/**
	 * The candidates a Scatter built in cells (above ScatterWholeInstances) keeps in one minSpacing square when its density is higher than
	 * that (#189): density times (minSpacing in meters) squared over this thins the candidates to it, each picked by its own hash. A cell reads
	 * every candidate within the spacing of its own to tell which stand, so a spacing far wider than the candidates are apart would make
	 * each read check without end. Nothing is refused; the Scatter just has fewer candidates, which fill the spacing as well.
	 */
	static constexpr int32 ScatterSpacingCandidates = 64;

	/**
	 * Scatter instances across a whole place (#189). Cross-entity: validate.py's MAX_SCATTER_INSTANCES_PER_PLACE. Whole Scatters
	 * were measured on the build PC at 100,000 generated in 1.3 ms and built into instanced meshes in 12.7 ms; the cell Scatters above
	 * ScatterWholeInstances build only around the camera, so the place cap is the Scatter cap: one dense biome map (the jungle test has
	 * 875,000) fits with room to grow.
	 */
	static constexpr int32 MaxScatterInstancesPerPlace = 2000000;

	/**
	 * Instances of the Scatters whose collision is on, across a whole place (#169): each is a physics body and a navigation
	 * source on the server and every client. Cross-entity: validate.py's MAX_SCATTER_COLLIDING_INSTANCES_PER_PLACE.
	 */
	static constexpr int32 MaxScatterCollidingInstancesPerPlace = 2000;

	/** VehicleSpawn livery, -1 (the vehicle's default) to this: limits.json placeAssets.livery.maxLiveries - 1. */
	static constexpr int32 MaxVehicleLiveryIndex = 7;

	/**
	 * Constraint entities in one place: each is a joint the server simulates. Cross-entity: not
	 * in the schema itself; validate.py's MAX_CONSTRAINTS_PER_PLACE and the backend state it too, and
	 * a server script's Constraints:Create counts toward it. "Check this place" warns past
	 * WarnConstraintsPerPlace.
	 */
	static constexpr int32 MaxConstraintsPerPlace = 200;
	static constexpr int32 WarnConstraintsPerPlace = 100;

	/** A hinge's limits: [min, max] degrees with minus this <= min <= 0 <= max <= this. */
	static constexpr double MaxHingeAngle = 180.0;

	/** A rope's length: above 0 and at most this many cm. */
	static constexpr double MaxRopeLength = 100000.0;

	/** A slider's limits: [min, max] cm with minus this <= min <= 0 <= max <= this; a slider motor's position target is within it too. */
	static constexpr double MaxSliderTravel = 100000.0;

	/** A ball joint's swingLimit (above 0) and twistLimit (0 or above): at most this many degrees. */
	static constexpr double MaxBallAngle = 180.0;

	/** A Constraint's breakForce: above 0 and at most this many newtons. */
	static constexpr double MaxConstraintBreakForce = 10000000.0;

	/** A motor's maxForce: above 0 and at most this many newtons (a slider) or newton-meters (a hinge). */
	static constexpr double MaxMotorForce = 10000000.0;

	/** A hinge motor's speed: at most this many degrees a second either way (10 turns a second). */
	static constexpr double MaxMotorAngularSpeed = 3600.0;

	/** A slider motor's speed: at most this many cm a second either way. */
	static constexpr double MaxMotorLinearSpeed = 10000.0;

	/**
	 * ReflectionProbe entities in one place: each is a cubemap (about 1 MiB at the project's 128
	 * pixel capture size) captured on every client. Cross-entity: not in the schema itself; validate.py's
	 * MAX_REFLECTION_PROBES_PER_PLACE and the backend state it too.
	 */
	static constexpr int32 MaxReflectionProbesPerPlace = 64;

	/** A box probe's halfExtent, each axis this many cm to MaxReflectionProbeExtent. */
	static constexpr double MinReflectionProbeExtent = 1.0;
	static constexpr double MaxReflectionProbeExtent = 100000.0;

	/** A sphere probe's influenceRadius, cm: the engine's own limits for a sphere capture. */
	static constexpr double MinReflectionProbeRadius = 8.0;
	static constexpr double MaxReflectionProbeRadius = 16384.0;

	/** A box probe's transitionDistance, cm. */
	static constexpr double MinReflectionProbeTransition = 1.0;
	static constexpr double MaxReflectionProbeTransition = 1000.0;

	/** A probe's brightness, 0 to this. skylightScale is 0 to 1. */
	static constexpr double MaxReflectionProbeBrightness = 8.0;

	/**
	 * A Text entity's text, 1 to this many code points (FMantlePlaceParser::CodePointLength).
	 * Proposed by the plugin exporter; the schema's maxLength and the backend must state the same number.
	 */
	static constexpr int32 MaxTextLength = 512;

	/** Text entities in one place. Cross-entity: not in the schema itself; validate.py and the backend state it too. */
	static constexpr int32 MaxTextsPerPlace = 256;

	/** A Text entity's worldSize, the glyph height in cm: 1 cm to 20 m. */
	static constexpr double MinTextWorldSize = 1.0;
	static constexpr double MaxTextWorldSize = 2000.0;

	/** A Text entity's xScale and yScale. */
	static constexpr double MinTextScale = 0.1;
	static constexpr double MaxTextScale = 10.0;

	/** WaterBody entities in one place. Cross-entity: not in the schema itself; validate.py and the backend state it too. */
	static constexpr int32 MaxWaterBodiesPerPlace = 64;

	/** Spline points on one WaterBody: the schema's maxItems. */
	static constexpr int32 MaxWaterSplinePointsPerBody = 256;

	/** Spline points across all of a place's WaterBody entities. Cross-entity, like MaxWaterBodiesPerPlace. */
	static constexpr int32 MaxWaterSplinePointsPerPlace = 4096;

	/** Gerstner waves on one WaterBody: the schema's maxItems. */
	static constexpr int32 MaxWaterWavesPerBody = 64;

	/** A river's spline is open and needs this many points; a lake's or ocean's is a closed loop and needs MinWaterLoopPoints. */
	static constexpr int32 MinWaterRiverPoints = 2;
	static constexpr int32 MinWaterLoopPoints = 3;

	/** A spline point's depth, cm. */
	static constexpr double MinWaterSplineDepth = 0.0;
	static constexpr double MaxWaterSplineDepth = 100000.0;

	/** A river spline point's width, cm, and velocity, cm/s. */
	static constexpr double MinWaterRiverWidth = 1.0;
	static constexpr double MaxWaterRiverWidth = 100000.0;
	static constexpr double MaxWaterRiverVelocity = 10000.0;

	/** A Gerstner wave's wavelength and amplitude, cm, and phaseOffset's magnitude. */
	static constexpr double MinWaterWavelength = 1.0;
	static constexpr double MaxWaterWavelength = 100000.0;
	static constexpr double MaxWaterAmplitude = 10000.0;
	static constexpr double MaxWaterPhaseOffset = 1000000.0;

	/** A WaterBody's collisionHeightOffset magnitude, cm. */
	static constexpr double MaxWaterCollisionShift = 100000.0;

	/**
	 * An ocean's collisionExtent and oceanExtent, and the Water Zone's zoneExtent: each axis, cm. 6.14 km is the largest zone the plugin's
	 * water mesh covers with its own 24 m tiles: the mesh holds at most r.Water.WaterMesh.MaxDimensionInTiles (256) tiles across, twice the
	 * next power of two of half the zone over the tile (UWaterMeshComponent::GetExtentInTiles), so a larger zone makes the plugin double its
	 * tiles and halve the water's wave detail near the camera. The water info texture is stretched over the whole zone, so a zone this size
	 * wants a larger textureResolution to keep its shores sharp.
	 */
	static constexpr double MinWaterExtent = 1.0;
	static constexpr double MaxWaterExtent = 614400.0;

	/** The Water Zone's size when settings.water leaves zoneExtent out, each axis, cm. */
	static constexpr double DefaultWaterZoneExtent = 51200.0;

	/**
	 * The Water Zone's water info texture, settings.water.textureResolution: [x, y] pixels, stretched over the zone (water height, ground
	 * depth and flow, which shore foam, depth color and the waves' fade at the shore read). The default is the plugin's own (AWaterZone's
	 * RenderTargetResolution). At 2048 the texture is 32 MB (RGBA16f, 8 bytes a pixel), 4 m a pixel across a 6.14 km zone.
	 */
	static constexpr int32 MinWaterTextureResolution = 1;
	static constexpr int32 MaxWaterTextureResolution = 2048;
	static constexpr int32 DefaultWaterTextureResolution = 512;

	/** scripts[].name, 1 to this many characters. */
	static constexpr int32 MaxScriptNameLength = 80;

	/** scripts[].path, relative to Scripts/. */
	static constexpr int32 MaxScriptPathLength = 200;

	/** scripts[].path's pattern, as the schema and the backend write it. IsScriptPath implements it. */
	static constexpr const TCHAR* ScriptPathPattern = TEXT("^(Server|Client|Shared)/[A-Za-z0-9_.-]+(?:/[A-Za-z0-9_.-]+)*$");

	/**
	 * True when Path matches ScriptPathPattern: exactly Server/, Client/ or Shared/, then one or
	 * more non-empty segments of ASCII letters, digits, '_', '.' and '-'. On success OutTopFolder
	 * is the top folder. The length limit is separate (MaxScriptPathLength).
	 */
	static bool IsScriptPath(const FString& Path, FString* OutTopFolder = nullptr);

	/** A character a script path segment may hold. */
	static bool IsScriptPathCharacter(TCHAR Character);

	/** "src_" and 32 lowercase hex digits: a script source id, as a place's scripts[] carries. */
	static bool IsScriptSourceId(const FString& Id);

	/** uiDocuments[]: RmlUi documents and styles a place ships (entries with a source), 0 to this many. */
	static constexpr int32 MaxUIDocuments = 64;

	/** uiDocuments[]: images a place's documents show (entries with an asset), 0 to this many. */
	static constexpr int32 MaxUIImages = 64;

	/** uiDocuments[] as a whole, the schema's maxItems: MaxUIDocuments + MaxUIImages. */
	static constexpr int32 MaxUIEntries = 128;

	/** uiDocuments[].path, relative to the level folder ("UI/..."), 1 to this many characters. */
	static constexpr int32 MaxUIDocumentPathLength = 200;

	/** One UI file's source, at most this many bytes (256 KiB), as the scripts store caps rml and rcss. */
	static constexpr int32 MaxUIDocumentBytes = 262144;

	/** One UI image file, PNG or JPEG, at most this many bytes (2 MiB) before upload. */
	static constexpr int32 MaxUIImageBytes = 2097152;

	/**
	 * True when Path is a UI document path: exactly "UI/", then one or more non-empty
	 * segments of script path characters, no "..", no backslash, and a file name ending in
	 * ".rml" or ".rcss" (case-exact) with something before the extension. The length limit is
	 * separate (MaxUIDocumentPathLength).
	 */
	static bool IsUIDocumentPath(const FString& Path);

	/** IsUIDocumentPath's rule for an image: the file name ends in ".png" or ".jpg" (case-exact). */
	static bool IsUIImagePath(const FString& Path);

	/** The shared rule behind both: ExtensionLength is the length of the matched extension, 0 when none matched. */
	static bool IsUIPathWithExtension(const FString& Path, int32 ExtensionLength);

	/** True when Id is "uid_" followed by 1 to 40 of a-z, 0-9 and '_'. */
	static bool IsUIDocumentId(const FString& Id);

	/**
	 * storage[]: the library items a place holds, 0 to this many. Mirrors the schema's maxItems and the backend. It is
	 * what one storage resolve request holds: the API reads at most 64 KiB of its body and an entry takes at most 70
	 * bytes of it.
	 */
	static constexpr int32 MaxStorageEntries = 936;

	/**
	 * How many storage[] entries may be anything but a script package: vehicles, weapons and wheels count together
	 * (script packages have no limit of their own). A place file does not say an entry's kind, so the parser cannot
	 * count them; the editor does where it knows the kind, and the backend's publish does. Mirrors the backend.
	 */
	static constexpr int32 MaxStoredItems = 32;

	/** avatarStorage[]: the avatar items and custom avatars a place stores, 0 to this many (#296). Mirrors the schema's maxItems. */
	static constexpr int32 MaxAvatarStorageEntries = 1000;

	/** avatarStorage[] entries that may set preload (#326): every joining client downloads and holds what they name. Mirrors the schema and the backend. */
	static constexpr int32 MaxAvatarPreloadEntries = 8;

	/** storage[].name's pattern, as the schema and the backend write it. IsStorageName implements it. */
	static constexpr const TCHAR* StorageNamePattern = TEXT("^[A-Za-z][A-Za-z0-9_]{0,63}$");

	/** True when Name matches StorageNamePattern: an ASCII letter, then up to 63 ASCII letters, digits or '_'. */
	static bool IsStorageName(const FString& Name);

	/** True when Id is a library item's id: "itm_u" followed by 32 lowercase hexadecimal digits. */
	static bool IsLibraryItemId(const FString& Id);
};
