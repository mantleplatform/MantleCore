// Copyright Joshua Eger. All Rights Reserved.
#include "Misc/AutomationTest.h"

#include "MantleConnection.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleConnectionApiOverrideTest,
	"Mantle.Runtime.Connection.ApiAddressOverride",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleConnectionApiOverrideTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("a shipped player game takes no other API address"), FMantleConnection::MayOverrideApiAddress(true, false, false));
	TestTrue(TEXT("a shipped dedicated server does"), FMantleConnection::MayOverrideApiAddress(true, true, false));
	TestTrue(TEXT("so does the offline preview"), FMantleConnection::MayOverrideApiAddress(true, false, true));
	TestTrue(TEXT("and any development build"), FMantleConnection::MayOverrideApiAddress(false, false, false));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
