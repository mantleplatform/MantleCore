// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceExporter.h"
#include "MantleScriptError.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// Publish, Check and Test Locally compile TypeScript by running the bundled compiler inside QuickJS, under a budget counted in
// interrupt handler calls. The library is patched, and the patches change when that handler runs: this runs the whole compiler through it.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleTypeScriptCompileTest,
	"Mantle.Editor.TypeScript.CompilesInItsBudget",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleTypeScriptCompileTest::RunTest(const FString& Parameters)
{
	// A long script: 2,000 typed functions, about 150 KB.
	FString Source;
	for (int32 Index = 0; Index < 2000; ++Index)
	{
		Source += FString::Printf(TEXT("export function add%d(first: number, second: number): number { return first + second + %d; }\n"), Index, Index);
	}
	FString JavaScript;
	FMantleScriptError Error;
	const double Started = FPlatformTime::Seconds();
	const bool bCompiled = FMantlePlaceExporter::CompileTypeScript(Source, JavaScript, Error);
	AddInfo(FString::Printf(TEXT("compiled %d characters in %.2f s"), Source.Len(), FPlatformTime::Seconds() - Started));
	if (TestTrue(FString::Printf(TEXT("a long script compiles (%s)"), *Error.Message), bCompiled))
	{
		TestTrue(TEXT("its first function is there without types"), JavaScript.Contains(TEXT("function add0(first, second)"), ESearchCase::CaseSensitive));
		TestTrue(TEXT("and its last"), JavaScript.Contains(TEXT("function add1999(first, second)"), ESearchCase::CaseSensitive));
	}

	FString Unused;
	FMantleScriptError BrokenError;
	TestFalse(TEXT("a broken script does not compile"), FMantlePlaceExporter::CompileTypeScript(TEXT("const x: number = ;\n"), Unused, BrokenError));
	TestTrue(FString::Printf(TEXT("and gets the compiler's own message (%s)"), *BrokenError.Message), BrokenError.Message.Contains(TEXT("1:19: TS1109"), ESearchCase::CaseSensitive));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
