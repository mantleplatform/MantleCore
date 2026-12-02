// Copyright Joshua Eger. All Rights Reserved.
#include "MantleClothingColor.h"
#include "MantleCosmeticPackage.h"

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// A rigid accessory (a hat) declares color areas in its item body as clothing does; a slot outside clothing
// and accessories (hair) still refuses them. Pure: no network, no assets.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleAccessoryColorItemTestPrivate
{
	FMantleCosmeticPackage CapPackage()
	{
		FMantleCosmeticPackage Package;
		Package.Class = EMantleCosmeticClass::Accessory;
		Package.Slot = TEXT("acc_hat");
		Package.Name = TEXT("Cap");
		Package.Description = TEXT("A cap.");
		Package.ThumbnailKey = TEXT("thumbnail");
		Package.MeshKey = TEXT("mesh");
		Package.WearOffer = TEXT("owner"); Package.PlaceOffer = TEXT("off");
		FMantleCosmeticMaterialRef& Ref = Package.Materials.AddDefaulted_GetRef();
		Ref.AlbedoKey = TEXT("albedo");
		Ref.ColorMaskKey = TEXT("mask");
		FMantleClothingColorRegion& Region = Ref.ColorRegions.AddDefaulted_GetRef();
		Region.Id = TEXT("main");
		Region.Label = TEXT("Main");
		Region.Channel = 0;
		Region.DefaultColor = FColor(0x30, 0x30, 0x30, 255);
		Region.ReferenceLuminance = 0.05f;
		return Package;
	}

	TMap<FString, FString> CapIds()
	{
		TMap<FString, FString> Ids;
		Ids.Add(TEXT("thumbnail"), TEXT("ast_u11111111111111111111111111111111"));
		Ids.Add(TEXT("mesh"), TEXT("ast_u22222222222222222222222222222222"));
		Ids.Add(TEXT("albedo"), TEXT("ast_u33333333333333333333333333333333"));
		Ids.Add(TEXT("mask"), TEXT("ast_u44444444444444444444444444444444"));
		return Ids;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAccessoryColorItemTest,
	"Mantle.ClothingColor.AccessoryItemDeclaresColors",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAccessoryColorItemTest::RunTest(const FString& Parameters)
{
	using namespace MantleAccessoryColorItemTestPrivate;
	FString Json, Error;
	const FMantleCosmeticPackage Cap = CapPackage();
	if (!TestTrue(TEXT("a cap with color areas makes its item"), Cap.MakeItemJson(CapIds(), Json, Error)))
	{
		AddError(Error);
		return false;
	}
	TSharedPtr<FJsonObject> Item;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Item);
	const TArray<TSharedPtr<FJsonValue>>* Materials = nullptr;
	const TSharedPtr<FJsonObject>* Colors = nullptr;
	const bool bHasColors = Item.IsValid() && Item->TryGetArrayField(TEXT("materials"), Materials) && Materials->Num() == 1
		&& (*Materials)[0]->AsObject()->TryGetObjectField(TEXT("colorCustomization"), Colors);
	if (TestTrue(TEXT("its material carries colorCustomization"), bHasColors))
	{
		TestEqual(TEXT("with its mask"), (*Colors)->GetStringField(TEXT("maskAssetId")), FString(TEXT("ast_u44444444444444444444444444444444")));
		TestEqual(TEXT("and its one region"), (*Colors)->GetArrayField(TEXT("regions")).Num(), 1);
		TestFalse(TEXT("an accessory still sends no normal map"), (*Materials)[0]->AsObject()->HasField(TEXT("normalAssetId")));
	}

	FMantleCosmeticPackage Hair = CapPackage();
	Hair.Class = EMantleCosmeticClass::Hair;
	Hair.Slot = TEXT("hair");
	TestFalse(TEXT("hair refuses color areas"), Hair.MakeItemJson(CapIds(), Json, Error));
	return true;
}


// #326 3b: a plain glowing garment writes emissiveAssetId and (when not 1) emissiveStrength; a recolourable section never does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleGarmentGlowItemTest,
	"Mantle.Editor.AvatarAtlas.GarmentGlowItem",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleGarmentGlowItemTest::RunTest(const FString& Parameters)
{
	using namespace MantleAccessoryColorItemTestPrivate;
	TMap<FString, FString> Ids = CapIds();
	Ids.Add(TEXT("glow"), TEXT("ast_u55555555555555555555555555555555"));

	FMantleCosmeticPackage Plain = CapPackage();
	Plain.Class = EMantleCosmeticClass::Garment;
	Plain.Slot = TEXT("top");
	Plain.Materials[0].ColorMaskKey.Reset();
	Plain.Materials[0].ColorRegions.Reset();
	Plain.Materials[0].EmissiveKey = TEXT("glow");
	Plain.Materials[0].EmissiveStrength = 2.5f;
	FString Json, Error;
	if (TestTrue(TEXT("a plain glowing garment makes its item"), Plain.MakeItemJson(Ids, Json, Error)))
	{
		TSharedPtr<FJsonObject> Item;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Item);
		const TArray<TSharedPtr<FJsonValue>>* Materials = nullptr;
		if (TestTrue(TEXT("with materials"), Item.IsValid() && Item->TryGetArrayField(TEXT("materials"), Materials) && Materials->Num() == 1))
		{
			const TSharedPtr<FJsonObject> Material = (*Materials)[0]->AsObject();
			TestEqual(TEXT("its glow is written"), Material->GetStringField(TEXT("emissiveAssetId")), FString(TEXT("ast_u55555555555555555555555555555555")));
			TestEqual(TEXT("with its strength"), Material->GetNumberField(TEXT("emissiveStrength")), 2.5);
		}
	}

	FMantleCosmeticPackage Dyeable = CapPackage();
	Dyeable.Class = EMantleCosmeticClass::Garment;
	Dyeable.Slot = TEXT("top");
	Dyeable.Materials[0].EmissiveKey = TEXT("glow");
	if (TestTrue(TEXT("a recolourable garment makes its item"), Dyeable.MakeItemJson(Ids, Json, Error)))
	{
		TSharedPtr<FJsonObject> Item;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Item);
		const TArray<TSharedPtr<FJsonValue>>* Materials = nullptr;
		if (TestTrue(TEXT("with materials"), Item.IsValid() && Item->TryGetArrayField(TEXT("materials"), Materials) && Materials->Num() == 1))
		{
			TestFalse(TEXT("but no glow"), (*Materials)[0]->AsObject()->HasField(TEXT("emissiveAssetId")));
			TestFalse(TEXT("and no strength"), (*Materials)[0]->AsObject()->HasField(TEXT("emissiveStrength")));
		}
	}
	return true;
}


#endif
