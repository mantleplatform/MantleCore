// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParser.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// settings.fists: Mantle's own numbers when left out, each inside its limits, refused at its own path otherwise.
// Mirrors validate.py (the schema) and the backend's validate_settings.go.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantlePlaceFistsParseTestPrivate
{
	FMantleParseResult ParseFists(const FString& Settings)
	{
		return FMantlePlaceParser::ParseFromString(FString::Printf(
			TEXT("{\"schemaVersion\":1,\"placeId\":\"plc_boxinggym1\",\"revision\":{\"number\":1,\"state\":\"draft\"},"
				 "\"metadata\":{\"name\":\"Boxing gym\",\"authorId\":\"usr_4b1d\"},\"settings\":%s,\"assets\":[],\"entities\":[]}"),
			*Settings));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceFistsParseTest,
	"Mantle.Runtime.Place.Parser.FistsSettings",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceFistsParseTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlaceFistsParseTestPrivate;
	for (const TCHAR* Settings : { TEXT("{}"), TEXT("{\"fists\":{}}") })
	{
		const FMantleParseResult Usual = ParseFists(Settings);
		if (!TestTrue(*FString::Printf(TEXT("%s parses: %s"), Settings, *Usual.ErrorSummary()), Usual.bSuccess))
		{
			return false;
		}
		const FMantleFistsSettings& Fists = Usual.Place.Settings.Fists;
		TestEqual(TEXT("20 a hit"), Fists.Damage, 20.0);
		TestEqual(TEXT("1 m"), Fists.Reach, 100.0);
		TestEqual(TEXT("the heavy doubles it"), Fists.HeavyMultiplier, 2.0);
		TestEqual(TEXT("1 s to charge"), Fists.ChargeSeconds, 1.0);
	}
	const FMantleParseResult Own = ParseFists(TEXT("{\"fists\":{\"damage\":35,\"reach\":140,\"heavyMultiplier\":3,\"chargeSeconds\":0.5}}"));
	if (TestTrue(*FString::Printf(TEXT("all four parse: %s"), *Own.ErrorSummary()), Own.bSuccess))
	{
		const FMantleFistsSettings& Fists = Own.Place.Settings.Fists;
		TestEqual(TEXT("damage"), Fists.Damage, 35.0);
		TestEqual(TEXT("reach"), Fists.Reach, 140.0);
		TestEqual(TEXT("heavyMultiplier"), Fists.HeavyMultiplier, 3.0);
		TestEqual(TEXT("chargeSeconds"), Fists.ChargeSeconds, 0.5);
	}
	struct FRefusal { const TCHAR* Settings; const TCHAR* Path; };
	for (const FRefusal& Case : {
		FRefusal{ TEXT("{\"fists\":5}"), TEXT("/settings/fists") },
		FRefusal{ TEXT("{\"fists\":{\"damage\":1001}}"), TEXT("/settings/fists/damage") },
		FRefusal{ TEXT("{\"fists\":{\"damage\":\"20\"}}"), TEXT("/settings/fists/damage") },
		FRefusal{ TEXT("{\"fists\":{\"reach\":29}}"), TEXT("/settings/fists/reach") },
		FRefusal{ TEXT("{\"fists\":{\"heavyMultiplier\":0.5}}"), TEXT("/settings/fists/heavyMultiplier") },
		FRefusal{ TEXT("{\"fists\":{\"chargeSeconds\":0}}"), TEXT("/settings/fists/chargeSeconds") } })
	{
		const FMantleParseResult Refused = ParseFists(Case.Settings);
		TestTrue(*FString::Printf(TEXT("%s is refused at %s"), Case.Settings, Case.Path), !Refused.bSuccess
			&& Refused.Errors.ContainsByPredicate([&Case](const FMantleParseError& Error) { return Error.Path == Case.Path; }));
	}
	TestFalse(TEXT("an unknown key is refused"), ParseFists(TEXT("{\"fists\":{\"speed\":2}}")).bSuccess);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
