// Copyright Joshua Eger. All Rights Reserved.
#include "../Scripts/MantleScriptEditorFiles.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// A project's tsconfig.json: written with the plain ES2020 types, an older plugin's unchanged file is brought up to date, and a creator's own is kept.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleScriptEditorFilesTsConfigTest,
	"Mantle.Editor.ScriptEditorFiles.TsConfig",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleScriptEditorFilesTsConfigTest::RunTest(const FString& Parameters)
{
	const TCHAR* const Types = TEXT("ScriptTypes");
	const TCHAR* const Lib = TEXT("\t\t\"lib\": [\"ES2020\"],\n");
	const FString New = FMantleScriptEditorFiles::TsConfigFor(FString(), Types);
	TestTrue(TEXT("a new project's file names the plain ES2020 types"), New.Contains(Lib));
	TestTrue(TEXT("and includes Mantle's"), New.Contains(TEXT("ScriptTypes/mantle.d.ts")));

	const FString Old = New.Replace(Lib, TEXT(""));
	TestEqual(TEXT("an older plugin's file is brought up to date"), FMantleScriptEditorFiles::TsConfigFor(Old, Types), New);
	TestEqual(TEXT("with Windows line ends too"), FMantleScriptEditorFiles::TsConfigFor(Old.Replace(TEXT("\n"), TEXT("\r\n")), Types), New);

	const FString Own = Old.Replace(TEXT("\"strict\": true"), TEXT("\"strict\": false"));
	TestEqual(TEXT("a file the creator edited is kept"), FMantleScriptEditorFiles::TsConfigFor(Own, Types), Own);
	TestEqual(TEXT("and an up-to-date one"), FMantleScriptEditorFiles::TsConfigFor(New, Types), New);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
