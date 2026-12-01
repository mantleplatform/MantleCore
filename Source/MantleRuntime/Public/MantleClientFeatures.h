// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * The gated features this client build reads. Each is one of the backend's release flags
 * (backend/internal/compatibility/compatibility.go) under a stable lowercase name: content a place or an
 * asset can carry that an older released client cannot read. The preview client lists them in its
 * -MantlePreviewCapabilities answer ("features") so Test Locally can export and cook for it: the cook tool lets
 * their gated keys past the release check, and the editor leaves out what a target does not read. An older
 * client's answer has no such key, which means it reads none.
 *
 * A build reads every feature it names, so the list is a constant, not a probe. A feature stays in it once its
 * flag is released. A test (compatibility.TestClientFeaturesHeaderMatchesTheRegistry) holds these names to the
 * backend's, one for one: add a flag there and its name here, in the constants and in All().
 */
namespace MantleClientFeatures
{
	inline const TCHAR* const InstancedMesh = TEXT("instancedMesh");
	inline const TCHAR* const CrowdSpawner = TEXT("crowdSpawner");
	inline const TCHAR* const CrowdPointsOfInterest = TEXT("crowdPointsOfInterest");
	inline const TCHAR* const SkeletalMesh = TEXT("skeletalMesh");
	inline const TCHAR* const RectLight = TEXT("rectLight");
	inline const TCHAR* const Decal = TEXT("decal");
	inline const TCHAR* const LightShape = TEXT("lightShape");
	inline const TCHAR* const Terrain = TEXT("terrain");
	inline const TCHAR* const TerrainGrass = TEXT("terrainGrass");
	inline const TCHAR* const Vehicle = TEXT("vehicle");
	inline const TCHAR* const VehicleLinkage = TEXT("vehicleLinkage");
	inline const TCHAR* const VehicleParts = TEXT("vehicleParts");
	inline const TCHAR* const VehicleCarInteraction = TEXT("vehicleCarInteraction");
	inline const TCHAR* const VehicleContactPoints = TEXT("vehicleContactPoints");
	/** A vehicle seat's hidden key: the seated occupant is not drawn. */
	inline const TCHAR* const VehicleHiddenSeat = TEXT("vehicleHiddenSeat");
	/** A vehicle document's movementType plane and helicopter with their flight and helicopter blocks and the flier's camera boom. */
	inline const TCHAR* const VehicleFliers = TEXT("vehicleFliers");
	/** A vehicle document's movementType hover and its hover block. */
	inline const TCHAR* const VehicleHover = TEXT("vehicleHover");
	/** A vehicle document's movementType boat and its boat block (#15). */
	inline const TCHAR* const VehicleBoat = TEXT("vehicleBoat");
	/** A vehicle document's movementType tracked and its tracked block (#448): a tank's or a bulldozer's two tracks; and tires.rollingResistance (#448, shared with #447). */
	inline const TCHAR* const VehicleTracked = TEXT("vehicleTracked");
	/** A vehicle seat's kind (motorcycle, pilot), exit distance and a motorcycle driver's rider block. */
	inline const TCHAR* const VehicleSeatKind = TEXT("vehicleSeatKind");
	/** An authored per-seat yaw and pitch arc for held weapons. */
	inline const TCHAR* const VehicleWeaponArc = TEXT("vehicleWeaponArc");
	/** A vehicle's lights (the vehicle-lights cook fixtures). */
	inline const TCHAR* const VehicleLights = TEXT("vehicleLights");
	/** A vehicle's paint layers (the vehicle-paint-layers cook fixtures). */
	inline const TCHAR* const VehiclePaintLayers = TEXT("vehiclePaintLayers");
	/** A vehicle's livery names (the vehicle-livery-names cook fixtures). */
	inline const TCHAR* const VehicleLiveryNames = TEXT("vehicleLiveryNames");
	/** A vehicle document's pedal block and a pedalling rider's crank and sprintPelvisShift (#447); tires.rollingResistance is VehicleTracked's. */
	inline const TCHAR* const VehiclePedal = TEXT("vehiclePedal");
	/** A vehicle document's movementType trailer and its trailer block, and a wheeled vehicle's hitch (#446). */
	inline const TCHAR* const VehicleTrailer = TEXT("vehicleTrailer");
	inline const TCHAR* const Effect = TEXT("effect");
	/** The sprites archetype of an Effect: NS_MantleSprites and its materials, and the keys that tune it. */
	inline const TCHAR* const EffectSprites = TEXT("effectSprites");
	inline const TCHAR* const Constraint = TEXT("constraint");
	inline const TCHAR* const Scatter = TEXT("scatter");
	/** ReflectionProbe entities: a box or sphere captured at run time, and the project's r.ReflectionCapture.Runtime=1 they need. */
	inline const TCHAR* const ReflectionProbes = TEXT("reflectionProbes");
	inline const TCHAR* const Storage = TEXT("storage");
	inline const TCHAR* const UIDocuments = TEXT("uiDocuments");
	inline const TCHAR* const EnvironmentDefaults = TEXT("environmentDefaults");
	/** settings.environment.skyLight and settings.environment.sun: the place's sky light scale and a sun that never reaches it. */
	inline const TCHAR* const EnvironmentLighting = TEXT("environmentLighting");
	inline const TCHAR* const AvatarHeight = TEXT("avatarHeight");
	inline const TCHAR* const SoundEmitterAutoplay = TEXT("soundEmitterAutoplay");
	inline const TCHAR* const StaticMeshPhysics = TEXT("staticMeshPhysics");
	inline const TCHAR* const PhysicsMaterial = TEXT("physicsMaterial");
	inline const TCHAR* const Surface = TEXT("surface");
	/** A StaticMesh's or an InstancedMesh's drawDistance: culled, faded and shadowless by distance. */
	inline const TCHAR* const DrawDistance = TEXT("drawDistance");
	/** Shading carPaint and its finish. */
	inline const TCHAR* const CarPaint = TEXT("carPaint");
	/** The extended material keys (fidelity, wind, worldAligned, layerBlend, foliage), and the extended master with their permutations. */
	inline const TCHAR* const MaterialFidelity = TEXT("materialFidelity");
	/** alphaMode "additive" in a material document: its two Additive permutations of M_MantlePlace_Extended. */
	inline const TCHAR* const MaterialAdditive = TEXT("materialAdditive");
	/** A preview manifest's "weapons" section: a weapon document, its model, and equipping it on spawn. */
	inline const TCHAR* const WeaponDocument = TEXT("weaponDocument");
	/** Text entities: world text drawn in Mantle's built-in font. */
	inline const TCHAR* const WorldText = TEXT("worldText");
	/** VoxelWorld entities and their VoxelWorldData (MBW1) asset: block worlds. */
	inline const TCHAR* const VoxelWorld = TEXT("voxelworld");
	/** A Scatter's drawDistance and Foliage tiers (#169). */
	inline const TCHAR* const ScatterDrawDistance = TEXT("scatterDrawDistance");
	/** A Scatter's placement "terrain" and its slope and height filters (#169). */
	inline const TCHAR* const ScatterTerrain = TEXT("scatterTerrain");
	/** A Scatter's disc and path shapes, exclusions and clusters (#169). */
	inline const TCHAR* const ScatterShapes = TEXT("scatterShapes");
	/** A Scatter's collision (#169): blocking instances on the server and every client, shaping NPC navigation. */
	inline const TCHAR* const ScatterCollision = TEXT("scatterCollision");
	/** A Scatter's paint-layer filter (#187): paintLayer, minLayerWeight and maxLayerWeight on terrain placement. */
	inline const TCHAR* const ScatterPaintLayer = TEXT("scatterPaintLayer");
	/** A Scatter's minimum slope and ground alignment (#188): minSlopeDegrees, and alignment "ground" on terrain placement. */
	inline const TCHAR* const ScatterGroundAlign = TEXT("scatterGroundAlign");
	/** A Scatter's minSpacing (#190). */
	inline const TCHAR* const ScatterMinSpacing = TEXT("scatterMinSpacing");
	/** A Scatter's pathStep: a fixed step along a path shape (#190). */
	inline const TCHAR* const ScatterPathStep = TEXT("scatterPathStep");
	/** A Scatter's pathExclusions: strips along a polyline no instance stands in (#190). */
	inline const TCHAR* const ScatterPathExclusions = TEXT("scatterPathExclusions");
	/** A Scatter of more than 200,000 instances (up to 2,000,000), built in cells around the player and needing a drawDistance (#189). */
	inline const TCHAR* const ScatterLarge = TEXT("scatterLarge");
	/** The place file's prefabs list (#357 gaps 30 and 31): levels from the Prefabs/ folder that a script spawns with Assets:SpawnLevel. */
	inline const TCHAR* const Prefabs = TEXT("prefabs");

	/** Every feature this build reads, in the order above. */
	inline TArray<FString> All()
	{
		return {
			InstancedMesh, CrowdSpawner, CrowdPointsOfInterest, SkeletalMesh, RectLight, Decal, LightShape, Terrain, TerrainGrass,
			Vehicle, VehicleLinkage, VehicleParts, VehicleCarInteraction, VehicleContactPoints, VehicleHiddenSeat, VehicleFliers, VehicleHover, VehicleBoat, VehicleTracked, VehicleSeatKind, VehicleWeaponArc, VehicleLights, VehiclePaintLayers, VehicleLiveryNames, VehiclePedal, VehicleTrailer, Effect, EffectSprites, Constraint, Scatter, ReflectionProbes, Storage,
			UIDocuments, EnvironmentDefaults, EnvironmentLighting, AvatarHeight, SoundEmitterAutoplay, StaticMeshPhysics, PhysicsMaterial, Surface, DrawDistance, CarPaint,
			MaterialFidelity, MaterialAdditive, WeaponDocument, WorldText, VoxelWorld, ScatterDrawDistance, ScatterTerrain, ScatterShapes, ScatterCollision, ScatterPaintLayer, ScatterGroundAlign, ScatterMinSpacing, ScatterPathStep, ScatterPathExclusions, ScatterLarge, Prefabs
		};
	}
}
