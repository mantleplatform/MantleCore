// Copyright Joshua Eger. All Rights Reserved.
#include "MantleEnvironmentSubsystem.h"
#include "MantleSkyClock.h"
#include "UObject/StrongObjectPtr.h"
#include "Curves/CurveFloat.h"
#include "MantleEnvironment.h"
#include "MantlePlaceTypes.h"
#include "MantleRuntime.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"

namespace
{
	/** The cloud material parameters the weather drives, as bits of CloudParameters. */
	constexpr uint8 WeatherCloudCoverageBit = 1 << 0;
	constexpr uint8 WeatherCloudDensityBit = 1 << 1;
	constexpr uint8 WeatherCloudStormBit = 1 << 2;
	constexpr uint8 WeatherCloudLightningColorBit = 1 << 3;
	constexpr uint8 WeatherCloudLightningAnimBit = 1 << 4;
	constexpr uint8 WeatherCloudAllBits = (1 << 5) - 1;

	/**
	 * Whether a weather value is worth writing: the first write, a move of more than Threshold,
	 * or, once the weather has settled, any difference left, so it lands exactly.
	 */
	bool WeatherSkyValueDue(float Target, float Applied, double Threshold, bool bFirst, bool bSettled)
	{
		return bFirst
			|| FMath::Abs(Target - Applied) > Threshold
			|| (bSettled && Target != Applied);
	}

	/** Says once per process per material which driven cloud parameters it lacks. */
	void ReportWeatherCloudParameters(const UMaterialInterface* Material, uint8 Found)
	{
		if (Found == WeatherCloudAllBits)
		{
			return;
		}
		const FString Path = Material ? Material->GetPathName() : FString(TEXT("(no material)"));
		static TSet<FString> Reported;
		bool bAlreadyReported = false;
		Reported.Add(Path, &bAlreadyReported);
		if (bAlreadyReported)
		{
			return;
		}

		struct FWeatherCloudParameterName
		{
			uint8 Bit;
			const TCHAR* Name;
		};
		const FWeatherCloudParameterName Parameters[] = {
			{ WeatherCloudCoverageBit, FMantleEnvironment::CloudCoverageParameter },
			{ WeatherCloudDensityBit, FMantleEnvironment::CloudDensityParameter },
			{ WeatherCloudStormBit, FMantleEnvironment::CloudStormParameter },
			{ WeatherCloudLightningColorBit, FMantleEnvironment::CloudLightningColorParameter },
			{ WeatherCloudLightningAnimBit, FMantleEnvironment::CloudLightningAnimParameter },
		};
		FString Missing;
		for (const FWeatherCloudParameterName& Parameter : Parameters)
		{
			if ((Found & Parameter.Bit) == 0)
			{
				Missing += Missing.IsEmpty() ? FString(Parameter.Name) : FString(TEXT(", ")) + Parameter.Name;
			}
		}
		UE_LOG(LogMantle, Warning,
			TEXT("Weather clouds: %s lacks %s; the weather leaves %s."),
			*Path, *Missing, Found == 0 ? TEXT("the clouds alone") : TEXT("those values alone"));
	}

	/**
	 * Whether a night-sky fade is worth writing: never written yet, moved by more than the
	 * epsilon, or landing exactly on either end. Named for the night sky: unity builds merge
	 * this file with others.
	 */
	bool NightSkyFadeDue(float Target, float Applied)
	{
		return Applied < 0.0f
			|| FMath::Abs(Target - Applied) > static_cast<float>(MantleEnvironmentDefaults::NightSkyFadeEpsilon)
			|| ((Target <= 0.0f || Target >= 1.0f) && Target != Applied);
	}

	/**
	 * The angle between two rotations, in radians. FQuat::AngularDistance can take the arc
	 * cosine of a value rounded just past 1 (NaN) for equal rotations; this clamps.
	 */
	double NightSkyTurnRadians(const FQuat& A, const FQuat& B)
	{
		const double Dot = FMath::Min(FMath::Abs(A.X * B.X + A.Y * B.Y + A.Z * B.Z + A.W * B.W), 1.0);
		return 2.0 * FMath::Acos(Dot);
	}

	/** A script override's next revision: never zero, which means "never written". */
	int32 NextEnvironmentOverrideRevision(int32 Revision)
	{
		return (Revision <= 0 || Revision == MAX_int32) ? 1 : Revision + 1;
	}

	/** Shows or hides a night-sky body. Returns true when it has just been shown. */
	bool SetNightSkyBodyShown(UStaticMeshComponent& Body, bool bShown)
	{
		if (Body.GetVisibleFlag() == bShown)
		{
			return false;
		}
		Body.SetVisibility(bShown);
		return bShown;
	}
}

bool UMantleEnvironmentSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// Every net mode, the dedicated server included (scripts there read the hour), and the editor
	// preview's Game world. Editor worlds are left out: nothing may tick or re-aim a light in a
	// level a creator is editing and will save. The importer's build, whatever its world type,
	// never binds a sky at all (FMantleBuildOptions::bRuntimeEnvironment).
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UMantleEnvironmentSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	Clock = FMantleSkyClock();
}

void UMantleEnvironmentSubsystem::Deinitialize()
{
	StopClockJumpRelight();
	TimeSource.Reset();
	bClockStarted = false;
	Weather.Reset();
	OnLightningStrike.Clear();
	LiveFlashes.Reset();
	LightningFlash = 0.0;
	LightningCloudFrame = 0.0;
	bLightningStarted = false;
	SunLight.Reset();
	SkyLightComponent.Reset();
	FogComponent.Reset();
	CloudComponent.Reset();
	CloudMaterial.Reset();
	CloudParameters = 0;
	StarDomeMesh.Reset();
	StarDomeMaterial.Reset();
	MoonMesh.Reset();
	MoonMaterial.Reset();
	Override = FMantleEnvironmentOverride();
	LocalLook = FMantleEnvironmentLocalLook();
	PostProcessVolume.Reset();
	ColorGradingLutMissing = 0;
	Super::Deinitialize();
}

void UMantleEnvironmentSubsystem::Tick(float DeltaTime)
{
	// IsTickable already says this, unless the engine ever ticks unconditionally: a dedicated server has nothing to flash, aim
	// or fade. A script's storm strikes on a client with no sun too (an interior).
	if (SunLight.IsValid() || GetLiveCloudMaterial() || HasScriptWeather())
	{
		UpdateLightning();
	}
	if (SunLight.IsValid())
	{
		UpdateSky();
	}
	// A graphics setting changed in play moves the sky light's table and the local exposure with it. The volume is compared
	// with the state it last used, not with what this call saw change: UpdateWeatherSky and UpdatePostProcess read the state
	// too, and whichever runs first after a change (a forced refresh from outside the tick, say) would otherwise use it up.
	RefreshSkyLightState();
	UpdateClockJumpRelight();
	const bool bExposureMoved = FMantleEnvironment::HasFixedCamera()
		? FMath::Abs(CurrentFlatExposure() - AppliedFlatExposure) > MantleEnvironmentDefaults::FlatExposureStep
		: FMath::Abs(CurrentExposureFloor() - AppliedExposureFloor) > 0.1f;
	// In small steps, and all the way back to 1.
	const float RoofHighlights = CurrentRoofHighlightContrast();
	const bool bHighlightsMoved = FMath::Abs(RoofHighlights - AppliedRoofHighlightContrast) > 0.01f
		|| (RoofHighlights == 1.0f && AppliedRoofHighlightContrast != 1.0f);
	if (!bPostProcessSkyLightStateKnown || PostProcessSkyLightState != SkyLightState || bExposureMoved || bHighlightsMoved)
	{
		UpdatePostProcess();
	}
	UpdateWeatherSky();
	UpdateNightSky();
}

bool UMantleEnvironmentSubsystem::IsTickable() const
{
	// Only a client with a live sky or a script's weather has anything to drive; the clock itself is computed on demand.
	return SunLight.IsValid() || HasNightSky() || HasWeatherSky() || HasScriptWeather();
}

bool UMantleEnvironmentSubsystem::HasScriptWeather() const
{
	const UWorld* World = GetWorld();
	return Override.WeatherRevision != 0 && World && World->GetNetMode() != NM_DedicatedServer;
}

void UMantleEnvironmentSubsystem::StartClock()
{
	bClockStarted = true;

	const UWorld* World = GetWorld();
	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_ENV_CLOCK net_mode=%d server_seconds=%.3f hour=%.4f start_hour=%.4f day_seconds=%.1f"),
		World ? static_cast<int32>(World->GetNetMode()) : -1,
		GetServerSeconds(),
		GetTimeOfDay(),
		Clock.StartHour,
		Clock.DayLengthSeconds);
}

void UMantleEnvironmentSubsystem::SetTimeSource(TFunction<double()> InTimeSource)
{
	TimeSource = MoveTemp(InTimeSource);
}

double UMantleEnvironmentSubsystem::GetServerSeconds() const
{
	if (TimeSource)
	{
		return TimeSource();
	}

	const UWorld* World = GetWorld();
	if (!World)
	{
		return 0.0;
	}
	if (const AGameStateBase* GameState = World->GetGameState())
	{
		return GameState->GetServerWorldTimeSeconds();
	}
	return World->GetTimeSeconds();
}

double UMantleEnvironmentSubsystem::GetTimeOfDay() const
{
	return FMantleSkyClock::Wrap24(GetTotalHours());
}

double UMantleEnvironmentSubsystem::GetTotalHours() const
{
	return TotalHoursAt(GetServerSeconds());
}

double UMantleEnvironmentSubsystem::TotalHoursAt(double ServerSeconds) const
{
	if (!Override.bClockSet)
	{
		return Clock.TotalHoursAt(ServerSeconds);
	}
	// A script's clock: from where it was set, at its own share of the default rate (which
	// still carries the test-only time scale). Frozen, it stays exactly on the anchor.
	return Override.ClockAnchorTotalHours
		+ (ServerSeconds - Override.ClockAnchorServerSeconds) * Clock.HoursPerSecond() * static_cast<double>(Override.TimeScale);
}

bool UMantleEnvironmentSubsystem::IsNight() const
{
	return FMantleSkyClock::IsNight(GetTimeOfDay());
}

void UMantleEnvironmentSubsystem::BindSky(const FMantleSkyBinding& Binding)
{
	// The old sky is gone: a relight it asked for ends with it, and its hour is not one the new sky jumps from.
	StopClockJumpRelight();
	SunLight = Binding.Sun ? Cast<UDirectionalLightComponent>(Binding.Sun->GetLightComponent()) : nullptr;
	SkyLightComponent = Binding.SkyLight ? Binding.SkyLight->GetLightComponent() : nullptr;
	FogComponent = Binding.Fog ? Binding.Fog->GetComponent() : nullptr;
	CloudComponent = Binding.Cloud ? Binding.Cloud->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;

	// The night sky's dynamic material instances, which SpawnNightSkySphere put on slot 0.
	UStaticMeshComponent* Dome = Binding.StarDome ? Binding.StarDome->GetStaticMeshComponent() : nullptr;
	UStaticMeshComponent* MoonBody = Binding.Moon ? Binding.Moon->GetStaticMeshComponent() : nullptr;
	StarDomeMesh = Dome;
	StarDomeMaterial = Dome ? Cast<UMaterialInstanceDynamic>(Dome->GetMaterial(0)) : nullptr;
	MoonMesh = MoonBody;
	MoonMaterial = MoonBody ? Cast<UMaterialInstanceDynamic>(MoonBody->GetMaterial(0)) : nullptr;

	bSkyApplied = false;
	bAppliedMoon = false;
	AppliedDirection = FVector::ZeroVector;
	AppliedIntensity = -1.0f;
	bAppliedFlash = false;

	AppliedStarFade = -1.0f;
	AppliedMoonFade = -1.0f;
	bDomeTurned = false;
	bMoonPlaced = false;

	// The weather on the sky. Every value is scaled from what the component has
	// now, the same rule as the sun's own intensity: the environment spawned these, but nothing
	// here assumes their engine defaults.
	CloudMaterial.Reset();
	CloudParameters = 0;
	if (UVolumetricCloudComponent* Cloud = CloudComponent.Get())
	{
		BindCloudMaterial(*Cloud);
	}
	const UExponentialHeightFogComponent* BoundFog = FogComponent.Get();
	BaseFogDensity = BoundFog ? BoundFog->FogDensity : 0.0f;
	// The fog's own color, which a script's Environment.FogColor replaces and nil restores.
	BaseFogColor = BoundFog ? BoundFog->FogInscatteringLuminance : FLinearColor::Black;
	const USkyLightComponent* BoundSkyLight = SkyLightComponent.Get();
	// The place's own scale is part of the base, so the weather scales from it.
	const float SkyLightScale = FMath::Clamp(Binding.SkyLightIntensityScale, 0.0f, 1.0f);
	BaseSkyLightIntensity = BoundSkyLight ? BoundSkyLight->Intensity * SkyLightScale : 0.0f;
	BaseSkyLightScale = SkyLightScale;
	BaseSkyLightColor = BoundSkyLight ? BoundSkyLight->GetLightColor() : FLinearColor::White;
	bWeatherSkyApplied = false;
	UpdateWeatherSky(/*bForce*/ true);
	if (HasWeatherSky())
	{
		const FMantleWeatherLook Look = GetWeatherLook();
		UE_LOG(LogMantle, Log,
			TEXT("MANTLE_ENV_WEATHER_SKY bound cloud=%d cloud_parameters=0x%02x fog=%d sky_light=%d coverage=%.3f fog_scale=%.3f"),
			CloudMaterial.IsValid() ? 1 : 0, static_cast<uint32>(CloudParameters), BoundFog ? 1 : 0, BoundSkyLight ? 1 : 0,
			Look.CloudCoverage, Look.FogDensityScale);
	}

	// The place's own sun keeps its intensity, color and heading; only its angle is Mantle's.
	// The night sky turns around the same heading, so it is set even without a light.
	UDirectionalLightComponent* Light = SunLight.Get();
	HeadingYawDegrees = (Light && Binding.bPlaceSun) ? Binding.Sun->GetActorRotation().Yaw : 0.0;
	bNoDirectSun = Binding.bNoDirectSun;
	if (Light)
	{
		// In lux: the place builder (or MantleEnvironment, for the default sun) put Mantle units in lux already.
		DayIntensity = Light->Intensity;
		DayColor = Light->LightColor;
		ApplyFlatSunShadows(*Light, FMantleEnvironment::DrawsFlatSky());
		if (bNoDirectSun)
		{
			// A sealed level's sun. The atmosphere and the clouds read the light's intensity and color (its
			// outer-space illuminance), so those stay as they are and the sky light still captures a lit sky. What
			// the light adds to the place goes: its direct diffuse and specular light (Lumen's surface cache reads
			// the same scales), its indirect light and its light in the volumetric fog.
			Light->SetDiffuseScale(0.0f);
			Light->SetSpecularScale(0.0f);
			Light->SetIndirectLightingIntensity(0.0f);
			Light->SetVolumetricScatteringIntensity(0.0f);
		}

		UpdateSky(/*bForce*/ true);

		UE_LOG(LogMantle, Log,
			TEXT("MANTLE_ENV_SKY bound place_sun=%d heading=%.2f day_intensity=%.3f direct_sun=%d sky_light_scale=%.3f hour=%.4f"),
			Binding.bPlaceSun ? 1 : 0, HeadingYawDegrees, DayIntensity, bNoDirectSun ? 0 : 1, SkyLightScale, GetTimeOfDay());
	}

	UpdateNightSky(/*bForce*/ true);

	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_ENV_NIGHT_SKY bound stars=%d moon=%d star_fade=%.3f moon_fade=%.3f lunation=%.3f hour=%.4f"),
		StarDomeMesh.IsValid() ? 1 : 0, MoonMesh.IsValid() ? 1 : 0,
		FMath::Max(AppliedStarFade, 0.0f), FMath::Max(AppliedMoonFade, 0.0f),
		FMantleSkyClock::MoonLunationAtTotalHours(GetTotalHours()), GetTimeOfDay());
}

int32 UMantleEnvironmentSubsystem::ReleaseNightSky()
{
	int32 Released = 0;
	for (const TWeakObjectPtr<UStaticMeshComponent>& Body : { StarDomeMesh, MoonMesh })
	{
		if (AActor* Actor = Body.IsValid() ? Body->GetOwner() : nullptr)
		{
			Actor->Destroy();
			++Released;
		}
	}
	StarDomeMesh.Reset();
	StarDomeMaterial.Reset();
	MoonMesh.Reset();
	MoonMaterial.Reset();
	return Released;
}

bool UMantleEnvironmentSubsystem::HasNightSky() const
{
	return StarDomeMesh.IsValid() || MoonMesh.IsValid();
}

bool UMantleEnvironmentSubsystem::HasWeatherSky() const
{
	return GetLiveCloudMaterial() || FogComponent.IsValid() || SkyLightComponent.IsValid();
}

UMaterialInstanceDynamic* UMantleEnvironmentSubsystem::GetLiveCloudMaterial() const
{
	// The instance outlives a destroyed cloud until garbage collection (Destroy marks the actor
	// and its components, not objects created under them), so the cloud itself must be alive.
	return CloudComponent.IsValid() ? CloudMaterial.Get() : nullptr;
}

void UMantleEnvironmentSubsystem::BindCloudMaterial(UVolumetricCloudComponent& Cloud)
{
	UMaterialInterface* Current = Cloud.GetMaterial();
	// A cloud bound before already draws with the weather's instance; its parent still holds
	// the material's own values.
	UMaterialInstanceDynamic* Existing = Cast<UMaterialInstanceDynamic>(Current);
	const UMaterialInterface* Source = Existing ? Existing->Parent.Get() : Current;
	if (!Current || !Source)
	{
		ReportWeatherCloudParameters(Source, 0);
		return;
	}

	uint8 Found = 0;
	float Unused = 0.0f;
	if (Source->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(FMantleEnvironment::CloudCoverageParameter)), Unused))
	{
		Found |= WeatherCloudCoverageBit;
	}
	if (Source->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(FMantleEnvironment::CloudDensityParameter)), Unused))
	{
		Found |= WeatherCloudDensityBit;
	}
	if (Source->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(FMantleEnvironment::CloudStormParameter)), Unused))
	{
		Found |= WeatherCloudStormBit;
	}
	if (Source->GetVectorParameterValue(FHashedMaterialParameterInfo(FName(FMantleEnvironment::CloudLightningColorParameter)), CloudLightningColorBase))
	{
		Found |= WeatherCloudLightningColorBit;
	}
	if (Source->GetVectorParameterValue(FHashedMaterialParameterInfo(FName(FMantleEnvironment::CloudLightningAnimParameter)), CloudLightningAnimBase))
	{
		Found |= WeatherCloudLightningAnimBit;
	}
	ReportWeatherCloudParameters(Source, Found);
	if (Found == 0)
	{
		return;
	}

	UMaterialInstanceDynamic* Material = Existing ? Existing : UMaterialInstanceDynamic::Create(Current, &Cloud);
	if (!Material)
	{
		return;
	}
	if (!Existing)
	{
		Cloud.SetMaterial(Material);
	}
	CloudMaterial = Material;
	CloudParameters = Found;
}

FMantleWeatherLook UMantleEnvironmentSubsystem::GetWeatherLook(bool* bOutSettled) const
{
	const FMantleWeatherSample Sample = GetWeather();
	if (bOutSettled)
	{
		*bOutSettled = Sample.Blend >= 1.0;
	}
	return FMantleWeatherLook::FromValues(Sample.Values, FMantleSkyClock::SunElevationDegrees(GetTimeOfDay()));
}

void UMantleEnvironmentSubsystem::UpdateWeatherSky(bool bForce)
{
	UMaterialInstanceDynamic* Cloud = GetLiveCloudMaterial();
	UExponentialHeightFogComponent* Fog = FogComponent.Get();
	USkyLightComponent* SkyLight = SkyLightComponent.Get();
	if (!Cloud && !Fog && !SkyLight)
	{
		return;
	}

	bool bSettled = true;
	const FMantleWeatherLook Look = GetWeatherLook(&bSettled);
	RefreshSkyLightState();
	const bool bFirst = bForce || !bWeatherSkyApplied;
	const double Epsilon = MantleEnvironmentDefaults::WeatherLookEpsilon;

	if (Cloud)
	{
		auto WriteScalar = [this, Cloud, bFirst, bSettled](uint8 Bit, const TCHAR* Name, float Target, float& Applied, double Threshold)
		{
			if ((CloudParameters & Bit) && WeatherSkyValueDue(Target, Applied, Threshold, bFirst, bSettled))
			{
				Cloud->SetScalarParameterValue(FName(Name), Target);
				Applied = Target;
			}
		};
		WriteScalar(WeatherCloudCoverageBit, FMantleEnvironment::CloudCoverageParameter, Look.CloudCoverage, AppliedCloudCoverage,
			Epsilon * FMath::Abs(MantleEnvironmentDefaults::CloudCoverageAtFullCover - MantleEnvironmentDefaults::CloudCoverageAtNoCover));
		WriteScalar(WeatherCloudDensityBit, FMantleEnvironment::CloudDensityParameter, Look.CloudDensity, AppliedCloudDensity,
			Epsilon * MantleEnvironmentDefaults::CloudDensityAtFullCover);
		WriteScalar(WeatherCloudStormBit, FMantleEnvironment::CloudStormParameter, Look.StormClouds, AppliedStormClouds, Epsilon);

		// The lightning pulse: the same flash that brightens the light, on every
		// frame of it, and exactly zero the rest of the time, so the clouds never glow on their own.
		if (CloudParameters & WeatherCloudLightningColorBit)
		{
			const float Brightness = CloudLightningColorBase.A * FMantleWeatherLook::CloudLightningScale(LightningFlash);
			if (bFirst || Brightness != AppliedCloudLightning)
			{
				Cloud->SetVectorParameterValue(FName(FMantleEnvironment::CloudLightningColorParameter),
					FLinearColor(CloudLightningColorBase.R, CloudLightningColorBase.G, CloudLightningColorBase.B, Brightness));
				AppliedCloudLightning = Brightness;
			}
		}
		// The material animates its own lightning on each machine's own clock (time times
		// DynamicLightingAnim), which no two clients share, so that rate is held at zero and the
		// newest strike picks the frame (ManualLightningAnim) instead.
		if (CloudParameters & WeatherCloudLightningAnimBit)
		{
			const float Frame = static_cast<float>(LightningCloudFrame);
			if (bFirst || Frame != AppliedCloudFrame)
			{
				Cloud->SetVectorParameterValue(FName(FMantleEnvironment::CloudLightningAnimParameter),
					FLinearColor(CloudLightningAnimBase.R, 0.0f, Frame, CloudLightningAnimBase.A));
				AppliedCloudFrame = Frame;
			}
		}
	}

	if (Fog)
	{
		// A script's Environment.FogDensity multiplies the weather's fog.
		const float Density = BaseFogDensity * Look.FogDensityScale * Override.FogDensity;
		if (WeatherSkyValueDue(Density, AppliedFogDensity, Epsilon * BaseFogDensity, bFirst, bSettled))
		{
			Fog->SetFogDensity(Density);
			AppliedFogDensity = Density;
		}

		// Environment.FogColor replaces the fog's own color while it is set; nil restores it. The weather's tint (dust)
		// moves the fog's own color toward its own.
		const FLinearColor OwnColor = WeatherFogTintAmount > 0.0f ? FMath::Lerp(BaseFogColor, WeatherFogTint, WeatherFogTintAmount) : BaseFogColor;
		const FLinearColor Color = Override.bFogColorSet ? FMantleEnvironmentOverride::LinearFromRgb(Override.FogColor) : OwnColor;
		if (bFirst || !Color.Equals(AppliedFogColor, 1.0e-3f))
		{
			Fog->SetFogInscatteringColor(Color);
			AppliedFogColor = Color;
		}
	}

	if (SkyLight)
	{
		// The fill by the sun's height, from the table for what this machine's renderer does with the sky light. The place's own
		// sky light scale is already in BaseSkyLightIntensity, so it scales the fill too.
		const double SunElevation = FMantleSkyClock::SunElevationDegrees(GetTimeOfDay());
		// The flat sky outdoors has its own day, and the sunlit ground's glow below; an interior place has neither.
		const bool bFlatOutdoors = !bInterior && FMantleEnvironment::DrawsFlatSky();
		const float Fill = static_cast<float>(FMantleWeatherLook::SkyLightFillFor(bFlatOutdoors, SkyLightState, SunElevation, RoofShare));
		// By night the sky light is NightSkyLightBoost times stronger, so what the moon does not reach is dim but readable.
		// Clouds do not dim it (they dim only the moon).
		const float NightShare = static_cast<float>(FMath::SmoothStep(MantleEnvironmentDefaults::NightLightStartDegrees,
			MantleEnvironmentDefaults::NightLightFullDegrees, -SunElevation));
		// Under a roof on the flat sky, which it passes through, it comes down (0 stops, a scale of 1, everywhere else).
		const float RoofStops = CurrentRoofStops();
		const float RoofScale = RoofStops > 0.0f ? FMath::Exp2(-RoofStops) : 1.0f;
		// And it turns from blue toward neutral there. A light's color holds no more than 1 a channel: the rest goes in the intensity.
		float TintScale = 1.0f;
		if (bFlatOutdoors)
		{
			const FLinearColor Tint = MantleEnvironmentDefaults::RoofSkyTintFor(GroundBounce, SunElevation, RoofShare);
			TintScale = FMath::Max3(Tint.R, Tint.G, Tint.B);
			// Writes nothing while the color is the same.
			SkyLight->SetLightColor(BaseSkyLightColor * (Tint * (1.0f / TintScale)));
		}
		const float Intensity = BaseSkyLightIntensity * Look.SkyLightIntensityScale * Fill
			* FMath::Lerp(1.0f, MantleEnvironmentDefaults::NightSkyLightBoost, NightShare) * RoofScale * TintScale;
		const bool bRoofMoved = FMath::Abs(RoofStops - AppliedRoofStops) > MantleEnvironmentDefaults::FlatExposureStep;
		if (bRoofMoved || WeatherSkyValueDue(Intensity, AppliedSkyLightIntensity, Epsilon * BaseSkyLightIntensity * RoofScale, bFirst, bSettled))
		{
			SkyLight->SetIntensity(Intensity);
			AppliedSkyLightIntensity = Intensity;
			AppliedRoofStops = RoofStops;
		}

		// The ground bounce: the lower half of the sky light, scaled by the place's own sky light scale like the sky light is.
		// By night it is at least NightBounceFloor (moonlit-ground blue), whatever the weather: a wall turned from the moon faces
		// half this lower half, and the night's own sky is too dark to light it.
		const FLinearColor NightFloor = MantleEnvironmentDefaults::NightBounceFloor * NightShare;
		const FLinearColor Glow = bFlatOutdoors ? MantleEnvironmentDefaults::FlatGroundGlowFor(true,
			MantleEnvironmentDefaults::FlatGroundReflectanceFor(FlatGroundColor.GetPtrOrNull(), FLinearColor(DayColor)), GetSunIntensity(), SunElevation, RoofShare)
			: FLinearColor::Black;
		const FLinearColor Bounce = FLinearColor(FMath::Max(GroundBounce.R, NightFloor.R) + Glow.R, FMath::Max(GroundBounce.G, NightFloor.G) + Glow.G,
			FMath::Max(GroundBounce.B, NightFloor.B) + Glow.B, 1.0f) * BaseSkyLightScale;
		if (bFirst || !Bounce.Equals(AppliedGroundBounce, 1.0e-6f))
		{
			SkyLight->SetLowerHemisphereColor(Bounce);
			AppliedGroundBounce = Bounce;
		}
	}

	bWeatherSkyApplied = true;
}

void UMantleEnvironmentSubsystem::UpdateNightSky(bool bForce)
{
	UStaticMeshComponent* Dome = StarDomeMesh.Get();
	UStaticMeshComponent* MoonBody = MoonMesh.Get();
	if (!Dome && !MoonBody)
	{
		return;
	}

	// The script's clock when one set it: the stars turn and the moon waxes with its days.
	const double TotalHours = GetTotalHours();
	const double Hour = FMantleSkyClock::Wrap24(TotalHours);
	const double SunElevation = FMantleSkyClock::SunElevationDegrees(Hour);
	const double StepRadians = FMath::DegreesToRadians(MantleEnvironmentDefaults::NightSkyStepDegrees);
	const double StepCos = FMath::Cos(StepRadians);
	// The night sky is additive and draws over the clouds, so it fades with the cover.
	const double CloudVisibility = GetWeatherLook().StarVisibility;

	if (Dome)
	{
		// Environment.StarsVisible replaces the whole fade: shown in full, even by day, or never.
		float Fade = static_cast<float>(FMantleSkyClock::StarFade(SunElevation) * CloudVisibility);
		if (Override.Stars == MantleEnvironmentOverrideValues::StarsShown)
		{
			Fade = 1.0f;
		}
		else if (Override.Stars == MantleEnvironmentOverrideValues::StarsHidden)
		{
			Fade = 0.0f;
		}
		if (bForce || NightSkyFadeDue(Fade, AppliedStarFade))
		{
			if (UMaterialInstanceDynamic* Material = StarDomeMaterial.Get())
			{
				Material->SetScalarParameterValue(FName(FMantleEnvironment::StarFadeParameter), Fade);
			}
			AppliedStarFade = Fade;
		}

		// By day the dome is hidden and left where it was; it catches up the moment it shows.
		const bool bShown = AppliedStarFade > 0.0f;
		const bool bJustShown = SetNightSkyBodyShown(*Dome, bShown);
		if (bShown)
		{
			const FQuat Target = FMantleSkyClock::StarDomeRotation(Hour, HeadingYawDegrees);
			if (bForce || bJustShown || !bDomeTurned || NightSkyTurnRadians(AppliedDomeRotation, Target) >= StepRadians)
			{
				Dome->SetWorldRotation(Target);
				AppliedDomeRotation = Target;
				bDomeTurned = true;
			}
		}
	}

	if (MoonBody)
	{
		const float Fade = static_cast<float>(FMantleSkyClock::MoonFade(SunElevation) * CloudVisibility);
		if (bForce || NightSkyFadeDue(Fade, AppliedMoonFade))
		{
			if (UMaterialInstanceDynamic* Material = MoonMaterial.Get())
			{
				Material->SetScalarParameterValue(FName(FMantleEnvironment::MoonFadeParameter), Fade);
			}
			AppliedMoonFade = Fade;
		}

		const bool bShown = AppliedMoonFade > 0.0f;
		const bool bJustShown = SetNightSkyBodyShown(*MoonBody, bShown);
		if (bShown)
		{
			// Opposite the sun, where the moonlight comes from, always turned the same face to
			// the world. The phase light moves with it, and drifts through the lunation.
			const FVector Direction = FMantleSkyClock::MoonDirection(Hour, HeadingYawDegrees);
			const FVector PhaseLight = FMantleSkyClock::MoonPhaseLightDirection(
				Hour, HeadingYawDegrees, FMantleSkyClock::MoonLunationAtTotalHours(TotalHours));
			if (bForce || bJustShown || !bMoonPlaced
				|| (AppliedMoonDirection | Direction) <= StepCos
				|| (AppliedPhaseLight | PhaseLight) <= StepCos)
			{
				MoonBody->SetWorldLocationAndRotation(
					Direction * MantleEnvironmentDefaults::MoonDistance, (-Direction).Rotation());
				if (UMaterialInstanceDynamic* Material = MoonMaterial.Get())
				{
					Material->SetVectorParameterValue(FName(FMantleEnvironment::PhaseLightDirectionParameter),
						FLinearColor(static_cast<float>(PhaseLight.X), static_cast<float>(PhaseLight.Y),
							static_cast<float>(PhaseLight.Z), 0.0f));
				}
				AppliedMoonDirection = Direction;
				AppliedPhaseLight = PhaseLight;
				bMoonPlaced = true;
			}
		}
	}
}

FMantleSkyLightState UMantleEnvironmentSubsystem::GetTargetLightState() const
{
	FMantleSkyLightState State = FMantleSkyClock::EvaluateLight(GetTimeOfDay(), HeadingYawDegrees);
	// Moonlight comes from at least MinMoonLightElevationDegrees up, on the moon's own bearing (see there).
	if (State.bMoon)
	{
		constexpr double MinMoonLightElevationDegrees = MantleEnvironmentDefaults::MinMoonLightElevationDegrees;
		const double MinSin = FMath::Sin(FMath::DegreesToRadians(MinMoonLightElevationDegrees));
		if (-State.Direction.Z < MinSin)
		{
			const FVector Flat = FVector(State.Direction.X, State.Direction.Y, 0.0).GetSafeNormal();
			if (!Flat.IsNearlyZero())
			{
				State.Direction = Flat * FMath::Cos(FMath::DegreesToRadians(MinMoonLightElevationDegrees)) - FVector::UpVector * MinSin;
			}
		}
	}
	return State;
}

float UMantleEnvironmentSubsystem::GetSunIntensity() const
{
	return SunLight.IsValid() ? DayIntensity * GetWeatherLook().SunIntensityScale * Override.SunIntensityScale : 0.0f;
}

void UMantleEnvironmentSubsystem::UpdateSky(bool bForce)
{
	UDirectionalLightComponent* Light = SunLight.Get();
	if (!Light)
	{
		return;
	}

	const FMantleSkyLightState Target = GetTargetLightState();
	const bool bSwapped = bSkyApplied && Target.bMoon != bAppliedMoon;

	// Stepped, not continuous: Lumen and virtual shadow maps re-light on every re-aim, so the
	// light only moves once the clock has carried it a whole step (or it swaps bodies, which
	// happens at zero intensity where nothing can see the jump).
	const double StepCos = FMath::Cos(FMath::DegreesToRadians(MantleEnvironmentDefaults::SunStepDegrees));
	const bool bStepDue = !bSkyApplied || (AppliedDirection | Target.Direction) <= StepCos;
	if (bForce || bSwapped || bStepDue)
	{
		Light->SetWorldRotation(Target.Direction.Rotation());
		AppliedDirection = Target.Direction;
	}

	if (!bSkyApplied || bSwapped)
	{
		if (Target.bMoon)
		{
			Light->SetLightColor(MantleEnvironmentDefaults::MoonColor);
		}
		else
		{
			Light->SetLightFColor(DayColor);
		}
	}

	// Clouds dim the sun and the moon alike: the ground is not shadowed by them otherwise.
	bool bWeatherSettled = true;
	const float CloudDim = GetWeatherLook(&bWeatherSettled).SunIntensityScale;
	// A script's Environment.SunIntensityScale scales the sun and the moon alike.
	// GetSunIntensity is the sun's part of this, for the game client's twilight sky.
	// The moon is a share of the sun in Mantle units, not lux (Ultra Dynamic Sky keeps its moon at 0.15 lux in physical mode);
	// the lightning flash follows the sky's own physical scale, full by day and none at night.
	const float OldDay = DayIntensity / MantleEnvironmentDefaults::LightUnitScale;
	const float BodyIntensity = (Target.bMoon ? OldDay * MantleEnvironmentDefaults::MoonIntensityScale : DayIntensity)
		* CloudDim * Override.SunIntensityScale;
	// A lightning flash only brightens the light; it never re-aims it.
	const float Flash = bLightningLightsSun
		? OldDay * MantleEnvironmentDefaults::PhysicalSkyScale(FMantleSkyClock::SunElevationDegrees(GetTimeOfDay()))
			* MantleEnvironmentDefaults::LightningFlashIntensityScale * static_cast<float>(LightningFlash)
		: 0.0f;
	const float Intensity = BodyIntensity * static_cast<float>(Target.Fade) + Flash;
	const float Epsilon = DayIntensity * MantleEnvironmentDefaults::IntensityEpsilonScale;
	const bool bFlashEnded = bAppliedFlash && LightningFlash <= 0.0;
	const bool bIntensityDue = bForce || !bSkyApplied || bSwapped || bFlashEnded
		|| FMath::Abs(Intensity - AppliedIntensity) > Epsilon
		// Always land exactly on the ends of a fade, however small the last change, once the
		// weather's dimming has stopped moving too (while it blends, the epsilon above applies).
		|| ((Target.Fade <= 0.0 || Target.Fade >= 1.0) && bWeatherSettled && Intensity != AppliedIntensity);
	if (bIntensityDue)
	{
		Light->SetIntensity(Intensity);
		AppliedIntensity = Intensity;
		bAppliedFlash = LightningFlash > 0.0;
	}

	bAppliedMoon = Target.bMoon;
	bSkyApplied = true;
}

double UMantleEnvironmentSubsystem::GetWeatherSeconds() const
{
	return GetServerSeconds();
}

void UMantleEnvironmentSubsystem::SetWeatherSeed(int32 Seed)
{
	if (Seed == 0 || bNoWeather || (Weather.IsSet() && Weather->GetSeed() == Seed))
	{
		return;
	}
	Weather.Emplace(Seed);

	const FMantleWeatherSample Sample = GetWeather();
	const UWorld* World = GetWorld();
	UE_LOG(LogMantle, Log,
		TEXT("MANTLE_ENV_WEATHER net_mode=%d seed=%d weather_seconds=%.3f slot=%lld weather=%s blend=%.3f"),
		World ? static_cast<int32>(World->GetNetMode()) : -1,
		Seed,
		GetWeatherSeconds(),
		Sample.SlotIndex,
		MantleWeatherStateName(Sample.State),
		Sample.Blend);
}

FMantleWeatherSample UMantleEnvironmentSubsystem::GetWeather() const
{
	FMantleWeatherSample Sample = GetWeatherBeforeCloudCover();
	// Environment:SetCloudCover: the cover a script chose, over whatever the weather is.
	if (Override.CloudCover >= 0.0f)
	{
		Sample.Values.CloudCover = Override.CloudCover;
	}
	return Sample;
}

FMantleWeatherSample UMantleEnvironmentSubsystem::GetWeatherBeforeCloudCover() const
{
	FMantleWeatherSample Natural;
	// An interior (settings.environment.outdoors false) has no sky to rain from: the natural weather stays Clear.
	if (Weather.IsSet() && !bInterior)
	{
		Natural = Weather->Sample(GetWeatherSeconds());
	}
	else
	{
		Natural.Values = FMantleWeatherSequence::ValuesFor(EMantleWeatherState::Clear);
	}
	if (Override.WeatherRevision == 0)
	{
		return Natural;
	}

	// A script's weather: from the values the weather had when the script wrote, to the
	// state it forced, or back to the seeded weather, which keeps moving underneath.
	const double Alpha = OverrideWeatherAlpha(GetServerSeconds());
	const FMantleWeatherValues From = Override.GetFromValues();
	FMantleWeatherSample Out = Natural;
	if (Override.IsWeatherForced())
	{
		const EMantleWeatherState State = Override.GetForcedWeather();
		Out.State = State;
		Out.PreviousState = Override.GetWeatherFrom();
		Out.Blend = Alpha;
		// Settled, it is exactly the forced state's look, as a settled seeded slot is.
		Out.Values = Alpha >= 1.0
			? FMantleWeatherSequence::ValuesFor(State)
			: FMantleWeatherValues::Lerp(From, FMantleWeatherSequence::ValuesFor(State), Alpha);
	}
	else if (Alpha < 1.0)
	{
		Out.PreviousState = Override.GetWeatherFrom();
		Out.Blend = FMath::Min(Alpha, Natural.Blend);
		Out.Values = FMantleWeatherValues::Lerp(From, Natural.Values, Alpha);
	}
	return Out;
}

double UMantleEnvironmentSubsystem::OverrideWeatherAlpha(double ServerSeconds) const
{
	if (Override.WeatherBlendSeconds <= 0.0f)
	{
		return 1.0;
	}
	// Weather time, as the seeded blend runs in.
	const double Elapsed = ServerSeconds - Override.WeatherChangeServerSeconds;
	return FMath::SmoothStep(0.0, static_cast<double>(Override.WeatherBlendSeconds), Elapsed);
}

void UMantleEnvironmentSubsystem::CollectStrikes(double FromSeconds, double ToSeconds, TArray<FMantleLightningStrike>& Out) const
{
	if (!Weather.IsSet())
	{
		return;
	}
	if (Override.WeatherRevision == 0)
	{
		if (!bInterior)
		{
			Weather->CollectStrikes(FromSeconds, ToSeconds, Out);
		}
		return;
	}

	// The last script weather write, in weather time, and the end of its blend.
	const double ChangeSeconds = Override.WeatherChangeServerSeconds;
	const double BlendSeconds = static_cast<double>(Override.WeatherBlendSeconds);
	const double BlendEnd = ChangeSeconds + BlendSeconds;
	const bool bForced = Override.IsWeatherForced();

	// The script's own strikes: from the lightning the weather had when it wrote, to the forced
	// state's (none after a hand-back). Earlier than any seeded strike below, so Out stays in order.
	const double ScriptFrom = FMath::Max(FromSeconds, ChangeSeconds);
	const double ScriptTo = bForced ? ToSeconds : FMath::Min(ToSeconds, BlendEnd);
	if (ScriptTo > ScriptFrom)
	{
		const double FromRate = Override.FromLightningPerMinute;
		const double ToRate = bForced ? FMantleWeatherSequence::ValuesFor(Override.GetForcedWeather()).LightningPerMinute : 0.0;
		FMantleWeatherSequence::CollectScriptStrikes(Weather->GetSeed(), Override.WeatherRevision, ChangeSeconds, ScriptFrom, ScriptTo,
			[FromRate, ToRate, ChangeSeconds, BlendSeconds](double Seconds)
			{
				const double Alpha = BlendSeconds <= 0.0 ? 1.0 : FMath::SmoothStep(0.0, BlendSeconds, Seconds - ChangeSeconds);
				return FMath::Lerp(FromRate, ToRate, Alpha);
			},
			Out);
	}

	// The seeded sequence's own: never while forced, and after a hand-back only once it is whole.
	if (!bForced && !bInterior && ToSeconds > BlendEnd)
	{
		Weather->CollectStrikes(FMath::Max(FromSeconds, BlendEnd), ToSeconds, Out);
	}
}

int32 UMantleEnvironmentSubsystem::MakeServerWeatherSeed()
{
#if !UE_BUILD_SHIPPING
	int32 TestSeed = 0;
	if (FMantleWeatherSequence::ParseTestSeed(FCommandLine::Get(), TestSeed))
	{
		UE_LOG(LogMantle, Warning, TEXT("Environment test switch in use: weather seed %d"), TestSeed);
		return TestSeed;
	}
#endif
	const FGuid Guid = FGuid::NewGuid();
	const int32 Seed = static_cast<int32>(Guid.A ^ Guid.B ^ Guid.C ^ Guid.D);
	return Seed != 0 ? Seed : 1;
}

void UMantleEnvironmentSubsystem::UpdateLightning()
{
	if (!Weather.IsSet())
	{
		LightningFlash = 0.0;
		return;
	}

	const double Now = GetWeatherSeconds();
	if (!bLightningStarted)
	{
		// The first call starts the schedule here: strikes from before this client was
		// watching are not replayed.
		bLightningStarted = true;
		LastLightningSeconds = Now;
	}
	else if (Now > LastLightningSeconds)
	{
		const double From = FMath::Max(LastLightningSeconds, Now - MantleEnvironmentDefaults::LightningCatchUpSeconds);
		TArray<FMantleLightningStrike> Passed;
		CollectStrikes(From, Now, Passed);
		LastLightningSeconds = Now;
		for (const FMantleLightningStrike& Strike : Passed)
		{
			LiveFlashes.Add(Strike);
			OnLightningStrike.Broadcast(Strike);
		}
	}
	// Otherwise the clock stood still or stepped back (a better server-time estimate arrived).
	// LastLightningSeconds stays a high-water mark, so no strike ever fires twice.

	LightningFlash = 0.0;
	double NewestSeconds = -UE_DOUBLE_BIG_NUMBER;
	for (int32 Index = LiveFlashes.Num() - 1; Index >= 0; --Index)
	{
		const double RealAge = Now - LiveFlashes[Index].Seconds;
		if (RealAge >= MantleEnvironmentDefaults::LightningFlashSeconds || RealAge < 0.0)
		{
			LiveFlashes.RemoveAtSwap(Index);
			continue;
		}
		const double Remaining = 1.0 - RealAge / MantleEnvironmentDefaults::LightningFlashSeconds;
		LightningFlash += LiveFlashes[Index].Brightness * Remaining * Remaining;
		// The clouds show the newest strike's frame; it stays put once the flash is over.
		if (LiveFlashes[Index].Seconds > NewestSeconds)
		{
			NewestSeconds = LiveFlashes[Index].Seconds;
			LightningCloudFrame = LiveFlashes[Index].CloudFrame;
		}
	}
}

void UMantleEnvironmentSubsystem::SetOverride(const FMantleEnvironmentOverride& InOverride)
{
	FMantleEnvironmentOverride Next = InOverride;
	Next.Sanitize();
	if (Next == Override)
	{
		return;
	}
	const bool bWeatherChanged = Next.WeatherRevision != Override.WeatherRevision;
	Override = Next;

	// Only a weather write is logged by default: a script may fade the fog, a colour or the clock every frame.
	if (bWeatherChanged || UE_LOG_ACTIVE(LogMantle, Verbose))
	{
		const FMantleWeatherSample Sample = GetWeather();
		const UWorld* World = GetWorld();
		UE_LOG(LogMantle, Log,
			TEXT("MANTLE_ENV_OVERRIDE net_mode=%d hour=%.4f time_scale=%.3f weather=%s forced=%d weather_revision=%d blend=%.3f cloud_cover=%.3f ")
			TEXT("fog_density=%.3f fog_color=%s stars=%d sun_scale=%.3f exposure=%.3f saturation=%.3f contrast=%.3f vignette=%.3f tint=%s ")
			TEXT("bloom=%.3f grading=%s grading_intensity=%.3f"),
			World ? static_cast<int32>(World->GetNetMode()) : -1,
			GetTimeOfDay(), Override.TimeScale, MantleWeatherStateName(Sample.State), Override.IsWeatherForced() ? 1 : 0,
			Override.WeatherRevision, Sample.Blend, Sample.Values.CloudCover,
			Override.FogDensity, Override.bFogColorSet ? *FMantleEnvironmentOverride::RgbToHex(Override.FogColor) : TEXT("none"),
			static_cast<int32>(Override.Stars), Override.SunIntensityScale,
			Override.ExposureBias, Override.Saturation, Override.Contrast, Override.Vignette,
			*FMantleEnvironmentOverride::RgbToHex(Override.ColorTint),
			Override.Bloom, FMantleEnvironmentOverride::ColorGradingName(Override.ColorGrading)
				? FMantleEnvironmentOverride::ColorGradingName(Override.ColorGrading) : TEXT("none"),
			Override.ColorGradingIntensity);
	}

	// The bound sky catches up now, not on its next step; each update still writes only what moved.
	if (SunLight.IsValid())
	{
		UpdateSky();
	}
	UpdateWeatherSky();
	UpdateNightSky();
	UpdatePostProcess();
}

FMantleEnvironmentOverride UMantleEnvironmentSubsystem::MakeClockTimeOverride(double Hour) const
{
	FMantleEnvironmentOverride Next = Override;
	if (!FMath::IsFinite(Hour))
	{
		return Next;
	}
	const double Now = GetServerSeconds();
	const double Total = TotalHoursAt(Now);
	const double Current = FMantleSkyClock::Wrap24(Total);
	const double Target = FMantleSkyClock::Wrap24(Hour);
	if (FMath::IsNearlyEqual(Current, Target, 1e-9))
	{
		return Next;
	}
	Next.bClockSet = true;
	Next.ClockAnchorServerSeconds = Now;
	// The same day: only the hour moves, so the moon's phase carries on from where it was.
	Next.ClockAnchorTotalHours = (Total - Current) + Target;
	Next.ClockRevision = NextEnvironmentOverrideRevision(Override.ClockRevision);
	return Next;
}

FMantleEnvironmentOverride UMantleEnvironmentSubsystem::MakeTimeScaleOverride(double Scale) const
{
	FMantleEnvironmentOverride Next = Override;
	if (!FMath::IsFinite(Scale))
	{
		return Next;
	}
	const float Clamped = static_cast<float>(FMath::Clamp(Scale, 0.0, MantleEnvironmentDefaults::MaxScriptTimeScale));
	if (Clamped == Override.TimeScale)
	{
		return Next;
	}
	// Re-anchored where the clock is now, so a change of rate never jumps the hour.
	const double Now = GetServerSeconds();
	Next.bClockSet = true;
	Next.ClockAnchorTotalHours = TotalHoursAt(Now);
	Next.ClockAnchorServerSeconds = Now;
	Next.TimeScale = Clamped;
	return Next;
}

FMantleEnvironmentOverride UMantleEnvironmentSubsystem::MakeForcedWeatherOverride(EMantleWeatherState State, double BlendSeconds) const
{
	FMantleEnvironmentOverride Next = Override;
	if (Override.IsWeatherForced() && Override.GetForcedWeather() == State)
	{
		return Next;
	}
	const FMantleWeatherSample Now = GetWeatherBeforeCloudCover();
	Next.SetFromValues(Now.Values);
	Next.WeatherFrom = static_cast<uint8>(Now.State);
	Next.WeatherMode = MantleEnvironmentOverrideValues::WeatherForced;
	Next.ForcedWeather = static_cast<uint8>(State);
	Next.WeatherChangeServerSeconds = GetServerSeconds();
	Next.WeatherBlendSeconds = static_cast<float>(FMath::IsFinite(BlendSeconds)
		? FMath::Clamp(BlendSeconds, 0.0, MantleEnvironmentDefaults::MaxScriptWeatherBlendSeconds)
		: MantleEnvironmentDefaults::DefaultScriptWeatherBlendSeconds);
	Next.WeatherRevision = NextEnvironmentOverrideRevision(Override.WeatherRevision);
	return Next;
}

FMantleEnvironmentOverride UMantleEnvironmentSubsystem::MakeNaturalWeatherOverride(double BlendSeconds) const
{
	FMantleEnvironmentOverride Next = Override;
	if (!Override.IsWeatherForced())
	{
		return Next;
	}
	const FMantleWeatherSample Now = GetWeatherBeforeCloudCover();
	Next.SetFromValues(Now.Values);
	Next.WeatherFrom = static_cast<uint8>(Now.State);
	Next.WeatherMode = MantleEnvironmentOverrideValues::WeatherNatural;
	Next.WeatherChangeServerSeconds = GetServerSeconds();
	Next.WeatherBlendSeconds = static_cast<float>(FMath::IsFinite(BlendSeconds)
		? FMath::Clamp(BlendSeconds, 0.0, MantleEnvironmentDefaults::MaxScriptWeatherBlendSeconds)
		: MantleEnvironmentDefaults::DefaultScriptWeatherBlendSeconds);
	Next.WeatherRevision = NextEnvironmentOverrideRevision(Override.WeatherRevision);
	return Next;
}

FMantleEnvironmentOverride UMantleEnvironmentSubsystem::MakeSettingsOverride(const FMantleEnvironmentSettings& Settings) const
{
	FMantleEnvironmentOverride Next;
	const double Now = GetServerSeconds();
	if (Settings.ClockTime.IsSet() || Settings.TimeScale.IsSet())
	{
		// The default clock's reading now, not the current override's: this is the starting point.
		const double Total = Clock.TotalHoursAt(Now);
		Next.bClockSet = true;
		Next.ClockAnchorServerSeconds = Now;
		Next.ClockAnchorTotalHours = Total;
		if (Settings.ClockTime.IsSet() && FMath::IsFinite(*Settings.ClockTime))
		{
			// The same day, as MakeClockTimeOverride keeps it.
			Next.ClockAnchorTotalHours = (Total - FMantleSkyClock::Wrap24(Total)) + FMantleSkyClock::Wrap24(*Settings.ClockTime);
			Next.ClockRevision = 1;
		}
		if (Settings.TimeScale.IsSet())
		{
			Next.TimeScale = static_cast<float>(*Settings.TimeScale);
		}
	}
	if (Settings.Weather.IsSet())
	{
		// Held from the start with no blend: exactly the state's look, as a settled forced weather.
		const EMantleWeatherState State = *Settings.Weather;
		Next.WeatherMode = MantleEnvironmentOverrideValues::WeatherForced;
		Next.ForcedWeather = static_cast<uint8>(State);
		Next.WeatherFrom = static_cast<uint8>(State);
		Next.SetFromValues(FMantleWeatherSequence::ValuesFor(State));
		Next.WeatherChangeServerSeconds = Now;
		Next.WeatherBlendSeconds = 0.0f;
		Next.WeatherRevision = 1;
	}
	if (Settings.ColorTint.IsSet())
	{
		Next.ColorTint = *Settings.ColorTint;
	}
	if (Settings.Saturation.IsSet())
	{
		Next.Saturation = static_cast<float>(*Settings.Saturation);
	}
	if (Settings.Bloom.IsSet() && FMath::IsFinite(*Settings.Bloom))
	{
		// Clamped here, as the Environment.Bloom setter does: Sanitize reads below zero as "unset".
		Next.Bloom = static_cast<float>(FMath::Clamp(*Settings.Bloom, 0.0, MantleEnvironmentDefaults::MaxScriptBloom));
	}
	if (Settings.ColorGrading.IsSet())
	{
		Next.ColorGrading = *Settings.ColorGrading;
	}
	if (Settings.ColorGradingIntensity.IsSet())
	{
		Next.ColorGradingIntensity = static_cast<float>(*Settings.ColorGradingIntensity);
	}
	Next.Sanitize();
	return Next;
}

void UMantleEnvironmentSubsystem::SetLocalLook(const FMantleEnvironmentLocalLook& InLook)
{
	FMantleEnvironmentLocalLook Next = InLook;
	Next.Sanitize();
	if (Next == LocalLook)
	{
		return;
	}
	LocalLook = Next;

	// Only the fields the look sets: "-" follows the server's override.
	auto NumberText = [](const TOptional<float>& Value)
	{
		return Value.IsSet() ? FString::Printf(TEXT("%.3f"), Value.GetValue()) : FString(TEXT("-"));
	};
	const TCHAR* GradingName = LocalLook.ColorGrading.IsSet()
		? FMantleEnvironmentOverride::ColorGradingName(LocalLook.ColorGrading.GetValue())
		: nullptr;
	const UWorld* World = GetWorld();
	UE_LOG(LogMantle, Verbose,
		TEXT("MANTLE_ENV_LOCAL_LOOK net_mode=%d %s exposure=%s saturation=%s contrast=%s vignette=%s tint=%s bloom=%s grading=%s grading_intensity=%s"),
		World ? static_cast<int32>(World->GetNetMode()) : -1,
		LocalLook.IsEmpty() ? TEXT("cleared") : TEXT("set"),
		*NumberText(LocalLook.ExposureBias), *NumberText(LocalLook.Saturation), *NumberText(LocalLook.Contrast),
		*NumberText(LocalLook.Vignette),
		LocalLook.ColorTint.IsSet() ? *FMantleEnvironmentOverride::RgbToHex(LocalLook.ColorTint.GetValue()) : TEXT("-"),
		*NumberText(LocalLook.Bloom),
		LocalLook.ColorGrading.IsSet() ? (GradingName ? GradingName : TEXT("none")) : TEXT("-"),
		*NumberText(LocalLook.ColorGradingIntensity));

	UpdatePostProcess();
}

FMantleEnvironmentOverride UMantleEnvironmentSubsystem::GetPostProcessLook() const
{
	FMantleEnvironmentOverride Look = Override;
	LocalLook.ApplyTo(Look);
	return Look;
}

void UMantleEnvironmentSubsystem::UpdatePostProcess()
{
	UWorld* World = GetWorld();
	// Nothing is drawn on a dedicated server, and a world going away gets nothing new.
	if (!World || World->GetNetMode() == NM_DedicatedServer || World->bIsTearingDown)
	{
		return;
	}
	// The plain sky is lit in plain units, which the game's exposure would darken.
	const bool bFlatSky = FMantleEnvironment::DrawsFlatSky();
	if (!bFlatSky && !FMantleEnvironment::DrawsFullSky())
	{
		return;
	}

	// This player's own look over the replicated one, field by field, in one volume.
	const FMantleEnvironmentOverride Look = GetPostProcessLook();
	RefreshSkyLightState();
	// Where nothing shades the sky light (Low), local exposure stays off outdoors: it deepens shade that is not really there.
	// A flat sky that is metered keeps the project's own, as the PC's higher settings do.
	const bool bFixedCamera = FMantleEnvironment::HasFixedCamera();
	const bool bLocalExposureOff = FMantleWeatherLook::WantsLocalExposureOff(SkyLightState, bInterior) && (!bFlatSky || bFixedCamera);
	PostProcessSkyLightState = SkyLightState;
	bPostProcessSkyLightStateKnown = true;
	// Every client has the volume: it carries the game's auto exposure (ApplyExposureSettings) as well as the look.
	APostProcessVolume* Volume = PostProcessVolume.Get();
	if (!Volume)
	{
		FActorSpawnParameters Params;
		Params.Name = MakeUniqueObjectName(World->PersistentLevel, APostProcessVolume::StaticClass(), TEXT("MantleScriptPostProcess"));
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Volume = World->SpawnActor<APostProcessVolume>(Params);
		if (!Volume)
		{
			return;
		}
		// Every machine spawns its own from the replicated override; this one never replicates.
		Volume->SetReplicates(false);
		Volume->bUnbound = true;
		Volume->BlendWeight = 1.0f;
		Volume->Priority = MantleEnvironmentDefaults::ScriptPostProcessPriority;
		PostProcessVolume = Volume;
	}

	// The exposure always; of the look, only what a script moved off neutral is overridden.
	FPostProcessSettings& Settings = Volume->Settings;
	if (bFixedCamera)
	{
		AppliedFlatExposure = CurrentFlatExposure();
	}
	else
	{
		AppliedExposureFloor = CurrentExposureFloor();
		ApplyExposureSettings(Settings, Look.ExposureBias, PlaceExposure, AppliedExposureFloor);
	}
	ApplyLocalExposureSettings(Settings, bLocalExposureOff);
	Settings.bOverride_ColorSaturation = Look.Saturation != 1.0f;
	Settings.ColorSaturation = FVector4(Look.Saturation, Look.Saturation, Look.Saturation, 1.0f);
	Settings.bOverride_ColorContrast = Look.Contrast != 1.0f;
	Settings.ColorContrast = FVector4(Look.Contrast, Look.Contrast, Look.Contrast, 1.0f);
	AppliedRoofHighlightContrast = CurrentRoofHighlightContrast();
	ApplyRoofHighlightSettings(Settings, AppliedRoofHighlightContrast);
	Settings.bOverride_VignetteIntensity = Look.Vignette >= 0.0f;
	Settings.VignetteIntensity = FMath::Max(Look.Vignette, 0.0f);
	const FLinearColor Tint = FMantleEnvironmentOverride::LinearFromRgb(Look.ColorTint);
	Settings.bOverride_ColorGain = Look.ColorTint != MantleEnvironmentOverrideValues::White;
	Settings.ColorGain = FVector4(Tint.R, Tint.G, Tint.B, 1.0f);
	if (bFixedCamera)
	{
		ApplyFlatExposureSettings(Settings, Look.ExposureBias, PlaceExposure, AppliedFlatExposure);
	}
	// Bloom, and a preset's LUT. A missing LUT grades nothing (it was logged once).
	// The flat sky is drawn without bloom, and a script's look does not turn it on.
	Settings.bOverride_BloomIntensity = !bFlatSky && Look.Bloom >= 0.0f;
	Settings.BloomIntensity = FMath::Max(Look.Bloom, 0.0f);
	ApplyBloomThresholdSettings(Settings, PlaceBloomThreshold);
	UTexture* Lut = Look.ColorGrading != MantleEnvironmentOverrideValues::ColorGradingNone
		? ResolveColorGradingLut(Look.ColorGrading)
		: nullptr;
	Settings.bOverride_ColorGradingLUT = Lut != nullptr;
	Settings.ColorGradingLUT = Lut;
	Settings.bOverride_ColorGradingIntensity = Lut != nullptr;
	Settings.ColorGradingIntensity = Lut ? Look.ColorGradingIntensity : 0.0f;
	Volume->bEnabled = true;
}

UCurveFloat* UMantleEnvironmentSubsystem::GetPhysicalExposureCurve()
{
	// Built once from the pack's 41 points (no asset), linear between them; kept for the whole process.
	static TStrongObjectPtr<UCurveFloat> PhysicalCurve;
	if (!PhysicalCurve.IsValid())
	{
		PhysicalCurve.Reset(NewObject<UCurveFloat>(GetTransientPackage(), TEXT("MantlePhysicalExposureCurve")));
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(MantleEnvironmentDefaults::PhysicalCurveEV); ++Index)
		{
			const FKeyHandle Key = PhysicalCurve->FloatCurve.AddKey(MantleEnvironmentDefaults::PhysicalCurveEV[Index], MantleEnvironmentDefaults::PhysicalCurveBias[Index]);
			PhysicalCurve->FloatCurve.SetKeyInterpMode(Key, RCIM_Linear);
		}
	}
	return PhysicalCurve.Get();
}

void UMantleEnvironmentSubsystem::ApplyExposureSettings(FPostProcessSettings& Settings, const float ScriptBias,
	const TOptional<FMantleExposureSettings>& Exposure, const float MinEv100)
{
	// Ultra Dynamic Sky's own exposure in physical mode: histogram metering, compensation 0 (not the engine's +1) plus a
	// script's (else the place's) bias, its physical compensation curve by the scene's EV100, up to MaxExposure; with Mantle's
	// floor (ExposureFloorFor) and twice its speed. A place's old mode and range keys are not used.
	const float PlaceBias = Exposure.IsSet() ? static_cast<float>(Exposure->Bias) : 0.0f;
	Settings.bOverride_AutoExposureBias = true;
	Settings.AutoExposureBias = ScriptBias != 0.0f ? ScriptBias : PlaceBias;
	Settings.bOverride_AutoExposureMethod = true;
	Settings.AutoExposureMethod = EAutoExposureMethod::AEM_Histogram;
	Settings.bOverride_AutoExposureMinBrightness = true;
	Settings.AutoExposureMinBrightness = FMath::Min(MinEv100, MantleEnvironmentDefaults::MaxExposure);
	Settings.bOverride_AutoExposureMaxBrightness = true;
	Settings.AutoExposureMaxBrightness = MantleEnvironmentDefaults::MaxExposure;
	Settings.bOverride_AutoExposureBiasCurve = true;
	Settings.AutoExposureBiasCurve = GetPhysicalExposureCurve();
	Settings.bOverride_AutoExposureSpeedUp = true;
	Settings.AutoExposureSpeedUp = MantleEnvironmentDefaults::ExposureSpeedUp;
	Settings.bOverride_AutoExposureSpeedDown = true;
	Settings.AutoExposureSpeedDown = MantleEnvironmentDefaults::ExposureSpeedDown;
}

void UMantleEnvironmentSubsystem::ApplyFlatExposureSettings(FPostProcessSettings& Settings, const float ScriptBias,
	const TOptional<FMantleExposureSettings>& Exposure, const float Stops)
{
	const float PlaceBias = Exposure.IsSet() ? static_cast<float>(Exposure->Bias) : 0.0f;
	const float AllStops = Stops + (ScriptBias != 0.0f ? ScriptBias : PlaceBias);
	// A shader parameter in full floats, so a day's 2^-14.7 keeps all its steps.
	const float Wanted = FMath::Exp2(AllStops);
	const float Tint = FMath::Max(Wanted, MantleEnvironmentDefaults::MinDeviceTint);
	// The gain comes after the look's contrast, so it takes the rest as that contrast would have shown it.
	const float Rest = Wanted / Tint;
	Settings.bOverride_ColorGain |= Rest < 1.0f;
	Settings.ColorGain.W = FMath::Pow(Rest, static_cast<float>(Settings.ColorContrast.X));
	Settings.bOverride_SceneColorTint = true;
	Settings.SceneColorTint = FLinearColor(Tint, Tint, Tint);
	Settings.bOverride_AutoExposureMethod = true;
	Settings.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
	// Without this a manual exposure also takes the camera's aperture, shutter and film speed.
	Settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Settings.AutoExposureApplyPhysicalCameraExposure = false;
	Settings.bOverride_AutoExposureBias = true;
	// The exposure is only how the picture is stored on the way (MinStoredTint). It makes up what the tint may not, so that what is
	// stored is as bright as the tint shows it, and a material that undoes the exposure (M_WorldItemCard) undoes all but Rest.
	Settings.AutoExposureBias = FMath::Min(FMath::Log2(Tint / MantleEnvironmentDefaults::MinStoredTint), 0.0f);
}

void UMantleEnvironmentSubsystem::SetPlaceExposure(const TOptional<FMantleExposureSettings>& Exposure)
{
	PlaceExposure = Exposure;
	if (Exposure.IsSet())
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_ENV_EXPOSURE bias=%.3f"), Exposure->Bias);
	}
	UpdatePostProcess();
}

void UMantleEnvironmentSubsystem::UpdateClockJumpRelight()
{
	const UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	// Lumen's own check (r.LumenScene.PropagateGlobalLightingChange) speeds up one frame when the sun or the sky light changes
	// 4 times over; its surface cache and radiance cache still relight distant surfaces a slice a frame, nearest first. These
	// two make it relight everything every frame while they are on (a second of extra GPU work, after a jump only).
	static IConsoleVariable* const SceneLighting = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LumenScene.Lighting.ForceLightingUpdate"));
	static IConsoleVariable* const RadianceCache = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.RadianceCache.ForceFullUpdate"));
	const double Hour = GetTimeOfDay();
	const double Now = FPlatformTime::Seconds();
	if (LastTickHour >= 0.0)
	{
		// The shorter way round the clock, so 23:59 to 00:01 is two minutes.
		const double Moved = FMath::Abs(FMantleSkyClock::Wrap24(Hour - LastTickHour + 12.0) - 12.0);
		if (Moved > MantleEnvironmentDefaults::ClockJumpHours)
		{
			if (LumenRelightUntilSeconds <= Now)
			{
				UE_LOG(LogMantle, Log, TEXT("MANTLE_ENV_CLOCK_JUMP from=%.2f to=%.2f: Lumen relights fully for %.1f s"),
					LastTickHour, Hour, MantleEnvironmentDefaults::ClockJumpRelightSeconds);
			}
			LumenRelightUntilSeconds = Now + MantleEnvironmentDefaults::ClockJumpRelightSeconds;
			if (SceneLighting) { SceneLighting->Set(1, ECVF_SetByCode); }
			if (RadianceCache) { RadianceCache->Set(1, ECVF_SetByCode); }
		}
	}
	LastTickHour = Hour;
	if (LumenRelightUntilSeconds > 0.0 && Now >= LumenRelightUntilSeconds)
	{
		LumenRelightUntilSeconds = 0.0;
		if (SceneLighting) { SceneLighting->Set(0, ECVF_SetByCode); }
		if (RadianceCache) { RadianceCache->Set(0, ECVF_SetByCode); }
	}
}

float UMantleEnvironmentSubsystem::CurrentExposureFloor() const
{
	// An interior has no sun, so the hour must not move its floor: it is the fixed night one.
	return bInterior ? MantleEnvironmentDefaults::NightExposureFloor
		: MantleEnvironmentDefaults::ExposureFloorFor(FMantleSkyClock::SunElevationDegrees(GetTimeOfDay()));
}

float UMantleEnvironmentSubsystem::CurrentFlatExposure() const
{
	if (MeteredStops.IsSet())
	{
		// ApplyFlatExposureSettings adds the bias, which the metered stops hold already: a new one is eased in, as on the PC.
		return *MeteredStops - GetExposureBias();
	}
	return MantleEnvironmentDefaults::FlatCameraStopsFor(bInterior, FMantleSkyClock::SunElevationDegrees(GetTimeOfDay()), RoofShare,
		FMantleEnvironment::MetersFinishedPicture());
}

float UMantleEnvironmentSubsystem::GetExposureBias() const
{
	const float ScriptBias = GetPostProcessLook().ExposureBias;
	return ScriptBias != 0.0f ? ScriptBias : PlaceExposure.IsSet() ? static_cast<float>(PlaceExposure->Bias) : 0.0f;
}

float UMantleEnvironmentSubsystem::CurrentRoofStops() const
{
	return !bInterior && FMantleEnvironment::DrawsFlatSky()
		? MantleEnvironmentDefaults::FlatSkyLightStopsFor(FMantleEnvironment::HasFixedCamera() && !FMantleEnvironment::MetersFinishedPicture(),
			FMantleSkyClock::SunElevationDegrees(GetTimeOfDay()), RoofShare) : 0.0f;
}

float UMantleEnvironmentSubsystem::CurrentRoofHighlightContrast() const
{
	return !bInterior && FMantleEnvironment::DrawsFlatSky()
		? MantleEnvironmentDefaults::RoofHighlightContrastFor(FMantleSkyClock::SunElevationDegrees(GetTimeOfDay()), RoofShare, DaylightInView) : 1.0f;
}

void UMantleEnvironmentSubsystem::StopClockJumpRelight()
{
	LastTickHour = -1.0;
	if (LumenRelightUntilSeconds <= 0.0)
	{
		return;
	}
	// The two variables are the process's: left on, every later world would do the extra graphics work.
	LumenRelightUntilSeconds = 0.0;
	if (IConsoleVariable* SceneLighting = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LumenScene.Lighting.ForceLightingUpdate")))
	{
		SceneLighting->Set(0, ECVF_SetByCode);
	}
	if (IConsoleVariable* RadianceCache = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.RadianceCache.ForceFullUpdate")))
	{
		RadianceCache->Set(0, ECVF_SetByCode);
	}
}

void UMantleEnvironmentSubsystem::ApplyFlatSunShadows(UDirectionalLightComponent& Sun, bool bFlatSky)
{
	if (bFlatSky)
	{
		Sun.SetCascadeDistributionExponent(MantleEnvironmentDefaults::FlatSunShadowLayerRatio);
	}
}

void UMantleEnvironmentSubsystem::ApplyLocalExposureSettings(FPostProcessSettings& Settings, const bool bLocalExposureOff)
{
	// Both contrast scales at 1 is no local exposure; unset keeps the project's own (r.DefaultFeature.LocalExposure.*).
	Settings.bOverride_LocalExposureHighlightContrastScale = bLocalExposureOff;
	Settings.bOverride_LocalExposureShadowContrastScale = bLocalExposureOff;
	if (bLocalExposureOff)
	{
		Settings.LocalExposureHighlightContrastScale = 1.0f;
		Settings.LocalExposureShadowContrastScale = 1.0f;
	}
}

void UMantleEnvironmentSubsystem::ApplyRoofHighlightSettings(FPostProcessSettings& Settings, const float HighlightContrast)
{
	const bool bOn = HighlightContrast < 1.0f;
	Settings.bOverride_ColorContrastHighlights = bOn;
	Settings.bOverride_ColorCorrectionHighlightsMin = bOn;
	Settings.bOverride_ColorCorrectionHighlightsMax = bOn;
	if (!bOn)
	{
		return;
	}
	// Unreal's contrast turns about middle grey (0.18), so the highlights meet the rest of the picture there.
	Settings.ColorContrastHighlights = FVector4(HighlightContrast, HighlightContrast, HighlightContrast, 1.0f);
	Settings.ColorCorrectionHighlightsMin = 0.18f * FMath::Exp2(MantleEnvironmentDefaults::RoofHighlightFrom);
	Settings.ColorCorrectionHighlightsMax = 0.18f * FMath::Exp2(MantleEnvironmentDefaults::RoofHighlightTo);
}

EMantleSkyLightState UMantleEnvironmentSubsystem::GetSkyLightState()
{
	if (!FMantleEnvironment::DrawsFullSky())
	{
		return EMantleSkyLightState::Unshaded;
	}
	// Looked up once (the engine's own variables live for the whole process); read every tick.
	static const IConsoleVariable* const GiMethod = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicGlobalIlluminationMethod"));
	static const IConsoleVariable* const LumenDiffuse = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow"));
	static const IConsoleVariable* const FinalGather = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.FinalGatherMethod"));
	static const IConsoleVariable* const RayTracingEnable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Enable"));
	static const IConsoleVariable* const LumenHardwareRayTracing = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing"));
	static const IConsoleVariable* const DistanceFieldAo = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DistanceFieldAO"));
	static const IConsoleVariable* const AoQuality = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AOQuality"));
	auto Read = [](const IConsoleVariable* Variable, const int32 WhenMissing) { return Variable ? Variable->GetInt() : WhenMissing; };
	const bool bLumenOn = Read(GiMethod, 1) == 1 && Read(LumenDiffuse, 1) != 0;
	const bool bDistanceFieldShadingOn = Read(DistanceFieldAo, 1) != 0 && Read(AoQuality, 1) > 0;
	// r.Lumen.FinalGatherMethod 0 is the lighter irradiance field gather (Balanced); 1 is the screen probe gather. Missing counts as 1.
	const bool bLumenLightGather = Read(FinalGather, 1) == 0;
	// Ray tracing in force: r.RayTracing.Enable (the Ray tracing row in Settings sets it live) and Lumen's hardware ray tracing. The
	// engine defines r.RayTracing.Enable with default 1 (RayTracingGeometryManager.cpp:33-36), so it is never missing: a dedicated server,
	// or any process where the graphics settings never ran, reads it as 1 and gets LumenRT (x4), what every place had before the states.
	// The fallback of 0 below is never taken. A missing hardware switch counts as on (its default).
	const bool bRayTraced = Read(RayTracingEnable, 0) != 0 && Read(LumenHardwareRayTracing, 1) != 0;
	return FMantleWeatherLook::SkyLightStateFor(bLumenOn, bDistanceFieldShadingOn, bLumenLightGather, bRayTraced);
}

void UMantleEnvironmentSubsystem::RefreshSkyLightState()
{
	const EMantleSkyLightState State = GetSkyLightState();
	if (bSkyLightStateKnown && State == SkyLightState)
	{
		return;
	}
	SkyLightState = State;
	bSkyLightStateKnown = true;
	const TCHAR* Name = State == EMantleSkyLightState::LumenRT ? TEXT("lumen_rt")
		: (State == EMantleSkyLightState::Lumen ? TEXT("lumen")
		: (State == EMantleSkyLightState::LumenLight ? TEXT("lumen_light")
		: (State == EMantleSkyLightState::DistanceField ? TEXT("distance_field") : TEXT("unshaded"))));
	UE_LOG(LogMantle, Log, TEXT("MANTLE_SKY_LIGHT_STATE state=%s fill_at_dusk=%.3f fill_by_day=%.3f local_exposure=%s interior=%d"), Name,
		FMantleWeatherLook::SkyLightFillFor(!bInterior && FMantleEnvironment::DrawsFlatSky(), State, 2.0, 0.0f),
		FMantleWeatherLook::SkyLightFillFor(!bInterior && FMantleEnvironment::DrawsFlatSky(), State, 90.0, 0.0f),
		FMantleWeatherLook::WantsLocalExposureOff(State, bInterior) ? TEXT("off") : TEXT("on"), bInterior ? 1 : 0);
}

void UMantleEnvironmentSubsystem::ApplyBloomThresholdSettings(FPostProcessSettings& Settings, const TOptional<double>& Threshold)
{
	// Unset keeps the engine's own threshold (-1: everything glows), as before.
	Settings.bOverride_BloomThreshold = Threshold.IsSet();
	if (Threshold.IsSet())
	{
		Settings.BloomThreshold = static_cast<float>(*Threshold);
	}
}

void UMantleEnvironmentSubsystem::SetPlaceBloomThreshold(const TOptional<double>& Threshold)
{
	PlaceBloomThreshold = Threshold;
	if (Threshold.IsSet())
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_ENV_BLOOM_THRESHOLD threshold=%.3f"), *Threshold);
	}
	UpdatePostProcess();
}

void UMantleEnvironmentSubsystem::SetWeatherFogTint(const FLinearColor& Tint, float Amount)
{
	const float Share = FMath::IsFinite(Amount) ? FMath::Clamp(Amount, 0.0f, 1.0f) : 0.0f;
	if (Share == WeatherFogTintAmount && (Share == 0.0f || Tint.Equals(WeatherFogTint, 1.0e-4f)))
	{
		return;
	}
	WeatherFogTint = Tint;
	WeatherFogTintAmount = Share;
}

void UMantleEnvironmentSubsystem::SetGroundBounce(const FLinearColor& Color)
{
	GroundBounce = FLinearColor(FMath::Max(Color.R, 0.0f), FMath::Max(Color.G, 0.0f), FMath::Max(Color.B, 0.0f), 1.0f);
}

UTexture* UMantleEnvironmentSubsystem::ResolveColorGradingLut(uint8 Preset)
{
	const FSoftObjectPath Path = FMantleEnvironmentOverride::ColorGradingLutPath(Preset);
	if (Path.IsNull())
	{
		return nullptr;
	}
	const uint8 Bit = static_cast<uint8>(1u << Preset);
	if ((ColorGradingLutMissing & Bit) != 0)
	{
		return nullptr;
	}
	if (UTexture* Loaded = Cast<UTexture>(Path.ResolveObject()))
	{
		return Loaded;
	}

	// Loaded by path, so nothing references it: DefaultGame.ini's DirectoriesToAlwaysCook cooks
	// /Game/Mantle/Materials. A 256x16 texture, so a blocking load on the write that first asks is cheap.
	const TCHAR* Name = FMantleEnvironmentOverride::ColorGradingName(Preset);
	const FString PackageName = Path.GetLongPackageName();
	if (!FPackageName::DoesPackageExist(PackageName))
	{
		ColorGradingLutMissing |= Bit;
		UE_LOG(LogMantle, Warning,
			TEXT("MANTLE_LUT missing %s: no %s color grading on this client (no tool in the repo authors the LUT assets)"),
			*Path.ToString(), Name);
		return nullptr;
	}
	UTexture* Lut = LoadObject<UTexture>(nullptr, *Path.ToString(), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Lut)
	{
		ColorGradingLutMissing |= Bit;
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_LUT could not load %s as a texture: no %s color grading on this client"),
			*Path.ToString(), Name);
		return nullptr;
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_LUT loaded %s"), *Path.ToString());
	return Lut;
}
