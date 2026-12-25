// Copyright Joshua Eger. All Rights Reserved.
#include "MantleFrameMarks.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleFrameMarksLimitTest,
	"Mantle.Runtime.FrameMarks.LogLimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleFrameMarksLimitTest::RunTest(const FString& Parameters)
{
	FMantleLogLimit Limit;
	int32 HeldBack = -1;
	for (int32 Line = 0; Line < FMantleLogLimit::PerMinute; ++Line)
	{
		TestTrue(TEXT("a line inside the limit is written"), Limit.Take(100.0 + Line, HeldBack));
		TestEqual(TEXT("with nothing held back"), HeldBack, 0);
	}
	TestFalse(TEXT("the next one in the same minute is held back"), Limit.Take(130.0, HeldBack));
	TestFalse(TEXT("and the one after it"), Limit.Take(159.9, HeldBack));
	TestTrue(TEXT("a minute after the first line, one more is written"), Limit.Take(160.0, HeldBack));
	TestEqual(TEXT("saying how many were held back"), HeldBack, 2);
	TestFalse(TEXT("only one: the second line is not a minute old yet"), Limit.Take(160.5, HeldBack));
	TestTrue(TEXT("and then it is"), Limit.Take(161.0, HeldBack));
	TestEqual(TEXT("the count starts again after each written line"), HeldBack, 1);
	return true;
}

#endif
