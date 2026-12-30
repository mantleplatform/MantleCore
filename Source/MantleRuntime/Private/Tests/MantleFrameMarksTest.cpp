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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleGroundLinesTest,
	"Mantle.Runtime.FrameMarks.GroundLines",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleGroundLinesTest::RunTest(const FString& Parameters)
{
	FMantleGroundLineLimit Limit;
	int32 HeldBack = -1;
	int32 Written = 0;
	for (int32 Line = 0; Line < FMantleLogLimit::PerMinute + 5; ++Line)
	{
		Written += Limit.Take(EMantleGroundLine::Wait, 100.0 + Line, false, true, HeldBack) ? 1 : 0;
	}
	TestEqual(TEXT("twenty of one kind a minute"), Written, FMantleLogLimit::PerMinute);
	TestTrue(TEXT("the other kind has a limit of its own"), Limit.Take(EMantleGroundLine::Ready, 126.0, false, true, HeldBack));
	TestTrue(TEXT("a minute after the first, one more"), Limit.Take(EMantleGroundLine::Wait, 160.0, false, true, HeldBack));
	TestEqual(TEXT("saying how many were held back"), HeldBack, 5);
	int32 Everything = 0;
	for (int32 Line = 0; Line < 100; ++Line)
	{
		Everything += Limit.Take(EMantleGroundLine::Wait, 161.0, true, true, HeldBack) ? 1 : 0;
	}
	TestEqual(TEXT("with everything wanted, every one"), Everything, 100);
	TestFalse(TEXT("nothing on a process that does not draw"), Limit.Take(EMantleGroundLine::Ready, 500.0, false, false, HeldBack));
	TestFalse(TEXT("not even with everything wanted"), Limit.Take(EMantleGroundLine::Ready, 500.0, true, false, HeldBack));
	return true;
}

#endif
