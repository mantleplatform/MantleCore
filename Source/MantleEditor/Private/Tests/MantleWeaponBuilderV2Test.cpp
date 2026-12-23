// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAssetCleanup.h"
#include "MantleWeaponBuilderExport.h"
#include "MantleWeaponBuilderKind.h"
#include "MantleWeaponBuilderLogic.h"
#include "MantleWeaponDocument.h"
#include "MantleWeaponRigidMesh.h"
#include "MantleWeaponSource.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Sound/SoundWave.h"
#include "UObject/UObjectIterator.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace MantleWeaponBuilderV2TestPrivate
{
	struct FIsolatedExport
	{
		FString Name = TEXT("WB840_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		FString PackageFolder() const { return TEXT("/Game/MantleWeapons/") + Name; }
		FString Folder() const { return FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("MantleWeapons") / Name); }
		~FIsolatedExport()
		{
			TArray<UObject*> Assets;
			for (TObjectIterator<UObject> It; It; ++It)
				if (It->IsAsset() && It->GetOutermost()->GetName().StartsWith(PackageFolder() + TEXT("/"))) Assets.Add(*It);
			FMantleAssetCleanup::MoveAside(Assets);
			const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("MantleWeapons")) + TEXT("/");
			const FString Target = Folder();
			if (Target.StartsWith(Base, ESearchCase::IgnoreCase) && Name.StartsWith(TEXT("WB840_")))
				IFileManager::Get().DeleteDirectory(*Target, false, true);
		}
	};

	UMantleWeaponSource* Source(EMantleWeaponHold Hold, const FString& Name, UStaticMesh* Model)
	{
		UMantleWeaponSource* Out = NewObject<UMantleWeaponSource>();
		Out->DisplayName = Name;
		Out->Hold = Hold;
		Out->Tuning = MantleWeaponBuilderLogic::DefaultTuning(Hold);
		Out->Model = Model;
		Out->bScaleOverridden = true;
		Out->FitScale = 1.f;
		return Out;
	}

	TMap<FName, FTransform> RequiredPoints(EMantleWeaponHold Hold)
	{
		TMap<FName, FTransform> Points;
		const auto& Info = FMantleWeaponDocument::GetHoldInfo(MantleWeaponBuilderLogic::ToDocHold(Hold));
		int32 Index = 0;
		for (auto Socket : Info.Sockets)
			Points.Add(MantleWeaponBuilderLogic::SocketRole(Socket), FTransform(FQuat::Identity, FVector(++Index * 10.0, 0.0, 0.0)));
		if (Info.bTwoHanded && Info.OptionalSockets.Contains(EMantleWeaponDocSocket::GripL))
			Points.Add(MantleWeaponBuilderLogic::SocketRole(EMantleWeaponDocSocket::GripL), FTransform(FQuat::Identity, FVector(++Index * 10.0, 0.0, 0.0)));
		return Points;
	}

	bool Read(const FIsolatedExport& Fixture, FMantleWeaponDesc& Desc, FString& Error)
	{
		FString Json;
		return FFileHelper::LoadFileToString(Json, *(Fixture.Folder() / (Fixture.Name + TEXT(".weapon.json")))) && FMantleWeaponDocument::Parse(Json, Desc, Error);
	}

	USkeletalMesh* Mesh(const FIsolatedExport& Fixture)
	{
		return LoadObject<USkeletalMesh>(nullptr, *(Fixture.PackageFolder() / (TEXT("SKM_") + Fixture.Name + TEXT(".SKM_") + Fixture.Name)));
	}

	int32 Triangles(USkeletalMesh& Mesh)
	{
		int32 Count = 0;
		if (const auto* Data = Mesh.GetResourceForRendering())
			if (!Data->LODRenderData.IsEmpty()) for (const auto& Section : Data->LODRenderData[0].RenderSections) Count += Section.NumTriangles;
		return Count;
	}

	int32 InputTriangles(UStaticMesh& Mesh)
	{
		const FMeshDescription* Geometry = Mesh.GetMeshDescription(0);
		return Geometry ? Geometry->Triangles().Num() : 0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2AllHoldsTest, "Mantle.Editor.WeaponBuilderV2.ExportEveryHold", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2AllHoldsTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("fixture cube"), Cube)) return false;
	for (uint8 Index = 0; Index < static_cast<uint8>(EMantleWeaponDocHold::Count); ++Index)
	{
		FIsolatedExport Fixture;
		const auto Hold = static_cast<EMantleWeaponHold>(Index);
		UMantleWeaponSource* Input = Source(Hold, Fixture.Name, Cube);
		TArray<FText> Messages;
		const bool bExported = FMantleWeaponBuilderExport::Export(*Input, Messages);
		if (!TestTrue(*FString::Printf(TEXT("%s actual export"), FMantleWeaponDocument::HoldName(MantleWeaponBuilderLogic::ToDocHold(Hold))), bExported))
		{
			for (const auto& Message : Messages) AddError(Message.ToString());
			continue;
		}
		FMantleWeaponDesc Desc;
		FString Error;
		if (!TestTrue(TEXT("saved v2 parses"), Read(Fixture, Desc, Error))) { AddError(Error); continue; }
		TestTrue(TEXT("hold preserved"), Desc.GetHold() == MantleWeaponBuilderLogic::ToDocHold(Hold));
		const auto& Info = FMantleWeaponDocument::GetHoldInfo(Desc.GetHold());
		TestTrue(TEXT("default delivery is the hold's"), Desc.GetDelivery() == MantleWeaponBuilderLogic::UsualDelivery(Desc.GetHold()));
		TestTrue(TEXT("default resource is the hold's"), Desc.GetResource() == Info.Resources[0]);
		TArray<FMantleWeaponDocError> ValidationErrors;
		TestTrue(TEXT("document round trips exactly"), FMantleWeaponDocument::Validate(Desc, ValidationErrors));
		USkeletalMesh* Built = Mesh(Fixture);
		if (!TestNotNull(TEXT("saved generated rigid mesh"), Built)) continue;
		const auto Sockets = FMantleWeaponRigidMesh::ReadSocketsInMeshSpace(Built);
		for (auto Socket : Info.Sockets)
		{
			TestTrue(TEXT("required document socket"), Desc.Socket(Socket).bSet);
			TestTrue(TEXT("required saved mesh socket"), Sockets.Contains(MantleWeaponBuilderLogic::SocketRole(Socket)));
		}
		TestTrue(TEXT("LOD0 contains geometry"), Triangles(*Built) > 0);
		if (Hold == EMantleWeaponHold::Bow) TestTrue(TEXT("bow draw required"), Desc.Charge.bSet && Desc.Charge.Value.bRequired.Value);
		if (Hold == EMantleWeaponHold::Shield) TestTrue(TEXT("shield block required"), Desc.Block.bSet && Desc.Block.Value.bEnabled.Value);
		if (Desc.Block.bSet) TestEqual(TEXT("the stun time exports (default 1.5 s)"), Desc.Block.Value.StunSeconds, 1.5);
		if (Hold == EMantleWeaponHold::Staff)
		{
			// A staff casts the held beam by default and carries its charges.
			TestTrue(TEXT("staff: the held beam"), Desc.GetDelivery() == EMantleWeaponDocDelivery::Beam && Desc.Beam.bSet);
			TestTrue(TEXT("staff: the charges"), Desc.Charges.bSet && Desc.Charges.Value.Count == 3 && FMath::IsNearlyEqual(Desc.Charges.Value.RefillSeconds, 4.0));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2CombinationsTest, "Mantle.Editor.WeaponBuilderV2.DeliveryAndModifiers", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2CombinationsTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	for (uint8 Index = 0; Index < static_cast<uint8>(EMantleWeaponDocHold::Count); ++Index)
	{
		const auto Hold = static_cast<EMantleWeaponHold>(Index);
		const auto& Info = FMantleWeaponDocument::GetHoldInfo(MantleWeaponBuilderLogic::ToDocHold(Hold));
		for (auto Delivery : Info.Deliveries)
		{
			UMantleWeaponSource* Input = Source(Hold, TEXT("Combination"), nullptr);
			Input->Delivery = static_cast<EMantleWeaponSourceDelivery>(static_cast<uint8>(Delivery) + 1);
			if (Info.Charge != EMantleWeaponDocChargeRule::None) { Input->Charge.bEnabled = true; Input->Charge.Seconds = 1.25f; Input->Charge.bCancelable = false; }
			if (Info.bHasEffects && Delivery != EMantleWeaponDocDelivery::Sweep) { Input->bOverrideStyle = true; Input->Style = EMantleWeaponSourceStyle::Pistol; }
			FMantleWeaponDesc Desc;
			TArray<FText> Messages;
			const bool bBuilt = FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
			// Every delivery a hold's table lists is offered (the staff's flying spell too).
			TestTrue(TEXT("the panel offers every delivery the hold lists"), MantleWeaponBuilderLogic::IsDeliveryOffered(MantleWeaponBuilderLogic::ToDocHold(Hold), Delivery));
			if (!TestTrue(TEXT("allowed delivery/modifier combination"), bBuilt)) for (const auto& Message : Messages) AddError(Message.ToString());
			if (bBuilt && Delivery == EMantleWeaponDocDelivery::Beam) TestEqual(TEXT("beam tick rate"), Desc.Beam.Value.TickRate.Value, 10.0);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2EquipStylesTest, "Mantle.Editor.WeaponBuilderV2.EquipStylesExportAndValidate", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2EquipStylesTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("equip style fixture cube"), Cube)) return false;

	auto ExportAndRead = [this, Cube](EMantleWeaponHold Hold, FName Style, const FString& Expected, const TCHAR* Label)
	{
		FIsolatedExport Fixture;
		UMantleWeaponSource* Input = Source(Hold, Fixture.Name, Cube);
		Input->EquipStyle = Style;
		TArray<FText> Messages;
		if (!TestTrue(*FString::Printf(TEXT("%s exports"), Label), FMantleWeaponBuilderExport::Export(*Input, Messages)))
		{
			for (const FText& Message : Messages) AddError(Message.ToString());
			return;
		}
		FMantleWeaponDesc Desc;
		FString Error;
		if (!TestTrue(*FString::Printf(TEXT("%s saved document parses"), Label), Read(Fixture, Desc, Error)))
		{
			AddError(Error);
			return;
		}
		if (Expected.IsEmpty())
		{
			TestFalse(*FString::Printf(TEXT("%s leaves the first hold style as default"), Label), Desc.EquipStyle.bSet);
		}
		else
		{
			TestTrue(*FString::Printf(TEXT("%s writes an explicit style"), Label), Desc.EquipStyle.bSet);
			TestEqual(*FString::Printf(TEXT("%s keeps its style id"), Label), Desc.EquipStyle.Value, Expected);
		}
	};

	ExportAndRead(EMantleWeaponHold::Melee1h, FName(TEXT("hip")), TEXT("hip"), TEXT("SwordShield hip draw"));
	ExportAndRead(EMantleWeaponHold::Melee1h, FName(TEXT("back")), TEXT("back"), TEXT("SwordShield back draw"));
	ExportAndRead(EMantleWeaponHold::Melee1h, FName(TEXT("overhead")), TEXT("overhead"), TEXT("SwordShield overhead flourish"));
	ExportAndRead(EMantleWeaponHold::Spear, FName(TEXT("back")), TEXT("back"), TEXT("SpearShield back draw"));
	ExportAndRead(EMantleWeaponHold::Bow, FName(TEXT("back")), TEXT("back"), TEXT("Bow back draw"));
	ExportAndRead(EMantleWeaponHold::Bow, FName(TEXT("bow_equip_01")), TEXT("bow_equip_01"), TEXT("Bow Equip 01"));
	ExportAndRead(EMantleWeaponHold::Bow, FName(TEXT("bow_equip_02")), TEXT("bow_equip_02"), TEXT("Bow Equip 02"));
	ExportAndRead(EMantleWeaponHold::Bow, FName(TEXT("bow_equip_03")), TEXT("bow_equip_03"), TEXT("Bow Equip 03"));
	ExportAndRead(EMantleWeaponHold::Bow, FName(TEXT("bow_equip_04")), TEXT("bow_equip_04"), TEXT("Bow Equip 04"));
	ExportAndRead(EMantleWeaponHold::Melee1h, NAME_None, TEXT(""), TEXT("SwordShield default"));
	ExportAndRead(EMantleWeaponHold::Bow, NAME_None, TEXT(""), TEXT("Bow default"));

	UMantleWeaponSource* InvalidSpear = Source(EMantleWeaponHold::Spear, TEXT("InvalidSpearStyle"), Cube);
	InvalidSpear->EquipStyle = TEXT("hip");
	FMantleWeaponDesc Refused;
	TArray<FText> Messages;
	TestFalse(TEXT("Spear rejects a SwordShield-only hip style"), FMantleWeaponBuilderExport::BuildDocument(
		*InvalidSpear, RequiredPoints(EMantleWeaponHold::Spear), TEXT("Spear"), Refused, Messages));
	TestTrue(TEXT("the hold-specific refusal explains the invalid choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("does not offer"));
	}));
	return true;
}

// Round 2: the dodge style a creator picks is written as dodgeStyle where the hold has more than one dodge, and refused on a hold without
// that style; none picked writes nothing (the hold's default).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2DodgeStyleTest, "Mantle.Editor.WeaponBuilderV2.DodgeStyle", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2DodgeStyleTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](EMantleWeaponHold Hold, FName Style, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("DodgeStyle"), nullptr);
		Input->DodgeStyle = Style;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a shield with the crouched dodge builds"), Build(EMantleWeaponHold::Shield, TEXT("crouched"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes it"), Desc.DodgeStyle.bSet && Desc.DodgeStyle.Value == TEXT("crouched"));
	}
	if (TestTrue(TEXT("knuckles with the sidestep build"), Build(EMantleWeaponHold::Unarmed, TEXT("sidestep"), Desc, Messages)))
	{
		TestTrue(TEXT("and write it"), Desc.DodgeStyle.bSet && Desc.DodgeStyle.Value == TEXT("sidestep"));
	}
	if (TestTrue(TEXT("a shield with no dodge picked builds"), Build(EMantleWeaponHold::Shield, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the hold's default"), Desc.DodgeStyle.bSet);
	}
	TestFalse(TEXT("knuckles refuse the shield's upright dodge"), Build(EMantleWeaponHold::Unarmed, TEXT("upright"), Desc, Messages));
	TestFalse(TEXT("a bow, with one dodge, refuses any"), Build(EMantleWeaponHold::Bow, TEXT("dash"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("does not offer"));
	}));
	return true;
}

// Round 4 step 5: the stance a creator picks is written as stance where the hold has more than one built stance (a spear: ready or shoulder), and
// refused on a hold without it; none picked writes nothing (the hold's first). Step 6 built the longsword, a two-handed sword's second stance, and
// step 8 the Battle Mage, a staff's: in it the export writes no tap or hold look (the panel drops them) and the staff melee row is hidden.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2StanceTest, "Mantle.Editor.WeaponBuilderV2.Stance", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2StanceTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](EMantleWeaponHold Hold, FName Stance, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("Stance"), nullptr);
		Input->Stance = Stance;
		// What the panel does when the stance is picked: the styles and looks the new stance does not offer are dropped (a Battle Mage's
		// staff is switched from a lone beam to spells).
		MantleWeaponBuilderLogic::DropInvalidStyles(*Input);
		MantleWeaponBuilderLogic::DropInvalidLooks(*Input);
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	TestEqual(TEXT("a spear is offered ready and shoulder"), FString::Join(MantleWeaponBuilderLogic::OfferedStances(EMantleWeaponHold::Spear), TEXT(",")), FString(TEXT("ready,shoulder")));
	TestEqual(TEXT("a two-handed sword is offered the greatsword and the longsword"), FString::Join(MantleWeaponBuilderLogic::OfferedStances(EMantleWeaponHold::Melee2h), TEXT(",")),
		FString(TEXT("greatsword,longsword")));
	TestEqual(TEXT("a staff is offered the wizard and the Battle Mage"), FString::Join(MantleWeaponBuilderLogic::OfferedStances(EMantleWeaponHold::Staff), TEXT(",")),
		FString(TEXT("wizard,battleMage")));
	TestEqual(TEXT("a sword is offered none"), MantleWeaponBuilderLogic::OfferedStances(EMantleWeaponHold::Melee1h).Num(), 0);
	if (TestTrue(TEXT("a spear on the shoulder builds"), Build(EMantleWeaponHold::Spear, TEXT("shoulder"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes it"), Desc.Stance.bSet && Desc.Stance.Value == TEXT("shoulder"));
		FMantleWeaponDesc Again;
		FString Error;
		if (TestTrue(TEXT("the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error)))
		{
			TestTrue(TEXT("with the same stance"), Again.Stance.bSet && Again.Stance.Value == TEXT("shoulder"));
		}
	}
	if (TestTrue(TEXT("a spear held ready builds"), Build(EMantleWeaponHold::Spear, TEXT("ready"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes it"), Desc.Stance.bSet && Desc.Stance.Value == TEXT("ready"));
	}
	if (TestTrue(TEXT("a spear with no stance picked builds"), Build(EMantleWeaponHold::Spear, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the hold's default"), Desc.Stance.bSet);
	}
	if (TestTrue(TEXT("a two-handed sword in the longsword stance builds"), Build(EMantleWeaponHold::Melee2h, TEXT("longsword"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes it"), Desc.Stance.bSet && Desc.Stance.Value == TEXT("longsword"));
	}
	if (TestTrue(TEXT("a staff in the Battle Mage stance builds"), Build(EMantleWeaponHold::Staff, TEXT("battleMage"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes it"), Desc.Stance.bSet && Desc.Stance.Value == TEXT("battleMage"));
		TestFalse(TEXT("with no tap or hold look"), Desc.TapLook.bSet || Desc.HoldLook.bSet);
	}
	{
		// The Battle Mage drops the looks a wizard picked, and the panel hides them and the staff melee row (its melee is always on).
		UMantleWeaponSource* Mage = Source(EMantleWeaponHold::Staff, TEXT("Stance"), nullptr);
		Mage->TapLook = TEXT("handFireball");
		Mage->HoldLook = TEXT("chargedBlast");
		Mage->Charge.bEnabled = true;
		TestFalse(TEXT("a wizard is no Battle Mage"), MantleWeaponBuilderLogic::IsBattleMage(*Mage));
		Mage->Stance = TEXT("battleMage");
		TestTrue(TEXT("the Battle Mage stance is the Battle Mage"), MantleWeaponBuilderLogic::IsBattleMage(*Mage));
		MantleWeaponBuilderLogic::DropInvalidLooks(*Mage);
		TestTrue(TEXT("its looks are dropped"), Mage->TapLook.IsNone() && Mage->HoldLook.IsNone());
		TestFalse(TEXT("and its charge (it never charges)"), Mage->Charge.bEnabled);
		// A staff's default is the lone beam, which a Battle Mage never channels: picking the stance switches it to spells.
		TestTrue(TEXT("a beam-only staff is switched to spells"), Mage->Delivery == EMantleWeaponSourceDelivery::Projectile
			&& MantleWeaponBuilderLogic::DeliveryOf(*Mage) == EMantleWeaponDocDelivery::Projectile);
		if (TestTrue(TEXT("so it builds"), FMantleWeaponBuilderExport::BuildDocument(*Mage, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages)))
		{
			TestFalse(TEXT("with no charge"), Desc.Charge.bSet);
		}
	}
	{
		// A beam with spells beside it casts spells, so a Battle Mage keeps it (the reader takes it).
		UMantleWeaponSource* Both = Source(EMantleWeaponHold::Staff, TEXT("Stance"), nullptr);
		Both->Delivery = EMantleWeaponSourceDelivery::Beam;
		Both->bSpellsBesideBeam = true;
		Both->Stance = TEXT("battleMage");
		MantleWeaponBuilderLogic::DropInvalidLooks(*Both);
		TestTrue(TEXT("a beam with spells beside it stays as it is"), Both->Delivery == EMantleWeaponSourceDelivery::Beam);
		TestTrue(TEXT("and builds"), FMantleWeaponBuilderExport::BuildDocument(*Both, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages));
	}
	TestFalse(TEXT("a two-handed sword refuses the Battle Mage"), Build(EMantleWeaponHold::Melee2h, TEXT("battleMage"), Desc, Messages));
	TestFalse(TEXT("a sword refuses the shoulder"), Build(EMantleWeaponHold::Melee1h, TEXT("shoulder"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("does not offer"));
	}));
	return true;
}

// Round 4 step 6: a two-handed sword's dodge and draw are the longsword's (x-withStance): the panel offers them, and the export writes them, only in
// that stance, and a stance change drops a pick the new stance does not offer. A greatsword has one dodge and one draw.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2LongswordTest, "Mantle.Editor.WeaponBuilderV2.Longsword", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2LongswordTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](FName Stance, FName Dodge, FName Equip, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Melee2h, TEXT("Longsword"), nullptr);
		Input->Stance = Stance;
		Input->DodgeStyle = Dodge;
		Input->EquipStyle = Equip;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Melee2h), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;

	// What the panel offers: nothing until the stance is the longsword's; the hold's other styles are never tied to a stance.
	UMantleWeaponSource* Panel = Source(EMantleWeaponHold::Melee2h, TEXT("LongswordPanel"), nullptr);
	TestEqual(TEXT("a greatsword is offered no dodge"), MantleWeaponBuilderLogic::OfferedDodgeStyles(*Panel).Num(), 0);
	TestEqual(TEXT("and no draw"), MantleWeaponBuilderLogic::OfferedEquipStyles(*Panel).Num(), 0);
	Panel->Stance = TEXT("longsword");
	TestEqual(TEXT("a longsword is offered three dodges"), FString::Join(MantleWeaponBuilderLogic::OfferedDodgeStyles(*Panel), TEXT(",")), FString(TEXT("upright,crouched,dash")));
	TestEqual(TEXT("and two draws"), FString::Join(MantleWeaponBuilderLogic::OfferedEquipStyles(*Panel), TEXT(",")), FString(TEXT("back,hip")));
	Panel->Stance = TEXT("greatsword");
	TestEqual(TEXT("a greatsword stance picked is offered no dodge"), MantleWeaponBuilderLogic::OfferedDodgeStyles(*Panel).Num(), 0);
	UMantleWeaponSource* Shield = Source(EMantleWeaponHold::Shield, TEXT("LongswordShield"), nullptr);
	TestEqual(TEXT("a shield is still offered its three dodges whatever its stance"), MantleWeaponBuilderLogic::OfferedDodgeStyles(*Shield).Num(), 3);
	UMantleWeaponSource* Sword = Source(EMantleWeaponHold::Melee1h, TEXT("LongswordSword"), nullptr);
	TestEqual(TEXT("and a sword its three draws"), MantleWeaponBuilderLogic::OfferedEquipStyles(*Sword).Num(), 3);

	// Changing the stance drops a pick the new stance does not offer, and keeps one it does.
	Panel->Stance = TEXT("longsword");
	Panel->DodgeStyle = TEXT("dash");
	Panel->EquipStyle = TEXT("hip");
	MantleWeaponBuilderLogic::DropInvalidStyles(*Panel);
	TestTrue(TEXT("the longsword keeps its dodge and draw"), Panel->DodgeStyle == FName(TEXT("dash")) && Panel->EquipStyle == FName(TEXT("hip")));
	Panel->Stance = NAME_None;
	MantleWeaponBuilderLogic::DropInvalidStyles(*Panel);
	TestTrue(TEXT("back in the greatsword it keeps neither"), Panel->DodgeStyle.IsNone() && Panel->EquipStyle.IsNone());

	// What the export writes.
	if (TestTrue(TEXT("a longsword with the crouched dodge and the hip draw builds"), Build(TEXT("longsword"), TEXT("crouched"), TEXT("hip"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes the stance, the dodge and the draw"), Desc.Stance.bSet && Desc.Stance.Value == TEXT("longsword")
			&& Desc.DodgeStyle.bSet && Desc.DodgeStyle.Value == TEXT("crouched") && Desc.EquipStyle.bSet && Desc.EquipStyle.Value == TEXT("hip"));
		FMantleWeaponDesc Again;
		FString Error;
		TestTrue(TEXT("the document reads again (the reader's rules accept it)"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
	}
	if (TestTrue(TEXT("a longsword with none picked builds"), Build(TEXT("longsword"), NAME_None, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the dodge and the draw to the hold's defaults"), Desc.DodgeStyle.bSet || Desc.EquipStyle.bSet);
	}
	TestFalse(TEXT("a greatsword refuses a dodge"), Build(NAME_None, TEXT("dash"), NAME_None, Desc, Messages));
	TestFalse(TEXT("a greatsword in its own stance refuses a draw"), Build(TEXT("greatsword"), NAME_None, TEXT("hip"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("does not offer"));
	}));
	TestFalse(TEXT("a longsword refuses the fists' sidestep"), Build(TEXT("longsword"), TEXT("sidestep"), NAME_None, Desc, Messages));
	return true;
}

// Round 3: the combo a creator picks is written as comboSet where the hold has more than one, and refused on a hold without that combo;
// none picked writes nothing (the hold's default).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2ComboSetTest, "Mantle.Editor.WeaponBuilderV2.ComboSet", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2ComboSetTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](EMantleWeaponHold Hold, FName Set, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("ComboSet"), nullptr);
		Input->ComboSet = Set;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a sword with the spin combo builds"), Build(EMantleWeaponHold::Melee1h, TEXT("spin"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes it"), Desc.ComboSet.bSet && Desc.ComboSet.Value == TEXT("spin"));
	}
	if (TestTrue(TEXT("knuckles with the jab and cross build"), Build(EMantleWeaponHold::Unarmed, TEXT("jab_cross"), Desc, Messages)))
	{
		TestTrue(TEXT("and write it"), Desc.ComboSet.bSet && Desc.ComboSet.Value == TEXT("jab_cross"));
	}
	if (TestTrue(TEXT("a spear with the lunge builds"), Build(EMantleWeaponHold::Spear, TEXT("lunge"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes it"), Desc.ComboSet.bSet && Desc.ComboSet.Value == TEXT("lunge"));
	}
	if (TestTrue(TEXT("a sword with no combo picked builds"), Build(EMantleWeaponHold::Melee1h, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the hold's default"), Desc.ComboSet.bSet);
	}
	TestFalse(TEXT("knuckles refuse the sword's spin"), Build(EMantleWeaponHold::Unarmed, TEXT("spin"), Desc, Messages));
	TestFalse(TEXT("a bow, with one combo, refuses any"), Build(EMantleWeaponHold::Bow, TEXT("quick"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("does not offer"));
	}));
	return true;
}

// Round 3: the quiver a creator picks is written as quiver on a bow, and refused on a hold without one; none picked writes nothing (back, the
// hold's default).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2QuiverTest, "Mantle.Editor.WeaponBuilderV2.Quiver", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2QuiverTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](EMantleWeaponHold Hold, FName Position, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("Quiver"), nullptr);
		Input->Quiver = Position;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	for (const TCHAR* Position : { TEXT("back"), TEXT("hip"), TEXT("side") })
	{
		if (TestTrue(*FString::Printf(TEXT("a bow with the %s quiver builds"), Position), Build(EMantleWeaponHold::Bow, Position, Desc, Messages)))
		{
			TestTrue(*FString::Printf(TEXT("and writes %s"), Position), Desc.Quiver.bSet && Desc.Quiver.Value == Position);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
			TestTrue(TEXT("with the same quiver"), Again.Quiver.bSet && Again.Quiver.Value == Position);
		}
	}
	if (TestTrue(TEXT("a bow with no quiver picked builds"), Build(EMantleWeaponHold::Bow, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the hold's default"), Desc.Quiver.bSet);
	}
	TestFalse(TEXT("a bow refuses a quiver it does not offer"), Build(EMantleWeaponHold::Bow, TEXT("head"), Desc, Messages));
	TestFalse(TEXT("a sword has no quiver to place"), Build(EMantleWeaponHold::Melee1h, TEXT("hip"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("no hip quiver"));
	}));
	return true;
}

// Round 3: the shooting style a creator picks is written as style on a bow, and refused on a hold with one way to hold it; none picked writes
// nothing (a, the hold's default).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2ShootingStyleTest, "Mantle.Editor.WeaponBuilderV2.ShootingStyle", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2ShootingStyleTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](EMantleWeaponHold Hold, FName Style, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("ShootingStyle"), nullptr);
		Input->ShootingStyle = Style;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	for (const TCHAR* Style : { TEXT("a"), TEXT("c") })
	{
		if (TestTrue(*FString::Printf(TEXT("a bow in style %s builds"), Style), Build(EMantleWeaponHold::Bow, Style, Desc, Messages)))
		{
			TestTrue(*FString::Printf(TEXT("and writes %s"), Style), Desc.ShootingStyle.bSet && Desc.ShootingStyle.Value == Style);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
			TestTrue(TEXT("with the same style"), Again.ShootingStyle.bSet && Again.ShootingStyle.Value == Style);
		}
	}
	if (TestTrue(TEXT("a bow with no style picked builds"), Build(EMantleWeaponHold::Bow, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the hold's default"), Desc.ShootingStyle.bSet);
	}
	TestFalse(TEXT("a bow refuses style b (not built)"), Build(EMantleWeaponHold::Bow, TEXT("b"), Desc, Messages));
	TestFalse(TEXT("a sword has one way to hold it"), Build(EMantleWeaponHold::Melee1h, TEXT("c"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("no shooting style c"));
	}));
	return true;
}

// Round 4 step 2: the tap look a creator picks is written as tapLook on a staff that throws spells, and refused on a hold with one way to tap;
// none picked writes nothing (the bolt). A staff with only a beam casts no spell, so the document reader refuses a tap look there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2TapLookTest, "Mantle.Editor.WeaponBuilderV2.TapLook", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2TapLookTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](EMantleWeaponHold Hold, FName Look, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("TapLook"), nullptr);
		if (Hold == EMantleWeaponHold::Staff)
		{
			Input->Delivery = EMantleWeaponSourceDelivery::Projectile;
		}
		Input->TapLook = Look;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	for (const TCHAR* Look : { TEXT("bolt"), TEXT("handFireball"), TEXT("aimedShock") })
	{
		if (TestTrue(*FString::Printf(TEXT("a spell staff with the %s tap builds"), Look), Build(EMantleWeaponHold::Staff, Look, Desc, Messages)))
		{
			TestTrue(*FString::Printf(TEXT("and writes %s"), Look), Desc.TapLook.bSet && Desc.TapLook.Value == Look);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
			TestTrue(TEXT("with the same look"), Again.TapLook.bSet && Again.TapLook.Value == Look);
		}
	}
	if (TestTrue(TEXT("a staff with no tap look picked builds"), Build(EMantleWeaponHold::Staff, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the default"), Desc.TapLook.bSet);
	}
	TestFalse(TEXT("a staff refuses a tap look it does not offer"), Build(EMantleWeaponHold::Staff, TEXT("thunderclap"), Desc, Messages));
	TestFalse(TEXT("a sword has no tap look"), Build(EMantleWeaponHold::Melee1h, TEXT("bolt"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("no tap look bolt"));
	}));
	// A staff with only a beam: the builder hides the look, and the reader refuses one that got through.
	UMantleWeaponSource* BeamOnly = Source(EMantleWeaponHold::Staff, TEXT("BeamOnlyTap"), nullptr);
	BeamOnly->Delivery = EMantleWeaponSourceDelivery::Beam;
	BeamOnly->TapLook = TEXT("handFireball");
	TestFalse(TEXT("a beam-only staff casts no spell for a tap look"), MantleWeaponBuilderLogic::StaffCastsSpells(*BeamOnly));
	if (FMantleWeaponBuilderExport::BuildDocument(*BeamOnly, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages))
	{
		TArray<FMantleWeaponDocError> Errors;
		TestFalse(TEXT("and the reader refuses it"), FMantleWeaponDocument::Validate(Desc, Errors));
	}
	MantleWeaponBuilderLogic::DropInvalidLooks(*BeamOnly);
	TestTrue(TEXT("the builder clears a tap look the staff no longer offers"), BeamOnly->TapLook.IsNone());
	BeamOnly->bSpellsBesideBeam = true;
	BeamOnly->TapLook = TEXT("aimedShock");
	MantleWeaponBuilderLogic::DropInvalidLooks(*BeamOnly);
	TestTrue(TEXT("and keeps one it does (spells beside the beam)"), BeamOnly->TapLook == FName(TEXT("aimedShock")));
	return true;
}

// Round 4 step 2: the hold look is written as holdLook on a staff. The panel offers the beam looks (step 3: beam, groundChannel, whirlBeam) only
// with a beam and the charge looks only with a charged attack on (and spells to charge); a look that stops being offered is cleared; the reader
// takes what the builder writes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2HoldLookTest, "Mantle.Editor.WeaponBuilderV2.HoldLook", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2HoldLookTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Staff = [](EMantleWeaponSourceDelivery Delivery, bool bSpellsBesideBeam, bool bCharge, FName Look)
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("HoldLook"), nullptr);
		Input->Delivery = Delivery;
		Input->bSpellsBesideBeam = bSpellsBesideBeam;
		Input->Charge.bEnabled = bCharge;
		Input->HoldLook = Look;
		return Input;
	};
	const auto Offered = [](const UMantleWeaponSource& Input) { return FString::Join(MantleWeaponBuilderLogic::OfferedHoldLooks(Input), TEXT(",")); };
	// What the panel offers.
	TestEqual(TEXT("spells with a charge: the charge looks, no beam"), Offered(*Staff(EMantleWeaponSourceDelivery::Projectile, false, true, NAME_None)),
		FString(TEXT("chargedBlast,handFireballHeld,skyCall,whirlCharge")));
	TestEqual(TEXT("spells without a charge: nothing to hold for"), Offered(*Staff(EMantleWeaponSourceDelivery::Projectile, false, false, NAME_None)), FString());
	TestEqual(TEXT("a beam with spells and a charge: all"), Offered(*Staff(EMantleWeaponSourceDelivery::Beam, true, true, NAME_None)),
		FString(TEXT("beam,chargedBlast,handFireballHeld,skyCall,groundChannel,whirlCharge,whirlBeam")));
	TestEqual(TEXT("a beam with spells, no charge: the beam looks"), Offered(*Staff(EMantleWeaponSourceDelivery::Beam, true, false, NAME_None)),
		FString(TEXT("beam,groundChannel,whirlBeam")));
	TestEqual(TEXT("a beam alone, charge or not: the beam looks"), Offered(*Staff(EMantleWeaponSourceDelivery::Beam, false, true, NAME_None)),
		FString(TEXT("beam,groundChannel,whirlBeam")));
	TestEqual(TEXT("a sword offers none"), Offered(*Source(EMantleWeaponHold::Melee1h, TEXT("Sword"), nullptr)), FString());

	// A look that stops being offered is cleared.
	UMantleWeaponSource* Spells = Staff(EMantleWeaponSourceDelivery::Projectile, false, true, TEXT("skyCall"));
	MantleWeaponBuilderLogic::DropInvalidLooks(*Spells);
	TestTrue(TEXT("a charge look stays while the charge is on"), Spells->HoldLook == FName(TEXT("skyCall")));
	Spells->Charge.bEnabled = false;
	MantleWeaponBuilderLogic::DropInvalidLooks(*Spells);
	TestTrue(TEXT("and goes when the charge goes"), Spells->HoldLook.IsNone());
	UMantleWeaponSource* Both = Staff(EMantleWeaponSourceDelivery::Beam, true, true, TEXT("beam"));
	Both->DisplayName = TEXT("Both");
	Both->Delivery = EMantleWeaponSourceDelivery::Projectile;
	MantleWeaponBuilderLogic::DropInvalidLooks(*Both);
	TestTrue(TEXT("the beam look goes when the staff has no beam"), Both->HoldLook.IsNone());
	// Round 4 step 3: the other beam looks the same way.
	UMantleWeaponSource* Whirl = Staff(EMantleWeaponSourceDelivery::Beam, false, false, TEXT("whirlBeam"));
	MantleWeaponBuilderLogic::DropInvalidLooks(*Whirl);
	TestTrue(TEXT("a beam-only staff keeps the whirl beam"), Whirl->HoldLook == FName(TEXT("whirlBeam")));
	Whirl->Delivery = EMantleWeaponSourceDelivery::Projectile;
	MantleWeaponBuilderLogic::DropInvalidLooks(*Whirl);
	TestTrue(TEXT("and drops it with the beam"), Whirl->HoldLook.IsNone());

	// What the builder writes, the reader takes.
	auto Build = [](UMantleWeaponSource& Input, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(Input, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	for (const TCHAR* Look : { TEXT("chargedBlast"), TEXT("handFireballHeld"), TEXT("skyCall"), TEXT("whirlCharge") })
	{
		UMantleWeaponSource* Input = Staff(EMantleWeaponSourceDelivery::Projectile, false, true, Look);
		if (TestTrue(*FString::Printf(TEXT("a spell staff with the %s hold builds"), Look), Build(*Input, Desc, Messages)))
		{
			TestTrue(*FString::Printf(TEXT("and writes %s"), Look), Desc.HoldLook.bSet && Desc.HoldLook.Value == Look);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
			TestTrue(TEXT("with the same look"), Again.HoldLook.bSet && Again.HoldLook.Value == Look);
		}
	}
	// Round 4 step 3: the ground channel and the whirl beam build the same way as the beam.
	for (const TCHAR* Look : { TEXT("beam"), TEXT("groundChannel"), TEXT("whirlBeam") })
	{
		UMantleWeaponSource* BeamStaff = Staff(EMantleWeaponSourceDelivery::Beam, true, true, Look);
		if (TestTrue(*FString::Printf(TEXT("a beam staff with the %s hold builds"), Look), Build(*BeamStaff, Desc, Messages)))
		{
			TestTrue(*FString::Printf(TEXT("and writes %s"), Look), Desc.HoldLook.bSet && Desc.HoldLook.Value == Look);
			TArray<FMantleWeaponDocError> Errors;
			TestTrue(TEXT("which the reader takes"), FMantleWeaponDocument::Validate(Desc, Errors));
		}
	}
	UMantleWeaponSource* None = Staff(EMantleWeaponSourceDelivery::Projectile, false, true, NAME_None);
	if (TestTrue(TEXT("a staff with no hold look picked builds"), Build(*None, Desc, Messages)))
	{
		TestFalse(TEXT("and leaves the default"), Desc.HoldLook.bSet);
	}
	UMantleWeaponSource* Unknown = Staff(EMantleWeaponSourceDelivery::Projectile, false, true, TEXT("meteorShower"));
	TestFalse(TEXT("a staff refuses a hold look it does not offer"), Build(*Unknown, Desc, Messages));
	UMantleWeaponSource* Bow = Source(EMantleWeaponHold::Bow, TEXT("BowHold"), nullptr);
	Bow->HoldLook = TEXT("skyCall");
	TestFalse(TEXT("a bow has no hold look"), FMantleWeaponBuilderExport::BuildDocument(*Bow, RequiredPoints(EMantleWeaponHold::Bow), TEXT("FixtureMesh"), Desc, Messages));
	TestTrue(TEXT("the refusal explains the choice"), Messages.ContainsByPredicate([](const FText& Message)
	{
		return Message.ToString().Contains(TEXT("no hold look skyCall"));
	}));
	// A look the builder would not offer is still refused by the reader (a beam look on a staff with no beam).
	UMantleWeaponSource* Stale = Staff(EMantleWeaponSourceDelivery::Projectile, false, true, TEXT("beam"));
	if (Build(*Stale, Desc, Messages))
	{
		TArray<FMantleWeaponDocError> Errors;
		TestFalse(TEXT("the reader refuses a beam look on a spell staff"), FMantleWeaponDocument::Validate(Desc, Errors));
	}
	return true;
}

// Round 3 (bow step 5): a bow may block. "Can block" on writes block (with its stun), off (the default) writes none; a rifle still cannot.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2BowBlockTest, "Mantle.Editor.WeaponBuilderV2.BowBlock", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2BowBlockTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	TestTrue(TEXT("the hold library lets a bow block"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Bow).BlockRule == EMantleWeaponDocBlockRule::Optional);
	TestTrue(TEXT("and not a rifle"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Rifle).BlockRule == EMantleWeaponDocBlockRule::None);
	auto Build = [](const bool bBlock, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Bow, TEXT("BowBlock"), nullptr);
		Input->bBlock = bBlock;
		Input->bBreakOnHeavy = true;
		Input->StunSeconds = 2.0f;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Bow), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a bow that blocks builds"), Build(true, Desc, Messages)))
	{
		TestTrue(TEXT("and writes block, enabled"), Desc.Block.bSet && Desc.Block.Value.bEnabled.bSet && Desc.Block.Value.bEnabled.Value);
		TestEqual(TEXT("with its stun"), Desc.Block.bSet ? Desc.Block.Value.StunSeconds : -1.0, 2.0);
		FString Error;
		FMantleWeaponDesc Again;
		TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		TestTrue(TEXT("with the block"), Again.Block.bSet);
	}
	if (TestTrue(TEXT("a bow left as it is builds"), Build(false, Desc, Messages)))
	{
		TestFalse(TEXT("and does not block (right mouse zooms)"), Desc.Block.bSet);
	}
	return true;
}

// Round 4 (staff step 4): a staff may block too. "Can block" on writes block (with its stun), off (the default) writes none: right mouse aims as it did.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2StaffBlockTest, "Mantle.Editor.WeaponBuilderV2.StaffBlock", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2StaffBlockTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	TestTrue(TEXT("the hold library lets a staff block"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Staff).BlockRule == EMantleWeaponDocBlockRule::Optional);
	auto Build = [](const bool bBlock, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("StaffBlock"), nullptr);
		Input->bBlock = bBlock;
		Input->bBreakOnHeavy = true;
		Input->StunSeconds = 2.0f;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a staff that blocks builds"), Build(true, Desc, Messages)))
	{
		TestTrue(TEXT("and writes block, enabled"), Desc.Block.bSet && Desc.Block.Value.bEnabled.bSet && Desc.Block.Value.bEnabled.Value);
		TestEqual(TEXT("with its stun"), Desc.Block.bSet ? Desc.Block.Value.StunSeconds : -1.0, 2.0);
		FString Error;
		FMantleWeaponDesc Again;
		TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		TestTrue(TEXT("with the block"), Again.Block.bSet);
	}
	if (TestTrue(TEXT("a staff left as it is builds"), Build(false, Desc, Messages)))
	{
		TestFalse(TEXT("and does not block (right mouse aims)"), Desc.Block.bSet);
	}
	return true;
}

// Round 3: a bow's bash is on by default and writes nothing; a creator turning it off or changing its damage is written, and no other hold has one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2BowBashTest, "Mantle.Editor.WeaponBuilderV2.BowBash", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2BowBashTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	TestTrue(TEXT("the hold library gives a bow a bash"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Bow).bHasBash);
	TestFalse(TEXT("and a sword none"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Melee1h).bHasBash);
	auto Build = [](const EMantleWeaponHold Hold, const bool bBash, const float Damage, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("BowBash"), nullptr);
		Input->bBash = bBash;
		Input->BashDamage = Damage;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a bow left as it is builds"), Build(EMantleWeaponHold::Bow, true, 20.0f, Desc, Messages)))
	{
		TestFalse(TEXT("and writes no bash (on, 20 damage)"), Desc.Bash.bSet);
	}
	if (TestTrue(TEXT("a bow with the bash off builds"), Build(EMantleWeaponHold::Bow, false, 20.0f, Desc, Messages)))
	{
		TestTrue(TEXT("and writes the bash, off"), Desc.Bash.bSet && Desc.Bash.Value.bEnabled.bSet && !Desc.Bash.Value.bEnabled.Value);
		FString Error;
		FMantleWeaponDesc Again;
		TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		TestTrue(TEXT("with the bash off"), Again.Bash.bSet && !Again.Bash.Value.bEnabled.Value);
	}
	if (TestTrue(TEXT("a bow with a bash damage builds"), Build(EMantleWeaponHold::Bow, true, 35.0f, Desc, Messages)))
	{
		TestTrue(TEXT("and writes it, on"), Desc.Bash.bSet && Desc.Bash.Value.bEnabled.Value && Desc.Bash.Value.Damage == 35.0);
	}
	if (TestTrue(TEXT("a sword with the same fields builds"), Build(EMantleWeaponHold::Melee1h, false, 35.0f, Desc, Messages)))
	{
		TestFalse(TEXT("and writes no bash (it has none)"), Desc.Bash.bSet);
	}
	return true;
}

// The plain strike on the Melee key: the usual numbers write nothing, a change is written alone and reads again, and a weapon with its own melee has none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2StrikeTest, "Mantle.Editor.WeaponBuilderV2.Strike", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2StrikeTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	auto Build = [](const EMantleWeaponHold Hold, const float Damage, const bool bStaffMelee, FMantleWeaponDesc& Desc)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("Strike"), nullptr);
		Input->StrikeDamage = Damage;
		Input->bStaffMelee = bStaffMelee;
		TArray<FText> Messages;
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	if (TestTrue(TEXT("a rifle left as it is builds"), Build(EMantleWeaponHold::Rifle, 100.0f, false, Desc)))
	{
		TestFalse(TEXT("and writes no strike"), Desc.Strike.bSet);
	}
	if (TestTrue(TEXT("a rifle with a strike damage builds"), Build(EMantleWeaponHold::Rifle, 40.0f, false, Desc)))
	{
		FString Error;
		FMantleWeaponDesc Again;
		TestTrue(TEXT("the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		TestTrue(TEXT("with the damage"), Again.Strike.bSet && Again.Strike.Value.Damage.bSet && Again.Strike.Value.Damage.Value == 40.0);
		TestFalse(TEXT("and nothing the creator left alone"), Again.Strike.Value.Reach.bSet || Again.Strike.Value.Launch.bSet);
	}
	if (TestTrue(TEXT("a usable item builds"), Build(EMantleWeaponHold::Item, 40.0f, false, Desc)))
	{
		TestTrue(TEXT("and writes it"), Desc.Strike.bSet);
	}
	if (TestTrue(TEXT("a staff that fights builds"), Build(EMantleWeaponHold::Staff, 40.0f, true, Desc)))
	{
		TestFalse(TEXT("and writes no strike: it has its own melee"), Desc.Strike.bSet);
	}
	if (TestTrue(TEXT("a sword builds"), Build(EMantleWeaponHold::Melee1h, 40.0f, false, Desc)))
	{
		TestFalse(TEXT("and writes none either"), Desc.Strike.bSet);
	}
	return true;
}

// Burst size, headshot bones and the bipod: nothing is written until the creator changes it, an empty headshot list is written as one, and a bipod needs both halves.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2BurstHeadshotBipodTest, "Mantle.Editor.WeaponBuilderV2.BurstHeadshotBipod", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2BurstHeadshotBipodTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	const auto Build = [](const UMantleWeaponSource& Input, FMantleWeaponDesc& Desc)
	{
		TArray<FText> Messages;
		Desc = FMantleWeaponDesc();
		return FMantleWeaponBuilderExport::BuildDocument(Input, RequiredPoints(Input.Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	FMantleWeaponDesc Again;
	FString Error;

	UMantleWeaponSource* Rifle = Source(EMantleWeaponHold::Rifle, TEXT("Burst"), nullptr);
	Rifle->Tuning.BurstShots = 5;
	if (TestTrue(TEXT("a rifle builds"), Build(*Rifle, Desc)))
	{
		TestFalse(TEXT("with no burst mode it writes no burst size"), Desc.Fire.BurstShots.bSet);
		TestFalse(TEXT("nor headshots"), Desc.Fire.WeakSpotBones.bSet);
	}
	Rifle->Tuning.bBurstMode = true;
	Rifle->bOverrideWeakSpots = true;
	TestTrue(TEXT("the usual headshots are the head"), MantleWeaponBuilderLogic::HasWeakSpotGroup(*Rifle, 0));
	TestFalse(TEXT("not the hands"), MantleWeaponBuilderLogic::HasWeakSpotGroup(*Rifle, 5));
	MantleWeaponBuilderLogic::SetWeakSpotGroup(*Rifle, 5, true);
	if (TestTrue(TEXT("a burst rifle builds"), Build(*Rifle, Desc)) && TestTrue(TEXT("and reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error)))
	{
		TestTrue(TEXT("with its burst size"), Again.Fire.BurstShots.bSet && Again.Fire.BurstShots.Value == 5);
		TestTrue(TEXT("and its headshot bones"), Again.Fire.WeakSpotBones.bSet && Again.Fire.WeakSpotBones.Value.Contains(TEXT("head")) && Again.Fire.WeakSpotBones.Value.Contains(TEXT("hand_r")));
	}
	for (int32 Group = 0; Group < MantleWeaponBuilderLogic::WeakSpotGroups().Num(); ++Group)
	{
		MantleWeaponBuilderLogic::SetWeakSpotGroup(*Rifle, Group, true);
	}
	TestTrue(TEXT("every part at once still fits the file"), Build(*Rifle, Desc) && FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
	Rifle->WeakSpotBones.Reset();
	if (TestTrue(TEXT("a rifle with no headshots builds"), Build(*Rifle, Desc)) && TestTrue(TEXT("and reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error)))
	{
		TestTrue(TEXT("with an empty list, not a missing one"), Again.Fire.WeakSpotBones.bSet && Again.Fire.WeakSpotBones.Value.IsEmpty());
	}
	UMantleWeaponSource* Sword = Source(EMantleWeaponHold::Melee1h, TEXT("NoHeadshots"), nullptr);
	Sword->bOverrideWeakSpots = true;
	TestTrue(TEXT("a sword writes no headshots"), Build(*Sword, Desc) && !Desc.Fire.WeakSpotBones.bSet);

	UMantleWeaponSource* Sniper = Source(EMantleWeaponHold::BoltSniper, TEXT("Bipod"), nullptr);
	for (const TCHAR* Name : { TEXT("BipodUp"), TEXT("BipodDown") })
	{
		FMantleWeaponSourceAttachment& Detail = Sniper->Attachments.AddDefaulted_GetRef();
		Detail.Name = Name;
		Detail.bEffect = true;
	}
	TestTrue(TEXT("a sniper with unmarked details has no bipod"), Build(*Sniper, Desc) && !Desc.Bipod.bSet);
	Sniper->Attachments[0].BipodPart = EMantleWeaponSourceBipodPart::Folded;
	TestFalse(TEXT("one half alone is refused"), Build(*Sniper, Desc));
	Sniper->Attachments[1].BipodPart = EMantleWeaponSourceBipodPart::Deployed;
	Sniper->BipodSwayScale = 0.0f;
	if (TestTrue(TEXT("both halves build"), Build(*Sniper, Desc)) && TestTrue(TEXT("and read again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error)))
	{
		TestTrue(TEXT("as the bipod"), Again.Bipod.bSet && Again.Bipod.Value.Folded == TEXT("BipodUp") && Again.Bipod.Value.Deployed == TEXT("BipodDown"));
		TestTrue(TEXT("with the changed sway"), Again.Bipod.Value.SwayScale.bSet && Again.Bipod.Value.SwayScale.Value == 0.0);
		TestFalse(TEXT("and not the usual recoil"), Again.Bipod.Value.RecoilScale.bSet);
	}
	return true;
}

// Parry, plunge, power move and telekinesis numbers: nothing is written until the creator changes it, only what changed is written, and only on a hold that has it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2MoveNumbersTest, "Mantle.Editor.WeaponBuilderV2.MoveNumbers", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2MoveNumbersTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	// Builds, writes and reads the document again.
	const auto RoundTrip = [this](const TCHAR* What, const UMantleWeaponSource& Input, FMantleWeaponDesc& Out)
	{
		TArray<FText> Messages;
		FMantleWeaponDesc Desc;
		FString Error;
		Out = FMantleWeaponDesc();
		const bool bBuilt = FMantleWeaponBuilderExport::BuildDocument(Input, RequiredPoints(Input.Hold), TEXT("FixtureMesh"), Desc, Messages);
		TestTrue(FString::Printf(TEXT("%s builds"), What), bBuilt);
		const bool bRead = bBuilt && FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Out, Error);
		TestTrue(FString::Printf(TEXT("%s reads again: %s"), What, *Error), bRead);
		return bRead;
	};
	const auto ChangeEverything = [](UMantleWeaponSource& Input)
	{
		Input.ParrySeconds = 1.0f;
		Input.CounterSeconds = 2.0f;
		Input.PlungeRadius = 500.0f;
		Input.PowerCooldownSeconds = 10.0f;
		Input.Telekinesis.ThrowDamage = 60.0f;
	};
	FMantleWeaponDesc Desc;

	UMantleWeaponSource* Sword = Source(EMantleWeaponHold::Melee1h, TEXT("Moves"), nullptr);
	Sword->bBlock = true;
	if (RoundTrip(TEXT("an unchanged sword"), *Sword, Desc))
	{
		TestTrue(TEXT("its block says nothing of a parry"), Desc.Block.bSet && !Desc.Block.Value.bParry.bSet && !Desc.Block.Value.ParrySeconds.bSet && !Desc.Block.Value.ParryDownSeconds.bSet);
		TestFalse(TEXT("nor is a plunge written"), Desc.Plunge.bSet);
		TestFalse(TEXT("nor a power move"), Desc.Power.bSet);
	}
	ChangeEverything(*Sword);
	if (RoundTrip(TEXT("a changed sword"), *Sword, Desc))
	{
		TestTrue(TEXT("the parry time is written"), Desc.Block.Value.ParrySeconds.bSet && Desc.Block.Value.ParrySeconds.Value == 1.0);
		TestFalse(TEXT("the wait it kept is not"), Desc.Block.Value.ParryDownSeconds.bSet);
		TestFalse(TEXT("a counter is a shield's only"), Desc.Block.Value.CounterSeconds.bSet);
		TestTrue(TEXT("the plunge's reach is written"), Desc.Plunge.bSet && Desc.Plunge.Value.Radius.Value == 500.0 && !Desc.Plunge.Value.MinHeight.bSet);
		TestTrue(TEXT("the power move's wait is written"), Desc.Power.bSet && Desc.Power.Value.CooldownSeconds.Value == 10.0);
	}
	Sword->bParry = false;
	Sword->bPlunge = false;
	Sword->bPowerMove = false;
	if (RoundTrip(TEXT("a sword with its moves off"), *Sword, Desc))
	{
		TestTrue(TEXT("no parry"), Desc.Block.Value.bParry.bSet && !Desc.Block.Value.bParry.Value && !Desc.Block.Value.ParrySeconds.bSet);
		TestTrue(TEXT("no plunge"), Desc.Plunge.bSet && !Desc.Plunge.Value.bEnabled.Value && !Desc.Plunge.Value.Radius.bSet);
		TestTrue(TEXT("no power move"), Desc.Power.bSet && !Desc.Power.Value.bEnabled.Value && !Desc.Power.Value.CooldownSeconds.bSet);
	}
	Sword->bBlock = false;
	TestTrue(TEXT("a sword that cannot block writes no block for its parry"), RoundTrip(TEXT("a sword with no block"), *Sword, Desc) && !Desc.Block.bSet);

	UMantleWeaponSource* Shield = Source(EMantleWeaponHold::Shield, TEXT("Moves"), nullptr);
	ChangeEverything(*Shield);
	if (RoundTrip(TEXT("a changed shield"), *Shield, Desc))
	{
		TestTrue(TEXT("a shield writes its counter"), Desc.Block.bSet && Desc.Block.Value.CounterSeconds.bSet && Desc.Block.Value.CounterSeconds.Value == 2.0);
		TestTrue(TEXT("and no plunge or power move"), !Desc.Plunge.bSet && !Desc.Power.bSet);
	}

	UMantleWeaponSource* Rifle = Source(EMantleWeaponHold::Rifle, TEXT("Moves"), nullptr);
	ChangeEverything(*Rifle);
	TestTrue(TEXT("a gun writes none of them"), RoundTrip(TEXT("a rifle"), *Rifle, Desc) && !Desc.Block.bSet && !Desc.Plunge.bSet && !Desc.Power.bSet && !Desc.Extra.bSet);

	UMantleWeaponSource* Staff = Source(EMantleWeaponHold::Staff, TEXT("Moves"), nullptr);
	ChangeEverything(*Staff);
	Staff->Extra = TEXT("telekinesis");
	if (RoundTrip(TEXT("a staff"), *Staff, Desc))
	{
		TestFalse(TEXT("a staff that does not fight writes no power move"), Desc.Power.bSet);
		TestTrue(TEXT("telekinesis writes the damage that changed"), Desc.Extra.bSet && Desc.Extra.Value.ThrowDamage.bSet && Desc.Extra.Value.ThrowDamage.Value == 60.0);
		TestTrue(TEXT("and nothing that did not"), !Desc.Extra.Value.SlamDamage.bSet && !Desc.Extra.Value.LiftRange.bSet && !Desc.Extra.Value.PlayerHoldSeconds.bSet);
	}
	Staff->bStaffMelee = true;
	Staff->Extra = TEXT("levitate");
	if (RoundTrip(TEXT("a fighting staff"), *Staff, Desc))
	{
		TestTrue(TEXT("a staff that fights writes its power move"), Desc.Power.bSet && Desc.Power.Value.CooldownSeconds.Value == 10.0);
		TestFalse(TEXT("another extra writes no telekinesis number"), Desc.Extra.Value.ThrowDamage.bSet);
	}
	return true;
}

// Round 3 step 12: a shield's throw is off by default and writes nothing; turned on it writes its range and damage and reads again; no other hold
// has one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2ShieldThrowTest, "Mantle.Editor.WeaponBuilderV2.ShieldThrow", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2ShieldThrowTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	TestTrue(TEXT("the hold library lets a shield throw"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Shield).bHasShieldThrow);
	TestFalse(TEXT("and a sword not"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Melee1h).bHasShieldThrow);
	auto Build = [](const EMantleWeaponHold Hold, const bool bThrow, const float Range, const float Damage, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("ShieldThrow"), nullptr);
		Input->bShieldThrow = bThrow;
		Input->ShieldThrowRange = Range;
		Input->ShieldThrowDamage = Damage;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a shield left as it is builds"), Build(EMantleWeaponHold::Shield, false, 1000.0f, 25.0f, Desc, Messages)))
	{
		TestFalse(TEXT("and writes no throw (off)"), Desc.ShieldThrow.bSet);
	}
	if (TestTrue(TEXT("a shield that throws builds"), Build(EMantleWeaponHold::Shield, true, 1500.0f, 40.0f, Desc, Messages)))
	{
		TestTrue(TEXT("and writes the throw, on"), Desc.ShieldThrow.bSet && Desc.ShieldThrow.Value.bEnabled.Value);
		TestEqual(TEXT("with its range"), Desc.ShieldThrow.Value.Range, 1500.0);
		TestEqual(TEXT("and damage"), Desc.ShieldThrow.Value.Damage, 40.0);
		FString Error;
		FMantleWeaponDesc Again;
		TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		TestTrue(TEXT("with the throw on"), Again.ShieldThrow.bSet && Again.ShieldThrow.Value.bEnabled.Value && Again.ShieldThrow.Value.Range == 1500.0);
	}
	if (TestTrue(TEXT("a sword with the same fields builds"), Build(EMantleWeaponHold::Melee1h, true, 1500.0f, 40.0f, Desc, Messages)))
	{
		TestFalse(TEXT("and writes no throw (it has none)"), Desc.ShieldThrow.bSet);
	}
	return true;
}

// Round 4 step 7: a staff's melee on the Melee key is off by default and writes nothing; turned on it writes staffMelee true and reads again; no
// other hold has one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2StaffMeleeTest, "Mantle.Editor.WeaponBuilderV2.StaffMelee", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2StaffMeleeTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	TestTrue(TEXT("the hold library lets a staff fight with the Melee key"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Staff).bHasStaffMelee);
	TestFalse(TEXT("and a sword not"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Melee1h).bHasStaffMelee);
	auto Build = [](const EMantleWeaponHold Hold, const bool bStaffMelee, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("StaffMelee"), nullptr);
		Input->bStaffMelee = bStaffMelee;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a staff left as it is builds"), Build(EMantleWeaponHold::Staff, false, Desc, Messages)))
	{
		TestFalse(TEXT("and writes no staffMelee (off)"), Desc.bStaffMelee.bSet);
	}
	if (TestTrue(TEXT("a staff that fights builds"), Build(EMantleWeaponHold::Staff, true, Desc, Messages)))
	{
		TestTrue(TEXT("and writes staffMelee, on"), Desc.bStaffMelee.bSet && Desc.bStaffMelee.Value);
		FString Error;
		FMantleWeaponDesc Again;
		TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		TestTrue(TEXT("with staffMelee on"), Again.bStaffMelee.bSet && Again.bStaffMelee.Value);
	}
	if (TestTrue(TEXT("a sword with the same field builds"), Build(EMantleWeaponHold::Melee1h, true, Desc, Messages)))
	{
		TestFalse(TEXT("and writes no staffMelee (it has none)"), Desc.bStaffMelee.bSet);
	}
	return true;
}

// Round 5 step 0: a staff's extra on Q is none by default and writes nothing; telekinesis writes extra with its cooldown and heaviest prop and reads
// again; an extra this build does not play is refused; no other hold has one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2StaffExtraTest, "Mantle.Editor.WeaponBuilderV2.StaffExtra", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2StaffExtraTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	TestTrue(TEXT("the hold library gives a staff an extra"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Staff).bHasExtra);
	TestFalse(TEXT("and a sword none"), FMantleWeaponDocument::GetHoldInfo(EMantleWeaponDocHold::Melee1h).bHasExtra);
	auto Build = [](const EMantleWeaponHold Hold, const FName Extra, FMantleWeaponDesc& Desc, TArray<FText>& Messages)
	{
		UMantleWeaponSource* Input = Source(Hold, TEXT("StaffExtra"), nullptr);
		Input->Extra = Extra;
		Input->ExtraCooldownSeconds = 4.0f;
		Input->ExtraMaxMass = 120.0f;
		Messages.Reset();
		return FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Hold), TEXT("FixtureMesh"), Desc, Messages);
	};
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (TestTrue(TEXT("a staff left as it is builds"), Build(EMantleWeaponHold::Staff, NAME_None, Desc, Messages)))
	{
		TestFalse(TEXT("and writes no extra (none)"), Desc.Extra.bSet);
	}
	if (TestTrue(TEXT("a telekinesis staff builds"), Build(EMantleWeaponHold::Staff, TEXT("telekinesis"), Desc, Messages)))
	{
		TestTrue(TEXT("and writes telekinesis"), Desc.Extra.bSet && Desc.Extra.Value.Kind == EMantleWeaponDocExtra::Telekinesis);
		TestTrue(TEXT("with its cooldown"), Desc.Extra.bSet && Desc.Extra.Value.CooldownSeconds.bSet && FMath::IsNearlyEqual(Desc.Extra.Value.CooldownSeconds.Value, 4.0));
		TestTrue(TEXT("and its heaviest prop"), Desc.Extra.bSet && Desc.Extra.Value.MaxMass.bSet && FMath::IsNearlyEqual(Desc.Extra.Value.MaxMass.Value, 120.0));
		FString Error;
		FMantleWeaponDesc Again;
		TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		TestTrue(TEXT("with telekinesis"), Again.Extra.bSet && Again.Extra.Value.Kind == EMantleWeaponDocExtra::Telekinesis);
	}
	TestTrue(TEXT("lifting players is on unless turned off, and not written"), Desc.Extra.bSet && !Desc.Extra.Value.bLiftPlayers.bSet);
	// Round 5 step 2: turned off, it is written false and reads back.
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("StaffExtraPropsOnly"), nullptr);
		Input->Extra = TEXT("telekinesis");
		Input->bExtraLiftPlayers = false;
		Messages.Reset();
		if (TestTrue(TEXT("a props-only telekinesis staff builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff),
			TEXT("FixtureMesh"), Desc, Messages)))
		{
			TestTrue(TEXT("and writes liftPlayers false"), Desc.Extra.bSet && Desc.Extra.Value.bLiftPlayers.bSet && !Desc.Extra.Value.bLiftPlayers.Value);
		}
	}
	// Round 5 step 6: levitate writes its cooldown, cap and time (no telekinesis field), and reads again.
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("StaffExtraLevitate"), nullptr);
		Input->Extra = TEXT("levitate");
		Input->ExtraCooldownSeconds = 8.0f;
		Input->ExtraMaxHeight = 300.0f;
		Input->ExtraDurationSeconds = 10.0f;
		Messages.Reset();
		if (TestTrue(TEXT("a levitate staff builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff),
			TEXT("FixtureMesh"), Desc, Messages)))
		{
			TestTrue(TEXT("and writes levitate"), Desc.Extra.bSet && Desc.Extra.Value.Kind == EMantleWeaponDocExtra::Levitate);
			TestTrue(TEXT("with its cap and time"), Desc.Extra.bSet && Desc.Extra.Value.MaxHeight.bSet && FMath::IsNearlyEqual(Desc.Extra.Value.MaxHeight.Value, 300.0)
				&& Desc.Extra.Value.DurationSeconds.bSet && FMath::IsNearlyEqual(Desc.Extra.Value.DurationSeconds.Value, 10.0));
			TestTrue(TEXT("and no telekinesis field"), !Desc.Extra.Value.MaxMass.bSet && !Desc.Extra.Value.bLiftPlayers.bSet);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		}
	}
	TestFalse(TEXT("an extra this build does not play is refused"), Build(EMantleWeaponHold::Staff, TEXT("fireball"), Desc, Messages));
	// Round 5 step 5: the dash, with its distance and its cooldown; nothing of the others'.
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("StaffExtraDash"), nullptr);
		Input->Extra = TEXT("dash");
		Input->ExtraCooldownSeconds = 6.0f;
		Input->ExtraDashDistance = 2500.0f;
		Messages.Reset();
		if (TestTrue(TEXT("a dash staff builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff),
			TEXT("FixtureMesh"), Desc, Messages)))
		{
			TestTrue(TEXT("and writes the dash"), Desc.Extra.bSet && Desc.Extra.Value.Kind == EMantleWeaponDocExtra::Dash);
			TestTrue(TEXT("with its distance"), Desc.Extra.bSet && Desc.Extra.Value.DashDistance.bSet
				&& FMath::IsNearlyEqual(Desc.Extra.Value.DashDistance.Value, 2500.0));
			TestTrue(TEXT("and its cooldown"), Desc.Extra.bSet && Desc.Extra.Value.CooldownSeconds.bSet
				&& FMath::IsNearlyEqual(Desc.Extra.Value.CooldownSeconds.Value, 6.0));
			TestTrue(TEXT("and nothing of the others"), Desc.Extra.bSet && !Desc.Extra.Value.MaxMass.bSet && !Desc.Extra.Value.bLiftPlayers.bSet
				&& !Desc.Extra.Value.Range.bSet && !Desc.Extra.Value.Heal.bSet);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
			TestTrue(TEXT("with the dash"), Again.Extra.bSet && Again.Extra.Value.Kind == EMantleWeaponDocExtra::Dash);
		}
	}
	// Round 5 steps 3 and 4: blink writes its reach (and a look only when it is not overhead), heal its amount; neither writes telekinesis's numbers.
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("StaffBlink"), nullptr);
		Input->Extra = TEXT("blink");
		Input->ExtraCooldownSeconds = 5.0f;
		Input->ExtraRange = 2000.0f;
		Messages.Reset();
		if (TestTrue(TEXT("a blink staff builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"),
			Desc, Messages)))
		{
			TestTrue(TEXT("and writes blink with its reach"), Desc.Extra.bSet && Desc.Extra.Value.Kind == EMantleWeaponDocExtra::Blink
				&& Desc.Extra.Value.Range.bSet && FMath::IsNearlyEqual(Desc.Extra.Value.Range.Value, 2000.0));
			TestTrue(TEXT("no look (overhead) and no mass"), Desc.Extra.bSet && !Desc.Extra.Value.Look.bSet && !Desc.Extra.Value.MaxMass.bSet);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		}
		Input->ExtraLook = TEXT("sink");
		Messages.Reset();
		if (TestTrue(TEXT("a sinking blink builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff),
			TEXT("FixtureMesh"), Desc, Messages)))
		{
			TestTrue(TEXT("and writes its look"), Desc.Extra.bSet && Desc.Extra.Value.Look.bSet && Desc.Extra.Value.Look.Value == EMantleWeaponDocBlinkLook::Sink);
		}
		Input->ExtraLook = TEXT("spin");
		Messages.Reset();
		TestFalse(TEXT("a look this build does not have is refused"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff),
			TEXT("FixtureMesh"), Desc, Messages));
	}
	{
		UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("StaffHeal"), nullptr);
		Input->Extra = TEXT("heal");
		Input->ExtraHeal = 50.0f;
		Messages.Reset();
		if (TestTrue(TEXT("a heal staff builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"),
			Desc, Messages)))
		{
			TestTrue(TEXT("and writes heal with its amount"), Desc.Extra.bSet && Desc.Extra.Value.Kind == EMantleWeaponDocExtra::Heal
				&& Desc.Extra.Value.Heal.bSet && FMath::IsNearlyEqual(Desc.Extra.Value.Heal.Value, 50.0) && !Desc.Extra.Value.Range.bSet);
			// A source never given a cooldown writes none: the document's heal then waits heal's own 20 s, not telekinesis's 3.
			TestFalse(TEXT("and no cooldown (heal's own 20 s applies)"), Desc.Extra.bSet && Desc.Extra.Value.CooldownSeconds.bSet);
			FString Error;
			FMantleWeaponDesc Again;
			TestTrue(TEXT("and the document reads again"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Again, Error));
		}
	}
	TestEqual(TEXT("blink's own cooldown"), FMantleWeaponDocument::DefaultExtraCooldownSeconds(EMantleWeaponDocExtra::Blink), 5.0);
	TestEqual(TEXT("heal's own cooldown"), FMantleWeaponDocument::DefaultExtraCooldownSeconds(EMantleWeaponDocExtra::Heal), 20.0);
	if (TestTrue(TEXT("a sword with the same field builds"), Build(EMantleWeaponHold::Melee1h, TEXT("telekinesis"), Desc, Messages)))
	{
		TestFalse(TEXT("and writes no extra (it has none)"), Desc.Extra.bSet);
	}
	return true;
}

// A staff's held beam that also throws spells writes both blocks, with or without a charge (aim and hold), and the document
// reader takes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2StaffSpellsBesideBeamTest, "Mantle.Editor.WeaponBuilderV2.StaffSpellsBesideBeam", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2StaffSpellsBesideBeamTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	UMantleWeaponSource* Input = Source(EMantleWeaponHold::Staff, TEXT("BeamAndSpells"), nullptr);
	Input->Delivery = EMantleWeaponSourceDelivery::Beam;
	Input->bSpellsBesideBeam = true;
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	const bool bBuilt = FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages);
	if (!TestTrue(TEXT("a staff with a beam and spells builds"), bBuilt)) for (const auto& Message : Messages) AddError(Message.ToString());
	TestTrue(TEXT("its delivery is the beam"), Desc.GetDelivery() == EMantleWeaponDocDelivery::Beam);
	TestTrue(TEXT("with the beam's numbers"), Desc.Beam.bSet);
	TestTrue(TEXT("and the spells' (a projectile beside the beam)"), Desc.Projectile.bSet && !Desc.Projectile.Value.bThrown.Value);
	TestFalse(TEXT("and no charge"), Desc.Charge.bSet);
	TArray<FMantleWeaponDocError> Errors;
	TestTrue(TEXT("the document reader takes it"), FMantleWeaponDocument::Validate(Desc, Errors));

	Input->Charge.bEnabled = true;
	Messages.Reset();
	TestTrue(TEXT("with a charge too (aim and hold)"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages));
	TestTrue(TEXT("which it writes"), Desc.Charge.bSet && Desc.Beam.bSet && Desc.Projectile.bSet);
	Errors.Reset();
	TestTrue(TEXT("and the document reader takes"), FMantleWeaponDocument::Validate(Desc, Errors));

	Input->Charge.bEnabled = false;
	Input->bSpellsBesideBeam = false;
	TestTrue(TEXT("a beam staff alone still builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(EMantleWeaponHold::Staff), TEXT("FixtureMesh"), Desc, Messages));
	TestFalse(TEXT("with no spells"), Desc.Projectile.bSet);
	return true;
}

// A fist weapon (unarmed) is worn on the hand, so the builder refuses one with no model in a creator's words, and writes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2FistsNeedAModelTest, "Mantle.Editor.WeaponBuilderV2.FistWeaponNeedsAModel", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2FistsNeedAModelTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	FIsolatedExport Fixture;
	UMantleWeaponSource* Input = Source(EMantleWeaponHold::Unarmed, Fixture.Name, nullptr);
	TArray<FText> Messages;
	TestFalse(TEXT("a fist weapon with no model does not export"), FMantleWeaponBuilderExport::Export(*Input, Messages));
	const FString Expected = MantleWeaponBuilderLogic::MissingModelMessage(EMantleWeaponHold::Unarmed).ToString();
	TestTrue(TEXT("the plain message names the knuckles, claws or gauntlet"), Expected.Contains(TEXT("knuckles, claws or gauntlet")));
	TestTrue(TEXT("and is what the creator reads"), Messages.ContainsByPredicate([&Expected](const FText& Message) { return Message.ToString() == Expected; }));
	TestFalse(TEXT("no settings file is written"), IFileManager::Get().FileExists(*(Fixture.Folder() / (Fixture.Name + TEXT(".weapon.json")))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2SocketAliasTest, "Mantle.Editor.WeaponBuilderV2.SocketAliasUsesCreatorPalm", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2SocketAliasTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("alias fixture cube"), Cube)) return false;
	FMantleWeaponBuilderKind Kind(EMantleWeaponFitHold::Rifle);
	Kind.SetScaleOverride(1.f);
	const auto Guesses = Kind.GuessPoints(Cube);
	const FMantleBuilderPoint* Guess = Guesses.FindByPredicate([](const auto& Point) { return Point.Role == FName(TEXT("Grip_R")); });
	if (!TestNotNull(TEXT("canonical guessed palm"), Guess)) return false;
	FIsolatedExport Fixture;
	UMantleWeaponSource* Input = Source(EMantleWeaponHold::Rifle, Fixture.Name, Cube);
	FMantleBuilderPoint Creator = *Guess;
	Creator.Role = TEXT("gripR");
	Creator.Source = EMantleBuilderPointSource::Creator;
	Creator.Transform.AddToTranslation(FVector(17.0, 23.0, 31.0));
	Input->Points.Add(Creator);
	TArray<FText> Messages;
	if (!TestTrue(TEXT("creator socket alias actually exports"), FMantleWeaponBuilderExport::Export(*Input, Messages)))
	{
		for (const auto& Message : Messages) AddError(Message.ToString());
		return false;
	}
	FMantleWeaponDesc Desc;
	FString Error;
	if (!TestTrue(TEXT("alias document saved"), Read(Fixture, Desc, Error))) { AddError(Error); return false; }
	USkeletalMesh* Built = Mesh(Fixture);
	if (!TestNotNull(TEXT("alias mesh saved"), Built)) return false;
	const auto Sockets = FMantleWeaponRigidMesh::ReadSocketsInMeshSpace(Built);
	const FTransform* Palm = Sockets.Find(TEXT("Grip_R"));
	if (!TestNotNull(TEXT("canonical generated palm"), Palm)) return false;
	const FVector Expected = Kind.GetLastFit().MeshToWeapon.TransformPosition(Creator.Transform.GetLocation());
	const FVector Guessed = Kind.GetLastFit().MeshToWeapon.TransformPosition(Guess->Transform.GetLocation());
	const FVector DocumentPalm = Desc.Socket(EMantleWeaponDocSocket::GripR).Value.Location.Value;
	TestTrue(TEXT("creator alias overrides canonical guess in settings"), DocumentPalm.Equals(Expected, 0.001) && !DocumentPalm.Equals(Guessed, 0.001));
	TestTrue(TEXT("saved mesh palm agrees with settings"), Palm->GetLocation().Equals(DocumentPalm, 0.001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2PartsTest, "Mantle.Editor.WeaponBuilderV2.ExportAuxiliaryAssets", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2PartsTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("fixture cube"), Cube)) return false;
	FIsolatedExport Fixture;
	UMantleWeaponSource* Input = Source(EMantleWeaponHold::Rifle, Fixture.Name, Cube);
	Input->Delivery = EMantleWeaponSourceDelivery::Projectile;
	Input->Projectile.Model = Cube;
	FMantleWeaponSourceAttachment Attachment;
	Attachment.Name = TEXT("FocusGlow");
	Attachment.Model = Cube;
	Attachment.bEffect = true;
	Attachment.Effect = EMantleWeaponSourceStyle::Arcane;
	Attachment.Socket = TEXT("Muzzle");
	Attachment.RelativeTransform = FTransform(FQuat::Identity, FVector(5.0, 0.0, 0.0), FVector(0.1));
	Input->Attachments.Add(Attachment);
	USoundWave* Sound = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EditorSounds/Notifications/CompileSuccess.CompileSuccess"));
	if (!TestNotNull(TEXT("fixture shot sound"), Sound)) return false;
	Input->FireSound = Sound;
	Input->FireSuppressedSound = Sound;
	Input->bSuppressed = true;
	Input->FireSoundTrigger = TEXT("Shot");
	TArray<FText> Messages;
	if (!TestTrue(TEXT("actual parts/aux export"), FMantleWeaponBuilderExport::Export(*Input, Messages)))
	{
		for (const auto& Message : Messages) AddError(Message.ToString());
		return false;
	}
	FMantleWeaponDesc Desc;
	FString Error;
	if (!TestTrue(TEXT("parts document parses"), Read(Fixture, Desc, Error))) { AddError(Error); return false; }
	USkeletalMesh* Built = Mesh(Fixture);
	if (!TestNotNull(TEXT("parts mesh"), Built)) return false;
	// Every input triangle remains in the saved render data, regardless of the engine fixture's tessellation.
	TestTrue(TEXT("source cube geometry available"), InputTriangles(*Cube) > 0);
	TestEqual(TEXT("the complete mesh's render triangles"), Triangles(*Built), InputTriangles(*Cube));
	for (const FString& LocalName : { Fixture.Name + TEXT("_Projectile_0"), Desc.Attachments.Value[0].Mesh, Desc.Sounds.Value.Fire.Value, Desc.Sounds.Value.FireSuppressed.Value })
		TestNotNull(TEXT("local auxiliary asset resolves"), LoadObject<UObject>(nullptr, *(Fixture.PackageFolder() / (LocalName + TEXT(".") + LocalName))));
	TestEqual(TEXT("short attachment names keep their existing spelling"), Desc.Attachments.Value[0].Mesh, Fixture.Name + TEXT("_Attachment_0"));
	TestEqual(TEXT("short fire sound names keep their existing spelling"), Desc.Sounds.Value.Fire.Value, Fixture.Name + TEXT("_Fire_0"));
	TestEqual(TEXT("short quiet sound names keep their existing spelling"), Desc.Sounds.Value.FireSuppressed.Value, Fixture.Name + TEXT("_FireSuppressed_0"));
	Messages.Reset();
	TestTrue(TEXT("auxiliary assets rebuild"), FMantleWeaponBuilderExport::Export(*Input, Messages));

	// Export a real weapon at the safe-name boundary. Generated local names retain their
	// identifying suffixes within the document's 64-character limit and still resolve on disk.
	FIsolatedExport LongFixture;
	while (LongFixture.Name.Len() < 60) LongFixture.Name.AppendChar(TEXT('X'));
	const FString LongDisplayName = LongFixture.Name + TEXT("TAIL");
	TestEqual(TEXT("the fixture display name reaches 64 characters"), LongDisplayName.Len(), 64);
	TestEqual(TEXT("its canonical folder leaves room for the SKM_ prefix"), MantleWeaponBuilderLogic::SafeAssetName(LongDisplayName).Len(), 60);
	UMantleWeaponSource* LongInput = Source(EMantleWeaponHold::Rifle, LongDisplayName, Cube);
	LongInput->Delivery = EMantleWeaponSourceDelivery::Projectile;
	LongInput->Projectile.Model = Cube;
	LongInput->Attachments.AddDefaulted_GetRef().Model = Cube;
	LongInput->Attachments[0].Name = TEXT("BoundaryDetail");
	LongInput->FireSound = Sound;
	LongInput->FireSuppressedSound = Sound;
	LongInput->bSuppressed = true;
	Messages.Reset();
	if (!TestTrue(TEXT("a boundary-length source exports without colliding with its own generated names"), FMantleWeaponBuilderExport::Export(*LongInput, Messages)))
	{
		for (const FText& Message : Messages) AddError(Message.ToString());
		return false;
	}
	FMantleWeaponDesc LongDesc;
	if (!TestTrue(TEXT("the boundary-length export document parses"), Read(LongFixture, LongDesc, Error))) { AddError(Error); return false; }
	const FString LongStem = MantleWeaponBuilderLogic::SafeAssetName(LongInput->DisplayName).Left(60);
	const FString ExpectedMeshName = TEXT("SKM_") + LongStem;
	TestEqual(TEXT("the generated mesh local reference fits and matches its saved object name"), LongDesc.Mesh, ExpectedMeshName);
	TestTrue(TEXT("the generated mesh reference is at most 64 characters"), LongDesc.Mesh.Len() <= 64);
	TestTrue(TEXT("the long mesh asset resolves from its package folder"), LoadObject<USkeletalMesh>(nullptr,
		*(LongFixture.PackageFolder() / (ExpectedMeshName + TEXT(".") + ExpectedMeshName))) != nullptr);
	const FString LongAttachment = LongDesc.Attachments.Value[0].Mesh;
	const FString LongFire = LongDesc.Sounds.Value.Fire.Value;
	const FString LongQuiet = LongDesc.Sounds.Value.FireSuppressed.Value;
	for (const FString& LocalName : { LongAttachment, LongFire, LongQuiet })
	{
		TestTrue(TEXT("each generated auxiliary local reference fits the document limit"), LocalName.Len() <= 64);
		TestTrue(*FString::Printf(TEXT("generated asset %s resolves from its local name"), *LocalName),
			LoadObject<UObject>(nullptr, *(LongFixture.PackageFolder() / (LocalName + TEXT(".") + LocalName))) != nullptr);
	}
	TestTrue(TEXT("the attachment reference keeps its kind and index"), LongAttachment.EndsWith(TEXT("_Attachment_0")));
	TestTrue(TEXT("the fire sound reference keeps its kind and index"), LongFire.EndsWith(TEXT("_Fire_0")));
	TestTrue(TEXT("the quiet sound reference keeps its kind and index"), LongQuiet.EndsWith(TEXT("_FireSuppressed_0")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2RecoveryTest, "Mantle.Editor.WeaponBuilderV2.FailedAuxiliaryRebuildIsRecoverable", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2RecoveryTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (!TestNotNull(TEXT("fixture cube"), Cube) || !TestNotNull(TEXT("fixture sphere"), Sphere)) return false;
	FIsolatedExport Fixture;
	UMantleWeaponSource* Input = Source(EMantleWeaponHold::Rifle, Fixture.Name, Cube);
	Input->Delivery = EMantleWeaponSourceDelivery::Projectile;
	Input->Projectile.Model = Cube;
	FMantleWeaponSourceAttachment Attachment;
	Attachment.Name = TEXT("Tip"); Attachment.Model = Cube; Attachment.Socket = TEXT("Muzzle");
	Input->Attachments.Add(Attachment);
	TArray<FText> Messages;
	if (!TestTrue(TEXT("initial complete export"), FMantleWeaponBuilderExport::Export(*Input, Messages))) return false;
	FMantleWeaponDesc Desc;
	FString Error;
	if (!TestTrue(TEXT("initial document"), Read(Fixture, Desc, Error))) return false;
	const FString ProjectileFile = Fixture.Folder() / (Fixture.Name + TEXT("_Projectile_0.uasset"));
	const FString AttachmentFile = Fixture.Folder() / (Desc.Attachments.Value[0].Mesh + TEXT(".uasset"));
	TArray<uint8> PreviousProjectile, RestoredProjectile;
	if (!TestTrue(TEXT("initial projectile bytes"), FFileHelper::LoadFileToArray(PreviousProjectile, *ProjectileFile))) return false;
	struct FRestoreWritable { FString File; ~FRestoreWritable() { FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false); } } Restore{ AttachmentFile };
	if (!TestTrue(TEXT("fixture output locked against writing"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*AttachmentFile, true))) return false;
	// The projectile copy succeeds first. Only the subsequent attachment save is deliberately made to fail.
	Input->Projectile.Model = Sphere;
	Input->Tuning.Damage = 50.f;
	Messages.Reset();
	AddExpectedError(TEXT("as it is read only"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("failed multi-asset rebuild refused"), FMantleWeaponBuilderExport::Export(*Input, Messages));
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*AttachmentFile, false);
	TestTrue(TEXT("previous projectile bytes restored after earlier successful copy"), FFileHelper::LoadFileToArray(RestoredProjectile, *ProjectileFile) && RestoredProjectile == PreviousProjectile);
	bool bRecoveryNotice = false, bSpecificFailure = false;
	for (const auto& Message : Messages)
	{
		bRecoveryNotice |= Message.ToString().Contains(TEXT("reload the project"), ESearchCase::IgnoreCase);
		bSpecificFailure |= Message.ToString().Contains(TEXT("Could not save"));
	}
	TestTrue(TEXT("creator gets asset save failure and truthful reload requirement"), bRecoveryNotice && bSpecificFailure);
	FMantleWeaponDesc Restored;
	TestTrue(TEXT("prior document still usable on disk"), Read(Fixture, Restored, Error));
	TestEqual(TEXT("prior tuning retained on disk"), Restored.Fire.Damage.Value, Desc.Fire.Damage.Value);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2ValidationTest, "Mantle.Editor.WeaponBuilderV2.InvalidChoicesAndLegacyDefaults", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2ValidationTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	UMantleWeaponSource* Input = NewObject<UMantleWeaponSource>();
	TestEqual(TEXT("saved firearm enum value"), static_cast<uint8>(EMantleWeaponHold::Rifle), uint8(2));
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (!TestTrue(TEXT("legacy rifle source defaults export as v2"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Input->Hold), TEXT("Legacy"), Desc, Messages)))
	{
		for (const auto& Message : Messages) AddError(Message.ToString());
		return false;
	}
	TestTrue(TEXT("legacy remains hitscan magazine"), Desc.GetDelivery() == EMantleWeaponDocDelivery::Hitscan && Desc.GetResource() == EMantleWeaponDocResource::Magazine);
	TestEqual(TEXT("legacy rifle range"), Desc.Fire.MaxRange.Value, 25000.0);
	TestEqual(TEXT("legacy rifle recoil"), Desc.Fire.PlainRecoil.Value, 0.35);
	Input->Hold = EMantleWeaponHold::Pistol;
	Messages.Reset();
	TestTrue(TEXT("legacy pistol defaults valid"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Input->Hold), TEXT("Legacy"), Desc, Messages));
	TestEqual(TEXT("legacy pistol range"), Desc.Fire.MaxRange.Value, 15000.0);
	TestEqual(TEXT("legacy pistol recoil"), Desc.Fire.PlainRecoil.Value, 0.5);
	Input->Hold = EMantleWeaponHold::Melee1h;
	Input->Delivery = EMantleWeaponSourceDelivery::Hitscan;
	Messages.Reset();
	TestFalse(TEXT("blade cannot silently become hitscan"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Input->Hold), TEXT("Blade"), Desc, Messages));
	TestTrue(TEXT("creator sees why"), !Messages.IsEmpty() && Messages[0].ToString().Contains(TEXT("delivery")));
	Input->Hold = EMantleWeaponHold::Rifle;
	Input->Delivery = EMantleWeaponSourceDelivery::Default;
	Input->Tuning.Pellets = 33;
	Messages.Reset();
	TestFalse(TEXT("invalid saved tuning refused without clamping"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Input->Hold), TEXT("Rifle"), Desc, Messages));
	Input->Tuning.Pellets = 1;
	Input->Charge.bEnabled = true;
	Messages.Reset();
	TestFalse(TEXT("firearm charge refused"), FMantleWeaponBuilderExport::BuildDocument(*Input, RequiredPoints(Input->Hold), TEXT("Rifle"), Desc, Messages));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2SignatureTest, "Mantle.Editor.WeaponBuilderV2.CompleteEditSignature", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2SignatureTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleWeaponBuilderV2TestPrivate;
	UMantleWeaponSource* Input = NewObject<UMantleWeaponSource>();
	const FString Baseline = EditSignature(*Input);
	UMantleWeaponSource* Copy = DuplicateObject<UMantleWeaponSource>(Input, GetTransientPackage());
	TestEqual(TEXT("source identity is irrelevant"), EditSignature(*Copy), Baseline);
	auto Changed = [&](const TCHAR* Label) { TestFalse(Label, EditSignature(*Input) == Baseline); };
	Input->Delivery = EMantleWeaponSourceDelivery::Beam; Changed(TEXT("delivery changes signature")); Input->Delivery = EMantleWeaponSourceDelivery::Default;
	Input->Resource = EMantleWeaponSourceResource::None; Changed(TEXT("resource changes signature")); Input->Resource = EMantleWeaponSourceResource::Default;
	Input->EquipStyle = TEXT("back"); Changed(TEXT("equip style changes signature")); Input->EquipStyle = NAME_None;
	Input->DodgeStyle = TEXT("dash"); Changed(TEXT("dodge style changes signature")); Input->DodgeStyle = NAME_None;
	Input->ComboSet = TEXT("spin"); Changed(TEXT("combo set changes signature")); Input->ComboSet = NAME_None;
	Input->Quiver = TEXT("hip"); Changed(TEXT("quiver changes signature")); Input->Quiver = NAME_None;
	Input->bBash = false; Changed(TEXT("bash changes signature")); Input->bBash = true;
	Input->BashDamage = 35.0f; Changed(TEXT("bash damage changes signature")); Input->BashDamage = 20.0f;
	Input->StrikeDamage = 50.0f; Changed(TEXT("strike damage changes signature")); Input->StrikeDamage = 100.0f;
	Input->StrikeReach = 200.0f; Changed(TEXT("strike reach changes signature")); Input->StrikeReach = 350.0f;
	Input->StrikeLaunch = 0.0f; Changed(TEXT("strike launch changes signature")); Input->StrikeLaunch = 2200.0f;
	Input->bParry = false; Changed(TEXT("parry changes signature")); Input->bParry = true;
	Input->ParrySeconds = 1.0f; Changed(TEXT("parry time changes signature")); Input->ParrySeconds = 0.3f;
	Input->ParryDownSeconds = 1.0f; Changed(TEXT("parry wait changes signature")); Input->ParryDownSeconds = 0.5f;
	Input->CounterSeconds = 2.0f; Changed(TEXT("counter time changes signature")); Input->CounterSeconds = 1.0f;
	Input->bPlunge = false; Changed(TEXT("plunge changes signature")); Input->bPlunge = true;
	Input->PlungeMinHeight = 400.0f; Changed(TEXT("plunge height changes signature")); Input->PlungeMinHeight = 200.0f;
	Input->PlungeRadius = 400.0f; Changed(TEXT("plunge radius changes signature")); Input->PlungeRadius = 200.0f;
	Input->bPowerMove = false; Changed(TEXT("power move changes signature")); Input->bPowerMove = true;
	Input->PowerCooldownSeconds = 9.0f; Changed(TEXT("power cooldown changes signature")); Input->PowerCooldownSeconds = 3.0f;
	Input->Telekinesis.ThrowDamage = 50.0f; Changed(TEXT("telekinesis damage changes signature")); Input->Telekinesis.ThrowDamage = 25.0f;
	Input->Tuning.BurstShots = 5; Changed(TEXT("burst shots change signature")); Input->Tuning.BurstShots = 3;
	Input->bOverrideWeakSpots = true; Changed(TEXT("headshot choice changes signature")); Input->bOverrideWeakSpots = false;
	Input->BipodSwayScale = 0.0f; Changed(TEXT("bipod sway changes signature")); Input->BipodSwayScale = 0.25f;
	Input->BipodRecoilScale = 0.0f; Changed(TEXT("bipod recoil changes signature")); Input->BipodRecoilScale = 0.5f;
	Input->bShieldThrow = true; Changed(TEXT("shield throw changes signature")); Input->bShieldThrow = false;
	Input->ShieldThrowRange = 1500.0f; Changed(TEXT("shield throw range changes signature")); Input->ShieldThrowRange = 1000.0f;
	Input->ShieldThrowDamage = 40.0f; Changed(TEXT("shield throw damage changes signature")); Input->ShieldThrowDamage = 25.0f;
	Input->bStaffMelee = true; Changed(TEXT("staff melee changes signature")); Input->bStaffMelee = false;
	Input->Extra = TEXT("telekinesis"); Changed(TEXT("staff extra changes signature")); Input->Extra = NAME_None;
	Input->ExtraCooldownSeconds = 5.0f; Changed(TEXT("extra cooldown changes signature")); Input->ExtraCooldownSeconds = -1.0f;
	Input->ExtraMaxMass = 100.0f; Changed(TEXT("extra max mass changes signature")); Input->ExtraMaxMass = 300.0f;
	Input->bExtraLiftPlayers = false; Changed(TEXT("lifting players changes signature")); Input->bExtraLiftPlayers = true;
	Input->ExtraMaxHeight = 300.0f; Changed(TEXT("levitate's cap changes signature")); Input->ExtraMaxHeight = 500.0f;
	Input->ExtraDurationSeconds = 10.0f; Changed(TEXT("levitate's time changes signature")); Input->ExtraDurationSeconds = 6.0f;
	Input->ExtraRange = 2000.0f; Changed(TEXT("blink reach changes signature")); Input->ExtraRange = 1500.0f;
	Input->ExtraLook = TEXT("sink"); Changed(TEXT("blink look changes signature")); Input->ExtraLook = NAME_None;
	Input->ExtraHeal = 50.0f; Changed(TEXT("heal amount changes signature")); Input->ExtraHeal = 35.0f;
	Input->ExtraDashDistance = 2000.0f; Changed(TEXT("dash distance changes signature")); Input->ExtraDashDistance = 1200.0f;
	Input->ShootingStyle = TEXT("c"); Changed(TEXT("shooting style changes signature")); Input->ShootingStyle = NAME_None;
	Input->TapLook = TEXT("handFireball"); Changed(TEXT("tap look changes signature")); Input->TapLook = NAME_None;
	Input->HoldLook = TEXT("skyCall"); Changed(TEXT("hold look changes signature")); Input->HoldLook = NAME_None;
	Input->Stance = TEXT("shoulder"); Changed(TEXT("stance changes signature")); Input->Stance = NAME_None;
	Input->bOverrideStyle = true; Changed(TEXT("style choice changes signature")); Input->bOverrideStyle = false;
	Input->bOverrideColor = true; Changed(TEXT("color choice changes signature")); Input->bOverrideColor = false;
	Input->Model = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")); Changed(TEXT("selected asset changes signature")); Input->Model.Reset();
	Input->Charge.Seconds += 0.00001f; Changed(TEXT("charge precision changes signature")); Input->Charge = {};
	Input->Beam.Radius = 2.f; Changed(TEXT("beam changes signature")); Input->Beam = {};
	Input->BowStringRadiusCm = 2.f; Changed(TEXT("bow build changes signature")); Input->BowStringRadiusCm = 1.5f;
	Input->Parts.AddDefaulted(); Changed(TEXT("parts change signature")); Input->Parts.Reset();
	Input->Attachments.AddDefaulted(); Changed(TEXT("attachments change signature")); Input->Attachments.Reset();
	Input->FireSoundTrigger = TEXT("Shot"); Changed(TEXT("sounds change signature")); Input->FireSoundTrigger.Reset();
	FMantleBuilderPoint Point;
	Point.Role = TEXT("Grip_R"); Point.Transform = FTransform::Identity; Point.Guess = FTransform::Identity;
	Input->Points.Add(Point);
	const FString PointSignature = EditSignature(*Input);
	Input->Points[0].Guess.SetLocation(FVector(20.0)); Input->Points[0].Source = EMantleBuilderPointSource::Creator;
	TestEqual(TEXT("point editor metadata is irrelevant"), EditSignature(*Input), PointSignature);
	Input->Points[0].Transform.SetLocation(FVector(0.000001, 0.0, 0.0));
	TestFalse(TEXT("small point edit invalidates local test"), CanTestLocally(PointSignature, EditSignature(*Input)));
	// A selected asset can change its exported contents without changing its path or this source's properties.
	FIsolatedExport Fixture;
	USoundWave* Original = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EditorSounds/Notifications/CompileSuccess.CompileSuccess"));
	if (!TestNotNull(TEXT("saved signature sound fixture"), Original)) return false;
	const FString PackageName = Fixture.PackageFolder() / TEXT("SelectedSound");
	UPackage* Package = CreatePackage(*PackageName);
	USoundWave* Selected = DuplicateObject<USoundWave>(Original, Package, TEXT("SelectedSound"));
	if (!TestNotNull(TEXT("isolated selected sound"), Selected)) return false;
	Selected->SetFlags(RF_Public | RF_Standalone);
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*Fixture.Folder(), true);
	FSavePackageArgs Save;
	Save.TopLevelFlags = RF_Public | RF_Standalone;
	Save.SaveFlags = SAVE_NoError;
	if (!TestTrue(TEXT("selected sound initially saved"), UPackage::SavePackage(Package, Selected, *Filename, Save))) return false;
	Input->FireSound = Selected;
	const FString BeforeAssetEdit = EditSignature(*Input);
	Selected->Volume = Selected->Volume == 0.125f ? 0.25f : 0.125f;
	Package->MarkPackageDirty();
	if (!TestTrue(TEXT("selected sound edit saved at the same path"), UPackage::SavePackage(Package, Selected, *Filename, Save))) return false;
	TestFalse(TEXT("saved asset content edit invalidates local test"), CanTestLocally(BeforeAssetEdit, EditSignature(*Input)));
	return true;
}

// Every gun hold offers the flying round and the beam beside its instant shot. Picking a beam starts from a laser rifle's numbers
// and the laser element; its thickness and reach reach the document only when set, and the document passes the reader. Going back to
// the instant shot drops the element, which the reader refuses there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderV2GunBeamsTest, "Mantle.Editor.WeaponBuilderV2.GunBeamsAndRounds", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderV2GunBeamsTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderV2TestPrivate;
	using namespace MantleWeaponBuilderLogic;
	// Build expects the document to build and names why when it does not; Refused expects a refusal.
	auto Refused = [](const UMantleWeaponSource& In, FMantleWeaponDesc& Out, TArray<FText>& Messages)
	{
		return !FMantleWeaponBuilderExport::BuildDocument(In, RequiredPoints(In.Hold), TEXT("FixtureMesh"), Out, Messages);
	};
	auto Build = [this](const UMantleWeaponSource& In, FMantleWeaponDesc& Out, TArray<FText>& Messages)
	{
		const bool bBuilt = FMantleWeaponBuilderExport::BuildDocument(In, RequiredPoints(In.Hold), TEXT("FixtureMesh"), Out, Messages);
		if (!bBuilt)
		{
			for (const FText& Message : Messages) AddError(Message.ToString());
		}
		return bBuilt;
	};
	for (uint8 Index = 0; Index <= static_cast<uint8>(EMantleWeaponHold::Lmg); ++Index)
	{
		const auto Hold = static_cast<EMantleWeaponHold>(Index);
		const EMantleWeaponDocHold DocHold = ToDocHold(Hold);
		const FString HoldName = FMantleWeaponDocument::HoldName(DocHold);
		const auto& Info = FMantleWeaponDocument::GetHoldInfo(DocHold);
		TestTrue(*FString::Printf(TEXT("%s: a gun hold"), *HoldName), FMantleWeaponDocument::IsFirearmHold(DocHold) && Info.bHasEffects);
		for (const EMantleWeaponDocDelivery Delivery : { EMantleWeaponDocDelivery::Hitscan, EMantleWeaponDocDelivery::Projectile, EMantleWeaponDocDelivery::Beam })
		{
			TestTrue(*FString::Printf(TEXT("%s: the reader allows %s"), *HoldName, FMantleWeaponDocument::DeliveryName(Delivery)), Info.Deliveries.Contains(Delivery));
			TestTrue(*FString::Printf(TEXT("%s: the panel offers %s"), *HoldName, FMantleWeaponDocument::DeliveryName(Delivery)), IsDeliveryOffered(DocHold, Delivery));
		}
		TestFalse(*FString::Printf(TEXT("%s: the instant shot keeps the firearm styles"), *HoldName), PicksElement(Hold, EMantleWeaponDocDelivery::Hitscan));
		TestTrue(*FString::Printf(TEXT("%s: a flying round picks an element"), *HoldName), PicksElement(Hold, EMantleWeaponDocDelivery::Projectile));
		TestTrue(*FString::Printf(TEXT("%s: a beam picks an element"), *HoldName), PicksElement(Hold, EMantleWeaponDocDelivery::Beam));

		// The beam: a laser rifle's numbers and the laser element.
		UMantleWeaponSource* Input = Source(Hold, TEXT("Laser"), nullptr);
		SetDelivery(*Input, EMantleWeaponSourceDelivery::Beam);
		TestTrue(*FString::Printf(TEXT("%s: a beam starts from a laser rifle's numbers"), *HoldName), Input->Beam.TickRate == 10.f && Input->Beam.DamagePerSecond == 40.f
			&& Input->Beam.MaxSeconds == 5.f && Input->Beam.Radius == 0.f && Input->Beam.Range == 3000.f);
		TestTrue(*FString::Printf(TEXT("%s: a beam starts as a laser"), *HoldName), Input->bOverrideStyle && Input->Style == EMantleWeaponSourceStyle::Laser);
		FMantleWeaponDesc Desc;
		TArray<FText> Messages;
		if (!TestTrue(*FString::Printf(TEXT("%s: a laser builds"), *HoldName), Build(*Input, Desc, Messages)))
		{
			continue;
		}
		EMantleWeaponDocEffects Element = EMantleWeaponDocEffects::Arcane;
		TestTrue(TEXT("its beam"), Desc.GetDelivery() == EMantleWeaponDocDelivery::Beam && Desc.Beam.bSet);
		TestTrue(TEXT("its laser element"), Desc.GetElement(Element) && Element == EMantleWeaponDocEffects::Laser);
		TestTrue(TEXT("its reach"), Desc.Beam.Value.Range.bSet && FMath::IsNearlyEqual(Desc.Beam.Value.Range.Value, 3000.0));
		TestFalse(TEXT("a thin line writes no thickness"), Desc.Beam.Value.Radius.bSet);
		TestEqual(TEXT("its damage per second"), Desc.Beam.Value.DamagePerSecond, 40.0);

		// A flamethrower: thick and short. Both reach the document, which the reader takes.
		Input->Style = EMantleWeaponSourceStyle::Fire;
		Input->Beam.Radius = 40.f;
		Input->Beam.Range = 800.f;
		Messages.Reset();
		if (TestTrue(TEXT("a flamethrower builds"), Build(*Input, Desc, Messages)))
		{
			TestTrue(TEXT("its thickness"), Desc.Beam.Value.Radius.bSet && FMath::IsNearlyEqual(Desc.Beam.Value.Radius.Value, 40.0));
			TestTrue(TEXT("its reach"), Desc.Beam.Value.Range.bSet && FMath::IsNearlyEqual(Desc.Beam.Value.Range.Value, 800.0));
			TArray<FMantleWeaponDocError> Errors;
			TestTrue(TEXT("the reader takes the flamethrower"), FMantleWeaponDocument::Validate(Desc, Errors));
			FMantleWeaponDesc Reread;
			FString Error;
			TestTrue(TEXT("its written file reads back"), FMantleWeaponDocument::Parse(FMantleWeaponDocument::Write(Desc), Reread, Error)
				&& Reread.Beam.bSet && FMath::IsNearlyEqual(Reread.Beam.Value.Radius.Value, 40.0) && FMath::IsNearlyEqual(Reread.Beam.Value.Range.Value, 800.0));
		}
		// A reach the reader refuses is refused, never clamped.
		Input->Beam.Range = 50.f;
		Messages.Reset();
		TestTrue(TEXT("a reach under 1 m is refused"), Refused(*Input, Desc, Messages));
		Input->Beam.Range = 800.f;

		// The flying round: a launcher's numbers; the element stays.
		SetDelivery(*Input, EMantleWeaponSourceDelivery::Projectile);
		TestTrue(TEXT("a round starts from a launcher's numbers"), Input->Projectile.Speed == 4000.f && Input->Projectile.Gravity == 0.5f && Input->Projectile.BlastRadius == 250.f);
		Messages.Reset();
		if (TestTrue(TEXT("a fire launcher builds"), Build(*Input, Desc, Messages)))
		{
			TestTrue(TEXT("its round"), Desc.Projectile.bSet && !Desc.Beam.bSet && FMath::IsNearlyEqual(Desc.Projectile.Value.BlastRadius.Value, 250.0));
			TestTrue(TEXT("its fire element"), Desc.GetElement(Element) && Element == EMantleWeaponDocEffects::Fire);
			TestFalse(TEXT("no round model, no projectile mesh"), Desc.Projectile.Value.Mesh.bSet);
		}

		// Back to the instant shot: the element goes, and the gun builds with its firearm style.
		SetDelivery(*Input, EMantleWeaponSourceDelivery::Hitscan);
		TestFalse(TEXT("the instant shot drops the element"), Input->bOverrideStyle);
		TestFalse(TEXT("the style in hand is a firearm style"), FMantleWeaponDocument::IsElement(static_cast<EMantleWeaponDocEffects>(Input->Style)));
		Messages.Reset();
		if (TestTrue(TEXT("the instant shot builds"), Build(*Input, Desc, Messages)))
		{
			TestFalse(TEXT("with no element"), Desc.GetElement(Element));
			TestFalse(TEXT("and no beam"), Desc.Beam.bSet);
		}
		// A saved instant-shot gun that still names an element is refused in plain words, before the reader sees it.
		Input->bOverrideStyle = true;
		Input->Style = EMantleWeaponSourceStyle::Laser;
		Messages.Reset();
		TestTrue(TEXT("an element on the instant shot is refused"), Refused(*Input, Desc, Messages));
		TestTrue(TEXT("the creator reads why"), !Messages.IsEmpty() && Messages[0].ToString().Contains(TEXT("flying round or a beam")));
	}

	// A staff's held beam carries the thickness and reach too.
	UMantleWeaponSource* Staff = Source(EMantleWeaponHold::Staff, TEXT("Staff"), nullptr);
	Staff->Beam.Radius = 12.f;
	Staff->Beam.Range = 1500.f;
	FMantleWeaponDesc StaffDesc;
	TArray<FText> StaffMessages;
	if (TestTrue(TEXT("a thick staff beam builds"), Build(*Staff, StaffDesc, StaffMessages)))
	{
		TestTrue(TEXT("the staff's thickness"), StaffDesc.Beam.bSet && StaffDesc.Beam.Value.Radius.bSet && FMath::IsNearlyEqual(StaffDesc.Beam.Value.Radius.Value, 12.0));
		TestTrue(TEXT("the staff's reach"), StaffDesc.Beam.Value.Range.bSet && FMath::IsNearlyEqual(StaffDesc.Beam.Value.Range.Value, 1500.0));
	}
	return true;
}

#endif
