// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceBuilder.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

// The decal masters: a PC keeps its own two, and a phone or a headset gets two that put the exposure in themselves, at full precision
// (tools/materials/create_device_decal_material.py says why).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleDecalMaterialTest, "Mantle.Place.DecalMaterials",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleDecalMaterialTest::RunTest(const FString& Parameters)
{
	using FMasters = FMantleDecalMaterials;
	TestEqual(TEXT("a PC's color decal"), FString(FMasters::PathFor(false, false)), FString(TEXT("/Game/Mantle/Materials/M_MantleDecal.M_MantleDecal")));
	TestEqual(TEXT("a PC's decal with bumps"), FString(FMasters::PathFor(true, false)),
		FString(TEXT("/Game/Mantle/Materials/M_MantleDecal_Normal.M_MantleDecal_Normal")));

	for (const bool bDevice : { false, true })
	{
		for (const bool bNormal : { false, true })
		{
			const FString Path = FMasters::PathFor(bNormal, bDevice);
			UMaterial* Master = LoadObject<UMaterial>(nullptr, *Path);
			if (!TestNotNull(*Path, Master))
			{
				continue;
			}
			TestTrue(*(Path + TEXT(" is a decal")), Master->MaterialDomain == MD_DeferredDecal);
			TestTrue(*(Path + TEXT(" is see-through where its picture is")), Master->BlendMode == BLEND_Translucent);

			UTexture* Texture = nullptr;
			float Opacity = 0.0f;
			TestTrue(*(Path + TEXT(" takes a picture")), Master->GetTextureParameterValue(FName(FMasters::BaseColorParameter), Texture));
			TestTrue(*(Path + TEXT(" takes an opacity")), Master->GetScalarParameterValue(FName(FMasters::OpacityParameter), Opacity));
			TestEqual(*(Path + TEXT(" is whole unless told otherwise")), Opacity, 1.0f);
			TestEqual(*(Path + TEXT(" takes a normal map")), Master->GetTextureParameterValue(FName(FMasters::NormalParameter), Texture), bNormal);

			const bool bExposed = Master->GetExpressions().ContainsByPredicate([](const UMaterialExpression* Expression)
			{
				const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expression);
				return Custom && Custom->Code.Contains(TEXT("PreExposure"));
			});
			TestEqual(*(Path + TEXT(" puts the exposure in itself")), bExposed, bDevice);
			TestEqual(*(Path + TEXT(" works at full precision")), Master->FloatPrecisionMode == EMaterialFloatPrecisionMode::MFPM_Full, bDevice);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
