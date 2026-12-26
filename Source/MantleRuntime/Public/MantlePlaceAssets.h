// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Containers/Ticker.h"
#include "MantleApiClient.h"
#include "MantleAssetStore.h"
#include "MantleCellAssetUse.h"
#include "MantleCustomAvatar.h"
#include "MantleHeightfieldReader.h"
#include "MantleNaniteSideFile.h"
#include "MantlePlaceMaterial.h"
#include "MantlePlaceTypes.h"

#include "MantleRuntimeTextureBuilder.h"
#include "MantleSoundReader.h"
#include "MantleStaticMeshReader.h"
#include "MantleVehicleAsset.h"
#include "MantleWeaponAsset.h"
#include "MantleWheelAsset.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"

class UBodySetup;
class UMaterialInterface;
class UMantleBuiltVehicle;
class UMantleBuiltWeapon;
class UMantleBuiltWheel;
class UObject;
class USkeletalMesh;
class UStaticMesh;
class UTexture;
struct FMantleAnimClip;
struct FMantlePreparedMeshLumen;
struct FMantlePreparedNanite;
struct FMantlePreparedStaticMesh;
struct FMantlePreparedCollision;
struct FMantleSkinnedMesh;
struct FMantleTerrainWeights;

/**
 * How much Nanite data a frame may register. The engine's streaming manager copies every root page of every mesh added since the last frame in one go, with no limit
 * (NaniteStreamingManager.cpp ProcessNewResources), at about 0.08 to 0.20 ms a MiB on the render thread (measured, S3-A3 scaling table); so the asset set lets a frame build meshes whose root data adds up to
 * BytesPerFrame, and one bigger mesh gets a frame to itself.
 */
struct MANTLERUNTIME_API FMantleNaniteFrameLimit
{
	static constexpr int64 BytesPerFrame = 8 * 1024 * 1024;

	/**
	 * Whether a mesh with MeshBytes of Nanite root data may be built in a frame that has already taken TakenBytes. A mesh with none (0) always may. Once an earlier mesh of
	 * this frame had to wait (bEarlierWaiting) no later one with Nanite data goes ahead of it: the order is kept. Else a frame that took nothing builds any mesh, however big
	 * (it gets the frame to itself), and one that took something builds it only if the two fit in BytesPerFrame (exactly BytesPerFrame fits).
	 */
	static bool MayBuild(int64 TakenBytes, int64 MeshBytes, bool bEarlierWaiting);
};

/**
 * The Nanite root pages the asset set will have attached at once. The engine's root pool has a hard ceiling (NaniteStreamingManager.cpp:299-304 and 646-648: (2048 MB less the
 * streaming pool) / 32 KB = 49,152 pages with a 512 MB pool (the ceiling this budget is taken from; DefaultEngine.ini now has 256 MB, which allows more), on Nvidia and Intel cards; about twice that on AMD) guarded only by a check that a shipping
 * build does not run, and nothing else counts against it. Past the budget a mesh is drawn as its plain model. Pages, not bytes: a root page is 32 KB of GPU memory whatever it holds.
 */
struct MANTLERUNTIME_API FMantleNaniteRootPages
{
	/** The engine's ceiling for the root pool with our streaming pool (512 MB at most): (2048 MB - 512 MB) / 32 KB. A smaller pool raises it. */
	static constexpr int64 EngineCeilingPages = (2048 - 512) * 1024 * 1024 / 32768;

	/**
	 * What the asset set may attach: 36,864 pages = 1.125 GB, 75% of the ceiling. The rest (12,288 pages, 384 MB) is left for what the count cannot see: a mesh needs one
	 * run of free pages as long as itself (a 2,863-page whole-resident mesh needs 2,863 in a row after others were freed), the pool grows in 16 MB steps, meshes released
	 * here live until the next garbage collection, and anything else registered in the process. Medieval's version 1 files attach 26,958 pages over a whole run (73% of this)
	 * and its version 2 files about 2,500 (at most 32 root pages a mesh), so today's places stay under it.
	 */
	static constexpr int64 BudgetPages = 36864;

	/** Whether Attached pages and a mesh of MeshPages fit in the budget. */
	static bool Allows(int64 Attached, int64 MeshPages);
};

/** What one resolve call got back. */
struct MANTLERUNTIME_API FMantleAssetResolveResult
{
	/** The request was answered and read. False: every id asked failed with Error, and is retried. */
	bool bSuccess = false;

	int32 StatusCode = 0;
	FString Error;

	/** The assets found. May hold ids not asked for (a material's textures). */
	TArray<FMantleUploadedAsset> Assets;

	/** Ids the API does not know: a permanent failure. */
	TArray<FString> Missing;

	/** Ids that failed on their own (a per-id fallback's transient error), with the reason; retried. */
	TMap<FString, FString> Failed;
};

/**
 * Turns uploaded asset ids into what to download: POST /assets/resolve (or the per-id GET
 * /assets/:id fallback) in the client, POST /server/assets/resolve on a dedicated server, a stub in
 * tests.
 */
class MANTLERUNTIME_API IMantleAssetResolver
{
public:
	virtual ~IMantleAssetResolver() = default;

	/** Called on the game thread with at most FMantleApiClient::MaxIdsPerResolve ids. OnDone exactly once, from any thread. */
	virtual void Resolve(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone) = 0;
};

/** The loader's knobs. ForThisProcess reads [Mantle.PlaceAssets] in the game ini over these defaults. */
struct MANTLERUNTIME_API FMantlePlaceAssetSettings
{
	/**
	 * Resolve, download and build textures and materials. Off on a dedicated server: nothing renders
	 * there, so it resolves and downloads meshes only (for collision) and never touches a material, a
	 * sound, a skeletal mesh or a clip (a skeletal mesh has no collision).
	 */
	bool bRenderAssets = true;

	/** Resolve requests in flight at once. */
	int32 MaxConcurrentResolves = 2;

	/** Attempts per id before a resolve failure is final. */
	int32 MaxResolveAttempts = 3;

	/**
	 * More tries for what the network or the server failed for now (no answer, a 5xx, 408 or 429): that many resolves past MaxResolveAttempts, and that many
	 * more store requests for a file, after 2 s, doubling. Four ride out well over half a minute without a connection; then it fails, so a join never waits for ever.
	 */
	int32 MaxNetworkRetries = 4;

	/** Store requests outstanding at once (the store itself caps concurrent downloads). */
	int32 MaxOutstandingFetches = 24;

	/**
	 * Decodes (MRM2 read, material parse, texture decode) running on background tasks at once. A finished one is counted out only at the next Pump, so this is also the
	 * most files that start unpacking in a frame: at 4 a first visit to a big place left the road's own file waiting 5 s behind a thousand others, so the car reached ground that was not built yet (its collision gate closed).
	 * A dedicated server keeps 4 (ForThisProcess).
	 */
	int32 MaxConcurrentDecodes = 16;

	/**
	 * Collision parts unpacking at once, counted apart from the files above: a part is about a kilobyte, so at 4 a frame a few thousand of them held every other file for seconds.
	 * The bodies are still made inside the build slice.
	 */
	int32 MaxConcurrentPartDecodes = 16;

	/** Downloaded or decoded bytes waiting for the game thread; no new download starts above it. */
	int64 MaxPendingBuildBytes = 512ll * 1024 * 1024;

	/** Game-thread time spent building per Pump; at least one build always runs. */
	double BuildSliceMs = 8.0;

	/** Cook mesh collision on a worker (UBodySetup::CreatePhysicsMeshesAsync) rather than in the build slice. */
	bool bAsyncCollisionCook = true;

	/** Largest GPU footprint of one texture (FMantleTextureBuildParams::MaxGpuBytes). */
	int64 MaxTextureGpuBytes = 24ll * 1024 * 1024;

	/** Seconds between progress log lines while loading; 0 turns them off. */
	double ProgressLogSeconds = 2.0;

	/** Pump from the core ticker every frame. Tests turn it off and pump by hand. */
	bool bAutoPump = true;

	/**
	 * Download, unpack and attach the Nanite files the manifest names for its meshes. Decided before anything is downloaded:
	 * ForThisProcess turns it on only where bRenderAssets is on and this machine's graphics run Nanite
	 * (FMantleNaniteSideFile::CanRunNanite), so a server or a machine without Nanite never fetches one. Off in a default-built settings
	 * (tests build settings by hand and turn it on).
	 */
	bool bLoadNanite = false;

	/** Where bytes come from; the process's store when null. */
	TSharedPtr<FMantleAssetStore> Store;

	/** How ids resolve; the API's when null (the server form when bRenderAssets is off on a dedicated server). */
	TSharedPtr<IMantleAssetResolver> Resolver;

	/**
	 * FMantlePlaceAssets::PrepareManifestOnly takes at most this many of the manifest's
	 * uploaded assets that no entity uses, and at most MaxManifestOnlyBytes of them by the
	 * manifest's own sizes; the rest are skipped with a log line, and a script that asks for one is
	 * told it was not downloaded. Bounds what a place can make every joining player download for
	 * things it may never spawn.
	 */
	int32 MaxManifestOnlyAssets = 64;
	int64 MaxManifestOnlyBytes = 256ll * 1024 * 1024;

	/** This process's settings: bRenderAssets off on a dedicated server, the ini's knobs over the defaults. */
	static FMantlePlaceAssetSettings ForThisProcess();

	/**
	 * This process's settings for PrepareManifestOnly: ForThisProcess at a gentler pace (one
	 * resolve, four downloads and two decodes at a time, a 2 ms build slice), since it runs while
	 * the place is already being played.
	 */
	static FMantlePlaceAssetSettings ForManifestOnly();
};

/** Where an uploaded id stands in the live sets, for a caller that can wait for it (a script's spawn). */
enum class EMantleLiveAssetState : uint8
{
	/** No live set prepared it (not in the place, or skipped over the manifest-only cap). */
	NotPrepared,

	/** A live set is resolving, downloading or building it. */
	Loading,

	/** Built: FindLiveMesh / FindLiveMaterial return it. */
	Ready,

	/** It could not be loaded; the reason comes with it. */
	Failed,
};

/** Counts and bytes of a loading place, for a progress bar. */
struct MANTLERUNTIME_API FMantlePlaceAssetProgress
{
	int32 TotalCount = 0;
	int32 ReadyCount = 0;
	int32 FailedCount = 0;

	/** Cooked bytes of the distinct assets resolved so far (grows as materials reveal their textures). */
	int64 TotalBytes = 0;

	/** Bytes of assets already fetched plus bytes received so far for the ones downloading. */
	int64 DoneBytes = 0;

	bool IsComplete() const { return TotalCount > 0 && ReadyCount + FailedCount >= TotalCount; }
};

/** What preparing a place's uploaded assets came to. */
struct MANTLERUNTIME_API FMantlePlaceAssetsResult
{
	/**
	 * Every asset resolved and built. Sounds count once they have settled: OnDone can fire before
	 * they have (they never hold up the place), and the result is completed when they do.
	 */
	bool bSuccess = false;

	/** One per asset that could not be resolved, downloaded or built: Path names the kind and id. */
	TArray<FMantleParseError> Errors;

	int32 Meshes = 0;
	int32 Materials = 0;
	int32 Textures = 0;

	/** Creator vehicles built. */
	int32 Vehicles = 0;

	/** Uploaded sounds decoded. Filled in once they settle (FMantlePlaceAssets::AreSoundsSettled). */
	int32 Sounds = 0;

	/** Uploaded skeletal meshes built and clips decoded. */
	int32 SkeletalMeshes = 0;
	int32 Clips = 0;
	/** Terrain heightfields decoded. The server needs them too: they are the terrain's collision. */
	int32 Heightfields = 0;

	/** Dedicated server: material slots it did not resolve (nothing renders there). */
	int32 SkippedMaterials = 0;

	/** Dedicated server: uploaded sounds it did not resolve (nothing is heard there). */
	int32 SkippedSounds = 0;

	/** Dedicated server: uploaded skeletal meshes it did not resolve (nothing renders there; it reads each clip's header for its length). */
	int32 SkippedSkeletal = 0;

	/** Cooked bytes of every distinct asset, and how many of them came over the network. */
	int64 Bytes = 0;
	int64 DownloadedBytes = 0;

	double Seconds = 0.0;

	FString ErrorSummary() const
	{
		TArray<FString> Lines;
		for (const FMantleParseError& Error : Errors)
		{
			Lines.Add(Error.ToString());
		}
		return FString::Join(Lines, TEXT("\n"));
	}
};

DECLARE_DELEGATE_OneParam(FMantlePlaceAssetsDone, const FMantlePlaceAssetsResult&);

/**
 * A place's uploaded assets (ast_u ids), resolved, downloaded, decoded and built before the place
 * builder spawns anything: Fab F8.
 *
 *   resolve   Ids to {kind, url, cookedHash, cookedBytes} in batches (IMantleAssetResolver). A
 *             material's textures are resolved once the material is (its cookInfo names them) and
 *             again from its document, which is the truth.
 *   fetch     Through FMantleAssetStore: content-addressed, verified against the cooked BLAKE3,
 *             coalesced per hash, cached across joins, pinned while this set lives.
 *   decode    On background tasks: MRM4 meshes, material documents, textures (with the
 *             material-slot fix-ups: normal green flipped to Unreal's, a BC4 ORM expanded).
 *   build     On the game thread in time slices: UStaticMesh with complex-as-simple collision
 *             cooked on a worker, UTexture2D, and a UMaterialInstanceDynamic of M_MantlePlace once
 *             its textures are built.
 *
 * Deduplicated by content: one download, decode and build per (cooked hash, use), however many ids
 * or entities share it, and an object still alive from an earlier set (the same place rebuilt) is
 * reused without any of the three.
 *
 * A Decal's textures are records of their own, read in the decal's roles, and built like a
 * material's. A dedicated server resolves and builds meshes only, and skips every material (and so
 * every texture) and every sound. While the set lives, FMantleAssetLibrary::LoadMesh/LoadMaterial/
 * LoadTexture answer its ids (the newest live set first), which is how the unchanged
 * FMantlePlaceBuilder finds them. A failed asset is an error naming its id, reported in the result
 * and logged, never a silent stand-in.
 *
 * Sounds (a SoundEmitter's uploaded sound, any sound the manifest lists, which scripts
 * may play through Sounds:Play, and a creator vehicle's horn) take the same resolve, fetch and decode path (MAU1
 * read on a background task) but never hold up the place: OnDone fires once everything else has
 * settled, sounds download after every other asset has started, and the builder binds each emitter
 * when its sound arrives (WhenLiveSoundSettles). Nothing is built on the game thread for a sound:
 * each emitter plays the shared decoded samples through its own UMantleSoundWave. The set keeps
 * pumping itself until its sounds have settled too.
 *
 * Skeletal meshes and clips (a SkeletalMesh entity's uploaded mesh and clip) hold the place up like
 * meshes: an MSK1 place skeletal mesh (role 3) is read on a background task and built on the game thread
 * as a USkeletalMesh on a transient skeleton of its own bones; a MAN1 place clip is read on a background
 * task and its decoded keys are the build (nothing is made on the game thread; each entity samples the
 * shared clip). A dedicated server resolves no skeletal mesh, and reads a clip only for its length (ClipEnded).
 *
 * A Terrain adds three uses: its heightfield (MHF1, read on a background task; the decoded
 * grid is the build, as a sound's samples are, and the place builder turns it into chunk meshes),
 * which a dedicated server needs as well because it is the terrain's collision; its weightmap, a
 * texture read as linear data; and each layer's material. The last two are skipped on a server. When
 * its layers name surfaces, the weightmap is also read on the CPU, on every net mode, into
 * the heaviest layer per texel (TerrainWeights), which is what a hit on the terrain resolves against.
 * Its grass (drawn only) takes its meshes and materials like a Scatter's, and its grass maps as
 * TerrainWeights that keep their pixels, off a dedicated server.
 *
 * Log markers: MANTLE_PLACE_ASSETS preflight/resolved/built/collision/skip/FAIL/READY/SOUNDS.
 *
 * Game thread, like the store it drives. Keep the returned reference for as long as the place built
 * from it exists.
 */
/**
 * The download tiers of a streaming asset set (FMantlePlaceAssets): what is resolved and fetched first. Urgent: what a holder of an urgent slot needs (a player's collision
 * streamer: the ground within about 256 m). Normal: every other cell's. Last: a far set's (a twin's), so a join's or a teleport's far ask never queues ahead of near cells.
 * Within a tier, first asked is first served.
 */
namespace MantleAssetTiers
{
	constexpr uint8 Urgent = 0;
	constexpr uint8 Normal = 1;
	constexpr uint8 Last = 2;

	/** A far set's holder is its cell's index plus this (FMantleCellStreamer's far sets). */
	constexpr int32 FarHolderBase = 1 << 30;

	/** A holder of a streamer's slot (FMantlePlaceCellAssets: slot << 32 | cell): Last for a far set, Urgent for a slot in UrgentSlots, else Normal. Pure. */
	MANTLERUNTIME_API uint8 TierOfHolder(int64 Holder, const TSet<int32>& UrgentSlots);
}

class MANTLERUNTIME_API FMantlePlaceAssets : public FGCObject, public TSharedFromThis<FMantlePlaceAssets>
{
public:
	UE_NONCOPYABLE(FMantlePlaceAssets);

	/** ast_u and 32 lowercase hex digits: an id the API resolves rather than the built-in library. */
	static bool IsUploadedId(const FString& Id);

	/**
	 * A SoundEmitter's sound that the live set answers: an uploaded id the built-in library
	 * does not know. A library entry wins, so a sound id the library resolves (tests register
	 * ast_u-shaped ids there) builds exactly as it did before uploaded sounds existed.
	 */
	static bool IsUploadedSoundId(const FString& Id);

	/**
	 * True when an entity of the place uses an uploaded mesh, material, (a Decal's) texture or (a
	 * VehicleSpawn's) vehicle, a Terrain (whose heightfield is always uploaded), or (off a
	 * dedicated server, which never hears or draws one) an uploaded sound, skeletal mesh or clip, or
	 * the manifest lists an uploaded sound (one scripts may play) or vehicle (a script can spawn it),
	 * or (off a dedicated server) a UI document shows an uploaded image:
	 * whether Prepare is needed at all. Other manifest entries alone (an uploaded thumbnail) do not count.
	 */
	static bool HasUploadedAssets(const FMantlePlace& Place);

	/**
	 * Starts preparing every uploaded asset the place's entities use. OnDone fires once on the game
	 * thread, from a later Pump, never from inside Prepare.
	 */
	static TSharedRef<FMantlePlaceAssets> Prepare(const FMantlePlace& Place, const FMantlePlaceAssetSettings& Settings,
		FMantlePlaceAssetsDone OnDone);

	/**
	 * True when the place's manifest lists uploaded meshes (and, when bRenderAssets, uploaded
	 * materials) that no entity uses: assets a script can spawn (Assets:Spawn) or swap onto an
	 * entity (Entity:SetMaterial). Prepare leaves those out, so they need PrepareManifestOnly. A
	 * vehicle's part meshes and materials are Prepare's, not these: they count as used once a
	 * live set has built the vehicle, so ask only after the place's own set has completed.
	 */
	static bool HasManifestOnlyAssets(const FMantlePlace& Place, bool bRenderAssets);

	/**
	 * Prepares the manifest-only assets HasManifestOnlyAssets describes, exactly as Prepare
	 * does the entities' (meshes with collision; materials and their textures only when
	 * Settings.bRenderAssets), up to Settings.MaxManifestOnlyAssets and MaxManifestOnlyBytes. Start
	 * it once the place is built, never before: the place and the join never wait for it. While it
	 * loads, GetLiveMeshState / GetLiveMaterialState say Loading for its ids.
	 */
	static TSharedRef<FMantlePlaceAssets> PrepareManifestOnly(const FMantlePlace& Place, const FMantlePlaceAssetSettings& Settings,
		FMantlePlaceAssetsDone OnDone);

	/**
	 * PrepareManifestOnly with ForManifestOnly settings for a place this process has just
	 * built, or null when the place has no manifest-only assets. Logs a summary when it completes.
	 * Keep the result exactly as long as the place's own set.
	 */
	static TSharedPtr<FMantlePlaceAssets> PrepareManifestOnlyForThisProcess(const FMantlePlace& Place);

	/**
	 * Prepare for a place that streams its cells (stage 2 of large places): the root's own assets as Prepare does, and the set then stays alive and pumping
	 * so that the cells' meshes and materials are added when a cell is wanted (AcquireEntityAssets) and taken away when no cell wants them (ReleaseEntityAssets).
	 * Root is the place as built (its manifest is the asset list of every cell too). Nothing else about the set changes: OnDone fires when the root's assets have.
	 */
	static TSharedRef<FMantlePlaceAssets> PrepareStreaming(const FMantlePlace& Root, const FMantlePlaceAssetSettings& Settings, FMantlePlaceAssetsDone OnDone);

	/**
	 * Server plan step 2: every uploaded mesh Root's manifest lists, built with collision, and nothing else (no material, sound, clip or side
	 * file). For a dedicated server whose place is still reading its cells: the manifest lists every asset the cells use (a publish refuses a
	 * cell that names one it does not), so the meshes are fetched and cooked while the cells load. Keep the set until the place's own set
	 * (Prepare, once the cells are in) has completed: that set then finds each mesh built ("reused from an earlier load") instead of fetching,
	 * reading and cooking it again. Start the place's own set only once this one has completed, or a mesh still building here is built twice.
	 * OnDone fires once on the game thread, from a later Pump. Log marker: MANTLE_PLACE_ASSETS manifest meshes.
	 */
	static TSharedRef<FMantlePlaceAssets> PrepareManifestMeshes(const FMantlePlace& Root, const FMantlePlaceAssetSettings& Settings, FMantlePlaceAssetsDone OnDone);

	/**
	 * Texture ids a feature asks for after the place is running, read with the Color role: today the minimap's picture tiles (#167), which no entity uses, so neither
	 * Prepare nor PrepareManifestOnly takes them (HasUploadedAssets, StartManifestOnly: nothing downloads while the minimap is off). A set of its own, on the settings the
	 * caller gives (a local preview gives its bundle's store and resolver, as for PrepareManifestOnly): the place's own set has completed and stops pumping, so records
	 * cannot be added to it. While it loads, GetLiveTextureState(Id, Color) says Loading; when a tile is built FindLiveTexture answers it, from the newest live set that has it.
	 * An id that is not an uploaded id is skipped, and so is every id on a dedicated server (Settings.bRenderAssets false: nothing there draws). Keep the result for as long as the
	 * textures are wanted: the set's built textures go with it. OnDone fires once on the game thread, from a later Pump. Log marker: MANTLE_PLACE_ASSETS on-demand textures.
	 */
	static TSharedRef<FMantlePlaceAssets> PrepareTextures(const TArray<FString>& Ids, const FMantlePlaceAssetSettings& Settings, FMantlePlaceAssetsDone OnDone);

	/**
	 * A Custom avatar's parts (#326): its body (a skeletal mesh), materials and clips, which Doc names, as an on-demand set (nothing on
	 * a machine that draws nothing). FindLiveSkeletalMesh / FindLiveMaterial / FindLiveClip answer for them while the set lives.
	 */
	static TSharedRef<FMantlePlaceAssets> PrepareCustomAvatar(const FMantleCustomAvatarDoc& Doc, const FMantlePlaceAssetSettings& Settings, FMantlePlaceAssetsDone OnDone);

	/** PrepareTextures with this process's settings (a preview process uses MantlePreviewAssets::PrepareTextures). Logs a summary when it completes. */
	static TSharedPtr<FMantlePlaceAssets> PrepareTexturesForThisProcess(const TArray<FString>& Ids);

	/** This set was made by PrepareStreaming. */
	bool IsStreaming() const { return bStreaming; }

	/**
	 * Holder (a cell of one streamer) wants the uploaded meshes and materials Entities use (FMantleCellAssetUse::NeedsOf). Each id is resolved, fetched, decoded and built
	 * once however many holders want it, with the mesh's Nanite and Lumen data and a material's textures, exactly as the root's are. A holder that holds something already
	 * is given it back first. Streaming sets only.
	 */
	void AcquireEntityAssets(int64 Holder, const TArray<FMantleEntity>& Entities, bool bLater = false);

	/** A holder that asked with bLater comes forward to its own download line (MantleAssetTiers::TierOfHolder), with everything its records name. */
	void HastenHolder(int64 Holder);

	/** Whether any file of a sooner line than Last is not on disk yet, or may still name one. A file that has failed, or is put off after failing, does not count. */
	bool HasFilesStillComing() const;

	/** What a holder's assets have come to: ids that are not built yet (and not failed), and ids that failed (the reasons are logged by the set once). Settled when nothing is pending. */
	struct FHolderAssets
	{
		TArray<FString> PendingIds;
		TArray<FString> FailedIds;
		bool IsSettled() const { return PendingIds.IsEmpty(); }
	};
	FHolderAssets GetHolderAssets(int64 Holder) const;

	/** Ground markers: how many of Holder's needs are still pending, and the times of the model that became solid last (or one that is not solid yet). */
	FMantleGroundAssets DescribeGround(int64 Holder) const;

	/** Ground markers: one MANTLE_HOLD_LAST line each for the mesh, material and texture built last, which is what a hold that has just ended waited for. */
	void LogHoldLast() const;

	/**
	 * Whether nothing Holder needs is pending: GetHolderAssets(Holder).IsSettled(), for a streamer that asks every tick while a cell waits (City Sample, 2026-11-22:
	 * 160 waiting far sets of thousands of needs each took 125 ms a frame through GetHolderAssets). It picks up at the need that was pending when it last looked,
	 * so a waiting holder costs about one lookup a call however many needs it has; once that walk reaches the end, every need is looked at again (one may have gone
	 * back to pending: a material wanted at full detail as the view comes near, a mesh to be made solid), so the answer is always GetHolderAssets'.
	 */
	bool IsHolderSettled(int64 Holder) const;

	/**
	 * For a hold that has stopped moving: one log line about the loader's queues, then one for each file the holders (with their cells' names) still wait for, MaxLines at
	 * most, saying where it stands and what it waits for (MANTLE_STALL).
	 */
	void LogStall(TConstArrayView<TPair<int64, FString>> Holders, int32 MaxLines) const;

	/** Needs IsHolderSettled has looked at, ever (tests: what a waiting holder costs). */
	int64 GetSettleLookups() const { return SettleLookups; }

	/**
	 * The holders of this streamer slot (FMantlePlaceCellAssets) come first in the download (MantleAssetTiers::Urgent): a player's collision streamer, whose cells are the
	 * ground near the player. Far sets always come last.
	 */
	void SetUrgentHolderSlot(int32 Slot) { UrgentSlots.Add(Slot); }

	/**
	 * The holders whose models go ahead of everything else still waiting to download, unpack and build: Front (what the player's gate can ask about next) before
	 * Next, and both before the usual lines, which keep their order and take one turn in NearTurns. The call replaces the last list; a holder let go leaves at once.
	 * Only holders that changed cost anything, marked a slice a pump.
	 */
	void SetNearHolders(TConstArrayView<int64> Front, TConstArrayView<int64> Next);

	/** The row (0 front, 1 next) a mesh is marked in, or INDEX_NONE (tests). */
	int32 GetNearRowOfMesh(const FString& MeshId) const;

	/** Tests: these meshes are set aside as if their Nanite reads were not done, and the starts the near turn has counted. */
	void HoldBuildsForTests(TSet<FString> MeshIds) { HeldBuildsForTests = MoveTemp(MeshIds); }
	int32 GetNearBuildTurns() const { return NearBuildTurn; }

	/** Tests: the ids waiting in the usual download lines, soonest first, and how many of their entries no longer count. */
	TArray<FString> GetFetchLineForTests(int32& OutNotWaiting) const;

	/** Tests: how many times a build's download tier has been worked out from its records. */
	int32 GetTierLookupsForTests() const { return TierLookups; }

	/** The time a pump spends marking (tests; 0 marks one mesh a pump). */
	void SetNearSliceSeconds(const double Seconds) { NearSliceSeconds = Seconds; }
	/** The time a pump may spend starting parts, and attaching those not near (ProcessPendingSolids). */
	void SetSolidSliceSeconds(const double Seconds) { SolidSliceSeconds = Seconds; }
	/** Each part's mesh record as it is started is added to Log (null: none). */
	void LogSolidStartsForTests(TArray<FString>* Log) { SolidStartLog = Log; }
	/** Every unpack started from here on, as "<kind> <id>", in order. */
	void LogDecodeStartsForTests(TArray<FString>* Log) { DecodeStartLog = Log; }
	int32 GetGameThreadBuildsForTests() const { return GameThreadBuilds; }

	/** Unpacks and builds: one start in this many goes to the usual line first. */
	static constexpr int32 NearTurns = 8;
	/** Downloads: this many near starts, then one of the usual line. */
	static constexpr int32 NearFetchRound = 7;
	/** What front downloads may hold past MaxPendingBuildBytes. */
	static constexpr int64 NearFrontExtraBytes = 128ll * 1024 * 1024;

	/** Holder gives its assets back: an id nobody else wants is dropped from the set (its object, its Nanite and Lumen data, its textures), as soon as its build is not in flight. */
	void ReleaseEntityAssets(int64 Holder);

	/** What a streaming set holds now: records and built objects by kind (ids no cell wants any more but whose release is waiting on a build in flight count until it is done), and the ids wanted. */
	struct FStreamedCounts
	{
		int32 Meshes = 0;
		int32 Materials = 0;
		int32 Textures = 0;
		int32 NaniteFiles = 0;
		int32 WantedMeshes = 0;
		int32 WantedMaterials = 0;
		int32 Holders = 0;
		int32 DropsWaiting = 0;
		/** Distinct uploaded ids this set has taken for cells since it started, and how many it has let go. */
		int64 Acquired = 0;
		int64 Dropped = 0;
		/** Pump calls since the set began streaming, the time they took (seconds) and the longest one. */
		int64 Pumps = 0;
		double PumpSeconds = 0.0;
		double WorstPumpSeconds = 0.0;
		/** Nanite files read since the start (a mesh built again reads its file again). */
		int32 NaniteFilesBuilt = 0;
		/** Mesh builds that had a Nanite record whose file was not there when the mesh was built (and had not failed): meshes drawn without their Nanite data. */
		int32 NaniteFileMisses = 0;
		/** Nanite records whose file is still being fetched or read, and mesh records whose collision part is still being made. */
		int32 NaniteInFlight = 0;
		int32 SolidsInFlight = 0;
		/** #189: cell textures drawn from their low companion, how many of them something near wants at full size, and how many the materials draw at full size now. */
		int32 LowTextures = 0;
		int32 FullTexturesWanted = 0;
		int32 FullTexturesShown = 0;
		/** The slowest single loading step of any one pump since the set was made (its name, seconds), and collision parts started and attached. */
		const TCHAR* SlowestStep = TEXT("-");
		double SlowestStepSeconds = 0.0;
		int64 SolidsStarted = 0;
		int64 SolidsAttached = 0;
		/** Ground markers: full-detail textures shown, and their waits. */
		int32 FullTexturesTimed = 0;
		double FullTextureWaitSeconds = 0.0;
		double LongestFullTextureWaitSeconds = 0.0;
	};

	/**
	 * Streaming sets: how long a Pump may spend building (seconds, at least one build is always made). The cell streamer sets it every tick so that asset builds and cell
	 * pieces share one budget; until it does, and for any set that is not streaming, Settings.BuildSliceMs.
	 * Each streamer's cells (slot) say their own; negative: none any more (it stopped).
	 */
	void SetStreamBuildSlice(int32 Slot, double Seconds)
	{
		StreamSliceSeconds = Seconds;
		if (Seconds < 0.0)
		{
			SlotSliceSeconds.Remove(Slot);
		}
		else
		{
			SlotSliceSeconds.Add(Slot, Seconds);
		}
	}
	/** What the builds of a streaming set may take a pump, negative when no streamer has said. With an urgent slot (a joined player's collision streamer beside the pictures') the largest: its idle half millisecond no longer overwrites the pictures' share. Else the last said. */
	double GetStreamBuildSlice() const
	{
		if (UrgentSlots.IsEmpty())
		{
			return StreamSliceSeconds;
		}
		double Largest = -1.0;
		for (const TPair<int32, double>& Pair : SlotSliceSeconds)
		{
			Largest = FMath::Max(Largest, Pair.Value);
		}
		return Largest;
	}
	FStreamedCounts GetStreamedCounts() const;

	/**
	 * #189, streaming sets: where the view is, for how much texture detail a cell's materials get. Every cell texture that has a low companion (its cooked file's mips
	 * from 512 down, FMantleUploadedAsset::LowUrl) is built from it first, so far content and a join's far cells cost about 6% of the full files. A material whose
	 * users (their bounds, FMantleCellAssetNeed::Bounds) stand within FullTextureNearCm of the view gets its textures' full files built and swapped in; past
	 * FullTextureFarCm they are swapped back and let go. The cell streamer calls it as the view moves (IMantleCellAssets::SetView); until it does, everything stays low.
	 */
	void SetTextureView(const FVector& Location) { TextureView = Location; }
	/** Records ever started for cells and scripts (FStreamedCounts::Acquired, without walking the set). */
	int64 GetAssetsAsked() const { return StreamAcquired; }
	/** The most one pump spends on the texture detail pass; 0 takes one step a pump (tests). */
	void SetTextureDetailSlice(double Seconds) { TextureDetailSliceSeconds = Seconds; }
	static constexpr double FullTextureNearCm = 15000.0;
	static constexpr double FullTextureFarCm = 20000.0;

	/**
	 * #189: how near full detail reaches now. FullTextureNearCm unless the live budget has shortened it (textures still over their limit at the bottom of the ladder,
	 * FMantleStreamBudget::NextTextureDetailReach); a texture is let go back to low past the same share farther (FullTextureFarCm / FullTextureNearCm, 4/3). A texture
	 * with no low companion on the server is cut on the client from its full file (FMantleTextureBuildParams::LowTopDimension), so this works on every place.
	 */
	void SetTextureDetailReach(double NearCm);
	/** The low copy's largest side: the server's companion (cook.LowTextureMaxDimension) and the client's cut alike. */
	static constexpr int32 LowTextureMaxDimension = 512;

	/** One line a record of a mesh, side file or texture: what the set holds and why (for the tests and for finding a leak). */
	FString DescribeStreamedRecords() const;

	/** Whether the kept count of who names each record (RecordNames) is what a full search of the builds and the side-file lists finds; false with the first difference (tests). */
	bool CheckRecordNames(FString& OutError) const;

	/**
	 * Tests: every need that collides is on its way to an end: its mesh is solid or built solid, or its collision part is wanted or being made, or it has failed. One that
	 * is none of these would leave its cell waiting until the cell gives up. False with the first such need in OutError.
	 */
	bool CheckSolidNeeds(FString& OutError) const;

	/** The API resolver: the server route on a dedicated server (bServer), else the batch route with a per-id fallback. */
	static TSharedRef<IMantleAssetResolver> CreateApiResolver(bool bServer);

	/** The built mesh for an uploaded id in the newest live set that has it; null with the reason otherwise. */
	static UStaticMesh* FindLiveMesh(const FString& Id, FString& OutError);

	/** The built material for an uploaded id, as FindLiveMesh. */
	static UMaterialInterface* FindLiveMaterial(const FString& Id, FString& OutError);

	/** The built texture an entity names directly (a Decal's), read with Role, as FindLiveMesh. */
	static UTexture* FindLiveTexture(const FString& Id, EMantleTextureRole Role, FString& OutError);

	/**
	 * Where an uploaded texture read with Role stands in the newest live set that has it, as GetLiveMeshState: a
	 * vehicle's livery (read as color) is prepared with its vehicle off a dedicated server, so a car can wait for it.
	 */
	static EMantleLiveAssetState GetLiveTextureState(const FString& Id, EMantleTextureRole Role, FString* OutError = nullptr);

	/** The built skeletal mesh (on its own skeleton) for an uploaded id, as FindLiveMesh. */
	static USkeletalMesh* FindLiveSkeletalMesh(const FString& Id, FString& OutError);

	/**
	 * The decoded place clip for an uploaded id, as FindLiveMesh; shared by every entity playing it.
	 * bOutStillLoading, when given, says the null is only because it has not arrived yet (a script's
	 * Entity:PlayClip of a manifest-only clip, script API 1.18, waits for it).
	 */
	static TSharedPtr<const FMantleAnimClip> FindLiveClip(const FString& Id, FString& OutError, bool* bOutStillLoading = nullptr);

	/** #333: whether a live set holds the clip Id (loaded or still on its way): a place clip, or one a stored or Test Locally weapon
	 *  brought (a consumable's or an item's own clips, which the place's asset list does not name). */
	static bool IsLiveClip(const FString& Id);

	/**
	 * The decoded sound for an uploaded id in the newest live set that has it; null with the
	 * reason otherwise. bOutStillLoading, when given, says the null is only because it has not
	 * arrived yet (WhenLiveSoundSettles then binds it later).
	 */
	static TSharedPtr<const FMantleSoundData> FindLiveSound(const FString& Id, FString& OutError, bool* bOutStillLoading = nullptr);

	/**
	 * Calls OnSettled once with the decoded sound for an uploaded id, or null and the reason: at once
	 * (returning true) when it has settled or no live set has it, else from a later Pump of the set
	 * that is loading it (returning false). Dropped, uncalled, if that set goes away first. Game thread.
	 */
	static bool WhenLiveSoundSettles(const FString& Id, TFunction<void(TSharedPtr<const FMantleSoundData> Sound, const FString& Error)> OnSettled);

	/**
	 * The built creator vehicle for an uploaded Vehicle id in the newest live set that has it; null
	 * with the reason otherwise. Every vehicle a place's VehicleSpawns use or its manifest lists is prepared
	 * with the place, on the server (for its physics) and on clients.
	 */
	static UMantleBuiltVehicle* FindLiveVehicle(const FString& Id, FString& OutError);

	/** Where an uploaded vehicle id stands in the newest live set that has it, as GetLiveMeshState. */
	static EMantleLiveAssetState GetLiveVehicleState(const FString& Id, FString* OutError = nullptr);

	/**
	 * The read creator weapon for an uploaded Weapon id in the newest live set that has it: the document text
	 * and the ids it names. Null with the reason otherwise. Every weapon a place's WeaponSpawns use or its manifest lists is
	 * prepared with the place on every machine, with the skeletal mesh and attachment meshes the document names (and, off a
	 * dedicated server, its materials and sounds): FindLiveSkeletalMesh / FindLiveMesh / FindLiveMaterial / FindLiveSound
	 * answer for them. An attachment id is one of FindLiveSkeletalMesh or FindLiveMesh, whichever the API says it is.
	 */
	static UMantleBuiltWeapon* FindLiveWeapon(const FString& Id, FString& OutError);

	/** Where an uploaded weapon id stands in the newest live set that has it, as GetLiveMeshState. */
	static EMantleLiveAssetState GetLiveWeaponState(const FString& Id, FString* OutError = nullptr);

	/**
	 * The built creator wheel for an uploaded Wheel id in the newest live set that has it: the document, and on a machine
	 * that renders its static mesh and materials (a material that did not load is the default surface). Null with the reason
	 * otherwise. Every wheel a place's storage lists is prepared with the place; a dedicated server keeps only the document
	 * (Mesh null, Materials empty) and fetches none of the wheel's mesh, material or texture bytes.
	 */
	static UMantleBuiltWheel* FindLiveWheel(const FString& Id, FString& OutError);

	/** Where an uploaded wheel id stands in the newest live set that has it, as GetLiveMeshState. */
	static EMantleLiveAssetState GetLiveWheelState(const FString& Id, FString* OutError = nullptr);

	/** Where an uploaded mesh id stands in the newest live set that has it; OutError says why when it failed or was never prepared. */
	static EMantleLiveAssetState GetLiveMeshState(const FString& Id, FString* OutError = nullptr);

	/** The same for an uploaded material id. */
	static EMantleLiveAssetState GetLiveMaterialState(const FString& Id, FString* OutError = nullptr);

	/** The same for an uploaded skeletal mesh id (a weapon's mesh, or an attachment the API says is one). */
	static EMantleLiveAssetState GetLiveSkeletalMeshState(const FString& Id, FString* OutError = nullptr);

	/** The decoded heightfield for an uploaded id in the newest live set that has it; null with the reason otherwise. */
	static TSharedPtr<const FMantleHeightfield> FindLiveHeightfield(const FString& Id, FString& OutError);

	/**
	 * A VoxelWorld's starting blocks (an MBW1 file) or one of its tile textures (the uploaded texture's file, MTX3 or an
	 * image), as downloaded, from the newest live set that prepared it; null with OutError otherwise. Game thread.
	 */
	static TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> FindLiveVoxelFile(const FString& Id, bool bTile, FString& OutError);

	/**
	 * A Terrain weightmap's heaviest layer per texel for an uploaded id in the newest live set
	 * that has it; null with the reason otherwise. Prepared on every net mode, the server's included,
	 * but only for a Terrain whose layers name a surface (UMantleTerrainSurfaceComponent::NeedsWeights).
	 */
	static TSharedPtr<const FMantleTerrainWeights> FindLiveTerrainWeights(const FString& Id, FString& OutError);

	/**
	 * Whether an uploaded mesh's body blocks once its async collision cook has finished: cooked triangles, or simple shapes
	 * (boxes, spheres and capsules need no cooking; a convex hull counts once cooked). The body is the answer, never the cook's
	 * own flag: the engine reports a cook with nothing to cook as not succeeded (UBodySetup::CreatePhysicsMeshesAsync passes a
	 * null helper to FinishCreatePhysicsMeshesAsync), and that is every simple-as-complex mesh made of boxes, spheres and
	 * capsules alone (#189: 574 of City Sample's meshes were reported as passing through while they blocked).
	 */
	static bool CollidesAfterCook(const UBodySetup* Body);

	virtual ~FMantlePlaceAssets() override;

	/** Delivers finished work, starts resolves, downloads and decodes, and runs one build slice. The core ticker calls it when bAutoPump is set. */
	void Pump();

	/**
	 * Pumps the store, this set and the game thread's task queue until complete, sounds included, or
	 * out of time. For tools and tests, never a running game.
	 */
	bool WaitUntilComplete(float TimeoutSeconds);

	/** Inflated Nanite files held now, and the most held at once, in bytes (tests and the load log). */
	int64 GetNaniteHeldBytes() const { return NaniteHeldBytes; }
	int64 GetNaniteHeldPeakBytes() const { return NaniteHeldPeakBytes; }
	int64 GetNaniteRootPagesAttached() const { return NaniteRootPagesAttached; }

	/**
	 * #189: the video memory of the textures every live set has built and still holds (their resident mips; a build erased takes its
	 * share out). A place's cells, its root and its terrain each have a set. The cell streamer's budget counts it against
	 * FMantleBudgetLimits::TextureBytes. Game thread.
	 */
	static int64 GetLiveTextureBytes();

	/** The store this set loads from (tests read its pins). */
	FMantleAssetStore& GetStore() const { return *Store; }

	/** Downloads started above MaxPendingBuildBytes because a waiting build named them (tests and the progress log). */
	int32 GetFetchesOverBudget() const { return FetchesOverBudget; }

	/** Everything but the sounds has settled and OnDone has fired. */
	bool IsComplete() const { return bCompleted; }

	/** The sounds have settled too (true once complete when there are none). */
	bool AreSoundsSettled() const { return bSoundsSettled; }

	/** The place's loading progress: sounds are left out, as they never hold the place up. */
	FMantlePlaceAssetProgress GetProgress() const;

	/** Valid once complete; its sound part once AreSoundsSettled. */
	const FMantlePlaceAssetsResult& GetResult() const { return Result; }

	UStaticMesh* FindMesh(const FString& Id, FString* OutError = nullptr) const;
	UMaterialInterface* FindMaterial(const FString& Id, FString* OutError = nullptr) const;
	USkeletalMesh* FindSkeletalMesh(const FString& Id, FString* OutError = nullptr) const;
	TSharedPtr<const FMantleAnimClip> FindClip(const FString& Id, FString* OutError = nullptr, bool* bOutStillLoading = nullptr) const;
	UMantleBuiltVehicle* FindVehicle(const FString& Id, FString* OutError = nullptr) const;
	UMantleBuiltWeapon* FindWeapon(const FString& Id, FString* OutError = nullptr) const;
	UMantleBuiltWheel* FindWheel(const FString& Id, FString* OutError = nullptr) const;

	/** The decoded sound for an uploaded id; null with the reason otherwise, bOutStillLoading when it has not arrived yet. */
	TSharedPtr<const FMantleSoundData> FindSound(const FString& Id, FString* OutError = nullptr, bool* bOutStillLoading = nullptr) const;

	/** The decoded heightfield for an uploaded id; null with the reason otherwise. */
	TSharedPtr<const FMantleHeightfield> FindHeightfield(const FString& Id, FString* OutError = nullptr) const;

	/** A Terrain weightmap's heaviest layers for an uploaded id; null with the reason otherwise. */
	TSharedPtr<const FMantleTerrainWeights> FindTerrainWeights(const FString& Id, FString* OutError = nullptr) const;

	// FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FMantlePlaceAssets"); }

private:
	/**
	 * TerrainWeights is an uploaded Texture (the API's kind) read on the CPU into a Terrain's
	 * heaviest layer per texel, beside (not instead of) the GPU texture a client builds from the same id.
	 */
	enum class EAssetKind : uint8 { Mesh, Material, Texture, Sound, SkeletalMesh, AnimClip, Heightfield, Vehicle, TerrainWeights, Weapon, Lumen, VoxelWorld, VoxelTile, Wheel, Nanite, MeshCollision };

	using FSoundSettled = TFunction<void(TSharedPtr<const FMantleSoundData>, const FString&)>;

	enum class EBuildState : uint8 { Queued, Fetching, Fetched, Decoding, WaitingForTextures, Building, CookingCollision, Ready, Failed };

	/** One distinct thing to build: a cooked hash and what it is used as. */
	struct FBuildKey
	{
		FMantleContentHash Hash;
		EAssetKind Kind = EAssetKind::Mesh;

		/** Meshes: 1 with collision. Textures: the EMantleTextureRole. Terrain weights: 1 keeps the pixels. Materials: 0. */
		uint8 Variant = 0;

		bool operator==(const FBuildKey& Other) const { return Hash == Other.Hash && Kind == Other.Kind && Variant == Other.Variant; }
		friend uint32 GetTypeHash(const FBuildKey& Key)
		{
			return HashCombine(GetTypeHash(Key.Hash), (static_cast<uint32>(Key.Kind) << 8) | Key.Variant);
		}
	};

	struct FBuild
	{
		FBuildKey Key;
		FMantleStoredAssetRef Ref;
		EBuildState State = EBuildState::Queued;
		/** The download line it is in (FetchLines): an entry left in another line no longer counts. */
		uint8 LineTier = MantleAssetTiers::Normal;
		FString Error;

		/** The first id that asked for it, and every id that shares it (logs). */
		FString Id;
		TArray<FString> RecordIds;

		/** What was built, for the log line. */
		FString Detail;

		uint64 RequestId = 0;
		/** Downloads the network failed, and when the next may start (MaxNetworkRetries). */
		int32 FetchFailures = 0;
		double NextFetchAt = 0.0;
		bool bPinned = false;
		bool bFromCache = false;

		/** An earlier set's object, still alive, was taken as it was. */
		bool bReused = false;

		/** Ground markers. bFromPart: Times are those of the collision part that made this mesh solid. */
		FMantleGroundTimes Times;
		bool bFromPart = false;

		/** Bytes held for the game thread (downloaded, then decoded), counted against MaxPendingBuildBytes. */
		int64 PendingBytes = 0;

		TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Bytes;

		/**
		 * Lumen side files (#149): the file as the decode task read it, which is what the build is (kept while the set lives);
		 * each mesh that names it takes its own copy of the data from it when it builds. The inner pointer is set by the task.
		 */
		TSharedPtr<const TSharedPtr<const FMantlePreparedMeshLumen, ESPMode::ThreadSafe>, ESPMode::ThreadSafe> LumenFile;

		/**
		 * Nanite files: the inflated head of the MNZ2 (read and inflated by the decode task from the file in the store, so the game thread never does), and the container's table.
		 * Each mesh that names it reads its own copy of the data from the head when it builds; dropped once the last such mesh has. The streamed pages are never held: the mesh's page store reads them from the file.
		 */
		TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> NaniteFile;
		TSharedPtr<const FMantleNaniteTable, ESPMode::ThreadSafe> NaniteTable;

		/** Where the file is in the store (valid while the build, which pins it, lives). */
		FString NanitePath;

		/** When its fetch began (the time the store takes to verify a cached file the first time is logged). */
		double FetchStartedAt = 0.0;

		/** The size of the head and table as counted in NaniteHeldBytes (0 once released). */
		int64 NaniteHeld = 0;

		/**
		 * A VoxelWorldData (MBW1) or a block tile texture, as downloaded: the voxel world reads both itself, the tiles
		 * into one texture array (kept while the set lives).
		 */
		TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> VoxelFile;

		/**
		 * Meshes (#149): the record of the mesh's Lumen side file (empty when the place gives it none, or one baked by another
		 * engine), and the mesh's upload hash the file must name. The mesh waits for that record to settle before it builds
		 * (WaitingForTextures, as a material waits for its textures); a file that fails is "not present".
		 */
		FString LumenRecord;
		FString LumenMeshTag;

		/**
		 * Meshes: likewise the record of the mesh's Nanite file (empty when the place gives it none, or this process does not take one) and
		 * the mesh's upload hash the file must name. The mesh waits for the record to settle (the second texture slot of the wait), and a
		 * file that fails is "not present": the mesh draws as it is built.
		 */
		FString NaniteRecord;
		FString NaniteMeshTag;

		TSharedPtr<FMantleStaticMeshData> MeshV2;
		/**
		 * A collision part (MeshCollision): the triangles and shapes its body is cooked from, read on a worker, until the game thread makes the body
		 * (FMantleRuntimeStaticMeshBuilder::MakeCollisionBody). The part's Object is then the body's source.
		 */
		TSharedPtr<FMantlePreparedCollision> Collision;

		/** Meshes: the built mesh has its finished body: built with collision, reused from a solid one, or given its collision part. */
		bool bSolid = false;

		/** The MRM2 as mesh descriptions, made with the decode on a worker (FMantleRuntimeStaticMeshBuilder::Prepare); the build on the game thread finishes from it. */
		TSharedPtr<FMantlePreparedStaticMesh> Prepared;
		/** A big Nanite side file read on a worker (started when the mesh is first ready to build; the build waits for it, a frame at a time). */
		TSharedPtr<FMantlePreparedNanite, ESPMode::ThreadSafe> NaniteRead;
		/** The root bytes of the Nanite data this mesh will register (from its file's header): -1 not asked yet, 0 none. */
		int64 NaniteRootBytes = -1;
		/** The root pages this mesh attached (counted in NaniteRootPagesAttached, taken out when the build is erased). */
		int32 NaniteRootPages = 0;

		/** A built texture's video memory (counted in HeldTextureBytes, taken out when the build is erased). */
		int64 TextureBytes = 0;
		TSharedPtr<FMantleDecodedTexture> Texture;

		/**
		 * #189: a full-detail texture is fetched as its place in the store (no bytes in memory), and the decode task reads its header, mip table and tail into Streamed
		 * (only the task writes it, before it hands the build back): the build then makes a texture the engine's streamer reads the top mips of from the file
		 * (FMantleRuntimeTextureBuilder::BuildStreamed). A texture that cannot stream is read whole from TexturePath and decoded as before (Texture).
		 */
		FString TexturePath;
		TSharedPtr<FMantleStreamedTexturePrep, ESPMode::ThreadSafe> Streamed;
		TSharedPtr<FMantlePlaceMaterialDesc> Material;

		/** Sounds: the decoded samples, which are what a sound build is (kept while the set lives). */
		TSharedPtr<const FMantleSoundData> Sound;

		/** Skeletal meshes: the decoded MSK1, until the game thread builds it. */
		TSharedPtr<FMantleSkinnedMesh> Skinned;

		/** Clips: the decoded keys, which are what a clip build is (kept while the set lives). */
		TSharedPtr<const FMantleAnimClip> Clip;

		/** Heightfields: the decoded grid, likewise the build; the place builder makes the meshes. */
		TSharedPtr<const FMantleHeightfield> Heightfield;

		/** Terrain weights: the heaviest layer per texel, likewise the build; the weightmap's pixels are dropped once read. */
		TSharedPtr<const FMantleTerrainWeights> TerrainWeights;

		/** Vehicles: the read MVH1, until the game thread builds its UMantleBuiltVehicle. */
		TSharedPtr<FMantleVehicleAsset> Vehicle;

		/** Weapons: the read MWP1, until the game thread wraps it in its UMantleBuiltWeapon. */
		TSharedPtr<FMantleWeaponAsset> Weapon;

		/** Wheels: the read MWL1, until the game thread wraps it in its UMantleBuiltWheel. */
		TSharedPtr<FMantleWheelAsset> Wheel;

		/** Wheels: the mesh and material records the wheel waits for before it builds (WaitingForTextures, as a material waits). */
		TArray<FString> PartRecords;

		/** Materials: the texture record per slot, a layer blend's included (empty when the slot has none). */
		FString TextureRecords[MantlePlaceMaterialTextureCount];

		TObjectPtr<UObject> Object;

		bool IsTerminal() const { return State == EBuildState::Ready || State == EBuildState::Failed; }
	};

	/** One uploaded id in one use (a texture used as color and as data is two records). */
	struct FRecord
	{
		FString Id;
		EAssetKind Kind = EAssetKind::Mesh;

		/** Textures: the role it is read with. */
		EMantleTextureRole Role = EMantleTextureRole::Color;

		/** Meshes: an entity collides with it. */
		bool bCollision = false;

		/** Terrain weights: a grass map, whose four channels are read too, so the decode keeps the pixels. */
		bool bKeepPixels = false;

		/**
		 * Meshes: a weapon's attachment, which the API may say is a skeletal mesh instead. When it does, ApplyResolved
		 * swaps this record for a skeletal mesh one.
		 */
		bool bMeshOrSkeletal = false;

		bool bResolving = false;
		bool bResolved = false;
		int32 ResolveAttempts = 0;
		double NextResolveAt = 0.0;
		/** When this record was made (ground markers). */
		double AskedAt = 0.0;

		/** Re-resolved after a 403/404 download (an expired URL). */
		bool bReresolved = false;

		/** Streaming sets: made after the set completed, for a cell (or for what a cell's asset names), so it may be dropped when nothing wants it. The root's records never are. */
		bool bStreamed = false;

		/** The download tier (MantleAssetTiers): the soonest of every holder that has asked for it, and of the record that named it (a material's textures, a mesh's side files). */
		uint8 Tier = MantleAssetTiers::Normal;

		/** Streaming sets, meshes: a user that collides came after the mesh was built as a picture; its collision part is still to be attached. */
		bool bWantSolid = false;

		/**
		 * Streaming sets, meshes: the collision part (MeshCollision) while it is being made. Build stays the mesh and keeps answering; when the part is ready its body is put on that
		 * mesh, which is not built again (AttachSolid).
		 */
		TOptional<FBuildKey> SolidBuild;

		/** The collision part failed: the picture stays, and a user that needs collision is told the mesh failed. The next first such user tries again, from the file. */
		bool bSolidFailed = false;

		/** Set while the next answer applied to this record makes the collision part, not the mesh. */
		bool bSolidPass = false;

		/** The collision part's link answered 403 or 404 and was asked for again: a second time fails the solid need. Its own flag: the mesh's (bReresolved) is the first build's. */
		bool bSolidReresolved = false;

		/**
		 * #189, streaming sets, a cell material's texture with a low companion (bLowTexture): Build is the low file's. FullBuild is the full file's while something near
		 * wants it (bWantFull); bFullShown once the materials that use it draw it. bFullFailed: the full file could not be had, so it stays low. bFullPass is set only
		 * while ApplyResolved makes the full build. bLowFailed: the low file could not be had (downloaded, verified or decoded), so the record is resolved again and built
		 * from the full file, like a texture with no low companion (FailBuild).
		 */
		bool bLowTexture = false;
		bool bLowFailed = false;
		bool bWantFull = false;
		bool bFullShown = false;
		bool bFullFailed = false;
		bool bFullPass = false;
		TOptional<FBuildKey> FullBuild;
		/** When FullBuild was asked for (ground markers), 0 once its wait has been counted. */
		double FullAskedAt = 0.0;

		/** Set when the record itself failed (unknown id, wrong kind, not approved); else the build decides. */
		FString Error;
		bool bFailed = false;

		TOptional<FBuildKey> Build;
	};

	using FCompletion = TFunction<void(FMantlePlaceAssets&)>;

	/** Finished work handed back from tasks and callbacks; shared so a task never holds the set itself. */
	struct FCompletionQueue
	{
		FCriticalSection Lock;
		TArray<FCompletion> Items;

		void Push(FCompletion&& Completion)
		{
			FScopeLock Guard(&Lock);
			Items.Add(MoveTemp(Completion));
		}
	};

	FMantlePlaceAssets(const FMantlePlaceAssetSettings& InSettings, FMantlePlaceAssetsDone InOnDone);

	static FString RecordKey(const FString& Id, EAssetKind Kind, EMantleTextureRole Role);
	static const TCHAR* KindName(EAssetKind Kind);

	void Start(const FMantlePlace& Place);
	/** PrepareManifestOnly's Start: the manifest's uploaded meshes and materials no entity or built vehicle uses, within the caps. */
	void StartManifestOnly(const FMantlePlace& Place);
	/** PrepareManifestMeshes's Start: every uploaded mesh in the manifest, with collision. */
	void StartManifestMeshes(const FMantlePlace& Place);
	/** PrepareCustomAvatar's Start: records for the body, its materials and every clip the document names. */
	void StartCustomAvatar(const FMantleCustomAvatarDoc& Doc);

	/** PrepareTextures's Start: a Color texture record for each uploaded id (none on a machine that draws nothing). */
	void StartTextures(const TArray<FString>& Ids);

	/**
	 * #149: a record for the Lumen side file of every mesh record so far whose manifest entry names one this engine reads
	 * (MantleEngineTag::Matches), and MeshLumen for ApplyResolved. Any other is "not present".
	 */
	void AddLumenRecords(const FMantlePlace& Place);

	/** AddLumenRecords and AddNaniteRecords for the named meshes, from a manifest by id (a streaming set adds a cell's meshes one cell at a time). */
	void AddLumenRecordsFor(const TMap<FString, const FMantleAssetRef*>& ById, const TArray<FString>& MeshIds);
	void AddNaniteRecordsFor(const TMap<FString, const FMantleAssetRef*>& ById, const TArray<FString>& MeshIds);

	// ---- Streaming (PrepareStreaming) ----

	/** The wanted meshes and materials: who uses what. Streaming sets only. */
	FMantleCellAssetUse CellUse;

	/** Where one of a holder's needs stands (GetHolderAssets, IsHolderSettled). */
	enum class ENeedState : uint8
	{
		Ready,
		Pending,
		Failed
	};
	ENeedState NeedStateOf(const FMantleCellAssetNeed& Need) const;

	/** IsHolderSettled's place in each holder's needs: the first one it found pending. A holder's entry goes when it acquires or releases. */
	mutable TMap<int64, int32> SettleCursors;
	mutable int64 SettleLookups = 0;

	/** The root's asset list, kept so that a cell's meshes can find their Lumen and Nanite entries; by id. */
	TArray<FMantleAssetRef> StreamManifest;
	TMap<FString, const FMantleAssetRef*> StreamManifestById;

	bool bStreaming = false;

	/** The place has scripts (or storage items that bring them), which may spawn any of its meshes solid: meshes are built with collision. */
	bool bScriptsMaySpawn = false;

	/** Records (by key) that nobody wants any more and that are waiting for a build in flight to settle before they are dropped. */
	TSet<FString> PendingDrops;

	int64 StreamAcquired = 0;
	int64 StreamDropped = 0;
	int64 StreamPumps = 0;
	double StreamPumpSeconds = 0.0;
	double StreamWorstPumpSeconds = 0.0;
	int32 NaniteFilesBuiltCount = 0;
	/** #189: textures built for the engine's streamer (their top mips read from the file when wanted). */
	int32 StreamedTexturesBuilt = 0;
	int32 NaniteFileMisses = 0;
	double StreamSliceSeconds = -1.0;
	TMap<int32, double> SlotSliceSeconds;

	// ---- Pump timing: where a slow frame's loading time went (MANTLE_PLACE_ASSETS_PUMP) ----

	/** The steps of Pump, in the order they run. */
	enum class EPumpStep : uint8
	{
		Completions, Queued, Drops, SolidStarts, SolidAttaches, TextureDetail, Resolves, Fetches, Decodes, Materials, Builds, Complete, Count
	};
	struct FPumpStepTime
	{
		double Seconds = 0.0;
		int32 Items = 0;
		double WorstSeconds = 0.0;
		/** The slowest item, kept only when it took a millisecond or more. */
		FString Worst;
	};
	struct FPumpTimes
	{
		FPumpStepTime Steps[static_cast<int32>(EPumpStep::Count)];
		/** Costs inside the steps above: walks of the Nanite file list, sweeps of the built-object list. */
		int32 NaniteWalks = 0;
		int32 Sweeps = 0;
		double NaniteWalkSeconds = 0.0;
		double SweepSeconds = 0.0;
	};
	/** A Pump longer than this may log its steps (FMantleFrameWork::TakeLoadingLine decides). */
	static constexpr double SlowPumpSeconds = 0.016;
	static const TCHAR* PumpStepName(EPumpStep Step);
	/** One item of a step took Seconds. Kind may be null. */
	void NotePumpItem(EPumpStep Step, double Seconds, const TCHAR* Kind, const FString& Name);
	void LogSlowPump(double Took, int32 HeldBack);

	/** The pump in progress. */
	FPumpTimes PumpTimes;
	const TCHAR* SlowestStepName = TEXT("-");
	double SlowestStepSeconds = 0.0;
	int64 SolidsStarted = 0;
	int64 SolidsAttached = 0;

	/** Meshes (by id) that some cell has needed with collision: a mesh made again is made with it, so it is built again at most once. */
	TSet<FString> MeshesNeedingCollision;

	/** Records (by key) a drop of which is forced past "another build names it": a mesh's own Nanite and Lumen records when the mesh is built again. */
	TSet<FString> ForcedDrops;

	/** The texture records (keys) started for each material id from its answer from the API, so that a material whose build failed before its document was read still lets them go. */
	TMap<FString, TArray<FString>> MaterialTextureKeys;

	/** Mesh records (by key) a user that collides waits on: the collision part still to be started, being made, or to be attached. */
	TSet<FString> PendingSolids;

	/** The holders a script's demand for an asset no cell has loaded (a spawn of a mesh the manifest lists) uses, one each, counting down from -2: never released while the place stands. */
	int64 NextScriptHolder = -2;

	/** Takes the needs (already counted by CellUse) as records: a mesh or material not here is made; a mesh without collision here that now needs it is upgraded. */
	void StartRecordsFor(const TArray<FMantleCellAssetNeed>& Needs);

	/** Drops the record of a mesh or material nobody wants, with what hangs on it. False when a build is in flight: it is tried again at the next Pump. */
	bool DropRecord(const FString& Key);

	/** Frees a build that no record uses any more (its pin, its request, its queue entries and its object). */
	void EraseBuild(const FBuildKey& Key);

	/** A texture or side-file record that only a dropped record named: dropped with it unless another build names it (a root's record only when bForce). */
	void DropDependentRecord(const FString& Key, bool bForce);

	/** Who names one record: how many build slots, wheel parts and side-file entries, and the meshes whose Nanite file it is. */
	struct FRecordNames
	{
		int32 Count = 0;
		TArray<FString> NaniteMeshes;
	};

	/**
	 * Every record (by key) that something names; one nobody names has no entry. Kept as names come and go, because the search it replaces went through every build for each
	 * record let go or built again (over 30,000 builds in RP City). Only AddRecordName and RemoveRecordName change it, and they are called only by the
	 * setters below: write TextureRecords, PartRecords, MeshNanite and MeshLumen, and remove from Builds, through those.
	 */
	TMap<FString, FRecordNames> RecordNames;
	void AddRecordName(const FString& Key, const FString& NaniteMesh = FString());
	void RemoveRecordName(const FString& Key, const FString& NaniteMesh = FString());

	/** One of a build's TextureRecords (empty: none). */
	void SetTextureRecord(FBuild& Build, int32 Slot, const FString& Key);
	void SetPartRecords(FBuild& Build, const TArray<FString>& Keys);
	/** Takes a build out of Builds, with the names it gave. */
	void RemoveBuild(const FBuildKey& Key);
	/** A mesh's entry in MeshNanite or MeshLumen: the side file's record and the mesh's upload hash the file must name. */
	void SetSideFile(TMap<FString, TPair<FString, FString>>& Side, const FString& MeshId, const FString& Key, const FString& MeshTag);
	void ClearSideFile(TMap<FString, TPair<FString, FString>>& Side, const FString& MeshId);

	/** Another build, or a mesh's side-file entry, names this record. */
	bool HasRecordName(const FString& Key) const { return RecordNames.Contains(Key); }
	/** The meshes whose Nanite file this record is. Valid until a name changes. */
	TConstArrayView<FString> NaniteMeshesNaming(const FString& Key) const;
	/** HasRecordName by the full search, for CheckRecordNames only: it goes through every build. */
	bool IsRecordNamed(const FString& Key) const;

	/** The records waiting on a build in flight (drops and collision parts), tried again. */
	void ProcessStreamedRecords();
	/** ProcessStreamedRecords' collision parts: attaches the ready ones, then starts the wanted ones. */
	void ProcessPendingSolids();

	/**
	 * A mesh record built as a picture now needs collision: its collision part is started (ApplyResolved with bSolidPass), or, when the first build failed, the mesh is built again
	 * with collision (RebuildFailedAsSolid). False while it must wait: the answer or the first build is still in flight.
	 */
	bool StartSolid(FRecord& Record);
	/** Whether the mesh build's object is solid, whoever made it so; Build.bSolid is brought up to date. */
	static bool IsBuildSolid(FBuild& Build);
	/** One full retry of a mesh whose first build failed, now with collision: its side files are read again and the new build is the record's own. */
	void RebuildFailedAsSolid(FRecord& Record);
	/**
	 * The record's collision part has settled: its body goes onto the drawn mesh (no component is touched), or, if it failed, the picture stays and the solid need is told Failed.
	 * The part is erased either way. False while it is in flight.
	 */
	bool AttachSolid(FRecord& Record);

	/**
	 * #189: which cell textures something near wants at full size (from the view and the cells' material needs), starting and stopping their full builds and swapping
	 * the materials that use them over. Runs from Pump: a pass over everything begins at most twice a second and goes on over as many pumps as it needs, at most
	 * TextureDetailSliceSeconds in each (a whole pass over RP City's 12,000 meshes and 4,000 materials at once was a 29 ms hitch, #500).
	 */
	void UpdateTextureDetail();
	/** The pass's step for one low texture record: whether it is wanted full now, and what follows. */
	void UpdateTextureDetailOf(const FString& Key);
	/** How near the nearest material that uses the texture record stands, by the pass's MaterialDistanceSq (the largest double: none does). */
	double TextureDistanceSq(const FString& TextureKey) const;
	/** Makes the record's full build from the API's answer (ApplyResolved with bFullPass), keeping Build on the low file. False when it cannot (the answer is gone, or has no full file). */
	bool StartFullTexture(FRecord& Record);
	/** Swaps the record's materials back to the low texture and lets the full build go. False while the full build is in flight (try again later). */
	bool StopFullTexture(FRecord& Record);
	/** Sets every material that uses the texture record to its full or its low texture, where it draws the other one now. */
	void ShowTextureDetail(const FString& Key, const FRecord& Record, bool bFull);
	/** Draws the record's full texture and counts its wait, if it is wanted, not shown yet and built. Called from the pass, at the ask, and when the build finishes. */
	void ShowFullTexture(const FString& Key, FRecord& Record);

	/** The answer of a streaming set for an id no live set has, when the root's manifest lists it: starts it for a script (and says Loading), or NotPrepared. */
	EMantleLiveAssetState OnDemandStateOf(const FString& Id, EAssetKind Kind);

	/** #149: a mesh id to its Lumen side file's record key and the mesh's upload hash the file must name. */
	TMap<FString, TPair<FString, FString>> MeshLumen;

	/**
	 * A record for the Nanite file of every mesh record so far whose manifest entry names one this engine reads (MantleEngineTag::Matches), and
	 * MeshNanite for ApplyResolved; only where Settings.bLoadNanite. Any other is never downloaded (the mesh draws plain).
	 */
	void AddNaniteRecords(const FMantlePlace& Place, const TSet<FString>* OnlyMeshes = nullptr);

	/** The Nanite heads and tables held now, and the most held at once (what a mesh has yet to read: no page of any file is held). */
	int64 NaniteHeldBytes = 0;
	int64 NaniteHeldPeakBytes = 0;
	/** Nanite files fetched from the store (path only) that were already stored: how many, the sum and worst of the time each took (the first use of a file in a process hashes all of it), and their bytes. */
	int32 NaniteCachedFetches = 0;
	double NaniteCachedFetchMs = 0.0;
	double NaniteCachedFetchWorstMs = 0.0;
	int64 NaniteCachedFetchBytes = 0;
	/** The Nanite root pages the set's meshes have attached now, against FMantleNaniteRootPages::BudgetPages. */
	int64 NaniteRootPagesAttached = 0;
	int64 HeldTextureBytes = 0;

	/** #189: the view SetTextureView last gave, when UpdateTextureDetail's last pass began, and which material builds use each texture record (and in which slot; kept as materials come and go). */
	TOptional<FVector> TextureView;
	double NextTextureDetailSeconds = 0.0;
	double TextureDetailSliceSeconds = 0.0005;
	/** Where UpdateTextureDetail's pass is: first the holders' needs (Holder, Need), then the records by their index in Records. */
	struct FTextureDetailPass
	{
		bool bRunning = false;
		FVector View = FVector::ZeroVector;
		TArray<int64> Holders;
		int32 Holder = 0;
		int32 Need = 0;
		int32 Record = 0;
		TMap<FString, double> MaterialDistanceSq;
	};
	FTextureDetailPass TextureDetailPass;
	/**
	 * Full builds asked for and not finished, with every texture record waiting on each; a finished one's records move to FullReady, which UpdateTextureDetail shows first,
	 * every pump, inside its own time limit. Without this a finished texture waited for the pass to come round to it again (over a second on a busy view).
	 */
	TMap<FBuildKey, TArray<FString>> FullWaiting;
	TArray<FString> FullReady;
	/** SetTextureDetailReach's: full detail within this, low again past it x FullTextureFarCm / FullTextureNearCm. */
	double TextureNearCm = FullTextureNearCm;
	TMap<FString, TArray<TPair<FBuildKey, int32>>> TextureUsers;

	/** Frees a Nanite build's head and table (counted in NaniteHeldBytes). */
	void ReleaseNaniteFile(FBuild& NaniteBuild);

	/** A mesh id to its Nanite file's record key and the mesh's upload hash the file must name. */
	TMap<FString, TPair<FString, FString>> MeshNanite;

	/**
	 * Frees a Ready Nanite file's inflated bytes once no mesh that names it still has to read them (one not resolved yet, or not past
	 * Building, does). Current is the mesh build that just finished, built or not; called whenever a mesh settles (built, reused, failed)
	 * and when the file itself becomes Ready, so a file whose mesh never builds is not held.
	 */
	void DropNaniteFileIfUnused(const FString& NaniteRecordKey, const FBuildKey& Current);
	/** What a set is started with: a place's entities (Prepare), its manifest-only assets (PrepareManifestOnly), or every mesh its manifest lists (PrepareManifestMeshes). */
	enum class EStartKind : uint8
	{
		Place,
		ManifestOnly,
		ManifestMeshes,
	};
	static TSharedRef<FMantlePlaceAssets> PrepareWith(const FMantlePlace& Place, const FMantlePlaceAssetSettings& Settings,
		FMantlePlaceAssetsDone OnDone, EStartKind StartKind);
	/** GetLiveMeshState / GetLiveMaterialState across the live sets, newest first. */
	static EMantleLiveAssetState LiveStateOf(const FString& Id, EAssetKind Kind, FString* OutError);
	/** One record's state in this set. */
	EMantleLiveAssetState StateOf(const FRecord& Record, FString* OutError) const;
	FRecord& EnsureRecord(const FString& Id, EAssetKind Kind, EMantleTextureRole Role = EMantleTextureRole::Color);
	/** Record's tier becomes Tier if that is sooner, with its Nanite and Lumen records; a queued build of it moves up in the download lines. */
	void HastenRecord(FRecord& Record, uint8 Tier);
	/** The soonest tier of the records a build is for. */
	uint8 TierOfBuild(const FBuildKey& Key) const;
	mutable int32 TierLookups = 0;
	/** A queued file (never a sound) joins the back of its tier's download line. */
	void AddToFetchLine(const FBuildKey& Key);
	/** A queued file whose tier became sooner joins the back of that line; its old entry no longer counts. */
	void PromoteQueued(const FBuildKey& Key, uint8 Tier);
	void FailRecord(FRecord& Record, const FString& Error);

	void FlushResolves();
	void OnResolved(const TArray<FString>& Ids, const FMantleAssetResolveResult& Resolved);
	void ApplyResolved(FRecord& Record, const FMantleUploadedAsset& Asset);
	void QueueTexturesOf(const FString& MaterialId, const TMap<FString, FString>& SlotTextures);

	/**
	 * The queued downloads that a waiting build holding decoded bytes names (a mesh's Lumen and Nanite files, a material's
	 * textures, a wheel's parts). StartFetches starts these even above MaxPendingBuildBytes, else the waiting builds hold the budget
	 * shut and what they wait for never starts.
	 */
	TSet<FBuildKey> QueuedFilesWaitedFor() const;
	void StartFetches();
	void OnFetched(const FBuildKey& Key, const FMantleAssetResult& Fetched);
	void StartDecodes();
	/** What a decode task hands back: the one its kind of asset fills, or why it could not be read. */
	struct FDecodedAsset
	{
		TSharedPtr<FMantleStaticMeshData> MeshV2;
		TSharedPtr<FMantlePreparedStaticMesh> Prepared;
		TSharedPtr<FMantlePreparedCollision> Collision;
		TSharedPtr<FMantleDecodedTexture> Texture;
		TSharedPtr<FMantlePlaceMaterialDesc> Material;
		TSharedPtr<const FMantleSoundData> Sound;
		TSharedPtr<FMantleSkinnedMesh> Skinned;
		TSharedPtr<const FMantleAnimClip> Clip;
		TSharedPtr<const FMantleHeightfield> Heightfield;
		TSharedPtr<const FMantleTerrainWeights> TerrainWeights;
		TSharedPtr<FMantleVehicleAsset> Vehicle;
		TSharedPtr<FMantleWeaponAsset> Weapon;
		TSharedPtr<FMantleWheelAsset> Wheel;
		FString Error;
	};
	void OnDecoded(const FBuildKey& Key, const FDecodedAsset& Asset);
	/** A vehicle's materials, from its document, as material records (off a dedicated server). */
	void QueueMaterialsOf(const FString& VehicleId, const TArray<FString>& MaterialIds);
	/** A vehicle's liveries, from its document, as color texture records (off a dedicated server). */
	void QueueLiveriesOf(const FString& VehicleId, const TArray<FString>& TextureIds);
	/** Item 2: a vehicle's part meshes, from its document, as mesh records without collision (off a dedicated server). */
	void QueueMeshesOf(const FString& VehicleId, const TArray<FString>& MeshIds);
	/**
	 * A vehicle's sounds (its horn's), from its document, as sound records (off a dedicated server, which hears
	 * nothing): they never hold the place up, as no sound does.
	 */
	void QueueSoundsOf(const FString& VehicleId, const TArray<FString>& SoundIds);
	/**
	 * What a weapon's document names. Its skeletal mesh and attachment meshes on every machine (a dedicated server
	 * builds the weapon definition too, and the definition needs them); its materials and sounds off a dedicated server.
	 */
	void QueueWeaponPartsOf(const FString& WeaponId, const FMantleWeaponAsset& Named);
	/**
	 * What a wheel's document names: its static mesh (no collision) and materials, on a machine that renders only; a dedicated
	 * server keeps the document alone. Returns the records the wheel waits for (empty off a rendering machine).
	 */
	TArray<FString> QueueWheelPartsOf(const FString& WheelId, const FMantleWheelAsset& Named);
	void QueueBuild(const FBuildKey& Key);
	void PromoteMaterials();
	void RunBuilds();
	/**
	 * A mesh whose Nanite file is big has it read on a worker before the build (the read is a copy of all of it). True when the build can go ahead now: nothing to read off the
	 * game thread, or the read is done; false while it is still running (the build is tried again next frame).
	 */
	bool NaniteReadReady(FBuild& Build);
	/** The root bytes of the Nanite data a mesh build will register (its file's header), 0 when it will register none. Cached on the build. */
	int64 NaniteRootBytesOf(FBuild& Build);
	void BuildOne(FBuild& Build);
	void OnCollisionCooked(const FBuildKey& Key, bool bSucceeded);
	void MarkReady(FBuild& Build, UObject* Object);
	void FailBuild(FBuild& Build, const FString& Error);
	void ReleasePending(FBuild& Build);

	void DrainCompletions();
	void CheckComplete();
	void LogProgress();

	/** Whether every sound record has failed or finished its build. */
	bool AllSoundsSettled() const;

	/** Adds the settled sounds to Result (once), and says so in the log after OnDone has fired. */
	void SettleSounds();

	/** Calls the WhenLiveSoundSettles callbacks whose sound has settled. */
	void NotifySoundWaiters();

	/** The mesh or material record for an id (textures are not looked up by id alone). */
	const FRecord* FindRecord(const FString& Id, EAssetKind Kind) const;
	UObject* FindObject(const FString& Id, EAssetKind Kind, FString* OutError) const;

	/** What Record (an id's record of Kind, or null) built, or null with the reason. */
	UObject* ObjectOf(const FRecord* Record, const FString& Id, EAssetKind Kind, FString* OutError) const;

	FMantlePlaceAssetSettings Settings;
	TSharedRef<FMantleAssetStore> Store;
	TSharedRef<IMantleAssetResolver> Resolver;
	TSharedRef<FCompletionQueue, ESPMode::ThreadSafe> Completions;
	FMantlePlaceAssetsDone OnDone;

	TMap<FString, FRecord> Records;

	/** Keys of the records not yet looked up (added, or sent back to be asked for again); FlushResolves drops the settled ones. */
	TSet<FString> ResolveWaiting;
	TMap<FBuildKey, FBuild> Builds;

	/**
	 * #189: every distinct file this set has asked the store for, and their cooked bytes: the place's need on disk, which the
	 * store's budget rises to hold (FMantleAssetStore::SetPlaceDemand). Only grows: a file let go is still the place's.
	 */
	TSet<FMantleContentHash> DemandHashes;
	int64 DemandBytes = 0;

	/** #189: a built file is not read again (its bytes are in memory), so it stops being pinned; Nanite files stay (pages are read from them). */
	void UnpinBuilt(FBuild& Build);

	/** Every answer seen, by id, including ones not asked for (a material's textures). */
	TMap<FString, FMantleUploadedAsset> ResolvedCache;

	/** Materials resolved whose cookInfo names textures, turned into texture records at the next Pump. */
	TArray<TPair<FString, TMap<FString, FString>>> PendingMaterialTextures;

	/**
	 * A vehicle reused from an earlier set is never decoded here, so what its document names (its materials
	 * and liveries) is taken from the built vehicle and turned into records at the next Pump, as a decoded one's are.
	 */
	struct FPendingVehicleLooks
	{
		FString VehicleId;
		TArray<FString> MaterialIds;
		TArray<FString> LiveryIds;
		/** Item 2: its parts' meshes. */
		TArray<FString> MeshIds;
		/** Its horn's sound. */
		TArray<FString> SoundIds;
	};
	TArray<FPendingVehicleLooks> PendingVehicleLooks;

	/** Meshes that built but whose collision could not be cooked: reported with the result. */
	TArray<FMantleParseError> CollisionErrors;

	int64 DownloadedBytes = 0;

	static constexpr int32 NearRows = 2;	// 0 front, 1 next
	/** A near line in front of each of the three queues. The main entry always stays: a near one counts only while its build is in that state and still near in that row. */
	TArray<FBuildKey> NearFetch[NearRows];
	TArray<FBuildKey> NearDecode[NearRows];
	TArray<FBuildKey> NearPartDecode[NearRows];
	TArray<FBuildKey> NearBuild[NearRows];
	struct FNearHolder
	{
		int64 Holder = 0;
		int32 Row = 0;
		/** The next of the holder's needs to look at. */
		int32 Cursor = 0;
		bool bLeaving = false;
		/** The record keys this holder counts in NearCount: leaving undoes exactly these, whatever has become of the mesh. */
		TSet<FString> Marked;
	};
	/** In the order the streamer sent them, leaving ones last. */
	TArray<FNearHolder> NearHolders;
	/** Record key -> how many holders mark it, per row. */
	TMap<FString, int32> NearCount[NearRows];
	double NearSliceSeconds = 0.001;
	double SolidSliceSeconds = 0.002;
	TArray<FString>* SolidStartLog = nullptr;
	TArray<FString>* DecodeStartLog = nullptr;
	TSet<FString> HeldBuildsForTests;
	/** Starts since the set began, unpacks and builds: every NearTurns-th takes the usual line first. */
	int32 NearDecodeTurn = 0;
	int32 NearBuildTurn = 0;
	/** Near downloads started since the usual queue's last turn. */
	int32 NearFetchesInRound = 0;
	/** Near files that began unpacking (ground markers). */
	int32 NearDecodesStarted = 0;
	/** Ground markers: the mesh, material and texture built last (LogHoldLast). */
	struct FLastBuilt
	{
		FString Id;
		FMantleGroundTimes Times;
	};
	FLastBuilt LastBuilt[3];

	/** Marks the meshes of new near holders and unmarks those of leaving ones, within NearSliceSeconds (at least one mesh). */
	void WalkNear();
	/** Holder's mesh MeshId goes near: its own record, its side files' records, and those its build names. */
	void MarkMesh(FNearHolder& Near, const FString& MeshId);
	void UnmarkNear(FNearHolder& Near, const FString& RecordKey);
	/** The lowest row any of the build's records is marked in, or INDEX_NONE. */
	int32 NearRowOf(const FBuildKey& Key) const;
	/** A near build joins the near line of its state (a download under way is raised in the store). Sounds never. */
	void AddNear(const FBuildKey& Key);
	/** The next key to start, from the front line, the next line or the usual one, in the turn's order; Ready says whether a key still counts (row -1: the usual line). */
	static bool TakeNearTurn(TArray<FBuildKey>& Front, TArray<FBuildKey>& Next, TArray<FBuildKey>& Main, int32 Turn, TFunctionRef<bool(const FBuildKey&, int32)> Ready, FBuildKey& OutKey, bool& bOutNear);

	/**
	 * The usual download lines, one a tier, soonest first; first asked, first served within one. Never sorted: a file whose tier became sooner is added to that line
	 * (FBuild::LineTier says which entry counts), and one whose tier became later moves when it is reached.
	 */
	TArray<FBuildKey> FetchLines[MantleAssetTiers::Last + 1];
	/** The tier a record made now is given (EnsureRecord): the asking holder's while AcquireEntityAssets runs, the naming record's for its textures. */
	uint8 CreatingTier = MantleAssetTiers::Normal;
	/** SetUrgentHolderSlot's slots. */
	TSet<int32> UrgentSlots;

	/** Sounds wait here until everything else has started downloading: they never hold the place up. */
	TArray<FBuildKey> SoundFetchQueue;

	TArray<FBuildKey> DecodeQueue;
	/** The collision parts' own line (MaxConcurrentPartDecodes). */
	TArray<FBuildKey> PartDecodeQueue;
	int32 PartDecodeTurn = 0;
	int32 PartDecodesInFlight = 0;
	/** Files that began unpacking, all and textures: a build notes both as it joins the line and again at its turn (FMantleGroundTimes::Ahead). */
	int32 DecodesStarted = 0;
	int32 TextureDecodesStarted = 0;
	/** Full-detail textures shown, and their waits from StartFullTexture. */
	int32 FullTexturesTimed = 0;
	double FullTextureWaitSeconds = 0.0;
	double LongestFullTextureWaitSeconds = 0.0;
	TArray<FBuildKey> BuildQueue;
	TArray<FBuildKey> WaitingMaterials;

	int32 ResolvesInFlight = 0;
	int32 FetchesInFlight = 0;
	int32 DecodesInFlight = 0;
	int32 MostFilesStartedInAPump = 0;
	int64 PendingBuildBytes = 0;
	/** Downloads started above MaxPendingBuildBytes for a waiting build (QueuedFilesWaitedFor). */
	int32 FetchesOverBudget = 0;

	double StartSeconds = 0.0;
	double NextProgressLogAt = 0.0;
	/** Game-thread time spent in BuildOne, for the TIMING line at completion. */
	int32 GameThreadBuilds = 0;
	double GameThreadBuildSeconds = 0.0;
	double LongestBuildSeconds = 0.0;
	FString LongestBuildId;
	bool bStarted = false;
	bool bCompleted = false;
	bool bSoundsSettled = false;

	/** WhenLiveSoundSettles callbacks by sound id, waiting for it to arrive. */
	TMap<FString, TArray<FSoundSettled>> SoundWaiters;

	FMantlePlaceAssetsResult Result;
	FTSTicker::FDelegateHandle TickerHandle;
};
