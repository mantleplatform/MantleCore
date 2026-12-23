// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParserShared.h"

#include "MantlePlaceLimits.h"

namespace MantlePlaceParserPrivate
{
	/**
	 * A Terrain's grass: the schema's array plus the rules it can't state, each reported at the
	 * path the backend and validate.py use: scale in order, a cull distance whose end is above its start
	 * (so above 0), and at most FMantlePlaceLimits::MaxTerrainGrassMaps distinct maps, reported at the
	 * map of the first entry that makes one more. That a map is a Texture is checked against the
	 * manifest once the place is whole (after the entities). An optional key left out keeps
	 * FMantleTerrainGrass' default, the schema's.
	 */
	void ParseTerrainGrass(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, TArray<FMantleTerrainGrass>& Out)
	{
		const FString GrassPath = Join(Path, TEXT("grass"));
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!Props->TryGetArrayField(TEXT("grass"), Entries))
		{
			Ctx.Fail(GrassPath, TEXT("expected an array"));
			return;
		}
		if (Entries->Num() > FMantlePlaceLimits::MaxTerrainGrass)
		{
			Ctx.Fail(GrassPath, FString::Printf(TEXT("has %d entries; a Terrain holds at most %d"), Entries->Num(), FMantlePlaceLimits::MaxTerrainGrass));
		}

		TArray<FString> Maps;
		for (int32 EntryIndex = 0; EntryIndex < Entries->Num(); ++EntryIndex)
		{
			const FString EntryPath = Index(GrassPath, EntryIndex);
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (!(*Entries)[EntryIndex].IsValid() || !(*Entries)[EntryIndex]->TryGetObject(Entry))
			{
				Ctx.Fail(EntryPath, TEXT("expected an object"));
				continue;
			}
			RequireNoUnknownKeys(
				Ctx, *Entry,
				{ TEXT("map"), TEXT("channel"), TEXT("mesh"), TEXT("materials"), TEXT("density"), TEXT("scale"), TEXT("alignToSurface"),
					TEXT("randomYaw"), TEXT("cullDistance"), TEXT("castShadow") },
				EntryPath);

			FMantleTerrainGrass Parsed;
			if (RequireString(Ctx, *Entry, TEXT("map"), EntryPath, Parsed.Map))
			{
				if (Parsed.Map.IsEmpty())
				{
					Ctx.Fail(Join(EntryPath, TEXT("map")), TEXT("names no texture"));
				}
				else
				{
					// Ids are case-sensitive, and a TSet of FString compares them case-insensitively.
					bool bSeen = false;
					for (const FString& Seen : Maps)
					{
						bSeen = bSeen || Seen.Equals(Parsed.Map, ESearchCase::CaseSensitive);
					}
					if (!bSeen)
					{
						Maps.Add(Parsed.Map);
						if (Maps.Num() == FMantlePlaceLimits::MaxTerrainGrassMaps + 1)
						{
							Ctx.Fail(Join(EntryPath, TEXT("map")),
								FString::Printf(TEXT("is distinct map number %d; a Terrain's grass may use at most %d"), Maps.Num(),
									FMantlePlaceLimits::MaxTerrainGrassMaps));
						}
					}
				}
			}

			FString Channel;
			if (RequireString(Ctx, *Entry, TEXT("channel"), EntryPath, Channel))
			{
				if (Channel.Equals(TEXT("r"), ESearchCase::CaseSensitive)) { Parsed.Channel = 0; }
				else if (Channel.Equals(TEXT("g"), ESearchCase::CaseSensitive)) { Parsed.Channel = 1; }
				else if (Channel.Equals(TEXT("b"), ESearchCase::CaseSensitive)) { Parsed.Channel = 2; }
				else if (Channel.Equals(TEXT("a"), ESearchCase::CaseSensitive)) { Parsed.Channel = 3; }
				else
				{
					Ctx.Fail(Join(EntryPath, TEXT("channel")), FString::Printf(TEXT("'%s' is not r, g, b or a"), *Channel));
				}
			}

			if (RequireString(Ctx, *Entry, TEXT("mesh"), EntryPath, Parsed.Mesh) && Parsed.Mesh.IsEmpty())
			{
				Ctx.Fail(Join(EntryPath, TEXT("mesh")), TEXT("names no mesh"));
			}
			ReadMaterialSlots(Ctx, *Entry, EntryPath, Parsed.Materials);
			if (Parsed.Materials.Num() > FMantlePlaceLimits::MaxMaterialSlots)
			{
				Ctx.Fail(Join(EntryPath, TEXT("materials")), FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxMaterialSlots));
			}

			if (RequireNumber(Ctx, *Entry, TEXT("density"), EntryPath, Parsed.Density)
				&& !(Parsed.Density > 0.0 && Parsed.Density <= FMantlePlaceLimits::MaxTerrainGrassDensity))
			{
				Ctx.Fail(Join(EntryPath, TEXT("density")), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"),
					Parsed.Density, FMantlePlaceLimits::MaxTerrainGrassDensity));
			}

			// A pair out of order is refused by ReadRangePair; the cull distance's end must also pass its start.
			ReadRangePair(Ctx, *Entry, TEXT("scale"), EntryPath, FMantlePlaceLimits::MinScatterScale, FMantlePlaceLimits::MaxScatterScale,
				/*bIntegers*/ false, Parsed.MinScale, Parsed.MaxScale);
			if (ReadRangePair(Ctx, *Entry, TEXT("cullDistance"), EntryPath, 0.0, FMantlePlaceLimits::MaxTerrainGrassCullDistance,
				/*bIntegers*/ false, Parsed.CullStart, Parsed.CullEnd) && (*Entry)->HasField(TEXT("cullDistance"))
				&& !(Parsed.CullStart < Parsed.CullEnd))
			{
				Ctx.Fail(Join(EntryPath, TEXT("cullDistance")), FString::Printf(TEXT("end %g must be above start %g"), Parsed.CullEnd, Parsed.CullStart));
			}

			OptionalBool(*Entry, TEXT("alignToSurface"), Parsed.bAlignToSurface);
			OptionalBool(*Entry, TEXT("randomYaw"), Parsed.bRandomYaw);
			OptionalBool(*Entry, TEXT("castShadow"), Parsed.bCastShadow);
			Out.Add(MoveTemp(Parsed));
		}
	}

	/**
	 * A Terrain's properties: the schema's branch plus the rules it can't state, a weightmap
	 * whenever there is more than one layer and a weightmap2 exactly when there are more than
	 * four, reported at the paths the backend and validate.py use.
	 */
	void ParseTerrain(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleTerrainProps& P)
	{
		RequireNoUnknownKeys(Ctx, Props, { TEXT("heightfield"), TEXT("weightmap"), TEXT("weightmap2"), TEXT("holes"), TEXT("layers"), TEXT("castShadow"), TEXT("grass") }, Path);

		// An empty id could only fail later, at build, on every machine.
		if (RequireString(Ctx, Props, TEXT("heightfield"), Path, P.Heightfield) && P.Heightfield.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("heightfield")), TEXT("names no heightfield"));
		}
		const bool bHasWeightmap = Props->HasField(TEXT("weightmap"));
		if (bHasWeightmap && RequireString(Ctx, Props, TEXT("weightmap"), Path, P.Weightmap) && P.Weightmap.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("weightmap")), TEXT("names no texture"));
		}
		const bool bHasWeightmap2 = Props->HasField(TEXT("weightmap2"));
		if (bHasWeightmap2 && RequireString(Ctx, Props, TEXT("weightmap2"), Path, P.Weightmap2) && P.Weightmap2.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("weightmap2")), TEXT("names no texture"));
		}

		if (Props->HasField(TEXT("holes")) && RequireString(Ctx, Props, TEXT("holes"), Path, P.Holes) && P.Holes.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("holes")), TEXT("names no texture"));
		}

		const FString LayersPath = Join(Path, TEXT("layers"));
		const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
		if (!Props->TryGetArrayField(TEXT("layers"), Layers))
		{
			Ctx.Fail(LayersPath, TEXT("required array is missing or not an array"));
		}
		else
		{
			if (Layers->Num() < 1 || Layers->Num() > FMantlePlaceLimits::MaxTerrainLayers)
			{
				Ctx.Fail(LayersPath, FString::Printf(TEXT("has %d layers; a Terrain needs 1 to %d"), Layers->Num(), FMantlePlaceLimits::MaxTerrainLayers));
			}
			if (Layers->Num() > 1 && !bHasWeightmap)
			{
				Ctx.Fail(Join(Path, TEXT("weightmap")), TEXT("is required when a Terrain has more than one layer"));
			}
			if (Layers->Num() > 4 && !bHasWeightmap2)
			{
				Ctx.Fail(Join(Path, TEXT("weightmap2")), TEXT("is required when a Terrain has more than 4 layers"));
			}
			if (Layers->Num() <= 4 && bHasWeightmap2)
			{
				Ctx.Fail(Join(Path, TEXT("weightmap2")), FString::Printf(TEXT("is only for layers 4 to 7; this Terrain has %d layers"), Layers->Num()));
			}
			for (int32 LayerIndex = 0; LayerIndex < Layers->Num(); ++LayerIndex)
			{
				const FString LayerPath = Index(LayersPath, LayerIndex);
				const TSharedPtr<FJsonObject>* Layer = nullptr;
				if (!(*Layers)[LayerIndex].IsValid() || !(*Layers)[LayerIndex]->TryGetObject(Layer))
				{
					Ctx.Fail(LayerPath, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Layer, { TEXT("material"), TEXT("tiling"), TEXT("surface") }, LayerPath);
				FMantleTerrainLayer Parsed;
				if (RequireString(Ctx, *Layer, TEXT("material"), LayerPath, Parsed.Material) && Parsed.Material.IsEmpty())
				{
					Ctx.Fail(Join(LayerPath, TEXT("material")), TEXT("names no material"));
				}
				if ((*Layer)->HasField(TEXT("tiling")) && RequireNumber(Ctx, *Layer, TEXT("tiling"), LayerPath, Parsed.Tiling)
					&& (Parsed.Tiling <= 0.0 || Parsed.Tiling > FMantlePlaceLimits::MaxTerrainTilingCm))
				{
					Ctx.Fail(Join(LayerPath, TEXT("tiling")), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"),
						Parsed.Tiling, FMantlePlaceLimits::MaxTerrainTilingCm));
				}
				ReadSurface(Ctx, *Layer, LayerPath, Parsed.Surface);
				P.Layers.Add(MoveTemp(Parsed));
			}
		}
		OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);
		if (Props->HasField(TEXT("grass")))
		{
			ParseTerrainGrass(Ctx, Props, Path, P.Grass);
		}
	}

	/** A VoxelWorld block type: the schema's blockType, every rule reported at its own key. */
	void ParseVoxelBlockType(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantleVoxelBlockTypeProps& P)
	{
		RequireNoUnknownKeys(Ctx, Obj, { TEXT("name"), TEXT("all"), TEXT("top"), TEXT("side"), TEXT("bottom"), TEXT("render"), TEXT("solid"),
			TEXT("liquid"), TEXT("light"), TEXT("hardness"), TEXT("surface"), TEXT("drops"), TEXT("tags") }, Path);
		if (RequireString(Ctx, Obj, TEXT("name"), Path, P.Name))
		{
			bool bChars = !P.Name.IsEmpty() && P.Name.Len() <= FMantlePlaceLimits::MaxVoxelBlockNameLength;
			for (const TCHAR C : P.Name)
			{
				bChars &= (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '_';
			}
			if (!bChars)
			{
				Ctx.Fail(Join(Path, TEXT("name")), FString::Printf(TEXT("'%s' is not 1 to %d of a-z, 0-9 and _"), *P.Name, FMantlePlaceLimits::MaxVoxelBlockNameLength));
			}
			else if (P.Name == TEXT("air"))
			{
				Ctx.Fail(Join(Path, TEXT("name")), TEXT("'air' is the empty block, not a block type"));
			}
		}
		FString All;
		auto Tile = [&](const TCHAR* Key, FString& Out)
		{
			if (Obj->HasField(Key) && RequireString(Ctx, Obj, Key, Path, Out) && Out.IsEmpty())
			{
				Ctx.Fail(Join(Path, Key), TEXT("names no texture"));
			}
		};
		Tile(TEXT("all"), All);
		Tile(TEXT("top"), P.Top);
		Tile(TEXT("side"), P.Side);
		Tile(TEXT("bottom"), P.Bottom);
		if (All.IsEmpty() && (P.Top.IsEmpty() || P.Side.IsEmpty() || P.Bottom.IsEmpty()))
		{
			Ctx.Fail(Join(Path, TEXT("all")), TEXT("is required unless top, side and bottom are all given"));
		}
		for (FString* Face : { &P.Top, &P.Side, &P.Bottom })
		{
			if (Face->IsEmpty())
			{
				*Face = All;
			}
		}
		int32 Render = 0;
		OptionalChoice(Ctx, Obj, TEXT("render"), Path, { TEXT("opaque"), TEXT("cutout"), TEXT("translucent") }, Render);
		P.Render = EMantleVoxelRenderClass(Render);
		OptionalBool(Obj, TEXT("solid"), P.bSolid);
		OptionalBool(Obj, TEXT("liquid"), P.bLiquid);
		if (P.bLiquid && P.bSolid)
		{
			Ctx.Fail(Join(Path, TEXT("liquid")), TEXT("a liquid is not solid: give solid false with it"));
		}
		OptionalWhole(Ctx, Obj, TEXT("light"), Path, 0, FMantlePlaceLimits::MaxVoxelBlockLight, P.Light);
		if (Obj->HasField(TEXT("hardness")) && RequireNumber(Ctx, Obj, TEXT("hardness"), Path, P.Hardness)
			&& P.Hardness != -1.0 && (P.Hardness < 0.0 || P.Hardness > FMantlePlaceLimits::MaxVoxelBlockHardness))
		{
			Ctx.Fail(Join(Path, TEXT("hardness")), FString::Printf(TEXT("%g is neither -1 (unbreakable) nor 0 to %g seconds"), P.Hardness, FMantlePlaceLimits::MaxVoxelBlockHardness));
		}
		ReadSurface(Ctx, Obj, Path, P.Surface);
		if (Obj->HasField(TEXT("drops")) && RequireString(Ctx, Obj, TEXT("drops"), Path, P.Drops)
			&& (P.Drops.IsEmpty() || P.Drops.Len() > FMantlePlaceLimits::MaxVoxelBlockDropsLength))
		{
			Ctx.Fail(Join(Path, TEXT("drops")), FString::Printf(TEXT("is %d characters; 1 to %d"), P.Drops.Len(), FMantlePlaceLimits::MaxVoxelBlockDropsLength));
		}
		const TArray<TSharedPtr<FJsonValue>>* Tags = nullptr;
		if (Obj->HasField(TEXT("tags")))
		{
			if (!Obj->TryGetArrayField(TEXT("tags"), Tags))
			{
				Ctx.Fail(Join(Path, TEXT("tags")), TEXT("expected an array of strings"));
			}
			else if (Tags->Num() > FMantlePlaceLimits::MaxVoxelBlockTags)
			{
				Ctx.Fail(Join(Path, TEXT("tags")), FString::Printf(TEXT("has %d tags; at most %d"), Tags->Num(), FMantlePlaceLimits::MaxVoxelBlockTags));
			}
			else
			{
				for (int32 I = 0; I < Tags->Num(); ++I)
				{
					FString Tag;
					if (!(*Tags)[I].IsValid() || !(*Tags)[I]->TryGetString(Tag) || Tag.IsEmpty() || Tag.Len() > FMantlePlaceLimits::MaxVoxelBlockTagLength)
					{
						Ctx.Fail(Index(Join(Path, TEXT("tags")), I), FString::Printf(TEXT("expected a string of 1 to %d characters"), FMantlePlaceLimits::MaxVoxelBlockTagLength));
						continue;
					}
					P.Tags.Add(Tag);
				}
			}
		}
	}

	/** A VoxelWorld's properties: the schema's branch; one per place and a still transform are checked with the place. */
	void ParseVoxelWorld(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleVoxelWorldProps& P)
	{
		RequireNoUnknownKeys(Ctx, Props, { TEXT("size"), TEXT("blockTypes"), TEXT("world"), TEXT("tileSize"), TEXT("filter"), TEXT("edit"),
			TEXT("persistence"), TEXT("look") }, Path);
		const FString SizePath = Join(Path, TEXT("size"));
		const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
		if (!Props->TryGetArrayField(TEXT("size"), Size) || Size->Num() != 3)
		{
			Ctx.Fail(SizePath, TEXT("required [x, y, z] in blocks is missing or not 3 numbers"));
		}
		else
		{
			const int32 Max[3] = { FMantlePlaceLimits::MaxVoxelWorldSizeXY, FMantlePlaceLimits::MaxVoxelWorldSizeXY, FMantlePlaceLimits::MaxVoxelWorldSizeZ };
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				double Value = 0.0;
				const int32 Step = FMantlePlaceLimits::VoxelSectionSize;
				if (!(*Size)[Axis].IsValid() || !(*Size)[Axis]->TryGetNumber(Value) || Value != FMath::RoundToDouble(Value)
					|| Value < Step || Value > Max[Axis] || int32(Value) % Step != 0)
				{
					Ctx.Fail(Index(SizePath, Axis), FString::Printf(TEXT("expected a multiple of %d blocks from %d to %d"), Step, Step, Max[Axis]));
					continue;
				}
				P.Size[Axis] = int32(Value);
			}
		}
		const FString TypesPath = Join(Path, TEXT("blockTypes"));
		const TArray<TSharedPtr<FJsonValue>>* Types = nullptr;
		if (!Props->TryGetArrayField(TEXT("blockTypes"), Types))
		{
			Ctx.Fail(TypesPath, TEXT("required array is missing or not an array"));
		}
		else if (Types->Num() < 1 || Types->Num() > FMantlePlaceLimits::MaxVoxelBlockTypes)
		{
			Ctx.Fail(TypesPath, FString::Printf(TEXT("has %d block types; a VoxelWorld needs 1 to %d"), Types->Num(), FMantlePlaceLimits::MaxVoxelBlockTypes));
		}
		else
		{
			TSet<FString> Names;
			for (int32 I = 0; I < Types->Num(); ++I)
			{
				const FString TypePath = Index(TypesPath, I);
				const TSharedPtr<FJsonObject>* Type = nullptr;
				if (!(*Types)[I].IsValid() || !(*Types)[I]->TryGetObject(Type))
				{
					Ctx.Fail(TypePath, TEXT("expected an object"));
					continue;
				}
				FMantleVoxelBlockTypeProps Parsed;
				ParseVoxelBlockType(Ctx, *Type, TypePath, Parsed);
				if (!Parsed.Name.IsEmpty())
				{
					bool bAlready = false;
					Names.Add(Parsed.Name, &bAlready);
					if (bAlready)
					{
						Ctx.Fail(Join(TypePath, TEXT("name")), FString::Printf(TEXT("'%s' names an earlier block type too"), *Parsed.Name));
					}
				}
				P.BlockTypes.Add(MoveTemp(Parsed));
			}
			const int32 Tiles = P.TileTextures().Num();
			if (Tiles > FMantlePlaceLimits::MaxVoxelTileTextures)
			{
				Ctx.Fail(TypesPath, FString::Printf(TEXT("use %d different tile textures; at most %d"), Tiles, FMantlePlaceLimits::MaxVoxelTileTextures));
			}
		}
		if (Props->HasField(TEXT("world")) && RequireString(Ctx, Props, TEXT("world"), Path, P.World) && P.World.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("world")), TEXT("names no VoxelWorldData"));
		}
		if (Props->HasField(TEXT("tileSize")))
		{
			int32 TileSize = 0;
			OptionalWhole(Ctx, Props, TEXT("tileSize"), Path, 16, 128, TileSize);
			if (TileSize != 0 && TileSize != 16 && TileSize != 32 && TileSize != 64 && TileSize != 128)
			{
				Ctx.Fail(Join(Path, TEXT("tileSize")), FString::Printf(TEXT("%d is not 16, 32, 64 or 128"), TileSize));
			}
			else if (TileSize != 0)
			{
				P.TileSize = TileSize;
			}
		}
		int32 Filter = 0;
		OptionalChoice(Ctx, Props, TEXT("filter"), Path, { TEXT("nearest"), TEXT("linear") }, Filter);
		P.bLinearFilter = Filter == 1;
		int32 Edit = 0;
		OptionalChoice(Ctx, Props, TEXT("edit"), Path, { TEXT("all"), TEXT("none"), TEXT("script") }, Edit);
		P.Edit = EMantleVoxelEdit(Edit);
		int32 Persistence = 0;
		OptionalChoice(Ctx, Props, TEXT("persistence"), Path, { TEXT("none"), TEXT("server"), TEXT("place") }, Persistence);
		P.Persistence = EMantleVoxelPersistence(Persistence);
		int32 Look = 0;
		OptionalChoice(Ctx, Props, TEXT("look"), Path, { TEXT("blocky"), TEXT("smooth") }, Look);
		P.bSmooth = Look == 1;
		if (P.bSmooth && P.BlockTypes.Num() > FMantlePlaceLimits::MaxVoxelSmoothMaterials)
		{
			Ctx.Fail(TypesPath, FString::Printf(TEXT("has %d block types; a smooth VoxelWorld's are its ground materials, at most %d"), P.BlockTypes.Num(),
				FMantlePlaceLimits::MaxVoxelSmoothMaterials));
		}
	}

	/** Two numbers at Path (a path point, an exclusion's center or half extent); false, reported, when it is not. */
	bool ReadScatterPair(FParseContext& Ctx, const TSharedPtr<FJsonValue>& Value, const FString& Path, FVector2D& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(Array) || Array->Num() != 2
			|| (*Array)[0]->Type != EJson::Number || (*Array)[1]->Type != EJson::Number)
		{
			Ctx.Fail(Path, TEXT("expected two numbers [x, y]"));
			return false;
		}
		Out = FVector2D((*Array)[0]->AsNumber(), (*Array)[1]->AsNumber());
		return true;
	}

	/** A number in [-MaxScatterCoordinate, MaxScatterCoordinate], or reported. */
	bool CheckScatterCoordinate(FParseContext& Ctx, const double Value, const FString& Path)
	{
		if (!(FMath::Abs(Value) <= FMantlePlaceLimits::MaxScatterCoordinate))
		{
			Ctx.Fail(Path, FString::Printf(TEXT("%g is outside the permitted range [-%g, %g]"), Value, FMantlePlaceLimits::MaxScatterCoordinate,
				FMantlePlaceLimits::MaxScatterCoordinate));
			return false;
		}
		return true;
	}

	/** A "path" key: 2 to MaxScatterPathPoints [x, y] points, each reported at its own path. */
	void ReadScatterPath(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Object, const FString& Path, TArray<FVector2D>& Out)
	{
		const FString PointsPath = Join(Path, TEXT("path"));
		const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
		if (!Object->TryGetArrayField(TEXT("path"), Points))
		{
			Ctx.Fail(PointsPath, TEXT("required array is missing or not an array"));
			return;
		}
		if (Points->Num() < 2 || Points->Num() > FMantlePlaceLimits::MaxScatterPathPoints)
		{
			Ctx.Fail(PointsPath, FString::Printf(TEXT("has %d points; a path takes 2 to %d"), Points->Num(), FMantlePlaceLimits::MaxScatterPathPoints));
		}
		for (int32 PointIndex = 0; PointIndex < Points->Num(); ++PointIndex)
		{
			FVector2D Point;
			const FString PointPath = Index(PointsPath, PointIndex);
			if (ReadScatterPair(Ctx, (*Points)[PointIndex], PointPath, Point))
			{
				CheckScatterCoordinate(Ctx, Point.X, Index(PointPath, 0));
				CheckScatterCoordinate(Ctx, Point.Y, Index(PointPath, 1));
				Out.Add(Point);
			}
		}
	}

	/**
	 * A Scatter's drawDistance, terrain placement, shape, exclusions and clusters (#169): each key at its own path,
	 * a key that needs another refused, as validate.py and the backend do.
	 */
	void ParseScatterPlacementAndShape(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleScatterParams& P)
	{
		if (const TSharedPtr<FJsonValue> Distance = Props->TryGetField(TEXT("drawDistance")))
		{
			const FString DistancePath = Join(Path, TEXT("drawDistance"));
			if (Distance->Type != EJson::Number)
			{
				Ctx.Fail(DistancePath, TEXT("must be a number"));
			}
			else if (const double Value = Distance->AsNumber(); !(Value > 0.0 && Value <= FMantlePlaceLimits::MaxDrawDistance))
			{
				Ctx.Fail(DistancePath, FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Value, FMantlePlaceLimits::MaxDrawDistance));
			}
			else
			{
				P.DrawDistance = Value;
			}
		}

		if (Props->HasField(TEXT("placement")))
		{
			FString Placement;
			if (RequireString(Ctx, Props, TEXT("placement"), Path, Placement) && !FMantleScatter::ParsePlacement(Placement, P.Placement))
			{
				Ctx.Fail(Join(Path, TEXT("placement")), FString::Printf(TEXT("'%s' is not box or terrain"), *Placement));
			}
		}
		const bool bTerrain = P.Placement == EMantleScatterPlacement::Terrain;
		ReadOptionalRange(Ctx, Props, TEXT("maxSlopeDegrees"), Path, 0.0, 90.0, P.MaxSlopeDegrees);
		// The minimum slope (#188): 0 to 90 and at most the maximum, reported at the maximum like the height pair.
		ReadOptionalRange(Ctx, Props, TEXT("minSlopeDegrees"), Path, 0.0, 90.0, P.MinSlopeDegrees);
		if (Props->HasField(TEXT("minSlopeDegrees")) && Props->HasField(TEXT("maxSlopeDegrees")) && P.MaxSlopeDegrees < P.MinSlopeDegrees)
		{
			Ctx.Fail(Join(Path, TEXT("maxSlopeDegrees")),
				FString::Printf(TEXT("maxSlopeDegrees %g is below minSlopeDegrees %g"), P.MaxSlopeDegrees, P.MinSlopeDegrees));
		}
		for (const TCHAR* Key : { TEXT("minHeight"), TEXT("maxHeight") })
		{
			if (!Props->HasField(Key))
			{
				continue;
			}
			double Height = 0.0;
			if (RequireNumber(Ctx, Props, Key, Path, Height) && CheckScatterCoordinate(Ctx, Height, Join(Path, Key)))
			{
				(Key[1] == TEXT('i') ? P.MinHeight : P.MaxHeight) = Height;
			}
		}
		if (P.MinHeight.IsSet() && P.MaxHeight.IsSet() && P.MinHeight.GetValue() > P.MaxHeight.GetValue())
		{
			Ctx.Fail(Join(Path, TEXT("maxHeight")),
				FString::Printf(TEXT("maxHeight %g is below minHeight %g"), P.MaxHeight.GetValue(), P.MinHeight.GetValue()));
		}
		// The paint-layer filter (#187): a layer index and a lower and/or upper weight; each needs the other.
		if (Props->HasField(TEXT("paintLayer")))
		{
			double Layer = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("paintLayer"), Path, Layer))
			{
				ReadBoundedInt(Ctx, Layer, 0, FMantlePlaceLimits::MaxTerrainLayers - 1, Join(Path, TEXT("paintLayer")), P.PaintLayer);
			}
		}
		for (const TCHAR* Key : { TEXT("minLayerWeight"), TEXT("maxLayerWeight") })
		{
			if (!Props->HasField(Key))
			{
				continue;
			}
			double Weight = 0.0;
			if (RequireNumber(Ctx, Props, Key, Path, Weight))
			{
				RangeCheck(Ctx, Weight, 0.0, 1.0, Join(Path, Key));
				(Key[1] == TEXT('i') ? P.MinLayerWeight : P.MaxLayerWeight) = Weight;
			}
		}
		if (P.MinLayerWeight.IsSet() && P.MaxLayerWeight.IsSet() && P.MinLayerWeight.GetValue() > P.MaxLayerWeight.GetValue())
		{
			Ctx.Fail(Join(Path, TEXT("maxLayerWeight")),
				FString::Printf(TEXT("maxLayerWeight %g is below minLayerWeight %g"), P.MaxLayerWeight.GetValue(), P.MinLayerWeight.GetValue()));
		}
		if (Props->HasField(TEXT("paintLayer")) && !Props->HasField(TEXT("minLayerWeight")) && !Props->HasField(TEXT("maxLayerWeight")))
		{
			Ctx.Fail(Join(Path, TEXT("paintLayer")), TEXT("paintLayer needs minLayerWeight or maxLayerWeight"));
		}
		for (const TCHAR* Key : { TEXT("minLayerWeight"), TEXT("maxLayerWeight") })
		{
			if (Props->HasField(Key) && !Props->HasField(TEXT("paintLayer")))
			{
				Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("%s needs paintLayer"), Key));
			}
		}
		if (!bTerrain)
		{
			for (const TCHAR* Key : { TEXT("maxSlopeDegrees"), TEXT("minSlopeDegrees"), TEXT("minHeight"), TEXT("maxHeight"), TEXT("paintLayer"), TEXT("minLayerWeight"), TEXT("maxLayerWeight") })
			{
				if (Props->HasField(Key))
				{
					Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("%s only applies where placement is \"terrain\""), Key));
				}
			}
			// alignment is parsed before placement, so the ground alignment (#188) is checked here, at its own key.
			if (P.Alignment == EMantleScatterAlignment::Ground)
			{
				Ctx.Fail(Join(Path, TEXT("alignment")), TEXT("alignment ground only applies where placement is \"terrain\""));
			}
		}

		if (Props->HasField(TEXT("shape")))
		{
			FString Shape;
			if (RequireString(Ctx, Props, TEXT("shape"), Path, Shape) && !FMantleScatter::ParseShape(Shape, P.Shape))
			{
				Ctx.Fail(Join(Path, TEXT("shape")), FString::Printf(TEXT("'%s' is not box, disc or path"), *Shape));
			}
		}
		const auto RefuseUnlessShape = [&](const TCHAR* Key, const EMantleScatterShape Needed)
		{
			if (Props->HasField(Key) && P.Shape != Needed)
			{
				Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("%s is only used where shape is \"%s\""), Key, FMantleScatter::ShapeName(Needed)));
				return false;
			}
			return true;
		};
		if (RefuseUnlessShape(TEXT("radius"), EMantleScatterShape::Disc))
		{
			if (P.Shape == EMantleScatterShape::Disc)
			{
				if (RequireNumber(Ctx, Props, TEXT("radius"), Path, P.Radius)
					&& !(P.Radius > 0.0 && P.Radius <= FMantlePlaceLimits::MaxScatterRadius))
				{
					Ctx.Fail(Join(Path, TEXT("radius")),
						FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), P.Radius, FMantlePlaceLimits::MaxScatterRadius));
				}
			}
		}
		const bool bPathOk = RefuseUnlessShape(TEXT("path"), EMantleScatterShape::Path);
		const bool bWidthOk = RefuseUnlessShape(TEXT("width"), EMantleScatterShape::Path);
		if (bPathOk && P.Shape == EMantleScatterShape::Path)
		{
			ReadScatterPath(Ctx, Props, Path, P.Path);
		}
		if (bWidthOk && P.Shape == EMantleScatterShape::Path
			&& RequireNumber(Ctx, Props, TEXT("width"), Path, P.Width)
			&& !(P.Width > 0.0 && P.Width <= FMantlePlaceLimits::MaxScatterPathWidth))
		{
			Ctx.Fail(Join(Path, TEXT("width")),
				FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), P.Width, FMantlePlaceLimits::MaxScatterPathWidth));
		}

		// pathStep (#190): a fixed step along a path, 1 cm to the coordinate range; only where shape is path.
		if (RefuseUnlessShape(TEXT("pathStep"), EMantleScatterShape::Path) && P.Shape == EMantleScatterShape::Path && Props->HasField(TEXT("pathStep")))
		{
			double Step = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("pathStep"), Path, Step))
			{
				if (!(Step >= FMantlePlaceLimits::MinScatterPathStep && Step <= FMantlePlaceLimits::MaxScatterCoordinate))
				{
					Ctx.Fail(Join(Path, TEXT("pathStep")), FString::Printf(TEXT("%g is outside the permitted range [%g, %g]"), Step,
						FMantlePlaceLimits::MinScatterPathStep, FMantlePlaceLimits::MaxScatterCoordinate));
				}
				else
				{
					P.PathStep = Step;
				}
			}
		}
		if (Props->HasField(TEXT("minSpacing")))
		{
			double Value = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("minSpacing"), Path, Value))
			{
				if (!(Value > 0.0 && Value <= FMantlePlaceLimits::MaxScatterMinSpacing))
				{
					Ctx.Fail(Join(Path, TEXT("minSpacing")),
						FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Value, FMantlePlaceLimits::MaxScatterMinSpacing));
				}
				else
				{
					P.MinSpacing = Value;
				}
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* Exclusions = nullptr;
		if (Props->HasField(TEXT("exclusions")))
		{
			const FString ExclusionsPath = Join(Path, TEXT("exclusions"));
			if (!Props->TryGetArrayField(TEXT("exclusions"), Exclusions))
			{
				Ctx.Fail(ExclusionsPath, TEXT("expected an array"));
			}
			else
			{
				if (Exclusions->Num() > FMantlePlaceLimits::MaxScatterExclusions)
				{
					Ctx.Fail(ExclusionsPath, FString::Printf(TEXT("has %d exclusions; a Scatter takes at most %d"), Exclusions->Num(),
						FMantlePlaceLimits::MaxScatterExclusions));
				}
				for (int32 ExclusionIndex = 0; ExclusionIndex < Exclusions->Num(); ++ExclusionIndex)
				{
					const FString ExclusionPath = Index(ExclusionsPath, ExclusionIndex);
					const TSharedPtr<FJsonObject>* Exclusion = nullptr;
					if (!(*Exclusions)[ExclusionIndex].IsValid() || !(*Exclusions)[ExclusionIndex]->TryGetObject(Exclusion))
					{
						Ctx.Fail(ExclusionPath, TEXT("expected an object"));
						continue;
					}
					RequireNoUnknownKeys(Ctx, *Exclusion, { TEXT("center"), TEXT("halfExtent") }, ExclusionPath);
					FMantleScatterExclusion Parsed;
					const FString CenterPath = Join(ExclusionPath, TEXT("center"));
					const FString HalfPath = Join(ExclusionPath, TEXT("halfExtent"));
					if (ReadScatterPair(Ctx, (*Exclusion)->TryGetField(TEXT("center")), CenterPath, Parsed.Center))
					{
						CheckScatterCoordinate(Ctx, Parsed.Center.X, Index(CenterPath, 0));
						CheckScatterCoordinate(Ctx, Parsed.Center.Y, Index(CenterPath, 1));
					}
					if (ReadScatterPair(Ctx, (*Exclusion)->TryGetField(TEXT("halfExtent")), HalfPath, Parsed.HalfExtent))
					{
						for (int32 Axis = 0; Axis < 2; ++Axis)
						{
							const double Half = Axis == 0 ? Parsed.HalfExtent.X : Parsed.HalfExtent.Y;
							if (!(Half > 0.0 && Half <= FMantlePlaceLimits::MaxScatterHalfExtent))
							{
								Ctx.Fail(Index(HalfPath, Axis), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Half,
									FMantlePlaceLimits::MaxScatterHalfExtent));
							}
						}
					}
					P.Exclusions.Add(Parsed);
				}
			}
		}

		// pathExclusions (#190): strips no instance stands in, each a polyline of 2 to 64 points and a width.
		if (Props->HasField(TEXT("pathExclusions")))
		{
			const FString StripsPath = Join(Path, TEXT("pathExclusions"));
			const TArray<TSharedPtr<FJsonValue>>* Strips = nullptr;
			if (!Props->TryGetArrayField(TEXT("pathExclusions"), Strips))
			{
				Ctx.Fail(StripsPath, TEXT("expected an array"));
			}
			else
			{
				if (Strips->Num() > FMantlePlaceLimits::MaxScatterExclusions)
				{
					Ctx.Fail(StripsPath, FString::Printf(TEXT("has %d path exclusions; a Scatter takes at most %d"), Strips->Num(),
						FMantlePlaceLimits::MaxScatterExclusions));
				}
				for (int32 StripIndex = 0; StripIndex < Strips->Num(); ++StripIndex)
				{
					const FString StripPath = Index(StripsPath, StripIndex);
					const TSharedPtr<FJsonObject>* Strip = nullptr;
					if (!(*Strips)[StripIndex].IsValid() || !(*Strips)[StripIndex]->TryGetObject(Strip))
					{
						Ctx.Fail(StripPath, TEXT("expected an object"));
						continue;
					}
					RequireNoUnknownKeys(Ctx, *Strip, { TEXT("path"), TEXT("width") }, StripPath);
					FMantleScatterPathExclusion Parsed;
					ReadScatterPath(Ctx, *Strip, StripPath, Parsed.Path);
					if (RequireNumber(Ctx, *Strip, TEXT("width"), StripPath, Parsed.Width)
						&& !(Parsed.Width > 0.0 && Parsed.Width <= FMantlePlaceLimits::MaxScatterPathWidth))
					{
						Ctx.Fail(Join(StripPath, TEXT("width")),
							FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Parsed.Width, FMantlePlaceLimits::MaxScatterPathWidth));
					}
					P.PathExclusions.Add(MoveTemp(Parsed));
				}
			}
		}

		if (const TSharedPtr<FJsonValue> Collision = Props->TryGetField(TEXT("collision")))
		{
			if (Collision->Type != EJson::Boolean)
			{
				Ctx.Fail(Join(Path, TEXT("collision")), TEXT("must be true or false"));
			}
			else
			{
				P.bCollision = Collision->AsBool();
			}
		}

		const bool bHasCount = Props->HasField(TEXT("clusterCount"));
		const bool bHasRadius = Props->HasField(TEXT("clusterRadius"));
		if (bHasCount)
		{
			double Count = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("clusterCount"), Path, Count))
			{
				ReadBoundedInt(Ctx, Count, 1, FMantlePlaceLimits::MaxScatterClusters, Join(Path, TEXT("clusterCount")), P.ClusterCount);
			}
		}
		if (bHasRadius
			&& RequireNumber(Ctx, Props, TEXT("clusterRadius"), Path, P.ClusterRadius)
			&& !(P.ClusterRadius > 0.0 && P.ClusterRadius <= FMantlePlaceLimits::MaxScatterClusterRadius))
		{
			Ctx.Fail(Join(Path, TEXT("clusterRadius")),
				FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), P.ClusterRadius, FMantlePlaceLimits::MaxScatterClusterRadius));
		}
		if (bHasCount != bHasRadius)
		{
			Ctx.Fail(Join(Path, bHasCount ? TEXT("clusterRadius") : TEXT("clusterCount")), TEXT("clusterCount and clusterRadius go together"));
		}
		// Clusters pick random places; a fixed step along a path (#190) does not (reported at the count, whatever else is wrong with the step).
		if (bHasCount && Props->HasField(TEXT("pathStep")))
		{
			Ctx.Fail(Join(Path, TEXT("clusterCount")), TEXT("clusterCount cannot be combined with pathStep: instances sit at a fixed step"));
		}
	}

	/**
	 * A Scatter's properties: the schema's branch plus the rules it can't state (a scale range in
	 * order, at least one mesh that weighs more than 0, and the instance count its box and density make),
	 * each reported at the path the backend and validate.py use. An optional key left out keeps
	 * FMantleScatterParams' default, the schema's.
	 */
	void ParseScatter(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleScatterParams& P)
	{
		RequireNoUnknownKeys(
			Ctx, Props,
			{ TEXT("seed"), TEXT("halfExtent"), TEXT("density"), TEXT("scale"), TEXT("alignment"), TEXT("maxTilt"), TEXT("meshes"),
				TEXT("drawDistance"), TEXT("placement"), TEXT("maxSlopeDegrees"), TEXT("minSlopeDegrees"), TEXT("minHeight"), TEXT("maxHeight"), TEXT("paintLayer"), TEXT("minLayerWeight"), TEXT("maxLayerWeight"), TEXT("shape"),
				TEXT("radius"), TEXT("path"), TEXT("width"), TEXT("exclusions"), TEXT("clusterCount"), TEXT("clusterRadius"), TEXT("collision"),
				TEXT("minSpacing"), TEXT("pathStep"), TEXT("pathExclusions") },
			Path);
		const int32 ErrorsBefore = Ctx.Errors.Num();

		if (Props->HasField(TEXT("seed")))
		{
			double Seed = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("seed"), Path, Seed))
			{
				ReadBoundedInt(Ctx, Seed, 0, FMantlePlaceLimits::MaxScatterSeed, Join(Path, TEXT("seed")), P.Seed);
			}
		}

		TArray<double> Half;
		if (ReadNumberArray(Ctx, Props, TEXT("halfExtent"), 3, Path, Half))
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				// X and Y above 0, Z (a flat layer's) 0 or more.
				const bool bTooSmall = Axis < 2 ? !(Half[Axis] > 0.0) : !(Half[Axis] >= 0.0);
				if (bTooSmall || Half[Axis] > FMantlePlaceLimits::MaxScatterHalfExtent)
				{
					Ctx.Fail(Index(Join(Path, TEXT("halfExtent")), Axis),
						FString::Printf(TEXT("%g is outside the permitted range %s0, %g]"), Half[Axis], Axis < 2 ? TEXT("(") : TEXT("["),
							FMantlePlaceLimits::MaxScatterHalfExtent));
				}
			}
			P.HalfExtent = FVector(Half[0], Half[1], Half[2]);
		}

		if (RequireNumber(Ctx, Props, TEXT("density"), Path, P.Density) && !(P.Density >= 0.0))
		{
			Ctx.Fail(Join(Path, TEXT("density")), FString::Printf(TEXT("%g must be 0 or more instances per square meter"), P.Density));
		}
		ReadRangePair(Ctx, Props, TEXT("scale"), Path, FMantlePlaceLimits::MinScatterScale, FMantlePlaceLimits::MaxScatterScale,
			/*bIntegers*/ false, P.MinScale, P.MaxScale);

		if (Props->HasField(TEXT("alignment")))
		{
			FString Alignment;
			if (RequireString(Ctx, Props, TEXT("alignment"), Path, Alignment) && !FMantleScatter::ParseAlignment(Alignment, P.Alignment))
			{
				Ctx.Fail(Join(Path, TEXT("alignment")), FString::Printf(TEXT("'%s' is not upright, tilted, tumbled or ground"), *Alignment));
			}
		}
		ReadOptionalRange(Ctx, Props, TEXT("maxTilt"), Path, 0.0, FMantlePlaceLimits::MaxScatterTilt, P.MaxTiltDegrees);
		ParseScatterPlacementAndShape(Ctx, Props, Path, P);

		const FString MeshesPath = Join(Path, TEXT("meshes"));
		const TArray<TSharedPtr<FJsonValue>>* Meshes = nullptr;
		if (!Props->TryGetArrayField(TEXT("meshes"), Meshes))
		{
			Ctx.Fail(MeshesPath, TEXT("required array is missing or not an array"));
		}
		else
		{
			if (Meshes->Num() < 1 || Meshes->Num() > FMantlePlaceLimits::MaxScatterMeshes)
			{
				Ctx.Fail(MeshesPath, FString::Printf(TEXT("has %d meshes; a Scatter takes 1 to %d"), Meshes->Num(), FMantlePlaceLimits::MaxScatterMeshes));
			}
			int32 TotalWeight = 0;
			for (int32 MeshIndex = 0; MeshIndex < Meshes->Num(); ++MeshIndex)
			{
				const FString MeshPath = Index(MeshesPath, MeshIndex);
				const TSharedPtr<FJsonObject>* Mesh = nullptr;
				if (!(*Meshes)[MeshIndex].IsValid() || !(*Meshes)[MeshIndex]->TryGetObject(Mesh))
				{
					Ctx.Fail(MeshPath, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Mesh, { TEXT("mesh"), TEXT("weight"), TEXT("materials") }, MeshPath);
				FMantleScatterMesh Parsed;
				// An empty id could only fail later, at build, on every machine.
				if (RequireString(Ctx, *Mesh, TEXT("mesh"), MeshPath, Parsed.MeshId) && Parsed.MeshId.IsEmpty())
				{
					Ctx.Fail(Join(MeshPath, TEXT("mesh")), TEXT("names no mesh"));
				}
				if ((*Mesh)->HasField(TEXT("weight")))
				{
					double Weight = 0.0;
					if (RequireNumber(Ctx, *Mesh, TEXT("weight"), MeshPath, Weight))
					{
						ReadBoundedInt(Ctx, Weight, 0, FMantlePlaceLimits::MaxScatterMeshWeight, Join(MeshPath, TEXT("weight")), Parsed.Weight);
					}
				}
				ReadMaterialSlots(Ctx, *Mesh, MeshPath, Parsed.Materials);
				if (Parsed.Materials.Num() > FMantlePlaceLimits::MaxMaterialSlots)
				{
					Ctx.Fail(Join(MeshPath, TEXT("materials")), FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxMaterialSlots));
				}
				TotalWeight += FMath::Max(Parsed.Weight, 0);
				P.Meshes.Add(MoveTemp(Parsed));
			}
			if (Meshes->Num() > 0 && TotalWeight == 0)
			{
				Ctx.Fail(MeshesPath, TEXT("every mesh weighs 0; at least one must weigh more"));
			}
		}

		// The instance count its box and density make, once everything it depends on read cleanly.
		FString Why;
		if (Ctx.Errors.Num() == ErrorsBefore && FMantleScatter::CountFor(P, Why) < 0)
		{
			// A path step's count is the step's (#190): reported there, as validate.py and the backend do.
			Ctx.Fail(Join(Path, P.PathStep > 0.0 ? TEXT("pathStep") : TEXT("density")), Why);
		}
	}

	/** An optional [x, y] extent, each axis in [FMantlePlaceLimits::MinWaterExtent, MaxWaterExtent] (a WaterBody's oceanExtent, the Water Zone's zoneExtent). */
	void ReadWaterExtent2(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, TOptional<FVector2D>& Out)
	{
		if (!Obj->HasField(Key))
		{
			return;
		}
		TArray<double> Values;
		if (!ReadNumberArray(Ctx, Obj, Key, 2, Path, Values))
		{
			return;
		}
		const int32 ErrorsBefore = Ctx.Errors.Num();
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			RangeCheck(Ctx, Values[Axis], FMantlePlaceLimits::MinWaterExtent, FMantlePlaceLimits::MaxWaterExtent, Index(Join(Path, Key), Axis));
		}
		if (Ctx.Errors.Num() == ErrorsBefore)
		{
			Out = FVector2D(Values[0], Values[1]);
		}
	}

	/** A required [x, y, z] of any numbers (a spline point's location or tangent). */
	void ReadWaterVector(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, FVector& Out)
	{
		TArray<double> Values;
		if (ReadNumberArray(Ctx, Obj, Key, 3, Path, Values))
		{
			Out = FVector(Values[0], Values[1], Values[2]);
		}
	}

	/** An optional linear RGB color (a WaterBody's look): a color left out is left unset. */
	void ReadWaterLookColor(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Look, const TCHAR* Key, const FString& Path, TOptional<FLinearColor>& Out)
	{
		if (!Look->HasField(Key))
		{
			return;
		}
		FLinearColor Color;
		if (ReadColor(Ctx, Look, Key, Path, Color))
		{
			Out = Color;
		}
	}

	/** One spline point of a WaterBody: width and velocity are a river's, and a river's width is required. */
	void ParseWaterSplinePoint(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Point, const FString& Path, bool bTypeKnown,
		EMantleWaterBodyType Type, FMantleWaterSplinePoint& P)
	{
		RequireNoUnknownKeys(Ctx, Point,
			{ TEXT("location"), TEXT("arriveTangent"), TEXT("leaveTangent"), TEXT("depth"), TEXT("width"), TEXT("velocity"), TEXT("interp") },
			Path);
		ReadWaterVector(Ctx, Point, TEXT("location"), Path, P.Location);
		ReadWaterVector(Ctx, Point, TEXT("arriveTangent"), Path, P.ArriveTangent);
		ReadWaterVector(Ctx, Point, TEXT("leaveTangent"), Path, P.LeaveTangent);
		if (RequireNumber(Ctx, Point, TEXT("depth"), Path, P.Depth))
		{
			RangeCheck(Ctx, P.Depth, FMantlePlaceLimits::MinWaterSplineDepth, FMantlePlaceLimits::MaxWaterSplineDepth, Join(Path, TEXT("depth")));
		}
		const bool bRiver = bTypeKnown && Type == EMantleWaterBodyType::River;
		if (bTypeKnown && !bRiver)
		{
			for (const TCHAR* Key : { TEXT("width"), TEXT("velocity") })
			{
				if (Point->HasField(Key))
				{
					Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("is not used by a %s body"), MantleWaterBodyTypeToString(Type)));
				}
			}
		}
		else
		{
			if (bRiver)
			{
				if (!Point->HasField(TEXT("width")))
				{
					Ctx.Fail(Join(Path, TEXT("width")), TEXT("is required by a river body"));
				}
			}
			ReadProbeNumber(Ctx, Point, TEXT("width"), Path, FMantlePlaceLimits::MinWaterRiverWidth, FMantlePlaceLimits::MaxWaterRiverWidth, P.Width);
			ReadProbeNumber(Ctx, Point, TEXT("velocity"), Path, 0.0, FMantlePlaceLimits::MaxWaterRiverVelocity, P.Velocity);
		}
		FString Interp;
		if (Point->HasField(TEXT("interp")))
		{
			if (!Point->TryGetStringField(TEXT("interp"), Interp) || !MantleParseWaterSplinePointType(Interp, P.Interp))
			{
				Ctx.Fail(Join(Path, TEXT("interp")), TEXT("is not curve, linear, constant, curveClamped or curveCustomTangent"));
			}
		}
	}

	/**
	 * A WaterBody's properties: the schema's branch and its `if`/`not`, each failure reported at the
	 * key as the backend does. bodyType decides which keys apply: lake, river and ocean take a spline and refuse a mesh,
	 * custom takes a mesh and refuses a spline; width and velocity are a river point's; waves are never a river's;
	 * collisionExtent, oceanExtent and centerOnZone are an ocean's. A key left out keeps FMantleWaterBodyProps' default.
	 */
	void ParseWaterBody(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleWaterBodyProps& P)
	{
		RequireNoUnknownKeys(Ctx, Props,
			{ TEXT("bodyType"), TEXT("spline"), TEXT("mesh"), TEXT("waves"), TEXT("look"), TEXT("collision"),
			  TEXT("collisionHeightOffset"), TEXT("collisionExtent"), TEXT("oceanExtent"), TEXT("centerOnZone") },
			Path);

		bool bTypeKnown = false;
		FString BodyType;
		if (RequireString(Ctx, Props, TEXT("bodyType"), Path, BodyType))
		{
			bTypeKnown = MantleParseWaterBodyType(BodyType, P.BodyType);
			if (!bTypeKnown)
			{
				Ctx.Fail(Join(Path, TEXT("bodyType")), FString::Printf(TEXT("'%s' is not a water body type (lake, river, ocean or custom)"), *BodyType));
			}
		}
		if (bTypeKnown)
		{
			const bool bCustom = P.BodyType == EMantleWaterBodyType::Custom;
			const TCHAR* const Name = MantleWaterBodyTypeToString(P.BodyType);
			if (!Props->HasField(bCustom ? TEXT("mesh") : TEXT("spline")))
			{
				Ctx.Fail(Join(Path, bCustom ? TEXT("mesh") : TEXT("spline")), FString::Printf(TEXT("is required by a %s body"), Name));
			}
			if (Props->HasField(bCustom ? TEXT("spline") : TEXT("mesh")))
			{
				Ctx.Fail(Join(Path, bCustom ? TEXT("spline") : TEXT("mesh")), FString::Printf(TEXT("is not used by a %s body"), Name));
			}
			if (P.BodyType == EMantleWaterBodyType::River && Props->HasField(TEXT("waves")))
			{
				Ctx.Fail(Join(Path, TEXT("waves")), TEXT("is not used by a river body"));
			}
			if (P.BodyType != EMantleWaterBodyType::Ocean)
			{
				for (const TCHAR* Key : { TEXT("collisionExtent"), TEXT("oceanExtent"), TEXT("centerOnZone") })
				{
					if (Props->HasField(Key))
					{
						Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("is not used by a %s body"), Name));
					}
				}
			}
		}

		if (Props->HasField(TEXT("spline")))
		{
			const FString SplinePath = Join(Path, TEXT("spline"));
			const TSharedPtr<FJsonObject>* Spline = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
			if (!Props->TryGetObjectField(TEXT("spline"), Spline))
			{
				Ctx.Fail(SplinePath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *Spline, { TEXT("points") }, SplinePath);
				const FString PointsPath = Join(SplinePath, TEXT("points"));
				if (!(*Spline)->TryGetArrayField(TEXT("points"), Points))
				{
					Ctx.Fail(PointsPath, TEXT("required array is missing or not an array"));
				}
				else
				{
					const bool bLoop = bTypeKnown && (P.BodyType == EMantleWaterBodyType::Lake || P.BodyType == EMantleWaterBodyType::Ocean);
					const int32 MinPoints = bLoop ? FMantlePlaceLimits::MinWaterLoopPoints : FMantlePlaceLimits::MinWaterRiverPoints;
					if (Points->Num() < MinPoints)
					{
						Ctx.Fail(PointsPath, FString::Printf(TEXT("has %d points; a %s needs at least %d"), Points->Num(),
							bTypeKnown ? *(FString(MantleWaterBodyTypeToString(P.BodyType)) + TEXT(" spline")) : TEXT("spline"), MinPoints));
					}
					if (Points->Num() > FMantlePlaceLimits::MaxWaterSplinePointsPerBody)
					{
						Ctx.Fail(PointsPath, FString::Printf(TEXT("has %d points; a body may have at most %d"), Points->Num(),
							FMantlePlaceLimits::MaxWaterSplinePointsPerBody));
					}
					for (int32 i = 0; i < Points->Num(); ++i)
					{
						const TSharedPtr<FJsonObject>* Point = nullptr;
						if (!(*Points)[i]->TryGetObject(Point))
						{
							Ctx.Fail(Index(PointsPath, i), TEXT("must be an object"));
							continue;
						}
						FMantleWaterSplinePoint Parsed;
						ParseWaterSplinePoint(Ctx, *Point, Index(PointsPath, i), bTypeKnown, P.BodyType, Parsed);
						P.SplinePoints.Add(Parsed);
					}
				}
			}
		}

		if (Props->HasField(TEXT("mesh")))
		{
			if (RequireString(Ctx, Props, TEXT("mesh"), Path, P.MeshId) && P.MeshId.IsEmpty())
			{
				Ctx.Fail(Join(Path, TEXT("mesh")), TEXT("must name an asset"));
			}
		}

		if (Props->HasField(TEXT("waves")))
		{
			const FString WavesPath = Join(Path, TEXT("waves"));
			const TSharedPtr<FJsonObject>* Waves = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!Props->TryGetObjectField(TEXT("waves"), Waves))
			{
				Ctx.Fail(WavesPath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *Waves, { TEXT("list") }, WavesPath);
				const FString ListPath = Join(WavesPath, TEXT("list"));
				if (!(*Waves)->TryGetArrayField(TEXT("list"), List))
				{
					Ctx.Fail(ListPath, TEXT("required array is missing or not an array"));
				}
				else
				{
					if (List->Num() < 1 || List->Num() > FMantlePlaceLimits::MaxWaterWavesPerBody)
					{
						Ctx.Fail(ListPath, FString::Printf(TEXT("has %d waves; expected 1 to %d"), List->Num(), FMantlePlaceLimits::MaxWaterWavesPerBody));
					}
					for (int32 i = 0; i < List->Num(); ++i)
					{
						const FString WavePath = Index(ListPath, i);
						const TSharedPtr<FJsonObject>* Wave = nullptr;
						if (!(*List)[i]->TryGetObject(Wave))
						{
							Ctx.Fail(WavePath, TEXT("must be an object"));
							continue;
						}
						RequireNoUnknownKeys(Ctx, *Wave,
							{ TEXT("wavelength"), TEXT("amplitude"), TEXT("steepness"), TEXT("directionDeg"), TEXT("phaseOffset") }, WavePath);
						FMantleWaterWave Parsed;
						if (RequireNumber(Ctx, *Wave, TEXT("wavelength"), WavePath, Parsed.Wavelength))
						{
							RangeCheck(Ctx, Parsed.Wavelength, FMantlePlaceLimits::MinWaterWavelength, FMantlePlaceLimits::MaxWaterWavelength,
								Join(WavePath, TEXT("wavelength")));
						}
						if (RequireNumber(Ctx, *Wave, TEXT("amplitude"), WavePath, Parsed.Amplitude))
						{
							RangeCheck(Ctx, Parsed.Amplitude, 0.0, FMantlePlaceLimits::MaxWaterAmplitude, Join(WavePath, TEXT("amplitude")));
						}
						if (RequireNumber(Ctx, *Wave, TEXT("steepness"), WavePath, Parsed.Steepness))
						{
							RangeCheck(Ctx, Parsed.Steepness, 0.0, 1.0, Join(WavePath, TEXT("steepness")));
						}
						if (RequireNumber(Ctx, *Wave, TEXT("directionDeg"), WavePath, Parsed.DirectionDeg))
						{
							RangeCheck(Ctx, Parsed.DirectionDeg, -180.0, 180.0, Join(WavePath, TEXT("directionDeg")));
						}
						ReadProbeNumber(Ctx, *Wave, TEXT("phaseOffset"), WavePath,
							-FMantlePlaceLimits::MaxWaterPhaseOffset, FMantlePlaceLimits::MaxWaterPhaseOffset, Parsed.PhaseOffset);
						P.Waves.Add(Parsed);
					}
				}
			}
		}

		if (Props->HasField(TEXT("look")))
		{
			const FString LookPath = Join(Path, TEXT("look"));
			const TSharedPtr<FJsonObject>* Look = nullptr;
			if (!Props->TryGetObjectField(TEXT("look"), Look))
			{
				Ctx.Fail(LookPath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *Look, { TEXT("albedo"), TEXT("scattering"), TEXT("absorption") }, LookPath);
				ReadWaterLookColor(Ctx, *Look, TEXT("albedo"), LookPath, P.Albedo);
				ReadWaterLookColor(Ctx, *Look, TEXT("scattering"), LookPath, P.Scattering);
				ReadWaterLookColor(Ctx, *Look, TEXT("absorption"), LookPath, P.Absorption);
			}
		}

		ReadStrictOptionalBool(Ctx, Props, TEXT("collision"), Path, P.bCollision);
		if (Props->HasField(TEXT("collisionHeightOffset")))
		{
			double Offset = 0.0;
			ReadProbeNumber(Ctx, Props, TEXT("collisionHeightOffset"), Path,
				-FMantlePlaceLimits::MaxWaterCollisionShift, FMantlePlaceLimits::MaxWaterCollisionShift, Offset);
			if (Offset >= -FMantlePlaceLimits::MaxWaterCollisionShift && Offset <= FMantlePlaceLimits::MaxWaterCollisionShift)
			{
				P.CollisionHeightOffset = Offset;
			}
		}
		if (Props->HasField(TEXT("collisionExtent")))
		{
			TArray<double> Values;
			if (ReadNumberArray(Ctx, Props, TEXT("collisionExtent"), 3, Path, Values))
			{
				const int32 ErrorsBefore = Ctx.Errors.Num();
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					RangeCheck(Ctx, Values[Axis], FMantlePlaceLimits::MinWaterExtent, FMantlePlaceLimits::MaxWaterExtent,
						Index(Join(Path, TEXT("collisionExtent")), Axis));
				}
				if (Ctx.Errors.Num() == ErrorsBefore)
				{
					P.CollisionExtent = FVector(Values[0], Values[1], Values[2]);
				}
			}
		}
		TOptional<FVector2D> OceanExtent;
		ReadWaterExtent2(Ctx, Props, TEXT("oceanExtent"), Path, OceanExtent);
		P.OceanExtent = OceanExtent;
		if (Props->HasField(TEXT("centerOnZone")))
		{
			bool bCenter = false;
			ReadStrictOptionalBool(Ctx, Props, TEXT("centerOnZone"), Path, bCenter);
			P.CenterOnZone = bCenter;
		}
	}

	/** settings.water, the place's Water Zone: every key optional. */
	void ReadWaterZone(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, TOptional<FMantleWaterZone>& Out)
	{
		if (!Settings->HasField(TEXT("water")))
		{
			return;
		}
		const FString WaterPath = Join(Path, TEXT("water"));
		const TSharedPtr<FJsonObject>* Water = nullptr;
		if (!Settings->TryGetObjectField(TEXT("water"), Water))
		{
			Ctx.Fail(WaterPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Water, { TEXT("zoneExtent"), TEXT("zoneLocation"), TEXT("zoneYawDeg"), TEXT("textureResolution"), TEXT("farSea") },
			WaterPath);
		FMantleWaterZone Zone;
		TOptional<FVector2D> Extent;
		ReadWaterExtent2(Ctx, *Water, TEXT("zoneExtent"), WaterPath, Extent);
		if (Extent.IsSet())
		{
			Zone.ZoneExtent = Extent.GetValue();
		}
		if ((*Water)->HasField(TEXT("zoneLocation")))
		{
			ReadWaterVector(Ctx, *Water, TEXT("zoneLocation"), WaterPath, Zone.ZoneLocation);
		}
		ReadProbeNumber(Ctx, *Water, TEXT("zoneYawDeg"), WaterPath, -180.0, 180.0, Zone.ZoneYawDeg);
		// The water info texture: [x, y], each a whole number of pixels.
		if ((*Water)->HasField(TEXT("textureResolution")))
		{
			TArray<double> Size;
			if (ReadNumberArray(Ctx, *Water, TEXT("textureResolution"), 2, WaterPath, Size))
			{
				const FString SizePath = Join(WaterPath, TEXT("textureResolution"));
				FIntPoint Resolution = Zone.TextureResolution;
				const bool bX = ReadBoundedInt(Ctx, Size[0], FMantlePlaceLimits::MinWaterTextureResolution, FMantlePlaceLimits::MaxWaterTextureResolution,
					Index(SizePath, 0), Resolution.X);
				const bool bY = ReadBoundedInt(Ctx, Size[1], FMantlePlaceLimits::MinWaterTextureResolution, FMantlePlaceLimits::MaxWaterTextureResolution,
					Index(SizePath, 1), Resolution.Y);
				if (bX && bY)
				{
					Zone.TextureResolution = Resolution;
				}
			}
		}
		ReadStrictOptionalBool(Ctx, *Water, TEXT("farSea"), WaterPath, Zone.bFarSea);
		Out = Zone;
	}
}
