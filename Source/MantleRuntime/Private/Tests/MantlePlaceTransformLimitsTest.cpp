// Copyright Joshua Eger. All Rights Reserved.
#include "Misc/AutomationTest.h"

#include "MantlePlaceParser.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace MantlePlaceTransformLimitsTestPrivate
{
	bool Parses(const TCHAR* Location, const TCHAR* Scale, const TCHAR* Gravity)
	{
		const FString Json = FString::Printf(
			TEXT("{\"schemaVersion\":1,\"placeId\":\"plc_limits01\",\"revision\":{\"number\":1,\"state\":\"draft\"},"
				 "\"metadata\":{\"name\":\"Limits\",\"authorId\":\"usr_4b1d\"},\"settings\":{\"gravity\":%s},\"assets\":[],"
				 "\"entities\":[{\"id\":\"ent_a\",\"type\":\"TriggerVolume\",\"parent\":null,"
				 "\"transform\":{\"location\":%s,\"rotation\":[0,0,0],\"scale\":%s},\"properties\":{\"shape\":\"box\",\"extent\":[100,100,100]}}]}"),
			Gravity, Location, Scale);
		return FMantlePlaceParser::ParseFromString(Json).bSuccess;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceTransformLimitsTest,
	"Mantle.Runtime.Place.Parser.TransformAndGravityLimits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceTransformLimitsTest::RunTest(const FString& Parameters)
{
	using MantlePlaceTransformLimitsTestPrivate::Parses;
	TestTrue(TEXT("an ordinary place parses"), Parses(TEXT("[0,0,0]"), TEXT("[1,1,1]"), TEXT("980")));
	TestFalse(TEXT("a location past the limit is refused"), Parses(TEXT("[1e300,0,0]"), TEXT("[1,1,1]"), TEXT("980")));
	TestTrue(TEXT("a wide plane's scale parses, as live places hold one"), Parses(TEXT("[0,0,0]"), TEXT("[16000,16000,1]"), TEXT("980")));
	TestFalse(TEXT("a scale past the limit is refused"), Parses(TEXT("[0,0,0]"), TEXT("[1,200000000,1]"), TEXT("980")));
	TestFalse(TEXT("and a gravity"), Parses(TEXT("[0,0,0]"), TEXT("[1,1,1]"), TEXT("1e300")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
