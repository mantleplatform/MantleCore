// Copyright Joshua Eger. All Rights Reserved.
#include "Misc/AutomationTest.h"

#include "MantleApiClient.h"
#include "MantlePlaceMaterial.h"
#include "MantleRuntimeTextureBuilder.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleResolveReplyTest,
	"Mantle.Runtime.Api.ResolvedAssetsReply",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleResolveReplyTest::RunTest(const FString& Parameters)
{
	TArray<FMantleUploadedAsset> Assets;
	TArray<FString> Missing;
	TestTrue(TEXT("an answer with nothing found"), FMantleApiClient::ParseResolvedAssets(TEXT("{\"assets\":[],\"missing\":[\"a\",\"b\"]}"), Assets, Missing));
	TestEqual(TEXT("names what is missing"), Missing.Num(), 2);
	TestTrue(TEXT("missing may be left out"), FMantleApiClient::ParseResolvedAssets(TEXT("{\"assets\":[]}"), Assets, Missing));
	TestEqual(TEXT("and the last answer's list is gone"), Missing.Num(), 0);
	for (const TCHAR* Bad : { TEXT(""), TEXT("<html>502</html>"), TEXT("{}"), TEXT("{\"assets\":[1]}"), TEXT("{\"assets\":[],\"missing\":[2]}") })
	{
		TestFalse(*FString::Printf(TEXT("refused: %s"), Bad), FMantleApiClient::ParseResolvedAssets(Bad, Assets, Missing));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceTextureSlotPixelsTest,
	"Mantle.Runtime.PlaceMaterial.SlotPixels",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceTextureSlotPixelsTest::RunTest(const FString& Parameters)
{
	// An uploaded normal map with no role: green is flipped, the rest is left.
	{
		FMantleDecodedTexture Texture;
		Texture.Format = PF_B8G8R8A8;
		Texture.Role = EMantleTextureRole::Normal;
		FMantleTextureMip& Mip = Texture.Mips.AddDefaulted_GetRef();
		Mip.Width = 1;
		Mip.Height = 1;
		Mip.Bytes = { 10, 20, 30, 40 };
		TestTrue(TEXT("a BGRA8 normal map serves the slot"), FMantlePlaceMaterials::PrepareForSlot(EMantlePlaceTextureSlot::Normal, Texture));
		TestTrue(TEXT("green alone is flipped"), Mip.Bytes[0] == 10 && Mip.Bytes[1] == 235 && Mip.Bytes[2] == 30 && Mip.Bytes[3] == 40);
		FString Error;
		TestFalse(TEXT("it does not serve a data slot"), FMantlePlaceMaterials::PrepareForSlot(EMantlePlaceTextureSlot::Orm, Texture, &Error));
		TestFalse(TEXT("with a reason"), Error.IsEmpty());
	}
	// Endpoints 255 and 0 with every index 1: the block decodes to the second endpoint, except texel 0, whose index is 0.
	{
		const uint8 Block[8] = { 255, 0, 0x48, 0x92, 0x24, 0x49, 0x92, 0x24 };
		uint8 Values[16];
		FMantlePlaceMaterials::DecodeBC4Block(Block, Values);
		TestTrue(TEXT("BC4 indices are read three bits at a time"), Values[0] == 255 && Values[1] == 0 && Values[15] == 0);
	}
	// A BC4 ORM is expanded to gray. Equal endpoints and zero indices: every texel is 200.
	{
		FMantleDecodedTexture Texture;
		Texture.Format = PF_BC4;
		Texture.Role = EMantleTextureRole::Data;
		FMantleTextureMip& Mip = Texture.Mips.AddDefaulted_GetRef();
		Mip.Width = 2;
		Mip.Height = 2;
		Mip.Bytes = { 200, 200, 0, 0, 0, 0, 0, 0 };
		TestTrue(TEXT("a BC4 ORM serves the slot"), FMantlePlaceMaterials::PrepareForSlot(EMantlePlaceTextureSlot::Orm, Texture));
		TestTrue(TEXT("as BGRA8"), Texture.Format == PF_B8G8R8A8);
		if (TestEqual(TEXT("four texels"), Texture.Mips[0].Bytes.Num(), static_cast<int64>(16)))
		{
			const TArray64<uint8>& Bytes = Texture.Mips[0].Bytes;
			TestTrue(TEXT("gray, opaque"), Bytes[0] == 200 && Bytes[1] == 200 && Bytes[2] == 200 && Bytes[3] == 255 && Bytes[12] == 200);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
