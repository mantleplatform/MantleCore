// Copyright Joshua Eger. All Rights Reserved.
#include "MantleEnvironmentDefaults.h"
#include "MantleEnvironmentOverride.h"
#include "MantleWeather.h"

#include "Misc/AutomationTest.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

// The shared weather and what scripts may do to it. The weather is never sent, only its seed, so a client and a server that work it out
// differently show different skies: the numbers below were worked out apart from this code, from the rules in MantleWeather.h, and must never move.
// The override does travel, so whatever arrives must come out of Sanitize as something the sky and the clock can use.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleWeatherSequenceTestPrivate
{
	struct FExpectedSlot
	{
		int64 Length;
		EMantleWeatherState State;
	};

	struct FExpectedStrike
	{
		int32 Number;
		/** Environment milliseconds. */
		int64 Ms;
		double Brightness;
		double CloudFrame;
	};

	/** One storm, or the slot that follows it. */
	struct FExpectedStorm
	{
		int64 Slot;
		int64 Start;
		int64 Length;
		EMantleWeatherState State;
		EMantleWeatherState Previous;
		int32 Strikes;
		FExpectedStrike First;
		FExpectedStrike Second;
		int32 LastNumber;
		int64 LastMs;
	};

	struct FExpectedSeed
	{
		int32 Seed;
		FExpectedSlot Slots[10];
		FExpectedStorm Storms[2];
	};

	int64 StrikeMs(const FMantleLightningStrike& Strike)
	{
		return FMath::RoundToInt64(Strike.Seconds * 1000.0);
	}

	bool IsStrike(const FMantleLightningStrike& Strike, const FExpectedStrike& Expected)
	{
		return Strike.StrikeIndex == Expected.Number && StrikeMs(Strike) == Expected.Ms
			&& FMath::IsNearlyEqual(Strike.Brightness, Expected.Brightness, 1.0e-12) && FMath::IsNearlyEqual(Strike.CloudFrame, Expected.CloudFrame, 1.0e-12);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleWeatherSequencePinnedTest,
	"Mantle.Runtime.Weather.FixedSeeds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleWeatherSequencePinnedTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeatherSequenceTestPrivate;
	using EState = EMantleWeatherState;

	TestTrue(TEXT("the hash"), FMantleWeatherSequence::Hash(1, 0, 0, 1) == 0x512d9df09a36058eull);
	TestTrue(TEXT("the hash of a negative seed"), FMantleWeatherSequence::Hash(-424242, 7, 3, 4) == 0x192d3f70b0f98f1bull);

	const FExpectedSeed Seeds[] = {
		{ 1,
			{ { 1066, EState::PartlyCloudy }, { 874, EState::PartlyCloudy }, { 920, EState::PartlyCloudy }, { 1166, EState::PartlyCloudy }, { 1044, EState::Cloudy },
				{ 847, EState::PartlyCloudy }, { 1168, EState::PartlyCloudy }, { 980, EState::Clear }, { 876, EState::PartlyCloudy }, { 787, EState::Rain } },
			{ { 43, 41292, 1165, EState::Storm, EState::Overcast, 268, { 7, 41321021, 0.751562335728676, 0.4951869102977813 },
				  { 9, 41329658, 0.9122916544417332, 0.962731783669743 }, 278, 42452010 },
				{ 44, 42457, 1198, EState::Overcast, EState::Storm, 12, { 0, 42459354, 0.8662297465778417, 0.5464924677521766 },
					{ 1, 42464020, 0.9059869253864324, 0.6351652550614667 }, 19, 42536637 } } },
		{ 189,
			{ { 1187, EState::Clear }, { 998, EState::PartlyCloudy }, { 1065, EState::Cloudy }, { 1120, EState::Cloudy }, { 748, EState::LightRain },
				{ 1162, EState::PartlyCloudy }, { 1074, EState::Clear }, { 821, EState::PartlyCloudy }, { 1039, EState::Clear }, { 1064, EState::Rain } },
			{ { 24, 23393, 1021, EState::Storm, EState::Overcast, 228, { 6, 23421418, 0.8557581187096432, 0.7848571923969028 },
				  { 9, 23433351, 0.6286634266065281, 0.8313567212533817 }, 240, 24409253 },
				{ 25, 24414, 927, EState::Rain, EState::Storm, 10, { 0, 24418493, 0.8556462552936992, 0.6909872485198084 },
					{ 1, 24424811, 0.9898078535828314, 0.7259069415789263 }, 13, 24484201 } } },
		{ -424242,
			{ { 726, EState::Rain }, { 720, EState::Rain }, { 834, EState::LightRain }, { 882, EState::Clear }, { 787, EState::Clear },
				{ 809, EState::Clear }, { 1200, EState::Clear }, { 734, EState::Cloudy }, { 1143, EState::Overcast }, { 923, EState::Clear } },
			{ { 64, 62208, 852, EState::Storm, EState::PartlyCloudy, 184, { 4, 62230669, 0.7189743939014405, 0.9608617084209108 },
				  { 5, 62234730, 0.6270173656137227, 0.1642710540387563 }, 191, 63057454 },
				{ 65, 63060, 986, EState::Overcast, EState::Storm, 10, { 0, 63063858, 0.9684762116511165, 0.16749121541522294 },
					{ 1, 63070120, 0.8307209533513773, 0.43842482948436345 }, 12, 63111965 } } },
	};
	for (const FExpectedSeed& Expected : Seeds)
	{
		FMantleWeatherSequence Sequence(Expected.Seed);
		int64 Start = 0;
		for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Expected.Slots)); ++Index)
		{
			const FExpectedSlot& Want = Expected.Slots[Index];
			const FMantleWeatherSlot Slot = Sequence.SlotByIndex(Index);
			TestTrue(*FString::Printf(TEXT("seed %d slot %d: %s for %lld s from %lld (got %s for %lld s from %lld)"), Expected.Seed, Index,
				MantleWeatherStateName(Want.State), static_cast<long long>(Want.Length), static_cast<long long>(Start), MantleWeatherStateName(Slot.State),
				static_cast<long long>(Slot.LengthSeconds), static_cast<long long>(Slot.StartSeconds)),
				Slot.State == Want.State && Slot.LengthSeconds == Want.Length && Slot.StartSeconds == Start);
			Start += Want.Length;
		}
		for (const FExpectedStorm& Want : Expected.Storms)
		{
			const FString Name = FString::Printf(TEXT("seed %d slot %lld"), Expected.Seed, static_cast<long long>(Want.Slot));
			// A late joiner asks for a far slot first: the answer is the same as counting up to it.
			FMantleWeatherSequence Late(Expected.Seed);
			const FMantleWeatherSlot Slot = Late.SlotAt(static_cast<double>(Want.Start) + 1.0);
			TestTrue(*(Name + TEXT(": the storm and what follows it, where they were")), Slot.Index == Want.Slot && Slot.StartSeconds == Want.Start
				&& Slot.LengthSeconds == Want.Length && Slot.State == Want.State && Slot.PreviousState == Want.Previous);
			const TArray<FMantleLightningStrike> Strikes = Late.StrikesInSlot(Want.Slot);
			if (TestEqual(*(Name + TEXT(": strikes")), Strikes.Num(), Want.Strikes))
			{
				TestTrue(*(Name + TEXT(": the first strike")), IsStrike(Strikes[0], Want.First));
				TestTrue(*(Name + TEXT(": the second strike")), IsStrike(Strikes[1], Want.Second));
				TestTrue(*(Name + TEXT(": the last strike")), Strikes.Last().StrikeIndex == Want.LastNumber && StrikeMs(Strikes.Last()) == Want.LastMs);
			}
		}

		// Read a moment at a time, as a client does, the storm and the slot after it flash exactly as when read whole.
		const FExpectedStorm& Storm = Expected.Storms[0];
		const double From = static_cast<double>(Storm.Start);
		const double To = static_cast<double>(Expected.Storms[1].Start + Expected.Storms[1].Length);
		TArray<FMantleLightningStrike> Pieces;
		for (double At = From; At < To; At += 7.3)
		{
			Sequence.CollectStrikes(At, FMath::Min(At + 7.3, To), Pieces);
		}
		TestEqual(*FString::Printf(TEXT("seed %d: strikes collected in pieces"), Expected.Seed), Pieces.Num(), Storm.Strikes + Expected.Storms[1].Strikes);

		// Halfway through the blend into the storm.
		const FMantleWeatherSample Sample = Sequence.Sample(From + MantleEnvironmentDefaults::WeatherBlendSeconds * 0.5);
		const FMantleWeatherValues& Before = FMantleWeatherSequence::ValuesFor(Storm.Previous);
		TestTrue(*FString::Printf(TEXT("seed %d: halfway into the storm the sky is halfway"), Expected.Seed), Sample.State == EState::Storm
			&& FMath::IsNearlyEqual(Sample.Blend, 0.5, 1.0e-9) && FMath::IsNearlyEqual(Sample.Values.CloudCover, (Before.CloudCover + 1.0) * 0.5, 1.0e-9)
			&& FMath::IsNearlyEqual(Sample.Values.RainIntensity, 0.5, 1.0e-9));
	}

	// The lightning of a storm a script forced.
	TArray<FMantleLightningStrike> Forced;
	auto FullRate = [](double) { return MantleEnvironmentDefaults::MaxLightningPerMinute; };
	FMantleWeatherSequence::CollectScriptStrikes(12345, 1, 0.0, 0.0, 600.0, FullRate, Forced);
	if (TestEqual(TEXT("a forced storm's strikes in ten minutes"), Forced.Num(), 138))
	{
		TestTrue(TEXT("its first"), IsStrike(Forced[0], { 0, 2263, 0.6412050923290112, 0.6590043208287711 }));
		TestTrue(TEXT("its second"), IsStrike(Forced[1], { 1, 8223, 0.742087770866257, 0.19500614755005974 }));
		TestTrue(TEXT("its third"), IsStrike(Forced[2], { 2, 13094, 0.8286442885378322, 0.8577659231774298 }));
		TestTrue(TEXT("its last"), IsStrike(Forced[137], { 137, 599004, 0.906858627332658, 0.8374312168318274 }));
	}
	TArray<FMantleLightningStrike> ForcedAgain;
	FMantleWeatherSequence::CollectScriptStrikes(12345, 2, 0.0, 0.0, 600.0, FullRate, ForcedAgain);
	TestTrue(TEXT("the next weather write flashes at other moments"), ForcedAgain.Num() > 0 && StrikeMs(ForcedAgain[0]) != 2263);

	// A clock that is not a number, or is before the start, reads the first slot.
	FMantleWeatherSequence Sequence(1);
	TestEqual(TEXT("not a number"), Sequence.Sample(std::numeric_limits<double>::quiet_NaN()).SlotIndex, static_cast<int64>(0));
	TestEqual(TEXT("before the start"), Sequence.Sample(-5000.0).SlotIndex, static_cast<int64>(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleEnvironmentOverrideSanitizeTest,
	"Mantle.Runtime.Environment.OverrideSanitize",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleEnvironmentOverrideSanitizeTest::RunTest(const FString& Parameters)
{
	using namespace MantleEnvironmentOverrideValues;

	// Every number of the override: its range, and what stands in for one that is not a number.
	struct FNumber
	{
		const TCHAR* Name;
		float FMantleEnvironmentOverride::* Value;
		float Min;
		float Max;
		float Default;
	};
	const FNumber Fields[] = {
		{ TEXT("TimeScale"), &FMantleEnvironmentOverride::TimeScale, 0.0f, 60.0f, 1.0f },
		{ TEXT("WeatherBlendSeconds"), &FMantleEnvironmentOverride::WeatherBlendSeconds, 0.0f, 600.0f, 0.0f },
		{ TEXT("FromCloudCover"), &FMantleEnvironmentOverride::FromCloudCover, 0.0f, 1.0f, 0.0f },
		{ TEXT("FromFogDensityScale"), &FMantleEnvironmentOverride::FromFogDensityScale, 0.0f, 100.0f, 1.0f },
		{ TEXT("FromRainIntensity"), &FMantleEnvironmentOverride::FromRainIntensity, 0.0f, 1.0f, 0.0f },
		{ TEXT("FromLightningPerMinute"), &FMantleEnvironmentOverride::FromLightningPerMinute, 0.0f, 14.0f, 0.0f },
		{ TEXT("FromSnowIntensity"), &FMantleEnvironmentOverride::FromSnowIntensity, 0.0f, 1.0f, 0.0f },
		{ TEXT("FromDustIntensity"), &FMantleEnvironmentOverride::FromDustIntensity, 0.0f, 1.0f, 0.0f },
		{ TEXT("FromWindIntensity"), &FMantleEnvironmentOverride::FromWindIntensity, 0.0f, 1.0f, 0.0f },
		{ TEXT("FromFogAmount"), &FMantleEnvironmentOverride::FromFogAmount, 0.0f, 1.0f, 0.0f },
		{ TEXT("FogDensity"), &FMantleEnvironmentOverride::FogDensity, 0.0f, 4.0f, 1.0f },
		{ TEXT("SunIntensityScale"), &FMantleEnvironmentOverride::SunIntensityScale, 0.0f, 4.0f, 1.0f },
		{ TEXT("ExposureBias"), &FMantleEnvironmentOverride::ExposureBias, -4.0f, 4.0f, 0.0f },
		{ TEXT("Saturation"), &FMantleEnvironmentOverride::Saturation, 0.0f, 2.0f, 1.0f },
		{ TEXT("Contrast"), &FMantleEnvironmentOverride::Contrast, 0.0f, 2.0f, 1.0f },
		{ TEXT("ColorGradingIntensity"), &FMantleEnvironmentOverride::ColorGradingIntensity, 0.0f, 1.0f, 1.0f },
		// Below zero is a value of its own for these three: the weather's cover, the engine's vignette and bloom.
		{ TEXT("CloudCover"), &FMantleEnvironmentOverride::CloudCover, -1.0f, 1.0f, -1.0f },
		{ TEXT("Vignette"), &FMantleEnvironmentOverride::Vignette, -1.0f, 1.0f, -1.0f },
		{ TEXT("Bloom"), &FMantleEnvironmentOverride::Bloom, -1.0f, 4.0f, -1.0f },
	};
	const float NotANumber = std::numeric_limits<float>::quiet_NaN();
	const float Infinite = std::numeric_limits<float>::infinity();
	auto Sanitized = [](const FNumber& Field, const float Value)
	{
		FMantleEnvironmentOverride Override;
		Override.*Field.Value = Value;
		Override.Sanitize();
		return Override.*Field.Value;
	};
	for (const FNumber& Field : Fields)
	{
		TestEqual(*FString::Printf(TEXT("%s: not a number"), Field.Name), Sanitized(Field, NotANumber), Field.Default, 0.0f);
		TestEqual(*FString::Printf(TEXT("%s: infinite"), Field.Name), Sanitized(Field, Infinite), Field.Default, 0.0f);
		TestEqual(*FString::Printf(TEXT("%s: minus infinite"), Field.Name), Sanitized(Field, -Infinite), Field.Default, 0.0f);
		TestEqual(*FString::Printf(TEXT("%s: too large"), Field.Name), Sanitized(Field, 1.0e30f), Field.Max, 0.0f);
		TestEqual(*FString::Printf(TEXT("%s: too small"), Field.Name), Sanitized(Field, -1.0e30f), Field.Min, 0.0f);
		TestEqual(*FString::Printf(TEXT("%s: its largest"), Field.Name), Sanitized(Field, Field.Max), Field.Max, 0.0f);
		TestEqual(*FString::Printf(TEXT("%s: a value inside"), Field.Name), Sanitized(Field, 0.625f), 0.625f, 0.0f);
	}
	TestEqual(TEXT("any cover below zero is the one that means the weather's own"), Sanitized(Fields[16], -0.25f), -1.0f, 0.0f);

	// The clock: an anchor that is not a number is no anchor, and a good one is left alone.
	const double BadTimes[] = { std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() };
	for (const double Bad : BadTimes)
	{
		for (const bool bServerSeconds : { true, false })
		{
			FMantleEnvironmentOverride Clock;
			Clock.bClockSet = true;
			Clock.ClockAnchorServerSeconds = bServerSeconds ? Bad : 100.0;
			Clock.ClockAnchorTotalHours = bServerSeconds ? 12.0 : Bad;
			Clock.WeatherChangeServerSeconds = Bad;
			Clock.Sanitize();
			TestTrue(TEXT("a clock that is not a number goes back to the default clock"),
				!Clock.bClockSet && Clock.ClockAnchorServerSeconds == 0.0 && Clock.ClockAnchorTotalHours == 0.0);
			TestTrue(TEXT("and a weather change that is not a number happened at the start"), Clock.WeatherChangeServerSeconds == 0.0);
		}
	}
	FMantleEnvironmentOverride Good;
	Good.bClockSet = true;
	Good.ClockAnchorServerSeconds = 5000.25;
	Good.ClockAnchorTotalHours = 49.5;
	Good.TimeScale = 3.0f;
	Good.WeatherMode = WeatherForced;
	Good.ForcedWeather = static_cast<uint8>(EMantleWeatherState::Blizzard);
	Good.WeatherChangeServerSeconds = 4000.0;
	Good.CloudCover = 0.0f;
	Good.bFogColorSet = true;
	Good.FogColor = 0x123456;
	Good.Stars = StarsHidden;
	Good.ColorTint = 0xABCDEF;
	Good.ColorGrading = ColorGradingLast;
	FMantleEnvironmentOverride Clean = Good;
	Clean.Sanitize();
	TestTrue(TEXT("a good override comes out as it went in"), Clean == Good);

	// The numbered choices: one past the last, and the largest a byte holds.
	for (const int32 Past : { 1, 255 })
	{
		FMantleEnvironmentOverride Wild;
		Wild.WeatherMode = static_cast<uint8>(FMath::Min(WeatherForced + Past, 255));
		Wild.ForcedWeather = static_cast<uint8>(FMath::Min(static_cast<int32>(MantleLastWeatherState) + Past, 255));
		Wild.WeatherFrom = Wild.ForcedWeather;
		Wild.Stars = static_cast<uint8>(FMath::Min(StarsHidden + Past, 255));
		Wild.ColorGrading = static_cast<uint8>(FMath::Min(ColorGradingLast + Past, 255));
		Wild.FogColor = 0x123456;
		Wild.ColorTint = 0xFFABCDEF;
		// Read before Sanitize, a state past the last is still a state.
		TestTrue(TEXT("a weather past the last reads as the last"), Wild.GetForcedWeather() == MantleLastWeatherState && Wild.GetWeatherFrom() == MantleLastWeatherState);
		Wild.Sanitize();
		TestTrue(TEXT("an unknown weather mode is natural"), Wild.WeatherMode == WeatherNatural);
		TestTrue(TEXT("a weather past the last is the last"), Wild.ForcedWeather == static_cast<uint8>(MantleLastWeatherState) && Wild.WeatherFrom == Wild.ForcedWeather);
		TestTrue(TEXT("unknown stars are natural"), Wild.Stars == StarsNatural);
		TestTrue(TEXT("an unknown grading is none"), Wild.ColorGrading == ColorGradingNone);
		TestTrue(TEXT("a fog color nobody set is white"), Wild.FogColor == White);
		TestTrue(TEXT("a tint is a color and nothing above it"), Wild.ColorTint == 0xABCDEFu);
	}

	// One player's own look: a number that is not one is unset, so the server's shows; the rest is clamped to the same ranges.
	FMantleEnvironmentLocalLook Look;
	Look.ExposureBias = NotANumber;
	Look.Saturation = Infinite;
	Look.Contrast = 9.0f;
	Look.Vignette = -3.0f;
	Look.Bloom = 100.0f;
	Look.ColorTint = 0xFF123456u;
	Look.ColorGrading = static_cast<uint8>(ColorGradingLast + 1);
	Look.ColorGradingIntensity = 2.0f;
	Look.Sanitize();
	TestTrue(TEXT("what is not a number, or not a preset, is unset"), !Look.ExposureBias.IsSet() && !Look.Saturation.IsSet() && !Look.ColorGrading.IsSet());
	FMantleEnvironmentOverride Server;
	Server.ExposureBias = 1.5f;
	Server.Saturation = 0.5f;
	Server.ColorGrading = ColorGradingNoir;
	Look.ApplyTo(Server);
	TestTrue(TEXT("so the server's shows"), Server.ExposureBias == 1.5f && Server.Saturation == 0.5f && Server.ColorGrading == ColorGradingNoir);
	TestTrue(TEXT("and the rest is in range"), Server.Contrast == 2.0f && Server.Vignette == 0.0f && Server.Bloom == 4.0f && Server.ColorTint == 0x123456u
		&& Server.ColorGradingIntensity == 1.0f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
