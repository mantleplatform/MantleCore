// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"
#include "MantleFrameMarks.h"

#include "MantleMemoryTags.h"

#include "Async/TaskGraphInterfaces.h"
#include "MantleAssetLibrary.h"
#include "MantlePlaceAssetsCoverage.h"
#include "MantlePlaceAssetLoaderShared.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "MantleEngineTag.h"
#include "MantleMeshLumenData.h"
#include "MantleBuildRecord.h"
#include "MantlePlaceStorage.h"
#include "MantleRuntime.h"
#include "Misc/ConfigCacheIni.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/WeakObjectPtrTemplates.h"

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantlePlaceAssetsPrivate
{
	/** Every set alive, oldest first: the library asks the newest one that knows an id. Game thread. */
	TArray<FMantlePlaceAssets*> GLiveSets;

	/** The set of the place that streams its cells (PrepareStreaming), when there is one: where a script's demand for an asset no live set has goes. Game thread. */
	TWeakPtr<FMantlePlaceAssets> GStreamingSet;

	/**
	 * Objects built by any set, by "<hash hex>:<kind>:<variant>", while something still holds them: a
	 * place rebuilt (a republish, a reconnect) reuses its meshes and textures without downloading,
	 * decoding or building them again. Weak, so nothing here keeps an object alive. Game thread.
	 */
	TMap<FString, TWeakObjectPtr<UObject>> GBuiltObjects;

	EMantleTextureRole TextureRoleOf(const uint8 Variant) { return static_cast<EMantleTextureRole>(Variant & 0x0F); }
	bool IsTextureCut(const uint8 Variant) { return (Variant & TextureCutVariant) != 0; }

	const TCHAR* RoleName(const EMantleTextureRole Role)
	{
		switch (Role)
		{
		case EMantleTextureRole::Normal: return TEXT("normal");
		case EMantleTextureRole::Data: return TEXT("data");
		case EMantleTextureRole::Color:
		default: return TEXT("color");
		}
	}

	double Megabytes(const int64 Bytes)
	{
		return static_cast<double>(Bytes) / (1024.0 * 1024.0);
	}
}

// ---- Statics ------------------------------------------------------------------------------------------

bool FMantlePlaceAssets::IsUploadedId(const FString& Id)
{
	if (Id.Len() != 37 || !Id.StartsWith(TEXT("ast_u"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	for (int32 Index = 5; Index < Id.Len(); ++Index)
	{
		const TCHAR Character = Id[Index];
		if (!((Character >= TEXT('0') && Character <= TEXT('9')) || (Character >= TEXT('a') && Character <= TEXT('f'))))
		{
			return false;
		}
	}
	return true;
}

bool FMantlePlaceAssets::IsUploadedSoundId(const FString& Id)
{
	return IsUploadedId(Id) && !FMantleAssetLibrary::Get().IsKnown(Id);
}

bool FMantlePlaceAssets::HasUploadedAssets(const FMantlePlace& Place)
{
	return MantlePlaceAssetsPrivate::PlaceHasUploadedAssets(Place, !IsRunningDedicatedServer());
}

FMantlePlaceAssetSettings FMantlePlaceAssetSettings::ForThisProcess()
{
	FMantlePlaceAssetSettings Settings;
	Settings.bRenderAssets = !IsRunningDedicatedServer();
	// Nanite files are for a process that draws and whose graphics run Nanite; any other never downloads one.
	Settings.bLoadNanite = Settings.bRenderAssets && FMantleNaniteSideFile::CanRunNanite();
	// A dedicated server keeps 4: several can share one machine, and nothing measured says one needs more.
	if (!Settings.bRenderAssets)
	{
		Settings.MaxConcurrentDecodes = 4;
	}
	if (GConfig)
	{
		const TCHAR* Section = TEXT("Mantle.PlaceAssets");
		int32 Int = 0;
		double Double = 0.0;
		bool Bool = false;
		if (GConfig->GetInt(Section, TEXT("MaxConcurrentResolves"), Int, GGameIni) && Int > 0) { Settings.MaxConcurrentResolves = Int; }
		if (GConfig->GetInt(Section, TEXT("MaxOutstandingFetches"), Int, GGameIni) && Int > 0) { Settings.MaxOutstandingFetches = Int; }
		if (GConfig->GetInt(Section, TEXT("MaxConcurrentDecodes"), Int, GGameIni) && Int > 0) { Settings.MaxConcurrentDecodes = Int; }
		if (GConfig->GetInt(Section, TEXT("MaxConcurrentPartDecodes"), Int, GGameIni) && Int > 0) { Settings.MaxConcurrentPartDecodes = Int; }
		if (GConfig->GetInt(Section, TEXT("MaxPendingBuildMB"), Int, GGameIni) && Int > 0) { Settings.MaxPendingBuildBytes = static_cast<int64>(Int) * 1024 * 1024; }
		if (GConfig->GetInt(Section, TEXT("MaxTextureGpuMB"), Int, GGameIni) && Int > 0) { Settings.MaxTextureGpuBytes = static_cast<int64>(Int) * 1024 * 1024; }
		if (GConfig->GetDouble(Section, TEXT("BuildSliceMs"), Double, GGameIni) && Double > 0.0) { Settings.BuildSliceMs = Double; }
		if (GConfig->GetDouble(Section, TEXT("ProgressLogSeconds"), Double, GGameIni) && Double >= 0.0) { Settings.ProgressLogSeconds = Double; }
		if (GConfig->GetBool(Section, TEXT("AsyncCollisionCook"), Bool, GGameIni)) { Settings.bAsyncCollisionCook = Bool; }
		if (GConfig->GetInt(Section, TEXT("ManifestOnlyMaxAssets"), Int, GGameIni) && Int >= 0) { Settings.MaxManifestOnlyAssets = Int; }
		if (GConfig->GetInt(Section, TEXT("ManifestOnlyMaxMB"), Int, GGameIni) && Int >= 0) { Settings.MaxManifestOnlyBytes = static_cast<int64>(Int) * 1024 * 1024; }
	}
	return Settings;
}

FMantlePlaceAssetSettings FMantlePlaceAssetSettings::ForManifestOnly()
{
	FMantlePlaceAssetSettings Settings = ForThisProcess();
	Settings.MaxConcurrentResolves = 1;
	Settings.MaxOutstandingFetches = FMath::Min(Settings.MaxOutstandingFetches, 4);
	Settings.MaxConcurrentDecodes = FMath::Min(Settings.MaxConcurrentDecodes, 2);
	Settings.BuildSliceMs = FMath::Min(Settings.BuildSliceMs, 2.0);
	return Settings;
}

bool FMantlePlaceAssets::HasManifestOnlyAssets(const FMantlePlace& Place, const bool bRenderAssets)
{
	const TSet<FString> Used = MantlePlaceAssetsPrivate::UploadedIdsPlaceSetTakes(Place, MantlePlaceAssetsPrivate::AddLiveWeaponDependencies, bRenderAssets);
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		// A clip everywhere (Entity:PlayClip, script API 1.18): a dedicated server never animates, but reads each clip's length for
		// ClipEnded (1.113).
		const bool bWanted = Asset.Kind == EMantleAssetKind::StaticMesh || Asset.Kind == EMantleAssetKind::AnimClip
			|| (bRenderAssets && Asset.Kind == EMantleAssetKind::Material);
		if (bWanted && IsUploadedId(Asset.Id) && !Used.Contains(Asset.Id))
		{
			return true;
		}
	}
	return false;
}

TSharedRef<FMantlePlaceAssets> FMantlePlaceAssets::Prepare(const FMantlePlace& Place, const FMantlePlaceAssetSettings& Settings,
	FMantlePlaceAssetsDone OnDone)
{
	return PrepareWith(Place, Settings, MoveTemp(OnDone), EStartKind::Place);
}

TSharedRef<FMantlePlaceAssets> FMantlePlaceAssets::PrepareManifestOnly(const FMantlePlace& Place, const FMantlePlaceAssetSettings& Settings,
	FMantlePlaceAssetsDone OnDone)
{
	return PrepareWith(Place, Settings, MoveTemp(OnDone), EStartKind::ManifestOnly);
}

TSharedRef<FMantlePlaceAssets> FMantlePlaceAssets::PrepareManifestMeshes(const FMantlePlace& Root, const FMantlePlaceAssetSettings& Settings,
	FMantlePlaceAssetsDone OnDone)
{
	return PrepareWith(Root, Settings, MoveTemp(OnDone), EStartKind::ManifestMeshes);
}

TSharedRef<FMantlePlaceAssets> FMantlePlaceAssets::PrepareStreaming(const FMantlePlace& Root, const FMantlePlaceAssetSettings& Settings,
	FMantlePlaceAssetsDone OnDone)
{
	check(IsInGameThread());
	TSharedRef<FMantlePlaceAssets> Set = MakeShareable(new FMantlePlaceAssets(Settings, MoveTemp(OnDone)));
	Set->bStreaming = true;
	// The root's asset list is every cell's asset list too (contract 2): kept by id, so a cell's meshes find their Lumen and Nanite entries.
	Set->StreamManifest = Root.Assets;
	for (const FMantleAssetRef& Asset : Set->StreamManifest)
	{
		Set->StreamManifestById.Add(Asset.Id, &Asset);
	}
	Set->Start(Root);
	MantlePlaceAssetsPrivate::GStreamingSet = Set;
	if (Set->Settings.bAutoPump)
	{
		const TWeakPtr<FMantlePlaceAssets> Weak = Set;
		// A streaming set keeps pumping for as long as it lives: cells ask it for assets and give them back all the time.
		Set->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
		{
			if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
			{
				Pinned->Pump();
				return true;
			}
			return false;
		}));
	}
	return Set;
}

TSharedPtr<FMantlePlaceAssets> FMantlePlaceAssets::PrepareManifestOnlyForThisProcess(const FMantlePlace& Place)
{
	const FMantlePlaceAssetSettings Settings = FMantlePlaceAssetSettings::ForManifestOnly();
	if (!HasManifestOnlyAssets(Place, Settings.bRenderAssets))
	{
		return nullptr;
	}
	const FString PlaceId = Place.PlaceId;
	return PrepareManifestOnly(Place, Settings, FMantlePlaceAssetsDone::CreateLambda([PlaceId](const FMantlePlaceAssetsResult& Result)
	{
		// Nothing waits on this set: a failure only means a script's spawn or material swap of
		// that id fails with the reason (GetLiveMeshState), so it is logged, never fatal.
		if (!Result.bSuccess)
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS manifest-only assets of place %s: %d did not load:\n%s"),
				*PlaceId, Result.Errors.Num(), *Result.ErrorSummary());
		}
	}));
}

TSharedRef<FMantlePlaceAssets> FMantlePlaceAssets::PrepareTextures(const TArray<FString>& Ids, const FMantlePlaceAssetSettings& Settings,
	FMantlePlaceAssetsDone OnDone)
{
	check(IsInGameThread());
	TSharedRef<FMantlePlaceAssets> Set = MakeShareable(new FMantlePlaceAssets(Settings, MoveTemp(OnDone)));
	Set->StartTextures(Ids);
	if (Set->Settings.bAutoPump)
	{
		const TWeakPtr<FMantlePlaceAssets> Weak = Set;
		Set->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
		{
			if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
			{
				Pinned->Pump();
				return !Pinned->IsComplete() || !Pinned->AreSoundsSettled();
			}
			return false;
		}));
	}
	return Set;
}

TSharedRef<FMantlePlaceAssets> FMantlePlaceAssets::PrepareCustomAvatar(const FMantleCustomAvatarDoc& Doc, const FMantlePlaceAssetSettings& Settings,
	FMantlePlaceAssetsDone OnDone)
{
	check(IsInGameThread());
	TSharedRef<FMantlePlaceAssets> Set = MakeShareable(new FMantlePlaceAssets(Settings, MoveTemp(OnDone)));
	Set->StartCustomAvatar(Doc);
	if (Set->Settings.bAutoPump)
	{
		const TWeakPtr<FMantlePlaceAssets> Weak = Set;
		Set->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
		{
			if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
			{
				Pinned->Pump();
				return !Pinned->IsComplete() || !Pinned->AreSoundsSettled();
			}
			return false;
		}));
	}
	return Set;
}

TSharedPtr<FMantlePlaceAssets> FMantlePlaceAssets::PrepareTexturesForThisProcess(const TArray<FString>& Ids)
{
	return PrepareTextures(Ids, FMantlePlaceAssetSettings::ForThisProcess(), FMantlePlaceAssetsDone::CreateLambda([](const FMantlePlaceAssetsResult& Result)
	{
		// Nothing waits on this set: a tile that failed only means that part of the map is not drawn, so it is logged, never fatal.
		if (!Result.bSuccess)
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS on-demand textures: %d did not load:\n%s"), Result.Errors.Num(), *Result.ErrorSummary());
		}
	}));
}

TSharedRef<FMantlePlaceAssets> FMantlePlaceAssets::PrepareWith(const FMantlePlace& Place, const FMantlePlaceAssetSettings& Settings,
	FMantlePlaceAssetsDone OnDone, const EStartKind StartKind)
{
	check(IsInGameThread());
	TSharedRef<FMantlePlaceAssets> Set = MakeShareable(new FMantlePlaceAssets(Settings, MoveTemp(OnDone)));
	switch (StartKind)
	{
	case EStartKind::ManifestOnly:
		Set->StartManifestOnly(Place);
		break;
	case EStartKind::ManifestMeshes:
		Set->StartManifestMeshes(Place);
		break;
	case EStartKind::Place:
	default:
		Set->Start(Place);
		break;
	}
	if (Set->Settings.bAutoPump)
	{
		const TWeakPtr<FMantlePlaceAssets> Weak = Set;
		Set->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
		{
			if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
			{
				Pinned->Pump();
				// Past OnDone while sounds are still arriving: they bind to their emitters as they do.
				return !Pinned->IsComplete() || !Pinned->AreSoundsSettled();
			}
			return false;
		}));
	}
	return Set;
}

FString FMantlePlaceAssets::RecordKey(const FString& Id, const EAssetKind Kind, const EMantleTextureRole Role)
{
	return Kind == EAssetKind::Texture
		? FString::Printf(TEXT("%s:texture:%s"), *Id, MantlePlaceAssetsPrivate::RoleName(Role))
		: FString::Printf(TEXT("%s:%s"), *Id, KindName(Kind));
}

const TCHAR* FMantlePlaceAssets::KindName(const EAssetKind Kind)
{
	switch (Kind)
	{
	case EAssetKind::Material: return TEXT("material");
	case EAssetKind::Texture: return TEXT("texture");
	case EAssetKind::Sound: return TEXT("sound");
	case EAssetKind::Heightfield: return TEXT("heightfield");
	// An uploaded texture read for its weights; ApplyResolved holds it to the API's "texture".
	case EAssetKind::TerrainWeights: return TEXT("weightmap");
	// The API's kinds: what a resolved asset's kind must be.
	case EAssetKind::SkeletalMesh: return TEXT("skeletalmesh");
	case EAssetKind::AnimClip: return TEXT("animclip");
	case EAssetKind::Vehicle: return TEXT("vehicle");
	case EAssetKind::Weapon: return TEXT("weapon");
	case EAssetKind::Wheel: return TEXT("wheel");
	// #149: a static mesh's Lumen side file (MLD1), stored as the plugin baked it.
	case EAssetKind::Lumen: return TEXT("lumen");
	// A static mesh's Nanite file (MNZ2 holding MND1), stored as the plugin baked it.
	case EAssetKind::Nanite: return TEXT("nanite");
	// A mesh's collision part. Not "mesh ...": log readers count "built mesh" lines.
	case EAssetKind::MeshCollision: return TEXT("collision");
	// A VoxelWorld's blocks (MBW1); its tiles are uploaded textures, held to the API's "texture" like a weightmap.
	case EAssetKind::VoxelWorld: return TEXT("voxelworld");
	case EAssetKind::VoxelTile: return TEXT("voxeltile");
	case EAssetKind::Mesh:
	default: return TEXT("mesh");
	}
}

// ---- Lifetime -----------------------------------------------------------------------------------------

FMantlePlaceAssets::FMantlePlaceAssets(const FMantlePlaceAssetSettings& InSettings, FMantlePlaceAssetsDone InOnDone)
	: Settings(InSettings)
	, Store(InSettings.Store.IsValid() ? InSettings.Store.ToSharedRef() : FMantleAssetStore::Get().AsShared())
	, Resolver(InSettings.Resolver.IsValid() ? InSettings.Resolver.ToSharedRef() : CreateApiResolver(IsRunningDedicatedServer()))
	, Completions(MakeShared<FCompletionQueue, ESPMode::ThreadSafe>())
	, OnDone(MoveTemp(InOnDone))
{
	MantlePlaceAssetsPrivate::GLiveSets.Add(this);
	// A join: size the disk budget from the drive as it is now (#189).
	Store->RefreshBudget();
}

FMantlePlaceAssets::~FMantlePlaceAssets()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
	}
	MantlePlaceAssetsPrivate::GLiveSets.Remove(this);
	// The place was left: size the budget for, and save, all it needed (a growing need is only saved in steps). The room stays.
	Store->RefreshBudget();
	for (TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		FBuild& Build = Pair.Value;
		if (Build.RequestId != 0)
		{
			Store->Cancel(Build.RequestId);
			Build.RequestId = 0;
		}
		if (Build.bPinned)
		{
			Store->Unpin(Build.Key.Hash);
			Build.bPinned = false;
		}
	}

	// #189: what is left once a place's set is gone, in every log, so a leak shows without anyone sampling by hand. The textures and
	// meshes the set built go at the next garbage collection (MANTLE_GC counts the objects, MANTLE_NANITE_PAGES the Nanite stores).
	const FMantleAssetStore::FUsage Usage = Store->GetUsage();
	const FPlatformMemoryStats Memory = FPlatformMemory::GetStats();
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS set released: %d set(s) left; the place asked for %d files %.0f MB; store %d files %.0f MB of a %.0f MB budget, pinned %d files %.0f MB; process private %.0f MB, working set %.0f MB"),
		MantlePlaceAssetsPrivate::GLiveSets.Num(), DemandHashes.Num(), MantlePlaceAssetsPrivate::Megabytes(DemandBytes),
		Usage.StoredFiles, MantlePlaceAssetsPrivate::Megabytes(Usage.StoredBytes), MantlePlaceAssetsPrivate::Megabytes(Usage.BudgetBytes), Usage.PinnedFiles,
		MantlePlaceAssetsPrivate::Megabytes(Usage.PinnedBytes), MantlePlaceAssetsPrivate::Megabytes(static_cast<int64>(Memory.UsedVirtual)),
		MantlePlaceAssetsPrivate::Megabytes(static_cast<int64>(Memory.UsedPhysical)));
}

void FMantlePlaceAssets::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		if (Pair.Value.Object)
		{
			Collector.AddReferencedObject(Pair.Value.Object);
		}
	}
}

// ---- Start --------------------------------------------------------------------------------------------

void FMantlePlaceAssets::Start(const FMantlePlace& Place)
{
	using namespace MantlePlaceAssetsPrivate;

	StartSeconds = FPlatformTime::Seconds();
	NextProgressLogAt = StartSeconds + Settings.ProgressLogSeconds;

	TSet<FString> SkippedMaterials;
	TSet<FString> SkippedSounds;
	TSet<FString> SkippedSkeletal;
	int32 SkippedSlots = 0;
	TSet<FString> SkippedTextures;
	// A Scatter on terrain may filter by paint layer (#187, or a script may switch it on): every Terrain's weightmaps are then read with
	// their pixels on every net mode, since a server generates the Scatter too.
	const bool bScatterOnTerrain = Place.Entities.ContainsByPredicate([](const FMantleEntity& Entity)
	{
		const FMantleScatterParams* Scatter = Entity.Props.TryGet<FMantleScatterParams>();
		return Scatter && Scatter->Placement == EMantleScatterPlacement::Terrain;
	});
	// Which assets each entity uses is ForEachEntityAssetUse's one answer; this only says what each use costs here.
	for (const FMantleEntity* EntityPtr : MantlePlaceAndPrefabEntities(Place))
	{
		ForEachEntityAssetUse(*EntityPtr, bScatterOnTerrain, [this, &SkippedMaterials, &SkippedSlots, &SkippedSounds, &SkippedSkeletal,
			&SkippedTextures](const FPlaceAssetUse& Use)
		{
			if (Use.bDrawnOnly && !Settings.bRenderAssets)
			{
				switch (Use.Kind)
				{
				case EPlaceAssetUse::Material: SkippedMaterials.Add(Use.Id); ++SkippedSlots; break;
				case EPlaceAssetUse::Sound: SkippedSounds.Add(Use.Id); break;
				case EPlaceAssetUse::SkeletalMesh: SkippedSkeletal.Add(Use.Id); break;
				case EPlaceAssetUse::Texture:
				case EPlaceAssetUse::VoxelTile: SkippedTextures.Add(Use.Id); break;
				default: break;
				}
				return;
			}
			switch (Use.Kind)
			{
			case EPlaceAssetUse::Mesh:
			{
				FRecord& Record = EnsureRecord(Use.Id, EAssetKind::Mesh);
				Record.bCollision = Record.bCollision || Use.bSolid;
				break;
			}
			case EPlaceAssetUse::Material: EnsureRecord(Use.Id, EAssetKind::Material); break;
			case EPlaceAssetUse::SkeletalMesh: EnsureRecord(Use.Id, EAssetKind::SkeletalMesh); break;
			case EPlaceAssetUse::AnimClip: EnsureRecord(Use.Id, EAssetKind::AnimClip); break;
			case EPlaceAssetUse::Vehicle: EnsureRecord(Use.Id, EAssetKind::Vehicle); break;
			case EPlaceAssetUse::Weapon: EnsureRecord(Use.Id, EAssetKind::Weapon); break;
			case EPlaceAssetUse::Sound: EnsureRecord(Use.Id, EAssetKind::Sound); break;
			case EPlaceAssetUse::Texture: EnsureRecord(Use.Id, EAssetKind::Texture, Use.Role); break;
			case EPlaceAssetUse::Weightmap: EnsureRecord(Use.Id, EAssetKind::Texture, EMantleTextureRole::Data); break;
			case EPlaceAssetUse::VoxelWorld: EnsureRecord(Use.Id, EAssetKind::VoxelWorld); break;
			case EPlaceAssetUse::VoxelTile: EnsureRecord(Use.Id, EAssetKind::VoxelTile); break;
			case EPlaceAssetUse::Heightfield: EnsureRecord(Use.Id, EAssetKind::Heightfield); break;
			case EPlaceAssetUse::TerrainPixels: EnsureRecord(Use.Id, EAssetKind::TerrainWeights).bKeepPixels = true; break;
			case EPlaceAssetUse::TerrainWeights: EnsureRecord(Use.Id, EAssetKind::TerrainWeights); break;
			}
		});
	}
	// A script may spawn or clone any mesh of the place as a solid object, so a place that can run one has every mesh built
	// with collision (a mesh placed without collision would otherwise be walked through).
	bScriptsMaySpawn = !Place.Scripts.IsEmpty() || !Place.Storage.IsEmpty();
	if (bScriptsMaySpawn)
	{
		for (TPair<FString, FRecord>& Pair : Records)
		{
			Pair.Value.bCollision = Pair.Value.bCollision || Pair.Value.Kind == EAssetKind::Mesh;
		}
	}

	int32 ManifestCount = 0;
	int64 ManifestBytes = 0;
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		if (IsUploadedId(Asset.Id))
		{
			++ManifestCount;
			ManifestBytes += FMath::Max<int64>(Asset.Bytes, 0);

			// A sound the place publishes is one its scripts may play (Sounds:Play), whether or
			// not an emitter uses it: the same record an emitter's sound gets, so it is fetched once.
			if (Asset.Kind == EMantleAssetKind::Sound)
			{
				if (Settings.bRenderAssets)
				{
					EnsureRecord(Asset.Id, EAssetKind::Sound);
				}
				else
				{
					SkippedSounds.Add(Asset.Id);
				}
			}

			// Every vehicle the place lists comes with it: a script may spawn one, and a
			// client must be able to build any vehicle the server replicates to it.
			if (Asset.Kind == EMantleAssetKind::Vehicle)
			{
				EnsureRecord(Asset.Id, EAssetKind::Vehicle);
			}

			// Every weapon the place lists comes with it: a client must be able to build any weapon the server hands out.
			if (Asset.Kind == EMantleAssetKind::Weapon)
			{
				EnsureRecord(Asset.Id, EAssetKind::Weapon);
			}
		}
	}

	// Every vehicle the place's storage resolved, parked by a VehicleSpawn or not: a script spawns a
	// stored vehicle by its item id, so the server must have built it (physics) and a client must be able to build
	// the car the server replicates. Like the manifest's vehicles above, these are not held to the manifest-only cap.
	for (const FString& StoredVehicleId : FMantleStorage::StoredVehicleAssetIds(Place))
	{
		EnsureRecord(StoredVehicleId, EAssetKind::Vehicle);
	}

	// A stored weapon is available to Backpack:Grant even when the place has no WeaponSpawn.
	for (const FString& StoredWeaponId : FMantleStorage::StoredWeaponAssetIds(Place))
	{
		EnsureRecord(StoredWeaponId, EAssetKind::Weapon);
	}

	// A stored wheel is available to scripts by its asset id. Its document is read on every machine; its mesh and materials
	// are queued from the document (QueueWheelPartsOf), off a dedicated server only.
	for (const FString& StoredWheelId : FMantleStorage::StoredWheelAssetIds(Place))
	{
		EnsureRecord(StoredWheelId, EAssetKind::Wheel);
	}

	// Item 5: the images the place's UI documents show, color textures with straight alpha
	// as the document host draws them (MantleRml::ResolveAssetTexture). Only the uiDocuments entry
	// names them, so nothing above takes them; a dedicated server shows no UI and takes none.
	for (const FMantleUIDocument& Document : Place.UIDocuments)
	{
		if (!Document.IsImage() || !IsUploadedId(Document.Asset))
		{
			continue;
		}
		if (Settings.bRenderAssets)
		{
			EnsureRecord(Document.Asset, EAssetKind::Texture, EMantleTextureRole::Color);
		}
		else
		{
			SkippedTextures.Add(Document.Asset);
		}
	}

	if (Settings.bRenderAssets)
	{
		AddLumenRecords(Place);
	}
	if (Settings.bLoadNanite)
	{
		AddNaniteRecords(Place);
	}

	int32 MeshCount = 0;
	int32 MaterialCount = 0;
	int32 SoundCount = 0;
	int32 TextureCount = 0;
	int32 SkeletalCount = 0;
	int32 HeightfieldCount = 0;
	int32 VehicleCount = 0;
	int32 WeaponCount = 0;
	int32 WheelCount = 0;
	int32 LumenCount = 0;
	int32 NaniteCount = 0;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const EAssetKind Kind = Pair.Value.Kind;
		(Kind == EAssetKind::Nanite ? NaniteCount : Kind == EAssetKind::Lumen ? LumenCount : Kind == EAssetKind::Mesh ? MeshCount : Kind == EAssetKind::Material ? MaterialCount : Kind == EAssetKind::Sound ? SoundCount
			: (Kind == EAssetKind::SkeletalMesh || Kind == EAssetKind::AnimClip) ? SkeletalCount : Kind == EAssetKind::Heightfield ? HeightfieldCount
			: Kind == EAssetKind::Vehicle ? VehicleCount : Kind == EAssetKind::Weapon ? WeaponCount
			: Kind == EAssetKind::Wheel ? WheelCount : TextureCount) += 1;
	}
	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_PLACE_ASSETS preflight place %s: %d uploaded assets in the manifest (about %.1f MB as uploaded); entities use %d uploaded meshes, %d uploaded materials, %d uploaded decal textures and %d uploaded skeletal meshes and clips; %d uploaded sounds (emitters' and the manifest's)"),
		*Place.PlaceId, ManifestCount, Megabytes(ManifestBytes), MeshCount, MaterialCount, TextureCount, SkeletalCount, SoundCount);
	if (HeightfieldCount > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS preflight place %s: terrain uses %d uploaded heightfield(s)"), *Place.PlaceId, HeightfieldCount);
	}
	if (VehicleCount > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS preflight place %s: %d uploaded vehicle(s)"), *Place.PlaceId, VehicleCount);
	}
	if (WeaponCount > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS preflight place %s: %d uploaded weapon(s)"), *Place.PlaceId, WeaponCount);
	}
	if (WheelCount > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS preflight place %s: %d uploaded wheel(s)"), *Place.PlaceId, WheelCount);
	}
	if (Settings.bRenderAssets)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS preflight place %s: Lumen data for %d of %d uploaded meshes (#149)"), *Place.PlaceId, LumenCount, MeshCount);
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS preflight place %s: Nanite data for %d of %d uploaded meshes%s"), *Place.PlaceId, NaniteCount, MeshCount,
			Settings.bLoadNanite ? TEXT("") : TEXT(" (this machine does not run Nanite: none downloaded)"));
	}
	if (!Settings.bRenderAssets)
	{
		Result.SkippedMaterials = SkippedMaterials.Num();
		Result.SkippedSounds = SkippedSounds.Num();
		Result.SkippedSkeletal = SkippedSkeletal.Num();
		UE_LOG(LogMantle, Log,
			TEXT("MANTLE_PLACE_ASSETS skip %d uploaded materials (%d slots) and their textures, %d decal textures, %d uploaded sounds and %d uploaded skeletal meshes on the dedicated server (clips: their length only): nothing renders or is heard here, meshes are downloaded for collision"),
			SkippedMaterials.Num(), SkippedSlots, SkippedTextures.Num(), SkippedSounds.Num(), SkippedSkeletal.Num());
	}
	bStarted = true;
}

void FMantlePlaceAssets::StartManifestOnly(const FMantlePlace& Place)
{
	using namespace MantlePlaceAssetsPrivate;

	StartSeconds = FPlatformTime::Seconds();
	NextProgressLogAt = StartSeconds + Settings.ProgressLogSeconds;

	// The entities' own assets, and their vehicles' parts and materials, are the place set's (Prepare);
	// this one takes only what nothing placed uses, in manifest order, until either cap is reached.
	// Taking one again here would also shadow the place set's built object: the library asks the newest
	// set that knows an id, and this one is newer and still loading. Textures come with the materials
	// that name them, as in Prepare, and sounds are not built by this loader at all.
	const TSet<FString> Used = UploadedIdsPlaceSetTakes(Place, AddLiveWeaponDependencies, Settings.bRenderAssets);
	TSet<FString> Seen;
	int32 Taken = 0;
	int64 TakenBytes = 0;
	int32 OverCap = 0;
	int32 SkippedMaterials = 0;
	// A mesh's Nanite file is a download of its own, so it counts against the byte cap: a mesh whose pair does not fit is taken without it.
	TMap<FString, const FMantleAssetRef*> ById;
	TSet<FString> NaniteMeshes;
	const FString NaniteEngine = FMantleNaniteSideFile::EngineTag();
	if (Settings.bLoadNanite)
	{
		for (const FMantleAssetRef& Entry : Place.Assets)
		{
			ById.Add(Entry.Id, &Entry);
		}
	}
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		const bool bMesh = Asset.Kind == EMantleAssetKind::StaticMesh;
		const bool bMaterial = Asset.Kind == EMantleAssetKind::Material;
		// A place clip no SkeletalMesh plays yet, for Entity:PlayClip (script API 1.18); a dedicated server reads only its length (1.113).
		const bool bClip = Asset.Kind == EMantleAssetKind::AnimClip;
		if ((!bMesh && !bMaterial && !bClip) || !IsUploadedId(Asset.Id) || Used.Contains(Asset.Id) || Seen.Contains(Asset.Id))
		{
			continue;
		}
		Seen.Add(Asset.Id);
		if (bMaterial && !Settings.bRenderAssets)
		{
			++SkippedMaterials;
			continue;
		}
		const int64 Bytes = FMath::Max<int64>(Asset.Bytes, 0);
		if (Taken >= Settings.MaxManifestOnlyAssets || TakenBytes + Bytes > Settings.MaxManifestOnlyBytes)
		{
			++OverCap;
			UE_LOG(LogMantle, Warning,
				TEXT("MANTLE_PLACE_ASSETS skip manifest-only %s %s: over the cap of %d assets / %.1f MB a place may have downloaded for scripts"),
				bMesh ? TEXT("mesh") : bClip ? TEXT("clip") : TEXT("material"), *Asset.Id, Settings.MaxManifestOnlyAssets,
				Megabytes(Settings.MaxManifestOnlyBytes));
			continue;
		}
		int64 NaniteBytes = -1;
		if (bMesh && Settings.bLoadNanite && !Asset.Nanite.IsEmpty())
		{
			const FMantleAssetRef* const* Entry = ById.Find(Asset.Nanite);
			if (Entry && IsUploadedId((*Entry)->Id) && FMantleNaniteSideFile::ShouldFetch(true, (*Entry)->Engine, NaniteEngine))
			{
				NaniteBytes = FMath::Max<int64>((*Entry)->Bytes, 0);
			}
		}
		const bool bWithNanite = NaniteBytes >= 0 && TakenBytes + Bytes + NaniteBytes <= Settings.MaxManifestOnlyBytes;
		if (NaniteBytes >= 0 && !bWithNanite)
		{
			UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS manifest-only mesh %s taken without its Nanite file (%.1f MB): over the cap of %.1f MB"),
				*Asset.Id, Megabytes(NaniteBytes), Megabytes(Settings.MaxManifestOnlyBytes));
		}
		if (bWithNanite)
		{
			NaniteMeshes.Add(Asset.Id);
		}
		++Taken;
		TakenBytes += Bytes + (bWithNanite ? NaniteBytes : 0);
		FRecord& Record = EnsureRecord(Asset.Id, bMesh ? EAssetKind::Mesh : bClip ? EAssetKind::AnimClip : EAssetKind::Material);
		// A script may spawn the mesh with collision on (the default), so it is built with it.
		Record.bCollision = Record.bCollision || bMesh;
	}
	if (Settings.bRenderAssets)
	{
		AddLumenRecords(Place);
	}
	if (Settings.bLoadNanite)
	{
		AddNaniteRecords(Place, &NaniteMeshes);
	}

	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_PLACE_ASSETS manifest-only place %s: %d uploaded assets no entity or vehicle uses (about %.1f MB as uploaded), %d skipped over the cap, %d materials skipped on the dedicated server"),
		*Place.PlaceId, Taken, Megabytes(TakenBytes), OverCap, SkippedMaterials);
	Result.SkippedMaterials = SkippedMaterials;
	bStarted = true;
}

void FMantlePlaceAssets::StartManifestMeshes(const FMantlePlace& Place)
{
	using namespace MantlePlaceAssetsPrivate;

	StartSeconds = FPlatformTime::Seconds();
	NextProgressLogAt = StartSeconds + Settings.ProgressLogSeconds;

	// Every mesh, with collision: which entities use a mesh, and whether any of them collides, is not known until the cells are read. A mesh
	// the place's own set then wants without collision is built again there (from the store, with nothing to cook); one it wants with
	// collision is reused. Nothing else: a dedicated server builds no material, and no side file is read without one.
	TSet<FString> Seen;
	int32 Taken = 0;
	int64 TakenBytes = 0;
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		if (Asset.Kind != EMantleAssetKind::StaticMesh || !IsUploadedId(Asset.Id) || Seen.Contains(Asset.Id))
		{
			continue;
		}
		Seen.Add(Asset.Id);
		FRecord& Record = EnsureRecord(Asset.Id, EAssetKind::Mesh);
		Record.bCollision = true;
		++Taken;
		TakenBytes += FMath::Max<int64>(Asset.Bytes, 0);
	}
	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_PLACE_ASSETS manifest meshes of place %s: %d uploaded meshes (about %.1f MB as uploaded), built with collision while the cells are read"),
		*Place.PlaceId, Taken, Megabytes(TakenBytes));
	bStarted = true;
}

void FMantlePlaceAssets::StartTextures(const TArray<FString>& Ids)
{
	using namespace MantlePlaceAssetsPrivate;

	StartSeconds = FPlatformTime::Seconds();
	NextProgressLogAt = StartSeconds + Settings.ProgressLogSeconds;

	// Only what is asked for, and only where something draws: a dedicated server shows no map. A record that is already here (the id given twice) is the same one.
	int32 Taken = 0;
	int32 Skipped = 0;
	for (const FString& Id : Ids)
	{
		if (!Settings.bRenderAssets || !IsUploadedId(Id))
		{
			++Skipped;
			continue;
		}
		EnsureRecord(Id, EAssetKind::Texture, EMantleTextureRole::Color);
		++Taken;
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS on-demand textures: %d asked for, %d skipped (not an uploaded id, or nothing draws here)"), Taken, Skipped);
	bStarted = true;
}

void FMantlePlaceAssets::StartCustomAvatar(const FMantleCustomAvatarDoc& Doc)
{
	StartSeconds = FPlatformTime::Seconds();
	NextProgressLogAt = StartSeconds + Settings.ProgressLogSeconds;

	// Where something draws only: a dedicated server loads no body, material or clip (it works from the version's facts).
	int32 Taken = 0;
	if (Settings.bRenderAssets)
	{
		if (IsUploadedId(Doc.Mesh))
		{
			EnsureRecord(Doc.Mesh, EAssetKind::SkeletalMesh);
			++Taken;
		}
		for (const FString& Material : Doc.Materials)
		{
			if (IsUploadedId(Material))
			{
				EnsureRecord(Material, EAssetKind::Material);
				++Taken;
			}
		}
		for (const FString& Id : Doc.NamedIds())
		{
			if (Id != Doc.Mesh && !Doc.Materials.Contains(Id) && IsUploadedId(Id))
			{
				EnsureRecord(Id, EAssetKind::AnimClip);
				++Taken;
			}
		}
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS custom avatar parts: %d asset(s) asked for (body %s)"), Taken, *Doc.Mesh);
	bStarted = true;
}

void FMantlePlaceAssets::AddLumenRecords(const FMantlePlace& Place)
{
	TMap<FString, const FMantleAssetRef*> ById;
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		ById.Add(Asset.Id, &Asset);
	}
	TArray<FString> MeshIds;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		if (Pair.Value.Kind == EAssetKind::Mesh)
		{
			MeshIds.AddUnique(Pair.Value.Id);
		}
	}
	AddLumenRecordsFor(ById, MeshIds);
}

void FMantlePlaceAssets::AddLumenRecordsFor(const TMap<FString, const FMantleAssetRef*>& ById, const TArray<FString>& MeshIds)
{
	const FString Engine = FMantleMeshLumenFile::EngineTag();
	int32 OtherEngine = 0;
	for (const FString& MeshId : MeshIds)
	{
		const FMantleAssetRef* const* Mesh = ById.Find(MeshId);
		const FMantleAssetRef* const* Lumen = Mesh && !(*Mesh)->Lumen.IsEmpty() ? ById.Find((*Mesh)->Lumen) : nullptr;
		if (!Lumen || !IsUploadedId((*Lumen)->Id))
		{
			continue;
		}
		if (!MantleEngineTag::Matches((*Lumen)->Engine, Engine))
		{
			++OtherEngine;
			UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS mesh %s Lumen data not present: baked by engine %s, this client is %s"), *MeshId, *(*Lumen)->Engine, *Engine);
			continue;
		}
		EnsureRecord((*Lumen)->Id, EAssetKind::Lumen);
		SetSideFile(MeshLumen, MeshId, RecordKey((*Lumen)->Id, EAssetKind::Lumen, EMantleTextureRole::Color), (*Mesh)->Hash);
	}
	if (OtherEngine > 0 && !(bStreaming && bCompleted))
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS %d mesh(es)' Lumen data was baked by another engine than this client's (%s): built without it"), OtherEngine, *Engine);
	}
}

void FMantlePlaceAssets::AddNaniteRecords(const FMantlePlace& Place, const TSet<FString>* OnlyMeshes)
{
	TMap<FString, const FMantleAssetRef*> ById;
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		ById.Add(Asset.Id, &Asset);
	}
	TArray<FString> MeshIds;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		if (Pair.Value.Kind == EAssetKind::Mesh)
		{
			// A manifest-only set names the meshes whose Nanite file fits its download cap (the others are taken without it).
			if (OnlyMeshes && !OnlyMeshes->Contains(Pair.Value.Id))
			{
				continue;
			}
			MeshIds.AddUnique(Pair.Value.Id);
		}
	}
	AddNaniteRecordsFor(ById, MeshIds);
}

void FMantlePlaceAssets::AddNaniteRecordsFor(const TMap<FString, const FMantleAssetRef*>& ById, const TArray<FString>& MeshIds)
{
	const FString Engine = FMantleNaniteSideFile::EngineTag();
	int32 OtherEngine = 0;
	for (const FString& MeshId : MeshIds)
	{
		const FMantleAssetRef* const* Mesh = ById.Find(MeshId);
		const FMantleAssetRef* const* Nanite = Mesh && !(*Mesh)->Nanite.IsEmpty() ? ById.Find((*Mesh)->Nanite) : nullptr;
		if (!Nanite || !IsUploadedId((*Nanite)->Id))
		{
			continue;
		}
		// Decided from the manifest, before any download: a file this engine cannot read (MantleEngineTag::Matches) is never fetched.
		if (!FMantleNaniteSideFile::ShouldFetch(Settings.bLoadNanite, (*Nanite)->Engine, Engine))
		{
			++OtherEngine;
			UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS mesh %s Nanite data not present: baked for engine %s, this client is %s"), *MeshId, *(*Nanite)->Engine, *Engine);
			continue;
		}
		EnsureRecord((*Nanite)->Id, EAssetKind::Nanite);
		SetSideFile(MeshNanite, MeshId, RecordKey((*Nanite)->Id, EAssetKind::Nanite, EMantleTextureRole::Color), (*Mesh)->Hash);
	}
	if (OtherEngine > 0 && !(bStreaming && bCompleted))
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS %d mesh(es)' Nanite data was baked for another engine build than this client's (%s): not downloaded, drawn without it"), OtherEngine, *Engine);
	}
}

FMantlePlaceAssets::FRecord& FMantlePlaceAssets::EnsureRecord(const FString& Id, const EAssetKind Kind, const EMantleTextureRole Role)
{
	const FString Key = RecordKey(Id, Kind, Role);
	if (FRecord* Existing = Records.Find(Key))
	{
		if (CreatingTier < Existing->Tier)
		{
			HastenRecord(*Existing, CreatingTier);
		}
		return *Existing;
	}
	FRecord& Record = Records.Add(Key);
	ResolveWaiting.Add(Key);
	Record.Id = Id;
	Record.Kind = Kind;
	Record.Role = Role;
	Record.Tier = CreatingTier;
	Record.AskedAt = FPlatformTime::Seconds();
	// Made after the root's own assets settled: for a cell, or for what a cell's asset names (a material's texture, a mesh's side files).
	Record.bStreamed = bStreaming && bCompleted;
	return Record;
}

void FMantlePlaceAssets::FailRecord(FRecord& Record, const FString& Error)
{
	if (Record.bSolidPass)
	{
		// The collision part could not be had: the picture stays as it is, and only the solid need is told.
		Record.bSolidPass = false;
		Record.bResolving = false;
		Record.bResolved = true;
		Record.bSolidFailed = true;
		Record.bWantSolid = false;
		Record.SolidBuild.Reset();
		UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL mesh %s: %s"), *Record.Id, *Error);
		return;
	}
	Record.bFailed = true;
	Record.bResolving = false;
	Record.Error = Error;
	if (Record.Kind == EAssetKind::Mesh)
	{
		// A mesh that cannot be built reads no Nanite file.
		if (const TPair<FString, FString>* Nanite = MeshNanite.Find(Record.Id))
		{
			DropNaniteFileIfUnused(Nanite->Key, FBuildKey());
		}
	}
	if (Record.Kind == EAssetKind::Lumen)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Lumen data %s not present: it %s"), *Record.Id, *Error);
		return;
	}
	if (Record.Kind == EAssetKind::Nanite)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Nanite data %s not present: it %s"), *Record.Id, *Error);
		return;
	}
	UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL %s %s: %s"), KindName(Record.Kind), *Record.Id, *Error);
}

// ---- Pump ---------------------------------------------------------------------------------------------

void FMantlePlaceAssets::DrainCompletions()
{
	TArray<FCompletion> Items;
	{
		FScopeLock Guard(&Completions->Lock);
		Items = MoveTemp(Completions->Items);
		Completions->Items.Reset();
	}
	for (FCompletion& Item : Items)
	{
		Item(*this);
	}
}

const TCHAR* FMantlePlaceAssets::PumpStepName(const EPumpStep Step)
{
	switch (Step)
	{
	case EPumpStep::Completions: return TEXT("completions");
	case EPumpStep::Queued: return TEXT("queued-parts");
	case EPumpStep::Drops: return TEXT("drops");
	case EPumpStep::SolidStarts: return TEXT("solid-starts");
	case EPumpStep::SolidAttaches: return TEXT("solid-attaches");
	case EPumpStep::TextureDetail: return TEXT("texture-detail");
	case EPumpStep::Resolves: return TEXT("resolves");
	case EPumpStep::FetchSort: return TEXT("fetch-sort");
	case EPumpStep::Fetches: return TEXT("fetches");
	case EPumpStep::Decodes: return TEXT("decodes");
	case EPumpStep::Materials: return TEXT("materials");
	case EPumpStep::Builds: return TEXT("builds");
	case EPumpStep::Complete: return TEXT("complete");
	default: return TEXT("-");
	}
}

void FMantlePlaceAssets::NotePumpItem(const EPumpStep Step, const double Seconds, const TCHAR* Kind, const FString& Name)
{
	FPumpStepTime& Time = PumpTimes.Steps[static_cast<int32>(Step)];
	++Time.Items;
	if (Seconds > Time.WorstSeconds)
	{
		Time.WorstSeconds = Seconds;
		if (Seconds >= 0.001)
		{
			Time.Worst = Kind ? FString::Printf(TEXT("%s %s"), Kind, *Name) : Name;
		}
	}
}

void FMantlePlaceAssets::LogSlowPump(const double Took, const int32 HeldBack)
{
	FString Line;
	double Named = 0.0;
	int32 Slowest = 0;
	for (int32 Index = 0; Index < static_cast<int32>(EPumpStep::Count); ++Index)
	{
		const FPumpStepTime& Time = PumpTimes.Steps[Index];
		Named += Time.Seconds;
		if (Time.Seconds > PumpTimes.Steps[Slowest].Seconds)
		{
			Slowest = Index;
		}
		if (Time.Seconds < 0.0005)
		{
			continue;
		}
		Line += FString::Printf(TEXT(" | %s %.1f ms n=%d"), PumpStepName(static_cast<EPumpStep>(Index)), Time.Seconds * 1000.0, Time.Items);
		if (static_cast<EPumpStep>(Index) == EPumpStep::FetchSort)
		{
			Line += FString::Printf(TEXT(" dropped=%d"), Time.Dropped);
		}
		if (!Time.Worst.IsEmpty())
		{
			Line += FString::Printf(TEXT(" worst %s %.1f ms"), *Time.Worst, Time.WorstSeconds * 1000.0);
		}
	}
	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_PLACE_ASSETS_PUMP frame %llu %.1f ms streaming=%d (slowest: %s %.1f ms; unnamed %.1f ms; inside the steps: %d nanite walks %.1f ms, %d built sweeps %.1f ms)%s held_back=%d"),
		static_cast<uint64>(GFrameCounter), Took * 1000.0, bStreaming && bCompleted ? 1 : 0, PumpStepName(static_cast<EPumpStep>(Slowest)), PumpTimes.Steps[Slowest].Seconds * 1000.0,
		FMath::Max(0.0, Took - Named) * 1000.0, PumpTimes.NaniteWalks, PumpTimes.NaniteWalkSeconds * 1000.0,
		PumpTimes.Sweeps, PumpTimes.SweepSeconds * 1000.0, *Line, HeldBack);
}

void FMantlePlaceAssets::Pump()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_Pump);
	LLM_SCOPE_BYTAG(Mantle_PlaceAssets);
	check(IsInGameThread());
	if (!bStarted || (bCompleted && bSoundsSettled && SoundWaiters.IsEmpty() && !bStreaming))
	{
		return;
	}
	const double PumpStart = FPlatformTime::Seconds();
	const bool bCountAsStreamPump = bStreaming && bCompleted;
	PumpTimes = FPumpTimes();
	// Each step's time; the steps that go item by item also name their slowest (NotePumpItem).
	double StepStart = PumpStart;
	const auto Lap = [this, &StepStart](const EPumpStep Step)
	{
		const double Now = FPlatformTime::Seconds();
		PumpTimes.Steps[static_cast<int32>(Step)].Seconds += Now - StepStart;
		StepStart = Now;
	};
	DrainCompletions();
	Lap(EPumpStep::Completions);
	if (PendingVehicleLooks.Num() > 0)
	{
		const TArray<FPendingVehicleLooks> Pending = MoveTemp(PendingVehicleLooks);
		PendingVehicleLooks.Reset();
		for (const FPendingVehicleLooks& Looks : Pending)
		{
			const double ItemStart = FPlatformTime::Seconds();
			QueueMaterialsOf(Looks.VehicleId, Looks.MaterialIds);
			QueueLiveriesOf(Looks.VehicleId, Looks.LiveryIds);
			QueueMeshesOf(Looks.VehicleId, Looks.MeshIds);
			QueueSoundsOf(Looks.VehicleId, Looks.SoundIds);
			NotePumpItem(EPumpStep::Queued, FPlatformTime::Seconds() - ItemStart, TEXT("vehicle"), Looks.VehicleId);
		}
	}
	while (PendingMaterialTextures.Num() > 0)
	{
		TArray<TPair<FString, TMap<FString, FString>>> Pending = MoveTemp(PendingMaterialTextures);
		PendingMaterialTextures.Reset();
		for (const TPair<FString, TMap<FString, FString>>& Material : Pending)
		{
			const double ItemStart = FPlatformTime::Seconds();
			QueueTexturesOf(Material.Key, Material.Value);
			NotePumpItem(EPumpStep::Queued, FPlatformTime::Seconds() - ItemStart, TEXT("material"), Material.Key);
		}
	}
	// Before any part starts below: squares told since the last pump are marked first.
	WalkNear();
	Lap(EPumpStep::Queued);
	// Times its own three parts (drops, rebuild starts, rebuild finishes).
	ProcessStreamedRecords();
	StepStart = FPlatformTime::Seconds();
	UpdateTextureDetail();
	Lap(EPumpStep::TextureDetail);
	FlushResolves();
	Lap(EPumpStep::Resolves);
	// Times the queue's sort apart from the requests.
	StartFetches();
	StepStart = FPlatformTime::Seconds();
	StartDecodes();
	Lap(EPumpStep::Decodes);
	PromoteMaterials();
	Lap(EPumpStep::Materials);
	RunBuilds();
	Lap(EPumpStep::Builds);
	CheckComplete();
	SettleSounds();
	NotifySoundWaiters();
	LogProgress();
	Lap(EPumpStep::Complete);
	const double Took = StepStart - PumpStart;
	if (bCountAsStreamPump && bStreaming && bCompleted)
	{
		++StreamPumps;
		StreamPumpSeconds += Took;
		StreamWorstPumpSeconds = FMath::Max(StreamWorstPumpSeconds, Took);
	}
	for (int32 Index = 0; Index < static_cast<int32>(EPumpStep::Count); ++Index)
	{
		if (PumpTimes.Steps[Index].Seconds > SlowestStepSeconds)
		{
			SlowestStepSeconds = PumpTimes.Steps[Index].Seconds;
			SlowestStepName = PumpStepName(static_cast<EPumpStep>(Index));
		}
	}
	{
		const auto Items = [this](const EPumpStep Step) { return PumpTimes.Steps[static_cast<int32>(Step)].Items; };
		FMantleFrameWork& Frame = FMantleFrameWork::Current();
		Frame.PumpSeconds += Took;
		Frame.ModelBuilds += Items(EPumpStep::Builds);
		Frame.RecordDrops += Items(EPumpStep::Drops);
		Frame.SolidStarts += Items(EPumpStep::SolidStarts);
		Frame.SolidAttaches += Items(EPumpStep::SolidAttaches);
		Frame.Fetches += Items(EPumpStep::Fetches);
		Frame.Decodes += Items(EPumpStep::Decodes);
		Frame.Answers += Items(EPumpStep::Completions);
		Frame.TextureDetailSeconds += PumpTimes.Steps[static_cast<int32>(EPumpStep::TextureDetail)].Seconds;
	}
	int32 HeldBack = 0;
	if (Took > SlowPumpSeconds && FMantleFrameWork::TakeLoadingLine(Took, HeldBack))
	{
		LogSlowPump(Took, HeldBack);
	}
}

bool FMantlePlaceAssets::WaitUntilComplete(const float TimeoutSeconds)
{
	// The whole wait blocks the calling thread: the downloads, the decodes and every build.
	TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_WaitUntilComplete);
	const TSharedRef<FMantlePlaceAssets> KeepAlive = AsShared();
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	while (!bCompleted || !bSoundsSettled)
	{
		if (FPlatformTime::Seconds() > Deadline)
		{
			return false;
		}
		Store->Pump();
		Pump();
		if (Settings.bAsyncCollisionCook)
		{
			// The async collision cook finishes through a game-thread task.
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
		FPlatformProcess::Sleep(0.001f);
	}
	return true;
}

void FMantlePlaceAssets::CheckComplete()
{
	if (bCompleted || !bStarted || ResolvesInFlight > 0 || PendingMaterialTextures.Num() > 0 || PendingVehicleLooks.Num() > 0)
	{
		return;
	}
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		// Sounds never hold the place up: SettleSounds completes them.
		if (Record.bFailed || Record.Kind == EAssetKind::Sound)
		{
			continue;
		}
		const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
		if (!Build || !Build->IsTerminal())
		{
			return;
		}
	}

	// Every record settled: the result, one error per asset that failed.
	TSet<FString> Counted;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		// A Lumen side file that did not arrive is "not present" (#149): its mesh is built without it.
		if (Record.Kind == EAssetKind::Sound || Record.Kind == EAssetKind::Lumen || Record.Kind == EAssetKind::Nanite)
		{
			continue;
		}
		const FString Path = FString::Printf(TEXT("uploaded %s %s"), KindName(Record.Kind), *Record.Id);
		const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
		if (Record.bFailed)
		{
			Result.Errors.Add(FMantleParseError{ Path, Record.Error });
			continue;
		}
		if (!Build || Build->State != EBuildState::Ready)
		{
			Result.Errors.Add(FMantleParseError{ Path, Build ? Build->Error : FString(TEXT("was never built")) });
			continue;
		}
		if (Counted.Contains(Pair.Key))
		{
			continue;
		}
		Counted.Add(Pair.Key);
		switch (Record.Kind)
		{
		case EAssetKind::Mesh: ++Result.Meshes; break;
		case EAssetKind::Material: ++Result.Materials; break;
		case EAssetKind::Texture: ++Result.Textures; break;
		case EAssetKind::Vehicle: ++Result.Vehicles; break;
		case EAssetKind::Weapon: break;
		case EAssetKind::Wheel: break;
		case EAssetKind::Sound: break;
		case EAssetKind::SkeletalMesh: ++Result.SkeletalMeshes; break;
		case EAssetKind::AnimClip: ++Result.Clips; break;
		case EAssetKind::Heightfield: ++Result.Heightfields; break;
		case EAssetKind::TerrainWeights: break; // the weightmap's second use, not an asset of its own
		case EAssetKind::Lumen: break;
		case EAssetKind::Nanite: break;
		case EAssetKind::VoxelWorld: break;
		case EAssetKind::VoxelTile: break;
		}
	}
	Result.Errors.Append(CollisionErrors);
	for (const TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		if (Pair.Key.Kind != EAssetKind::Sound)
		{
			Result.Bytes += Pair.Value.Ref.Bytes;
		}
	}
	Result.DownloadedBytes = DownloadedBytes;
	Result.Seconds = FPlatformTime::Seconds() - StartSeconds;
	Result.bSuccess = Result.Errors.Num() == 0;
	// Nothing reads a Nanite file once the set is complete (later meshes get none): whatever is still held goes now.
	for (TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		if (Pair.Key.Kind == EAssetKind::Nanite && Pair.Value.State == EBuildState::Ready)
		{
			ReleaseNaniteFile(Pair.Value);
		}
	}
	if (NaniteHeldPeakBytes > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Nanite files: at most %.1f MB (heads and tables, no streamed page) were held at once"), MantlePlaceAssetsPrivate::Megabytes(NaniteHeldPeakBytes));
	}
	if (NaniteCachedFetches > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Nanite files: %d already stored, %.1f MB, asked for by path: %.0f ms in all, %.0f ms the slowest (the store hashes each whole file the first time in a run)"),
			NaniteCachedFetches, MantlePlaceAssetsPrivate::Megabytes(NaniteCachedFetchBytes), NaniteCachedFetchMs, NaniteCachedFetchWorstMs);
	}
	bCompleted = true;
	// Sounds that are already in (cached, or none at all) are reported with everything else.
	SettleSounds();

	if (Result.bSuccess)
	{
		UE_LOG(LogMantle, Log,
			TEXT("MANTLE_PLACE_ASSETS READY %d meshes, %d materials, %d textures; %.1f MB (%.1f MB downloaded) in %.2f s"),
			Result.Meshes, Result.Materials, Result.Textures, MantlePlaceAssetsPrivate::Megabytes(Result.Bytes),
			MantlePlaceAssetsPrivate::Megabytes(Result.DownloadedBytes), Result.Seconds);
	}
	else
	{
		UE_LOG(LogMantle, Error,
			TEXT("MANTLE_PLACE_ASSETS READY with %d failed: %d meshes, %d materials, %d textures built; %.1f MB (%.1f MB downloaded) in %.2f s\n%s"),
			Result.Errors.Num(), Result.Meshes, Result.Materials, Result.Textures, MantlePlaceAssetsPrivate::Megabytes(Result.Bytes),
			MantlePlaceAssetsPrivate::Megabytes(Result.DownloadedBytes), Result.Seconds, *Result.ErrorSummary());
	}
	// The game-thread share of that time: the builds are sliced, so this is the sum, and the
	// longest single build is the worst stall the set added to one frame.
	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_PLACE_ASSETS TIMING total_ms=%.2f builds=%d build_ms=%.2f longest_build_ms=%.2f longest_build=%s"),
		Result.Seconds * 1000.0, GameThreadBuilds, GameThreadBuildSeconds * 1000.0, LongestBuildSeconds * 1000.0,
		LongestBuildId.IsEmpty() ? TEXT("-") : *LongestBuildId);
	// Released as it runs: a caller's callback may hold a whole place, which must not live as long as this set does.
	const FMantlePlaceAssetsDone Done = MoveTemp(OnDone);
	OnDone.Unbind();
	Done.ExecuteIfBound(Result);
}

FMantlePlaceAssetProgress FMantlePlaceAssets::GetProgress() const
{
	FMantlePlaceAssetProgress Progress;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		if (Record.Kind == EAssetKind::Sound)
		{
			continue;
		}
		++Progress.TotalCount;
		const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
		if (Record.bFailed || (Build && Build->State == EBuildState::Failed))
		{
			++Progress.FailedCount;
		}
		else if (Build && Build->State == EBuildState::Ready)
		{
			++Progress.ReadyCount;
		}
	}
	for (const TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		const FBuild& Build = Pair.Value;
		if (Pair.Key.Kind == EAssetKind::Sound)
		{
			continue;
		}
		Progress.TotalBytes += Build.Ref.Bytes;
		if (Build.State == EBuildState::Fetching)
		{
			Progress.DoneBytes += Store->GetInFlightBytes(Build.Key.Hash);
		}
		else if (Build.State != EBuildState::Queued)
		{
			Progress.DoneBytes += Build.Ref.Bytes;
		}
	}
	return Progress;
}

void FMantlePlaceAssets::LogProgress()
{
	if (bCompleted || Settings.ProgressLogSeconds <= 0.0)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now < NextProgressLogAt)
	{
		return;
	}
	NextProgressLogAt = Now + Settings.ProgressLogSeconds;
	const FMantlePlaceAssetProgress Progress = GetProgress();
	int32 ActiveDownloads = 0;
	int32 QueuedDownloads = 0;
	Store->GetDownloadCounts(ActiveDownloads, QueuedDownloads);
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS progress %d of %d assets ready (%d failed), %.1f of %.1f MB; downloads active %d, queued %d; waiting for the game thread %.1f of %.1f MB, %d not started, %d started over it"),
		Progress.ReadyCount, Progress.TotalCount, Progress.FailedCount,
		MantlePlaceAssetsPrivate::Megabytes(Progress.DoneBytes), MantlePlaceAssetsPrivate::Megabytes(Progress.TotalBytes), ActiveDownloads, QueuedDownloads,
		MantlePlaceAssetsPrivate::Megabytes(PendingBuildBytes), MantlePlaceAssetsPrivate::Megabytes(Settings.MaxPendingBuildBytes), FetchQueue.Num(), FetchesOverBudget);
}

// ---- Sounds -------------------------------------------------------------------------------------------

bool FMantlePlaceAssets::AllSoundsSettled() const
{
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		if (Record.Kind != EAssetKind::Sound || Record.bFailed)
		{
			continue;
		}
		const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
		if (!Build || !Build->IsTerminal())
		{
			return false;
		}
	}
	return true;
}

void FMantlePlaceAssets::SettleSounds()
{
	// After OnDone's result exists, so the sounds' part is added to it exactly once.
	if (bSoundsSettled || !bCompleted || ResolvesInFlight > 0 || !AllSoundsSettled())
	{
		return;
	}
	bSoundsSettled = true;

	int32 SoundRecords = 0;
	int32 Failed = 0;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		if (Record.Kind != EAssetKind::Sound)
		{
			continue;
		}
		++SoundRecords;
		const FString Path = FString::Printf(TEXT("uploaded sound %s"), *Record.Id);
		const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
		if (Record.bFailed)
		{
			Result.Errors.Add(FMantleParseError{ Path, Record.Error });
			++Failed;
		}
		else if (!Build || Build->State != EBuildState::Ready)
		{
			Result.Errors.Add(FMantleParseError{ Path, Build ? Build->Error : FString(TEXT("was never built")) });
			++Failed;
		}
		else
		{
			++Result.Sounds;
		}
	}
	int64 SoundBytes = 0;
	for (const TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		if (Pair.Key.Kind == EAssetKind::Sound)
		{
			SoundBytes += Pair.Value.Ref.Bytes;
		}
	}
	Result.Bytes += SoundBytes;
	Result.DownloadedBytes = DownloadedBytes;
	Result.bSuccess = Result.Errors.Num() == 0;
	if (SoundRecords > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS SOUNDS %d of %d uploaded sounds ready (%d failed), %.1f MB, %.2f s after the place started loading"),
			Result.Sounds, SoundRecords, Failed, MantlePlaceAssetsPrivate::Megabytes(SoundBytes), FPlatformTime::Seconds() - StartSeconds);
	}
}

void FMantlePlaceAssets::NotifySoundWaiters()
{
	if (SoundWaiters.IsEmpty())
	{
		return;
	}
	// Taken out before any is called: a callback may ask this set for another sound.
	TArray<TPair<FString, TArray<FSoundSettled>>> Settled;
	for (auto It = SoundWaiters.CreateIterator(); It; ++It)
	{
		bool bStillLoading = false;
		FString Ignored;
		FindSound(It.Key(), &Ignored, &bStillLoading);
		if (!bStillLoading)
		{
			Settled.Emplace(It.Key(), MoveTemp(It.Value()));
			It.RemoveCurrent();
		}
	}
	for (TPair<FString, TArray<FSoundSettled>>& Entry : Settled)
	{
		FString Error;
		const TSharedPtr<const FMantleSoundData> Sound = FindSound(Entry.Key, &Error);
		for (FSoundSettled& Callback : Entry.Value)
		{
			Callback(Sound, Error);
		}
	}
}
