// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "HAL/ThreadSafeBool.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "MantleNaniteSideFile.h"
#include "MantleStaticMeshReader.h"
#include "Templates/Function.h"

struct FMeshDescription;
class FMantleAssetStore;
struct FMantleContentHash;
class UMantleMeshCollisionSource;
class UMaterialInterface;
class UObject;
class UStaticMesh;
struct FMantleMeshLumenData;
struct FStaticMeshVertexBuffers;
class FStaticMeshRenderData;
struct FMantleStaticMeshData;

/** One slot per entry of SlotNames, in slot order. */
struct FMantleStaticMeshSlots
{
	TArray<FName> SlotNames;

	/**
	 * Per LOD, the material slot of each render section, keyed by the section's first index in the built index buffer: one per polygon group that kept a triangle (the fast
	 * build writes each group's triangles contiguously, in creation order, and makes no section for an empty one).
	 */
	TArray<TMap<uint32, int32>> SlotByFirstIndex;

	/**
	 * #189: per slot (SlotNames order), the world centimeters one UV unit spans on UV channels 0 to 3 (0 where a channel has no triangle with area), by the
	 * engine's own rule (FMantleRuntimeStaticMeshBuilder::ComputeSlotUVDensities). The texture streamer sizes a texture by it: a runtime material has no
	 * streaming data of its own, so the engine falls back to the mesh slot's density (TextureStreamingBuild.cpp, ProcessMaterial). Empty: every slot says 1.
	 */
	TArray<FVector4f> UVDensities;
};

/** What a mesh's drawing data is filled for, from the build's settings and the mesh (FMantleRuntimeStaticMeshBuilder::RenderFillFor). */
struct FMantleRenderFill
{
	bool bFullPrecisionUVs = false;

	/** The index buffer keeps its CPU copy: the mesh allows CPU access. */
	bool bIndexCPUAccess = false;

	/** The position, color, tangent and UV buffers keep their CPU copies (KeepsVertexCPUCopies). */
	bool bVertexCPUCopies = false;

	bool operator==(const FMantleRenderFill& Other) const
	{
		return bFullPrecisionUVs == Other.bFullPrecisionUVs && bIndexCPUAccess == Other.bIndexCPUAccess && bVertexCPUCopies == Other.bVertexCPUCopies;
	}
};

/**
 * An MRM2's drawing data: everything FMantleRuntimeStaticMeshBuilder::Build does that touches no engine object, so it is made on a worker
 * (FMantleRuntimeStaticMeshBuilder::Prepare) and the game thread only hands it to the mesh. A 300,000 triangle mesh is 65 ms or more of it on the game thread.
 */
struct FMantlePreparedStaticMesh
{
	// Out of line (MantleRuntimeStaticMeshBuilder.cpp): FStaticMeshRenderData is only forward-declared here.
	FMantlePreparedStaticMesh();
	~FMantlePreparedStaticMesh();
	FMantlePreparedStaticMesh(FMantlePreparedStaticMesh&&);
	FMantlePreparedStaticMesh& operator=(FMantlePreparedStaticMesh&&);
	FMantlePreparedStaticMesh(const FMantlePreparedStaticMesh&) = delete;
	FMantlePreparedStaticMesh& operator=(const FMantlePreparedStaticMesh&) = delete;

	/** Every LOD's buffers and sections, not yet on the GPU. BuildPrepared takes it. */
	TUniquePtr<FStaticMeshRenderData> RenderData;

	/** What it was filled for: a build with other settings refuses it. */
	FMantleRenderFill Fill;

	FMantleStaticMeshSlots Slots;

	/** Per LOD, the texture coordinate channels its file authored. */
	TArray<int32> AuthoredChannels;

	int32 Dropped = 0;
	int32 Triangles = 0;

	/** What the buffers hold: the decodes in flight are counted by it. */
	int64 GetAllocatedBytes() const;
};

/**
 * The collision of an MRM2 without its mesh: LOD0's triangles as the engine would read them back from a mesh built with collision, and the file's simple shapes. Made on any thread
 * (FMantleRuntimeStaticMeshBuilder::PrepareCollision).
 */
struct FMantlePreparedCollision
{
	/** Numbered by first use across the sections, in file order. */
	TArray<FVector3f> Vertices;
	TArray<FTriIndices> Indices;

	/** Per triangle, its section's material slot. */
	TArray<uint16> MaterialIndices;

	/** The file's simple collision. When it answers complex queries too there are no triangles. */
	FMantleStaticMeshCollision Simple;

	int64 GetAllocatedBytes() const;
};

namespace Nanite
{
	struct FResources;
}

/**
 * A mesh's Nanite side file already read into the engine's Nanite data (FMantleRuntimeStaticMeshBuilder::ReadNanite), on any thread: reading a big file is a copy of all of
 * it (110 MB, 20 ms for the biggest mesh of the Medieval place), which the game thread's frame cannot afford. The build then takes the data instead of reading the file.
 */
struct FMantlePreparedNanite
{
	FMantlePreparedNanite();
	~FMantlePreparedNanite();

	/** Set by the reader, as its last write, when it is done (read or refused); read by the game thread before it touches the rest. */
	FThreadSafeBool bDone;

	/** True when the file was this mesh's and this engine's and was read; else Reason says why not. */
	bool bRead = false;
	FString Reason;
	TUniquePtr<Nanite::FResources> Resources;
	TArray<int32> SlotToPublished;

	/** What the file's streamed pages add up to (0: it has none). */
	FMantleNaniteStreamedBlock Streamed;
};

struct FMantleStaticMeshBuildParams
{
	/** The material every slot starts with; the engine's default material when null. Place meshes get theirs per slot from the place file. */
	UMaterialInterface* Material = nullptr;

	/** Keep CPU copies of the index buffer (collision or authority on a server reads them). */
	bool bAllowCPUAccess = false;

	/**
	 * Complex-as-simple collision: the render triangles are the collision (double-sided), which is
	 * what place geometry needs for character movement on clients and authority on the dedicated
	 * server. Implies CPU access, since a non-editor build reads the triangles back from the render
	 * data to cook them.
	 */
	bool bComplexCollision = false;

	/**
	 * With bComplexCollision, for an MRM2 that carries simple collision: build its boxes, spheres,
	 * capsules and convex hulls into the body setup instead, with the trace flag the upload asked for
	 * (CTF_UseSimpleAsComplex, or CTF_UseSimpleAndComplex, which keeps the triangles for complex queries). Off, or
	 * for a mesh without simple collision, the collision is complex-as-simple as above.
	 */
	bool bUseSimpleCollision = true;

	/**
	 * Build an MRM2's authored lower LODs, switched at its screen sizes. Off, only LOD0 is built:
	 * what a dedicated server wants, since it never draws and its collision is LOD0's.
	 */
	bool bBuildLowerLODs = true;

	/**
	 * With bComplexCollision: cook the collision now, on the game thread. Off, the caller cooks it
	 * (UBodySetup::CreatePhysicsMeshesAsync), as the place asset loader does to keep large meshes off
	 * the frame.
	 */
	bool bCookCollisionNow = true;

	/**
	 * False builds a CPU-only mesh for collision: no render resources (GPU buffers, ray tracing representation),
	 * everything else as usual. A build also skips them in a cooked process that can never render
	 * (!FApp::CanEverRenderOrProduceRenderData: a dedicated server, a cooked -NullRHI run), where the engine
	 * refuses to initialize them (UStaticMesh::InitResources asserts). An uncooked process (the editor, a
	 * commandlet) initializes them as before. See FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources.
	 */
	bool bInitRenderResources = true;

	/**
	 * #149: the mesh's baked Lumen data (FMantleMeshLumenFile), or null. The build takes both halves (they move to
	 * LOD0's DistanceFieldData and CardRepresentationData, which the mesh then owns) before the render resources
	 * are initialized, so the scene proxy finds them: Lumen's software tracing and distance field lighting see the
	 * mesh. Left alone on a build without render resources.
	 */
	FMantleMeshLumenData* Lumen = nullptr;

	/**
	 * The inflated head (piece 0) of the mesh's Nanite file (FMantleNaniteSideFile::ReadHead), or null. The build reads
	 * it into the mesh's Nanite data before the render resources are initialized, next to the Lumen data, so the scene proxy draws the
	 * full-detail model where the built LOD0 is only Nanite's reduced stand-in. The built LODs, collision, Lumen data and ray tracing stay
	 * as they are. A file for another engine, another mesh (NaniteMeshTag), another slot order, or a damaged one is logged
	 * ("MANTLE_NANITE") and the mesh builds as today. Needs NaniteTable.
	 */
	const TArray<uint8>* NaniteFile = nullptr;

	/**
	 * The container's table of that file (shared with the mesh's page store), and where the file is on disk: the streamed pages are read from it, one page at a time, for as long as
	 * the mesh lives (FMantleNanitePageSource). Nothing of them is held in memory.
	 */
	TSharedPtr<const FMantleNaniteTable, ESPMode::ThreadSafe> NaniteTable;
	FString NanitePath;

	/** The file's hash in NaniteAssetStore, which the page store pins for as long as the mesh lives (the asset set's own pin goes with its builds). Both null: the file is not pinned (tests). Valid during the build call. */
	TSharedPtr<FMantleAssetStore> NaniteAssetStore;
	const FMantleContentHash* NaniteHash = nullptr;

	/** The Nanite root pages the caller still has room for (its budget less what it has attached): a file with more is not attached and the mesh draws plain. MAX: no limit. */
	int64 NaniteRootPagesLeft = MAX_int64;

	/** NaniteFile, already read on a worker (ReadNanite): the build takes this instead of reading the bytes. Needs NaniteFile set too (it says the mesh has a file). */
	FMantlePreparedNanite* NaniteRead = nullptr;

	/** The mesh upload's hash ("sha256:<hex>") the NaniteFile must belong to. */
	FString NaniteMeshTag;

	/** Outer of the new mesh; the transient package when null. */
	UObject* Outer = nullptr;

	/** Name of the new mesh; a unique generated one when None. */
	FName Name;
};

/**
 * Builds a transient, renderable UStaticMesh from a cooked mesh at runtime, through the engine's own
 * runtime path: UStaticMesh::BuildFromMeshDescriptions with the fast build a non-editor client
 * requires. No editor code.
 *
 * MRM2 (FMantleStaticMeshReader): uploaded place meshes and rigid accessories. Every
 * attribute is taken as cooked: positions, normals, tangents with their binormal sign, UVs and vertex
 * colors; nothing is recomputed. Indices keep glTF's order, which in Epic's axis convention is
 * already Unreal's front face (never reversed here). One polygon group per section in table (draw)
 * order; material slot i is the section whose MaterialIndex is i and is named after that section's
 * material, so a component's SetMaterial(i) and a place's materials[i] address the same slot.
 * A second UV channel when the LOD carries UV1; the authored lower LODs (each a mesh
 * description of its own, its sections bound to LOD0's slots) with the file's screen sizes
 * (FStaticMeshRenderData::ScreenSize); and the file's simple collision in the body setup
 * (bUseSimpleCollision).
 *
 * Triangles naming a vertex twice are dropped (the mesh description refuses them).
 *
 * Game thread (creates a UObject and its render resources). Under -NullRHI the mesh builds with its
 * CPU data and no GPU resources.
 */
class MANTLERUNTIME_API FMantleRuntimeStaticMeshBuilder
{
public:
	/**
	 * Whether a runtime-built mesh gets render resources: bRequested (the build params' bInitRenderResources) and
	 * a process the engine lets initialize them (FApp::CanEverRenderOrProduceRenderData). A dedicated server builds its meshes for collision only, and
	 * UStaticMesh::InitResources asserts there. The static mesh and terrain builders share this one answer.
	 */
	static bool ShouldInitRenderResources(bool bRequested);

	/**
	 * Whether the mesh's vertex buffers (position, colour, tangent and UV) keep their CPU copies after the GPU upload: when the mesh allows CPU access (collision reads the
	 * triangles back) or when it gets no render resources (nothing uploads them). A mesh that is only drawn keeps none: about its vertex data again in RAM otherwise (the engine's
	 * fast build asks for the copy on every buffer, and the index buffer already follows the mesh's flag).
	 */
	static bool KeepsVertexCPUCopies(bool bMeshCPUAccess, bool bInitRenderResources);

	/** What a build of Mesh with Params fills its drawing data for. Any thread. */
	static FMantleRenderFill RenderFillFor(const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params);

	/**
	 * A new mesh's render data from its LODs' descriptions (models, terrain, water): buffers, sections and bounds, the arrays the engine's UStaticMesh::BuildFromMeshDescription
	 * would make, byte for byte, with the UVs cut to AuthoredChannels (1 where the list is short). A section's material is the first of SlotNames that names its polygon group.
	 * Each description needs its triangles and, per LOD, at least AuthoredChannels UV channels. Null when there are no LODs or too many. Any thread; touches no engine object.
	 */
	static TUniquePtr<FStaticMeshRenderData> MakeRenderData(TConstArrayView<const FMeshDescription*> Descriptions, TConstArrayView<int32> AuthoredChannels,
		TConstArrayView<FName> SlotNames, const FMantleRenderFill& Fill);

	/**
	 * The one hand-over of a made render data to a new, transient mesh: the data, BeforeInit, then, when the mesh gets render resources, ray tracing and InitResources; the
	 * extended bounds, the engine's default screen sizes and an empty body. The mesh's slots, bAllowCPUAccess and bSupportRayTracing are set before. False when there is no
	 * data, the mesh is already built, or no body was made. Game thread.
	 */
	static bool BuildRenderData(UStaticMesh& Mesh, TUniquePtr<FStaticMeshRenderData>&& Data, bool bInitRenderResources, TFunctionRef<void(FStaticMeshRenderData&)> BeforeInit);

	/**
	 * #189: each slot's UV density (FMantleStaticMeshSlots::UVDensities) from every LOD's triangles, as the engine computes it in the editor (UVChannelDensity.h
	 * FUVDensityAccumulator, StaticMesh.cpp FStaticMeshRenderData::ComputeUVDensities and UStaticMesh::UpdateUVChannelData, all editor-only):
	 * - per polygon group and UV channel, each triangle with area weighs sqrt(area) and has density sqrt(area / UV area);
	 * - the lowest and highest 10% by density are dropped and the rest averaged by weight;
	 * - a slot is the weight-averaged mean of every LOD's groups that draw it.
	 * Only each LOD's AuthoredChannels are read (the rest are copies of channel 0). Any thread.
	 */
	static void ComputeSlotUVDensities(TConstArrayView<const FMeshDescription*> Descriptions, TConstArrayView<int32> AuthoredChannels, const TArray<FName>& SlotNames,
		TArray<FVector4f>& OutDensities);

	/**
	 * Null, with the reason logged as "MANTLE_STATICMESH FAIL ..." and returned in OutError, when the
	 * mesh is empty, its arrays disagree, an index is out of range, a position is not finite, no
	 * triangle survives, or it is called off the game thread (FMantleStaticMeshReader's output is never
	 * inconsistent). Prepare and BuildPrepared in one call.
	 */
	static UStaticMesh* Build(const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params, FString* OutError = nullptr);

	/**
	 * The mesh description of every LOD of an MRM2 (the lower ones only with bBuildLowerLODs), its UV channels filled: what Prepare fills the drawing data from. Any thread.
	 * False, with the reason logged as "MANTLE_STATICMESH FAIL ..." and returned in OutError, when the mesh is inconsistent.
	 */
	static bool Describe(const FMantleStaticMeshData& Mesh, bool bBuildLowerLODs, TArray<FMeshDescription>& OutDescriptions, FMantleStaticMeshSlots& OutSlots,
		TArray<int32>& OutAuthoredChannels, int32& OutDropped, FString* OutError = nullptr);

	/**
	 * The first half of Build for an MRM2, on ANY thread: the render data of every LOD and the slots' UV densities. Of Params only the settings are read (LODs, collision,
	 * CPU access, render resources). Touches no engine object. False, as Describe, when the mesh is inconsistent.
	 */
	static bool Prepare(const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params, FMantlePreparedStaticMesh& Out, FString* OutError = nullptr);

	/**
	 * The second half, on the game thread: the UStaticMesh, the prepared render data, Nanite and Lumen data, render resources, collision. Mesh is the same data Prepare read
	 * (the screen sizes and the simple collision come from it) and Params the same settings. The result is the one Build would make.
	 */
	static UStaticMesh* BuildPrepared(const FMantleStaticMeshData& Mesh, FMantlePreparedStaticMesh&& Prepared, const FMantleStaticMeshBuildParams& Params, FString* OutError = nullptr);

	/**
	 * The collision half of an MRM2 alone, on ANY thread: the same checks and the same errors as Prepare makes of LOD0, and the triangles a mesh built with collision would give the cook.
	 * No UVs: the engine copies them only for physical material masks and UVs from hit results, neither of which a place mesh uses.
	 */
	static bool PrepareCollision(const FMantleStaticMeshData& Mesh, FMantlePreparedCollision& Out, FString* OutError = nullptr);

	/**
	 * A body setup for a prepared collision, set up as Build sets up a mesh's and owned by the returned source, which the caller keeps alive until AttachCollisionBody. Not cooked: the
	 * caller cooks it with UBodySetup::CreatePhysicsMeshesAsync (the synchronous cook does nothing for it outside the editor). Game thread.
	 */
	static UMantleMeshCollisionSource* MakeCollisionBody(FMantlePreparedCollision&& Prepared);

	/**
	 * Makes a mesh built without collision solid: puts the source's cooked body on it, turns its sections' collision on and gives it the navigation collision a solid mesh has. The mesh,
	 * its render data and the components drawing it are left as they are. Game thread.
	 */
	static void AttachCollisionBody(UStaticMesh& Mesh, UMantleMeshCollisionSource& Source);

	/** The size of a Nanite file from which reading it is done on a worker (a smaller one is read in the build: under a millisecond on the game thread, and no frame of waiting). */
	static constexpr int64 NaniteReadOffThreadBytes = 4 * 1024 * 1024;

	/** Whether a Nanite file whose root data is this many bytes is read on a worker: NaniteReadOffThreadBytes or more (a version 2 file's root data is at most about 1 MiB, however big the file). */
	static bool ShouldReadNaniteOffThread(int64 FileBytes);

	/** Reads the file's head (FMantleNaniteSideFile::Read, which checks the tag, the engine, the layout and the table) into Out, any thread, and sets Out.bDone last. Out.bRead says whether it was usable. */
	static void ReadNanite(const TArray<uint8>& Head, const FString& MeshTag, const FMantleNaniteTable& Table, FMantlePreparedNanite& Out);

	/**
	 * Says in what a build of a mesh with a Nanite file attached what it did with it, for the asset set: the root pages and root bytes that went into the engine's Nanite data
	 * (0, 0 when the mesh has none).
	 */
	static void GetNaniteAttached(const UStaticMesh& Mesh, int32& OutRootPages, int64& OutRootBytes);
};
