// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCosmeticItem.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// #326 step 3c: an avatar item's material may carry an emissive (glow) texture and an emissiveStrength. Absent means no glow, as before.

// Named, not anonymous: unity builds.
namespace MantleCosmeticEmissiveTestHelpers
{
	/** A one-item batch whose single material is MaterialJson's body (e.g. `"emissive":{...},"emissiveStrength":2`). */
	FString Batch(const FString& MaterialExtra)
	{
		const FString Hash = TEXT("blake3:") + FString::ChrN(64, TEXT('a'));
		const FString Glow = TEXT("blake3:") + FString::ChrN(64, TEXT('b'));
		return FString::Printf(TEXT(R"({"items":[{"id":"itm_u00000000000000000000000000000001","slot":"top","kind":"skinned","version":1,)"
			R"("mesh":{"url":"https://example.test/mesh","cookedHash":"%s"},)"
			R"("materials":[{"role":"other","albedo":{"url":"https://example.test/albedo","cookedHash":"%s"}%s}]}]})"),
			*Hash, *Hash, *MaterialExtra.Replace(TEXT("GLOWHASH"), *Glow));
	}

	bool Read(const FString& Json, FMantleCosmeticItem& OutItem, FString& OutWhy)
	{
		TArray<FMantleCosmeticItem> Items;
		TArray<FString> Missing;
		if (!MantleCosmetic::ParseItemBatch(Json, Items, Missing, OutWhy) || Items.Num() != 1)
		{
			return false;
		}
		OutItem = Items[0];
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCosmeticEmissiveParseTest,
	"Mantle.Cosmetic.Emissive.Parse",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCosmeticEmissiveParseTest::RunTest(const FString& Parameters)
{
	using namespace MantleCosmeticEmissiveTestHelpers;
	FMantleCosmeticItem Item;
	FString Why;

	// No glow: nothing is set, exactly as before.
	if (TestTrue(TEXT("a material with no glow reads"), Read(Batch(FString()), Item, Why)) && TestEqual(TEXT("one material"), Item.Materials.Num(), 1))
	{
		TestFalse(TEXT("no emissive texture"), Item.Materials[0].Emissive.IsPresent());
		TestEqual(TEXT("strength stays 1"), Item.Materials[0].EmissiveStrength, 1.0f);
	}

	// A glow texture alone: the texture, strength 1.
	if (TestTrue(TEXT("a glow texture reads"), Read(Batch(TEXT(R"(,"emissive":{"url":"https://example.test/glow","cookedHash":"GLOWHASH"})")), Item, Why)))
	{
		TestTrue(TEXT("the emissive texture is there"), Item.Materials[0].Emissive.IsLoadable());
		TestEqual(TEXT("its url"), Item.Materials[0].Emissive.Url, FString(TEXT("https://example.test/glow")));
		TestEqual(TEXT("strength is 1 when absent"), Item.Materials[0].EmissiveStrength, 1.0f);
	}

	// A glow texture and a strength.
	if (TestTrue(TEXT("a glow texture and strength read"),
		Read(Batch(TEXT(R"(,"emissive":{"url":"https://example.test/glow","cookedHash":"GLOWHASH"},"emissiveStrength":3.5)")), Item, Why)))
	{
		TestEqual(TEXT("the strength is read"), Item.Materials[0].EmissiveStrength, 3.5f);
	}

	// Out of range is refused.
	TestFalse(TEXT("a negative strength is refused"),
		Read(Batch(TEXT(R"(,"emissive":{"url":"https://example.test/glow","cookedHash":"GLOWHASH"},"emissiveStrength":-1)")), Item, Why));
	TestFalse(TEXT("a strength past 100 is refused"),
		Read(Batch(TEXT(R"(,"emissive":{"url":"https://example.test/glow","cookedHash":"GLOWHASH"},"emissiveStrength":101)")), Item, Why));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
