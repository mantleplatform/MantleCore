// Copyright Joshua Eger. All Rights Reserved.
#include "../Scripts/MantleScriptTemplates.h"

#include "Graph/MantleGraphCompiler.h"
#include "Graph/MantleScriptEdGraph.h"
#include "Graph/MantleScriptGraphAsset.h"
#include "Graph/MantleScriptGraphSerializer.h"
#include "Internationalization/Regex.h"
#include "MantleApiManifest.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

#if WITH_DEV_AUTOMATION_TESTS

// Every method a TypeScript or JavaScript template calls is one the script API has (the Door called a Vector3 "subtract" that never existed).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleScriptTemplatesMethodsTest,
	"Mantle.Editor.ScriptTemplates.CallsMethodsThatExist",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleScriptTemplatesMethodsTest::RunTest(const FString& Parameters)
{
	FString Types;
	if (!TestTrue(TEXT("the type file reads"), FFileHelper::LoadFileToString(Types, *(FMantleApiManifest::ResourceDirectory() / TEXT("mantle.d.ts")))))
	{
		return false;
	}
	TSet<FString> Known;
	const FRegexPattern Declared(TEXT("\\b([A-Za-z_]\\w*)(?:<[^>\\n]*>)?\\("));
	for (FRegexMatcher Match(Declared, Types); Match.FindNext();)
	{
		Known.Add(Match.GetCaptureGroup(1));
	}
	TestFalse(TEXT("a method the API lacks is not known"), Known.Contains(TEXT("subtract")));

	const FRegexPattern Called(TEXT("\\.([A-Za-z_]\\w*)\\("));
	int32 NumCalls = 0;
	for (const EMantleScriptEditorLanguage Language : { EMantleScriptEditorLanguage::TypeScript, EMantleScriptEditorLanguage::JavaScript })
	{
		for (const EMantleScriptTemplateKind Template : FMantleScriptTemplates::AllTemplates())
		{
			for (const EMantleScriptRowSide Side : { EMantleSide::Server, EMantleSide::Client })
			{
				FMantleNewScriptRequest Request;
				Request.Side = Side;
				Request.Language = Language;
				Request.Template = Template;
				Request.Name = TEXT("Test");
				const FString Source = FMantleScriptTemplates::Generate(Request);
				for (FRegexMatcher Match(Called, Source); Match.FindNext();)
				{
					const FString Method = Match.GetCaptureGroup(1);
					++NumCalls;
					TestTrue(FString::Printf(TEXT("%s, %s: %s is in the script API"), *FMantleScriptTemplates::TemplateDisplayName(Template),
						*FMantleScriptTemplates::LanguageDisplayName(Language), *Method), Known.Contains(Method));
				}
			}
		}
	}
	TestTrue(TEXT("the templates' calls were found"), NumCalls > 40);
	return true;
}

// Every graph template compiles on the sides it is offered for, and the Door finds its door by tag as the text ones do.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleScriptTemplatesGraphsTest,
	"Mantle.Editor.ScriptTemplates.GraphsCompile",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleScriptTemplatesGraphsTest::RunTest(const FString& Parameters)
{
	const auto Compile = [this](const EMantleScriptTemplateKind Template, const EMantleSide Side)
	{
		UMantleScriptGraph* Asset = NewObject<UMantleScriptGraph>(GetTransientPackage());
		Asset->EnsureEdGraph();
		UMantleScriptEdGraph* EdGraph = CastChecked<UMantleScriptEdGraph>(Asset->EdGraph);
		FMantleScriptTemplates::PopulateGraph(*EdGraph, Template, Side);

		const FString Name = FMantleScriptTemplates::TemplateDisplayName(Template);
		FMantleGraph Graph;
		FString Error;
		FMantleGraphCompileResult Result;
		const bool bBuilt = FMantleScriptGraphSerializer::BuildGraph(*EdGraph, TEXT("Test"), Side, Graph, Error);
		if (TestTrue(FString::Printf(TEXT("%s reads as a graph (%s)"), *Name, *Error), bBuilt))
		{
			Result = FMantleGraphCompiler::Compile(Graph);
			TestTrue(FString::Printf(TEXT("%s compiles (%s)"), *Name, *Result.Error), Result.bSuccess);
			TestFalse(FString::Printf(TEXT("%s logs no empty message"), *Name), Result.Luau.Contains(TEXT("(tostring(\"\"))")));
		}
		return Result.Luau;
	};

	for (const EMantleScriptTemplateKind Template : FMantleScriptTemplates::AllTemplates())
	{
		Compile(Template, EMantleSide::Server);
	}
	Compile(EMantleScriptTemplateKind::RoundTimer, EMantleSide::Client);

	const FString Door = Compile(EMantleScriptTemplateKind::Door, EMantleSide::Server);
	TestTrue(TEXT("the Door looks for the tag"), Door.Contains(TEXT("World:FindByTag(\"door\")")));
	TestFalse(TEXT("not for a name"), Door.Contains(TEXT("FindFirst")));
	TestTrue(TEXT("and says when there is none"), Door.Contains(TEXT("No entity tagged 'door'")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
