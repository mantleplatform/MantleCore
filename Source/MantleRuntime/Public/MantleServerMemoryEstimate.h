// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceTypes.h"

struct FMantleCellIndex;
class UStaticMesh;

/**
 * What the server memory estimate counts, over the root place and every cell (MantleCore#189, the server plan's section 6).
 * Every number is one the place file, its manifest and its cell index already state, so the editor's Check, the publish
 * window, the backend and the server all count the same place the same way.
 */
struct MANTLERUNTIME_API FMantleServerMemoryCounts
{
	/** Entities of every type, root and cells; an InstancedMesh counts once. */
	int64 Entities = 0;

	/** InstancedMesh instances, root and cells, with collision or without. */
	int64 Instances = 0;

	/** Solid, as a cell index counts it: a StaticMesh with collision counts 1, an InstancedMesh with collision counts its instances. */
	int64 Solid = 0;

	/** StaticMesh entries in the manifest. Every mesh the cells use is listed there too. */
	int64 Meshes = 0;

	/** Those meshes' bytes as uploaded (the manifest's byte counts; one whose size is not known yet counts nothing). */
	int64 MeshBytes = 0;

	/** Vertices of those meshes' most detailed LOD, the only one a server builds (the lower LODs are in MeshBytes but never in its memory). */
	int64 MeshVertices = 0;

	/** That LOD's triangles on the meshes without simple collision: a server collides with the triangles themselves. */
	int64 CollisionTriangles = 0;

	/** The share of MeshBytes whose meshes' vertices are not known here (FMantleAssetRef::ServerVertices is 0): estimated by size instead. */
	int64 UnsizedMeshBytes = 0;

	/** Heightfield samples over every Terrain. */
	int64 TerrainSamples = 0;

	FMantleServerMemoryCounts& operator+=(const FMantleServerMemoryCounts& Other);
};

/**
 * A dedicated server's memory for a place: once the place is ready with no players in it, and at its peak while it loads.
 * A warning only: nothing refuses a publish on it (the server plan, 6.3).
 *
 * The coefficients are the one home of the formula. The backend's TestServerEstimateMatchesPlugin
 * (backend/internal/places) reads them out of this file, so keep each on one line in the form
 * static constexpr double <Name> = <number>;
 *
 * Fitted to five places measured on the Linux builder (refit 2026-12-15): City Sample, OrbitalBase, ShowcaseV2_Terrain, Pointer Showcase
 * and Sunny Steps, each within 15% at ready and at its peak. The first fit (plan 6.4, 2026-11-22) had no ShowcaseV2_Terrain and went by the
 * meshes' bytes, which put that place at 8.7 GB against a measured 4.2: most of its bytes are lower LODs, which a server never builds.
 * The Server memory calibration workflow (tools/bench/calibrate-server-memory.sh) checks them against real servers; refit them
 * when it fails (calibrate_server_memory.py check --header tries new ones on runs already made).
 */
struct MANTLERUNTIME_API FMantleServerMemoryEstimate
{
	/** An empty server: Sunny Steps measured 387 MB at ready. */
	static constexpr double BaseMB = 395.0;

	/** Each entity's record, script record, actor and indexes. Most of a big place's entities are cell scenery that is only a record on a server. */
	static constexpr double BytesPerEntity = 2750.0;

	/** Each instance once ready: a server keeps only the root's lists and the solid sets' own (step 4), so this is small. */
	static constexpr double BytesPerInstance = 16.0;

	/** Each solid thing's collision: its shape in its actor's body and the body's share of the physics scene (City Sample: 2.3 GB of physics for 1.05 M). */
	static constexpr double BytesPerSolid = 2500.0;

	/** Each mesh the server builds, beside its size: its objects and its entry in the asset set. */
	static constexpr double BytesPerMesh = 32768.0;

	/** Each vertex of a mesh's most detailed LOD, with its share of that LOD's indices. From OrbitalBase and ShowcaseV2_Terrain, whose meshes are most of them. */
	static constexpr double BytesPerMeshVertex = 82.0;

	/** Each triangle a server collides with: its cooked collision. From the same two places. */
	static constexpr double BytesPerCollisionTriangle = 87.0;

	/** Each uploaded byte of a mesh whose vertices are not known (UnsizedMeshBytes). High for a mesh with lower LODs: measured 0.9 (ShowcaseV2_Terrain) to 2.6 (OrbitalBase). */
	static constexpr double BytesPerMeshByte = 2.0;

	/** Each heightfield sample: the heights and the physics height field (MANTLE_TERRAIN_BYTES: about 4.4 bytes a sample). */
	static constexpr double BytesPerTerrainSample = 8.0;

	/**
	 * While loading only: each entity of the cell files being read and merged (City Sample peaks about 0.5 GB over ready). Since steps 1 and 4 a
	 * server holds no extra copy of the instance lists, so they add nothing.
	 */
	static constexpr double LoadBytesPerInstance = 0.0;
	static constexpr double LoadBytesPerEntity = 2048.0;

	/** Mantle's biggest hosted server, 4 vCPU and 8 GB. */
	static constexpr double LargestHostedServerMB = 8192.0;

	/**
	 * What that server has for the world beside the engine, 100 players and room for spikes: 6 GB once ready and 7 GB at the load's peak
	 * (Joshua, 2026-11-22, from step 9's calibration: City Sample measured 5.6 GB ready with no players, and 50 players add about 0.35 GB).
	 * BaseMB is part of the engine's share, so the estimate is compared without it.
	 */
	static constexpr double HostedWorldReadyMB = 6144.0;
	static constexpr double HostedWorldPeakMB = 7168.0;

	/**
	 * The same share on the two smaller hosted servers (plan section 2.1's table), which the backend's session start sizes a
	 * server by: 1.5 vCPU and 3 GB (up to 16 players), and 2 vCPU and 4 GB (up to 50).
	 */
	static constexpr double SmallHostedWorldReadyMB = 1638.0;
	static constexpr double SmallHostedWorldPeakMB = 2048.0;
	static constexpr double MediumHostedWorldReadyMB = 2253.0;
	static constexpr double MediumHostedWorldPeakMB = 2765.0;

	FMantleServerMemoryCounts Counts;

	/** The process's memory once the place is ready, no players. */
	double ReadyMB = 0.0;

	/** The process's memory at the load's peak. */
	double PeakMB = 0.0;

	/** Both fit the biggest hosted server's world share; false means community servers only. */
	bool bFitsHosted = true;

	static FMantleServerMemoryEstimate Of(const FMantleServerMemoryCounts& InCounts);

	/** Adds one entity of the root or a cell to OutCounts. */
	static void AddEntity(const FMantleEntity& Entity, FMantleServerMemoryCounts& OutCounts);

	/** Adds a manifest's StaticMesh entries (each id once, with its bytes) and its heightfields' samples (from their byte counts; one not uploaded yet counts nothing). */
	static void AddManifest(TConstArrayView<FMantleAssetRef> Assets, FMantleServerMemoryCounts& OutCounts);

	/**
	 * Writes a built mesh's shape on its manifest entry (ServerVertices, ServerCollisionTriangles), for AddManifest: a server's place file says
	 * only how many bytes a mesh has, so it counts again with this once the place is built. A mesh with no render data leaves the entry as it is.
	 */
	static void SizeFromBuiltMesh(const UStaticMesh& Mesh, FMantleAssetRef& InOutAsset);

	/**
	 * Adds every cell's entities, instances and solid, as its cell index states them (what the backend stores too). A dedicated server
	 * counts its place this way once the index is read, before it reads any cell file.
	 */
	static void AddCellIndex(const FMantleCellIndex& Index, FMantleServerMemoryCounts& OutCounts);

	/** "world_gb=6.18 peak_gb=6.88 fits=hosted entities=... instances=... solid=... meshes=... meshBytes=... terrainSamples=... meshVertices=... collisionTriangles=... unsizedMeshBytes=...", for log lines: world_gb is ReadyMB. */
	FString Fields() const;

	/**
	 * What a creator reads: "Estimated server memory: 3.6 GB (5.1 GB while loading). Fits a hosted server." When it does not fit, the
	 * sentence says this world will only run on community servers.
	 */
	FString Describe() const;

	/** Megabytes as gigabytes with one decimal ("3.6"). */
	static FString Gigabytes(double MB);
};
