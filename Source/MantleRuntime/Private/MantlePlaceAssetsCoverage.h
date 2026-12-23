// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceTypes.h"

/** Internal coverage computation shared by preparation and its focused tests. */
namespace MantlePlaceAssetsPrivate
{
	/** What one entity does with one uploaded asset. */
	enum class EPlaceAssetUse : uint8
	{
		Mesh, Material, SkeletalMesh, AnimClip, Vehicle, Weapon, Sound, Texture, Weightmap, VoxelWorld, VoxelTile, Heightfield,
		/** A terrain map read on the CPU with its pixels kept, and one read into the heaviest layers only. */
		TerrainPixels, TerrainWeights
	};

	struct FPlaceAssetUse
	{
		const FString& Id;
		EPlaceAssetUse Kind;
		/** The role a Texture is read in. */
		EMantleTextureRole Role = EMantleTextureRole::Color;
		/** Drawn or heard only: a dedicated server takes none of it. */
		bool bDrawnOnly = false;
		/** A Mesh the entity needs collision from. */
		bool bSolid = false;
		/** Drawn only, but a place with one is still prepared on a dedicated server. */
		bool bHoldsServerLoad = false;
	};

	/**
	 * The one list of which uploaded assets an entity uses. Prepare, HasUploadedAssets and the manifest-only pass all read it, so
	 * a new object type is added here once. bScatterOnTerrain: some Scatter of the place is placed on terrain.
	 */
	void ForEachEntityAssetUse(const FMantleEntity& Entity, bool bScatterOnTerrain, TFunctionRef<void(const FPlaceAssetUse&)> Visit);

	/** HasUploadedAssets for a machine that draws (bRenderAssets) or a dedicated server. */
	bool PlaceHasUploadedAssets(const FMantlePlace& Place, bool bRenderAssets);

	TSet<FString> UploadedIdsPlaceSetTakes(
		const FMantlePlace& Place,
		TFunctionRef<void(const FString&, TSet<FString>&)> AddWeaponDependencies,
		bool bRenderAssets = true);
}
