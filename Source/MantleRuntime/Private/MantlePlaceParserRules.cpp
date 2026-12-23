// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParserShared.h"

#include "MantlePlaceLimits.h"

void MantlePlaceParserPrivate::CheckInstanceTotal(FParseContext& Ctx, const FMantlePlace& Place)
{
	// The place-wide InstancedMesh total, which the schema cannot express: validate.py's
	// check_instance_total and the backend's instanceTotal, reported at the entity that crosses it.
	{
		int32 InstanceTotal = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleInstancedMeshProps* Instanced = Place.Entities[i].Props.TryGet<FMantleInstancedMeshProps>();
			if (!Instanced)
			{
				continue;
			}
			InstanceTotal += Instanced->Instances.Num();
			if (InstanceTotal > FMantlePlaceLimits::MaxInstancesPerPlace)
			{
				Ctx.Fail(
					Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("instances")),
					FString::Printf(TEXT("brings the place file to %d instances; the place file holds at most %d (scenery in cell files does not count toward it)"),
						InstanceTotal, FMantlePlaceLimits::MaxInstancesPerPlace));
				break;
			}
		}
	}
}

void MantlePlaceParserPrivate::CheckVoxelWorlds(FParseContext& Ctx, const FMantlePlace& Place)
{
	// At most two VoxelWorlds, one of each look, neither rotated nor scaled (their voxels are a fixed grid): validate.py
	// and the backend state both.
	{
		int32 VoxelWorlds = 0;
		bool bLooks[2] = {};
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleEntity& Entity = Place.Entities[i];
			if (Entity.Type != EMantleEntityType::VoxelWorld)
			{
				continue;
			}
			const bool bSmooth = Entity.Props.IsType<FMantleVoxelWorldProps>() && Entity.Props.Get<FMantleVoxelWorldProps>().bSmooth;
			if (++VoxelWorlds == FMantlePlaceLimits::MaxVoxelWorldsPerPlace + 1)
			{
				Ctx.Fail(Join(Index(TEXT("/entities"), i), TEXT("type")),
					FString::Printf(TEXT("is VoxelWorld number %d; a place may have at most %d"), VoxelWorlds, FMantlePlaceLimits::MaxVoxelWorldsPerPlace));
			}
			else if (bLooks[bSmooth ? 1 : 0])
			{
				Ctx.Fail(Join(Index(TEXT("/entities"), i), TEXT("type")),
					FString::Printf(TEXT("is a second %s VoxelWorld; a place may have one of each look"), bSmooth ? TEXT("smooth") : TEXT("blocky")));
			}
			bLooks[bSmooth ? 1 : 0] = true;
			if (!Entity.Transform.GetRotation().IsIdentity(KINDA_SMALL_NUMBER) || !Entity.Transform.GetScale3D().Equals(FVector::OneVector))
			{
				Ctx.Fail(Join(Index(TEXT("/entities"), i), TEXT("transform")), TEXT("a VoxelWorld is not rotated or scaled (rotation [0, 0, 0], scale [1, 1, 1])"));
			}
		}
	}
}

void MantlePlaceParserPrivate::CheckTerrains(FParseContext& Ctx, const FMantlePlace& Place)
{
	// At most MaxTerrainsPerPlace Terrains: validate.py's check_terrain_rules and the backend's terrainTotal,
	// reported at the type of the first Terrain past it.
	{
		int32 Terrains = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			if (Place.Entities[i].Type != EMantleEntityType::Terrain)
			{
				continue;
			}
			if (++Terrains == FMantlePlaceLimits::MaxTerrainsPerPlace + 1)
			{
				Ctx.Fail(
					Join(Index(TEXT("/entities"), i), TEXT("type")),
					FString::Printf(TEXT("is Terrain number %d; a place may have at most %d"), Terrains, FMantlePlaceLimits::MaxTerrainsPerPlace));
			}
		}
	}

	// The heightfield samples of every Terrain together, read from the manifest's bytes (an MHF1 is a
	// 36-byte header and 16-bit samples), reported at the heightfield of the Terrain that takes the place
	// past the budget: validate.py's check_terrain_samples and the backend's terrainSampleTotal.
	{
		int64 Samples = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleTerrainProps* Terrain = Place.Entities[i].Props.TryGet<FMantleTerrainProps>();
			if (!Terrain)
			{
				continue;
			}
			const FMantleAssetRef* Listed = Place.Assets.FindByPredicate([Terrain](const FMantleAssetRef& Asset)
			{
				return Asset.Kind == EMantleAssetKind::Heightfield && Asset.Id.Equals(Terrain->Heightfield, ESearchCase::CaseSensitive);
			});
			if (!Listed || Listed->Bytes <= 36)
			{
				continue;
			}
			const int64 Before = Samples;
			Samples += (Listed->Bytes - 36) / 2;
			if (Before <= FMantlePlaceLimits::MaxTerrainSamplesPerPlace && Samples > FMantlePlaceLimits::MaxTerrainSamplesPerPlace)
			{
				Ctx.Fail(
					Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("heightfield")),
					FString::Printf(TEXT("brings the place to %lld heightfield samples; a place holds at most %lld (16 full 2049 x 2049 terrain tiles)"),
						Samples, FMantlePlaceLimits::MaxTerrainSamplesPerPlace));
			}
		}
	}

	// A Terrain's hole mask is a Texture too, by the kind the manifest gives it.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleTerrainProps* Terrain = Place.Entities[i].Props.TryGet<FMantleTerrainProps>();
		if (!Terrain || Terrain->Holes.IsEmpty())
		{
			continue;
		}
		const FMantleAssetRef* Listed = Place.Assets.FindByPredicate([Terrain](const FMantleAssetRef& Asset)
		{
			return Asset.Id.Equals(Terrain->Holes, ESearchCase::CaseSensitive);
		});
		if (Listed && Listed->Kind != EMantleAssetKind::Texture)
		{
			Ctx.Fail(Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("holes")),
				FString::Printf(TEXT("'%s' is listed in the manifest as something other than a texture"), *Terrain->Holes));
		}
	}

	// A Terrain's grass maps are Textures: the kind the manifest gives an id it lists, which the schema
	// cannot say. validate.py and the backend check the same, at the same path.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleTerrainProps* Terrain = Place.Entities[i].Props.TryGet<FMantleTerrainProps>();
		for (int32 GrassIndex = 0; Terrain && GrassIndex < Terrain->Grass.Num(); ++GrassIndex)
		{
			const FString& MapId = Terrain->Grass[GrassIndex].Map;
			const FMantleAssetRef* Listed = Place.Assets.FindByPredicate([&MapId](const FMantleAssetRef& Asset)
			{
				return Asset.Id.Equals(MapId, ESearchCase::CaseSensitive);
			});
			if (Listed && Listed->Kind != EMantleAssetKind::Texture)
			{
				const FString GrassPath = Index(Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("grass")), GrassIndex);
				Ctx.Fail(Join(GrassPath, TEXT("map")), FString::Printf(TEXT("'%s' is listed in the manifest as something other than a texture"), *MapId));
			}
		}
	}
}

void MantlePlaceParserPrivate::CheckStorageItems(FParseContext& Ctx, const TArray<FString>& DiskScriptPackages, const FMantlePlace& Place)
{
	// A VehicleSpawn's storageItem names one of the entries just read (matched case-sensitively, like every name).
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleVehicleSpawnProps* Spawn = Place.Entities[i].Props.TryGet<FMantleVehicleSpawnProps>();
		if (!Spawn || Spawn->StorageItem.IsEmpty() || !FMantlePlaceLimits::IsStorageName(Spawn->StorageItem))
		{
			continue; // not set, or refused already where it was read
		}
		const bool bDeclared = Place.Storage.ContainsByPredicate([Spawn](const FMantleStorageEntry& Entry)
		{
			return Entry.Name.Equals(Spawn->StorageItem, ESearchCase::CaseSensitive);
		});
		if (!bDeclared)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("storageItem")),
				FString::Printf(TEXT("'%s' is not one of the place's storage names"), *Spawn->StorageItem));
		}
	}

	// A WeaponSpawn's storageItem likewise.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleWeaponSpawnProps* Spawn = Place.Entities[i].Props.TryGet<FMantleWeaponSpawnProps>();
		if (!Spawn || Spawn->StorageItem.IsEmpty() || !FMantlePlaceLimits::IsStorageName(Spawn->StorageItem))
		{
			continue;
		}
		const bool bDeclared = Place.Storage.ContainsByPredicate([Spawn](const FMantleStorageEntry& Entry)
		{
			return Entry.Name.Equals(Spawn->StorageItem, ESearchCase::CaseSensitive);
		});
		if (!bDeclared)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("storageItem")),
				FString::Printf(TEXT("'%s' is not one of the place's storage names"), *Spawn->StorageItem));
		}
	}

	// A ScriptPoint's storageItem likewise. Whether that entry is a script is the backend's to say at publish,
	// and FMantleStorage::Apply turns a point off when the resolve says otherwise.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleScriptPointProps* Point = Place.Entities[i].Props.TryGet<FMantleScriptPointProps>();
		if (!Point || Point->StorageItem.IsEmpty() || !FMantlePlaceLimits::IsStorageName(Point->StorageItem))
		{
			continue;
		}
		const bool bDeclared = Place.Storage.ContainsByPredicate([Point](const FMantleStorageEntry& Entry)
		{
			return Entry.Name.Equals(Point->StorageItem, ESearchCase::CaseSensitive);
		});
		// A local -MantlePlace file may name a package that exists only beside it on disk (ParseFromFile's DiskScriptPackages).
		const bool bOnDisk = DiskScriptPackages.ContainsByPredicate([Point](const FString& DiskPackage)
		{
			return DiskPackage.Equals(Point->StorageItem, ESearchCase::CaseSensitive);
		});
		if (!bDeclared && !bOnDisk)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("storageItem")),
				FString::Printf(TEXT("'%s' is not one of the place's storage names"), *Point->StorageItem));
		}
	}
}

void MantlePlaceParserPrivate::CheckEntityIds(FParseContext& Ctx, const FMantlePlace& Place, TSet<FString>& EntityIds, TMap<FString, const FMantleEntity*>& EntityById)
{
	// Referential integrity — a parent that does not exist is a broken place.
	// A duplicate id would make the builder silently keep only one of them.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity& Entity = Place.Entities[i];
		bool bAlreadyUsed = false;
		EntityIds.Add(Entity.Id, &bAlreadyUsed);
		if (bAlreadyUsed)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("id")),
				FString::Printf(TEXT("'%s' is used by more than one entity; entity ids must be unique"), *Entity.Id));
		}
		else
		{
			EntityById.Add(Entity.Id, &Entity);
		}
	}
}

void MantlePlaceParserPrivate::CheckParentsExist(FParseContext& Ctx, const FMantlePlace& Place, const TSet<FString>& EntityIds)
{
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity& Entity = Place.Entities[i];
		if (!Entity.Parent.IsEmpty() && !EntityIds.Contains(Entity.Parent))
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("parent")),
				FString::Printf(TEXT("'%s' does not name any entity in this place"), *Entity.Parent));
		}
	}
}

void MantlePlaceParserPrivate::CheckInteractableReferences(FParseContext& Ctx, const FMantlePlace& Place, const TSet<FString>& EntityIds)
{
	// A part's anchor and highlight are entities of this place, as validate.py's check_interactable_rules and the
	// backend's interactableReferences hold.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity& Entity = Place.Entities[i];
		if (!Entity.Interactable)
		{
			continue;
		}
		const FString PartsPath = Join(Join(Index(TEXT("/entities"), i), TEXT("interactable")), TEXT("parts"));
		for (int32 PartIndex = 0; PartIndex < Entity.Interactable->Parts.Num(); ++PartIndex)
		{
			const FMantleInteractablePartSpec& Part = Entity.Interactable->Parts[PartIndex];
			const FString PartPath = Index(PartsPath, PartIndex);
			if (!Part.AnchorEntity.IsEmpty() && !EntityIds.Contains(Part.AnchorEntity))
			{
				Ctx.Fail(Join(PartPath, TEXT("anchor")),
					FString::Printf(TEXT("'%s' does not name any entity in this place"), *Part.AnchorEntity));
			}
			for (int32 H = 0; H < Part.HighlightEntities.Num(); ++H)
			{
				if (!EntityIds.Contains(Part.HighlightEntities[H]))
				{
					Ctx.Fail(Index(Join(PartPath, TEXT("highlight")), H),
						FString::Printf(TEXT("'%s' does not name any entity in this place"), *Part.HighlightEntities[H]));
				}
			}
		}
	}
}

void MantlePlaceParserPrivate::CheckParentChains(FParseContext& Ctx, const FMantlePlace& Place, const TMap<FString, const FMantleEntity*>& EntityById)
{
	// A parent chain that comes back to itself has no root to attach to. Each entity is
	// walked once, as in the backend's entityIntegrity: a walk per entity is quadratic, and one
	// long chain in a large place would stall every server and client that loads it.
	enum class EWalk : uint8 { OnWalk, Finished };
	TMap<const FMantleEntity*, EWalk> WalkState;
	WalkState.Reserve(EntityById.Num());
	TSet<const FMantleEntity*> OnLoop;
	TArray<const FMantleEntity*> Walk;
	// How many parents each entity has above it.
	TMap<const FMantleEntity*, int32> ParentDepth;
	ParentDepth.Reserve(EntityById.Num());
	for (const TPair<FString, const FMantleEntity*>& Start : EntityById)
	{
		Walk.Reset();
		const FMantleEntity* Current = Start.Value;
		bool bLooped = false;
		while (Current)
		{
			if (const EWalk* State = WalkState.Find(Current))
			{
				bLooped = *State == EWalk::OnWalk;
				break;
			}
			WalkState.Add(Current, EWalk::OnWalk);
			Walk.Add(Current);
			const FMantleEntity* const* Parent =
				Current->Parent.IsEmpty() ? nullptr : EntityById.Find(Current->Parent);
			Current = Parent ? *Parent : nullptr;
		}
		if (bLooped)
		{
			// The walk came back to itself: everything from Current onwards is the loop.
			for (int32 WalkIndex = Walk.IndexOfByKey(Current); WalkIndex < Walk.Num(); ++WalkIndex)
			{
				OnLoop.Add(Walk[WalkIndex]);
			}
		}
		for (const FMantleEntity* Walked : Walk)
		{
			WalkState[Walked] = EWalk::Finished;
		}
		// Outermost first: a parent's depth is known before its child's (a loop's is not, and it is refused as a loop).
		for (int32 WalkIndex = Walk.Num() - 1; WalkIndex >= 0; --WalkIndex)
		{
			const FMantleEntity* Walked = Walk[WalkIndex];
			const FMantleEntity* const* Parent = Walked->Parent.IsEmpty() ? nullptr : EntityById.Find(Walked->Parent);
			ParentDepth.Add(Walked, Parent ? ParentDepth.FindRef(*Parent) + 1 : 0);
		}
	}
	// Reported once a chain, at the first entity past the limit, not at each of the thousands under it.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity* const* Owner = EntityById.Find(Place.Entities[i].Id);
		if (Owner && ParentDepth.FindRef(*Owner) == FMantlePlaceLimits::MaxParentDepth + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("parent")),
				FString::Printf(TEXT("'%s' has more than %d parents above it; put it under fewer Groups"),
					*Place.Entities[i].Id, FMantlePlaceLimits::MaxParentDepth));
		}
	}
	if (OnLoop.Num() > 0)
	{
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleEntity* const* Owner = EntityById.Find(Place.Entities[i].Id);
			if (Owner && OnLoop.Contains(*Owner))
			{
				Ctx.Fail(
					Join(Index(TEXT("/entities"), i), TEXT("parent")),
					FString::Printf(
						TEXT("'%s' is its own ancestor; parents must not form a loop"), *Place.Entities[i].Id));
			}
		}
	}
}

void MantlePlaceParserPrivate::CheckCrowds(FParseContext& Ctx, const FMantlePlace& Place, const TMap<FString, const FMantleEntity*>& EntityById)
{
	// Crowd budgets span entities, so the schema can't hold them: the backend and
	// validate.py apply the same two totals. The error sits on the spawner that goes over.
	int32 CrowdSpawners = 0;
	int32 CrowdNpcs = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleCrowdSpawnerProps* Crowd = Place.Entities[i].Props.TryGet<FMantleCrowdSpawnerProps>();
		if (!Crowd)
		{
			continue;
		}
		if (++CrowdSpawners == FMantlePlaceLimits::MaxCrowdSpawnersPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is CrowdSpawner number %d; a place may have at most %d"),
					CrowdSpawners, FMantlePlaceLimits::MaxCrowdSpawnersPerPlace));
		}
		const int32 Before = CrowdNpcs;
		CrowdNpcs += Crowd->Count;
		if (Before <= FMantlePlaceLimits::MaxCrowdNpcsPerPlace && CrowdNpcs > FMantlePlaceLimits::MaxCrowdNpcsPerPlace)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("count")),
				FString::Printf(TEXT("brings the place to %d crowd NPCs; a place may have at most %d"),
					CrowdNpcs, FMantlePlaceLimits::MaxCrowdNpcsPerPlace));
		}
		// A point of interest is another entity of this place, as validate.py and the backend's crowdPoints hold.
		for (int32 PointIndex = 0; PointIndex < Crowd->PointsOfInterest.Num(); ++PointIndex)
		{
			const FString& Target = Crowd->PointsOfInterest[PointIndex].EntityId;
			if (Target.IsEmpty())
			{
				continue; // missing: already reported where it was read
			}
			const FString PointPath = Join(Index(Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("pointsOfInterest")), PointIndex),
				TEXT("entity"));
			const FMantleEntity* const* Found = EntityById.Find(Target);
			if (Target.Equals(Place.Entities[i].Id, ESearchCase::CaseSensitive))
			{
				Ctx.Fail(PointPath, FString::Printf(TEXT("'%s' is this spawner; a point of interest names another entity"), *Target));
			}
			else if (!Found || !(*Found)->Id.Equals(Target, ESearchCase::CaseSensitive))
			{
				Ctx.Fail(PointPath, FString::Printf(TEXT("'%s' does not name any entity in this place"), *Target));
			}
		}
	}
}

void MantlePlaceParserPrivate::CheckPhysicsTotal(FParseContext& Ctx, const FMantlePlace& Place)
{
	// Physics bodies span entities too: validate.py's check_physics_total and the backend's
	// physicsTotal apply the same cap, reported at the physics block that crosses it.
	{
		int32 PhysicsObjects = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			if (MantlePhysicsOf(Place.Entities[i]) && ++PhysicsObjects == FMantlePlaceLimits::MaxPhysicsObjectsPerPlace + 1)
			{
				Ctx.Fail(
					Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("physics")),
					FString::Printf(TEXT("brings the place to %d physics objects; a place holds at most %d"),
						PhysicsObjects, FMantlePlaceLimits::MaxPhysicsObjectsPerPlace));
			}
		}
	}
}

void MantlePlaceParserPrivate::CheckObjectBudgets(FParseContext& Ctx, const FMantlePlace& Place)
{
	// The VehicleSpawn budget, which the schema states in prose: the backend and validate.py
	// report the same spawn, at its type.
	int32 VehicleSpawns = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::VehicleSpawn
			&& ++VehicleSpawns == FMantlePlaceLimits::MaxVehicleSpawnsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is VehicleSpawn number %d; a place may have at most %d"),
					VehicleSpawns, FMantlePlaceLimits::MaxVehicleSpawnsPerPlace));
		}
	}

	// The WeaponSpawn budget, reported like VehicleSpawn's.
	int32 WeaponSpawns = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::WeaponSpawn
			&& ++WeaponSpawns == FMantlePlaceLimits::MaxWeaponSpawnsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is WeaponSpawn number %d; a place may have at most %d"),
					WeaponSpawns, FMantlePlaceLimits::MaxWeaponSpawnsPerPlace));
		}
	}

	// The ScriptPoint budget, reported like WeaponSpawn's.
	int32 ScriptPoints = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::ScriptPoint
			&& ++ScriptPoints == FMantlePlaceLimits::MaxScriptPoints + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is ScriptPoint number %d; a place may have at most %d"),
					ScriptPoints, FMantlePlaceLimits::MaxScriptPoints));
		}
	}

	// The Effect budget, stated in the schema's prose like VehicleSpawn's and reported the same way.
	int32 Effects = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::Effect && ++Effects == FMantlePlaceLimits::MaxEffectsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is Effect number %d; a place may have at most %d"), Effects, FMantlePlaceLimits::MaxEffectsPerPlace));
		}
	}

	// The ReflectionProbe budget, stated in the schema's prose and reported the same way as the Effect's.
	int32 ReflectionProbes = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::ReflectionProbe && ++ReflectionProbes == FMantlePlaceLimits::MaxReflectionProbesPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is ReflectionProbe number %d; a place may have at most %d"),
					ReflectionProbes, FMantlePlaceLimits::MaxReflectionProbesPerPlace));
		}
	}

	// The Text budget, stated in the schema's prose and reported the same way as the Effect's.
	int32 Texts = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::Text && ++Texts == FMantlePlaceLimits::MaxTextsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is Text number %d; a place may have at most %d"), Texts, FMantlePlaceLimits::MaxTextsPerPlace));
		}
	}

	// The WaterBody budgets, stated in the schema's prose and reported the same way as the Effect's: the
	// body that crosses the count, and the body that takes the spline points past their total, each at its type.
	int32 WaterBodies = 0;
	int32 WaterSplinePoints = 0;
	bool bWaterPointsReported = false;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleWaterBodyProps* Water = Place.Entities[i].Props.TryGet<FMantleWaterBodyProps>();
		if (!Water)
		{
			continue;
		}
		if (++WaterBodies == FMantlePlaceLimits::MaxWaterBodiesPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is WaterBody number %d; a place may have at most %d"), WaterBodies, FMantlePlaceLimits::MaxWaterBodiesPerPlace));
		}
		WaterSplinePoints += Water->SplinePoints.Num();
		if (WaterSplinePoints > FMantlePlaceLimits::MaxWaterSplinePointsPerPlace && !bWaterPointsReported)
		{
			bWaterPointsReported = true;
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("takes the place's water spline points to %d; a place may have at most %d"),
					WaterSplinePoints, FMantlePlaceLimits::MaxWaterSplinePointsPerPlace));
		}
	}
}

void MantlePlaceParserPrivate::CheckScatterTotals(FParseContext& Ctx, const FMantlePlace& Place)
{
	// The place-wide Scatter caps, which the schema cannot express: validate.py's check_scatter_rules and the backend's
	// scatterCounts (FMantleScatter::CheckPlaceTotals, the rule a script's change of a Scatter also goes through), reported at
	// the density of the Scatter that crosses a cap. A Scatter already refused on its own is not counted.
	{
		TArray<const FMantleScatterParams*> Scatters;
		for (const FMantleEntity& Entity : Place.Entities)
		{
			Scatters.Add(Entity.Props.TryGet<FMantleScatterParams>());
		}
		int32 BadIndex = INDEX_NONE;
		FString CapError;
		if (!FMantleScatter::CheckPlaceTotals(Scatters, BadIndex, CapError))
		{
			Ctx.Fail(Join(Join(Index(TEXT("/entities"), BadIndex), TEXT("properties")), TEXT("density")), CapError);
		}
	}
}

void MantlePlaceParserPrivate::CheckConstraints(FParseContext& Ctx, const FMantlePlace& Place, const TMap<FString, const FMantleEntity*>& EntityById)
{
	// Constraints span entities: entityA and entityB each name a StaticMesh of this place with
	// a physics block, never the same one, and a place holds at most MaxConstraintsPerPlace, as
	// validate.py's check_constraint_rules and the backend's constraintRules hold them.
	int32 Constraints = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleConstraintProps* Joint = Place.Entities[i].Props.TryGet<FMantleConstraintProps>();
		if (!Joint)
		{
			continue;
		}
		const FString PropsPath = Join(Index(TEXT("/entities"), i), TEXT("properties"));
		if (++Constraints == FMantlePlaceLimits::MaxConstraintsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is Constraint number %d; a place may have at most %d"), Constraints, FMantlePlaceLimits::MaxConstraintsPerPlace));
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FString& Id = Side == 0 ? Joint->EntityA : Joint->EntityB;
			if (Id.IsEmpty())
			{
				continue; // entityA missing is reported where it was read; entityB absent is the world
			}
			const FString KeyPath = Join(PropsPath, Side == 0 ? TEXT("entityA") : TEXT("entityB"));
			const FMantleEntity* const* Found = EntityById.Find(Id);
			const bool bSelf = Side == 1 && Id.Equals(Joint->EntityA, ESearchCase::CaseSensitive);
			if (bSelf)
			{
				Ctx.Fail(KeyPath, FString::Printf(
					TEXT("'%s' is entityA too; join two different entities, or leave entityB out to join entityA to the world"), *Id));
			}
			else if (!Found || !(*Found)->Id.Equals(Id, ESearchCase::CaseSensitive))
			{
				Ctx.Fail(KeyPath, FString::Printf(TEXT("'%s' does not name any entity in this place"), *Id));
			}
			else if (!MantlePhysicsOf(**Found))
			{
				Ctx.Fail(KeyPath, FString::Printf(
					TEXT("'%s' is not a StaticMesh with a physics block; a Constraint joins physics entities"), *Id));
			}
		}
	}
}
