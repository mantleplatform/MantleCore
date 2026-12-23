// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"

#include "MantlePlaceAssetsCoverage.h"
#include "MantlePlaceAssetLoaderShared.h"
#include "MantlePlaceStorage.h"
#include "MantleTerrainSurface.h"

namespace MantlePlaceAssetsPrivate
{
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

	void ForEachEntityAssetUse(
		const FMantleEntity& Entity, const bool bScatterOnTerrain, const TFunctionRef<void(const FPlaceAssetUse&)> Visit)
	{
		auto Emit = [&Visit](const FString& Id, const EPlaceAssetUse Kind, const bool bDrawnOnly,
			const EMantleTextureRole Role = EMantleTextureRole::Color) -> void
		{
			if (FMantlePlaceAssets::IsUploadedId(Id))
			{
				Visit(FPlaceAssetUse{ Id, Kind, Role, bDrawnOnly });
			}
		};
		auto EmitMesh = [&Visit](const FString& Id, const bool bSolid, const bool bDrawnOnly)
		{
			if (FMantlePlaceAssets::IsUploadedId(Id))
			{
				FPlaceAssetUse Use{ Id, EPlaceAssetUse::Mesh, EMantleTextureRole::Color, bDrawnOnly };
				Use.bSolid = bSolid;
				Visit(Use);
			}
		};
		// Drawn only, but a dedicated server still runs Prepare for a place that has one, as it always has.
		auto EmitServerHeld = [&Visit](const FString& Id, const EPlaceAssetUse Kind,
			const EMantleTextureRole Role = EMantleTextureRole::Color)
		{
			if (FMantlePlaceAssets::IsUploadedId(Id))
			{
				FPlaceAssetUse Use{ Id, Kind, Role, /*bDrawnOnly*/ true };
				Use.bHoldsServerLoad = true;
				Visit(Use);
			}
		};

		// A SkeletalMesh's mesh, materials and clip: nothing is drawn on a dedicated server, but a clip's length is
		// wanted everywhere (script API 1.113, ClipEnded), so a server reads its header.
		if (const FMantleSkeletalMeshProps* Skeletal = Entity.Props.TryGet<FMantleSkeletalMeshProps>())
		{
			Emit(Skeletal->Mesh, EPlaceAssetUse::SkeletalMesh, true);
			Emit(Skeletal->Clip, EPlaceAssetUse::AnimClip, false);
			for (const FString& Material : Skeletal->Materials)
			{
				Emit(Material, EPlaceAssetUse::Material, true);
			}
			return;
		}
		// A VehicleSpawn's vehicle: built on every machine, a dedicated server for its physics.
		if (const FMantleVehicleSpawnProps* Spawn = Entity.Props.TryGet<FMantleVehicleSpawnProps>())
		{
			Emit(Spawn->Vehicle, EPlaceAssetUse::Vehicle, false);
			return;
		}
		// A WeaponSpawn's weapon: read on every machine, a dedicated server for the definition it grants.
		if (const FMantleWeaponSpawnProps* WeaponSpawn = Entity.Props.TryGet<FMantleWeaponSpawnProps>())
		{
			Emit(WeaponSpawn->Weapon, EPlaceAssetUse::Weapon, false);
			return;
		}
		// A SoundEmitter's uploaded sound: nothing is heard on a dedicated server.
		if (const FMantleSoundEmitterProps* Emitter = Entity.Props.TryGet<FMantleSoundEmitterProps>())
		{
			if (FMantlePlaceAssets::IsUploadedSoundId(Emitter->Sound))
			{
				Emit(Emitter->Sound, EPlaceAssetUse::Sound, true);
			}
			return;
		}
		// A Decal's textures, each in the role the decal reads it with. Nothing renders on a
		// dedicated server, which keeps the decal entity and loads neither.
		if (const FMantleDecalProps* Decal = Entity.Props.TryGet<FMantleDecalProps>())
		{
			EmitServerHeld(Decal->BaseColor, EPlaceAssetUse::Texture, EMantleTextureRole::Color);
			EmitServerHeld(Decal->Normal, EPlaceAssetUse::Texture, EMantleTextureRole::Normal);
			return;
		}
		// A sprites Effect's texture, read as a decal's base color is.
		if (const FMantleEffectProps* Effect = Entity.Props.TryGet<FMantleEffectProps>())
		{
			EmitServerHeld(Effect->TextureId, EPlaceAssetUse::Texture);
			return;
		}
		// A Scatter's meshes and materials: drawn only, so a dedicated server, which builds no
		// scatter, takes none of them. No collision is built for its meshes.
		if (const FMantleScatterParams* Scatter = Entity.Props.TryGet<FMantleScatterParams>())
		{
			for (const FMantleScatterMesh& Mesh : Scatter->Meshes)
			{
				EmitMesh(Mesh.MeshId, false, true);
				for (const FString& Material : Mesh.Materials)
				{
					Emit(Material, EPlaceAssetUse::Material, true);
				}
			}
			return;
		}
		// A VoxelWorld: its blocks everywhere (a dedicated server builds collision from them), its tiles only where
		// something renders. Both are kept as downloaded; the voxel world reads them.
		if (const FMantleVoxelWorldProps* Voxel = Entity.Props.TryGet<FMantleVoxelWorldProps>())
		{
			Emit(Voxel->World, EPlaceAssetUse::VoxelWorld, false);
			for (const FString& Tile : Voxel->TileTextures())
			{
				Emit(Tile, EPlaceAssetUse::VoxelTile, true);
			}
			return;
		}
		// A Terrain: its heightfield everywhere (a dedicated server builds the terrain's
		// collision from it); its weightmaps (the second holds layers 4 to 7), read as linear data,
		// and its layers' materials only where something renders.
		if (const FMantleTerrainProps* Terrain = Entity.Props.TryGet<FMantleTerrainProps>())
		{
			Emit(Terrain->Heightfield, EPlaceAssetUse::Heightfield, false);
			Emit(Terrain->Weightmap, EPlaceAssetUse::Weightmap, true);
			Emit(Terrain->Weightmap2, EPlaceAssetUse::Weightmap, true);
			if (bScatterOnTerrain)
			{
				Emit(Terrain->Weightmap, EPlaceAssetUse::TerrainPixels, false);
				Emit(Terrain->Weightmap2, EPlaceAssetUse::TerrainPixels, false);
			}
			// The hole mask, on every net mode: a server cuts the holes out of its collision too. Its pixels are kept
			// (the red channel is read), as a grass map's are.
			Emit(Terrain->Holes, EPlaceAssetUse::TerrainPixels, false);
			// The same weightmap's heaviest layers, on every net mode (a server resolves bullet
			// hits too), when a layer names a surface for them to pick between.
			if (FMantlePlaceAssets::IsUploadedId(Terrain->Weightmap) && UMantleTerrainSurfaceComponent::NeedsWeights(*Terrain))
			{
				Emit(Terrain->Weightmap, EPlaceAssetUse::TerrainWeights, false);
				// Layers 4 to 7: weighed against the first map's, so a hit on one of them names its surface.
				Emit(Terrain->Weightmap2, EPlaceAssetUse::TerrainWeights, false);
			}
			for (const FMantleTerrainLayer& Layer : Terrain->Layers)
			{
				Emit(Layer.Material, EPlaceAssetUse::Material, true);
			}
			// Its grass: meshes and materials like a Scatter's, no collision, and each grass map read on
			// the CPU with its pixels kept. Drawn only, so a dedicated server takes none of them.
			for (const FMantleTerrainGrass& Grass : Terrain->Grass)
			{
				Emit(Grass.Map, EPlaceAssetUse::TerrainPixels, true);
				EmitMesh(Grass.Mesh, false, true);
				for (const FString& Material : Grass.Materials)
				{
					Emit(Material, EPlaceAssetUse::Material, true);
				}
			}
			return;
		}
		// A custom WaterBody's surface mesh, on every machine: its collision is the water's.
		if (const FMantleWaterBodyProps* Water = Entity.Props.TryGet<FMantleWaterBodyProps>())
		{
			EmitMesh(Water->MeshId, Water->bCollision, false);
			return;
		}
		// A StaticMesh's, or an InstancedMesh's, mesh and materials.
		if (const FMantleStaticMeshProps* Props = MantleMeshPropsOf(Entity))
		{
			EmitMesh(Props->Mesh, Props->Collision != EMantleCollision::None, false);
			// A collision-only mesh draws nothing, so none of its materials is taken.
			if (Props->bVisible)
			{
				for (const FString& Material : Props->Materials)
				{
					EmitServerHeld(Material, EPlaceAssetUse::Material);
				}
			}
		}
	}

	bool PlaceHasUploadedAssets(const FMantlePlace& Place, const bool bRenderAssets)
	{
		// Entities, and the manifest's sounds: the manifest also lists things nothing in the world
		// builds (the official places' uploaded thumbnails), which must not turn a place with none into
		// an asynchronous load, but a sound it lists is one scripts may play (Sounds:Play) even
		// when no emitter uses it. A dedicated server never hears a sound, so an uploaded one
		// needs no preparing there.
		if (bRenderAssets)
		{
			for (const FMantleAssetRef& Asset : Place.Assets)
			{
				if (Asset.Kind == EMantleAssetKind::Sound && FMantlePlaceAssets::IsUploadedId(Asset.Id))
				{
					return true;
				}
			}
			// Item 5: an image a UI document shows, which Start takes where anything draws.
			for (const FMantleUIDocument& Document : Place.UIDocuments)
			{
				if (Document.IsImage() && FMantlePlaceAssets::IsUploadedId(Document.Asset))
				{
					return true;
				}
			}
		}
		// A vehicle or weapon the manifest lists is prepared even when nothing parks it: a script may spawn it.
		for (const FMantleAssetRef& Asset : Place.Assets)
		{
			if ((Asset.Kind == EMantleAssetKind::Vehicle || Asset.Kind == EMantleAssetKind::Weapon) && FMantlePlaceAssets::IsUploadedId(Asset.Id))
			{
				return true;
			}
		}
		// So is a stored vehicle, weapon or wheel: a script asks for it by item or asset id.
		if (FMantleStorage::StoredVehicleAssetIds(Place).Num() > 0 || FMantleStorage::StoredWeaponAssetIds(Place).Num() > 0
			|| FMantleStorage::StoredWheelAssetIds(Place).Num() > 0)
		{
			return true;
		}
		bool bFound = false;
		for (const FMantleEntity* EntityPtr : MantlePlaceAndPrefabEntities(Place))
		{
			ForEachEntityAssetUse(*EntityPtr, false, [&bFound, bRenderAssets](const FPlaceAssetUse& Use)
			{
				bFound = bFound || bRenderAssets || !Use.bDrawnOnly || Use.bHoldsServerLoad;
			});
			if (bFound)
			{
				return true;
			}
		}
		return false;
	}

	TSet<FString> UploadedIdsPlaceSetTakes(
		const FMantlePlace& Place,
		const TFunctionRef<void(const FString&, TSet<FString>&)> AddWeaponDependencies,
		const bool bRenderAssets)
	{
		TSet<FString> Used;
		TArray<FString> VehicleIds;
		TArray<FString> WeaponIds;
		for (const FMantleEntity* EntityPtr : MantlePlaceAndPrefabEntities(Place))
		{
			ForEachEntityAssetUse(*EntityPtr, false, [&Used, &VehicleIds, &WeaponIds, bRenderAssets](const FPlaceAssetUse& Use)
			{
				// A mesh only drawn (scatter, grass) is not built by a dedicated server's place set, so scripts still need
				// the manifest-only set to take it there.
				if (!bRenderAssets && Use.bDrawnOnly && Use.Kind == EPlaceAssetUse::Mesh)
				{
					return;
				}
				Used.Add(Use.Id);
				if (Use.Kind == EPlaceAssetUse::Vehicle)
				{
					VehicleIds.AddUnique(Use.Id);
				}
				else if (Use.Kind == EPlaceAssetUse::Weapon)
				{
					WeaponIds.AddUnique(Use.Id);
				}
			});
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
}
