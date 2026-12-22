// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"

#include "Algo/StableSort.h"
#include "MantleMemoryTags.h"
#include "Misc/FileHelper.h"

#include "Async/TaskGraphInterfaces.h"
#include "MantleAnimClip.h"
#include "MantleAssetLibrary.h"
#include "MantlePlaceAssetsCoverage.h"
#include "MantleRuntimeSkeletalMeshBuilder.h"
#include "MantleSkinnedMeshReader.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "MantleConnection.h"
#include "MantleEngineTag.h"
#include "MantleMeshLumenData.h"
#include "MantleBuildRecord.h"
#include "MantleNaniteSideFile.h"
#include "MantlePlaceStorage.h"
#include "MantleRuntime.h"
#include "MantleRuntimeStaticMeshBuilder.h"
#include "MantleTerrainSurface.h"
#include "MantleTrace.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/ConfigCacheIni.h"
#include "PhysicsEngine/BodySetup.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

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

	/** The batch routes are missing on this backend: remembered for the process, so the probe is paid once. */
	std::atomic<bool> GClientResolveRouteMissing{false};
	std::atomic<bool> GServerResolveRouteMissing{false};

	/** GET /assets/:id requests in flight at once when the batch route is missing. */
	constexpr int32 MaxConcurrentAssetGets = 8;

	/** Convex hulls of Body whose physics shape was cooked. */
	int32 CookedConvexHulls(const UBodySetup* Body)
	{
		int32 Cooked = 0;
		for (const FKConvexElem& Hull : Body->AggGeom.ConvexElems)
		{
			Cooked += Hull.GetChaosConvexMesh().IsValid() ? 1 : 0;
		}
		return Cooked;
	}

	/** Whether Body blocks anything: cooked triangles, or simple shapes that need no cooking or were cooked. */
	bool HasCookedCollision(const UBodySetup* Body)
	{
		return Body && (Body->TriMeshGeometries.Num() > 0 || Body->AggGeom.BoxElems.Num() > 0 || Body->AggGeom.SphereElems.Num() > 0
			|| Body->AggGeom.SphylElems.Num() > 0 || CookedConvexHulls(Body) > 0);
	}

	/** What Body's collision is, for the log: complex-as-simple triangles, or the simple shapes and the trace flag. */
	FString DescribeCookedCollision(const UBodySetup* Body)
	{
		if (!Body)
		{
			return TEXT("no body setup");
		}
		if (Body->CollisionTraceFlag == CTF_UseComplexAsSimple)
		{
			return FString::Printf(TEXT("%d triangle meshes"), Body->TriMeshGeometries.Num());
		}
		return FString::Printf(TEXT("simple: %d boxes, %d spheres, %d capsules, %d of %d convex hulls; complex queries on %s (%d triangle meshes)"),
			Body->AggGeom.BoxElems.Num(), Body->AggGeom.SphereElems.Num(), Body->AggGeom.SphylElems.Num(), CookedConvexHulls(Body),
			Body->AggGeom.ConvexElems.Num(), Body->CollisionTraceFlag == CTF_UseSimpleAsComplex ? TEXT("the simple shapes") : TEXT("the triangles"),
			Body->TriMeshGeometries.Num());
	}

	/** The time a pump spends dropping the records holders have let go (ProcessStreamedRecords), seconds: 2 ms, the same share of a frame as the cell streamer's own work budget. */
	constexpr double DropSliceSeconds = 0.002;

	/** #189: a texture build's key variant is its role, with this bit when the build is the client's cut of a full file (no low companion on the server). */
	constexpr int32 TextureCutVariant = 0x10;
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

	EMantlePlaceTextureSlot SlotForRole(const EMantleTextureRole Role)
	{
		switch (Role)
		{
		case EMantleTextureRole::Normal: return EMantlePlaceTextureSlot::Normal;
		case EMantleTextureRole::Data: return EMantlePlaceTextureSlot::Orm;
		case EMantleTextureRole::Color:
		default: return EMantlePlaceTextureSlot::BaseColor;
		}
	}

	/** A cook_info textures key: a base slot's name, or a layer blend's (layerBaseColor, layerNormal, layerOrm). */
	bool SlotFromName(const FString& Name, EMantlePlaceTextureSlot& Out)
	{
		for (int32 Slot = 0; Slot < MantlePlaceMaterialTextureCount; ++Slot)
		{
			if (Name.Equals(FMantlePlaceMaterials::SlotName(static_cast<EMantlePlaceTextureSlot>(Slot)), ESearchCase::CaseSensitive))
			{
				Out = static_cast<EMantlePlaceTextureSlot>(Slot);
				return true;
			}
		}
		return false;
	}

	double Megabytes(const int64 Bytes)
	{
		return static_cast<double>(Bytes) / (1024.0 * 1024.0);
	}

	/** What a decoded skinned mesh holds in memory until the game thread builds it. */
	int64 SkinnedMeshBytes(const FMantleSkinnedMesh& Mesh)
	{
		SIZE_T Bytes = Mesh.Bones.GetAllocatedSize() + Mesh.ReferencePose.GetAllocatedSize();
		for (const FMantleSkinnedMeshLOD& LOD : Mesh.LODs)
		{
			Bytes += LOD.Positions.GetAllocatedSize() + LOD.Normals.GetAllocatedSize() + LOD.Tangents.GetAllocatedSize()
				+ LOD.UVs.GetAllocatedSize() + LOD.Indices.GetAllocatedSize() + LOD.InfluenceBones.GetAllocatedSize()
				+ LOD.InfluenceWeights.GetAllocatedSize() + LOD.HairCards.GetAllocatedSize();
		}
		return static_cast<int64>(Bytes);
	}

	/**
	 * Every uploaded mesh and material id the place's own set covers (Prepare): what its entities use, and
	 * what its vehicles' documents name (below), so a manifest-only set never takes one of them again.
	 */
	void AddLiveWeaponDependencies(const FString& WeaponId, TSet<FString>& Used)
	{
		FString Unread;
		if (const UMantleBuiltWeapon* Weapon = FMantlePlaceAssets::FindLiveWeapon(WeaponId, Unread))
		{
			for (const FString& Named : Weapon->Asset.NamedIds())
			{
				Used.Add(Named);
			}
		}
	}

	/** The mesh and materials a stored wheel's document names, once a live set has read it (as for a weapon's). */
	void AddLiveWheelDependencies(const FString& WheelId, TSet<FString>& Used)
	{
		FString Unread;
		if (const UMantleBuiltWheel* Wheel = FMantlePlaceAssets::FindLiveWheel(WheelId, Unread))
		{
			for (const FString& MaterialId : Wheel->Desc.MaterialIds)
			{
				Used.Add(MaterialId);
			}
			Used.Add(Wheel->Desc.MeshId);
		}
	}

	TSet<FString> UploadedIdsPlaceSetTakes(
		const FMantlePlace& Place,
		const TFunctionRef<void(const FString&, TSet<FString>&)> AddWeaponDependencies)
	{
		TSet<FString> Used;
		TArray<FString> VehicleIds;
		TArray<FString> WeaponIds;
		for (const FMantleEntity* EntityPtr : MantlePlaceAndPrefabEntities(Place))
		{
			const FMantleEntity& Entity = *EntityPtr;
			// A WeaponSpawn's weapon: Prepare takes every weapon, spawned or listed, with what its document names.
			if (const FMantleWeaponSpawnProps* WeaponSpawn = Entity.Props.TryGet<FMantleWeaponSpawnProps>())
			{
				if (FMantlePlaceAssets::IsUploadedId(WeaponSpawn->Weapon))
				{
					Used.Add(WeaponSpawn->Weapon);
					WeaponIds.AddUnique(WeaponSpawn->Weapon);
				}
				continue;
			}
			// A VehicleSpawn's vehicle: Prepare takes every vehicle, placed or listed.
			if (const FMantleVehicleSpawnProps* Spawn = Entity.Props.TryGet<FMantleVehicleSpawnProps>())
			{
				if (FMantlePlaceAssets::IsUploadedId(Spawn->Vehicle))
				{
					Used.Add(Spawn->Vehicle);
					VehicleIds.AddUnique(Spawn->Vehicle);
				}
				continue;
			}
			// A Scatter's meshes and materials: Prepare takes them where something draws, and a
			// dedicated server, which draws no scatter, must not take them as manifest-only either.
			if (const FMantleScatterParams* Scatter = Entity.Props.TryGet<FMantleScatterParams>())
			{
				for (const FMantleScatterMesh& Mesh : Scatter->Meshes)
				{
					if (FMantlePlaceAssets::IsUploadedId(Mesh.MeshId))
					{
						Used.Add(Mesh.MeshId);
					}
					for (const FString& Material : Mesh.Materials)
					{
						if (FMantlePlaceAssets::IsUploadedId(Material))
						{
							Used.Add(Material);
						}
					}
				}
				continue;
			}
			// A Terrain's grass: the meshes and materials Prepare takes where something draws.
			if (const FMantleTerrainProps* Terrain = Entity.Props.TryGet<FMantleTerrainProps>())
			{
				for (const FMantleTerrainGrass& Grass : Terrain->Grass)
				{
					if (FMantlePlaceAssets::IsUploadedId(Grass.Mesh))
					{
						Used.Add(Grass.Mesh);
					}
					for (const FString& Material : Grass.Materials)
					{
						if (FMantlePlaceAssets::IsUploadedId(Material))
						{
							Used.Add(Material);
						}
					}
				}
				continue;
			}
			// A custom WaterBody's surface mesh: Prepare takes it on every machine, as a StaticMesh's.
			if (const FMantleWaterBodyProps* Water = Entity.Props.TryGet<FMantleWaterBodyProps>())
			{
				if (FMantlePlaceAssets::IsUploadedId(Water->MeshId))
				{
					Used.Add(Water->MeshId);
				}
				continue;
			}
			if (const FMantleStaticMeshProps* Props = MantleMeshPropsOf(Entity))
			{
				if (FMantlePlaceAssets::IsUploadedId(Props->Mesh))
				{
					Used.Add(Props->Mesh);
				}
				for (const FString& Material : Props->Materials)
				{
					if (FMantlePlaceAssets::IsUploadedId(Material))
					{
						Used.Add(Material);
					}
				}
			}
			// A SkeletalMesh's materials are prepared with it, and so is the clip it plays (so the
			// manifest-only set, which script API 1.18's Entity:PlayClip reads, never takes it again).
			else if (const FMantleSkeletalMeshProps* Skeletal = Entity.Props.TryGet<FMantleSkeletalMeshProps>())
			{
				if (FMantlePlaceAssets::IsUploadedId(Skeletal->Clip))
				{
					Used.Add(Skeletal->Clip);
				}
				for (const FString& Material : Skeletal->Materials)
				{
					if (FMantlePlaceAssets::IsUploadedId(Material))
					{
						Used.Add(Material);
					}
				}
			}
		}

		// A vehicle's part meshes and materials, which only its document names: the place's set takes them
		// with the vehicle where something draws, and a dedicated server, which draws none of them, must not take them as
		// manifest-only either. Known once a live set has built the vehicle, which the place's set has by the time a
		// manifest-only set starts (after the place is built). A vehicle that failed names nothing.
		for (const FMantleAssetRef& Asset : Place.Assets)
		{
			if (Asset.Kind == EMantleAssetKind::Vehicle && FMantlePlaceAssets::IsUploadedId(Asset.Id))
			{
				VehicleIds.AddUnique(Asset.Id);
			}
			if (Asset.Kind == EMantleAssetKind::Weapon && FMantlePlaceAssets::IsUploadedId(Asset.Id))
			{
				Used.Add(Asset.Id);
				WeaponIds.AddUnique(Asset.Id);
			}
		}
		// Stored vehicles and weapons, whether or not a spawn uses them: Prepare takes a vehicle for
		// Vehicles:Spawn and a weapon for Backpack:Grant. Add their ids before expanding document-named dependencies below.
		for (const FString& StoredId : FMantleStorage::StoredVehicleAssetIds(Place))
		{
			Used.Add(StoredId);
			VehicleIds.AddUnique(StoredId);
		}
		for (const FString& StoredId : FMantleStorage::StoredWeaponAssetIds(Place))
		{
			Used.Add(StoredId);
			WeaponIds.AddUnique(StoredId);
		}
		// Stored wheels, likewise: Prepare takes each with what its document names (the mesh and materials), where something draws.
		for (const FString& StoredId : FMantleStorage::StoredWheelAssetIds(Place))
		{
			Used.Add(StoredId);
			AddLiveWheelDependencies(StoredId, Used);
		}
		// What a weapon's document names, once a live set has read it (as for a vehicle's parts): its meshes and materials.
		for (const FString& WeaponId : WeaponIds)
		{
			AddWeaponDependencies(WeaponId, Used);
		}
		for (const FString& VehicleId : VehicleIds)
		{
			FString Unbuilt;
			if (const UMantleBuiltVehicle* Vehicle = FMantlePlaceAssets::FindLiveVehicle(VehicleId, Unbuilt))
			{
				for (const FString& Mesh : Vehicle->Desc.PartMeshIds())
				{
					Used.Add(Mesh);
				}
				for (const FString& Material : Vehicle->Desc.MaterialIds())
				{
					Used.Add(Material);
				}
			}
		}
		return Used;
	}

	/** The developer token may stand in for a server token only outside Shipping, and only from the environment. */
	bool MayUseDeveloperToken()
	{
#if UE_BUILD_SHIPPING
		return false;
#else
		return FMantleConnection::IsAuthTokenFromEnvironment() && !FMantleConnection::ResolveAuthToken().IsEmpty();
#endif
	}

	/**
	 * The API's resolver. The client asks POST /assets/resolve, falling back to GET /assets/:id per id
	 * (bounded) when this backend has no batch route yet. The dedicated server asks POST
	 * /server/assets/resolve with its session token; without that route or token it can only use a
	 * developer's MANTLE_AUTH_TOKEN (non-Shipping, local runs), never a player credential.
	 */
	class FMantleApiAssetResolver final : public IMantleAssetResolver
	{
	public:
		explicit FMantleApiAssetResolver(const bool bInServer)
			: bServer(bInServer)
		{
		}

		virtual void Resolve(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone) override
		{
			if (bServer)
			{
				ResolveOnServer(Ids, MoveTemp(OnDone));
				return;
			}
			if (GClientResolveRouteMissing.load())
			{
				ResolveEach(Ids, MoveTemp(OnDone));
				return;
			}
			const TArray<FString> Asked = Ids;
			FMantleApiClient::ResolveAssetsAsync(Ids, FMantleApiCallback::CreateLambda(
				[Asked, OnDone](const FMantleApiResult& Response)
				{
					if (FMantleApiClient::IsMissingRoute(Response))
					{
						GClientResolveRouteMissing.store(true);
						UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS this API has no POST /assets/resolve; resolving each asset with GET /assets/:id"));
						ResolveEach(Asked, OnDone);
						return;
					}
					OnDone(Interpret(Response));
				}));
		}

	private:
		void ResolveOnServer(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone)
		{
			const bool bHasServerToken = !FMantleConnection::ResolveServerToken().IsEmpty();
			if (!bHasServerToken || GServerResolveRouteMissing.load())
			{
				if (MayUseDeveloperToken())
				{
					ResolveEach(Ids, MoveTemp(OnDone));
					return;
				}
				FMantleAssetResolveResult Refusal;
				// Never asked, and asking again will not change it: not to be taken for a network failure (0), which is retried for longer.
				Refusal.StatusCode = bHasServerToken ? 404 : 401;
				Refusal.Error = bHasServerToken
					? TEXT("this Mantle API has no POST /server/assets/resolve, so a dedicated server cannot resolve uploaded assets")
					: TEXT("this dedicated server has no MANTLE_SERVER_TOKEN, so it cannot resolve uploaded assets");
				OnDone(Refusal);
				return;
			}
			const TArray<FString> Asked = Ids;
			FMantleApiClient::ResolveServerAssetsAsync(Ids, FMantleApiCallback::CreateLambda(
				[Asked, OnDone](const FMantleApiResult& Response)
				{
					if (FMantleApiClient::IsMissingRoute(Response))
					{
						GServerResolveRouteMissing.store(true);
						if (MayUseDeveloperToken())
						{
							UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS this API has no POST /server/assets/resolve; resolving with the developer MANTLE_AUTH_TOKEN (local runs only)"));
							ResolveEach(Asked, OnDone);
							return;
						}
						FMantleAssetResolveResult Refusal;
						Refusal.StatusCode = Response.StatusCode;
						Refusal.Error = TEXT("this Mantle API has no POST /server/assets/resolve, so a dedicated server cannot resolve uploaded assets");
						OnDone(Refusal);
						return;
					}
					OnDone(Interpret(Response));
				}));
		}

		static FMantleAssetResolveResult Interpret(const FMantleApiResult& Response)
		{
			FMantleAssetResolveResult Resolved;
			Resolved.StatusCode = Response.StatusCode;
			if (!Response.bSuccess)
			{
				Resolved.Error = Response.Message.IsEmpty() ? FString::Printf(TEXT("the API answered %d"), Response.StatusCode) : Response.Message;
				return Resolved;
			}
			if (!FMantleApiClient::ParseResolvedAssets(Response.Body, Resolved.Assets, Resolved.Missing))
			{
				Resolved.Error = TEXT("the API's answer could not be read");
				return Resolved;
			}
			Resolved.bSuccess = true;
			return Resolved;
		}

		struct FPerIdState
		{
			TArray<FString> Queue;
			int32 InFlight = 0;
			bool bDone = false;
			FMantleAssetResolveResult Resolved;
			TFunction<void(const FMantleAssetResolveResult&)> OnDone;
		};

		static void ResolveEach(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone)
		{
			const TSharedRef<FPerIdState> State = MakeShared<FPerIdState>();
			State->Queue = Ids;
			State->OnDone = MoveTemp(OnDone);
			if (State->Queue.IsEmpty())
			{
				State->Resolved.bSuccess = true;
				State->bDone = true;
				State->OnDone(State->Resolved);
				return;
			}
			StartNext(State);
		}

		static void StartNext(const TSharedRef<FPerIdState>& State)
		{
			while (!State->bDone && State->InFlight < MaxConcurrentAssetGets && State->Queue.Num() > 0)
			{
				const FString Id = State->Queue.Pop();
				++State->InFlight;
				FMantleApiClient::GetAssetAsync(Id, FMantleApiCallback::CreateLambda([State, Id](const FMantleApiResult& Response)
				{
					--State->InFlight;
					if (Response.bSuccess)
					{
						FMantleUploadedAsset Asset;
						if (FMantleApiClient::ParseUploadedAsset(Response.Body, Asset))
						{
							State->Resolved.Assets.Add(MoveTemp(Asset));
						}
						else
						{
							State->Resolved.Failed.Add(Id, TEXT("the API's answer could not be read"));
						}
					}
					else if (Response.StatusCode == 404)
					{
						State->Resolved.Missing.Add(Id);
					}
					else
					{
						State->Resolved.Failed.Add(Id, Response.Message.IsEmpty() ? FString::Printf(TEXT("the API answered %d"), Response.StatusCode) : Response.Message);
					}

					if (!State->bDone && State->Queue.IsEmpty() && State->InFlight == 0)
					{
						State->bDone = true;
						State->Resolved.bSuccess = true;
						State->OnDone(State->Resolved);
						return;
					}
					StartNext(State);
				}));
			}
		}

		const bool bServer;
	};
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
	// Entities, and the manifest's sounds: the manifest also lists things nothing in the world
	// builds (the official places' uploaded thumbnails), which must not turn a place with none into
	// an asynchronous load, but a sound it lists is one scripts may play (Sounds:Play) even
	// when no emitter uses it. A dedicated server never hears a sound, so an uploaded one
	// needs no preparing there.
	const bool bSoundsCount = !IsRunningDedicatedServer();
	if (bSoundsCount)
	{
		for (const FMantleAssetRef& Asset : Place.Assets)
		{
			if (Asset.Kind == EMantleAssetKind::Sound && IsUploadedId(Asset.Id))
			{
				return true;
			}
		}
		// Item 5: an image a UI document shows, which Start takes where anything draws.
		for (const FMantleUIDocument& Document : Place.UIDocuments)
		{
			if (Document.IsImage() && IsUploadedId(Document.Asset))
			{
				return true;
			}
		}
	}
	// A vehicle the manifest lists is prepared even when nothing parks it: a script may spawn it.
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		if (Asset.Kind == EMantleAssetKind::Vehicle && IsUploadedId(Asset.Id))
		{
			return true;
		}
	}
	// A weapon the manifest lists, likewise: a pickup somewhere may hand it out.
	for (const FMantleAssetRef& Asset : Place.Assets)
	{
		if (Asset.Kind == EMantleAssetKind::Weapon && IsUploadedId(Asset.Id))
		{
			return true;
		}
	}
	// So is a stored vehicle: a script spawns it by item id.
	if (FMantleStorage::StoredVehicleAssetIds(Place).Num() > 0)
	{
		return true;
	}
	// So is a stored weapon: Backpack:Grant needs its definition built before a script asks for it.
	if (FMantleStorage::StoredWeaponAssetIds(Place).Num() > 0)
	{
		return true;
	}
	// So is a stored wheel: a script asks for the built wheel by its asset id.
	if (FMantleStorage::StoredWheelAssetIds(Place).Num() > 0)
	{
		return true;
	}
	for (const FMantleEntity* EntityPtr : MantlePlaceAndPrefabEntities(Place))
	{
		const FMantleEntity& Entity = *EntityPtr;
		if (const FMantleWeaponSpawnProps* WeaponSpawn = Entity.Props.TryGet<FMantleWeaponSpawnProps>())
		{
			if (IsUploadedId(WeaponSpawn->Weapon))
			{
				return true;
			}
			continue;
		}
		if (const FMantleVehicleSpawnProps* Spawn = Entity.Props.TryGet<FMantleVehicleSpawnProps>())
		{
			if (IsUploadedId(Spawn->Vehicle))
			{
				return true;
			}
			continue;
		}
		if (const FMantleSoundEmitterProps* Emitter = Entity.Props.TryGet<FMantleSoundEmitterProps>())
		{
			if (bSoundsCount && IsUploadedSoundId(Emitter->Sound))
			{
				return true;
			}
			continue;
		}
		// A SkeletalMesh's mesh, materials and clip: drawn only, so a dedicated server needs none.
		if (const FMantleSkeletalMeshProps* Skeletal = Entity.Props.TryGet<FMantleSkeletalMeshProps>())
		{
			if (bSoundsCount && (IsUploadedId(Skeletal->Mesh) || IsUploadedId(Skeletal->Clip)
				|| Skeletal->Materials.ContainsByPredicate([](const FString& Material) { return IsUploadedId(Material); })))
			{
				return true;
			}
			continue;
		}
		// A Scatter's meshes and materials: drawn only, so a dedicated server needs none.
		if (const FMantleScatterParams* Scatter = Entity.Props.TryGet<FMantleScatterParams>())
		{
			if (bSoundsCount && Scatter->Meshes.ContainsByPredicate([](const FMantleScatterMesh& Mesh)
				{
					return IsUploadedId(Mesh.MeshId)
						|| Mesh.Materials.ContainsByPredicate([](const FString& Material) { return IsUploadedId(Material); });
				}))
			{
				return true;
			}
			continue;
		}
		// A Terrain's heightfield is always uploaded, and the server needs it for collision.
		if (const FMantleTerrainProps* Terrain = Entity.Props.TryGet<FMantleTerrainProps>())
		{
			if (IsUploadedId(Terrain->Heightfield))
			{
				return true;
			}
			continue;
		}
		// A VoxelWorld's starting blocks: the server needs them for collision and the edits it checks. Its tiles are drawn only.
		if (const FMantleVoxelWorldProps* Voxel = Entity.Props.TryGet<FMantleVoxelWorldProps>())
		{
			if (IsUploadedId(Voxel->World) || (bSoundsCount && Voxel->TileTextures().ContainsByPredicate([](const FString& Id) { return IsUploadedId(Id); })))
			{
				return true;
			}
			continue;
		}
		// A custom WaterBody's surface mesh: the server needs it for the water's collision.
		if (const FMantleWaterBodyProps* Water = Entity.Props.TryGet<FMantleWaterBodyProps>())
		{
			if (IsUploadedId(Water->MeshId))
			{
				return true;
			}
			continue;
		}
		// A StaticMesh's, or an InstancedMesh's, mesh and materials.
		if (const FMantleStaticMeshProps* Props = MantleMeshPropsOf(Entity))
		{
			if (IsUploadedId(Props->Mesh))
			{
				return true;
			}
			for (const FString& Material : Props->Materials)
			{
				if (IsUploadedId(Material))
				{
					return true;
				}
			}
		}
		// A Decal's textures.
		if (const FMantleDecalProps* Decal = Entity.Props.TryGet<FMantleDecalProps>())
		{
			if (IsUploadedId(Decal->BaseColor) || IsUploadedId(Decal->Normal))
			{
				return true;
			}
		}
		// A sprites Effect's texture.
		if (const FMantleEffectProps* Effect = Entity.Props.TryGet<FMantleEffectProps>())
		{
			if (IsUploadedId(Effect->TextureId))
			{
				return true;
			}
		}
	}
	return false;
}

FMantlePlaceAssetSettings FMantlePlaceAssetSettings::ForThisProcess()
{
	FMantlePlaceAssetSettings Settings;
	Settings.bRenderAssets = !IsRunningDedicatedServer();
	// Nanite files are for a process that draws and whose graphics run Nanite; any other never downloads one.
	Settings.bLoadNanite = Settings.bRenderAssets && FMantleNaniteSideFile::CanRunNanite();
	if (GConfig)
	{
		const TCHAR* Section = TEXT("Mantle.PlaceAssets");
		int32 Int = 0;
		double Double = 0.0;
		bool Bool = false;
		if (GConfig->GetInt(Section, TEXT("MaxConcurrentResolves"), Int, GGameIni) && Int > 0) { Settings.MaxConcurrentResolves = Int; }
		if (GConfig->GetInt(Section, TEXT("MaxOutstandingFetches"), Int, GGameIni) && Int > 0) { Settings.MaxOutstandingFetches = Int; }
		if (GConfig->GetInt(Section, TEXT("MaxConcurrentDecodes"), Int, GGameIni) && Int > 0) { Settings.MaxConcurrentDecodes = Int; }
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
	const TSet<FString> Used = MantlePlaceAssetsPrivate::UploadedIdsPlaceSetTakes(Place, MantlePlaceAssetsPrivate::AddLiveWeaponDependencies);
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

TSharedRef<IMantleAssetResolver> FMantlePlaceAssets::CreateApiResolver(const bool bServer)
{
	return MakeShared<MantlePlaceAssetsPrivate::FMantleApiAssetResolver>(bServer);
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

bool FMantlePlaceAssets::CollidesAfterCook(const UBodySetup* Body)
{
	return MantlePlaceAssetsPrivate::HasCookedCollision(Body);
}

UStaticMesh* FMantlePlaceAssets::FindLiveMesh(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Mesh))
		{
			return GLiveSets[Index]->FindMesh(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded mesh no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

UMaterialInterface* FMantlePlaceAssets::FindLiveMaterial(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Material))
		{
			return GLiveSets[Index]->FindMaterial(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded material no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

USkeletalMesh* FMantlePlaceAssets::FindLiveSkeletalMesh(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::SkeletalMesh))
		{
			return GLiveSets[Index]->FindSkeletalMesh(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded skeletal mesh no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

TSharedPtr<const FMantleAnimClip> FMantlePlaceAssets::FindLiveClip(const FString& Id, FString& OutError, bool* bOutStillLoading)
{
	using namespace MantlePlaceAssetsPrivate;
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::AnimClip))
		{
			return GLiveSets[Index]->FindClip(Id, &OutError, bOutStillLoading);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded animation clip no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

bool FMantlePlaceAssets::IsLiveClip(const FString& Id)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::AnimClip))
		{
			return true;
		}
	}
	return false;
}

UMantleBuiltVehicle* FMantlePlaceAssets::FindLiveVehicle(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Vehicle))
		{
			return GLiveSets[Index]->FindVehicle(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded vehicle no loaded place prepared (the place must list it or park it)"), *Id);
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveVehicleState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Vehicle, OutError);
}

UMantleBuiltWeapon* FMantlePlaceAssets::FindLiveWeapon(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Weapon))
		{
			return GLiveSets[Index]->FindWeapon(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded weapon no loaded place prepared (the place must list it or spawn it)"), *Id);
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveWeaponState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Weapon, OutError);
}

UMantleBuiltWheel* FMantlePlaceAssets::FindLiveWheel(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Wheel))
		{
			return GLiveSets[Index]->FindWheel(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded wheel no loaded place prepared (the place must store it)"), *Id);
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveWheelState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Wheel, OutError);
}

TSharedPtr<const FMantleSoundData> FMantlePlaceAssets::FindLiveSound(const FString& Id, FString& OutError, bool* bOutStillLoading)
{
	using namespace MantlePlaceAssetsPrivate;
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Sound))
		{
			return GLiveSets[Index]->FindSound(Id, &OutError, bOutStillLoading);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded sound no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

bool FMantlePlaceAssets::WhenLiveSoundSettles(const FString& Id, TFunction<void(TSharedPtr<const FMantleSoundData> Sound, const FString& Error)> OnSettled)
{
	using namespace MantlePlaceAssetsPrivate;
	check(IsInGameThread());
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		FMantlePlaceAssets* Set = GLiveSets[Index];
		if (!Set->FindRecord(Id, EAssetKind::Sound))
		{
			continue;
		}
		FString Error;
		bool bStillLoading = false;
		TSharedPtr<const FMantleSoundData> Sound = Set->FindSound(Id, &Error, &bStillLoading);
		if (bStillLoading)
		{
			Set->SoundWaiters.FindOrAdd(Id).Add(MoveTemp(OnSettled));
			return false;
		}
		OnSettled(MoveTemp(Sound), Error);
		return true;
	}
	FString Error;
	OnSettled(FindLiveSound(Id, Error), Error);
	return true;
}

UTexture* FMantlePlaceAssets::FindLiveTexture(const FString& Id, const EMantleTextureRole Role, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	const FString Key = RecordKey(Id, EAssetKind::Texture, Role);
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (const FRecord* Record = GLiveSets[Index]->Records.Find(Key))
		{
			return Cast<UTexture>(GLiveSets[Index]->ObjectOf(Record, Id, EAssetKind::Texture, &OutError));
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded texture no loaded place prepared as a %s texture (FMantlePlaceAssets::Prepare runs before the place is built)"),
		*Id, RoleName(Role));
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveTextureState(const FString& Id, const EMantleTextureRole Role, FString* OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	const FString Key = RecordKey(Id, EAssetKind::Texture, Role);
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (const FRecord* Record = GLiveSets[Index]->Records.Find(Key))
		{
			return GLiveSets[Index]->StateOf(*Record, OutError);
		}
	}
	if (OutError)
	{
		*OutError = FString::Printf(TEXT("uploaded texture '%s' was not downloaded for this place as a %s texture"), *Id, RoleName(Role));
	}
	return EMantleLiveAssetState::NotPrepared;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveMeshState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Mesh, OutError);
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveMaterialState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Material, OutError);
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveSkeletalMeshState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::SkeletalMesh, OutError);
}

EMantleLiveAssetState FMantlePlaceAssets::LiveStateOf(const FString& Id, const EAssetKind Kind, FString* OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (const FRecord* Record = GLiveSets[Index]->FindRecord(Id, Kind))
		{
			return GLiveSets[Index]->StateOf(*Record, OutError);
		}
	}
	// A place that streams its cells has the assets of the cells around the players only: one a script asks for that is in the place's manifest is fetched now.
	if (Kind == EAssetKind::Mesh || Kind == EAssetKind::Material)
	{
		if (const TSharedPtr<FMantlePlaceAssets> Streaming = GStreamingSet.Pin())
		{
			if (Streaming->OnDemandStateOf(Id, Kind) == EMantleLiveAssetState::Loading)
			{
				return EMantleLiveAssetState::Loading;
			}
		}
	}
	if (OutError)
	{
		*OutError = FString::Printf(TEXT("uploaded %s '%s' was not downloaded for this place"), KindName(Kind), *Id);
	}
	return EMantleLiveAssetState::NotPrepared;
}

EMantleLiveAssetState FMantlePlaceAssets::StateOf(const FRecord& Record, FString* OutError) const
{
	auto Failed = [OutError, &Record](const FString& Why)
	{
		if (OutError)
		{
			*OutError = FString::Printf(TEXT("uploaded %s '%s' %s"), KindName(Record.Kind), *Record.Id, *Why);
		}
		return EMantleLiveAssetState::Failed;
	};
	if (Record.bFailed)
	{
		return Failed(Record.Error);
	}
	const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
	if (!Build)
	{
		// Still resolving (or resolving again after an expired URL); a completed set has nothing left to try, except a streaming one, which takes records after it completes.
		return (bCompleted && !bStreaming) ? Failed(TEXT("was never built")) : EMantleLiveAssetState::Loading;
	}
	if (Build->State == EBuildState::Failed)
	{
		return Failed(Build->Error);
	}
	if (Build->State == EBuildState::Ready && Build->Object)
	{
		return EMantleLiveAssetState::Ready;
	}
	return EMantleLiveAssetState::Loading;
}

TSharedPtr<const FMantleHeightfield> FMantlePlaceAssets::FindLiveHeightfield(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Heightfield))
		{
			return GLiveSets[Index]->FindHeightfield(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded heightfield no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> FMantlePlaceAssets::FindLiveVoxelFile(const FString& Id, bool bTile, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	const EAssetKind Kind = bTile ? EAssetKind::VoxelTile : EAssetKind::VoxelWorld;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		const FMantlePlaceAssets& Set = *GLiveSets[Index];
		const FRecord* Record = Set.FindRecord(Id, Kind);
		if (!Record)
		{
			continue;
		}
		const FBuild* Build = Record->Build.IsSet() ? Set.Builds.Find(Record->Build.GetValue()) : nullptr;
		if (!Build || Build->State != EBuildState::Ready || !Build->VoxelFile.IsValid())
		{
			OutError = FString::Printf(TEXT("'%s' did not load: %s"), *Id, Build && !Build->Error.IsEmpty() ? *Build->Error : TEXT("it is not ready"));
			return nullptr;
		}
		return Build->VoxelFile;
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded %s no loaded place prepared"), *Id, bTile ? TEXT("block tile") : TEXT("VoxelWorldData"));
	return nullptr;
}

TSharedPtr<const FMantleTerrainWeights> FMantlePlaceAssets::FindLiveTerrainWeights(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::TerrainWeights))
		{
			return GLiveSets[Index]->FindTerrainWeights(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded weightmap no loaded place prepared for its surfaces (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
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
	for (const FMantleEntity* EntityPtr : MantlePlaceAndPrefabEntities(Place))
	{
		const FMantleEntity& Entity = *EntityPtr;
		// A SkeletalMesh's mesh, materials and clip: nothing is drawn on a dedicated server.
		if (const FMantleSkeletalMeshProps* Skeletal = Entity.Props.TryGet<FMantleSkeletalMeshProps>())
		{
			const TPair<const FString*, EAssetKind> Parts[] = {
				{ &Skeletal->Mesh, EAssetKind::SkeletalMesh },
				{ &Skeletal->Clip, EAssetKind::AnimClip },
			};
			for (const TPair<const FString*, EAssetKind>& Part : Parts)
			{
				if (!IsUploadedId(*Part.Key))
				{
					continue;
				}
				// A clip's length is wanted everywhere (script API 1.113, ClipEnded); a dedicated server reads only its header.
				if (Settings.bRenderAssets || Part.Value == EAssetKind::AnimClip)
				{
					EnsureRecord(*Part.Key, Part.Value);
				}
				else
				{
					SkippedSkeletal.Add(*Part.Key);
				}
			}
			for (const FString& Material : Skeletal->Materials)
			{
				if (!IsUploadedId(Material))
				{
					continue;
				}
				if (Settings.bRenderAssets)
				{
					EnsureRecord(Material, EAssetKind::Material);
				}
				else
				{
					SkippedMaterials.Add(Material);
					++SkippedSlots;
				}
			}
			continue;
		}

		// A VehicleSpawn's vehicle: built on every machine, a dedicated server for its physics.
		if (const FMantleVehicleSpawnProps* Spawn = Entity.Props.TryGet<FMantleVehicleSpawnProps>())
		{
			if (IsUploadedId(Spawn->Vehicle))
			{
				EnsureRecord(Spawn->Vehicle, EAssetKind::Vehicle);
			}
			continue;
		}

		// A WeaponSpawn's weapon: read on every machine, a dedicated server for the definition it grants.
		if (const FMantleWeaponSpawnProps* WeaponSpawn = Entity.Props.TryGet<FMantleWeaponSpawnProps>())
		{
			if (IsUploadedId(WeaponSpawn->Weapon))
			{
				EnsureRecord(WeaponSpawn->Weapon, EAssetKind::Weapon);
			}
			continue;
		}

		// A SoundEmitter's uploaded sound: nothing is heard on a dedicated server.
		if (const FMantleSoundEmitterProps* Emitter = Entity.Props.TryGet<FMantleSoundEmitterProps>())
		{
			if (IsUploadedSoundId(Emitter->Sound))
			{
				if (Settings.bRenderAssets)
				{
					EnsureRecord(Emitter->Sound, EAssetKind::Sound);
				}
				else
				{
					SkippedSounds.Add(Emitter->Sound);
				}
			}
			continue;
		}

		// A Decal's textures, each in the role the decal reads it with. Nothing renders on a
		// dedicated server, which keeps the decal entity and loads neither.
		if (const FMantleDecalProps* Decal = Entity.Props.TryGet<FMantleDecalProps>())
		{
			for (const EMantleTextureRole Role : { EMantleTextureRole::Color, EMantleTextureRole::Normal })
			{
				const FString& TextureId = Role == EMantleTextureRole::Normal ? Decal->Normal : Decal->BaseColor;
				if (!IsUploadedId(TextureId))
				{
					continue;
				}
				if (Settings.bRenderAssets)
				{
					EnsureRecord(TextureId, EAssetKind::Texture, Role);
				}
				else
				{
					SkippedTextures.Add(TextureId);
				}
			}
			continue;
		}

		// A sprites Effect's texture, read as a decal's base color is: nothing renders on a dedicated server.
		if (const FMantleEffectProps* Effect = Entity.Props.TryGet<FMantleEffectProps>())
		{
			if (IsUploadedId(Effect->TextureId))
			{
				if (Settings.bRenderAssets)
				{
					EnsureRecord(Effect->TextureId, EAssetKind::Texture, EMantleTextureRole::Color);
				}
				else
				{
					SkippedTextures.Add(Effect->TextureId);
				}
			}
			continue;
		}

		// A Scatter's meshes and materials: drawn only, so a dedicated server, which builds no
		// scatter, takes none of them. No collision is built for its meshes.
		if (const FMantleScatterParams* Scatter = Entity.Props.TryGet<FMantleScatterParams>())
		{
			if (!Settings.bRenderAssets)
			{
				for (const FMantleScatterMesh& Mesh : Scatter->Meshes)
				{
					for (const FString& Material : Mesh.Materials)
					{
						if (IsUploadedId(Material))
						{
							SkippedMaterials.Add(Material);
							++SkippedSlots;
						}
					}
				}
				continue;
			}
			for (const FMantleScatterMesh& Mesh : Scatter->Meshes)
			{
				if (IsUploadedId(Mesh.MeshId))
				{
					EnsureRecord(Mesh.MeshId, EAssetKind::Mesh);
				}
				for (const FString& Material : Mesh.Materials)
				{
					if (IsUploadedId(Material))
					{
						EnsureRecord(Material, EAssetKind::Material);
					}
				}
			}
			continue;
		}

		// A VoxelWorld: its blocks everywhere (a dedicated server builds collision from them), its tiles only where
		// something renders. Both are kept as downloaded; the voxel world reads them.
		if (const FMantleVoxelWorldProps* Voxel = Entity.Props.TryGet<FMantleVoxelWorldProps>())
		{
			if (IsUploadedId(Voxel->World))
			{
				EnsureRecord(Voxel->World, EAssetKind::VoxelWorld);
			}
			for (const FString& Tile : Voxel->TileTextures())
			{
				if (!IsUploadedId(Tile))
				{
					continue;
				}
				if (Settings.bRenderAssets)
				{
					EnsureRecord(Tile, EAssetKind::VoxelTile);
				}
				else
				{
					SkippedTextures.Add(Tile);
				}
			}
			continue;
		}

		// A Terrain: its heightfield everywhere (a dedicated server builds the terrain's
		// collision from it); its weightmaps (the second holds layers 4 to 7), read as linear data,
		// and its layers' materials only where something renders.
		if (const FMantleTerrainProps* Terrain = Entity.Props.TryGet<FMantleTerrainProps>())
		{
			if (IsUploadedId(Terrain->Heightfield))
			{
				EnsureRecord(Terrain->Heightfield, EAssetKind::Heightfield);
			}
			if (IsUploadedId(Terrain->Weightmap) && Settings.bRenderAssets)
			{
				EnsureRecord(Terrain->Weightmap, EAssetKind::Texture, EMantleTextureRole::Data);
			}
			if (IsUploadedId(Terrain->Weightmap2) && Settings.bRenderAssets)
			{
				EnsureRecord(Terrain->Weightmap2, EAssetKind::Texture, EMantleTextureRole::Data);
			}
			if (bScatterOnTerrain)
			{
				if (IsUploadedId(Terrain->Weightmap))
				{
					EnsureRecord(Terrain->Weightmap, EAssetKind::TerrainWeights).bKeepPixels = true;
				}
				if (IsUploadedId(Terrain->Weightmap2))
				{
					EnsureRecord(Terrain->Weightmap2, EAssetKind::TerrainWeights).bKeepPixels = true;
				}
			}
			// The hole mask, on every net mode: a server cuts the holes out of its collision too. Its pixels are kept
			// (the red channel is read), as a grass map's are.
			if (IsUploadedId(Terrain->Holes))
			{
				EnsureRecord(Terrain->Holes, EAssetKind::TerrainWeights).bKeepPixels = true;
			}
			// The same weightmap's heaviest layers, on every net mode (a server resolves bullet
			// hits too), when a layer names a surface for them to pick between.
			if (IsUploadedId(Terrain->Weightmap) && UMantleTerrainSurfaceComponent::NeedsWeights(*Terrain))
			{
				EnsureRecord(Terrain->Weightmap, EAssetKind::TerrainWeights);
				// Layers 4 to 7: weighed against the first map's, so a hit on one of them names its surface.
				if (IsUploadedId(Terrain->Weightmap2))
				{
					EnsureRecord(Terrain->Weightmap2, EAssetKind::TerrainWeights);
				}
			}
			for (const FMantleTerrainLayer& Layer : Terrain->Layers)
			{
				if (!IsUploadedId(Layer.Material))
				{
					continue;
				}
				if (Settings.bRenderAssets)
				{
					EnsureRecord(Layer.Material, EAssetKind::Material);
				}
				else
				{
					SkippedMaterials.Add(Layer.Material);
					++SkippedSlots;
				}
			}
			// Its grass: meshes and materials like a Scatter's, no collision, and each grass map read on
			// the CPU with its pixels kept. Drawn only, so a dedicated server takes none of them.
			for (const FMantleTerrainGrass& Grass : Terrain->Grass)
			{
				if (!Settings.bRenderAssets)
				{
					for (const FString& Material : Grass.Materials)
					{
						if (IsUploadedId(Material))
						{
							SkippedMaterials.Add(Material);
							++SkippedSlots;
						}
					}
					continue;
				}
				if (IsUploadedId(Grass.Map))
				{
					EnsureRecord(Grass.Map, EAssetKind::TerrainWeights).bKeepPixels = true;
				}
				if (IsUploadedId(Grass.Mesh))
				{
					EnsureRecord(Grass.Mesh, EAssetKind::Mesh);
				}
				for (const FString& Material : Grass.Materials)
				{
					if (IsUploadedId(Material))
					{
						EnsureRecord(Material, EAssetKind::Material);
					}
				}
			}
			continue;
		}

		// A custom WaterBody's surface mesh, on every machine: its collision is the water's.
		if (const FMantleWaterBodyProps* Water = Entity.Props.TryGet<FMantleWaterBodyProps>())
		{
			if (IsUploadedId(Water->MeshId))
			{
				FRecord& Record = EnsureRecord(Water->MeshId, EAssetKind::Mesh);
				Record.bCollision = Record.bCollision || Water->bCollision;
			}
			continue;
		}

		// A StaticMesh's, or an InstancedMesh's, mesh and materials.
		const FMantleStaticMeshProps* Props = MantleMeshPropsOf(Entity);
		if (!Props)
		{
			continue;
		}
		if (IsUploadedId(Props->Mesh))
		{
			FRecord& Record = EnsureRecord(Props->Mesh, EAssetKind::Mesh);
			Record.bCollision = Record.bCollision || Props->Collision != EMantleCollision::None;
		}
		// A collision-only mesh draws nothing, so none of its materials is fetched.
		static const TArray<FString> NoMaterials;
		for (const FString& Material : Props->bVisible ? Props->Materials : NoMaterials)
		{
			if (!IsUploadedId(Material))
			{
				continue;
			}
			if (Settings.bRenderAssets)
			{
				EnsureRecord(Material, EAssetKind::Material);
			}
			else
			{
				SkippedMaterials.Add(Material);
				++SkippedSlots;
			}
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
	const TSet<FString> Used = UploadedIdsPlaceSetTakes(Place, AddLiveWeaponDependencies);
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
		MeshLumen.Add(MeshId, TPair<FString, FString>(RecordKey((*Lumen)->Id, EAssetKind::Lumen, EMantleTextureRole::Color), (*Mesh)->Hash));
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
		MeshNanite.Add(MeshId, TPair<FString, FString>(RecordKey((*Nanite)->Id, EAssetKind::Nanite, EMantleTextureRole::Color), (*Mesh)->Hash));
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
	Record.Id = Id;
	Record.Kind = Kind;
	Record.Role = Role;
	Record.Tier = CreatingTier;
	// Made after the root's own assets settled: for a cell, or for what a cell's asset names (a material's texture, a mesh's side files).
	Record.bStreamed = bStreaming && bCompleted;
	return Record;
}

void FMantlePlaceAssets::FailRecord(FRecord& Record, const FString& Error)
{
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

// ---- Resolve ------------------------------------------------------------------------------------------

void FMantlePlaceAssets::FlushResolves()
{
	const double Now = FPlatformTime::Seconds();
	while (ResolvesInFlight < Settings.MaxConcurrentResolves)
	{
		// The soonest tier first (MantleAssetTiers): the ground near the player, then near cells, far sets last; in the records' order within a tier.
		TArray<FString> ByTier[MantleAssetTiers::Last + 1];
		TSet<FString> Seen;
		for (TPair<FString, FRecord>& Pair : Records)
		{
			const FRecord& Record = Pair.Value;
			if (Record.bResolved || Record.bResolving || Record.bFailed || Record.NextResolveAt > Now)
			{
				continue;
			}
			bool bAlreadySeen = false;
			Seen.Add(Record.Id, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				ByTier[FMath::Min<uint8>(Record.Tier, MantleAssetTiers::Last)].Add(Record.Id);
			}
		}
		TArray<FString> Ids;
		TSet<FString> Asked;
		for (const TArray<FString>& Tier : ByTier)
		{
			for (const FString& Id : Tier)
			{
				if (Ids.Num() >= FMantleApiClient::MaxIdsPerResolve)
				{
					break;
				}
				Asked.Add(Id);
				Ids.Add(Id);
			}
		}
		if (Ids.IsEmpty())
		{
			return;
		}
		for (TPair<FString, FRecord>& Pair : Records)
		{
			FRecord& Record = Pair.Value;
			if (!Record.bResolved && !Record.bResolving && !Record.bFailed && Asked.Contains(Record.Id))
			{
				Record.bResolving = true;
				++Record.ResolveAttempts;
			}
		}
		++ResolvesInFlight;
		const TSharedRef<FCompletionQueue, ESPMode::ThreadSafe> Queue = Completions;
		Resolver->Resolve(Ids, [Queue, Ids](const FMantleAssetResolveResult& Resolved)
		{
			Queue->Push([Ids, Resolved](FMantlePlaceAssets& Self) { Self.OnResolved(Ids, Resolved); });
		});
	}
}

void FMantlePlaceAssets::OnResolved(const TArray<FString>& Ids, const FMantleAssetResolveResult& Resolved)
{
	--ResolvesInFlight;
	const double Now = FPlatformTime::Seconds();

	TMap<FString, const FMantleUploadedAsset*> ById;
	for (const FMantleUploadedAsset& Asset : Resolved.Assets)
	{
		ById.Add(Asset.Id, &Asset);
		// Answers not asked for (a material's textures) are kept for the records they will become.
		ResolvedCache.Add(Asset.Id, Asset);
	}
	const TSet<FString> Missing(Resolved.Missing);
	const TSet<FString> Asked(Ids);

	// Keys first: applying an answer may add texture records, which must not happen mid-iteration.
	TArray<FString> Keys;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		if (Pair.Value.bResolving && Asked.Contains(Pair.Value.Id))
		{
			Keys.Add(Pair.Key);
		}
	}
	for (const FString& Key : Keys)
	{
		FRecord* Record = Records.Find(Key);
		if (!Record)
		{
			continue;
		}
		Record->bResolving = false;
		if (const FMantleUploadedAsset* const* Asset = ById.Find(Record->Id))
		{
			ApplyResolved(*Record, **Asset);
		}
		else if (Missing.Contains(Record->Id))
		{
			FailRecord(*Record, TEXT("does not exist (it may have been taken down)"));
		}
		else
		{
			FString Why = !Resolved.bSuccess ? Resolved.Error : Resolved.Failed.FindRef(Record->Id);
			if (Why.IsEmpty())
			{
				Why = TEXT("the API did not answer for it");
			}
			const bool bForNow = !Resolved.bSuccess
				&& (Resolved.StatusCode == 0 || Resolved.StatusCode >= 500 || Resolved.StatusCode == 408 || Resolved.StatusCode == 429);
			if (Record->ResolveAttempts >= Settings.MaxResolveAttempts + (bForNow ? Settings.MaxNetworkRetries : 0))
			{
				FailRecord(*Record, FString::Printf(TEXT("could not be resolved: %s"), *Why));
			}
			else
			{
				Record->NextResolveAt = Now + static_cast<double>(Record->ResolveAttempts);
				UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS retrying %s %s: %s"), KindName(Record->Kind), *Record->Id, *Why);
			}
		}
	}
}

void FMantlePlaceAssets::ApplyResolved(FRecord& Record, const FMantleUploadedAsset& InAsset)
{
	// A weapon's attachment may be a mesh or a skeletal mesh; the API says which. This record was made as a mesh: swap
	// it for a skeletal mesh one and let that one take the answer. Nothing touches Record after, which the swap removes.
	if (Record.Kind == EAssetKind::Mesh && Record.bMeshOrSkeletal && InAsset.Kind.Equals(KindName(EAssetKind::SkeletalMesh), ESearchCase::CaseSensitive))
	{
		const FString SwappedId = Record.Id;
		const FMantleUploadedAsset Answer = InAsset;
		Records.Remove(RecordKey(SwappedId, EAssetKind::Mesh, EMantleTextureRole::Color));
		ApplyResolved(EnsureRecord(SwappedId, EAssetKind::SkeletalMesh), Answer);
		return;
	}
	// #189: a cell material's texture is built from its low companion first (its cooked file's mips from 512 down); the full file is built only while something
	// near wants it (UpdateTextureDetail, which calls this again with bFullPass for the full build).
	// A texture with no companion on the server (cooked before low files, or a place not republished since) is cut on the client from its full file: the same download,
	// a build of its own (the cut variant), and the full build shares the bytes when something comes near.
	const bool bUseLow = Record.Kind == EAssetKind::Texture && Record.bStreamed && !Record.bFullPass && !Record.bLowFailed;
	const bool bClientCut = bUseLow && !InAsset.HasLowTexture();
	FMantleUploadedAsset LowAnswer;
	if (bUseLow && !bClientCut)
	{
		LowAnswer = InAsset;
		LowAnswer.Url = InAsset.LowUrl;
		LowAnswer.CookedHash = InAsset.LowCookedHash;
		LowAnswer.CookedBytes = InAsset.LowCookedBytes;
	}
	if (!Record.bFullPass)
	{
		Record.bLowTexture = bUseLow;
	}
	// The client's cut reads the full file: only a companion on the server has its own answer.
	const FMantleUploadedAsset& Asset = bUseLow && !bClientCut ? LowAnswer : InAsset;
	const TCHAR* Expected = (Record.Kind == EAssetKind::TerrainWeights || Record.Kind == EAssetKind::VoxelTile) ? KindName(EAssetKind::Texture) : KindName(Record.Kind);
	if (!Asset.Kind.Equals(Expected, ESearchCase::CaseSensitive))
	{
		FailRecord(Record, FString::Printf(TEXT("is a %s, not a %s"), *Asset.Kind, Expected));
		return;
	}
	if (Asset.IsRejected())
	{
		FailRecord(Record, Asset.CookError.IsEmpty() ? FString(TEXT("was rejected")) : FString::Printf(TEXT("was rejected: %s"), *Asset.CookError));
		return;
	}
	if (!Asset.IsApproved())
	{
		FailRecord(Record, FString::Printf(TEXT("is not approved (status %s)"), *Asset.Status));
		return;
	}
	if (Asset.Url.IsEmpty())
	{
		FailRecord(Record, TEXT("has no download URL"));
		return;
	}
	FMantleContentHash Hash;
	FString HashError;
	if (!FMantleContentHash::Parse(Asset.CookedHash, Hash, &HashError))
	{
		FailRecord(Record, FString::Printf(TEXT("has no cooked hash to verify its download against (%s)"), *HashError));
		return;
	}

	FBuildKey Key;
	Key.Hash = Hash;
	Key.Kind = Record.Kind;
	Key.Variant = static_cast<uint8>(Record.Kind == EAssetKind::Mesh ? (Record.bCollision ? 1 : 0)
		: Record.Kind == EAssetKind::Texture ? static_cast<int32>(Record.Role) | (bClientCut ? MantlePlaceAssetsPrivate::TextureCutVariant : 0)
		: Record.Kind == EAssetKind::TerrainWeights ? (Record.bKeepPixels ? 1 : 0) : 0);
	Record.bResolved = true;
	Record.Build = Key;
	const FString RecordId = Record.Id;
	const EAssetKind RecordKind = Record.Kind;
	UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS resolved %s %s %s (%lld bytes)"), KindName(RecordKind), *RecordId, *Asset.CookedHash, Asset.CookedBytes);

	if (RecordKind == EAssetKind::Material && Asset.MaterialTextures.Num() > 0)
	{
		// Start on the textures now, from cookInfo; the document confirms them once it is read.
		PendingMaterialTextures.Emplace(RecordId, Asset.MaterialTextures);
	}

	if (FBuild* Existing = Builds.Find(Key))
	{
		Existing->RecordIds.AddUnique(RecordId);
		if (Existing->State == EBuildState::Queued)
		{
			Existing->Ref.Url = Asset.Url;
		}
		return;
	}

	FBuild& Build = Builds.Add(Key);
	Build.Key = Key;
	Build.Id = RecordId;
	Build.RecordIds.Add(RecordId);
	Build.Ref.Hash = Hash;
	Build.Ref.Url = Asset.Url;
	Build.Ref.Bytes = FMath::Max<int64>(Asset.CookedBytes, 0);
	if (const TPair<FString, FString>* Lumen = RecordKind == EAssetKind::Mesh ? MeshLumen.Find(RecordId) : nullptr)
	{
		Build.LumenRecord = Lumen->Key;
		Build.LumenMeshTag = Lumen->Value;
	}
	if (const TPair<FString, FString>* Nanite = RecordKind == EAssetKind::Mesh ? MeshNanite.Find(RecordId) : nullptr)
	{
		Build.NaniteRecord = Nanite->Key;
		Build.NaniteMeshTag = Nanite->Value;
	}
	Store->Pin(Hash);
	Build.bPinned = true;
	if (!DemandHashes.Contains(Hash))
	{
		DemandHashes.Add(Hash);
		DemandBytes += Build.Ref.Bytes;
		Store->SetPlaceDemand(DemandBytes);
	}

	// An object an earlier set built from the same bytes, still alive: nothing to download or build.
	// A sound builds no object (its emitters make their own waves), nor does a clip (its decoded keys
	// are the build) or a heightfield (its decoded grid is the build), or terrain weights
	// (likewise), so none has anything to reuse.
	if (RecordKind != EAssetKind::Material && RecordKind != EAssetKind::Sound && RecordKind != EAssetKind::AnimClip
		&& RecordKind != EAssetKind::Heightfield && RecordKind != EAssetKind::TerrainWeights && RecordKind != EAssetKind::Lumen && RecordKind != EAssetKind::Nanite
		&& RecordKind != EAssetKind::VoxelWorld && RecordKind != EAssetKind::VoxelTile
		// A weapon is read again, not reused: queuing what its document names happens when it is decoded.
		&& RecordKind != EAssetKind::Weapon
		// Likewise a wheel: its mesh and materials are queued from its document when it is decoded.
		&& RecordKind != EAssetKind::Wheel)
	{
		const FString ObjectKey = FString::Printf(TEXT("%s:%d:%d"), *Hash.ToHex(), static_cast<int32>(Key.Kind), static_cast<int32>(Key.Variant));
		if (const TWeakObjectPtr<UObject>* Alive = MantlePlaceAssetsPrivate::GBuiltObjects.Find(ObjectKey); Alive && Alive->IsValid())
		{
			// A reused vehicle skips OnDecoded, where its materials and liveries are queued: queue them from the built
			// vehicle's document instead, at the next Pump (adding records here would move the one being applied).
			if (const UMantleBuiltVehicle* Reused = RecordKind == EAssetKind::Vehicle ? Cast<UMantleBuiltVehicle>(Alive->Get()) : nullptr)
			{
				FPendingVehicleLooks& Looks = PendingVehicleLooks.AddDefaulted_GetRef();
				Looks.VehicleId = RecordId;
				Looks.MaterialIds = Reused->Desc.MaterialIds();
				Looks.LiveryIds = Reused->Desc.Liveries;
				Looks.MeshIds = Reused->Desc.PartMeshIds();
				Looks.SoundIds = Reused->Desc.SoundIds();
			}
			Build.bReused = true;
			Build.Detail = TEXT("reused from an earlier load");
			MarkReady(Build, Alive->Get());
			return;
		}
	}
	if (RecordKind == EAssetKind::Sound)
	{
		SoundFetchQueue.Add(Key);
		return;
	}
	// Kept in tier order: one sooner than the queue's last puts it out of order until StartFetches sorts it (stable: first asked first within a tier).
	if (!FetchQueue.IsEmpty() && TierOfBuild(Key) < TierOfBuild(FetchQueue.Last()))
	{
		bFetchOrderStale = true;
	}
	FetchQueue.Add(Key);
}

void FMantlePlaceAssets::QueueTexturesOf(const FString& MaterialId, const TMap<FString, FString>& SlotTextures)
{
	const FRecord* Material = Records.Find(RecordKey(MaterialId, EAssetKind::Material, EMantleTextureRole::Color));
	TGuardValue<uint8> Creating(CreatingTier, Material ? Material->Tier : MantleAssetTiers::Normal);
	for (const TPair<FString, FString>& Pair : SlotTextures)
	{
		EMantlePlaceTextureSlot Slot = EMantlePlaceTextureSlot::BaseColor;
		if (!MantlePlaceAssetsPrivate::SlotFromName(Pair.Key, Slot) || !IsUploadedId(Pair.Value))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS material %s names texture '%s' in slot '%s', which this build does not know; ignored"),
				*MaterialId, *Pair.Value, *Pair.Key);
			continue;
		}
		FRecord& Record = EnsureRecord(Pair.Value, EAssetKind::Texture, FMantlePlaceMaterials::RoleForSlot(Slot));
		if (bStreaming && bCompleted)
		{
			MaterialTextureKeys.FindOrAdd(MaterialId).AddUnique(RecordKey(Pair.Value, EAssetKind::Texture, FMantlePlaceMaterials::RoleForSlot(Slot)));
		}
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueLiveriesOf(const FString& VehicleId, const TArray<FString>& TextureIds)
{
	if (TextureIds.IsEmpty())
	{
		return;
	}
	if (!Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: it replicates a livery's index, never its pixels.
		return;
	}
	for (const FString& TextureId : TextureIds)
	{
		if (!IsUploadedId(TextureId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names livery '%s', which is not an uploaded id; ignored"),
				*VehicleId, *TextureId);
			continue;
		}
		// A livery is color with alpha as coverage (limits.json placeAssets.livery.role), read as a base color is.
		FRecord& Record = EnsureRecord(TextureId, EAssetKind::Texture, EMantleTextureRole::Color);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueMeshesOf(const FString& VehicleId, const TArray<FString>& MeshIds)
{
	if (MeshIds.IsEmpty() || !Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: a part neither collides nor weighs anything, so it needs none of them.
		return;
	}
	for (const FString& MeshId : MeshIds)
	{
		if (!IsUploadedId(MeshId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names part mesh '%s', which is not an uploaded id; ignored"),
				*VehicleId, *MeshId);
			continue;
		}
		// Its collision stays as the place asks for it (none, unless an entity uses the same mesh with collision).
		FRecord& Record = EnsureRecord(MeshId, EAssetKind::Mesh);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueSoundsOf(const FString& VehicleId, const TArray<FString>& SoundIds)
{
	if (SoundIds.IsEmpty() || !Settings.bRenderAssets)
	{
		// A dedicated server hears nothing: its cars' horns sound only on the clients.
		Result.SkippedSounds += SoundIds.Num();
		return;
	}
	for (const FString& SoundId : SoundIds)
	{
		if (!IsUploadedId(SoundId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names sound '%s', which is not an uploaded id; ignored"),
				*VehicleId, *SoundId);
			continue;
		}
		// The record an emitter's or the manifest's use of the same sound gets, so it is fetched once, after everything the
		// place waits for (it never holds the place up).
		FRecord& Record = EnsureRecord(SoundId, EAssetKind::Sound);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueMaterialsOf(const FString& VehicleId, const TArray<FString>& MaterialIds)
{
	if (!Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: the vehicle's body and physics are all it builds.
		Result.SkippedMaterials += MaterialIds.Num();
		return;
	}
	for (const FString& MaterialId : MaterialIds)
	{
		if (!IsUploadedId(MaterialId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names material '%s', which is not an uploaded id; ignored"),
				*VehicleId, *MaterialId);
			continue;
		}
		FRecord& Record = EnsureRecord(MaterialId, EAssetKind::Material);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueWeaponPartsOf(const FString& WeaponId, const FMantleWeaponAsset& Named)
{
	// The weapon's mesh and attachments are needed everywhere: the definition is built from them on a dedicated server too.
	// An attachment is a mesh or a skeletal mesh, whichever the API answers (ApplyResolved swaps the record).
	const auto QueuePart = [this, &WeaponId](const FString& Id, const EAssetKind Kind, const bool bMeshOrSkeletal)
	{
		if (!IsUploadedId(Id))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS weapon %s names '%s', which is not an uploaded id; ignored"), *WeaponId, *Id);
			return;
		}
		FRecord& Record = EnsureRecord(Id, Kind);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			Record.bMeshOrSkeletal = Record.bMeshOrSkeletal || bMeshOrSkeletal;
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	};
	QueuePart(Named.Mesh, EAssetKind::SkeletalMesh, false);
	for (const FString& Attachment : Named.Attachments)
	{
		// A mesh already prepared for the place, or a skeletal mesh already known, stays what it is.
		if (FindRecord(Attachment, EAssetKind::SkeletalMesh) || FindRecord(Attachment, EAssetKind::Mesh))
		{
			continue;
		}
		QueuePart(Attachment, EAssetKind::Mesh, true);
	}
	TArray<FString> MaterialIds;
	for (const FString& Material : Named.Materials)
	{
		if (!Material.IsEmpty())
		{
			MaterialIds.AddUnique(Material);
		}
	}
	// The attachments' own materials load beside the weapon's.
	for (const TPair<FString, TArray<FString>>& Attachment : Named.AttachmentMaterials)
	{
		for (const FString& Material : Attachment.Value)
		{
			if (!Material.IsEmpty())
			{
				MaterialIds.AddUnique(Material);
			}
		}
	}
	// A consumable's or an item's own clips (#333): played on its holder, and their lengths timed by the server (which reads only their headers).
	for (const FString& Clip : Named.Clips)
	{
		QueuePart(Clip, EAssetKind::AnimClip, false);
	}
	QueueMaterialsOf(WeaponId, MaterialIds);
	QueueSoundsOf(WeaponId, Named.Sounds);
	// The hotbar icon is a color texture, as a livery is; a dedicated server draws no hotbar and fetches none.
	if (!Named.Icon.IsEmpty())
	{
		QueueLiveriesOf(WeaponId, { Named.Icon });
	}
}

TArray<FString> FMantlePlaceAssets::QueueWheelPartsOf(const FString& WheelId, const FMantleWheelAsset& Named)
{
	TArray<FString> Parts;
	if (!Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: a wheel is client-render-only, so it keeps the document and fetches no mesh,
		// material or texture bytes (the materials are counted as skipped).
		Result.SkippedMaterials += Named.Desc.MaterialIds.Num();
		return Parts;
	}
	if (IsUploadedId(Named.Desc.MeshId))
	{
		// No collision: a wheel on a car collides through the car's own physics.
		FRecord& Record = EnsureRecord(Named.Desc.MeshId, EAssetKind::Mesh);
		Parts.AddUnique(RecordKey(Named.Desc.MeshId, EAssetKind::Mesh, EMantleTextureRole::Color));
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
	for (const FString& MaterialId : Named.Desc.MaterialIds)
	{
		if (!IsUploadedId(MaterialId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS wheel %s names material '%s', which is not an uploaded id; ignored"), *WheelId, *MaterialId);
			continue;
		}
		FRecord& Record = EnsureRecord(MaterialId, EAssetKind::Material);
		Parts.AddUnique(RecordKey(MaterialId, EAssetKind::Material, EMantleTextureRole::Color));
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
	return Parts;
}

// ---- Fetch --------------------------------------------------------------------------------------------

TSet<FMantlePlaceAssets::FBuildKey> FMantlePlaceAssets::QueuedFilesWaitedFor() const
{
	TSet<FBuildKey> Needed;
	for (const FBuildKey& WaitingKey : WaitingMaterials)
	{
		const FBuild* Waiting = Builds.Find(WaitingKey);
		// Only a build that holds bytes while it waits can hold the budget shut.
		if (!Waiting || Waiting->State != EBuildState::WaitingForTextures || Waiting->PendingBytes <= 0)
		{
			continue;
		}
		const auto AddIfQueued = [this, &Needed](const FString& RecordKeyToCheck)
		{
			const FRecord* Record = RecordKeyToCheck.IsEmpty() ? nullptr : Records.Find(RecordKeyToCheck);
			const FBuild* Build = Record && Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
			if (Build && Build->State == EBuildState::Queued)
			{
				Needed.Add(Build->Key);
			}
		};
		for (const FString& TextureRecord : Waiting->TextureRecords)
		{
			AddIfQueued(TextureRecord);
		}
		for (const FString& PartRecord : Waiting->PartRecords)
		{
			AddIfQueued(PartRecord);
		}
	}
	return Needed;
}

void FMantlePlaceAssets::StartFetches()
{
	// Above MaxPendingBuildBytes only what a waiting build names starts (a mesh's Lumen and Nanite files): a decoded mesh holds its
	// bytes until those files settle, so enough waiting meshes would fill the budget and the files they wait for would never start
	// (OrbitalBase, 2026-11-22: every join stopped at 170 of 458 MB, nothing downloading, its meshes waiting for Nanite files still queued).
	TSet<FBuildKey> Needed;
	bool bNeededKnown = false;
	const double Now = FPlatformTime::Seconds();
	auto StartFrom = [this, &Needed, &bNeededKnown, Now](TArray<FBuildKey>& Queue)
	{
		// Skipped for the budget, or waiting to be tried again: they keep their place at the front of the queue.
		TArray<FBuildKey> Held;
		int32 Next = 0;
		while (Next < Queue.Num() && FetchesInFlight < Settings.MaxOutstandingFetches)
		{
			if (PendingBuildBytes >= Settings.MaxPendingBuildBytes)
			{
				if (!bNeededKnown)
				{
					Needed = QueuedFilesWaitedFor();
					bNeededKnown = true;
				}
				if (Needed.IsEmpty())
				{
					break;
				}
			}
			const FBuildKey Key = Queue[Next++];
			const bool bOverBudget = PendingBuildBytes >= Settings.MaxPendingBuildBytes;
			if (bOverBudget && !Needed.Contains(Key))
			{
				Held.Add(Key);
				continue;
			}
			FBuild* Build = Builds.Find(Key);
			if (!Build || Build->State != EBuildState::Queued)
			{
				continue;
			}
			if (Build->NextFetchAt > Now)
			{
				// Waiting out a failed download: it keeps its place and holds nobody else up.
				Held.Add(Key);
				continue;
			}
			if (bOverBudget)
			{
				Needed.Remove(Key);
				++FetchesOverBudget;
			}
			Build->State = EBuildState::Fetching;
			++FetchesInFlight;
			const TWeakPtr<FMantlePlaceAssets> Weak = AsShared();
			// A Nanite file is read from its place in the store (its head at load, a streamed page when the engine asks), never held in memory: the store verifies it (hashes the whole file once per process) and says where it is.
			Build->FetchStartedAt = FPlatformTime::Seconds();
			// #189: so is a full-detail texture: the engine's streamer reads its top mips from the file when it wants them (a client-cut copy is decoded from the bytes).
			const bool bPathOnly = Key.Kind == EAssetKind::Nanite || (Key.Kind == EAssetKind::Texture && !MantlePlaceAssetsPrivate::IsTextureCut(Key.Variant));
			Build->RequestId = Store->Request(Build->Ref, bPathOnly ? EMantleAssetLoad::PathOnly : EMantleAssetLoad::Bytes, FMantleAssetDone::CreateLambda(
				[Weak, Key](const FMantleAssetResult& Fetched)
				{
					if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
					{
						Pinned->OnFetched(Key, Fetched);
					}
				}));
		}
		Queue.RemoveAt(0, Next, EAllowShrinking::No);
		Queue.Insert(Held, 0);
	};
	if (bFetchOrderStale)
	{
		// A queued build's tier became sooner (a nearer holder asked for it): back in tier order, first asked first within a tier.
		bFetchOrderStale = false;
		MantleAssetTiers::OrderByTier(FetchQueue, [this](const FBuildKey& Key) { return TierOfBuild(Key); });
	}
	StartFrom(FetchQueue);
	// Sounds only once everything the place waits for has started: audio never delays a join.
	if (FetchQueue.IsEmpty())
	{
		StartFrom(SoundFetchQueue);
	}
}

void FMantlePlaceAssets::OnFetched(const FBuildKey& Key, const FMantleAssetResult& Fetched)
{
	--FetchesInFlight;
	FBuild* Build = Builds.Find(Key);
	if (!Build || Build->State != EBuildState::Fetching)
	{
		return;
	}
	Build->RequestId = 0;
	if (!Fetched.bSuccess)
	{
		// A 403 or 404 from the CDN usually means the signed URL expired: resolve once more for a fresh one.
		if (Fetched.StatusCode == 403 || Fetched.StatusCode == 404)
		{
			bool bAnyRetried = false;
			for (TPair<FString, FRecord>& Pair : Records)
			{
				if (Pair.Value.Build.IsSet() && Pair.Value.Build.GetValue() == Key && Pair.Value.bReresolved)
				{
					bAnyRetried = true;
				}
			}
			if (!bAnyRetried)
			{
				for (TPair<FString, FRecord>& Pair : Records)
				{
					FRecord& Record = Pair.Value;
					if (Record.Build.IsSet() && Record.Build.GetValue() == Key)
					{
						Record.Build.Reset();
						Record.bResolved = false;
						Record.bReresolved = true;
						Record.NextResolveAt = 0.0;
					}
				}
				if (Build->bPinned)
				{
					Store->Unpin(Key.Hash);
				}
				UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS %s %s answered %d; resolving it again for a fresh URL"),
					KindName(Key.Kind), *Build->Id, Fetched.StatusCode);
				Builds.Remove(Key);
				return;
			}
		}
		if (Fetched.bTransient && Build->FetchFailures < Settings.MaxNetworkRetries)
		{
			// The network or the server, not the file: asked for again after a growing wait.
			++Build->FetchFailures;
			const double Wait = FMantleAssetStoreSettings::RetryDelay(Build->FetchFailures, 2.0, 30.0, Fetched.RetryAfterSeconds);
			Build->NextFetchAt = FPlatformTime::Seconds() + Wait;
			Build->State = EBuildState::Queued;
			(Key.Kind == EAssetKind::Sound ? SoundFetchQueue : FetchQueue).Add(Key);
			bFetchOrderStale = true;
			UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS %s %s could not be downloaded (%s); trying again in %.0f s"), KindName(Key.Kind), *Build->Id, *Fetched.Error, Wait);
			return;
		}
		FailBuild(*Build, FString::Printf(TEXT("could not be downloaded: %s"), *Fetched.Error));
		return;
	}
	Build->bFromCache = Fetched.bFromCache;
	if (!Fetched.bFromCache)
	{
		DownloadedBytes += Fetched.SizeBytes;
	}
	Build->Bytes = Fetched.Bytes;
	if (Key.Kind == EAssetKind::Texture && !Fetched.Bytes.IsValid())
	{
		Build->TexturePath = Fetched.Path;
	}
	if (Key.Kind == EAssetKind::Nanite)
	{
		// From the request to the answer: the download, when there was one, and the store's one hash of the whole file (once per process, in 1 MB pieces, nothing kept).
		Build->NanitePath = Fetched.Path;
		const double Ms = (FPlatformTime::Seconds() - Build->FetchStartedAt) * 1000.0;
		if (Fetched.bFromCache)
		{
			++NaniteCachedFetches;
			NaniteCachedFetchMs += Ms;
			NaniteCachedFetchWorstMs = FMath::Max(NaniteCachedFetchWorstMs, Ms);
			NaniteCachedFetchBytes += Fetched.SizeBytes;
		}
	}
	Build->PendingBytes = Fetched.SizeBytes;
	PendingBuildBytes += Build->PendingBytes;
	Build->State = EBuildState::Fetched;
	DecodeQueue.Add(Key);
}

// ---- Decode -------------------------------------------------------------------------------------------

void FMantlePlaceAssets::StartDecodes()
{
	using namespace MantlePlaceAssetsPrivate;

	int32 Next = 0;
	while (Next < DecodeQueue.Num() && DecodesInFlight < Settings.MaxConcurrentDecodes)
	{
		const FBuildKey Key = DecodeQueue[Next++];
		FBuild* Build = Builds.Find(Key);
		if (!Build || Build->State != EBuildState::Fetched)
		{
			continue;
		}
		Build->State = EBuildState::Decoding;
		++DecodesInFlight;

		const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Bytes = MoveTemp(Build->Bytes);
		Build->Bytes.Reset();
		// #189: a Lumen file is an MLD3 (what the backend stores), unpacked and read by the decode task, with its distance field's rougher mips made, into here, which only the task
		// writes before it hands the build back; the mesh builds on the game thread only copy from it.
		using FLumenOut = TSharedPtr<const FMantlePreparedMeshLumen, ESPMode::ThreadSafe>;
		TSharedPtr<FLumenOut, ESPMode::ThreadSafe> LumenOut;
		if (Key.Kind == EAssetKind::Lumen)
		{
			LumenOut = MakeShared<FLumenOut, ESPMode::ThreadSafe>();
			Build->LumenFile = LumenOut;
		}
		// A Nanite file's head (its first piece, the fields and the root pages: about a MiB) is read and inflated by the decode task (a file read and an inflate are too long for the game thread) into this
		// array, and its table into this one, which only the task writes, before it hands the build back; the game thread reads them after (OnDecoded). The streamed pages stay in the file.
		TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> NaniteRaw;
		TSharedPtr<FMantleNaniteTable, ESPMode::ThreadSafe> NaniteTableOut;
		const FString NanitePath = Build->NanitePath;
		if (Key.Kind == EAssetKind::Nanite)
		{
			NaniteRaw = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
			NaniteTableOut = MakeShared<FMantleNaniteTable, ESPMode::ThreadSafe>();
			Build->NaniteFile = NaniteRaw;
			Build->NaniteTable = NaniteTableOut;
		}
		if (Key.Kind == EAssetKind::VoxelWorld || Key.Kind == EAssetKind::VoxelTile)
		{
			// Likewise; the voxel world reads its blocks and tiles on its own workers.
			Build->VoxelFile = Bytes;
		}
		// #189: a full-detail texture fetched as its place in the store: the task reads it for the engine's streamer (or whole, when it cannot stream).
		const FString TexturePath = Build->TexturePath;
		TSharedPtr<FMantleStreamedTexturePrep, ESPMode::ThreadSafe> StreamedOut;
		if (Key.Kind == EAssetKind::Texture && !TexturePath.IsEmpty())
		{
			StreamedOut = MakeShared<FMantleStreamedTexturePrep, ESPMode::ThreadSafe>();
			Build->Streamed = StreamedOut;
		}
		const int64 MaxTextureGpuBytes = Settings.MaxTextureGpuBytes;
		// A machine that draws nothing (a dedicated server) keeps only a clip's length (script API 1.113, ClipEnded), not its keys.
		const bool bClipHeaderOnly = !Settings.bRenderAssets;
		const TSharedRef<FCompletionQueue, ESPMode::ThreadSafe> Queue = Completions;
		// Background priority: the engine's foreground workers (two on this machine's default setup) run the renderer's visibility tasks, and a decode that holds them for 70 ms (a
		// 4 MB inflate, a 60,000-vertex mesh described) holds the render thread's frame with it.
		UE::Tasks::Launch(TEXT("MantlePlaceAssetDecode"), [Queue, Bytes, Key, MaxTextureGpuBytes, bClipHeaderOnly, NaniteRaw, NaniteTableOut, NanitePath, LumenOut, TexturePath, StreamedOut]()
		{
			LLM_SCOPE_BYTAG(Mantle_PlaceAssets);
			TSharedPtr<FMantleStaticMeshData> MeshV2;
			TSharedPtr<FMantlePreparedStaticMesh> Prepared;
			TSharedPtr<FMantleRuntimeMesh> MeshV1;
			TSharedPtr<FMantleDecodedTexture> Texture;
			TSharedPtr<FMantlePlaceMaterialDesc> Material;
			TSharedPtr<const FMantleSoundData> Sound;
			TSharedPtr<const FMantleHeightfield> Heightfield;
			TSharedPtr<const FMantleTerrainWeights> TerrainWeights;
			TSharedPtr<FMantleSkinnedMesh> Skinned;
			TSharedPtr<const FMantleAnimClip> Clip;
			TSharedPtr<FMantleVehicleAsset> Vehicle;
			TSharedPtr<FMantleWeaponAsset> Weapon;
			TSharedPtr<FMantleWheelAsset> Wheel;
			FString Error;
			const TConstArrayView<uint8> View = Bytes.IsValid() ? TConstArrayView<uint8>(*Bytes) : TConstArrayView<uint8>();

			switch (Key.Kind)
			{
			case EAssetKind::Lumen:
			{
				TArray<uint8> Raw;
				if (!FMantleMeshLumenFile::Unpack(View, Raw, &Error))
				{
					Error = FString::Printf(TEXT("is %s"), Error.IsEmpty() ? TEXT("not an MLD3") : *Error);
				}
				else if (LumenOut.IsValid())
				{
					*LumenOut = FMantleMeshLumenFile::Prepare(Raw, &Error);
				}
				break;
			}

			case EAssetKind::VoxelWorld:
			case EAssetKind::VoxelTile:
				break;

			case EAssetKind::Nanite:
				// MNZ2: the table is checked from the file's size before anything is allocated or inflated (FMantleNaniteSideFile::ReadHead); only the head is read here, the MND1 in it is read by each mesh.
				if (!NaniteRaw.IsValid() || !NaniteTableOut.IsValid() || NanitePath.IsEmpty())
				{
					Error = TEXT("has nowhere to be read");
				}
				else
				{
					FMantleNaniteSideFile::ReadHead(NanitePath, *NaniteTableOut, *NaniteRaw, &Error);
				}
				break;

			case EAssetKind::Mesh:
				if (FMantleStaticMeshReader::HasMagic(View))
				{
					MeshV2 = MakeShared<FMantleStaticMeshData>();
					if (!FMantleStaticMeshReader::Read(View, *MeshV2, &Error))
					{
						MeshV2.Reset();
					}
					else
					{
						// The mesh descriptions and their UV channels are made here, off the game thread (a 60,000-vertex mesh is 50 to 70 ms of it); the build there finishes from them.
						Prepared = MakeShared<FMantlePreparedStaticMesh>();
						if (!FMantleRuntimeStaticMeshBuilder::Prepare(*MeshV2, !IsRunningDedicatedServer(), *Prepared, &Error))
						{
							MeshV2.Reset();
							Prepared.Reset();
						}
					}

				}
				else if (View.Num() >= 4 && FMemory::Memcmp(View.GetData(), "MRM1", 4) == 0 && Bytes.IsValid())
				{
					// Meshes cooked before MRM2 (F2): one section, the old axis convention.
					FMantleRuntimeMeshResult Old = FMantleRuntimeMeshReader::Read(*Bytes);
					if (Old.bSuccess)
					{
						MeshV1 = MakeShared<FMantleRuntimeMesh>(MoveTemp(Old.Mesh));
					}
					else
					{
						Error = Old.Error;
					}
				}
				else
				{
					Error = TEXT("is not a cooked Mantle mesh (MRM2 or MRM1)");
				}
				break;

			case EAssetKind::Material:
				Material = MakeShared<FMantlePlaceMaterialDesc>();
				if (!FMantlePlaceMaterials::ParseMaterial(View, *Material, &Error))
				{
					Material.Reset();
				}
				break;

			case EAssetKind::Texture:
			{
				FMantleTextureBuildParams Params;
				Params.Role = MantlePlaceAssetsPrivate::TextureRoleOf(Key.Variant);
				Params.MaxGpuBytes = MaxTextureGpuBytes;
				Params.LowTopDimension = MantlePlaceAssetsPrivate::IsTextureCut(Key.Variant) ? FMantlePlaceAssets::LowTextureMaxDimension : 0;
				TArray<uint8> FileBytes;
				TConstArrayView<uint8> Source = View;
				if (StreamedOut.IsValid())
				{
					// #189: streamed when the engine can stream it and the slot takes it as cooked: the role the slot wants (else the whole decode below says
					// which), and not a BC4 ORM, which PrepareForSlot expands to gray 8-bit color.
					FMantleStreamedTexturePrep Prep;
					if (FMantleRuntimeTextureBuilder::PrepareStreamed(TexturePath, Params, Prep) && Prep.Role == Params.Role
						&& !(Prep.Format == PF_BC4 && SlotForRole(Params.Role) == EMantlePlaceTextureSlot::Orm))
					{
						*StreamedOut = MoveTemp(Prep);
						break;
					}
					if (!FFileHelper::LoadFileToArray(FileBytes, *TexturePath))
					{
						Error = TEXT("could not be read from the store");
						break;
					}
					Source = FileBytes;
				}
				Texture = MakeShared<FMantleDecodedTexture>();
				if (!FMantleRuntimeTextureBuilder::Decode(Source, Params, *Texture, &Error)
					|| !FMantlePlaceMaterials::PrepareForSlot(SlotForRole(Params.Role), *Texture, &Error))
				{
					Texture.Reset();
				}
				break;
			}

			case EAssetKind::Sound:
			{
				// MAU1: the whole decode is a checked copy of the samples.
				const TSharedPtr<FMantleSoundData> Decoded = MakeShared<FMantleSoundData>();
				if (FMantleSoundReader::Read(View, *Decoded, &Error))
				{
					Sound = Decoded;
				}
				break;
			}

			case EAssetKind::SkeletalMesh:
			{
				// MSK1 role 3: a place skeletal mesh carrying its own skeleton. Avatar content is refused.
				FMantleSkinnedMeshReadResult Read = FMantleSkinnedMeshReader::Read(View);
				if (!Read.bSuccess)
				{
					Error = Read.Error;
				}
				else if (Read.Header.Role != EMantleSkinnedMeshRole::PlaceMesh)
				{
					Error = TEXT("is avatar content, not a place skeletal mesh");
				}
				else
				{
					Skinned = MakeShared<FMantleSkinnedMesh>(MoveTemp(Read.Mesh));
				}
				break;
			}

			case EAssetKind::AnimClip:
			{
				// MAN1 with its skeleton block. An emote (no skeleton of its own) is refused. A dedicated server reads the header
				// alone: how long the clip plays (FrameRate, FrameCount) and its skeleton, the bytes freed with the rest of the build.
				FMantleAnimClipReadResult Read = bClipHeaderOnly ? FMantleAnimClipReader::ReadHeader(View) : FMantleAnimClipReader::Read(View);
				if (!Read.bSuccess)
				{
					Error = Read.Error;
				}
				else if (!Read.Clip.HasSkeleton())
				{
					Error = TEXT("is an emote, not a place animation clip (it names no skeleton of its own)");
				}
				else
				{
					Clip = MakeShared<FMantleAnimClip>(MoveTemp(Read.Clip));
				}
				break;
			}

			case EAssetKind::Heightfield:
			{
				// MHF1: a checked copy of the heights; the place builder makes the meshes.
				const TSharedPtr<FMantleHeightfield> Decoded = MakeShared<FMantleHeightfield>();
				if (FMantleHeightfieldReader::Read(View, *Decoded, &Error))
				{
					Heightfield = Decoded;
				}
				break;
			}

			case EAssetKind::TerrainWeights:
			{
				// The weightmap's top level on the CPU (no mips, nothing uploaded), reduced to the
				// heaviest layer per texel; the pixels go when this task ends, unless it is a grass map
				// (variant 1), whose four channels are what the grass is sampled from.
				const bool bKeepPixels = Key.Variant == 1;
				FMantleTextureBuildParams Params;
				Params.Role = EMantleTextureRole::Data;
				Params.Mips = EMantleTextureMips::None;
				Params.MaxGpuBytes = MaxTextureGpuBytes;
				FMantleDecodedTexture Decoded;
				const TSharedPtr<FMantleTerrainWeights> Weights = MakeShared<FMantleTerrainWeights>();
				if (FMantleRuntimeTextureBuilder::Decode(View, Params, Decoded, &Error)
					&& FMantleTerrainWeights::FromDecodedTexture(Decoded, *Weights, &Error, bKeepPixels))
				{
					TerrainWeights = Weights;
				}
				break;
			}

			case EAssetKind::Vehicle:
			{
				// MVH1: the document and the body, read strictly; the game thread builds the mesh.
				const TSharedPtr<FMantleVehicleAsset> Read = MakeShared<FMantleVehicleAsset>();
				if (FMantleVehicleAssetReader::Read(View, *Read, Error))
				{
					Vehicle = Read;
				}
				break;
			}

			case EAssetKind::Weapon:
			{
				// MWP1: the weapon document, read strictly; the game thread wraps it.
				const TSharedPtr<FMantleWeaponAsset> Read = MakeShared<FMantleWeaponAsset>();
				if (FMantleWeaponAsset::Read(View, *Read, Error))
				{
					Weapon = Read;
				}
				break;
			}

			case EAssetKind::Wheel:
			{
				// MWL1: the wheel document, read strictly; the game thread wraps it once its mesh and materials settle.
				const TSharedPtr<FMantleWheelAsset> Read = MakeShared<FMantleWheelAsset>();
				if (FMantleWheelAsset::Read(View, *Read, Error))
				{
					Wheel = Read;
				}
				break;
			}
			}

			Queue->Push([Key, MeshV2, Prepared, MeshV1, Texture, Material, Sound, Skinned, Clip, Heightfield, TerrainWeights, Vehicle, Weapon, Wheel, Error](FMantlePlaceAssets& Self)
			{
				Self.OnDecoded(Key, MeshV2, Prepared, MeshV1, Texture, Material, Sound, Skinned, Clip, Heightfield, TerrainWeights, Vehicle, Weapon, Wheel, Error);
			});
		}, UE::Tasks::ETaskPriority::BackgroundNormal);
	}
	DecodeQueue.RemoveAt(0, Next, EAllowShrinking::No);
}

void FMantlePlaceAssets::OnDecoded(const FBuildKey& Key, TSharedPtr<FMantleStaticMeshData> MeshV2, TSharedPtr<FMantlePreparedStaticMesh> Prepared, TSharedPtr<FMantleRuntimeMesh> MeshV1,
	TSharedPtr<FMantleDecodedTexture> Texture, TSharedPtr<FMantlePlaceMaterialDesc> Material, TSharedPtr<const FMantleSoundData> Sound,
	TSharedPtr<FMantleSkinnedMesh> Skinned, TSharedPtr<const FMantleAnimClip> Clip, TSharedPtr<const FMantleHeightfield> Heightfield,
	TSharedPtr<const FMantleTerrainWeights> TerrainWeights, TSharedPtr<FMantleVehicleAsset> Vehicle, TSharedPtr<FMantleWeaponAsset> Weapon, TSharedPtr<FMantleWheelAsset> Wheel, const FString& Error)
{
	--DecodesInFlight;
	FBuild* Build = Builds.Find(Key);
	if (!Build || Build->State != EBuildState::Decoding)
	{
		return;
	}
	// #149: a Lumen side file was read whole by the decode task; each mesh takes its own copy as it builds (FMantleMeshLumenFile::Take).
	if (Key.Kind == EAssetKind::Lumen)
	{
		if (!Error.IsEmpty() || !Build->LumenFile.IsValid() || !Build->LumenFile->IsValid())
		{
			FailBuild(*Build, Error.IsEmpty() ? FString(TEXT("is not a Lumen file this client reads (MLD3)")) : Error);
			return;
		}
		Build->Detail = FMantleMeshLumenFile::Describe(**Build->LumenFile);
		ReleasePending(*Build);
		QueueBuild(Key);
		return;
	}
	// A Nanite file is its head (read and inflated by the decode task) and its table, with the file's place in the store; each mesh reads the head as it builds (FMantleNaniteSideFile::Read)
	// and its page store reads the streamed pages from the file.
	if (Key.Kind == EAssetKind::Nanite)
	{
		const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> File = Build->NaniteFile;
		if (!Error.IsEmpty() || !File.IsValid() || File->Num() == 0 || !Build->NaniteTable.IsValid())
		{
			FailBuild(*Build, Error.IsEmpty() ? FString(TEXT("is not a Nanite file this client reads (MNZ2)")) : Error);
			return;
		}
		Build->Detail = FString::Printf(TEXT("MNZ2, %d streamed pages, head %.2f MB inflated, %.1f MB on disk"), Build->NaniteTable->PageCount(), File->Num() / 1048576.0, Build->Ref.Bytes / 1048576.0);
		// What the set holds of it: the head and the table (the streamed pages are not held).
		Build->NaniteHeld = File->Num() + Build->NaniteTable->GetAllocatedBytes();
		NaniteHeldBytes += Build->NaniteHeld;
		NaniteHeldPeakBytes = FMath::Max(NaniteHeldPeakBytes, NaniteHeldBytes);
		ReleasePending(*Build);
		QueueBuild(Key);
		return;
	}
	// A VoxelWorldData is its MBW1 bytes (only the magic is looked at here); a block tile is the texture's file.
	if (Key.Kind == EAssetKind::VoxelWorld || Key.Kind == EAssetKind::VoxelTile)
	{
		const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> File = Build->VoxelFile;
		if (!File.IsValid() || (Key.Kind == EAssetKind::VoxelWorld && (File->Num() < 4 || FMemory::Memcmp(File->GetData(), "MBW1", 4) != 0)))
		{
			FailBuild(*Build, TEXT("is not a block world file this client reads (MBW1)"));
			return;
		}
		Build->Detail = FString::Printf(TEXT("%s, %.1f KB"), Key.Kind == EAssetKind::VoxelWorld ? TEXT("MBW1") : TEXT("block tile"), File->Num() / 1024.0);
		ReleasePending(*Build);
		QueueBuild(Key);
		return;
	}
	// #189: a streamed texture is its mip table and tail (read by the decode task); the build makes the texture the engine's streamer reads the rest of from the file.
	if (Key.Kind == EAssetKind::Texture && Error.IsEmpty() && !Texture && Build->Streamed.IsValid() && Build->Streamed->Mips.Num() > 0)
	{
		ReleasePending(*Build);
		Build->PendingBytes = Build->Streamed->GetAllocatedBytes();
		PendingBuildBytes += Build->PendingBytes;
		QueueBuild(Key);
		return;
	}
	Build->Streamed.Reset();
	if (!Error.IsEmpty()
		|| (!MeshV2 && !MeshV1 && !Texture && !Material && !Sound && !Skinned && !Clip && !Heightfield && !TerrainWeights && !Vehicle && !Weapon && !Wheel))
	{
		FailBuild(*Build, FString::Printf(TEXT("could not be read: %s"), Error.IsEmpty() ? TEXT("unknown error") : *Error));
		return;
	}

	// What the game thread now holds is the decoded form, not the download.
	ReleasePending(*Build);
	Build->PendingBytes = MeshV2 ? MeshV2->GetAllocatedBytes() + (Prepared ? Prepared->GetAllocatedBytes() : 0) : Texture ? Texture->GetGpuBytes() : Sound ? Sound->GetAllocatedBytes()
		: Skinned ? MantlePlaceAssetsPrivate::SkinnedMeshBytes(*Skinned) : Heightfield ? Heightfield->GetAllocatedBytes()
		: TerrainWeights ? static_cast<int64>(TerrainWeights->GetAllocatedBytes())
		: Vehicle && Vehicle->Body.LODs.Num() > 0 ? static_cast<int64>(Vehicle->Body.LODs[0].NumVertices()) * 64 : 0;
	PendingBuildBytes += Build->PendingBytes;
	Build->MeshV2 = MeshV2;
	Build->Prepared = Prepared;
	Build->MeshV1 = MeshV1;
	Build->Texture = Texture;
	Build->Material = Material;
	Build->Sound = Sound;
	Build->Skinned = Skinned;
	Build->Clip = Clip;
	Build->Heightfield = Heightfield;
	Build->TerrainWeights = TerrainWeights;
	Build->Vehicle = Vehicle;
	Build->Weapon = Weapon;
	Build->Wheel = Wheel;

	if (Key.Kind == EAssetKind::Weapon)
	{
		// The document names the weapon's mesh, attachments, sounds and materials: they load beside it, as a vehicle's do.
		// Queued after this build is last touched: a cached answer adds builds, which may move it.
		if (!IsUploadedId(Weapon->Mesh))
		{
			FailBuild(*Build, FString::Printf(TEXT("names mesh '%s', which is not an uploaded skeletal mesh id"), *Weapon->Mesh));
			return;
		}
		const FMantleWeaponAsset Named = *Weapon;
		const FString WeaponId = Build->Id;
		QueueBuild(Key);
		QueueWeaponPartsOf(WeaponId, Named);
		return;
	}
	if (Key.Kind == EAssetKind::Wheel)
	{
		// The document names the wheel's mesh and materials: they load beside it (off a dedicated server, which keeps the
		// document alone), and the wheel builds once they settle, as a material waits for its textures. Queued after this build
		// is last touched: a cached answer adds builds, which may move it.
		const FMantleWheelAsset Named = *Wheel;
		const FString WheelId = Build->Id;
		const TArray<FString> Parts = QueueWheelPartsOf(WheelId, Named);
		FBuild* Again = Builds.Find(Key);
		if (!Again)
		{
			return;
		}
		if (Parts.IsEmpty())
		{
			QueueBuild(Key);
		}
		else
		{
			Again->PartRecords = Parts;
			Again->State = EBuildState::WaitingForTextures;
			WaitingMaterials.Add(Key);
		}
		return;
	}
	if (Key.Kind == EAssetKind::Vehicle)
	{
		// The vehicle builds now; its materials, its parts' meshes and its horn's sound load beside
		// it, as a material's textures do. Queued after this build is last touched: a cached answer adds builds, which may move it.
		const TArray<FString> MaterialIds = Vehicle->Desc.MaterialIds();
		const TArray<FString> LiveryIds = Vehicle->Desc.Liveries;
		const TArray<FString> MeshIds = Vehicle->Desc.PartMeshIds();
		const TArray<FString> SoundIds = Vehicle->Desc.SoundIds();
		const FString VehicleId = Build->Id;
		QueueBuild(Key);
		QueueMaterialsOf(VehicleId, MaterialIds);
		QueueLiveriesOf(VehicleId, LiveryIds);
		QueueMeshesOf(VehicleId, MeshIds);
		QueueSoundsOf(VehicleId, SoundIds);
		return;
	}
	// #149: a mesh with a Lumen side file waits for it to settle, as a material waits for its textures (the record is
	// in the first texture slot the wait reads); then BuildOne reads it.
	if (Key.Kind == EAssetKind::Mesh && (!Build->LumenRecord.IsEmpty() || !Build->NaniteRecord.IsEmpty()))
	{
		// The Nanite file's record is in the second slot, so the mesh waits for both.
		Build->TextureRecords[0] = Build->LumenRecord;
		Build->TextureRecords[1] = Build->NaniteRecord;
		Build->State = EBuildState::WaitingForTextures;
		WaitingMaterials.Add(Key);
		return;
	}
	if (Key.Kind != EAssetKind::Material)
	{
		QueueBuild(Key);
		return;
	}

	// The document is the truth about the material's textures: one record per slot (a layer blend's
	// included), read with the slot's role. Their builds are added after this build is last
	// touched (adding may move it).
	TMap<FString, FString> SlotTextures;
	for (int32 Slot = 0; Slot < MantlePlaceMaterialTextureCount; ++Slot)
	{
		const FString& TextureId = Material->Textures[Slot];
		if (TextureId.IsEmpty())
		{
			continue;
		}
		const EMantlePlaceTextureSlot SlotEnum = static_cast<EMantlePlaceTextureSlot>(Slot);
		Build->TextureRecords[Slot] = RecordKey(TextureId, EAssetKind::Texture, FMantlePlaceMaterials::RoleForSlot(SlotEnum));
		TextureUsers.FindOrAdd(Build->TextureRecords[Slot]).Emplace(Key, Slot);
		SlotTextures.Add(FMantlePlaceMaterials::SlotName(SlotEnum), TextureId);
	}
	Build->State = EBuildState::WaitingForTextures;
	WaitingMaterials.Add(Key);
	const FString MaterialId = Build->Id;
	QueueTexturesOf(MaterialId, SlotTextures);
}

// ---- Build --------------------------------------------------------------------------------------------

void FMantlePlaceAssets::QueueBuild(const FBuildKey& Key)
{
	if (FBuild* Build = Builds.Find(Key))
	{
		Build->State = EBuildState::Building;
		BuildQueue.Add(Key);
	}
}

void FMantlePlaceAssets::PromoteMaterials()
{
	for (int32 Index = WaitingMaterials.Num() - 1; Index >= 0; --Index)
	{
		const FBuildKey Key = WaitingMaterials[Index];
		const FBuild* Build = Builds.Find(Key);
		if (!Build || Build->State != EBuildState::WaitingForTextures)
		{
			WaitingMaterials.RemoveAt(Index);
			continue;
		}
		bool bTexturesSettled = true;
		const auto IsUnsettled = [this](const FString& RecordKeyToCheck)
		{
			if (RecordKeyToCheck.IsEmpty())
			{
				return false;
			}
			const FRecord* Record = Records.Find(RecordKeyToCheck);
			if (!Record || Record->bFailed)
			{
				return false;
			}
			const FBuild* TextureBuild = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
			return !TextureBuild || !TextureBuild->IsTerminal();
		};
		for (const FString& TextureRecord : Build->TextureRecords)
		{
			if (IsUnsettled(TextureRecord))
			{
				bTexturesSettled = false;
				break;
			}
		}
		// A wheel waits for its mesh and materials the same way (a material waits for its textures).
		for (const FString& PartRecord : Build->PartRecords)
		{
			if (!bTexturesSettled)
			{
				break;
			}
			bTexturesSettled = !IsUnsettled(PartRecord);
		}
		if (bTexturesSettled)
		{
			WaitingMaterials.RemoveAt(Index);
			QueueBuild(Key);
		}
	}
}

void FMantlePlaceAssets::RunBuilds()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_RunBuilds);
	const double Slice = (bStreaming && bCompleted && StreamSliceSeconds >= 0.0) ? StreamSliceSeconds : Settings.BuildSliceMs / 1000.0;
	const double Deadline = FPlatformTime::Seconds() + Slice;
	int32 Next = 0;
	bool bFirst = true;
	// Meshes that wait for the next frame (their Nanite file is still being read on a worker, or the frame has taken its Nanite bytes): they go back to the front of the queue, in order.
	TArray<FBuildKey> Waiting;
	int64 NaniteTaken = 0;
	int64 NaniteLargest = 0;
	int32 NaniteMeshes = 0;
	int32 NaniteLimited = 0;
	bool bNaniteWaiting = false;
	while (Next < BuildQueue.Num() && (bFirst || FPlatformTime::Seconds() < Deadline))
	{
		const FBuildKey Key = BuildQueue[Next++];
		FBuild* Build = Builds.Find(Key);
		if (!Build || Build->State != EBuildState::Building)
		{
			continue;
		}
		int64 NaniteBytes = 0;
		if (Build->Key.Kind == EAssetKind::Mesh)
		{
			NaniteBytes = NaniteRootBytesOf(*Build);
			if (!FMantleNaniteFrameLimit::MayBuild(NaniteTaken, NaniteBytes, bNaniteWaiting))
			{
				// The frame has taken its Nanite data (the engine registers a frame's meshes in one go): this one and every later one with Nanite data wait.
				bNaniteWaiting = true;
				++NaniteLimited;
				Waiting.Add(Key);
				continue;
			}
			if (!NaniteReadReady(*Build))
			{
				Waiting.Add(Key);
				continue;
			}
		}
		bFirst = false;
		// The game-thread half of an uploaded asset: the downloads and decodes ran off it.
		const double BuildStart = FPlatformTime::Seconds();
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_BuildOne);
			MANTLE_TRACE_SCOPE_DETAIL("MantlePlaceAssetBuild", FString::Printf(TEXT("%s %s"), KindName(Key.Kind), *Build->Id));
			// #500: a crash or freeze inside this build names the asset (MantleBuildRecord.h).
			const int32 RecordVertices = Build->MeshV2 ? Build->MeshV2->VertexCount() : Build->MeshV1 ? Build->MeshV1->VertexCount() : -1;
			const int32 RecordTriangles = Build->MeshV2 ? Build->MeshV2->TriangleCount() : Build->MeshV1 ? Build->MeshV1->TriangleCount() : -1;
			const MantleBuildRecord::FScope BuildRecord(KindName(Key.Kind), *Build->Id, RecordVertices, RecordTriangles);
			BuildOne(*Build);
		}
		if (NaniteBytes > 0)
		{
			NaniteTaken += NaniteBytes;
			NaniteLargest = FMath::Max(NaniteLargest, NaniteBytes);
			++NaniteMeshes;
		}
		const double Elapsed = FPlatformTime::Seconds() - BuildStart;
		++GameThreadBuilds;
		GameThreadBuildSeconds += Elapsed;
		if (Elapsed > LongestBuildSeconds)
		{
			LongestBuildSeconds = Elapsed;
			// Builds is not added to while BuildOne runs, but look again rather than trust the pointer.
			const FBuild* Built = Builds.Find(Key);
			LongestBuildId = Built ? FString::Printf(TEXT("%s %s"), KindName(Key.Kind), *Built->Id) : FString(KindName(Key.Kind));
		}
	}
	BuildQueue.RemoveAt(0, Next, EAllowShrinking::No);
	BuildQueue.Insert(Waiting, 0);
	if (NaniteMeshes > 0)
	{
		// What this frame registers with the engine's Nanite streaming manager, to put a stall beside its bytes.
		UE_LOG(LogMantle, Log, TEXT("MANTLE_NANITE frame %llu: %d mesh(es), %lld root bytes (%.2f MiB), largest %.2f MiB, %d waiting for the next frame, %lld root pages attached"),
			static_cast<uint64>(GFrameCounter), NaniteMeshes, NaniteTaken, NaniteTaken / 1048576.0, NaniteLargest / 1048576.0, NaniteLimited, NaniteRootPagesAttached);
	}
}

bool FMantleNaniteFrameLimit::MayBuild(const int64 TakenBytes, const int64 MeshBytes, const bool bEarlierWaiting)
{
	if (MeshBytes <= 0)
	{
		return true;
	}
	if (bEarlierWaiting)
	{
		return false;
	}
	return TakenBytes <= 0 || TakenBytes + MeshBytes <= BytesPerFrame;
}

bool FMantleNaniteRootPages::Allows(const int64 Attached, const int64 MeshPages)
{
	return Attached + MeshPages <= BudgetPages;
}

int64 FMantlePlaceAssets::NaniteRootBytesOf(FBuild& Build)
{
	if (Build.NaniteRootBytes >= 0)
	{
		return Build.NaniteRootBytes;
	}
	Build.NaniteRootBytes = 0;
	if (Build.NaniteRecord.IsEmpty() || !Build.MeshV2 || !FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(true))
	{
		return 0;
	}
	const FRecord* NaniteRecord = Records.Find(Build.NaniteRecord);
	const FBuild* NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
	int64 RootBytes = 0;
	if (NaniteBuild && NaniteBuild->State == EBuildState::Ready && NaniteBuild->NaniteFile.IsValid()
		&& FMantleNaniteSideFile::PeekRootBytes(*NaniteBuild->NaniteFile, RootBytes))
	{
		Build.NaniteRootBytes = RootBytes;
	}
	return Build.NaniteRootBytes;
}

bool FMantlePlaceAssets::NaniteReadReady(FBuild& Build)
{
	if (Build.NaniteRead)
	{
		return Build.NaniteRead->bDone;
	}
	if (Build.NaniteRecord.IsEmpty() || !Build.MeshV2)
	{
		return true;
	}
	const FRecord* NaniteRecord = Records.Find(Build.NaniteRecord);
	const FBuild* NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
	if (!NaniteBuild || NaniteBuild->State != EBuildState::Ready || !NaniteBuild->NaniteFile.IsValid()
		|| !FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(true)
		|| !FMantleRuntimeStaticMeshBuilder::ShouldReadNaniteOffThread(NaniteRootBytesOf(Build)))
	{
		return true;
	}
	// The read's result (the root data, about the size of the file's root block) is in memory beside the file until the build takes it: counted with the bytes in flight, and
	// taken out again with the build's others (ReleasePending).
	const int64 ReadBytes = NaniteRootBytesOf(Build);
	Build.PendingBytes += ReadBytes;
	PendingBuildBytes += ReadBytes;
	// The task holds the file's bytes and the result, nothing of this set: the set may be gone before it ends.
	TSharedPtr<FMantlePreparedNanite, ESPMode::ThreadSafe> Read = MakeShared<FMantlePreparedNanite, ESPMode::ThreadSafe>();
	Build.NaniteRead = Read;
	const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> File = NaniteBuild->NaniteFile;
	const TSharedPtr<const FMantleNaniteTable, ESPMode::ThreadSafe> Table = NaniteBuild->NaniteTable;
	UE::Tasks::Launch(TEXT("MantleNaniteRead"), [Read, File, Table, Tag = Build.NaniteMeshTag]()
	{
		FMantleRuntimeStaticMeshBuilder::ReadNanite(*File, Tag, *Table, *Read);
	}, UE::Tasks::ETaskPriority::BackgroundNormal);
	return false;
}

void FMantlePlaceAssets::BuildOne(FBuild& Build)
{
	FString Error;
	switch (Build.Key.Kind)
	{
	case EAssetKind::Mesh:
	{
		const bool bCollision = (Build.Key.Variant & 1) != 0;
		FMantleStaticMeshBuildParams Params;
		Params.bComplexCollision = bCollision;
		Params.bCookCollisionNow = !Settings.bAsyncCollisionCook;
		// A dedicated server never draws, and its collision is LOD0's.
		Params.bBuildLowerLODs = !IsRunningDedicatedServer();
		Params.Name = TEXT("MantlePlaceMesh");
		// #149: the mesh's Lumen data, when its side file arrived and is this engine's and this mesh's; else none.
		FMantleMeshLumenData Lumen;
		FString LumenDetail;
		if (!Build.LumenRecord.IsEmpty())
		{
			const FRecord* LumenRecord = Records.Find(Build.LumenRecord);
			const FBuild* LumenBuild = LumenRecord && LumenRecord->Build.IsSet() ? Builds.Find(LumenRecord->Build.GetValue()) : nullptr;
			FString Reason = TEXT("did not arrive");
			if (LumenBuild && LumenBuild->State == EBuildState::Ready && LumenBuild->LumenFile.IsValid() && LumenBuild->LumenFile->IsValid()
				&& FMantleMeshLumenFile::Take(**LumenBuild->LumenFile, Build.LumenMeshTag, Lumen, &Reason))
			{
				Params.Lumen = &Lumen;
				LumenDetail = TEXT(", Lumen data");
			}
			else
			{
				UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS mesh %s Lumen data not present: it %s; built without"), *Build.Id, *Reason);
			}
		}
		// The mesh's Nanite data, when its file arrived (unpacked off the game thread) and is this engine's and this mesh's; else none and
		// the mesh draws as it is built. FMantleRuntimeStaticMeshBuilder reads it into the mesh and logs the time; the checks (tag,
		// engine, slot order, layout) are in it, so a bad file is "not present", never a failed mesh.
		const FBuild* NaniteBuild = nullptr;
		if (!Build.NaniteRecord.IsEmpty())
		{
			const FRecord* NaniteRecord = Records.Find(Build.NaniteRecord);
			NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
			const bool bFileThere = NaniteBuild && NaniteBuild->State == EBuildState::Ready && NaniteBuild->NaniteFile.IsValid() && NaniteBuild->NaniteTable.IsValid();
			NaniteFileMisses += (!bFileThere && !(NaniteBuild && NaniteBuild->State == EBuildState::Failed)) ? 1 : 0;
			if (bFileThere && Build.MeshV2
				&& FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(Params.bInitRenderResources))
			{
				Params.NaniteFile = NaniteBuild->NaniteFile.Get();
				Params.NaniteMeshTag = Build.NaniteMeshTag;
				Params.NaniteRead = Build.NaniteRead.Get();
				// The mesh's page store reads the streamed pages from this file for as long as the mesh lives, and pins it in the asset store (the build's own pin goes with the set).
				Params.NaniteTable = NaniteBuild->NaniteTable;
				Params.NanitePath = NaniteBuild->NanitePath;
				Params.NaniteAssetStore = Store;
				Params.NaniteHash = &NaniteBuild->Key.Hash;
				Params.NaniteRootPagesLeft = FMath::Max<int64>(0, FMantleNaniteRootPages::BudgetPages - NaniteRootPagesAttached);
			}
			else
			{
				UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS mesh %s Nanite data not present: it %s; built without"), *Build.Id,
					!Build.MeshV2 ? TEXT("is not an MRM2 mesh") : NaniteBuild && NaniteBuild->State == EBuildState::Failed ? *NaniteBuild->Error : TEXT("did not arrive"));
			}
		}
		UStaticMesh* Mesh = nullptr;
		if (Build.MeshV2)
		{
			const FMantleStaticMeshCollision& Simple = Build.MeshV2->Collision;
			const FString CollisionDetail = !bCollision ? FString(TEXT("none"))
				: !Simple.HasShapes() ? FString(TEXT("complex"))
				: FString::Printf(TEXT("simple%s (%d boxes, %d spheres, %d capsules, %d convex hulls)"), Simple.bSimpleAsComplex ? TEXT(" as complex") : TEXT(""),
					Simple.Boxes.Num(), Simple.Spheres.Num(), Simple.Capsules.Num(), Simple.Hulls.Num());
			TArray<FString> LODTriangles;
			for (int32 LOD = 0; LOD < Build.MeshV2->LODCount(); ++LOD)
			{
				LODTriangles.Add(FString::FromInt(Build.MeshV2->GetLOD(LOD).TriangleCount()));
			}
			Build.Detail = FString::Printf(TEXT("MRM2, %d vertices, %d triangles, %d sections, %d LOD(s) (%s triangles%s)%s, collision %s"),
				Build.MeshV2->VertexCount(), Build.MeshV2->TriangleCount(), Build.MeshV2->SlotCount(), Build.MeshV2->LODCount(),
				*FString::Join(LODTriangles, TEXT("/")), Params.bBuildLowerLODs || Build.MeshV2->LODCount() == 1 ? TEXT("") : TEXT(", LOD0 built on a server"),
				Build.MeshV2->UV1s.Num() > 0 ? TEXT(", UV1") : TEXT(""), *CollisionDetail);
			Build.Detail += LumenDetail;
			Mesh = Build.Prepared ? FMantleRuntimeStaticMeshBuilder::BuildPrepared(*Build.MeshV2, MoveTemp(*Build.Prepared), Params, &Error)
				: FMantleRuntimeStaticMeshBuilder::Build(*Build.MeshV2, Params, &Error);
		}
		else if (Build.MeshV1)
		{
			Build.Detail = FString::Printf(TEXT("MRM1, %d vertices, %d triangles, 1 section, collision %s"),
				Build.MeshV1->VertexCount(), Build.MeshV1->TriangleCount(), bCollision ? TEXT("complex") : TEXT("none"));
			Mesh = FMantleRuntimeStaticMeshBuilder::Build(*Build.MeshV1, Params, &Error);
		}
		Build.MeshV2.Reset();
		Build.Prepared.Reset();
		Build.NaniteRead.Reset();
		Build.MeshV1.Reset();
		ReleasePending(Build);
		if (!Build.NaniteRecord.IsEmpty())
		{
			DropNaniteFileIfUnused(Build.NaniteRecord, Build.Key);
		}
		if (!Mesh)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		Build.Object = Mesh;
		{
			int32 RootPages = 0;
			int64 RootBytes = 0;
			FMantleRuntimeStaticMeshBuilder::GetNaniteAttached(*Mesh, RootPages, RootBytes);
			Build.NaniteRootPages = RootPages;
			NaniteRootPagesAttached += RootPages;
		}
		UBodySetup* Body = Mesh->GetBodySetup();
		if (bCollision && Settings.bAsyncCollisionCook && Body)
		{
			Build.State = EBuildState::CookingCollision;
			const TWeakPtr<FMantlePlaceAssets> Weak = AsShared();
			const FBuildKey Key = Build.Key;
			// May finish at once (inside this call) when there is nothing to cook; Build is not touched after it.
			Body->CreatePhysicsMeshesAsync(FOnAsyncPhysicsCookFinished::CreateLambda([Weak, Key](const bool bSucceeded)
			{
				if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
				{
					Pinned->OnCollisionCooked(Key, bSucceeded);
				}
			}));
			return;
		}
		if (bCollision)
		{
			UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS collision ready mesh %s (%s, cooked in the build)"),
				*Build.Id, *MantlePlaceAssetsPrivate::DescribeCookedCollision(Body));
		}
		MarkReady(Build, Mesh);
		return;
	}

	case EAssetKind::Lumen:
		// #149: the downloaded MLD1 is the build; each mesh that names it reads it as it builds.
		MarkReady(Build, nullptr);
		return;

	case EAssetKind::Nanite:
	{
		// The unpacked MND1 is the build; each mesh that names it reads it as it builds. Its meshes may all be settled already
		// (reused from an earlier set, failed): then nothing will read it and it goes at once.
		MarkReady(Build, nullptr);
		const TArray<FString> Ids = Build.RecordIds;
		for (const FString& Id : Ids)
		{
			DropNaniteFileIfUnused(RecordKey(Id, EAssetKind::Nanite, EMantleTextureRole::Color), FBuildKey());
		}
		return;
	}

	case EAssetKind::VoxelWorld:
	case EAssetKind::VoxelTile:
		// Likewise the downloaded file; the voxel world reads it.
		MarkReady(Build, nullptr);
		return;

	case EAssetKind::Texture:
	{
		FMantleTextureBuildParams Params;
		Params.Role = MantlePlaceAssetsPrivate::TextureRoleOf(Build.Key.Variant);
		Params.MaxGpuBytes = Settings.MaxTextureGpuBytes;
		if (Build.Streamed.IsValid() && Build.Streamed->Mips.Num() > 0)
		{
			// #189: the tail now, the rest read from the file by the engine's streamer as the camera needs it. The texture holds the file's pin (the build's own
			// goes in MarkReady) for as long as it or a read of it lives.
			const FMantleTextureFileMip& Top = Build.Streamed->Mips[0];
			Build.Detail = FString::Printf(TEXT("%s, %dx%d %s, %d mips, streamed"), MantlePlaceAssetsPrivate::RoleName(Params.Role),
				Top.Width, Top.Height, GetPixelFormatString(Build.Streamed->Format), Build.Streamed->Mips.Num());
			Params.FilePin = MakeShared<FMantleFilePin>(Store, Build.Key.Hash);
			UTexture2D* Texture = FMantleRuntimeTextureBuilder::BuildStreamed(MoveTemp(*Build.Streamed), Params, &Error);
			Build.Streamed.Reset();
			ReleasePending(Build);
			if (!Texture)
			{
				FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
				return;
			}
			++StreamedTexturesBuilt;
			MarkReady(Build, Texture);
			return;
		}
		if (!Build.Texture)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		if (MantlePlaceAssetsPrivate::IsTextureCut(Build.Key.Variant) && Build.Texture->MipsCut == 0)
		{
			// Asked to be cut on the client, and already no larger than a low copy (or not whole blocks at 512): it is the full texture, so the records it serves
			// need no full build when something comes near (the server makes no companion for these either).
			for (const FString& Id : Build.RecordIds)
			{
				if (FRecord* Record = Records.Find(RecordKey(Id, EAssetKind::Texture, Params.Role)))
				{
					Record->bLowTexture = false;
				}
			}
		}
		Build.Detail = FString::Printf(TEXT("%s, %dx%d %s, %d mips"), MantlePlaceAssetsPrivate::RoleName(Params.Role),
			Build.Texture->GetWidth(), Build.Texture->GetHeight(), GetPixelFormatString(Build.Texture->Format), Build.Texture->Mips.Num());
		UTexture2D* Texture = FMantleRuntimeTextureBuilder::Build(MoveTemp(*Build.Texture), Params, &Error);
		Build.Texture.Reset();
		ReleasePending(Build);
		if (!Texture)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Texture);
		return;
	}

	case EAssetKind::Material:
	{
		if (!Build.Material)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		UTexture* Textures[MantlePlaceMaterialTextureCount] = {};
		int32 Bound = 0;
		for (int32 Slot = 0; Slot < MantlePlaceMaterialTextureCount; ++Slot)
		{
			const FRecord* Record = Build.TextureRecords[Slot].IsEmpty() ? nullptr : Records.Find(Build.TextureRecords[Slot]);
			const FBuild* TextureBuild = Record && Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
			// #189: the full texture when something near wants it and it is built already; else the low one, swapped later (ShowTextureDetail).
			if (const FBuild* Full = Record && Record->bWantFull && Record->FullBuild.IsSet() ? Builds.Find(Record->FullBuild.GetValue()) : nullptr;
				Full && Full->State == EBuildState::Ready && Full->Object)
			{
				TextureBuild = Full;
			}
			if (TextureBuild && TextureBuild->State == EBuildState::Ready)
			{
				Textures[Slot] = Cast<UTexture>(TextureBuild->Object.Get());
				Bound += Textures[Slot] ? 1 : 0;
			}
		}
		bool bFellBack = false;
		UMaterialInterface* Parent = FMantlePlaceMaterials::LoadPermutation(*Build.Material, &bFellBack);
		UMaterialInstanceDynamic* Instance = FMantlePlaceMaterials::BuildOnParent(Parent, *Build.Material, Textures, nullptr, NAME_None, &Error);
		Build.Detail = FString::Printf(TEXT("%s, %d textures%s"), *FMantlePlaceMaterials::PermutationName(*Build.Material),
			Bound, bFellBack ? TEXT(", on a fallback material (its permutation is missing)") : TEXT(""));
		Build.Material.Reset();
		ReleasePending(Build);
		if (!Instance)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Instance);
		return;
	}

	case EAssetKind::Sound:
	{
		if (!Build.Sound)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build here: each emitter plays the shared samples through its own
		// UMantleSoundWave. The decoded samples are the build, and stay held while the set lives.
		Build.Detail = FString::Printf(TEXT("MAU1, %d Hz, %d channel(s), %.2f s, %.1f MB decoded"), Build.Sound->SampleRate,
			Build.Sound->Channels, Build.Sound->DurationSeconds(), MantlePlaceAssetsPrivate::Megabytes(Build.Sound->GetAllocatedBytes()));
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::SkeletalMesh:
	{
		if (!Build.Skinned)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// On a transient skeleton of its own bones; nothing reads the vertices back, so the GPU
		// copy is the only one kept.
		FMantleSkinnedMeshBuildParams Params;
		Params.bOwnSkeleton = true;
		Params.bKeepCPUData = false;
		Params.Name = TEXT("MantlePlaceSkeletalMesh");
		const FMantleSkinnedMeshLOD& LOD0 = Build.Skinned->LODs[0];
		Build.Detail = FString::Printf(TEXT("MSK1, %d bones, %d vertices, %d triangles, %d sections"),
			Build.Skinned->Bones.Num(), LOD0.NumVertices(), LOD0.NumTriangles(), LOD0.Sections.Num());
		USkeletalMesh* Mesh = FMantleRuntimeSkeletalMeshBuilder::Build(*Build.Skinned, Params, &Error);
		Build.Skinned.Reset();
		ReleasePending(Build);
		if (!Mesh)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Mesh);
		return;
	}

	case EAssetKind::AnimClip:
	{
		if (!Build.Clip)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build: each SkeletalMesh samples the shared decoded keys.
		Build.Detail = FString::Printf(TEXT("MAN1, %d frames at %.0f fps (%.2f s), %d tracks, skeleton %s"), Build.Clip->FrameCount,
			Build.Clip->FrameRate, Build.Clip->GetDuration(), Build.Clip->Tracks.Num(), *Build.Clip->SkeletonHash);
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::Heightfield:
	{
		if (!Build.Heightfield)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build here: the place builder turns the heights into the terrain's chunk
		// meshes, with collision, as it spawns the Terrain entity. The decoded grid stays held.
		Build.Detail = FString::Printf(TEXT("MHF1, %d x %d samples, %g x %g cm apart, %.1f MB decoded"), Build.Heightfield->Width,
			Build.Heightfield->Height, Build.Heightfield->SpacingX, Build.Heightfield->SpacingY,
			MantlePlaceAssetsPrivate::Megabytes(Build.Heightfield->GetAllocatedBytes()));
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::TerrainWeights:
	{
		if (!Build.TerrainWeights)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build here either: the heaviest layer per texel is the build, and the place
		// builder hands it to the terrain's UMantleTerrainSurfaceComponent. It stays held.
		Build.Detail = FString::Printf(TEXT("terrain weights, %d x %d texels, %.1f MB"), Build.TerrainWeights->Width,
			Build.TerrainWeights->Height, MantlePlaceAssetsPrivate::Megabytes(Build.TerrainWeights->GetAllocatedBytes()));
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::Vehicle:
	{
		if (!Build.Vehicle)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// The body on a skeleton of its own; MantleGameplay makes the drivable definition from it.
		UMantleBuiltVehicle* Vehicle = UMantleBuiltVehicle::Build(*Build.Vehicle, GetTransientPackage(), &Error);
		const FMantleVehicleAsset& Read = *Build.Vehicle;
		Build.Detail = FString::Printf(TEXT("MVH1, %d wheels, %d bones, %d triangles, %.0f kg"), Read.Desc.Wheels.Num(), Read.Body.Bones.Num(),
			Read.Body.LODs.Num() > 0 ? Read.Body.LODs[0].NumTriangles() : 0, Read.Desc.Mass);
		Build.Vehicle.Reset();
		ReleasePending(Build);
		if (!Vehicle)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Vehicle);
		return;
	}

	case EAssetKind::Weapon:
	{
		if (!Build.Weapon)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// The document, kept: MantleGameplay builds the weapon definition from it and what it names.
		UMantleBuiltWeapon* Weapon = NewObject<UMantleBuiltWeapon>(GetTransientPackage());
		Weapon->Asset = *Build.Weapon;
		Build.Detail = FString::Printf(TEXT("MWP1, \"%s\", mesh %s, %d attachment(s), %d sound(s), %d material slot(s)"), *Weapon->Asset.Name,
			*Weapon->Asset.Mesh, Weapon->Asset.Attachments.Num(), Weapon->Asset.Sounds.Num(), Weapon->Asset.Materials.Num());
		Build.Weapon.Reset();
		ReleasePending(Build);
		MarkReady(Build, Weapon);
		return;
	}

	case EAssetKind::Wheel:
	{
		if (!Build.Wheel)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// The document, with the mesh and materials it names as this set built them (none off a rendering machine: a dedicated
		// server's wheel is the document alone). A mesh that did not load leaves Mesh null (the place reports it as that mesh's
		// own failure); a material that did not load is the default surface, as a vehicle part's is.
		UMantleBuiltWheel* Wheel = NewObject<UMantleBuiltWheel>(GetTransientPackage());
		Wheel->Desc = Build.Wheel->Desc;
		if (Settings.bRenderAssets)
		{
			FString Why;
			Wheel->Mesh = FindMesh(Wheel->Desc.MeshId, &Why);
			UMaterialInterface* DefaultSurface = nullptr;
			for (const FString& MaterialId : Wheel->Desc.MaterialIds)
			{
				UMaterialInterface* Material = FindMaterial(MaterialId, &Why);
				if (!Material)
				{
					if (!DefaultSurface)
					{
						DefaultSurface = FMantleAssetLibrary::Get().LoadMaterial(TEXT("ast_mat_basic"), Why);
					}
					Material = DefaultSurface;
				}
				Wheel->Materials.Add(Material);
			}
		}
		Build.Detail = FString::Printf(TEXT("MWL1, \"%s\", mesh %s, %d material slot(s), %d wheel slot(s), %s"), *Wheel->Desc.Name,
			*Wheel->Desc.MeshId, Wheel->Desc.MaterialIds.Num(), Wheel->Desc.WheelSlots.Num(),
			!Settings.bRenderAssets ? TEXT("document only") : Wheel->Mesh ? TEXT("mesh built") : TEXT("mesh not built"));
		Build.Wheel.Reset();
		ReleasePending(Build);
		MarkReady(Build, Wheel);
		return;
	}
	}
}

void FMantlePlaceAssets::OnCollisionCooked(const FBuildKey& Key, const bool bSucceeded)
{
	FBuild* Build = Builds.Find(Key);
	if (!Build || Build->State != EBuildState::CookingCollision)
	{
		return;
	}
	const UStaticMesh* Mesh = Cast<UStaticMesh>(Build->Object.Get());
	const UBodySetup* Body = Mesh ? Mesh->GetBodySetup() : nullptr;
	// bSucceeded is false when there was nothing to cook (boxes, spheres and capsules only): the body answers (CollidesAfterCook).
	if (!CollidesAfterCook(Body))
	{
		// The mesh still renders; it just does not block. Reported, never silent.
		const FString Why = TEXT("its collision could not be cooked: players and traces will pass through it");
		UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL mesh %s: %s"), *Build->Id, *Why);
		CollisionErrors.Add(FMantleParseError{ FString::Printf(TEXT("uploaded mesh %s"), *Build->Id), Why });
	}
	else
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS collision ready mesh %s (%s%s)"), *Build->Id, *MantlePlaceAssetsPrivate::DescribeCookedCollision(Body),
			bSucceeded ? TEXT("") : TEXT(", nothing to cook"));
	}
	MarkReady(*Build, Build->Object.Get());
}

int64 FMantlePlaceAssets::GetLiveTextureBytes()
{
	int64 Bytes = 0;
	for (const FMantlePlaceAssets* Set : MantlePlaceAssetsPrivate::GLiveSets)
	{
		Bytes += Set->HeldTextureBytes;
	}
	return Bytes;
}

void FMantlePlaceAssets::UnpinBuilt(FBuild& Build)
{
	if (Build.bPinned && Build.Key.Kind != EAssetKind::Nanite)
	{
		Store->Unpin(Build.Key.Hash);
		Build.bPinned = false;
	}
}

void FMantlePlaceAssets::MarkReady(FBuild& Build, UObject* Object)
{
	Build.Object = Object;
	Build.State = EBuildState::Ready;
	UnpinBuilt(Build);
	if (const UTexture2D* Texture = Cast<UTexture2D>(Object); Texture && Build.TextureBytes == 0)
	{
		// What it holds on the card: the mips it uploaded (the Textures setting may have left the top ones out).
		Build.TextureBytes = Texture->CalcTextureMemorySizeEnum(TMC_ResidentMips);
		HeldTextureBytes += Build.TextureBytes;
	}
	if (Build.Key.Kind == EAssetKind::Nanite && !Build.bReused)
	{
		++NaniteFilesBuiltCount;
	}
	if (Build.Key.Kind != EAssetKind::Material && Object)
	{
		const FString ObjectKey = FString::Printf(TEXT("%s:%d:%d"), *Build.Key.Hash.ToHex(),
			static_cast<int32>(Build.Key.Kind), static_cast<int32>(Build.Key.Variant));
		TMap<FString, TWeakObjectPtr<UObject>>& Built = MantlePlaceAssetsPrivate::GBuiltObjects;
		if (Built.Num() >= 4096)
		{
			// Forget what has been collected since, so the map tracks what is alive, not every hash ever loaded.
			for (auto It = Built.CreateIterator(); It; ++It)
			{
				if (!It.Value().IsValid())
				{
					It.RemoveCurrent();
				}
			}
		}
		Built.Add(ObjectKey, Object);
	}
	const TCHAR* Source = Build.bReused ? TEXT("reused") : Build.bFromCache ? TEXT("from cache") : TEXT("downloaded");
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS built %s %s: %s (%s, %lld bytes, %s)"),
		KindName(Build.Key.Kind), *FString::Join(Build.RecordIds, TEXT(",")), *Build.Detail, *Build.Key.Hash.ToString(), Build.Ref.Bytes, Source);
	// A mesh that is ready (built, or reused from an earlier set) reads no Nanite file any more.
	if (Build.Key.Kind == EAssetKind::Mesh && !Build.NaniteRecord.IsEmpty())
	{
		DropNaniteFileIfUnused(Build.NaniteRecord, Build.Key);
	}
}

void FMantlePlaceAssets::FailBuild(FBuild& Build, const FString& Error)
{
	// #189: a cell texture's low file that could not be had (a download that failed again after a fresh URL, a hash or a decode that failed) is not the texture
	// failing. Its records leave this build and are resolved again, and ApplyResolved builds them from the full file (bLowFailed). Only the records change here:
	// FailBuild runs inside the build loop, which no build may be added to.
	if (Build.Key.Kind == EAssetKind::Texture)
	{
		for (TPair<FString, FRecord>& Pair : Records)
		{
			FRecord& Record = Pair.Value;
			if (!Record.bLowTexture || Record.bFailed || !Record.Build.IsSet() || Record.Build.GetValue() != Build.Key)
			{
				continue;
			}
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS texture %s: its low file %s; building it from the full file"), *Record.Id, *Error);
			Build.RecordIds.Remove(Record.Id);
			Record.bLowFailed = true;
			Record.bLowTexture = false;
			Record.bWantFull = false;
			Record.bFullShown = false;
			Record.FullBuild.Reset();
			Record.Build.Reset();
			Record.bResolved = false;
			Record.bResolving = false;
			Record.NextResolveAt = 0.0;
		}
	}
	Build.State = EBuildState::Failed;
	Build.Error = Error;
	// Nothing will read a failed build's file, Nanite included.
	if (Build.bPinned)
	{
		Store->Unpin(Build.Key.Hash);
		Build.bPinned = false;
	}
	Build.Bytes.Reset();
	Build.MeshV2.Reset();
	Build.Prepared.Reset();
	Build.NaniteRead.Reset();
	Build.MeshV1.Reset();
	Build.Texture.Reset();
	Build.Streamed.Reset();
	Build.Material.Reset();
	Build.Sound.Reset();
	Build.Skinned.Reset();
	Build.Clip.Reset();
	Build.Heightfield.Reset();
	Build.TerrainWeights.Reset();
	Build.Vehicle.Reset();
	Build.Weapon.Reset();
	Build.Wheel.Reset();
	Build.LumenFile.Reset();
	ReleaseNaniteFile(Build);
	Build.VoxelFile.Reset();
	ReleasePending(Build);
	// A mesh that failed reads no Nanite file either.
	if (Build.Key.Kind == EAssetKind::Mesh && !Build.NaniteRecord.IsEmpty())
	{
		DropNaniteFileIfUnused(Build.NaniteRecord, Build.Key);
	}
	if (Build.Key.Kind == EAssetKind::Lumen)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Lumen data %s not present: it %s"), *FString::Join(Build.RecordIds, TEXT(",")), *Error);
		return;
	}
	if (Build.Key.Kind == EAssetKind::Nanite)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Nanite data %s not present: it %s"), *FString::Join(Build.RecordIds, TEXT(",")), *Error);
		return;
	}
	if (!Build.RecordIds.IsEmpty())
	{
		UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL %s %s: %s"), KindName(Build.Key.Kind), *FString::Join(Build.RecordIds, TEXT(",")), *Error);
	}
}

void FMantlePlaceAssets::ReleasePending(FBuild& Build)
{
	PendingBuildBytes -= Build.PendingBytes;
	Build.PendingBytes = 0;
}

void FMantlePlaceAssets::DropNaniteFileIfUnused(const FString& NaniteRecordKey, const FBuildKey& Current)
{
	// A Nanite file is the whole mesh's Nanite data, up to 100 MB inflated: kept only while a mesh that names it still has to read it.
	// A mesh record needs it until its build has run (a record not resolved yet, or its build not past Building, still does).
	for (const TPair<FString, TPair<FString, FString>>& Mesh : MeshNanite)
	{
		if (Mesh.Value.Key != NaniteRecordKey)
		{
			continue;
		}
		const FRecord* MeshRecord = Records.Find(RecordKey(Mesh.Key, EAssetKind::Mesh, EMantleTextureRole::Color));
		if (!MeshRecord || MeshRecord->bFailed)
		{
			continue;
		}
		if (!MeshRecord->Build.IsSet())
		{
			return;
		}
		// A mesh built again with collision keeps answering with its first build while the second reads this file: the second needs it.
		const FBuild* SecondBuild = MeshRecord->UpgradeBuild.IsSet() ? Builds.Find(MeshRecord->UpgradeBuild.GetValue()) : nullptr;
		if (SecondBuild && !(SecondBuild->Key == Current) && SecondBuild->State <= EBuildState::Building)
		{
			return;
		}
		const FBuild* MeshBuild = Builds.Find(MeshRecord->Build.GetValue());
		if (MeshBuild && MeshBuild->Key == Current)
		{
			continue;
		}
		if (MeshBuild && MeshBuild->State <= EBuildState::Building)
		{
			return;
		}
	}
	const FRecord* NaniteRecord = Records.Find(NaniteRecordKey);
	FBuild* NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
	// Only a file that has been handed over; one still being unpacked is dropped when it becomes Ready (BuildOne).
	if (NaniteBuild && NaniteBuild->State == EBuildState::Ready)
	{
		ReleaseNaniteFile(*NaniteBuild);
	}
}

void FMantlePlaceAssets::ReleaseNaniteFile(FBuild& NaniteBuild)
{
	NaniteHeldBytes -= NaniteBuild.NaniteHeld;
	NaniteBuild.NaniteHeld = 0;
	NaniteBuild.NaniteFile.Reset();
	NaniteBuild.NaniteTable.Reset();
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

void FMantlePlaceAssets::Pump()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_Pump);
	LLM_SCOPE_BYTAG(Mantle_PlaceAssets);
	check(IsInGameThread());
	if (!bStarted || (bCompleted && bSoundsSettled && SoundWaiters.IsEmpty() && !bStreaming))
	{
		return;
	}
	const double PumpStart = bStreaming && bCompleted ? FPlatformTime::Seconds() : 0.0;
	DrainCompletions();
	if (PendingVehicleLooks.Num() > 0)
	{
		const TArray<FPendingVehicleLooks> Pending = MoveTemp(PendingVehicleLooks);
		PendingVehicleLooks.Reset();
		for (const FPendingVehicleLooks& Looks : Pending)
		{
			QueueMaterialsOf(Looks.VehicleId, Looks.MaterialIds);
			QueueLiveriesOf(Looks.VehicleId, Looks.LiveryIds);
			QueueMeshesOf(Looks.VehicleId, Looks.MeshIds);
			QueueSoundsOf(Looks.VehicleId, Looks.SoundIds);
		}
	}
	while (PendingMaterialTextures.Num() > 0)
	{
		TArray<TPair<FString, TMap<FString, FString>>> Pending = MoveTemp(PendingMaterialTextures);
		PendingMaterialTextures.Reset();
		for (const TPair<FString, TMap<FString, FString>>& Material : Pending)
		{
			QueueTexturesOf(Material.Key, Material.Value);
		}
	}
	ProcessStreamedRecords();
	UpdateTextureDetail();
	FlushResolves();
	StartFetches();
	StartDecodes();
	PromoteMaterials();
	RunBuilds();
	CheckComplete();
	SettleSounds();
	NotifySoundWaiters();
	LogProgress();
	if (PumpStart > 0.0 && bStreaming && bCompleted)
	{
		const double Took = FPlatformTime::Seconds() - PumpStart;
		++StreamPumps;
		StreamPumpSeconds += Took;
		StreamWorstPumpSeconds = FMath::Max(StreamWorstPumpSeconds, Took);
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
	OnDone.ExecuteIfBound(Result);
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

// ---- Lookups ------------------------------------------------------------------------------------------

const FMantlePlaceAssets::FRecord* FMantlePlaceAssets::FindRecord(const FString& Id, const EAssetKind Kind) const
{
	return Records.Find(RecordKey(Id, Kind, EMantleTextureRole::Color));
}

UObject* FMantlePlaceAssets::FindObject(const FString& Id, const EAssetKind Kind, FString* OutError) const
{
	return ObjectOf(FindRecord(Id, Kind), Id, Kind, OutError);
}

UObject* FMantlePlaceAssets::ObjectOf(const FRecord* Record, const FString& Id, const EAssetKind Kind, FString* OutError) const
{
	auto Fail = [OutError](const FString& Error) -> UObject*
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded %ss"), *Id, KindName(Kind)));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded %s '%s' %s"), KindName(Kind), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded %s '%s' %s"), KindName(Kind), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->Object)
	{
		return Fail(FString::Printf(TEXT("uploaded %s '%s' is still loading"), KindName(Kind), *Id));
	}
	return Build->Object.Get();
}

UStaticMesh* FMantlePlaceAssets::FindMesh(const FString& Id, FString* OutError) const
{
	return Cast<UStaticMesh>(FindObject(Id, EAssetKind::Mesh, OutError));
}

UMaterialInterface* FMantlePlaceAssets::FindMaterial(const FString& Id, FString* OutError) const
{
	return Cast<UMaterialInterface>(FindObject(Id, EAssetKind::Material, OutError));
}

USkeletalMesh* FMantlePlaceAssets::FindSkeletalMesh(const FString& Id, FString* OutError) const
{
	return Cast<USkeletalMesh>(FindObject(Id, EAssetKind::SkeletalMesh, OutError));
}

TSharedPtr<const FMantleAnimClip> FMantlePlaceAssets::FindClip(const FString& Id, FString* OutError, bool* bOutStillLoading) const
{
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleAnimClip>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::AnimClip);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded animation clips"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build && !bCompleted)
	{
		// Still resolving: the set has not finished, so it may yet arrive (StateOf's rule).
		if (bOutStillLoading)
		{
			*bOutStillLoading = true;
		}
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' is still loading"), *Id));
	}
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' %s"), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->Clip.IsValid())
	{
		if (bOutStillLoading && Build->State != EBuildState::Ready)
		{
			*bOutStillLoading = true;
		}
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' is still loading"), *Id));
	}
	return Build->Clip;
}

TSharedPtr<const FMantleHeightfield> FMantlePlaceAssets::FindHeightfield(const FString& Id, FString* OutError) const
{
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleHeightfield>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::Heightfield);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded heightfields"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded heightfield '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded heightfield '%s' %s"), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->Heightfield.IsValid())
	{
		return Fail(FString::Printf(TEXT("uploaded heightfield '%s' is still loading"), *Id));
	}
	return Build->Heightfield;
}

TSharedPtr<const FMantleTerrainWeights> FMantlePlaceAssets::FindTerrainWeights(const FString& Id, FString* OutError) const
{
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleTerrainWeights>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::TerrainWeights);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded weightmaps read for surfaces"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded weightmap '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded weightmap '%s' %s"), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->TerrainWeights.IsValid())
	{
		return Fail(FString::Printf(TEXT("uploaded weightmap '%s' is still loading"), *Id));
	}
	return Build->TerrainWeights;
}

UMantleBuiltVehicle* FMantlePlaceAssets::FindVehicle(const FString& Id, FString* OutError) const
{
	return Cast<UMantleBuiltVehicle>(FindObject(Id, EAssetKind::Vehicle, OutError));
}

UMantleBuiltWeapon* FMantlePlaceAssets::FindWeapon(const FString& Id, FString* OutError) const
{
	return Cast<UMantleBuiltWeapon>(FindObject(Id, EAssetKind::Weapon, OutError));
}

UMantleBuiltWheel* FMantlePlaceAssets::FindWheel(const FString& Id, FString* OutError) const
{
	return Cast<UMantleBuiltWheel>(FindObject(Id, EAssetKind::Wheel, OutError));
}

TSharedPtr<const FMantleSoundData> FMantlePlaceAssets::FindSound(const FString& Id, FString* OutError, bool* bOutStillLoading) const
{
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleSoundData>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::Sound);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded sounds"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded sound '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (Build && Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded sound '%s' %s"), *Id, *Build->Error));
	}
	if (!Build || Build->State != EBuildState::Ready)
	{
		// Not resolved yet, or on its way: the builder binds it when it arrives.
		if (bOutStillLoading)
		{
			*bOutStillLoading = true;
		}
		return Fail(FString::Printf(TEXT("uploaded sound '%s' is still loading"), *Id));
	}
	if (!Build->Sound.IsValid())
	{
		return Fail(FString::Printf(TEXT("uploaded sound '%s' has no samples"), *Id));
	}
	return Build->Sound;
}

// ---- Streaming ----------------------------------------------------------------------------------------
// A set made by PrepareStreaming takes the meshes and materials of cells as they are wanted and gives them back when no cell wants them. Who wants what is FMantleCellAssetUse's;
// this is what that means for the records and builds. Everything runs on the game thread, from the caller or from Pump.

uint8 MantleAssetTiers::TierOfHolder(const int64 Holder, const TSet<int32>& UrgentSlots)
{
	const uint32 Cell = static_cast<uint32>(Holder & 0xffffffffll);
	if (Cell >= static_cast<uint32>(FarHolderBase))
	{
		return Last;
	}
	return UrgentSlots.Contains(static_cast<int32>(Holder >> 32)) ? Urgent : Normal;
}

void FMantlePlaceAssets::AcquireEntityAssets(const int64 Holder, const TArray<FMantleEntity>& Entities)
{
	check(IsInGameThread());
	if (!bStreaming)
	{
		return;
	}
	if (CellUse.NeedsOf(Holder))
	{
		// A holder holds once: what it held before goes first.
		ReleaseEntityAssets(Holder);
	}
	TArray<FMantleCellAssetNeed> Needs;
	FMantleCellAssetUse::NeedsOf(Entities, Needs);
	if (!Settings.bRenderAssets)
	{
		Needs.RemoveAll([](const FMantleCellAssetNeed& Need) { return Need.bMaterial; });
	}
	TArray<FMantleCellAssetNeed> Started;
	CellUse.Acquire(Holder, Needs, Started);
	SettleCursors.Remove(Holder);
	const uint8 Tier = MantleAssetTiers::TierOfHolder(Holder, UrgentSlots);
	TGuardValue<uint8> Creating(CreatingTier, Tier);
	StartRecordsFor(Started);
	// Needs another holder asked for first keep their records: a sooner holder hastens them (and what they name) in the download.
	if (Tier < MantleAssetTiers::Last)
	{
		for (const FMantleCellAssetNeed& Need : Needs)
		{
			if (FRecord* Record = Records.Find(RecordKey(Need.Id, Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh, EMantleTextureRole::Color)))
			{
				HastenRecord(*Record, Tier);
			}
		}
	}
}

void FMantlePlaceAssets::HastenRecord(FRecord& Record, const uint8 Tier)
{
	if (Tier >= Record.Tier)
	{
		return;
	}
	Record.Tier = Tier;
	if (Record.Build.IsSet())
	{
		// Its build may be queued: StartFetches puts the queue back in order.
		bFetchOrderStale = true;
	}
	// A mesh is built with its Nanite and Lumen data, and a material with its textures: what it waits for comes as soon as it does.
	if (Record.Kind == EAssetKind::Mesh)
	{
		for (const TMap<FString, TPair<FString, FString>>* Side : { &MeshNanite, &MeshLumen })
		{
			if (const TPair<FString, FString>* Part = Side->Find(Record.Id))
			{
				if (FRecord* PartRecord = Records.Find(Part->Key))
				{
					HastenRecord(*PartRecord, Tier);
				}
			}
		}
	}
	else if (Record.Kind == EAssetKind::Material)
	{
		if (const TArray<FString>* TextureKeys = MaterialTextureKeys.Find(Record.Id))
		{
			for (const FString& TextureKey : *TextureKeys)
			{
				if (FRecord* Texture = Records.Find(TextureKey))
				{
					HastenRecord(*Texture, Tier);
				}
			}
		}
	}
}

uint8 FMantlePlaceAssets::TierOfBuild(const FBuildKey& Key) const
{
	const FBuild* Build = Builds.Find(Key);
	if (!Build)
	{
		return MantleAssetTiers::Normal;
	}
	uint8 Tier = MantleAssetTiers::Last;
	bool bAny = false;
	for (const FString& RecordId : Build->RecordIds)
	{
		// The records are by id; a texture's may be in more than one role.
		for (const EMantleTextureRole Role : { EMantleTextureRole::Color, EMantleTextureRole::Normal, EMantleTextureRole::Data })
		{
			if (const FRecord* Record = Records.Find(RecordKey(RecordId, Key.Kind, Role)))
			{
				Tier = FMath::Min(Tier, Record->Tier);
				bAny = true;
			}
			if (Key.Kind != EAssetKind::Texture)
			{
				break;
			}
		}
	}
	return bAny ? Tier : MantleAssetTiers::Normal;
}

void FMantlePlaceAssets::StartRecordsFor(const TArray<FMantleCellAssetNeed>& Needs)
{
	TArray<FString> NewMeshes;
	for (const FMantleCellAssetNeed& Need : Needs)
	{
		const EAssetKind Kind = Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh;
		const FString Key = RecordKey(Need.Id, Kind, EMantleTextureRole::Color);
		if (!Need.bMaterial && Need.bCollision)
		{
			MeshesNeedingCollision.Add(Need.Id);
		}
		// Wanted again before it was dropped.
		PendingDrops.Remove(Key);
		FRecord* Existing = Records.Find(Key);
		if (!Existing)
		{
			FRecord& Record = EnsureRecord(Need.Id, Kind);
			// A mesh some cell has needed with collision is made with it from the start when it is made again: it is built twice at most.
			Record.bCollision = !Need.bMaterial && (Need.bCollision || MeshesNeedingCollision.Contains(Need.Id));
			if (!Need.bMaterial)
			{
				NewMeshes.Add(Need.Id);
			}
			++StreamAcquired;
			continue;
		}
		if (!Need.bMaterial && Need.bCollision)
		{
			const bool bBuiltWithCollision = Existing->Build.IsSet() && (Existing->Build->Variant & 1) != 0;
			if (!Existing->bResolved)
			{
				// Not answered yet: the answer decides the build's key from this.
				Existing->bCollision = true;
			}
			else if (!bBuiltWithCollision && !Existing->bUpgradeToCollision && !Existing->UpgradeBuild.IsSet() && !Existing->bFailed)
			{
				Existing->bUpgradeToCollision = true;
				Existing->bUpgradeFailed = false;
				PendingUpgrades.Add(Key);
			}
		}
	}
	if (!NewMeshes.IsEmpty())
	{
		if (Settings.bRenderAssets)
		{
			AddLumenRecordsFor(StreamManifestById, NewMeshes);
		}
		if (Settings.bLoadNanite)
		{
			AddNaniteRecordsFor(StreamManifestById, NewMeshes);
		}
	}
}

void FMantlePlaceAssets::ReleaseEntityAssets(const int64 Holder)
{
	check(IsInGameThread());
	if (!bStreaming)
	{
		return;
	}
	TArray<FMantleCellAssetNeed> Ended;
	CellUse.Release(Holder, Ended);
	SettleCursors.Remove(Holder);
	for (const FMantleCellAssetNeed& Need : Ended)
	{
		const FString Key = RecordKey(Need.Id, Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh, EMantleTextureRole::Color);
		const FRecord* Record = Records.Find(Key);
		// The root's own records stay for as long as the place does. Not dropped here: a holder (a far set's twins, a cell) ends dozens of records at once and each drop erases builds,
		// side files and textures, a few milliseconds to tens each (one far set's release was a 355 ms tick, City Sample 2026-11-23). They wait in PendingDrops and go a few a pump
		// inside a time slice (ProcessStreamedRecords); a holder that wants one again before then takes it back (StartRecordsFor).
		if (Record && Record->bStreamed)
		{
			PendingDrops.Add(Key);
		}
	}
}

FMantlePlaceAssets::ENeedState FMantlePlaceAssets::NeedStateOf(const FMantleCellAssetNeed& Need) const
{
	const EAssetKind Kind = Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh;
	const FRecord* Record = Records.Find(RecordKey(Need.Id, Kind, EMantleTextureRole::Color));
	if (!Record)
	{
		return ENeedState::Pending;
	}
	if (Record->bFailed)
	{
		return ENeedState::Failed;
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	const bool bWantsCollision = !Need.bMaterial && Need.bCollision;
	if (bWantsCollision && Record->bUpgradeFailed)
	{
		return ENeedState::Failed;
	}
	if (!Build || (bWantsCollision && (Record->bUpgradeToCollision || Record->UpgradeBuild.IsSet())))
	{
		return ENeedState::Pending;
	}
	if (Build->State == EBuildState::Failed)
	{
		return ENeedState::Failed;
	}
	if (Build->State != EBuildState::Ready || !Build->Object)
	{
		return ENeedState::Pending;
	}
	if (Need.bMaterial)
	{
		// #189: a material something near wants at full detail waits for its full textures (the join's near cells come up sharp); a far one is ready on its low ones.
		for (const FString& TextureKey : Build->TextureRecords)
		{
			const FRecord* Texture = TextureKey.IsEmpty() ? nullptr : Records.Find(TextureKey);
			const FBuild* Full = Texture && Texture->bWantFull && Texture->FullBuild.IsSet() ? Builds.Find(Texture->FullBuild.GetValue()) : nullptr;
			if (Full && !Full->IsTerminal())
			{
				return ENeedState::Pending;
			}
		}
	}
	return ENeedState::Ready;
}

FMantlePlaceAssets::FHolderAssets FMantlePlaceAssets::GetHolderAssets(const int64 Holder) const
{
	FHolderAssets Out;
	const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Holder);
	if (!Needs)
	{
		return Out;
	}
	for (const FMantleCellAssetNeed& Need : *Needs)
	{
		switch (NeedStateOf(Need))
		{
		case ENeedState::Pending:
			Out.PendingIds.Add(Need.Id);
			break;
		case ENeedState::Failed:
			Out.FailedIds.Add(Need.Id);
			break;
		default:
			break;
		}
	}
	return Out;
}

bool FMantlePlaceAssets::IsHolderSettled(const int64 Holder) const
{
	const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Holder);
	if (!Needs)
	{
		return true;
	}
	// From where it stopped last time: the needs before it were ready or failed then.
	int32& Cursor = SettleCursors.FindOrAdd(Holder, 0);
	if (Cursor > Needs->Num())
	{
		Cursor = 0;
	}
	for (; Cursor < Needs->Num(); ++Cursor)
	{
		++SettleLookups;
		if (NeedStateOf((*Needs)[Cursor]) == ENeedState::Pending)
		{
			return false;
		}
	}
	// At the end: one look at all of them, as GetHolderAssets does (a need passed earlier may be pending again).
	for (int32 At = 0; At < Needs->Num(); ++At)
	{
		++SettleLookups;
		if (NeedStateOf((*Needs)[At]) == ENeedState::Pending)
		{
			Cursor = At;
			return false;
		}
	}
	return true;
}

FMantlePlaceAssets::FStreamedCounts FMantlePlaceAssets::GetStreamedCounts() const
{
	FStreamedCounts Counts;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		switch (Pair.Value.Kind)
		{
		case EAssetKind::Mesh: ++Counts.Meshes; break;
		case EAssetKind::Material: ++Counts.Materials; break;
		case EAssetKind::Texture: ++Counts.Textures; break;
		case EAssetKind::Nanite: ++Counts.NaniteFiles; break;
		default: break;
		}
	}
	Counts.WantedMeshes = CellUse.DistinctMeshes();
	Counts.WantedMaterials = CellUse.DistinctMaterials();
	Counts.Holders = CellUse.HolderCount();
	Counts.DropsWaiting = PendingDrops.Num() + PendingUpgrades.Num();
	Counts.Acquired = StreamAcquired;
	Counts.Dropped = StreamDropped;
	Counts.Pumps = StreamPumps;
	Counts.PumpSeconds = StreamPumpSeconds;
	Counts.WorstPumpSeconds = StreamWorstPumpSeconds;
	Counts.NaniteFilesBuilt = NaniteFilesBuiltCount;
	Counts.NaniteFileMisses = NaniteFileMisses;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FBuild* Build = Pair.Value.Build.IsSet() ? Builds.Find(Pair.Value.Build.GetValue()) : nullptr;
		Counts.NaniteInFlight += (Pair.Value.Kind == EAssetKind::Nanite && !Pair.Value.bFailed && (!Build || !Build->IsTerminal())) ? 1 : 0;
		Counts.UpgradesInFlight += Pair.Value.UpgradeBuild.IsSet() ? 1 : 0;
		Counts.LowTextures += Pair.Value.bLowTexture ? 1 : 0;
		Counts.FullTexturesWanted += Pair.Value.bWantFull ? 1 : 0;
		Counts.FullTexturesShown += Pair.Value.bFullShown ? 1 : 0;
	}
	return Counts;
}

FString FMantlePlaceAssets::DescribeStreamedRecords() const
{
	FString Out;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
		Out += FString::Printf(TEXT("[%s %s streamed=%d state=%d named=%d] "), KindName(Record.Kind), *Record.Id.Right(4), Record.bStreamed ? 1 : 0, Build ? static_cast<int32>(Build->State) : -1,
			IsRecordNamed(Pair.Key) ? 1 : 0);
	}
	return Out;
}

EMantleLiveAssetState FMantlePlaceAssets::OnDemandStateOf(const FString& Id, const EAssetKind Kind)
{
	if (!bStreaming || !bCompleted)
	{
		return EMantleLiveAssetState::NotPrepared;
	}
	const FMantleAssetRef* const* Entry = StreamManifestById.Find(Id);
	if (!Entry || !IsUploadedId(Id))
	{
		return EMantleLiveAssetState::NotPrepared;
	}
	const bool bMesh = Kind == EAssetKind::Mesh && (*Entry)->Kind == EMantleAssetKind::StaticMesh;
	const bool bMaterial = Kind == EAssetKind::Material && (*Entry)->Kind == EMantleAssetKind::Material && Settings.bRenderAssets;
	if (!bMesh && !bMaterial)
	{
		return EMantleLiveAssetState::NotPrepared;
	}
	// A script may spawn a mesh with collision on (the default), so it is built with it; the demand is never given back while the place stands.
	FMantleCellAssetNeed Need;
	Need.Id = Id;
	Need.bMaterial = bMaterial;
	Need.bCollision = bMesh;
	TArray<FMantleCellAssetNeed> Needs;
	Needs.Add(Need);
	TArray<FMantleCellAssetNeed> Started;
	CellUse.Acquire(NextScriptHolder--, Needs, Started);
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS on demand: a script asked for %s %s, which no cell has loaded: fetching it"), KindName(Kind), *Id);
	StartRecordsFor(Started);
	return EMantleLiveAssetState::Loading;
}

bool FMantlePlaceAssets::IsRecordNamed(const FString& Key) const
{
	for (const TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		for (const FString& Name : Pair.Value.TextureRecords)
		{
			if (Name == Key)
			{
				return true;
			}
		}
		if (Pair.Value.PartRecords.Contains(Key))
		{
			return true;
		}
	}
	for (const TPair<FString, TPair<FString, FString>>& Pair : MeshNanite)
	{
		if (Pair.Value.Key == Key)
		{
			return true;
		}
	}
	for (const TPair<FString, TPair<FString, FString>>& Pair : MeshLumen)
	{
		if (Pair.Value.Key == Key)
		{
			return true;
		}
	}
	return false;
}

void FMantlePlaceAssets::EraseBuild(const FBuildKey& Key)
{
	FBuild* Build = Builds.Find(Key);
	if (!Build)
	{
		return;
	}
	if (Build->RequestId != 0)
	{
		Store->Cancel(Build->RequestId);
		Build->RequestId = 0;
	}
	if (Build->bPinned)
	{
		Store->Unpin(Build->Key.Hash);
		Build->bPinned = false;
	}
	ReleaseNaniteFile(*Build);
	ReleasePending(*Build);
	NaniteRootPagesAttached -= Build->NaniteRootPages;
	Build->NaniteRootPages = 0;
	HeldTextureBytes -= Build->TextureBytes;
	Build->TextureBytes = 0;
	FetchQueue.RemoveSingle(Key);
	SoundFetchQueue.RemoveSingle(Key);
	DecodeQueue.RemoveSingle(Key);
	BuildQueue.RemoveSingle(Key);
	WaitingMaterials.RemoveSingle(Key);
	if (Key.Kind == EAssetKind::Material)
	{
		for (const FString& TextureKey : Build->TextureRecords)
		{
			if (TArray<TPair<FBuildKey, int32>>* Users = TextureUsers.Find(TextureKey))
			{
				Users->RemoveAll([&Key](const TPair<FBuildKey, int32>& User) { return User.Key == Key; });
				if (Users->IsEmpty())
				{
					TextureUsers.Remove(TextureKey);
				}
			}
		}
	}
	Builds.Remove(Key);
}

void FMantlePlaceAssets::DropDependentRecord(const FString& Key, const bool bForce)
{
	const FRecord* Dependent = Records.Find(Key);
	if (!Dependent || (!Dependent->bStreamed && !bForce) || (IsRecordNamed(Key) && !bForce))
	{
		return;
	}
	if (bForce)
	{
		// The first build of a mesh made again still names its Nanite file; the file is gone and the second build must read it afresh.
		ForcedDrops.Add(Key);
	}
	if (!DropRecord(Key))
	{
		if (bForce)
		{
			// The record is still being fetched: that fetch is the one the second build waits for, so it is neither dropped now nor later when it is done.
			ForcedDrops.Remove(Key);
		}
		else
		{
			PendingDrops.Add(Key);
		}
	}
}

bool FMantlePlaceAssets::DropRecord(const FString& Key)
{
	FRecord* Record = Records.Find(Key);
	if (!Record)
	{
		return true;
	}
	const EAssetKind Kind = Record->Kind;
	const bool bMeshOrMaterial = Kind == EAssetKind::Mesh || Kind == EAssetKind::Material;
	// Wanted again, or named again by a build that came after: nothing to drop.
	if (bMeshOrMaterial ? CellUse.Users(Record->Id, Kind == EAssetKind::Material) > 0 : (!ForcedDrops.Contains(Key) && IsRecordNamed(Key)))
	{
		ForcedDrops.Remove(Key);
		return true;
	}
	if (Record->bResolving)
	{
		return false;
	}
	const TOptional<FBuildKey> BuildKey = Record->Build;
	FBuild* Build = BuildKey.IsSet() ? Builds.Find(BuildKey.GetValue()) : nullptr;
	if (Build && !Build->IsTerminal())
	{
		return false;
	}
	const FBuild* UpgradeBuild = Record->UpgradeBuild.IsSet() ? Builds.Find(Record->UpgradeBuild.GetValue()) : nullptr;
	if (UpgradeBuild && !UpgradeBuild->IsTerminal())
	{
		return false;
	}
	const FBuild* FullTextureBuild = Record->FullBuild.IsSet() ? Builds.Find(Record->FullBuild.GetValue()) : nullptr;
	if (FullTextureBuild && !FullTextureBuild->IsTerminal())
	{
		return false;
	}
	const FString Id = Record->Id;
	// #189: a texture's full build goes with it (nothing names the record any more, so no material draws it).
	if (Record->FullBuild.IsSet())
	{
		const FBuildKey FullKey = Record->FullBuild.GetValue();
		Record->FullBuild.Reset();
		if (FBuild* Full = Builds.Find(FullKey))
		{
			Full->RecordIds.Remove(Id);
			if (Full->RecordIds.IsEmpty())
			{
				EraseBuild(FullKey);
			}
		}
		Record = Records.Find(Key);
		if (!Record)
		{
			return true;
		}
	}
	// What hangs on the record: a mesh's side files, a material's textures.
	TArray<FString> Dependents;
	if (Record->UpgradeBuild.IsSet())
	{
		const FBuildKey UpgradeKey = Record->UpgradeBuild.GetValue();
		if (FBuild* Second = Builds.Find(UpgradeKey))
		{
			Second->RecordIds.Remove(Id);
			if (Second->RecordIds.IsEmpty())
			{
				// The build with collision names the side files of the id that made it; they go with it unless something else names them.
				if (!Second->NaniteRecord.IsEmpty())
				{
					Dependents.AddUnique(Second->NaniteRecord);
				}
				if (!Second->LumenRecord.IsEmpty())
				{
					Dependents.AddUnique(Second->LumenRecord);
				}
				EraseBuild(UpgradeKey);
			}
		}
	}
	if (Kind == EAssetKind::Mesh)
	{
		if (const TPair<FString, FString>* Lumen = MeshLumen.Find(Id))
		{
			Dependents.Add(Lumen->Key);
		}
		if (const TPair<FString, FString>* Nanite = MeshNanite.Find(Id))
		{
			Dependents.Add(Nanite->Key);
		}
		MeshLumen.Remove(Id);
		MeshNanite.Remove(Id);
		// Two ids with the same bytes share one build, which names the side files of the id that made it: they go when the build does (not before another still names them).
		if (Build)
		{
			if (!Build->NaniteRecord.IsEmpty())
			{
				Dependents.AddUnique(Build->NaniteRecord);
			}
			if (!Build->LumenRecord.IsEmpty())
			{
				Dependents.AddUnique(Build->LumenRecord);
			}
		}
	}
	else if (Kind == EAssetKind::Material)
	{
		if (Build)
		{
			for (const FString& Texture : Build->TextureRecords)
			{
				if (!Texture.IsEmpty())
				{
					Dependents.Add(Texture);
				}
			}
		}
		// The textures its answer from the API started, which a material that failed before its document was read never named in its build.
		TArray<FString> Started;
		if (MaterialTextureKeys.RemoveAndCopyValue(Id, Started))
		{
			for (const FString& Texture : Started)
			{
				Dependents.AddUnique(Texture);
			}
		}
	}
	ForcedDrops.Remove(Key);
	Records.Remove(Key);
	if (Build)
	{
		Build->RecordIds.Remove(Id);
		if (Build->RecordIds.IsEmpty())
		{
			EraseBuild(BuildKey.GetValue());
		}
	}
	ResolvedCache.Remove(Id);
	PendingUpgrades.Remove(Key);
	StreamDropped += bMeshOrMaterial ? 1 : 0;
	for (const FString& Dependent : Dependents)
	{
		DropDependentRecord(Dependent, /*bForce*/ false);
	}
	return true;
}

bool FMantlePlaceAssets::UpgradeToCollision(FRecord& Record)
{
	if (Record.bResolving)
	{
		return false;
	}
	const TOptional<FBuildKey> OldKey = Record.Build;
	FBuild* Build = OldKey.IsSet() ? Builds.Find(OldKey.GetValue()) : nullptr;
	if (Build && !Build->IsTerminal())
	{
		return false;
	}
	const FString Id = Record.Id;
	const FString Key = RecordKey(Id, EAssetKind::Mesh, EMantleTextureRole::Color);
	Record.bCollision = true;
	Record.bUpgradeToCollision = false;
	const FMantleUploadedAsset* Cached = ResolvedCache.Find(Id);
	if (!Build || !Cached)
	{
		// Nothing built to keep, or nothing known to build from: the next resolve and build take it with collision.
		if (Build)
		{
			Record.bUpgradeFailed = true;
			UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL mesh %s: needed with collision, but its answer from the API is no longer known"), *Id);
		}
		return true;
	}
	// The mesh is built again, with its side files read again: the files of the first build are gone. The record keeps answering with the first build until the second is ready.
	TArray<FString> Dependents;
	if (const TPair<FString, FString>* Lumen = MeshLumen.Find(Id))
	{
		Dependents.Add(Lumen->Key);
	}
	if (const TPair<FString, FString>* Nanite = MeshNanite.Find(Id))
	{
		Dependents.Add(Nanite->Key);
	}
	MeshLumen.Remove(Id);
	MeshNanite.Remove(Id);
	for (const FString& Dependent : Dependents)
	{
		DropDependentRecord(Dependent, /*bForce*/ true);
	}
	TArray<FString> One;
	One.Add(Id);
	if (Settings.bRenderAssets)
	{
		AddLumenRecordsFor(StreamManifestById, One);
	}
	if (Settings.bLoadNanite)
	{
		AddNaniteRecordsFor(StreamManifestById, One);
	}
	FRecord* Again = Records.Find(Key);
	if (!Again)
	{
		return true;
	}
	const FMantleUploadedAsset Asset = *Cached;
	Again->Build.Reset();
	Again->bResolved = false;
	ApplyResolved(*Again, Asset);
	Again = Records.Find(Key);
	if (Again)
	{
		const TOptional<FBuildKey> NewKey = Again->Build;
		Again->Build = OldKey;
		Again->bResolved = true;
		Again->UpgradeBuild = NewKey;
	}
	return true;
}

bool FMantlePlaceAssets::FinishUpgrade(FRecord& Record)
{
	if (!Record.UpgradeBuild.IsSet())
	{
		return true;
	}
	const FBuildKey NewKey = Record.UpgradeBuild.GetValue();
	const FBuild* NewBuild = Builds.Find(NewKey);
	if (NewBuild && !NewBuild->IsTerminal())
	{
		return false;
	}
	const FString Id = Record.Id;
	const TOptional<FBuildKey> OldKey = Record.Build;
	if (NewBuild && NewBuild->State == EBuildState::Ready)
	{
		Record.Build = NewKey;
		if (OldKey.IsSet() && !(OldKey.GetValue() == NewKey))
		{
			if (FBuild* Old = Builds.Find(OldKey.GetValue()))
			{
				Old->RecordIds.Remove(Id);
				if (Old->RecordIds.IsEmpty())
				{
					const FString OldNanite = Old->NaniteRecord;
					const FString OldLumen = Old->LumenRecord;
					EraseBuild(OldKey.GetValue());
					// The first build's side-file records go with it unless the second names them.
					for (const FString& Side : { OldNanite, OldLumen })
					{
						if (!Side.IsEmpty())
						{
							DropDependentRecord(Side, /*bForce*/ false);
						}
					}
				}
			}
		}
	}
	else
	{
		// The first build stays; a user that needs collision is told the mesh failed (the reason is in the FAIL line the build logged).
		Record.bUpgradeFailed = true;
		if (FBuild* Second = Builds.Find(NewKey))
		{
			Second->RecordIds.Remove(Id);
			if (Second->RecordIds.IsEmpty())
			{
				const FString SecondNanite = Second->NaniteRecord;
				const FString SecondLumen = Second->LumenRecord;
				EraseBuild(NewKey);
				for (const FString& Side : { SecondNanite, SecondLumen })
				{
					if (!Side.IsEmpty())
					{
						DropDependentRecord(Side, /*bForce*/ false);
					}
				}
			}
		}
	}
	Record.UpgradeBuild.Reset();
	return true;
}

void FMantlePlaceAssets::SetTextureDetailReach(const double NearCm)
{
	const double Reach = FMath::Clamp(NearCm, 0.0, FullTextureNearCm);
	if (Reach != TextureNearCm)
	{
		TextureNearCm = Reach;
		// Looked at again on the next tick, not half a second later: a shorter reach is memory to give back.
		NextTextureDetailSeconds = 0.0;
	}
}

void FMantlePlaceAssets::UpdateTextureDetail()
{
	if (!bStreaming || !bCompleted || !TextureView.IsSet())
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_TextureDetail);
	const double Now = FPlatformTime::Seconds();
	if (!TextureDetailPass.bRunning && Now < NextTextureDetailSeconds)
	{
		return;
	}
	const double Deadline = Now + TextureDetailSliceSeconds;
	FTextureDetailPass& Pass = TextureDetailPass;
	if (!Pass.bRunning)
	{
		NextTextureDetailSeconds = Now + 0.5;
		Pass.bRunning = true;
		Pass.View = TextureView.GetValue();
		CellUse.GetHeld().GenerateKeyArray(Pass.Holders);
		Pass.Holder = Pass.Need = Pass.Record = 0;
		Pass.MaterialDistanceSq.Reset();
	}

	// How near each material's users stand: the nearest of its needs' bounds over every holder (a far set's needs carry none, so it never asks for full detail).
	// A holder that went since the pass began is passed over.
	for (; Pass.Holder < Pass.Holders.Num(); ++Pass.Holder, Pass.Need = 0)
	{
		const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Pass.Holders[Pass.Holder]);
		while (Needs && Pass.Need < Needs->Num())
		{
			const FMantleCellAssetNeed& Need = (*Needs)[Pass.Need++];
			if (Need.bMaterial && Need.Bounds.IsValid)
			{
				const double DistanceSq = Need.Bounds.ComputeSquaredDistanceToPoint(Pass.View);
				double& Nearest = Pass.MaterialDistanceSq.FindOrAdd(Need.Id, TNumericLimits<double>::Max());
				Nearest = FMath::Min(Nearest, DistanceSq);
			}
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return;
			}
		}
	}

	// Each low texture: wanted at full size within FullTextureNearCm, kept until past FullTextureFarCm (walking along the edge does not swap back and forth).
	// By index, so records may come and go between two slices: one that lands behind the index is seen by the next pass.
	while (Pass.Record < Records.GetMaxIndex())
	{
		const FSetElementId Id = FSetElementId::FromInteger(Pass.Record++);
		if (Records.IsValidId(Id))
		{
			const TPair<FString, FRecord>& Pair = Records.Get(Id);
			// A record that turned out whole (cut on the client, and already 512 or smaller) lets go of a full build it was given before that was known.
			if ((Pair.Value.bLowTexture || Pair.Value.FullBuild.IsSet()) && !Pair.Value.bFailed)
			{
				UpdateTextureDetailOf(FString(Pair.Key));
			}
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			return;
		}
	}
	Pass.bRunning = false;
}

double FMantlePlaceAssets::TextureDistanceSq(const FString& TextureKey) const
{
	double Nearest = TNumericLimits<double>::Max();
	if (const TArray<TPair<FBuildKey, int32>>* Users = TextureUsers.Find(TextureKey))
	{
		for (const TPair<FBuildKey, int32>& User : *Users)
		{
			if (const FBuild* Material = Builds.Find(User.Key))
			{
				// Ids with the same bytes share one build: the nearest user of any of them counts.
				for (const FString& MaterialId : Material->RecordIds)
				{
					if (const double* Found = TextureDetailPass.MaterialDistanceSq.Find(MaterialId))
					{
						Nearest = FMath::Min(Nearest, *Found);
					}
				}
			}
		}
	}
	return Nearest;
}

void FMantlePlaceAssets::UpdateTextureDetailOf(const FString& Key)
{
	FRecord* Record = Records.Find(Key);
	if (!Record)
	{
		return;
	}
	const double DistanceSq = TextureDistanceSq(Key);
	const double Edge = Record->bWantFull ? TextureNearCm * (FullTextureFarCm / FullTextureNearCm) : TextureNearCm;
	Record->bWantFull = Record->bLowTexture && !Record->bFullFailed && DistanceSq <= Edge * Edge;

	const FBuild* Full = Record->FullBuild.IsSet() ? Builds.Find(Record->FullBuild.GetValue()) : nullptr;
	if (Record->FullBuild.IsSet() && !Full)
	{
		// The full build was taken away under it (a download that answered 403 or 404 is let go): stay low.
		Record->FullBuild.Reset();
		Record->bFullShown = false;
		Record->bFullFailed = true;
		Record->bWantFull = false;
		return;
	}
	if (Full && Full->State == EBuildState::Failed)
	{
		Record->bFullFailed = true;
		Record->bWantFull = false;
	}
	if (Record->bWantFull)
	{
		if (!Record->FullBuild.IsSet())
		{
			if (!StartFullTexture(*Record))
			{
				if (FRecord* Again = Records.Find(Key))
				{
					Again->bFullFailed = true;
					Again->bWantFull = false;
				}
			}
			return;
		}
		if (!Record->bFullShown && Full && Full->State == EBuildState::Ready && Full->Object)
		{
			ShowTextureDetail(Key, *Record, /*bFull*/ true);
			Record->bFullShown = true;
		}
	}
	else if (Record->FullBuild.IsSet())
	{
		StopFullTexture(*Record);
	}
}

bool FMantlePlaceAssets::StartFullTexture(FRecord& Record)
{
	const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id);
	FMantleContentHash Hash;
	if (!Cached || Cached->Url.IsEmpty() || !FMantleContentHash::Parse(Cached->CookedHash, Hash))
	{
		return false;
	}
	const FString Key = RecordKey(Record.Id, EAssetKind::Texture, Record.Role);
	const FMantleUploadedAsset Answer = *Cached;
	const TOptional<FBuildKey> LowKey = Record.Build;
	// ApplyResolved makes the build (shared with another record of the same bytes and role, or reused from an earlier set) and points Build at it; Build goes back to the low one.
	Record.bFullPass = true;
	Record.Build.Reset();
	Record.bResolved = false;
	ApplyResolved(Record, Answer);
	FRecord* Again = Records.Find(Key);
	if (!Again)
	{
		return false;
	}
	Again->bFullPass = false;
	const TOptional<FBuildKey> FullKey = Again->Build;
	Again->Build = LowKey;
	Again->bResolved = true;
	if (!FullKey.IsSet() || Again->bFailed)
	{
		return false;
	}
	Again->FullBuild = FullKey;
	Again->bFullShown = false;
	UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS texture %s: full detail wanted (something within %.0f m)"), *Again->Id, TextureNearCm / 100.0);
	return true;
}

bool FMantlePlaceAssets::StopFullTexture(FRecord& Record)
{
	if (!Record.FullBuild.IsSet())
	{
		return true;
	}
	const FBuildKey FullKey = Record.FullBuild.GetValue();
	FBuild* Full = Builds.Find(FullKey);
	if (Full && !Full->IsTerminal())
	{
		return false;
	}
	const FString Key = RecordKey(Record.Id, EAssetKind::Texture, Record.Role);
	if (Record.bFullShown || Full)
	{
		// Every material that draws the full texture goes back to the low one, so the full one can be collected.
		ShowTextureDetail(Key, Record, /*bFull*/ false);
	}
	Record.bFullShown = false;
	Record.FullBuild.Reset();
	if (Full)
	{
		Full->RecordIds.Remove(Record.Id);
		if (Full->RecordIds.IsEmpty())
		{
			EraseBuild(FullKey);
		}
	}
	return true;
}

void FMantlePlaceAssets::ShowTextureDetail(const FString& Key, const FRecord& Record, const bool bFull)
{
	const FBuild* Low = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
	const FBuild* Full = Record.FullBuild.IsSet() ? Builds.Find(Record.FullBuild.GetValue()) : nullptr;
	UTexture* LowTexture = Low && Low->State == EBuildState::Ready ? Cast<UTexture>(Low->Object.Get()) : nullptr;
	UTexture* FullTexture = Full && Full->State == EBuildState::Ready ? Cast<UTexture>(Full->Object.Get()) : nullptr;
	if (!LowTexture || !FullTexture)
	{
		return;
	}
	const TArray<TPair<FBuildKey, int32>>* Users = TextureUsers.Find(Key);
	if (!Users)
	{
		return;
	}
	for (const TPair<FBuildKey, int32>& User : *Users)
	{
		const FBuild* Material = Builds.Find(User.Key);
		UMaterialInstanceDynamic* Instance = Material && Material->State == EBuildState::Ready ? Cast<UMaterialInstanceDynamic>(Material->Object.Get()) : nullptr;
		if (Instance)
		{
			FMantlePlaceMaterials::SwapSlotTexture(Instance, User.Value, bFull ? LowTexture : FullTexture, bFull ? FullTexture : LowTexture);
		}
	}
}

void FMantlePlaceAssets::ProcessStreamedRecords()
{
	if (!bStreaming || !bCompleted)
	{
		return;
	}
	if (!PendingDrops.IsEmpty())
	{
		// Inside a time slice, at least one a pump (a record whose build is still in flight stays and costs nothing, so a stuck one never holds the rest up).
		const double DropDeadline = FPlatformTime::Seconds() + MantlePlaceAssetsPrivate::DropSliceSeconds;
		bool bDroppedOne = false;
		for (const FString& Key : PendingDrops.Array())
		{
			if (bDroppedOne && FPlatformTime::Seconds() >= DropDeadline)
			{
				break;
			}
			if (DropRecord(Key))
			{
				PendingDrops.Remove(Key);
				bDroppedOne = true;
			}
		}
	}
	if (!PendingUpgrades.IsEmpty())
	{
		for (const FString& Key : PendingUpgrades.Array())
		{
			FRecord* Record = Records.Find(Key);
			if (!Record)
			{
				PendingUpgrades.Remove(Key);
				continue;
			}
			if (!Record->UpgradeBuild.IsSet())
			{
				if (!Record->bUpgradeToCollision)
				{
					PendingUpgrades.Remove(Key);
					continue;
				}
				if (!UpgradeToCollision(*Record))
				{
					continue;
				}
				Record = Records.Find(Key);
			}
			if (!Record || !Record->UpgradeBuild.IsSet() || FinishUpgrade(*Record))
			{
				PendingUpgrades.Remove(Key);
			}
		}
	}
}
