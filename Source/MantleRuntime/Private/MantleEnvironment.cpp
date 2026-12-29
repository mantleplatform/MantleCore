// Copyright Joshua Eger. All Rights Reserved.
#include "MantleEnvironment.h"
#include "MantleEnvironmentSubsystem.h"
#include "MantlePlaceBuilder.h"
#include "MantlePlaceTypes.h"
#include "MantleRuntime.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ConfigCacheIni.h"

namespace
{
	/**
	 * Spawns one environment actor: always transient regardless of the build's own transience
	 * option (the sky is never authored content, so it is never worth saving), non-replicated
	 * (some of these classes — ASkyLight and AExponentialHeightFog among them — carry a
	 * replicated bEnabled by default for normal multiplayer level placement; that default would
	 * quietly violate "nothing the builder spawns may be a replicated actor" here), and Movable
	 * (unattached place actors are frozen Static once pass 3 has already run; the sky cluster
	 * spawns after that pass, so it must be made Movable explicitly).
	 */
	template <typename TActor>
	TActor* SpawnEnvironmentActor(UWorld* World, const TCHAR* Label)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;

		TActor* Actor = World->SpawnActor<TActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!Actor)
		{
			return nullptr;
		}

		Actor->SetFlags(RF_Transient);
		Actor->SetReplicates(false);
		Actor->Tags.Add(FName(FMantleEnvironment::EnvironmentActorTag));
		if (USceneComponent* Root = Actor->GetRootComponent())
		{
			Root->SetMobility(EComponentMobility::Movable);
		}
#if WITH_EDITOR
		Actor->SetActorLabel(Label);
#endif
		return Actor;
	}

	/**
	 * The place's first DirectionalLight entity, in authored entity-array order — not
	 * Result.Actors' TMap order, which is unordered and would make "first" meaningless.
	 */
	ADirectionalLight* FindPlaceSun(const FMantlePlace& Place, const FMantleBuildResult& Result)
	{
		for (const FMantleEntity& Entity : Place.Entities)
		{
			if (Entity.Type != EMantleEntityType::DirectionalLight)
			{
				continue;
			}
			if (ADirectionalLight* Sun = Cast<ADirectionalLight>(Result.FindActor(Entity.Id)))
			{
				return Sun;
			}
		}
		return nullptr;
	}

	/**
	 * A place with no DirectionalLight still needs a sun for the atmosphere and volumetric
	 * clouds to render against. This sun is never part of Place.Entities and never given an
	 * entity id — it exists only so the sky renders, matching the ticket's fixed defaults.
	 * Its angle is the environment subsystem's: the sun's path turns around +X, so the
	 * rotation set here only matters in a world with no subsystem (an editor preview).
	 */
	ADirectionalLight* SpawnDefaultSun(UWorld* World)
	{
		ADirectionalLight* Sun = SpawnEnvironmentActor<ADirectionalLight>(World, TEXT("MantleDefaultSun"));
		if (!Sun)
		{
			return nullptr;
		}

		Sun->SetActorRotation(FRotator(-46.0, 35.0, 0.0));

		if (UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			Light->SetIntensity(MantleEnvironmentDefaults::DefaultSunIntensity * MantleEnvironmentDefaults::LightUnitScale);
			Light->SetLightColor(FLinearColor(1.0f, 0.97f, 0.92f));
		}

		return Sun;
	}

	/**
	 * The sky for a renderer that can draw neither the full one nor the flat one (DrawsFlatSky): one sun, one flat sky light and a painted sky, in plain light
	 * units. Nothing is bound to the environment subsystem, so the day cycle and the weather leave them alone.
	 */
	void ApplyPlainSky(UWorld* World, const FMantlePlace& Place, FMantleBuildResult& Result)
	{
		ADirectionalLight* Sun = FindPlaceSun(Place, Result);
		if (!Sun)
		{
			Sun = SpawnDefaultSun(World);
			if (Sun)
			{
				Result.EnvironmentActors.Add(Sun);
			}
		}
		if (UDirectionalLightComponent* Light = Sun ? Cast<UDirectionalLightComponent>(Sun->GetLightComponent()) : nullptr)
		{
			Light->SetIntensity(3.5f);
		}
		if (ASkyLight* SkyLight = SpawnEnvironmentActor<ASkyLight>(World, TEXT("MantlePlainSkyLight")))
		{
			USkyLightComponent* Light = SkyLight->GetLightComponent();
			Light->SourceType = SLS_SpecifiedCubemap;
			Light->SetIntensity(0.6f);
			Light->SetLightColor(FLinearColor(0.75f, 0.85f, 1.0f));
			Light->SetCubemap(LoadObject<UTextureCube>(nullptr, TEXT("/Engine/EngineResources/GrayLightTextureCube.GrayLightTextureCube")));
			Result.EnvironmentActors.Add(SkyLight);
		}
		if (AStaticMeshActor* Dome = SpawnEnvironmentActor<AStaticMeshActor>(World, TEXT("MantlePlainSky")))
		{
			UStaticMeshComponent* Mesh = Dome->GetStaticMeshComponent();
			Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EngineSky/SM_SkySphere.SM_SkySphere")));
			Mesh->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineSky/M_Sky_Panning_Clouds2.M_Sky_Panning_Clouds2")));
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCastShadow(false);
			Dome->SetActorScale3D(FVector(400.0));
			Result.EnvironmentActors.Add(Dome);
		}
	}

	/**
	 * Loads one night-sky asset without the loader's own warnings, saying once
	 * per process per path when it is missing: the sky then does without that body. Named for
	 * the night sky, since unity builds merge this file with others.
	 */
	template <typename TAsset>
	TAsset* LoadNightSkyAsset(const TCHAR* Path)
	{
		TAsset* Asset = LoadObject<TAsset>(nullptr, Path, nullptr, LOAD_Quiet | LOAD_NoWarn);
		if (!Asset)
		{
			static TSet<FString> ReportedMissing;
			bool bAlreadyReported = false;
			ReportedMissing.Add(FString(Path), &bAlreadyReported);
			if (!bAlreadyReported)
			{
				UE_LOG(LogMantle, Warning,
					TEXT("Night sky: %s is missing; the sky goes without it (no tool in the repo authors the sky materials)."),
					Path);
			}
		}
		return Asset;
	}
}

void FMantleEnvironment::ApplyFogSettings(AExponentialHeightFog* Fog, const FMantleFogSettings& Settings)
{
	UExponentialHeightFogComponent* Component = Fog ? Fog->GetComponent() : nullptr;
	if (!Component)
	{
		return;
	}
	// Each key the place sets replaces the fog's own value; the others keep it. The fog's own values are the weather's
	// baselines (BindSky records them), so this runs before BindSky.
	if (Settings.Density.IsSet())
	{
		Component->SetFogDensity(static_cast<float>(*Settings.Density));
	}
	if (Settings.HeightFalloff.IsSet())
	{
		Component->SetFogHeightFalloff(static_cast<float>(*Settings.HeightFalloff));
	}
	if (Settings.InscatteringColor.IsSet())
	{
		Component->SetFogInscatteringColor(*Settings.InscatteringColor);
	}
	if (Settings.StartDistance.IsSet())
	{
		Component->SetStartDistance(static_cast<float>(*Settings.StartDistance));
	}
	if (Settings.DirectionalInscatteringColor.IsSet())
	{
		Component->SetDirectionalInscatteringColor(*Settings.DirectionalInscatteringColor);
	}
}

FMantleFogSettings FMantleEnvironment::DefaultFogSettings()
{
	FMantleFogSettings Settings;
	Settings.Density = MantleEnvironmentDefaults::DefaultFogDensity;
	Settings.HeightFalloff = MantleEnvironmentDefaults::DefaultFogHeightFalloff;
	Settings.StartDistance = MantleEnvironmentDefaults::DefaultFogStartDistance;
	return Settings;
}

AStaticMeshActor* FMantleEnvironment::SpawnNightSkySphere(UWorld* World, const TCHAR* MaterialPath, double Radius, const TCHAR* Label)
{
	// Cosmetic only, like the rest of the sky: a dedicated server never draws it.
	if (!World || !MaterialPath || World->GetNetMode() == NM_DedicatedServer)
	{
		return nullptr;
	}

	UStaticMesh* Sphere = LoadNightSkyAsset<UStaticMesh>(NightSkySphereMeshPath);
	UMaterialInterface* Material = LoadNightSkyAsset<UMaterialInterface>(MaterialPath);
	if (!Sphere || !Material)
	{
		return nullptr;
	}

	AStaticMeshActor* Body = SpawnEnvironmentActor<AStaticMeshActor>(World, Label);
	UStaticMeshComponent* Mesh = Body ? Body->GetStaticMeshComponent() : nullptr;
	if (!Mesh)
	{
		if (Body)
		{
			Body->Destroy();
		}
		return nullptr;
	}

	// Sky, not scenery: nothing touches it, walks on it, navigates around it or is shadowed or
	// lit by it. Set before the mesh, so a 40 km sphere never registers with any of them, and
	// the mesh asset's own collision profile is never taken up (bUseDefaultCollision).
	Mesh->bUseDefaultCollision = false;
	Mesh->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetGenerateOverlapEvents(false);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->CanCharacterStepUpOn = ECB_No;
	Mesh->SetCastShadow(false);
	Mesh->SetAffectDistanceFieldLighting(false);
	Mesh->SetAffectDynamicIndirectLighting(false);
	Mesh->SetReceivesDecals(false);
	Mesh->SetVisibleInRayTracing(false);
	// Hidden until the subsystem's first update says the body is up.
	Mesh->SetVisibility(false);

	Mesh->SetStaticMesh(Sphere);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetMaterial(0, UMaterialInstanceDynamic::Create(Material, Mesh));
	// The engine sphere is 100 cm across.
	Mesh->SetWorldScale3D(FVector(Radius / 50.0));
	return Body;
}

bool FMantleEnvironment::DrawsFullSky()
{
	return GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
}

bool FMantleEnvironment::DrawsFlatSky()
{
	if (DrawsFullSky())
	{
		return false;
	}
	// Asked every frame, so the material is looked for once: a build either cooked it or did not.
	static const bool bCooked = []()
	{
		const bool bFound = LoadObject<UMaterialInterface>(nullptr, FlatSkyMaterialPath, nullptr, LOAD_Quiet | LOAD_NoWarn) != nullptr;
		UE_CLOG(!bFound, LogMantle, Warning, TEXT("MANTLE_ENV_FLAT_SKY missing %s: this build draws the plain sky."), FlatSkyMaterialPath);
		return bFound;
	}();
	return bCooked;
}

bool FMantleEnvironment::HasFixedCamera()
{
	// Asked every frame, and the device's settings never change while it runs.
	static const bool bAutoExposure = []()
	{
		bool bValue = false;
		GConfig->GetBool(TEXT("Mantle.Device"), TEXT("bAutoExposure"), bValue, GEngineIni);
		return bValue;
	}();
	return WantsFixedCamera(DrawsFlatSky(), bAutoExposure);
}

bool FMantleEnvironment::MetersFinishedPicture()
{
	static const bool bAsked = []()
	{
		bool bValue = false;
		GConfig->GetBool(TEXT("Mantle.Device"), TEXT("bMeterFinishedPicture"), bValue, GEngineIni);
		return bValue;
	}();
	return bAsked && HasFixedCamera();
}

void FMantleEnvironment::Apply(UWorld* World, const FMantlePlace& Place, FMantleBuildResult& Result)
{
	if (!World)
	{
		return;
	}

	// The clock runs on every net mode: a dedicated server renders nothing, but its
	// scripts still read the hour. Started before the early return below for exactly that reason.
	UMantleEnvironmentSubsystem* Environment = World->GetSubsystem<UMantleEnvironmentSubsystem>();
	if (Environment)
	{
		Environment->StartClock();
		Environment->SetInterior(Place.Settings.Environment.bNoOutdoors);
	}

	if (World->GetNetMode() == NM_DedicatedServer)
	{
		// Cosmetic only — a dedicated server never renders anything, so there is nothing to
		// give a sky to.
		return;
	}

	// `settings.skybox` is not read yet: every place gets the default sky.

	FMantleSkyBinding Binding;
	// Indoor levels: the place's scale on the sky light, and a sun that never reaches it.
	Binding.SkyLightIntensityScale = static_cast<float>(Place.Settings.Environment.SkyLightIntensity.Get(1.0));
	Binding.bNoDirectSun = Place.Settings.Environment.bNoDirectSun;

	// An interior (settings.environment.outdoors false) has no outdoor environment of its own: no default sun, sky
	// light, atmosphere, clouds, fog or night sky, only the place's own lights; the weather is held at Clear.
	if (Place.Settings.Environment.bNoOutdoors)
	{
		if (Environment)
		{
			Environment->BindSky(Binding);
			Environment->SetPlaceExposure(Place.Settings.Environment.Exposure);
			Environment->SetPlaceBloomThreshold(Place.Settings.Environment.BloomThreshold);
		}
		return;
	}

	const bool bFullSky = DrawsFullSky();
	if (!bFullSky && !DrawsFlatSky())
	{
		ApplyPlainSky(World, Place, Result);
		return;
	}

	if (AActor* Atmosphere = SpawnEnvironmentActor<ASkyAtmosphere>(World, TEXT("MantleDefaultSkyAtmosphere")))
	{
		Result.EnvironmentActors.Add(Atmosphere);
	}

	if (ASkyLight* SkyLight = SpawnEnvironmentActor<ASkyLight>(World, TEXT("MantleDefaultSkyLight")))
	{
		// Nothing is baked, so the sky light has to capture the scene itself.
		if (USkyLightComponent* Light = SkyLight->GetLightComponent())
		{
			Light->SetRealTimeCapture(true);
		}
		Result.EnvironmentActors.Add(SkyLight);
		Binding.SkyLight = SkyLight;
	}

	// The flat sky's clouds are on the sky sphere (UMantleSkySubsystem).
	if (AVolumetricCloud* Cloud = bFullSky ? SpawnEnvironmentActor<AVolumetricCloud>(World, TEXT("MantleDefaultVolumetricCloud")) : nullptr)
	{
		// Without this the component falls back to an engine material that is never cooked.
		UVolumetricCloudComponent* CloudComponent = Cloud->FindComponentByClass<UVolumetricCloudComponent>();
		UMaterialInterface* CloudMaterial = LoadObject<UMaterialInterface>(nullptr, FMantleEnvironment::DefaultCloudMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (CloudComponent && CloudMaterial)
		{
			CloudComponent->SetMaterial(CloudMaterial);
		}
		Result.EnvironmentActors.Add(Cloud);
		Binding.Cloud = Cloud;
	}

	if (AExponentialHeightFog* Fog = SpawnEnvironmentActor<AExponentialHeightFog>(World, TEXT("MantleDefaultHeightFog")))
	{
		// The place's own fog look, before the weather records the fog's density and color as its baselines.
		// A place with no fog of its own gets Mantle's default fog; a place with a fog keeps the engine's value for
		// every key it left alone, as its creator saw it in the editor.
		if (Place.Settings.Environment.Fog.IsSet())
		{
			ApplyFogSettings(Fog, *Place.Settings.Environment.Fog);
		}
		else
		{
			ApplyFogSettings(Fog, DefaultFogSettings());
		}
		Result.EnvironmentActors.Add(Fog);
		Binding.Fog = Fog;
	}

	ADirectionalLight* Sun = FindPlaceSun(Place, Result);
	Binding.bPlaceSun = Sun != nullptr;
	if (!Sun)
	{
		Sun = SpawnDefaultSun(World);
		if (Sun)
		{
			Result.EnvironmentActors.Add(Sun);
		}
	}

	if (Sun)
	{
		if (UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			Light->SetAtmosphereSunLight(true);
		}
	}
	Binding.Sun = Sun;

	// The night sky: a star dome around the world and a moon inside it, turned,
	// placed and faded by the subsystem. Either is simply absent when its assets are missing.
	if (AStaticMeshActor* StarDome = SpawnNightSkySphere(World, StarDomeMaterialPath,
		MantleEnvironmentDefaults::StarDomeRadius, TEXT("MantleStarDome")))
	{
		Result.EnvironmentActors.Add(StarDome);
		Binding.StarDome = StarDome;
	}
	const double MoonRadius = MantleEnvironmentDefaults::MoonDistance
		* FMath::Tan(FMath::DegreesToRadians(MantleEnvironmentDefaults::MoonAngularDiameterDegrees * 0.5));
	if (AStaticMeshActor* Moon = SpawnNightSkySphere(World, MoonMaterialPath, MoonRadius, TEXT("MantleMoon")))
	{
		Result.EnvironmentActors.Add(Moon);
		Binding.Moon = Moon;
	}

	// The day/night cycle: from here on the subsystem owns the sun's angle, and aims it
	// for the current hour before the first frame renders.
	if (Environment)
	{
		Environment->BindSky(Binding);
		// The place's exposure, or none: a place without one clears the last place's.
		Environment->SetPlaceExposure(Place.Settings.Environment.Exposure);
		Environment->SetPlaceBloomThreshold(Place.Settings.Environment.BloomThreshold);
	}
}
