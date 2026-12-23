// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "MantleShadowDistance.h"
#include "Materials/MaterialInterface.h"

/** What a place's instanced meshes share: an InstancedMesh entity, a Scatter built whole and one built in cells. */
namespace MantleInstanceSetup
{
	/** The share of a drawDistance at which instances start to fade (dithered, per instance): they fade over the last fifth and are gone past the whole. */
	inline constexpr double FadeStartShare = 0.8;

	/** Per instance, not the component's Max Draw Distance: that is measured to the whole set's bounds, which spread far past any one instance. */
	inline void SetDrawDistance(UInstancedStaticMeshComponent& Ism, const double DrawDistanceCm)
	{
		const int32 CullEnd = FMath::Max(FMath::RoundToInt32(DrawDistanceCm), 1);
		Ism.SetCullDistances(FMath::Min(FMath::RoundToInt32(DrawDistanceCm * FadeStartShare), CullEnd), CullEnd);
	}

	/** A Scatter component's look and collision, before its instances go in. DrawDistanceCm 0 never culls. */
	inline void SetUpScatter(UInstancedStaticMeshComponent& Ism, UStaticMesh* Mesh, const TArray<TObjectPtr<UMaterialInterface>>& Materials,
		const double DrawDistanceCm, UMantleShadowDistanceSubsystem* Shadows, const bool bCollision)
	{
		Ism.SetStaticMesh(Mesh);
		if (DrawDistanceCm > 0.0)
		{
			SetDrawDistance(Ism, DrawDistanceCm);
			if (Shadows)
			{
				Shadows->Track(&Ism, DrawDistanceCm);
			}
		}
		for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
		{
			if (Materials[Slot])
			{
				Ism.SetMaterial(Slot, Materials[Slot]);
			}
		}
		Ism.SetGenerateOverlapEvents(false);
		if (bCollision)
		{
			// Opt-in (#169): a blocking body per instance, as an InstancedMesh's, and a source for the NPC navigation mesh.
			Ism.SetCollisionProfileName(UCollisionProfile::CustomCollisionProfileName);
			Ism.SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			Ism.SetCollisionResponseToAllChannels(ECR_Block);
			Ism.SetCanEverAffectNavigation(true);
		}
		else
		{
			// Visual only: no physics bodies, nothing for navigation.
			Ism.SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
			Ism.SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Ism.SetCanEverAffectNavigation(false);
		}
	}
}
