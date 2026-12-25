// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceAssets.h"
#include "MantleRuntimeStaticMeshBuilder.h"

class UBodySetup;

/** What the files of FMantlePlaceAssets share. Named, not anonymous: MantleRuntime builds as a unity build. */
namespace MantlePlaceAssetsPrivate
{
	// The live sets and what they built (MantlePlaceAssets.cpp says what each is).

	extern TArray<FMantlePlaceAssets*> GLiveSets;
	extern TWeakPtr<FMantlePlaceAssets> GStreamingSet;
	extern TMap<FString, TWeakObjectPtr<UObject>> GBuiltObjects;

	/** #189: a texture build's key variant is its role, with this bit when the build is the client's cut of a full file (no low companion on the server). */
	constexpr int32 TextureCutVariant = 0x10;
	EMantleTextureRole TextureRoleOf(const uint8 Variant);
	bool IsTextureCut(const uint8 Variant);

	/**
	 * The settings a place mesh of this build variant is made with. The worker fills the drawing data with them and BuildOne hands it over with them: a
	 * difference would refuse the mesh (BuildPrepared), so both get them here.
	 */
	FMantleStaticMeshBuildParams MeshBuildParams(uint8 Variant);

	const TCHAR* RoleName(const EMantleTextureRole Role);
	double Megabytes(const int64 Bytes);
	FString DescribeCookedCollision(const UBodySetup* Body);
	void AddLiveWeaponDependencies(const FString& WeaponId, TSet<FString>& Used);
}
