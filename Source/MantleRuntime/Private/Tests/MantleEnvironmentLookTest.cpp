// Copyright Joshua Eger. All Rights Reserved.
#include "Curves/CurveFloat.h"
#include "MantleEnvironment.h"
#include "MantleEnvironmentDefaults.h"
#include "MantleEnvironmentSubsystem.h"
#include "MantlePlaceBuilder.h"
#include "MantlePlaceParser.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/Scene.h"
#include "HAL/IConsoleManager.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// The place's exposure and fog (settings.environment.exposure and .fog): the parser's rules for both, and how an exposure
// becomes a post-process volume's settings. No network, no world.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleEnvironmentLookTestPrivate
{
	/** A complete place whose settings.environment is Environment (the text between the braces). */
	FString PlaceJson(const FString& Environment)
	{
		return FString::Printf(
			TEXT("{\"schemaVersion\":1,\"placeId\":\"plc_look_test\",\"revision\":{\"number\":1,\"state\":\"draft\"},")
				TEXT("\"metadata\":{\"name\":\"Look test\",\"authorId\":\"usr_test\"},\"settings\":{\"environment\":{%s}},\"assets\":[],\"entities\":[]}"),
			*Environment);
	}

	bool HasErrorAt(const FMantleParseResult& Result, const FString& Path)
	{
		return Result.Errors.ContainsByPredicate([&Path](const FMantleParseError& Error)
		{
			return Error.Path.Equals(Path, ESearchCase::CaseSensitive);
		});
	}

	/** Parses Environment and says whether it was refused at Path (and refused at all). */
	bool RefusedAt(const FString& Environment, const FString& Path)
	{
		const FMantleParseResult Result = FMantlePlaceParser::ParseFromString(PlaceJson(Environment));
		return !Result.bSuccess && HasErrorAt(Result, Path);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentExposureParserAcceptsTest,
	"Mantle.Runtime.Parser.EnvironmentLook.Accepts",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentExposureParserAcceptsTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentLookTestPrivate;

	// Every key of both blocks.
	const FMantleParseResult Full = FMantlePlaceParser::ParseFromString(PlaceJson(
		TEXT("\"exposure\":{\"mode\":\"auto\",\"bias\":-1.5,\"minBrightness\":0.5,\"maxBrightness\":6},")
		TEXT("\"fog\":{\"density\":0.005,\"heightFalloff\":0.4,\"inscatteringColor\":[0.447,0.638,1],\"startDistance\":2500,")
		TEXT("\"directionalInscatteringColor\":[0.25,0.25,0.125]}")));
	if (!TestTrue(TEXT("a place with exposure and fog parses"), Full.bSuccess))
	{
		AddError(Full.ErrorSummary());
		return false;
	}
	const FMantleEnvironmentSettings& Environment = Full.Place.Settings.Environment;
	TestFalse(TEXT("the block is not empty"), Environment.IsEmpty());
	if (TestTrue(TEXT("the exposure is read"), Environment.Exposure.IsSet()))
	{
		TestTrue(TEXT("mode auto"), Environment.Exposure->Mode == EMantleExposureMode::Auto);
		TestEqual(TEXT("bias"), Environment.Exposure->Bias, -1.5);
		TestTrue(TEXT("min brightness"), Environment.Exposure->MinBrightness.IsSet() && *Environment.Exposure->MinBrightness == 0.5);
		TestTrue(TEXT("max brightness"), Environment.Exposure->MaxBrightness.IsSet() && *Environment.Exposure->MaxBrightness == 6.0);
	}
	if (TestTrue(TEXT("the fog is read"), Environment.Fog.IsSet()))
	{
		const FMantleFogSettings& Fog = *Environment.Fog;
		TestFalse(TEXT("and is not empty"), Fog.IsEmpty());
		TestTrue(TEXT("density"), Fog.Density.IsSet() && *Fog.Density == 0.005);
		TestTrue(TEXT("height falloff"), Fog.HeightFalloff.IsSet() && *Fog.HeightFalloff == 0.4);
		TestTrue(TEXT("start distance"), Fog.StartDistance.IsSet() && *Fog.StartDistance == 2500.0);
		if (TestTrue(TEXT("inscattering color"), Fog.InscatteringColor.IsSet()))
		{
			TestNearlyEqual(TEXT("its green"), Fog.InscatteringColor->G, 0.638f, 1.0e-4f);
			TestNearlyEqual(TEXT("its blue"), Fog.InscatteringColor->B, 1.0f, 1.0e-4f);
		}
		if (TestTrue(TEXT("directional inscattering color"), Fog.DirectionalInscatteringColor.IsSet()))
		{
			TestNearlyEqual(TEXT("its blue"), Fog.DirectionalInscatteringColor->B, 0.125f, 1.0e-4f);
		}
	}

	// Each at its edge: a color brighter than 1 is allowed, to 10 a channel.
	const FMantleParseResult Edges = FMantlePlaceParser::ParseFromString(PlaceJson(
		TEXT("\"exposure\":{\"mode\":\"auto\",\"bias\":4,\"minBrightness\":0.03,\"maxBrightness\":0.03},")
		TEXT("\"fog\":{\"density\":0.05,\"heightFalloff\":0.001,\"inscatteringColor\":[10,10,10],\"startDistance\":1000000,")
		TEXT("\"directionalInscatteringColor\":[0,0,0]}")));
	TestTrue(TEXT("the ranges' edges parse"), Edges.bSuccess);
	TestTrue(TEXT("a bias at the lower edge parses"), FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"exposure\":{\"bias\":-4}"))).bSuccess);

	// Fixed is the default: a bias alone, or mode fixed spelled out.
	const FMantleParseResult Biased = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"exposure\":{\"bias\":0.5}")));
	if (TestTrue(TEXT("a bias alone parses"), Biased.bSuccess) && TestTrue(TEXT("and sets the exposure"), Biased.Place.Settings.Environment.Exposure.IsSet()))
	{
		TestTrue(TEXT("fixed, with no mode written"), Biased.Place.Settings.Environment.Exposure->Mode == EMantleExposureMode::Fixed);
		TestFalse(TEXT("with no range"), Biased.Place.Settings.Environment.Exposure->MinBrightness.IsSet());
	}
	TestTrue(TEXT("mode fixed parses"), FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"exposure\":{\"mode\":\"fixed\"}"))).bSuccess);
	TestTrue(TEXT("an empty fog parses"), FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"fog\":{}"))).bSuccess);

	// A place with neither is the place it always was.
	const FMantleParseResult Plain = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"saturation\":1.2")));
	TestTrue(TEXT("a place without them parses"), Plain.bSuccess);
	TestFalse(TEXT("with no exposure"), Plain.Place.Settings.Environment.Exposure.IsSet());
	TestFalse(TEXT("and no fog"), Plain.Place.Settings.Environment.Fog.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentExposureParserRefusesTest,
	"Mantle.Runtime.Parser.EnvironmentLook.Refuses",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentExposureParserRefusesTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentLookTestPrivate;
	const FString Exposure = TEXT("/settings/environment/exposure");
	const FString Fog = TEXT("/settings/environment/fog");

	TestTrue(TEXT("exposure not an object"), RefusedAt(TEXT("\"exposure\":\"auto\""), Exposure));
	TestTrue(TEXT("a mode outside the list"), RefusedAt(TEXT("\"exposure\":{\"mode\":\"manual\"}"), Exposure + TEXT("/mode")));
	TestTrue(TEXT("a mode in the wrong case"), RefusedAt(TEXT("\"exposure\":{\"mode\":\"Auto\"}"), Exposure + TEXT("/mode")));
	TestTrue(TEXT("an unknown exposure key"), RefusedAt(TEXT("\"exposure\":{\"compensation\":1}"), Exposure + TEXT("/compensation")));
	TestTrue(TEXT("a bias past 4"), RefusedAt(TEXT("\"exposure\":{\"bias\":4.5}"), Exposure + TEXT("/bias")));
	TestTrue(TEXT("a bias below -4"), RefusedAt(TEXT("\"exposure\":{\"bias\":-4.5}"), Exposure + TEXT("/bias")));
	TestTrue(TEXT("a bias that is a string"), RefusedAt(TEXT("\"exposure\":{\"bias\":\"1\"}"), Exposure + TEXT("/bias")));
	TestTrue(TEXT("a minimum below 0.03"),
		RefusedAt(TEXT("\"exposure\":{\"mode\":\"auto\",\"minBrightness\":0.01}"), Exposure + TEXT("/minBrightness")));
	TestTrue(TEXT("a maximum past 20"),
		RefusedAt(TEXT("\"exposure\":{\"mode\":\"auto\",\"maxBrightness\":21}"), Exposure + TEXT("/maxBrightness")));
	TestTrue(TEXT("a range without mode auto"), RefusedAt(TEXT("\"exposure\":{\"minBrightness\":0.5}"), Exposure + TEXT("/minBrightness")));
	TestTrue(TEXT("a range with mode fixed"),
		RefusedAt(TEXT("\"exposure\":{\"mode\":\"fixed\",\"maxBrightness\":4}"), Exposure + TEXT("/maxBrightness")));
	TestTrue(TEXT("a minimum above the maximum"),
		RefusedAt(TEXT("\"exposure\":{\"mode\":\"auto\",\"minBrightness\":4,\"maxBrightness\":2}"), Exposure + TEXT("/minBrightness")));

	TestTrue(TEXT("fog not an object"), RefusedAt(TEXT("\"fog\":0.01"), Fog));
	TestTrue(TEXT("an unknown fog key"), RefusedAt(TEXT("\"fog\":{\"maxOpacity\":0.5}"), Fog + TEXT("/maxOpacity")));
	TestTrue(TEXT("a density past 0.05"), RefusedAt(TEXT("\"fog\":{\"density\":0.06}"), Fog + TEXT("/density")));
	TestTrue(TEXT("a negative density"), RefusedAt(TEXT("\"fog\":{\"density\":-0.001}"), Fog + TEXT("/density")));
	TestTrue(TEXT("a falloff of 0"), RefusedAt(TEXT("\"fog\":{\"heightFalloff\":0}"), Fog + TEXT("/heightFalloff")));
	TestTrue(TEXT("a falloff past 2"), RefusedAt(TEXT("\"fog\":{\"heightFalloff\":2.5}"), Fog + TEXT("/heightFalloff")));
	TestTrue(TEXT("a color channel past 10"),
		RefusedAt(TEXT("\"fog\":{\"inscatteringColor\":[0.5,10.5,0.5]}"), Fog + TEXT("/inscatteringColor/1")));
	TestTrue(TEXT("a negative color channel"),
		RefusedAt(TEXT("\"fog\":{\"inscatteringColor\":[-0.1,0.5,0.5]}"), Fog + TEXT("/inscatteringColor/0")));
	TestTrue(TEXT("a color of two numbers"),
		RefusedAt(TEXT("\"fog\":{\"directionalInscatteringColor\":[0.2,0.2]}"), Fog + TEXT("/directionalInscatteringColor")));
	TestTrue(TEXT("a negative start distance"), RefusedAt(TEXT("\"fog\":{\"startDistance\":-1}"), Fog + TEXT("/startDistance")));
	TestTrue(TEXT("a start distance past 1e6"), RefusedAt(TEXT("\"fog\":{\"startDistance\":1000001}"), Fog + TEXT("/startDistance")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentDeviceCameraTest,
	"Mantle.Runtime.Environment.DeviceCamera",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentDeviceCameraTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentDefaults;

	// The camera meters the picture; only where the flat sky is drawn and the settings do not ask for that is it fixed.
	TestFalse(TEXT("the PC meters"), FMantleEnvironment::WantsFixedCamera(false, false));
	TestFalse(TEXT("a flat sky that asks for it meters"), FMantleEnvironment::WantsFixedCamera(true, true));
	TestTrue(TEXT("one that does not is fixed"), FMantleEnvironment::WantsFixedCamera(true, false));
	TestFalse(TEXT("this PC meters"), FMantleEnvironment::HasFixedCamera());

	TestFalse(TEXT("this PC does not meter the finished picture"), FMantleEnvironment::MetersFinishedPicture());

	// The sky light in a closed room: down as far as the fixed camera opens, or a few stops where the camera meters.
	TestEqual(TEXT("fixed: as far as the camera opens"), FlatSkyLightStopsFor(true, 60.0, 1.0f), FlatRoofStopsFor(60.0, 1.0f));
	TestEqual(TEXT("metered: a closed room by day"), FlatSkyLightStopsFor(false, 60.0, 1.0f), MeteredRoofStops);
	TestEqual(TEXT("metered: half way is half"), FlatSkyLightStopsFor(false, 60.0, 0.5f), MeteredRoofStops * 0.5f);
	TestEqual(TEXT("metered: nothing in the open"), FlatSkyLightStopsFor(false, 60.0, 0.0f), 0.0f);
	TestEqual(TEXT("metered: nothing by night"), FlatSkyLightStopsFor(false, -60.0, 1.0f), 0.0f);
	// The sky light's color in a closed room: less blue by day, as bright, and untouched in the open and by night.
	const FLinearColor Bounce(1164.0f, 1857.0f, 2985.0f);
	const FLinearColor Tint = RoofSkyTintFor(Bounce, 48.6, 1.0f);
	TestTrue(TEXT("a room's daylight loses blue"), FMath::IsNearlyEqual(Tint.B / Tint.R, 0.57f, 0.01f));
	TestTrue(TEXT("and stays as bright"), FMath::IsNearlyEqual(Tint.R * 0.2126f + Tint.G * 1.48f * 0.7152f + Tint.B * 2.206f * 0.0722f,
		0.2126f + 1.48f * 0.7152f + 2.206f * 0.0722f, 0.02f));
	const FLinearColor Half = RoofSkyTintFor(Bounce, 48.6, 0.5f);
	TestTrue(TEXT("half way under a roof is part of it"), Half.B / Half.R > Tint.B / Tint.R && Half.B < Half.R);
	TestEqual(TEXT("nothing in the open"), RoofSkyTintFor(Bounce, 48.6, 0.0f), FLinearColor::White);
	TestEqual(TEXT("nothing by night"), RoofSkyTintFor(Bounce, -60.0, 1.0f), FLinearColor::White);
	TestEqual(TEXT("nothing before there is a sky"), RoofSkyTintFor(FLinearColor::Black, 48.6, 1.0f), FLinearColor::White);
	TestEqual(TEXT("softer highlights in a room with daylight in view"), RoofHighlightContrastFor(48.6, 1.0f, 1.0f), RoofHighlightContrast);
	TestEqual(TEXT("a room with only lamps keeps its look"), RoofHighlightContrastFor(48.6, 1.0f, 0.0f), 1.0f);
	TestEqual(TEXT("the open's own"), RoofHighlightContrastFor(48.6, 0.0f, 1.0f), 1.0f);
	TestTrue(TEXT("only partly at sunset"), FMath::IsNearlyEqual(RoofHighlightContrastFor(0.0, 1.0f, 1.0f), 0.7f, 1.0e-4f));
	TestEqual(TEXT("the night's own"), RoofHighlightContrastFor(-60.0, 1.0f, 1.0f), 1.0f);
	TestTrue(TEXT("nothing to take out of a grey sky"), RoofSkyTintFor(FLinearColor(5.0f, 5.0f, 5.0f), 48.6, 1.0f).Equals(FLinearColor::White, 1.0e-4f));
	// Where a camera that meters starts under a roof: open by just what the sky light comes down.
	TestEqual(TEXT("a camera that meters the finished picture starts from the sky light's step"), FlatCameraStopsFor(false, 60.0, 1.0f, true),
		FlatExposureStopsFor(60.0) + MeteredRoofStops);
	TestEqual(TEXT("and from the hour's in the open"), FlatCameraStopsFor(false, 60.0, 0.0f, true), FlatExposureStopsFor(60.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentExposureSettingsTest,
	"Mantle.Runtime.Environment.PlaceExposure",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentExposureSettingsTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentDefaults;

	// Always Unreal's auto exposure as Ultra Dynamic Sky's physical mode sets it, whatever the place says.
	{
		FPostProcessSettings Settings;
		UMantleEnvironmentSubsystem::ApplyExposureSettings(Settings, 0.0f, TOptional<FMantleExposureSettings>(), NightExposureFloor);
		TestTrue(TEXT("histogram metering"), Settings.bOverride_AutoExposureMethod && Settings.AutoExposureMethod == EAutoExposureMethod::AEM_Histogram);
		TestTrue(TEXT("compensation 0, not the engine's +1"), Settings.bOverride_AutoExposureBias && Settings.AutoExposureBias == 0.0f);
		TestTrue(TEXT("the floor given"), Settings.bOverride_AutoExposureMinBrightness && Settings.AutoExposureMinBrightness == NightExposureFloor);
		TestTrue(TEXT("up to the pack's 20"), Settings.bOverride_AutoExposureMaxBrightness && Settings.AutoExposureMaxBrightness == MaxExposure);
		TestTrue(TEXT("the physical curve"), Settings.bOverride_AutoExposureBiasCurve
			&& Settings.AutoExposureBiasCurve == UMantleEnvironmentSubsystem::GetPhysicalExposureCurve());
		TestTrue(TEXT("twice the engine's speed into the light"), Settings.bOverride_AutoExposureSpeedUp && Settings.AutoExposureSpeedUp == ExposureSpeedUp);
		TestTrue(TEXT("and into the dark"), Settings.bOverride_AutoExposureSpeedDown && Settings.AutoExposureSpeedDown == ExposureSpeedDown);
	}
	// The place's bias applies, a script's replaces it; the place's old mode and range keys do not.
	{
		FMantleExposureSettings Place;
		Place.Mode = EMantleExposureMode::Auto;
		Place.Bias = -1.0;
		Place.MinBrightness = 0.5;
		Place.MaxBrightness = 4.0;
		FPostProcessSettings Settings;
		UMantleEnvironmentSubsystem::ApplyExposureSettings(Settings, 0.0f, Place, DayExposureFloor);
		TestEqual(TEXT("the place's bias"), Settings.AutoExposureBias, -1.0f);
		TestEqual(TEXT("not the place's minimum"), Settings.AutoExposureMinBrightness, DayExposureFloor);
		TestEqual(TEXT("nor its maximum"), Settings.AutoExposureMaxBrightness, MaxExposure);
		UMantleEnvironmentSubsystem::ApplyExposureSettings(Settings, 3.0f, Place, DayExposureFloor);
		TestEqual(TEXT("a script's bias replaces the place's"), Settings.AutoExposureBias, 3.0f);
		TestFalse(TEXT("no tint on the picture"), Settings.bOverride_SceneColorTint);
	}
	// A floor above the top cannot empty the range.
	{
		FPostProcessSettings Settings;
		UMantleEnvironmentSubsystem::ApplyExposureSettings(Settings, 0.0f, TOptional<FMantleExposureSettings>(), 40.0f);
		TestTrue(TEXT("the floor is at most the top"), Settings.AutoExposureMinBrightness <= Settings.AutoExposureMaxBrightness);
	}
	// The floor by the sun: the night's in the dark, none (the pack's) by day, moving between.
	TestEqual(TEXT("the night's floor"), ExposureFloorFor(-30.0), NightExposureFloor);
	TestEqual(TEXT("from 6 degrees down"), ExposureFloorFor(ExposureFloorNightBelowDegrees), NightExposureFloor);
	TestEqual(TEXT("the day's from 10 up"), ExposureFloorFor(ExposureFloorDayAboveDegrees), DayExposureFloor);
	TestEqual(TEXT("and at noon"), ExposureFloorFor(60.0), DayExposureFloor);
	const float Dusk = ExposureFloorFor(2.0);
	TestTrue(TEXT("between at dusk"), Dusk < NightExposureFloor && Dusk > DayExposureFloor);
	TestTrue(TEXT("inside Lumen's cached range at night (exposure about floor + 1.1 >= -3 with CachedLightingPreExposure 9)"),
		NightExposureFloor + 1.1f >= -3.0f);

	// The PC draws the full sky, never the flat one.
	TestTrue(TEXT("the full sky here"), FMantleEnvironment::DrawsFullSky());
	TestFalse(TEXT("not the flat one"), FMantleEnvironment::DrawsFlatSky());

	// The fixed camera: a tint on the picture, the same bias rule, and a manual exposure that takes nothing from the physical camera.
	{
		FMantleExposureSettings Place;
		Place.Bias = -1.0;
		// Unreal stores the picture at the tint, held up to MinStoredTint, times the manual exposure.
		auto Stored = [](const FPostProcessSettings& Of) { return FMath::Max(Of.SceneColorTint.R, MinStoredTint) * FMath::Exp2(Of.AutoExposureBias); };
		// Neither may be under 2^-14, which a device's 16-bit floats lose: the rest is the gain, through the contrast before it.
		auto Shows = [&Stored](const FPostProcessSettings& Of, float Stops)
		{
			const float Rest = FMath::Log2(static_cast<float>(Of.ColorGain.W)) / static_cast<float>(Of.ColorContrast.X);
			return Of.bOverride_SceneColorTint && Of.bOverride_AutoExposureBias && Of.SceneColorTint.R == Of.SceneColorTint.G
				&& Of.SceneColorTint.R == Of.SceneColorTint.B && FMath::IsNearlyEqual(FMath::Log2(Of.SceneColorTint.R) + Rest, Stops, 1.0e-3f)
				&& FMath::IsNearlyEqual(Stored(Of), Of.SceneColorTint.R, 1.0e-7f) && Stored(Of) > FMath::Exp2(-14.0f)
				&& Of.bOverride_ColorGain == (Rest < 0.0f);
		};
		FPostProcessSettings Settings;
		UMantleEnvironmentSubsystem::ApplyFlatExposureSettings(Settings, 0.0f, TOptional<FMantleExposureSettings>(), -14.0f);
		TestTrue(TEXT("flat: manual"), Settings.bOverride_AutoExposureMethod && Settings.AutoExposureMethod == EAutoExposureMethod::AEM_Manual);
		TestTrue(TEXT("flat: no physical camera"), Settings.bOverride_AutoExposureApplyPhysicalCameraExposure && !Settings.AutoExposureApplyPhysicalCameraExposure);
		TestTrue(TEXT("flat: its stops, below what Unreal stores by the tint alone"), Shows(Settings, -14.0f));
		Settings.ColorContrast = FVector4(1.5, 1.5, 1.5, 1.0);
		UMantleEnvironmentSubsystem::ApplyFlatExposureSettings(Settings, 0.0f, TOptional<FMantleExposureSettings>(), -16.0f);
		TestTrue(TEXT("flat: and with a contrast"), Shows(Settings, -16.0f));
		Settings.ColorContrast = FVector4(1.0, 1.0, 1.0, 1.0);
		UMantleEnvironmentSubsystem::ApplyFlatExposureSettings(Settings, 0.0f, Place, -14.0f);
		TestTrue(TEXT("flat: the place's bias"), Shows(Settings, -15.0f));
		Settings = FPostProcessSettings();
		UMantleEnvironmentSubsystem::ApplyFlatExposureSettings(Settings, 3.0f, Place, -14.0f);
		TestTrue(TEXT("flat: a script's replaces it"), Shows(Settings, -11.0f));
		UMantleEnvironmentSubsystem::ApplyFlatExposureSettings(Settings, 0.0f, TOptional<FMantleExposureSettings>(), 0.56f);
		TestTrue(TEXT("flat: the night's"), Shows(Settings, 0.56f));
		TestFalse(TEXT("flat: a script's tint is left alone"), Settings.bOverride_ColorGain);
	}
	TestEqual(TEXT("flat: held through the night"), FlatExposureStopsFor(-60.0), static_cast<float>(FlatExposureStops[0]));
	TestEqual(TEXT("flat: and through the day"), FlatExposureStopsFor(60.0), static_cast<float>(FlatExposureStops[UE_ARRAY_COUNT(FlatExposureStops) - 1]));
	// Under a roof by day the camera opens as far as the night's; in the open, and by night, not at all.
	TestEqual(TEXT("roof: nothing in the open"), FlatRoofStopsFor(60.0, 0.0f), 0.0f);
	TestTrue(TEXT("roof: a closed room by day is the night's"),
		FMath::IsNearlyEqual(FlatExposureStopsFor(60.0) + FlatRoofStopsFor(60.0, 1.0f), static_cast<float>(FlatExposureStops[0]), 1.0e-4f));
	TestTrue(TEXT("roof: half way is half the stops"), FMath::IsNearlyEqual(FlatRoofStopsFor(60.0, 0.5f), 7.63f, 1.0e-4f));
	TestEqual(TEXT("roof: nothing by night"), FlatRoofStopsFor(-60.0, 1.0f), 0.0f);
	// An interior place is at the night's already: a roof, or the hour, adds nothing to it.
	for (const double Elevation : { -60.0, 0.0, 60.0 })
	{
		TestEqual(TEXT("interior: the night's in the open"), FlatCameraStopsFor(true, Elevation, 0.0f), static_cast<float>(FlatExposureStops[0]));
		TestEqual(TEXT("interior: and closed in"), FlatCameraStopsFor(true, Elevation, 1.0f), static_cast<float>(FlatExposureStops[0]));
	}
	TestTrue(TEXT("outdoors: the roof adds its stops"),
		FMath::IsNearlyEqual(FlatCameraStopsFor(false, 60.0, 0.5f), FlatExposureStopsFor(60.0) + FlatRoofStopsFor(60.0, 0.5f), 1.0e-4f));
	// The sun's shadow layers: the PC's keep the engine's, the flat sky's near one is closer in. How far shadows reach is the same.
	{
		const UDirectionalLightComponent* Engine = GetDefault<UDirectionalLightComponent>();
		UDirectionalLightComponent* Sun = NewObject<UDirectionalLightComponent>();
		UMantleEnvironmentSubsystem::ApplyFlatSunShadows(*Sun, false);
		TestEqual(TEXT("shadows: the PC's layers are the engine's"), Sun->CascadeDistributionExponent, Engine->CascadeDistributionExponent);
		UMantleEnvironmentSubsystem::ApplyFlatSunShadows(*Sun, true);
		TestEqual(TEXT("shadows: the flat sky's layers are its own"), Sun->CascadeDistributionExponent, FlatSunShadowLayerRatio);
		TestEqual(TEXT("shadows: and reach as far"), Sun->DynamicShadowDistanceMovableLight, Engine->DynamicShadowDistanceMovableLight);
		// The engine gives the near one of two layers 1 part and the far one the ratio's.
		const float NearLayerMeters = Sun->DynamicShadowDistanceMovableLight / 100.0f / (1.0f + Sun->CascadeDistributionExponent);
		TestTrue(TEXT("shadows: the near one of two covers about 36 m"), FMath::IsNearlyEqual(NearLayerMeters, 36.4f, 0.5f));
	}
	// The sunlit ground's glow: the flat sky's by day in the open; none on the PC, under a roof, or once the sun has set.
	{
		const FLinearColor Average = FlatGroundReflectanceFor(nullptr, FLinearColor(1.0f, 0.5f, 0.2f));
		TestTrue(TEXT("ground: not read, a fifth in every color, whatever the sun's"), Average.Equals(FLinearColor(0.2f, 0.2f, 0.2f), 1.0e-6f));
		const auto Glow = [&Average](const bool bFlatSky, const double SunElevation, const float RoofShare)
		{
			return FlatGroundGlowFor(bFlatSky, Average, 100000.0f, SunElevation, RoofShare);
		};
		const auto Even = [](const float Value) { return FLinearColor(Value, Value, Value); };
		TestTrue(TEXT("glow: a fifth of the sun on level ground, spread evenly"), Glow(true, 90.0, 0.0f).Equals(Even(6366.2f), 0.1f));
		TestTrue(TEXT("glow: half with the sun 30 degrees up"), Glow(true, 30.0, 0.0f).Equals(Even(3183.1f), 0.1f));
		TestTrue(TEXT("glow: half way under a roof is half"), Glow(true, 90.0, 0.5f).Equals(Even(3183.1f), 0.1f));
		TestEqual(TEXT("glow: none in a closed room"), Glow(true, 60.0, 1.0f), FLinearColor::Black);
		TestEqual(TEXT("glow: none at sunset"), Glow(true, 0.0, 0.0f), FLinearColor::Black);
		TestEqual(TEXT("glow: none at midnight"), Glow(true, -60.0, 0.0f), FLinearColor::Black);
		TestEqual(TEXT("glow: none on the PC"), Glow(false, 60.0, 0.0f), FLinearColor::Black);
		TestTrue(TEXT("glow: each color by what the ground gives back of it"),
			FlatGroundGlowFor(true, FLinearColor(0.5f, 0.4f, 0.2f), 100000.0f, 90.0, 0.0f).Equals(FLinearColor(15915.5f, 12732.4f, 6366.2f), 0.2f));

		// The ground that was read: its brightness between the limits, its color in the sun's.
		const auto Ground = [](const FLinearColor& Color, const FLinearColor& Sun = FLinearColor::White) { return FlatGroundReflectanceFor(&Color, Sun); };
		TestTrue(TEXT("ground: a pale one as it is"), Ground(Even(0.4f)).Equals(Even(0.4f), 1.0e-4f));
		TestTrue(TEXT("ground: snow no more than half"), Ground(Even(0.9f)).Equals(Even(0.5f), 1.0e-4f));
		TestTrue(TEXT("ground: asphalt no less than a fifth"), Ground(Even(0.04f)).Equals(Even(0.2f), 1.0e-4f));
		TestTrue(TEXT("ground: black is even"), Ground(FLinearColor::Black).Equals(Even(0.2f), 1.0e-4f));
		const FLinearColor Sand = Ground(FLinearColor(0.5f, 0.3f, 0.15f));
		TestTrue(TEXT("ground: sand keeps its color"), FMath::IsNearlyEqual(Sand.R / Sand.B, 0.5f / 0.15f, 1.0e-3f) && Sand.R > Sand.G && Sand.G > Sand.B);
		TestTrue(TEXT("ground: a warm sun warms it"), Ground(Even(0.4f), FLinearColor(1.0f, 0.8f, 0.6f)).R > Ground(Even(0.4f), FLinearColor(1.0f, 0.8f, 0.6f)).B);
		bool bLit = true;
		bool bTinted = true;
		for (const FLinearColor& Color : { FLinearColor(0.6f, 0.0f, 0.0f), FLinearColor(0.0f, 0.0f, 0.8f), FLinearColor(0.02f, 0.3f, 0.01f), FLinearColor(0.9f, 0.9f, 0.1f), Even(1.0f) })
		{
			for (const FLinearColor& Sun : { FLinearColor::White, FLinearColor(1.0f, 0.4f, 0.1f), FLinearColor(0.0f, 0.0f, 1.0f) })
			{
				const FLinearColor Back = Ground(Color, Sun);
				const float Brightness = Back.GetLuminance();
				bLit &= Brightness > 0.2f - 1.0e-4f && Brightness < 0.5f + 1.0e-4f;
				bTinted &= FMath::Max3(Back.R, Back.G, Back.B) <= FlatGroundMostTint * Brightness + 1.0e-3f && FMath::Min3(Back.R, Back.G, Back.B) >= -1.0e-6f;
			}
		}
		TestTrue(TEXT("ground: no ground and no sun leave the limits"), bLit);
		TestTrue(TEXT("ground: and no color fills the shade"), bTinted);
	}
	TestTrue(TEXT("flat: linear between points"), FMath::IsNearlyEqual(FlatExposureStopsFor(1.5), -11.8f, 1.0e-4f));

	// The physical curve is the pack's 41 points: -1.73 in the dark, +1 in daylight.
	const UCurveFloat* Curve = UMantleEnvironmentSubsystem::GetPhysicalExposureCurve();
	if (TestNotNull(TEXT("the curve"), Curve))
	{
		TestTrue(TEXT("dark end"), FMath::IsNearlyEqual(Curve->GetFloatValue(-9.163f), -1.7288f, 1.0e-4f));
		TestTrue(TEXT("daylight end"), FMath::IsNearlyEqual(Curve->GetFloatValue(13.6f), 1.0f, 1.0e-4f));
		TestTrue(TEXT("linear between points"), FMath::IsNearlyEqual(Curve->GetFloatValue((12.462f + 13.031f) * 0.5f), (0.1507f + 0.4806f) * 0.5f, 1.0e-4f));
	}

	// The sky glows: the sun's ratio by day, unscaled at night, as the pack's physical mode measured.
	TestEqual(TEXT("sky glow by day"), PhysicalSkyScale(30.0), LightUnitScale);
	TestEqual(TEXT("sky glow at night"), PhysicalSkyScale(-30.0), 1.0f);
	TestTrue(TEXT("the sun's own light lasts longer than the sky's after sunset"), PhysicalSunScale(-6.0) > PhysicalSkyScale(-6.0));
	TestTrue(TEXT("the default sun is a clear noon's lux"), FMath::IsNearlyEqual(DefaultSunIntensity * LightUnitScale, 114688.0f, 1.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentInteriorTest,
	"Mantle.Runtime.Environment.Interior",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentInteriorTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentLookTestPrivate;

	// The keys parse: outdoors false is an interior, the threshold is a number in range, and a wrong type is refused.
	const FMantleParseResult Interior = FMantlePlaceParser::ParseFromString(
		PlaceJson(TEXT("\"outdoors\":false,\"bloom\":2,\"bloomThreshold\":2.0")));
	if (!TestTrue(TEXT("an interior place with a bloom threshold parses"), Interior.bSuccess))
	{
		AddError(Interior.ErrorSummary());
		return false;
	}
	const FMantleEnvironmentSettings& Settings = Interior.Place.Settings.Environment;
	TestTrue(TEXT("outdoors false is read"), Settings.bNoOutdoors);
	TestTrue(TEXT("and the threshold"), Settings.BloomThreshold.IsSet() && *Settings.BloomThreshold == 2.0);
	TestFalse(TEXT("a block with those keys is not empty"), Settings.IsEmpty());
	TestFalse(TEXT("outdoors is true unless the file says false"),
		FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"outdoors\":true"))).Place.Settings.Environment.bNoOutdoors);
	// Outdoor unless the creator chose Indoor: no outdoors key, or no environment block at all, is outdoor.
	{
		const FMantleParseResult NoKey = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("")));
		TestTrue(TEXT("an environment block with no outdoors key parses"), NoKey.bSuccess);
		TestFalse(TEXT("no outdoors key is outdoor"), NoKey.Place.Settings.Environment.bNoOutdoors);
		const FMantleParseResult NoBlock = FMantlePlaceParser::ParseFromString(
			TEXT("{\"schemaVersion\":1,\"placeId\":\"plc_look_test\",\"revision\":{\"number\":1,\"state\":\"draft\"},")
			TEXT("\"metadata\":{\"name\":\"Look test\",\"authorId\":\"usr_test\"},\"settings\":{},\"assets\":[],\"entities\":[]}"));
		TestTrue(TEXT("a place with no environment block parses"), NoBlock.bSuccess);
		TestFalse(TEXT("no environment block is outdoor"), NoBlock.Place.Settings.Environment.bNoOutdoors);
	}
	TestTrue(TEXT("outdoors must be a boolean"), RefusedAt(TEXT("\"outdoors\":\"no\""), TEXT("/settings/environment/outdoors")));
	TestTrue(TEXT("a threshold past 8 is refused"), RefusedAt(TEXT("\"bloomThreshold\":9"), TEXT("/settings/environment/bloomThreshold")));
	TestTrue(TEXT("and a negative one"), RefusedAt(TEXT("\"bloomThreshold\":-1"), TEXT("/settings/environment/bloomThreshold")));

	// The threshold reaches the volume's settings, and unset leaves the engine's own.
	{
		FPostProcessSettings Applied;
		UMantleEnvironmentSubsystem::ApplyBloomThresholdSettings(Applied, TOptional<double>(2.0));
		TestTrue(TEXT("a threshold is overridden"), Applied.bOverride_BloomThreshold);
		TestEqual(TEXT("to the place's value"), Applied.BloomThreshold, 2.0f);
		UMantleEnvironmentSubsystem::ApplyBloomThresholdSettings(Applied, TOptional<double>());
		TestFalse(TEXT("an unset threshold is not overridden"), Applied.bOverride_BloomThreshold);
	}

	// An interior place gets no default sun, sky light, atmosphere, clouds or fog; an outdoor one gets all of them.
	int32 Clouds = 0;
	auto CountEnvironmentActors = [this, &Clouds](const FMantlePlace& Place, int32& OutSuns, int32& OutOthers)
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MantleEnvironmentInteriorTestWorld"));
		if (!TestNotNull(TEXT("a world"), World))
		{
			return;
		}
		FMantleBuildResult Result;
		FMantleEnvironment::Apply(World, Place, Result);
		// Without a sun or sky nothing is bound, and every subsystem path that reads them copes: the clock still runs, the
		// sun gives no light, no sky weather is driven, and a tick is a no-op.
		if (UMantleEnvironmentSubsystem* Subsystem = World->GetSubsystem<UMantleEnvironmentSubsystem>())
		{
			if (Place.Settings.Environment.bNoOutdoors)
			{
				TestTrue(TEXT("an interior is marked"), Subsystem->IsInterior());
				TestEqual(TEXT("it has no sun to give light"), Subsystem->GetSunIntensity(), 0.0f);
				TestFalse(TEXT("no sky weather is driven"), Subsystem->HasWeatherSky());
				TestFalse(TEXT("and no night sky"), Subsystem->HasNightSky());
				TestFalse(TEXT("so the subsystem has nothing to tick"), Subsystem->IsTickable());
				TestEqual(TEXT("its natural weather is held at Clear"), static_cast<int32>(Subsystem->GetWeather().State), static_cast<int32>(EMantleWeatherState::Clear));
				Subsystem->Tick(0.016f);
				// A script's storm still strikes indoors, so it has to tick.
				Subsystem->SetOverride(Subsystem->MakeForcedWeatherOverride(EMantleWeatherState::Storm, 0.0));
				TestTrue(TEXT("a script's storm makes an interior tick"), Subsystem->IsTickable());
			}
			else
			{
				TestFalse(TEXT("an outdoor place is not an interior"), Subsystem->IsInterior());
				const bool bHadNightSky = Subsystem->HasNightSky();
				TestEqual(TEXT("releasing the night sky destroys what was bound"), Subsystem->ReleaseNightSky() > 0, bHadNightSky);
				TestFalse(TEXT("and leaves none"), Subsystem->HasNightSky());
			}
		}
		OutSuns = 0;
		OutOthers = 0;
		Clouds = 0;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->IsA<ADirectionalLight>())
			{
				++OutSuns;
			}
			else if (It->IsA<ASkyLight>() || It->IsA<ASkyAtmosphere>() || It->IsA<AVolumetricCloud>() || It->IsA<AExponentialHeightFog>())
			{
				++OutOthers;
				Clouds += It->IsA<AVolumetricCloud>() ? 1 : 0;
			}
		}
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
	};

	int32 Suns = 0, Others = 0;
	CountEnvironmentActors(Interior.Place, Suns, Others);
	TestEqual(TEXT("an interior place spawns no default sun"), Suns, 0);
	TestEqual(TEXT("nor any other sky actor"), Others, 0);

	FMantlePlace Outdoor = Interior.Place;
	Outdoor.Settings.Environment.bNoOutdoors = false;
	CountEnvironmentActors(Outdoor, Suns, Others);
	TestEqual(TEXT("an outdoor place with no sun of its own gets the default one"), Suns, 1);
	TestTrue(TEXT("and the rest of the sky"), Others > 0);
	TestEqual(TEXT("with the PC's 3D clouds"), Clouds, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentInteriorLampTest,
	"Mantle.Runtime.Environment.InteriorLamp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentInteriorLampTest::RunTest(const FString& Parameters)
{
	// A directional light outdoors is a sun, in Mantle units (x LightUnitScale lux). An interior has no sun: its directional
	// light is the creator's lamp, published in lux as the level had it (Unreal's default 10), and built at that.
	auto BuiltLux = [this](const bool bOutdoors) -> float
	{
		const FString Json = FString::Printf(
			TEXT("{\"schemaVersion\":1,\"placeId\":\"plc_lamp_test\",\"revision\":{\"number\":1,\"state\":\"draft\"},")
				TEXT("\"metadata\":{\"name\":\"Lamp test\",\"authorId\":\"usr_test\"},\"settings\":{\"environment\":{\"outdoors\":%s}},\"assets\":[],")
				TEXT("\"entities\":[{\"id\":\"ent_lamp\",\"type\":\"DirectionalLight\",\"parent\":null,")
				TEXT("\"transform\":{\"location\":[0,0,0],\"rotation\":[0,-45,0],\"scale\":[1,1,1]},\"properties\":{\"intensity\":10,\"color\":[1,1,1]}}]}"),
			bOutdoors ? TEXT("true") : TEXT("false"));
		const FMantleParseResult Parsed = FMantlePlaceParser::ParseFromString(Json);
		if (!TestTrue(TEXT("the place parses"), Parsed.bSuccess))
		{
			AddError(Parsed.ErrorSummary());
			return -1.0f;
		}
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MantleInteriorLampTestWorld"));
		if (!TestNotNull(TEXT("a world"), World))
		{
			return -1.0f;
		}
		FMantleBuildOptions Options;
		Options.bRuntimeEnvironment = false;
		const FMantleBuildResult Built = FMantlePlaceBuilder::Build(World, Parsed.Place, Options);
		float Lux = -1.0f;
		if (const ADirectionalLight* Light = Cast<ADirectionalLight>(Built.FindActor(TEXT("ent_lamp"))))
		{
			Lux = Light->GetLightComponent()->Intensity;
		}
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		return Lux;
	};

	TestEqual(TEXT("an interior's directional light at 10 builds at 10 lux"), BuiltLux(false), 10.0f);
	TestEqual(TEXT("an outdoor one at 10 is a sun: 10 x LightUnitScale lux"), BuiltLux(true), 10.0f * MantleEnvironmentDefaults::LightUnitScale);
	TestEqual(TEXT("an interior lamp's lux reads back as authored"), MantleEnvironmentDefaults::DirectionalLightAuthored(10.0, true), 10.0);
	TestEqual(TEXT("a sun's lux reads back in Mantle units"),
		MantleEnvironmentDefaults::DirectionalLightAuthored(MantleEnvironmentDefaults::DirectionalLightLux(3.5, false), false), 3.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleSkyLightStateOrderTest,
	"Mantle.Runtime.Environment.SkyLightStateOrder",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleSkyLightStateOrderTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentLookTestPrivate;

	// A settings change reaches the post-process volume (local exposure) whichever caller sees it first: the sky light update
	// from outside the tick, then the tick. The tick used to ask only "did the state change just now", so the first caller
	// used the change up and the volume kept its old state.
	struct FScopedVariables
	{
		TArray<TPair<IConsoleVariable*, int32>> Saved;
		void Set(const TCHAR* Name, const int32 Value)
		{
			if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				if (!Saved.ContainsByPredicate([Variable](const TPair<IConsoleVariable*, int32>& Entry) { return Entry.Key == Variable; }))
				{
					Saved.Emplace(Variable, Variable->GetInt());
				}
				Variable->Set(Value, ECVF_SetByConsole);
			}
		}
		~FScopedVariables()
		{
			for (const TPair<IConsoleVariable*, int32>& Entry : Saved)
			{
				Entry.Key->Set(Entry.Value, ECVF_SetByConsole);
			}
		}
	} Variables;
	// Start from full Lumen (local exposure on).
	Variables.Set(TEXT("r.DynamicGlobalIlluminationMethod"), 1);
	Variables.Set(TEXT("r.Lumen.DiffuseIndirect.Allow"), 1);
	Variables.Set(TEXT("r.DistanceFieldAO"), 1);
	Variables.Set(TEXT("r.AOQuality"), 2);

	const FMantleParseResult Outdoor = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"outdoors\":true")));
	if (!TestTrue(TEXT("an outdoor place parses"), Outdoor.bSuccess))
	{
		AddError(Outdoor.ErrorSummary());
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MantleSkyLightStateOrderTestWorld"));
	if (!TestNotNull(TEXT("a world"), World))
	{
		return false;
	}
	FMantleBuildResult Result;
	FMantleEnvironment::Apply(World, Outdoor.Place, Result);
	UMantleEnvironmentSubsystem* Subsystem = World->GetSubsystem<UMantleEnvironmentSubsystem>();
	if (!TestNotNull(TEXT("the environment subsystem"), Subsystem))
	{
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		return false;
	}
	auto LocalExposureOverridden = [World]()
	{
		for (TActorIterator<APostProcessVolume> It(World); It; ++It)
		{
			const FPostProcessSettings& Settings = It->Settings;
			if (It->bEnabled && Settings.bOverride_LocalExposureHighlightContrastScale && Settings.bOverride_LocalExposureShadowContrastScale
				&& Settings.LocalExposureHighlightContrastScale == 1.0f && Settings.LocalExposureShadowContrastScale == 1.0f)
			{
				return true;
			}
		}
		return false;
	};

	Subsystem->Tick(0.016f);
	TestFalse(TEXT("full Lumen leaves local exposure alone"), LocalExposureOverridden());

	// Nothing shades the sky light any more; the sky light update from outside the tick sees it first.
	Variables.Set(TEXT("r.DistanceFieldAO"), 0);
	Variables.Set(TEXT("r.DynamicGlobalIlluminationMethod"), 0);
	Subsystem->UpdateWeatherSky();
	Subsystem->Tick(0.016f);
	TestTrue(TEXT("the tick still switches local exposure off outdoors"), LocalExposureOverridden());

	// And back the other way, with the post-process update from outside the tick first.
	Variables.Set(TEXT("r.DynamicGlobalIlluminationMethod"), 1);
	Variables.Set(TEXT("r.DistanceFieldAO"), 1);
	Subsystem->UpdatePostProcess();
	Subsystem->Tick(0.016f);
	TestFalse(TEXT("and switches it back on"), LocalExposureOverridden());

	World->DestroyWorld(/*bInformEngineOfWorld*/ false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentInteriorExposureTest,
	"Mantle.Runtime.Environment.InteriorExposureFloor",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentInteriorExposureTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentLookTestPrivate;

	// A windowless room gets the same auto exposure floor at any hour: there is no sun in it.
	const FMantleParseResult Indoor = FMantlePlaceParser::ParseFromString(PlaceJson(TEXT("\"outdoors\":false")));
	if (!TestTrue(TEXT("an interior parses"), Indoor.bSuccess))
	{
		AddError(Indoor.ErrorSummary());
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MantleInteriorExposureTestWorld"));
	if (!TestNotNull(TEXT("a world"), World))
	{
		return false;
	}
	FMantleBuildResult Result;
	FMantleEnvironment::Apply(World, Indoor.Place, Result);
	if (UMantleEnvironmentSubsystem* Subsystem = World->GetSubsystem<UMantleEnvironmentSubsystem>())
	{
		Subsystem->UpdatePostProcess();
	}
	int32 Volumes = 0;
	for (TActorIterator<APostProcessVolume> It(World); It; ++It)
	{
		if (It->Settings.bOverride_AutoExposureMinBrightness)
		{
			++Volumes;
			TestEqual(TEXT("the night floor, whatever the hour"), It->Settings.AutoExposureMinBrightness, MantleEnvironmentDefaults::NightExposureFloor);
		}
	}
	TestTrue(TEXT("a volume carries the exposure"), Volumes > 0);
	World->DestroyWorld(/*bInformEngineOfWorld*/ false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
