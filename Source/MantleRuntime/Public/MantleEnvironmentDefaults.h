// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * The platform's one default environment: every place gets the same day length,
 * start hour, sun path and weather table. These are constants, not settings, and nothing here is
 * part of the place schema. Server scripts change the running environment through script API
 * 1.11 (FMantleEnvironmentOverride), within the ranges at the end of this file; a place's
 * settings.environment starts it elsewhere, within the same ranges, through the same override.
 */
namespace MantleEnvironmentDefaults
{
	// ---- Clock ----------------------------------------------------------------------

	/** One full day, sunrise to sunrise, in real seconds: 30 minutes, about 15 of them daylight. */
	constexpr double DayLengthSeconds = 1800.0;

	/** The hour every server starts at, at server time zero. */
	constexpr double StartHour = 9.0;

	/** The sun crosses the horizon at these hours; the moon crosses it twelve hours apart. */
	constexpr double SunriseHour = 6.0;

	/** The sun's elevation at noon, and the moon's at midnight. */
	constexpr double PeakElevationDegrees = 60.0;

	// ---- Sun and moon light ---------------------------------------------------------

	/**
	 * The light is re-aimed only once the clock has moved it this far. Lumen and virtual shadow
	 * maps run at engine defaults, so every re-aim invalidates shadow pages and lighting; at
	 * 0.2 degrees a second this is one step about every 1.25 s.
	 */
	constexpr double SunStepDegrees = 0.25;

	/**
	 * Near the horizon the light fades to zero over this many degrees of elevation, flips to the
	 * other body, and fades back in, so the switch between sun and moon happens at zero intensity
	 * and never pops.
	 */
	constexpr double HorizonFadeDegrees = 6.0;

	/**
	 * Moonlight, as a fraction of the place sun's intensity in Mantle units (so about 0.84 lux under the default sun, before
	 * cloud). Real moonlight is about 0.1 to 0.3 lux; this is brighter so a night is dark but readable, as judged in play.
	 */
	constexpr float MoonIntensityScale = 0.24f;

	/**
	 * Moonlight comes from at least this high, on the moon's own bearing. Mantle's moon rises as the sun sets, so for the
	 * first hours of a night its light would skim the ground and light almost nothing (sin 6 degrees is a tenth); the moon
	 * drawn in the sky keeps its real place.
	 */
	constexpr double MinMoonLightElevationDegrees = 30.0;

	/** The sky light at full night, as a multiple of its day value (it fades in as the sun goes 6 to 12 degrees down). */
	constexpr float NightSkyLightBoost = 4.0f;

	/** The night's share of NightSkyLightBoost and NightBounceFloor fades in between these sun depressions (degrees). */
	constexpr double NightLightStartDegrees = 6.0;
	constexpr double NightLightFullDegrees = 12.0;

	/**
	 * The least the sky light's lower half is at full night, before the sky light's own intensity (about 10 then: the fill
	 * times NightSkyLightBoost). It lights what faces away from the moon, in clear and cloudy weather alike: the night's own
	 * sky is too dark to.
	 */
	inline const FLinearColor NightBounceFloor(0.0018f, 0.0021f, 0.0030f, 1.0f);

	/** Moonlight's cool color, in linear space. */
	inline const FLinearColor MoonColor(0.55f, 0.66f, 1.0f);

	/**
	 * Intensity changes below this fraction of the light's day intensity are not applied, so a
	 * fade that is not moving does not dirty the light's render state every frame.
	 */
	constexpr float IntensityEpsilonScale = 0.002f;

	// ---- Night sky: star dome and moon -------------------------------------

	/**
	 * The stars start to fade in as the sun reaches the horizon and are fully out once it is this
	 * many degrees below it (and the reverse at dawn): about a minute of a 30-minute day.
	 */
	constexpr double StarFadeFullBelowDegrees = 10.0;

	/**
	 * The star dome's radius in cm: 20 km, past the default volumetric cloud layer's top (5 km
	 * up, 10 km thick), so the clouds always pass in front of the stars.
	 */
	constexpr double StarDomeRadius = 2000000.0;

	/** How far from the world's center the moon sits, in cm: inside the dome, above the clouds. */
	constexpr double MoonDistance = 1800000.0;

	/** The moon's apparent diameter. The real moon's half a degree reads as a speck in a game. */
	constexpr double MoonAngularDiameterDegrees = 2.0;

	/**
	 * The dome is turned, and the moon moved, only once the clock has carried them this far:
	 * well under a pixel at 1080p, so the stars never visibly jump, and at 0.2 degrees a second
	 * one transform update every 50 ms rather than every frame. Neither casts shadows, so a move
	 * invalidates no shadow pages or lighting.
	 */
	constexpr double NightSkyStepDegrees = 0.01;

	/** A star or moon fade change below this is not applied (the ends of a fade always are). */
	constexpr double NightSkyFadeEpsilon = 0.002;

	/**
	 * One cycle of the moon's phases, in game days (4 real hours), so players see the phase
	 * change from night to night. The moon always sits opposite the sun, so its phase cannot
	 * come from where the sun really is (that would be a full moon forever): see
	 * FMantleSkyClock::MoonPhaseLightDirection.
	 */
	constexpr double MoonCycleDays = 8.0;

	/**
	 * Where in the cycle (0 full, 0.5 new) the moon is at server time zero. A server's first
	 * midnight (day 1 at a 9:00 start) then shows a moon about three-quarters lit.
	 */
	constexpr double MoonLunationAtStart = 0.05;

	// ---- Weather --------------------------------------------------------------------
	// Weather time is environment time: server seconds times the clock's time scale.

	/** Each weather slot lasts a whole number of seconds in this range, both ends included. */
	constexpr int64 WeatherSlotMinSeconds = 12 * 60;
	constexpr int64 WeatherSlotMaxSeconds = 20 * 60;

	/** A new slot blends in from the previous slot's state over this many seconds. */
	constexpr double WeatherBlendSeconds = 90.0;

	/**
	 * Lightning candidates in a storm are this many milliseconds apart, both ends included: the
	 * game client's storm (Ultra Dynamic Weather's, client content) flashes every 60/14 s, half
	 * that to one and a half times it, so a mean of 4.29 s and 14 strikes a minute at full storm.
	 */
	constexpr int64 LightningIntervalMinMs = 2143;
	constexpr int64 LightningIntervalMaxMs = 6429;

	/** The strike rate at full storm; candidates are thinned by the blended rate over this. */
	constexpr double MaxLightningPerMinute = 14.0;

	/** A flash's length in real seconds (not scaled by the test time scale): bright, then gone. */
	constexpr double LightningFlashSeconds = 0.35;

	/** A full-brightness flash adds this multiple of the sun's day intensity to the light. */
	constexpr float LightningFlashIntensityScale = 1.5f;

	/**
	 * After a hitch or a jump in the clock, strikes further back than this many environment
	 * seconds are skipped instead of all firing at once.
	 */
	constexpr double LightningCatchUpSeconds = 10.0;

	// ---- Weather on the sky, see FMantleWeatherLook -----------------------
	// Tuned by eye. The cloud values are the default cloud material's
	// own parameters (m_SimpleVolumetricCloud, read from the asset).

	/**
	 * Cloud_GlobalCoverage at no cloud cover and at full cover, linear between. The material's
	 * own -0.2 falls at a cover of 0.45, partly cloudy: the sky every place had before weather.
	 */
	constexpr double CloudCoverageAtNoCover = -0.75;
	constexpr double CloudCoverageAtFullCover = 0.5;

	/** Above this cover the clouds thicken and the light dims, reaching the full-cover values at 1. */
	constexpr double HeavyCloudCoverStart = 0.5;

	/** Cloud_GlobalDensity: the material's own value up to heavy cover, then up to this at full cover. */
	constexpr double CloudDensityBelowHeavyCover = 0.008;
	constexpr double CloudDensityAtFullCover = 0.02;

	/**
	 * The sun (by night the moon) by cloud cover, as a fraction of its own intensity, linear between the
	 * points. Mantle never turns on the light's cloud shadows (bCastCloudShadows), so the clouds do not
	 * darken the ground on their own: the light itself dims under an overcast sky. The curve is Ultra
	 * Dynamic Sky's, read off it live (its sun at its cover 3.8 to 7 of 10): untouched while the sky is
	 * broken, then down to 0.35 by overcast, faster and faster as the gaps close.
	 */
	inline constexpr double SunDimCover[] = { 0.38, 0.45, 0.5, 0.55, 0.6, 0.65, 0.7 };
	inline constexpr double SunDimScale[] = { 1.0, 0.982, 0.9278, 0.8376, 0.7112, 0.5486, 0.35 };

	/**
	 * The sky light at full cover, as a fraction of its own intensity, from HeavyCloudCoverStart. Ultra Dynamic Sky keeps its
	 * sky light whole in every weather and brightens its sky instead, which lights the
	 * overcast clouds pale gray; dimming it here left them dark blue.
	 */
	constexpr double SkyLightIntensityAtFullCover = 1.0;

	/**
	 * The sky light by the sun's height (degrees), as a multiple of its own intensity, linear between the points and held
	 * at the first and last. Day is untouched (1 from 12 degrees up). Dusk through night is lit by the sky light alone on
	 * the side away from the sun or the moon, and the night sky is very dim, so shaded sides measured 2 to 5 of 255.
	 * Raising the sky light there fills them; the exposure brightening cannot, since it lifts the lit side equally.
	 * Ultra Dynamic Sky ships its own multiplier at 1, so there is no stock value to copy: 4 is the tested one, and the
	 * ramp starts where the light begins to fade.
	 */
	inline constexpr double SkyLightFillElevation[] = { 2.0, 6.0, 12.0 };

	/**
	 * The sky light's table is picked by what this machine's renderer does with the sky light (FMantleWeatherLook::SkyLightFill),
	 * not by the graphics preset's name. Each table's three values sit at SkyLightFillElevation. Every number in the
	 * Lumen, LumenLight, DistanceField and Unshaded rows is provisional (the owner judges them in play); LumenRT's is the one every place
	 * had before the states. Changing one is a one-line change here.
	 *   LumenRT      Lumen's bounce light is on and ray tracing is on (r.RayTracing.Enable and r.Lumen.HardwareRayTracing):
	 *                Epic, or High with ray tracing switched on in Settings. The table above, x4 at dusk through night, the
	 *                one every place had before the states (tested on Epic; High with ray tracing on landed on it, 2026-11-13:
	 *                ground within 2.9 of Epic's at every hour). It also applies to the lighter gather with ray tracing on.
	 *   Lumen        Lumen's bounce light is on with the screen probe gather (r.Lumen.FinalGatherMethod 1) and no ray tracing:
	 *                High as the game sets it. Without ray tracing Lumen cannot see what blocks the sky around a character, so
	 *                the sky leaks and it needs less fill: 2.5 at 2 degrees, 1.75 halfway (between that and 1.0 at 6 degrees),
	 *                1.0 from 12 degrees. Joshua's pick (2026-11-13) from measured numbers (High held at x3: ground within
	 *                4.4 of Epic's, the character's shaded side about twice Epic's at dusk; at x2: the ground 6.9 under at twilight):
	 *                x2.5 keeps the ground within 4.5 at every hour (worked out 0.0, -3.5, -2.0) and pulls the character back.
	 *   LumenLight   Lumen's bounce light is on with the lighter irradiance field gather (FinalGatherMethod 0: the row at
	 *                Medium, which is Balanced). Measured on the village at x4: it lands on the no-Lumen line, not Epic's
	 *                (dusk 52.4 against Epic's 38.5), so it starts at the distance field table's values. Its own row so it can
	 *                be tuned by one line.
	 *   DistanceField  No Lumen, but distance-field sky shadowing is on (Medium): walls, roofs and tree crowns block the sky's
	 *                  light, so it needs less fill. 2.0 at 2 degrees, 1.5 halfway, 1.0 by day: the Medium fill run's pick (x2
	 *                  put Medium's dusk and twilight ground within 4.5 of Epic's; x3 left it 4 to 10 over).
	 *   Unshaded     Nothing shades the sky light (Low): it lights every surface alike, so by day it is turned down to
	 *                  bring the shade back (0.5), x1 at 6 degrees and a little over (1.5) from dusk on.
	 */
	inline constexpr double SkyLightFillScaleLumenRayTraced[] = { 4.0, 2.0, 1.0 };
	inline constexpr double SkyLightFillScaleLumen[] = { 2.5, 1.75, 1.0 };
	inline constexpr double SkyLightFillScaleLumenLight[] = { 2.0, 1.5, 1.0 };
	inline constexpr double SkyLightFillScaleDistanceField[] = { 2.0, 1.5, 1.0 };
	inline constexpr double SkyLightFillScaleUnshaded[] = { 1.5, 1.0, 0.5 };

	/**
	 * The same table for the flat sky (FMantleEnvironment::DrawsFlatSky), read through
	 * FMantleWeatherLook::SkyLightFillFor. Nothing shades the sky light there either, but nothing lifts the shade for them as the
	 * PC's bounce light and local exposure do, so by day it is raised, not halved. The night is Unshaded's. The day's value, the ground
	 * glow below and the camera's day value (FlatExposureStops) were worked out together from one picture of it and one of the full sky's, of the
	 * same spot with the sun 48.6 degrees up.
	 */
	inline constexpr double SkyLightFillScaleFlat[] = { 1.5, 1.35, 1.25 };

	/**
	 * The share of the sun's light an average sunlit ground gives back, which lights the flat sky's shade from below. Where the ground itself was read
	 * (FMantleGroundSense) it is the least, and the other the most, so that shade is never darker than with an average ground and a white world does not glow.
	 */
	constexpr double FlatGroundReflectance = 0.2;
	constexpr double FlatGroundReflectanceMost = 0.5;

	/** A single color of that light is at most this many times its brightness: red sand and green grass tint the shade, and never fill it. */
	constexpr float FlatGroundMostTint = 2.0f;

	/**
	 * What the ground gives back in each color. Ground (its average color, linear) is null where it was not read: an average ground, the same in every
	 * color. Else as bright as the ground within the two limits, in the color of the ground lit by the sun's own (SunColor, linear).
	 */
	inline FLinearColor FlatGroundReflectanceFor(const FLinearColor* Ground, const FLinearColor& SunColor)
	{
		constexpr float Least = static_cast<float>(FlatGroundReflectance);
		const FLinearColor Even(Least, Least, Least);
		if (!Ground)
		{
			return Even;
		}
		const float Brightness = FMath::Clamp(Ground->GetLuminance(), Least, static_cast<float>(FlatGroundReflectanceMost));
		FLinearColor Color(Ground->R * SunColor.R, Ground->G * SunColor.G, Ground->B * SunColor.B);
		const float Luminance = Color.GetLuminance();
		const FLinearColor Grey(Brightness, Brightness, Brightness);
		if (!(Luminance > 1.0e-4f))
		{
			return Grey;
		}
		Color *= Brightness / Luminance;
		// Toward grey of the same brightness, until its strongest color is within the limit.
		const float Strongest = FMath::Max3(Color.R, Color.G, Color.B);
		const float Most = FlatGroundMostTint * Brightness;
		const FLinearColor Held = Strongest > Most ? FMath::Lerp(Grey, Color, (Most - Brightness) / (Strongest - Brightness)) : Color;
		return FLinearColor(Held.R, Held.G, Held.B);
	}

	/**
	 * The flat sky: what the sunlit ground adds to the sky light's lower half (nits, each color), for the light the PC bounces off
	 * the ground: the sun's (SunLux) on level ground, of which it gives back Reflectance (FlatGroundReflectanceFor), evenly. None once the sun has set, and none under a roof
	 * (RoofShare 1), whose ground is not sunlit. Always none on the PC.
	 */
	inline FLinearColor FlatGroundGlowFor(bool bFlatSky, const FLinearColor& Reflectance, float SunLux, double SunElevationDegrees, float RoofShare)
	{
		if (!bFlatSky || SunElevationDegrees <= 0.0)
		{
			return FLinearColor::Black;
		}
		const float Light = static_cast<float>(FMath::Max(SunLux, 0.0f) * FMath::Sin(FMath::DegreesToRadians(SunElevationDegrees)) / UE_DOUBLE_PI)
			* (1.0f - FMath::Clamp(RoofShare, 0.0f, 1.0f));
		return FLinearColor(Reflectance.R * Light, Reflectance.G * Light, Reflectance.B * Light);
	}

	/**
	 * The flat sky's sun: how much further each of its shadow layers reaches than the one before (the engine's 3 elsewhere). The
	 * sun's shadows reach 400 m; in the two layers it starts with, the near one covers 36 m instead of 100, so its
	 * dots are about a third as wide. That and the project's shadow offsets for it, which are counted in dots, keep
	 * the sun out of a closed room with 20 cm walls: at 50 m a thin bright line was left where they join.
	 */
	constexpr float FlatSunShadowLayerRatio = 10.0f;

	/** The default sun's intensity when a place has none of its own, in Mantle units (x LightUnitScale = 114,688 lux). */
	constexpr float DefaultSunIntensity = 3.5f;

	// ---- Real-world light -----------------------------------------------------------------------------------------
	// Light is in real-world units and the camera is Unreal's own auto exposure, as Ultra Dynamic Sky's physical mode does
	// it (read from the pack itself: its Blueprint run in the editor with its sun at its default 5 and at 100,000 lux). In
	// that mode the pack multiplies only the sun and the daytime sky glows by the sun's ratio; the moon, stars, night glow
	// and the height fog's colors stay as they were. Mantle does the same with LightUnitScale as the ratio.
	//
	// What is authored in Mantle units (x LightUnitScale): directional lights (a place's sun and any other, a script's),
	// which are suns, except in an interior (settings.environment.outdoors false), which has no sun: there a directional
	// light is the creator's lamp, in lux as the level had it (DirectionalLightLux). Local lights (point, spot, rect), emissive materials and effects are authored in real units already:
	// Mantle's night camera (the old fixed exposure plus its 1.5-stop night lift) is the auto exposure's night camera to
	// within a tenth of a stop, and they were tuned at night, where they matter; by day they are as weak against the sun
	// as real lamps are.

	/** A directional light's Mantle units to lux: the old default sun 3.5 x 2^15 = 114,688 lux, a clear noon sun. */
	constexpr float LightUnitScale = 32768.0f;

	/** A directional light's authored intensity in lux: a sun's Mantle units x LightUnitScale, or an interior lamp's lux as it is. */
	inline double DirectionalLightLux(const double Authored, const bool bInterior)
	{
		return bInterior ? Authored : Authored * LightUnitScale;
	}

	/** DirectionalLightLux backwards: what a place or a script authors for a directional light lit at Lux. */
	inline double DirectionalLightAuthored(const double Lux, const bool bInterior)
	{
		return bInterior ? Lux : Lux / LightUnitScale;
	}

	/**
	 * How much of the ratio (as a power: ratio ^ share) the pack keeps as the sun sets, by the sun's elevation (the pack's
	 * clock turns the sun 15 degrees an hour, as Mantle's dome tables already use). Sky: the sky sphere's Ambient, Sun
	 * Disk and Wisps colors, its Contrast Midpoint, the clouds' Top/Bottom Emissive and the Ambient Fog Color (all
	 * measured on the cloud glow). Sun: the sun light itself below the horizon, which still lights the atmosphere (the
	 * pack's "Fade Down High Sun Light Intensity Below Horizon"); Mantle's twilight light takes it.
	 */
	inline constexpr double PhysicalElevation[] = { -10.0, -7.92, -5.83, -3.75, -1.67, 0.5 };
	inline constexpr double PhysicalSkyShare[] = { 0.0, 0.002, 0.119, 0.46, 0.791, 0.984 };
	inline constexpr double PhysicalSunShare[] = { 0.002, 0.169, 0.472, 0.701, 0.881, 1.0 };

	inline double PhysicalShare(const double (&Shares)[6], double ElevationDegrees)
	{
		if (ElevationDegrees <= PhysicalElevation[0]) { return Shares[0]; }
		if (ElevationDegrees >= PhysicalElevation[5])
		{
			return ElevationDegrees >= 2.0 ? 1.0 : Shares[5] + (1.0 - Shares[5]) * (ElevationDegrees - PhysicalElevation[5]) / (2.0 - PhysicalElevation[5]);
		}
		for (int32 Index = 1; Index < 6; ++Index)
		{
			if (ElevationDegrees <= PhysicalElevation[Index])
			{
				const double A = PhysicalElevation[Index - 1];
				return Shares[Index - 1] + (Shares[Index] - Shares[Index - 1]) * (ElevationDegrees - A) / (PhysicalElevation[Index] - A);
			}
		}
		return 1.0;
	}

	/** The multiplier on the daytime sky glows at this sun elevation: the ratio by day, 1 (unscaled) by night. */
	inline float PhysicalSkyScale(double SunElevationDegrees)
	{
		return static_cast<float>(FMath::Pow(static_cast<double>(LightUnitScale), PhysicalShare(PhysicalSkyShare, SunElevationDegrees)));
	}

	/** The multiplier on the sun's light at this elevation (the twilight light below the horizon). */
	inline float PhysicalSunScale(double SunElevationDegrees)
	{
		return static_cast<float>(FMath::Pow(static_cast<double>(LightUnitScale), PhysicalShare(PhysicalSunShare, SunElevationDegrees)));
	}

	/**
	 * The pack's exposure in physical mode: histogram, compensation 0, -10..20 EV100, and its "Exposure Compensation Curve
	 * For Physical Light Intensity" by the scene's EV100 (41 points read off the asset; -1.73 in the dark, +1 in daylight).
	 * Mantle raises the low end at night (NightExposureFloor) and adapts twice as fast.
	 */
	constexpr float DayExposureFloor = -10.0f;
	constexpr float MaxExposure = 20.0f;

	/**
	 * At night the camera opens up no further than this (EV100), not the pack's -10: Lumen's cached lighting holds about 20
	 * stops round r.EyeAdaptation.CachedLightingPreExposure (9: the engine's exposure -3 to 17), and a night or a dark room
	 * at this floor reads about -1.4 there. Below that dim cached light runs out of half-float precision. A night is
	 * brightened by light (the moon and the night sky light), not by the camera.
	 */
	constexpr float NightExposureFloor = -2.5f;

	/** The floor moves from the night's to the day's as the sun rises between these elevations (degrees). */
	constexpr double ExposureFloorNightBelowDegrees = -6.0;
	constexpr double ExposureFloorDayAboveDegrees = 10.0;

	/**
	 * A clock that moves more than this (hours) in one tick jumped (a script's ClockTime, a place loading, a late replicated
	 * clock): no time scale moves it that far in a frame. Lumen relights its whole scene for ClockJumpRelightSeconds after, or
	 * its distant surfaces keep the old hour's light for seconds (noon's sun blazing at night under the night camera).
	 */
	constexpr double ClockJumpHours = 0.25;
	constexpr double ClockJumpRelightSeconds = 1.0;

	/** How fast the camera adapts, in stops a second: twice the engine's and the pack's 3 (Up: into the light) and 1 (Down: into the dark). */
	constexpr float ExposureSpeedUp = 6.0f;
	constexpr float ExposureSpeedDown = 2.0f;

	/** The exposure floor (EV100) at a sun elevation: the night's in the dark, none (the pack's) by day. */
	inline float ExposureFloorFor(double SunElevationDegrees)
	{
		const double Day = FMath::SmoothStep(ExposureFloorNightBelowDegrees, ExposureFloorDayAboveDegrees, SunElevationDegrees);
		return FMath::Lerp(NightExposureFloor, DayExposureFloor, static_cast<float>(Day));
	}

	/**
	 * The fixed camera (FMantleEnvironment::HasFixedCamera): how much it brightens the
	 * picture, in stops (the picture is the scene's light x 2^stops), by the sun's elevation. It stands in for the auto
	 * exposure above:
	 *   night   what the auto exposure gives held at NightExposureFloor, with its curve's -1.68 in the dark.
	 *   6 up    2^1 / LightUnitScale: the fixed camera Mantle had before real-world light, on light LightUnitScale times stronger.
	 *   day     0.7 stops less, which brings its sky and sunlit ground to the PC's (SkyLightFillScaleFlat).
	 *   between that fixed camera's twilight lift (2.5 stops at the horizon, 3 at 4 degrees down) over PhysicalSkyScale there.
	 */
	inline constexpr double FlatExposureElevation[] = { -6.0, -4.0, -1.67, 0.0, 3.0, 6.0, 12.0 };
	inline constexpr double FlatExposureStops[] = { 0.56, -2.3, -8.1, -10.6, -13.0, -14.0, -14.7 };

	/**
	 * The fixed camera is a tint on the whole picture (UMantleEnvironmentSubsystem::ApplyFlatExposureSettings). Unreal stores the
	 * picture scaled by that tint, but by no less than this, whatever the tint (FViewInfo::UpdatePreExposure).
	 */
	constexpr float MinStoredTint = 1.0e-4f;

	/**
	 * The smallest tint, and picture scale, the fixed camera asks for: just over 2^-14 (6.104e-5), the smallest full value of a 16-bit
	 * float. A device's shaders work in those, and some chips take anything smaller as 0, which draws the picture black (measured: fine at
	 * 2^-13.95, all black at 2^-14.05). What a brighter scene needs beyond it is a gain in the color grading, which is worked out in
	 * full floats.
	 */
	constexpr float MinDeviceTint = 6.4e-5f;

	/** The volume is rewritten when the flat sky's camera has moved this far (stops): too little to see, as nothing eases it. */
	constexpr float FlatExposureStep = 0.02f;

	/** The flat sky's stops at a sun elevation, linear between the points and held past either end. */
	inline float FlatExposureStopsFor(double SunElevationDegrees)
	{
		constexpr int32 Count = UE_ARRAY_COUNT(FlatExposureElevation);
		static_assert(Count == UE_ARRAY_COUNT(FlatExposureStops), "one value a point");
		if (SunElevationDegrees <= FlatExposureElevation[0]) { return static_cast<float>(FlatExposureStops[0]); }
		for (int32 Index = 1; Index < Count; ++Index)
		{
			if (SunElevationDegrees <= FlatExposureElevation[Index])
			{
				const double A = FlatExposureElevation[Index - 1];
				return static_cast<float>(FlatExposureStops[Index - 1] + (FlatExposureStops[Index] - FlatExposureStops[Index - 1])
					* (SunElevationDegrees - A) / (FlatExposureElevation[Index] - A));
			}
		}
		return static_cast<float>(FlatExposureStops[Count - 1]);
	}

	/**
	 * How many stops the flat sky's camera opens under a roof: RoofShare (0 in the open, 1 in a closed room) of the way to the
	 * night's. The sky light, which nothing shades on those renderers, comes down by the same stops, so the daylight in a room
	 * looks as it did and its lamps come up. Nothing by night, when the camera is open already.
	 */
	inline float FlatRoofStopsFor(double SunElevationDegrees, float RoofShare)
	{
		return FMath::Max(static_cast<float>(FlatExposureStops[0]) - FlatExposureStopsFor(SunElevationDegrees), 0.0f)
			* FMath::Clamp(RoofShare, 0.0f, 1.0f);
	}

	/**
	 * Where the flat sky's camera meters the picture: how many stops the sky light comes down in a closed room by
	 * day. The camera adapts to what is left, so this only sets how far a room is below the sunlit outdoors, as walls and a roof do on the
	 * PC. There a wall lit through one open door comes to about 60 nits, which would be 3.5 stops; that left the ground outside a doorway
	 * white. Fewer stops show it better, but a lamp stands out less.
	 */
	constexpr float MeteredRoofStops = 2.5f;

	/**
	 * How many stops the sky light comes down under a roof on the flat sky: with the fixed camera, as far as that camera opens; with a
	 * metering one, MeteredRoofStops, fading out at dusk as the fixed camera's do.
	 */
	inline float FlatSkyLightStopsFor(bool bFixedCamera, double SunElevationDegrees, float RoofShare)
	{
		return bFixedCamera ? FlatRoofStopsFor(SunElevationDegrees, RoofShare)
			: FMath::Min(FlatRoofStopsFor(SunElevationDegrees, 1.0f), MeteredRoofStops) * FMath::Clamp(RoofShare, 0.0f, 1.0f);
	}

	/**
	 * How far the flat sky's sky light goes from blue to neutral in a closed room, as a power of its lower half's color (SetGroundBounce).
	 * The sky light passes through roofs there, so a room is lit by the blue sky alone; on the PC most of a room's daylight is the sun
	 * bounced off the ground outside. Worked out from one picture of tan walls there: light with 2.2 times more blue than red comes to 1.2.
	 */
	constexpr float RoofSkyNeutral = 0.6f;

	/** What the sky light on a wall is of its lower half's color, as a power: the upper half and the film curve make it less blue. The same picture. */
	constexpr float RoofSkyWallColor = 0.84f;

	/**
	 * The color the flat sky's sky light is multiplied by under a roof by day, no brighter or darker over all (a channel can be over 1):
	 * white in the open, and white again by night, fading as MeteredRoofStops does. GroundBounce is the color SetGroundBounce was given, so
	 * a grey or a sunset sky, which has little blue to take out, is changed little.
	 */
	inline FLinearColor RoofSkyTintFor(const FLinearColor& GroundBounce, double SunElevationDegrees, float RoofShare)
	{
		const float Share = FlatSkyLightStopsFor(false, SunElevationDegrees, RoofShare) / MeteredRoofStops;
		const float Smallest = FMath::Min3(GroundBounce.R, GroundBounce.G, GroundBounce.B);
		if (Share <= 0.0f || Smallest <= 0.0f)
		{
			return FLinearColor::White;
		}
		auto Power = [&GroundBounce, Smallest](float Exponent)
		{
			return FLinearColor(FMath::Pow(GroundBounce.R / Smallest, Exponent), FMath::Pow(GroundBounce.G / Smallest, Exponent),
				FMath::Pow(GroundBounce.B / Smallest, Exponent), 1.0f);
		};
		const FLinearColor Light = Power(RoofSkyWallColor);
		FLinearColor Tint = Power(-RoofSkyNeutral * Share);
		Tint *= Light.GetLuminance() / (Light * Tint).GetLuminance();
		Tint.A = 1.0f;
		return Tint;
	}

	/**
	 * Seen from a room by day on the flat sky, the sunlit ground is about 5.3 stops over middle grey, near white. While daylight is in view
	 * (UMantleEnvironmentSubsystem::SetDaylightInView), what is over middle grey keeps only this much of its contrast, so the ground shows
	 * as about 212 of 255 with its detail; the room, most of it below middle grey, stays as it is. Worked out with Unreal's own color
	 * grading and film curve, and the same on every device. More saturation there would turn strong red orange.
	 */
	constexpr float RoofHighlightContrast = 0.4f;

	/** From untouched to that contrast between these brightnesses (stops over middle grey; it turns about middle grey itself). */
	constexpr float RoofHighlightFrom = -2.0f;
	constexpr float RoofHighlightTo = 1.0f;

	/**
	 * The contrast of what is over middle grey now: 1 (untouched) in the open, in a room with no daylight in view (DaylightInView, 0 to
	 * 1), and once the sun is down.
	 */
	inline float RoofHighlightContrastFor(double SunElevationDegrees, float RoofShare, float DaylightInView)
	{
		const float Day = static_cast<float>(FMath::SmoothStep(-4.0, 4.0, SunElevationDegrees));
		return FMath::Lerp(1.0f, RoofHighlightContrast, Day * FMath::Clamp(DaylightInView, 0.0f, 1.0f) * FMath::Clamp(RoofShare, 0.0f, 1.0f));
	}

	/**
	 * The fixed camera in full: an interior place has the night's, whatever the hour or the roof; outdoors the sun's and the roof's.
	 * bMeters: a camera that only starts here and then meters (FMantleEnvironment::MetersFinishedPicture) opens no further under a
	 * roof than the sky light comes down there.
	 */
	inline float FlatCameraStopsFor(bool bInterior, double SunElevationDegrees, float RoofShare, bool bMeters = false)
	{
		return bInterior ? static_cast<float>(FlatExposureStops[0])
			: FlatExposureStopsFor(SunElevationDegrees) + FlatSkyLightStopsFor(!bMeters, SunElevationDegrees, RoofShare);
	}

	inline constexpr float PhysicalCurveEV[] = { -9.163f, -8.594f, -8.025f, -7.456f, -6.887f, -6.317f, -5.748f, -5.179f, -4.61f, -4.041f, -3.472f, -2.903f, -2.334f, -1.765f, -1.196f, -0.627f, -0.058f, 0.511f, 1.08f, 1.65f, 2.219f, 2.788f, 3.357f, 3.926f, 4.495f, 5.064f, 5.633f, 6.202f, 6.771f, 7.34f, 7.909f, 8.478f, 9.047f, 9.617f, 10.186f, 10.755f, 11.324f, 11.893f, 12.462f, 13.031f, 13.6f };
	inline constexpr float PhysicalCurveBias[] = { -1.7288f, -1.7285f, -1.7275f, -1.7255f, -1.7226f, -1.7185f, -1.713f, -1.706f, -1.6974f, -1.687f, -1.6746f, -1.6601f, -1.6433f, -1.6241f, -1.6023f, -1.5777f, -1.5502f, -1.5197f, -1.4859f, -1.4488f, -1.4081f, -1.3638f, -1.3156f, -1.2634f, -1.207f, -1.1463f, -1.0811f, -1.0114f, -0.9368f, -0.8572f, -0.7726f, -0.6827f, -0.5874f, -0.4866f, -0.38f, -0.2675f, -0.1489f, -0.0242f, 0.1507f, 0.4806f, 1.0f };

	/**
	 * Ground bounce: the sky light's lower half is this times the sky sphere's Ambient Color (Ultra Dynamic Sky's own
	 * numbers), so what looks down at the ground gets a little of the sky's color back. Without it the lower half of the
	 * sky light is black.
	 */
	constexpr double GroundBounceRed = 0.26;
	constexpr double GroundBounceGreen = 0.23;
	constexpr double GroundBounceBlue = 0.20;

	/** The stars and the moon show fully at this cover (Clear's) and below, and are gone at full cover. */
	constexpr double StarsFullyShownBelowCover = 0.15;

	/**
	 * The default fog for a place with none of its own (FMantleEnvironment::DefaultFogSettings): Ultra Dynamic Sky's base
	 * fog, read off it live in clear weather. The engine's own (0.02, falling off at 0.2, from the camera) hugs the ground
	 * and grays out everything near; this is thinner and reaches higher, and starts 73 m out.
	 */
	constexpr double DefaultFogDensity = 0.00551;
	constexpr double DefaultFogHeightFalloff = 0.06;
	constexpr double DefaultFogStartDistance = 7348.0;

	/**
	 * FMantleWeatherValues::FogDensityScale is clamped to this, whatever the table says. The package's dust storms are
	 * about 92 times its base fog (Dust 10: 0.0055 + 0.5).
	 */
	constexpr double MaxFogDensityScale = 100.0;

	/**
	 * A cloud, fog or sky-light change smaller than this fraction of the value's own scale is not
	 * written, so a 90 s blend is a few hundred steps of half a percent, too small to see, rather
	 * than a write every frame. Once the weather has settled, the last difference is always
	 * written, so the values land exactly.
	 */
	constexpr double WeatherLookEpsilon = 0.005;

	// ---- Script overrides (script API 1.11), see FMantleEnvironmentOverride ----------
	// The documented ranges: every script write is clamped to these, and so is every override a
	// client receives.

	/** Environment.TimeScale: 0 freezes the clock; 60 runs a 30-minute day in 30 seconds. */
	constexpr double MaxScriptTimeScale = 60.0;

	/** Environment:SetWeather / ResumeNaturalWeather: the blend when a script names none, and the longest. */
	constexpr double DefaultScriptWeatherBlendSeconds = WeatherBlendSeconds;
	constexpr double MaxScriptWeatherBlendSeconds = 600.0;

	/** Environment.FogDensity multiplies the weather's fog: 0 clears it, 4 is four times as thick. */
	constexpr double MaxScriptFogDensity = 4.0;

	/** Environment.SunIntensityScale multiplies the sun and the moon. */
	constexpr double MaxScriptSunIntensityScale = 4.0;

	/** The post-process subset: exposure in stops, saturation and contrast around 1 (unchanged). */
	constexpr double MaxScriptExposureBias = 4.0;
	constexpr double MaxScriptSaturation = 2.0;
	constexpr double MaxScriptContrast = 2.0;

	/** Environment.Bloom (script API 1.27): the bloom's intensity, 0 (none) to this. */
	constexpr double MaxScriptBloom = 4.0;

	/** settings.environment.bloomThreshold: the post-process Bloom Threshold, 0 to this (a place key; no script writes it). */
	constexpr double MaxBloomThreshold = 8.0;

	// ---- Exposure and height fog of a place's look (settings.environment) -------------------
	// Place keys only: no script writes these. The ranges are the schema's, validate.py's and the backend's.

	/** settings.environment.exposure.bias: stops brighter or darker than the game's own exposure compensation. */
	constexpr double MaxExposureBias = 4.0;

	/**
	 * exposure.minBrightness and maxBrightness: the old range keys, still read and validated (the schema's, validate.py's and
	 * the backend's), but the camera's range is the game's now (ExposureFloorFor, MaxExposure); only the bias applies.
	 */
	constexpr double MinExposureBrightness = 0.03;
	constexpr double MaxExposureBrightness = 20.0;

	/** settings.environment.fog: the height fog's density, falloff, colors (a channel's luminance) and start distance (cm). */
	constexpr double MaxFogDensity = 0.05;
	constexpr double MinFogHeightFalloff = 0.001;
	constexpr double MaxFogHeightFalloff = 2.0;
	constexpr double MaxFogColor = 10.0;
	constexpr double MaxFogStartDistance = 1000000.0;

	/**
	 * Environment.ColorGrading's LUTs: <folder>/<prefix><Preset>, a 256x16 color lookup
	 * table each. /Game/Mantle/Materials is in
	 * DefaultGame.ini's DirectoriesToAlwaysCook, so every client has them without a reference.
	 */
	constexpr const TCHAR* ColorGradingLutFolder = TEXT("/Game/Mantle/Materials/Textures");
	constexpr const TCHAR* ColorGradingLutPrefix = TEXT("T_MantleLUT_");

	/**
	 * A script-forced storm's lightning is laid out in chunks of this many environment seconds
	 * from the moment the script forced it, each with its own hashed strike times, so a strike
	 * query never walks back further than one chunk however long the storm has been forced.
	 */
	constexpr int64 ScriptLightningChunkSeconds = 600;

	/** The post-process volume the environment owns outranks any other (places have none today). */
	constexpr float ScriptPostProcessPriority = 1000.0f;
}
