// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParserShared.h"

#include "MantlePlaceAssets.h"
#include "MantlePlaceLimits.h"

#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool FMantlePlaceParser::IsPrefabEntityType(const EMantleEntityType Type)
{
	switch (Type)
	{
	case EMantleEntityType::StaticMesh:
	case EMantleEntityType::InstancedMesh:
	case EMantleEntityType::SkeletalMesh:
	case EMantleEntityType::Group:
	case EMantleEntityType::PointLight:
	case EMantleEntityType::SpotLight:
	case EMantleEntityType::RectLight:
	case EMantleEntityType::TriggerVolume:
	case EMantleEntityType::SoundEmitter:
	case EMantleEntityType::Decal:
	case EMantleEntityType::Text:
	case EMantleEntityType::Effect:
	case EMantleEntityType::ReflectionProbe:
		return true;
	default:
		return false;
	}
}

void MantlePlaceParserPrivate::ReadCellsKey(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// cells — optional (cells-format.md section 2): the place's scenery lives in cell files, listed by one cell index asset. The key and the
	// manifest's one PlaceCellIndex entry hold each other: no key without the entry, no entry without the key, and the key names the entry.
	// The cell files themselves are read by FMantleCellLoader (stage 1 of large places), not here.
	{
		const bool bHasCellsKey = Root->HasField(TEXT("cells"));
		if (bHasCellsKey)
		{
			const TSharedPtr<FJsonObject>* CellsObj = nullptr;
			if (!Root->TryGetObjectField(TEXT("cells"), CellsObj))
			{
				Ctx.Fail(TEXT("/cells"), TEXT("expected an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *CellsObj, { TEXT("index") }, TEXT("/cells"));
				if (RequireString(Ctx, *CellsObj, TEXT("index"), TEXT("/cells"), Place.CellIndexId) && !FMantlePlaceAssets::IsUploadedId(Place.CellIndexId))
				{
					Ctx.Fail(TEXT("/cells/index"), TEXT("must be an uploaded asset id"));
				}
			}
		}
		int32 CellIndexEntries = 0;
		bool bNamesEntry = false;
		for (const FMantleAssetRef& Asset : Place.Assets)
		{
			if (Asset.Kind == EMantleAssetKind::PlaceCellIndex)
			{
				++CellIndexEntries;
				bNamesEntry = bNamesEntry || (!Place.CellIndexId.IsEmpty() && Asset.Id.Equals(Place.CellIndexId, ESearchCase::CaseSensitive));
			}
		}
		if (CellIndexEntries > 1)
		{
			Ctx.Fail(TEXT("/assets"), FString::Printf(TEXT("lists %d PlaceCellIndex entries; a place has at most one"), CellIndexEntries));
		}
		else if (CellIndexEntries == 1 && !bHasCellsKey)
		{
			Ctx.Fail(TEXT("/assets"), TEXT("lists a PlaceCellIndex entry but the place has no cells key"));
		}
		else if (bHasCellsKey && !bNamesEntry && !Place.CellIndexId.IsEmpty())
		{
			Ctx.Fail(TEXT("/cells/index"), TEXT("must name the PlaceCellIndex entry of the place's assets"));
		}
	}
}

void MantlePlaceParserPrivate::ReadPrefabs(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, const TSet<FString>& EntityIds, FMantlePlace& Place)
{
	// prefabs, optional (#357 gaps 30 and 31): levels from the Prefabs/ folder, each a small list of ordinary entities a server script spawns
	// copies of (Assets:SpawnLevel). Read with the place's own entity reader, one prefab at a time into a scratch place, so every property
	// is checked as the root's are; then the prefab rules, as validate.py's check_prefab_rules and the backend's prefabs hold them: unique
	// names, the piece caps, one root Group, parents within the prefab and without loops, the allowed types, no physics block, interactable
	// parts naming only the prefab's own pieces, and entity ids unique across the place and every prefab. Not ParseCellEntities: a cell's entities have no parent, a prefab's do.
	if (Root->HasField(TEXT("prefabs")))
	{
		const TArray<TSharedPtr<FJsonValue>>* PrefabsArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("prefabs"), PrefabsArray))
		{
			Ctx.Fail(TEXT("/prefabs"), TEXT("expected an array"));
		}
		else
		{
			if (PrefabsArray->Num() > FMantlePlaceLimits::MaxPrefabsPerPlace)
			{
				Ctx.Fail(TEXT("/prefabs"), FString::Printf(TEXT("has %d prefabs; a place may have at most %d"), PrefabsArray->Num(), FMantlePlaceLimits::MaxPrefabsPerPlace));
			}
			// The place's InstancedMesh total goes on through the prefabs: each prefab's instances count once.
			int32 InstanceTotal = 0;
			for (const FMantleEntity& Entity : Place.Entities)
			{
				if (const FMantleInstancedMeshProps* Instanced = Entity.Props.TryGet<FMantleInstancedMeshProps>())
				{
					InstanceTotal += Instanced->Instances.Num();
				}
			}
			bool bInstancesReported = InstanceTotal > FMantlePlaceLimits::MaxInstancesPerPlace;
			TSet<FString> UsedIds = EntityIds;
			TMap<FString, int32> FirstIndexByName;
			int32 Pieces = 0;
			for (int32 PrefabIndex = 0; PrefabIndex < PrefabsArray->Num(); ++PrefabIndex)
			{
				const FString PrefabPath = Index(TEXT("/prefabs"), PrefabIndex);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (!(*PrefabsArray)[PrefabIndex].IsValid() || !(*PrefabsArray)[PrefabIndex]->TryGetObject(Obj))
				{
					Ctx.Fail(PrefabPath, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("id"), TEXT("name"), TEXT("entities") }, PrefabPath);
				FMantlePrefab Prefab;
				if (RequireString(Ctx, *Obj, TEXT("id"), PrefabPath, Prefab.Id))
				{
					bool bIdOk = Prefab.Id.StartsWith(TEXT("pfb_"), ESearchCase::CaseSensitive) && Prefab.Id.Len() > 4 && Prefab.Id.Len() <= 44;
					for (int32 Char = 4; bIdOk && Char < Prefab.Id.Len(); ++Char)
					{
						const TCHAR C = Prefab.Id[Char];
						bIdOk = (C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('0') && C <= TEXT('9')) || C == TEXT('_');
					}
					if (!bIdOk)
					{
						Ctx.Fail(Join(PrefabPath, TEXT("id")), FString::Printf(TEXT("'%s' is not a prefab id (pfb_ and 1 to 40 of a-z, 0-9 and _)"), *Prefab.Id));
					}
				}
				if (RequireString(Ctx, *Obj, TEXT("name"), PrefabPath, Prefab.Name))
				{
					const int32 NameLength = FMantlePlaceParser::CodePointLength(Prefab.Name);
					if (NameLength < 1 || NameLength > FMantlePlaceLimits::MaxEntityNameLength)
					{
						Ctx.Fail(Join(PrefabPath, TEXT("name")), FString::Printf(TEXT("must be 1 to %d characters"), FMantlePlaceLimits::MaxEntityNameLength));
					}
					else if (const int32* First = FirstIndexByName.Find(Prefab.Name))
					{
						Ctx.Fail(Join(PrefabPath, TEXT("name")), FString::Printf(TEXT("'%s' is the name of prefabs/%d too; prefab names must be unique"), *Prefab.Name, *First));
					}
					else
					{
						FirstIndexByName.Add(Prefab.Name, PrefabIndex);
					}
				}
				const FString EntitiesPath = Join(PrefabPath, TEXT("entities"));
				const TArray<TSharedPtr<FJsonValue>>* PieceArray = nullptr;
				if (!(*Obj)->TryGetArrayField(TEXT("entities"), PieceArray))
				{
					Ctx.Fail(EntitiesPath, TEXT("required array is missing"));
					Place.Prefabs.Add(MoveTemp(Prefab));
					continue;
				}
				if (PieceArray->IsEmpty())
				{
					Ctx.Fail(EntitiesPath, TEXT("a prefab holds at least one entity"));
				}
				else if (PieceArray->Num() > FMantlePlaceLimits::MaxPiecesPerPrefab)
				{
					Ctx.Fail(EntitiesPath, FString::Printf(TEXT("has %d pieces; a prefab holds at most %d"), PieceArray->Num(), FMantlePlaceLimits::MaxPiecesPerPrefab));
				}
				// Each piece through the place's own reader. A piece that fails to parse is left out, so its source index is kept beside it.
				FMantlePlace Scratch;
				TArray<int32> SourceIndex;
				for (int32 i = 0; i < PieceArray->Num(); ++i)
				{
					const FString Path = Index(EntitiesPath, i);
					if (++Pieces == FMantlePlaceLimits::MaxPrefabPiecesPerPlace + 1)
					{
						Ctx.Fail(Path, FString::Printf(TEXT("brings the place's prefabs to %d pieces; a place's prefabs hold at most %d together"), Pieces, FMantlePlaceLimits::MaxPrefabPiecesPerPlace));
					}
					const TSharedPtr<FJsonObject>* PieceObj = nullptr;
					if (!(*PieceArray)[i].IsValid() || !(*PieceArray)[i]->TryGetObject(PieceObj))
					{
						Ctx.Fail(Path, TEXT("expected an object"));
						continue;
					}
					const int32 Before = Scratch.Entities.Num();
					ParseEntity(Ctx, *PieceObj, Path, Scratch);
					if (Scratch.Entities.Num() != Before + 1)
					{
						continue;
					}
					SourceIndex.Add(i);
					const FMantleEntity& Piece = Scratch.Entities.Last();
					if (!FMantlePlaceParser::IsPrefabEntityType(Piece.Type))
					{
						Ctx.Fail(Join(Path, TEXT("type")), FString::Printf(TEXT("a prefab can't hold a %s"), MantleEntityTypeToString(Piece.Type)));
					}
					if (MantlePhysicsOf(Piece))
					{
						Ctx.Fail(Join(Join(Path, TEXT("properties")), TEXT("physics")), TEXT("a prefab's pieces have no physics block"));
					}
					if (const FMantleInstancedMeshProps* Instanced = Piece.Props.TryGet<FMantleInstancedMeshProps>())
					{
						InstanceTotal += Instanced->Instances.Num();
						if (!bInstancesReported && InstanceTotal > FMantlePlaceLimits::MaxInstancesPerPlace)
						{
							bInstancesReported = true;
							Ctx.Fail(Join(Join(Path, TEXT("properties")), TEXT("instances")),
								FString::Printf(TEXT("brings the place file to %d instances; the place file holds at most %d (scenery in cell files does not count toward it)"),
									InstanceTotal, FMantlePlaceLimits::MaxInstancesPerPlace));
						}
					}
					bool bAlreadyUsed = false;
					UsedIds.Add(Piece.Id, &bAlreadyUsed);
					if (bAlreadyUsed)
					{
						Ctx.Fail(Join(Path, TEXT("id")), FString::Printf(TEXT("'%s' is used by more than one entity; entity ids must be unique across the place and its prefabs"), *Piece.Id));
					}
				}
				// One root Group; parents within the prefab; no loops (a prefab is at most MaxPiecesPerPrefab, so a walk per piece is bounded).
				TMap<FString, const FMantleEntity*> ById;
				TArray<int32> Roots;
				for (int32 i = 0; i < Scratch.Entities.Num(); ++i)
				{
					ById.FindOrAdd(Scratch.Entities[i].Id, &Scratch.Entities[i]);
					if (Scratch.Entities[i].Parent.IsEmpty())
					{
						Roots.Add(i);
					}
				}
				if (Roots.Num() != 1)
				{
					Ctx.Fail(EntitiesPath, FString::Printf(TEXT("has %d entities without a parent; a prefab has exactly one root, a Group, with every other entity under it"), Roots.Num()));
				}
				else if (Scratch.Entities[Roots[0]].Type != EMantleEntityType::Group)
				{
					Ctx.Fail(Join(Index(EntitiesPath, SourceIndex[Roots[0]]), TEXT("type")), TEXT("a prefab's root (the entity without a parent) is a Group"));
				}
				for (int32 i = 0; i < Scratch.Entities.Num(); ++i)
				{
					const FMantleEntity& Piece = Scratch.Entities[i];
					if (Piece.Parent.IsEmpty())
					{
						continue;
					}
					const FString ParentPath = Join(Index(EntitiesPath, SourceIndex[i]), TEXT("parent"));
					if (!ById.Contains(Piece.Parent))
					{
						Ctx.Fail(ParentPath, FString::Printf(TEXT("'%s' does not name an entity of this prefab"), *Piece.Parent));
						continue;
					}
					const FMantleEntity* Current = ById.FindRef(Piece.Parent);
					for (int32 Step = 0; Current && Step <= Scratch.Entities.Num(); ++Step)
					{
						if (Current->Id == Piece.Id)
						{
							Ctx.Fail(ParentPath, FString::Printf(TEXT("'%s' is its own ancestor; parents must not form a loop"), *Piece.Id));
							break;
						}
						Current = Current->Parent.IsEmpty() ? nullptr : ById.FindRef(Current->Parent);
					}
				}
				// An interactable piece's parts name pieces of the same prefab (the copy's ids are rewritten together).
				for (int32 i = 0; i < Scratch.Entities.Num(); ++i)
				{
					const FMantleEntity& Piece = Scratch.Entities[i];
					if (!Piece.Interactable)
					{
						continue;
					}
					const FString PartsPath = Join(Join(Index(EntitiesPath, SourceIndex[i]), TEXT("interactable")), TEXT("parts"));
					for (int32 PartIndex = 0; PartIndex < Piece.Interactable->Parts.Num(); ++PartIndex)
					{
						const FMantleInteractablePartSpec& Part = Piece.Interactable->Parts[PartIndex];
						const FString PartPath = Index(PartsPath, PartIndex);
						if (!Part.AnchorEntity.IsEmpty() && !ById.Contains(Part.AnchorEntity))
						{
							Ctx.Fail(Join(PartPath, TEXT("anchor")), FString::Printf(TEXT("'%s' does not name an entity of this prefab"), *Part.AnchorEntity));
						}
						for (int32 H = 0; H < Part.HighlightEntities.Num(); ++H)
						{
							if (!ById.Contains(Part.HighlightEntities[H]))
							{
								Ctx.Fail(Index(Join(PartPath, TEXT("highlight")), H),
									FString::Printf(TEXT("'%s' does not name an entity of this prefab"), *Part.HighlightEntities[H]));
							}
						}
					}
				}
				Prefab.Entities = MoveTemp(Scratch.Entities);
				Place.Prefabs.Add(MoveTemp(Prefab));
			}
		}
	}
}

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantlePlaceParserCellsPrivate
{
	using namespace MantlePlaceParserPrivate;

	/**
	 * The rules a cell file adds to a root entity (cells-format.md 6.2): the entity types a cell may hold, what it must not have, a drawDistance, an
	 * InstancedMesh anchored at a whole-cm location, and every uploaded id it names listed in the root's manifest with the right kind.
	 */
	void CheckCellEntity(FParseContext& Ctx, const FMantleEntity& Entity, const FString& Path, const TMap<FString, EMantleAssetKind>& RootAssets)
	{
		const FMantleStaticMeshProps* Mesh = MantleMeshPropsOf(Entity);
		if (!Mesh)
		{
			Ctx.Fail(Join(Path, TEXT("type")), TEXT("a cell file holds StaticMesh and InstancedMesh entities only"));
			return;
		}
		if (!Entity.Parent.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("parent")), TEXT("a cell entity has no parent (it is written with its world transform)"));
		}
		if (!Entity.Tags.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("tags")), TEXT("a cell entity has no tags"));
		}
		if (Entity.bDynamic)
		{
			Ctx.Fail(Join(Path, TEXT("dynamic")), TEXT("a cell entity is not dynamic and has no physics block"));
		}
		if (Entity.Interactable.IsSet())
		{
			Ctx.Fail(Join(Path, TEXT("interactable")), TEXT("a cell entity is not interactable"));
		}
		const FString PropsPath = Join(Path, TEXT("properties"));
		if (!(Mesh->DrawDistance > 0.0))
		{
			Ctx.Fail(Join(PropsPath, TEXT("drawDistance")), TEXT("a cell entity gives a drawDistance"));
		}
		if (Entity.Props.IsType<FMantleInstancedMeshProps>())
		{
			// The anchor keeps every instance close to its own cell: a whole-cm location, no rotation, unit scale.
			const FVector Location = Entity.Transform.GetLocation();
			if (!Entity.Transform.GetRotation().IsIdentity(KINDA_SMALL_NUMBER) || !Entity.Transform.GetScale3D().Equals(FVector::OneVector))
			{
				Ctx.Fail(Join(Path, TEXT("transform")), TEXT("an InstancedMesh in a cell is anchored at a location only (rotation [0, 0, 0], scale [1, 1, 1])"));
			}
			else if (Location.X != FMath::RoundToDouble(Location.X) || Location.Y != FMath::RoundToDouble(Location.Y) || Location.Z != FMath::RoundToDouble(Location.Z))
			{
				Ctx.Fail(Join(Join(Path, TEXT("transform")), TEXT("location")), TEXT("an InstancedMesh's anchor in a cell is a whole number of cm on each axis"));
			}
		}

		const auto CheckListed = [&Ctx, &RootAssets](const FString& Id, const EMantleAssetKind Want, const FString& IdPath)
		{
			if (!FMantlePlaceAssets::IsUploadedId(Id))
			{
				return;
			}
			const EMantleAssetKind* Listed = RootAssets.Find(Id);
			if (!Listed)
			{
				Ctx.Fail(IdPath, FString::Printf(TEXT("'%s' is not in the place's assets; a cell names only assets the place lists"), *Id));
			}
			else if (*Listed != Want)
			{
				Ctx.Fail(IdPath, FString::Printf(TEXT("'%s' is listed as another kind of asset"), *Id));
			}
		};
		CheckListed(Mesh->Mesh, EMantleAssetKind::StaticMesh, Join(PropsPath, TEXT("mesh")));
		for (int32 Slot = 0; Slot < Mesh->Materials.Num(); ++Slot)
		{
			CheckListed(Mesh->Materials[Slot], EMantleAssetKind::Material, Index(Join(PropsPath, TEXT("materials")), Slot));
		}
	}
}

bool FMantlePlaceParser::ParseCellEntities(const FString& Json, const TMap<FString, EMantleAssetKind>& RootAssets, TArray<FMantleEntity>& OutEntities, TArray<FMantleParseError>& OutErrors)
{
	using namespace MantlePlaceParserPrivate;
	FParseContext Ctx;

	TSharedPtr<FJsonObject> Doc;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Doc) || !Doc.IsValid())
	{
		OutErrors.Add(FMantleParseError{ TEXT(""), TEXT("not valid JSON") });
		return false;
	}
	RequireNoUnknownKeys(Ctx, Doc, { TEXT("version"), TEXT("entities") }, TEXT(""));

	double Version = 0.0;
	if (!Doc->TryGetNumberField(TEXT("version"), Version))
	{
		Ctx.Fail(TEXT("/version"), TEXT("required integer is missing"));
	}
	else if (Version != 1.0)
	{
		Ctx.Fail(TEXT("/version"), FString::Printf(TEXT("is cell file version %g; this game reads version 1. Update Mantle to open this place."), Version));
	}

	const TArray<TSharedPtr<FJsonValue>>* EntitiesArray = nullptr;
	if (!Doc->TryGetArrayField(TEXT("entities"), EntitiesArray))
	{
		Ctx.Fail(TEXT("/entities"), TEXT("required array is missing"));
	}
	else if (EntitiesArray->IsEmpty())
	{
		Ctx.Fail(TEXT("/entities"), TEXT("a cell file holds at least one entity"));
	}
	else
	{
		// The place's own entity reader, one entity at a time into a place of its own, so every property is checked as it is in the root.
		FMantlePlace Scratch;
		Scratch.Entities.Reserve(EntitiesArray->Num());
		for (int32 i = 0; i < EntitiesArray->Num(); ++i)
		{
			const FString Path = Index(TEXT("/entities"), i);
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*EntitiesArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Path, TEXT("expected an object"));
				continue;
			}
			const int32 Before = Scratch.Entities.Num();
			ParseEntity(Ctx, *Obj, Path, Scratch);
			if (Scratch.Entities.Num() == Before + 1)
			{
				MantlePlaceParserCellsPrivate::CheckCellEntity(Ctx, Scratch.Entities.Last(), Path, RootAssets);
			}
		}
		if (Ctx.Errors.IsEmpty())
		{
			OutEntities.Append(MoveTemp(Scratch.Entities));
		}
	}

	OutErrors.Append(MoveTemp(Ctx.Errors));
	return OutErrors.IsEmpty();
}
