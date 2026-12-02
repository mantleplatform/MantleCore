// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarAtlasFixer.h"

#include "MantleCosmeticExport.h"

#include "Engine/EngineTypes.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "UObject/Package.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// A toon material (VRoid's MToon: unlit, all its color in emissive) bakes its emissive as the base color; a lit material with
// a real base color keeps it. Synthetic texels, no assets.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleBakeEmissiveColorTest,
	"Mantle.Editor.AvatarAtlas.EmissiveAsColor",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBakeEmissiveColorTest::RunTest(const FString& Parameters)
{
	const TArray<FColor> Skin = { FColor(240, 200, 180), FColor(230, 190, 170), FColor(120, 60, 40) };
	const TArray<FColor> Black = { FColor(0, 0, 0), FColor(1, 2, 0), FColor(0, 0, 3) };
	const TArray<FColor> Gray = { FColor(128, 128, 128), FColor(128, 128, 128), FColor(128, 128, 128) };
	const TArray<FColor> DarkFabric = { FColor(10, 10, 12), FColor(20, 18, 22), FColor(6, 6, 6) };
	const TArray<FColor> Glow = { FColor(0, 0, 0), FColor(0, 200, 255), FColor(0, 0, 0) };

	TestTrue(TEXT("an unlit toon material's emissive is its color"), FMantleAvatarAtlasFixer::BakesEmissiveAsColor(true, Gray, Skin));
	TestTrue(TEXT("a lit material with a black base color shows its emissive"), FMantleAvatarAtlasFixer::BakesEmissiveAsColor(false, Black, Skin));
	TestFalse(TEXT("a lit material with a real base color keeps it"), FMantleAvatarAtlasFixer::BakesEmissiveAsColor(false, Skin, Glow));
	TestFalse(TEXT("dark fabric with glowing trim keeps its fabric"), FMantleAvatarAtlasFixer::BakesEmissiveAsColor(false, DarkFabric, Glow));
	TestFalse(TEXT("an unlit material with no emissive keeps what it has"), FMantleAvatarAtlasFixer::BakesEmissiveAsColor(true, Gray, Black));
	TestFalse(TEXT("no emissive baked, nothing changes"), FMantleAvatarAtlasFixer::BakesEmissiveAsColor(true, Gray, TArray<FColor>()));
	return true;
}


// #326 3b: a lit material that glows keeps its base color and its emissive as an image of its own; one that does not glow has none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleBakeGlowTest,
	"Mantle.Editor.AvatarAtlas.Glow",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBakeGlowTest::RunTest(const FString& Parameters)
{
	const TArray<FColor> Dark = { FColor(0, 0, 0), FColor(1, 2, 0), FColor(0, 0, 4) };
	const TArray<FColor> Orange = { FColor(0, 0, 0), FColor(255, 120, 20), FColor(0, 0, 0) };
	TestFalse(TEXT("a black emissive is no glow"), FMantleAvatarAtlasFixer::HasGlow(Dark));
	TestFalse(TEXT("nothing baked is no glow"), FMantleAvatarAtlasFixer::HasGlow(TArray<FColor>()));
	TestTrue(TEXT("one lit texel is a glow"), FMantleAvatarAtlasFixer::HasGlow(Orange));

	// The baked material carries the glow as the Emissive texture parameter (and none when the bake had none).
	const int32 Size = 4;
	FMantleBakedTextures Textures;
	Textures.Size = Size;
	Textures.BaseColor.Init(FColor(200, 200, 200, 255), Size * Size);
	Textures.Normal.Init(FColor(128, 128, 255, 255), Size * Size);
	Textures.Orm.Init(FColor(255, 128, 0, 255), Size * Size);
	Textures.Emissive.Init(FColor(255, 120, 20, 255), Size * Size);
	TArray<UObject*> Made;
	FString Error;
	UMaterialInstanceConstant* Glowing = FMantleAvatarAtlasFixer::CreateBakedMaterial(TEXT("/Game/MantleAutomation/_GlowBakeTest"), TEXT("Glow"), Textures,
		EMantleAtlasBlend::Translucent, false, Made, Error);
	if (TestNotNull(TEXT("the glowing bake makes a material"), Glowing))
	{
		UTexture* Glow = nullptr;
		TestTrue(TEXT("the material has an Emissive texture"), Glowing->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(TEXT("Emissive"))), Glow) && Glow != nullptr);
		float Strength = 0.0f;
		TestTrue(TEXT("and an emissive strength of 1"), Glowing->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("EmissiveStrength"))), Strength) && FMath::IsNearlyEqual(Strength, 1.0f));
	}
	FMantleAvatarAtlasFixer::DiscardMade(Made);
	Textures.Emissive.Reset();
	Made.Reset();
	UMaterialInstanceConstant* Plain = FMantleAvatarAtlasFixer::CreateBakedMaterial(TEXT("/Game/MantleAutomation/_GlowBakeTest"), TEXT("Plain"), Textures,
		EMantleAtlasBlend::Opaque, false, Made, Error);
	if (TestNotNull(TEXT("the plain bake makes a material"), Plain))
	{
		// The parent may carry its own default Emissive texture: only an override of this instance counts.
		const bool bOverridden = Plain->TextureParameterValues.ContainsByPredicate([](const FTextureParameterValue& Value)
		{
			return Value.ParameterInfo.Name == TEXT("Emissive") && Value.ParameterValue != nullptr;
		});
		TestFalse(TEXT("a bake without a glow sets no Emissive texture"), bOverridden);
	}
	FMantleAvatarAtlasFixer::DiscardMade(Made);
	return true;
}


// #326 3b2: a creator's own glow, texture x grey tint, is read as it is (no bake); a coloured tint, or a computed glow, sends the
// section to the bake. A transient material graph, no assets.
namespace MantleGlowReadTestPrivate
{
	UTexture2D* MakeTexture(const FColor Color)
	{
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		TArray<FColor> Pixels;
		Pixels.Init(Color, 16);
		Texture->Source.Init(4, 4, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Texture->SRGB = true;
		Texture->UpdateResource();
		return Texture;
	}

	/** A material whose base color is one texture and whose glow is Glow x a tint (a constant or a colour). */
	UMaterial* MakeGlowMaterial(UTexture2D* Base, UTexture2D* Glow, const bool bColoredTint, const float Grey)
	{
		UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
		UMaterialEditorOnlyData* Inputs = Material->GetEditorOnlyData();
		UMaterialExpressionTextureSample* Color = NewObject<UMaterialExpressionTextureSample>(Material);
		Color->Texture = Base;
		Material->GetExpressionCollection().AddExpression(Color);
		Inputs->BaseColor.Connect(0, Color);
		UMaterialExpressionTextureSample* Light = NewObject<UMaterialExpressionTextureSample>(Material);
		Light->Texture = Glow;
		Material->GetExpressionCollection().AddExpression(Light);
		UMaterialExpressionMultiply* Product = NewObject<UMaterialExpressionMultiply>(Material);
		Product->A.Connect(0, Light);
		if (bColoredTint)
		{
			UMaterialExpressionConstant3Vector* Tint = NewObject<UMaterialExpressionConstant3Vector>(Material);
			Tint->Constant = FLinearColor(1.0f, 0.2f, 0.0f);
			Material->GetExpressionCollection().AddExpression(Tint);
			Product->B.Connect(0, Tint);
		}
		else
		{
			UMaterialExpressionConstant* Tint = NewObject<UMaterialExpressionConstant>(Material);
			Tint->R = Grey;
			Material->GetExpressionCollection().AddExpression(Tint);
			Product->B.Connect(0, Tint);
		}
		Material->GetExpressionCollection().AddExpression(Product);
		Inputs->EmissiveColor.Connect(0, Product);
		return Material;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleGlowReadTest,
	"Mantle.Editor.AvatarAtlas.GlowRead",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleGlowReadTest::RunTest(const FString& Parameters)
{
	using namespace MantleGlowReadTestPrivate;
	UTexture2D* Base = MakeTexture(FColor(200, 200, 200, 255));
	UTexture2D* Glow = MakeTexture(FColor(255, 120, 20, 255));

	UMaterial* Grey = MakeGlowMaterial(Base, Glow, false, 2.5f);
	const FMantleMaterialTextures Direct = FMantleCosmeticExport::ResolveMaterialTextures(Grey);
	TestTrue(TEXT("a texture x grey tint glow leaves the section plain (no bake)"), Direct.bPlain);
	TestTrue(TEXT("its glow texture is the creator's own"), Direct.Emissive == Glow);
	TestTrue(TEXT("the grey tint is the strength"), FMath::IsNearlyEqual(Direct.EmissiveStrength, 2.5f));
	TestEqual(TEXT("the path is direct"), Direct.EmissivePath, FString(TEXT("direct")));

	UMaterial* Coloured = MakeGlowMaterial(Base, Glow, true, 1.0f);
	const FMantleMaterialTextures Tinted = FMantleCosmeticExport::ResolveMaterialTextures(Coloured);
	TestFalse(TEXT("a coloured tint sends the section to the bake"), Tinted.bPlain);
	TestEqual(TEXT("the path is bake"), Tinted.EmissivePath, FString(TEXT("bake")));

	UMaterial* Off = MakeGlowMaterial(Base, Glow, false, 0.0f);
	const FMantleMaterialTextures None = FMantleCosmeticExport::ResolveMaterialTextures(Off);
	TestTrue(TEXT("a glow multiplied by nothing leaves the section plain"), None.bPlain);
	TestTrue(TEXT("and carries no glow"), None.Emissive == nullptr && None.EmissivePath.IsEmpty());
	return true;
}


// #167: the Hair shading model's Metallic pin is Scatter and its Normal pin the strand Tangent; the Eye model's Metallic is Curvature.
// Neither is baked as metal (or the hair turns near-black); a default lit material bakes both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleBakeShadingModelPinsTest,
	"Mantle.Editor.AvatarAtlas.HairShadingPins",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleBakeShadingModelPinsTest::RunTest(const FString& Parameters)
{
	const FMaterialShadingModelField Lit(MSM_DefaultLit);
	const FMaterialShadingModelField Hair(MSM_Hair);
	const FMaterialShadingModelField Eye(MSM_Eye);
	FMaterialShadingModelField Mixed(MSM_DefaultLit);
	Mixed.AddShadingModel(MSM_Hair);

	TestTrue(TEXT("a lit material bakes its metal"), FMantleAvatarAtlasFixer::BakesMetallic(Lit));
	TestTrue(TEXT("a lit material bakes its normal"), FMantleAvatarAtlasFixer::BakesNormal(Lit));
	TestFalse(TEXT("hair bakes metal 0 (its Metallic is Scatter)"), FMantleAvatarAtlasFixer::BakesMetallic(Hair));
	TestFalse(TEXT("hair bakes a flat normal (its Normal is the strand Tangent)"), FMantleAvatarAtlasFixer::BakesNormal(Hair));
	TestFalse(TEXT("an eye bakes metal 0 (its Metallic is Curvature)"), FMantleAvatarAtlasFixer::BakesMetallic(Eye));
	TestTrue(TEXT("an eye keeps its normal"), FMantleAvatarAtlasFixer::BakesNormal(Eye));
	TestFalse(TEXT("a material that may shade as hair bakes metal 0"), FMantleAvatarAtlasFixer::BakesMetallic(Mixed));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
