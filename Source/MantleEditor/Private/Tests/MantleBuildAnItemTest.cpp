// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarContract.h"
#include "MantleBuiltInMannequin.h"
#include "MantleItemClips.h"
#include "MantleWeaponBuilderLogic.h"
#include "MantleWeaponSource.h"
#include "SMantleBuilderFlow.h"
#include "SMantleWeaponBuilder.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// mantle #333 P2, Build an item: the first screen picks the item type and each type has its own screens; the Animations screen's slots are
// the source's clip fields; a weapon keeps no clips; a picked clip is shown as Mantle plays it. Everything is in memory.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleBuildAnItemTestPrivate
{
	TArray<FString> StepTitles(const SMantleBuilderFlow& Flow)
	{
		TArray<FString> Titles;
		for (const FMantleBuilderStep& Step : Flow.GetSteps())
		{
			Titles.Add(Step.Title.ToString());
		}
		return Titles;
	}

	/** A one-second clip made in memory on Mesh's skeleton: the pelvis turns 40 degrees. */
	UAnimSequence* MakeItemClip(USkeletalMesh* Mesh, const TCHAR* Name)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/__MantleBuildAnItemTest/%s"), Name));
		UAnimSequence* Sequence = NewObject<UAnimSequence>(Package, Name, RF_Public | RF_Standalone | RF_Transient);
		Sequence->SetSkeleton(Mesh->GetSkeleton());
		Sequence->SetPreviewMesh(Mesh);
		const FReferenceSkeleton& Reference = Mesh->GetRefSkeleton();
		const int32 Index = Reference.FindRawBoneIndex(TEXT("pelvis"));
		IAnimationDataController& Controller = Sequence->GetController();
		Controller.InitializeModel();
		Controller.OpenBracket(FText::FromString(TEXT("Build an item test")), false);
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(FFrameNumber(30), false);
		if (Index != INDEX_NONE)
		{
			const FTransform Ref = Reference.GetRawRefBonePose()[Index];
			TArray<FVector> Positions;
			TArray<FQuat> Rotations;
			TArray<FVector> Scales;
			for (int32 Key = 0; Key <= 30; ++Key)
			{
				Positions.Add(Ref.GetTranslation());
				Rotations.Add(FQuat(FVector::UpVector, FMath::DegreesToRadians(40.0 * Key / 30)) * Ref.GetRotation());
				Scales.Add(FVector::OneVector);
			}
			Controller.AddBoneCurve(TEXT("pelvis"), false);
			Controller.SetBoneTrackKeys(TEXT("pelvis"), Positions, Rotations, Scales, false);
		}
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);
		return Sequence;
	}

	void DiscardClip(UObject* Object)
	{
		Object->ClearFlags(RF_Public | RF_Standalone);
		Object->MarkAsGarbage();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemScreensTest, "Mantle.Editor.BuildAnItem.EachTypeHasItsOwnScreensAndAWeaponKeepsNoClips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemScreensTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderLogic;
	using namespace MantleBuildAnItemTestPrivate;
	TestTrue(TEXT("a consumable takes clips"), TakesClips(EMantleWeaponHold::Consumable));
	TestFalse(TEXT("a rifle does not"), TakesClips(EMantleWeaponHold::Rifle));

	TSharedRef<SMantleWeaponBuilder> Builder = SNew(SMantleWeaponBuilder);
	const TArray<FString> Weapon = StepTitles(*Builder->Flow);
	TestEqual(TEXT("the first screen asks the type"), Weapon[0], FString(TEXT("What kind of item?")));
	TestTrue(TEXT("a weapon picks its kind next"), Weapon.Contains(TEXT("What kind of weapon?")));
	TestFalse(TEXT("a weapon has no Animations screen"), Weapon.Contains(TEXT("Animations")));

	Builder->SetHold(EMantleWeaponHold::Pistol);
	Builder->SetItemType(EItemType::Consumable);
	TestTrue(TEXT("the consumable hold is chosen"), Builder->Working->Hold == EMantleWeaponHold::Consumable);
	const TArray<FString> Consumable = StepTitles(*Builder->Flow);
	TestFalse(TEXT("a consumable has no weapon kind"), Consumable.Contains(TEXT("What kind of weapon?")));
	TestFalse(TEXT("nor parts and sound"), Consumable.Contains(TEXT("Parts and sound")));
	TestTrue(TEXT("it has the Animations screen"), Consumable.Contains(TEXT("Animations")));

	Builder->Working->ClipUse = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/__MantleBuildAnItemTest/AS_Sip.AS_Sip")));
	Builder->SetItemType(EItemType::Weapon);
	TestTrue(TEXT("back to the weapon hold chosen before"), Builder->Working->Hold == EMantleWeaponHold::Pistol);
	TestTrue(TEXT("a weapon keeps no clips"), Builder->Working->ClipUse.IsNull());
	TestTrue(TEXT("the weapon screens are back"), StepTitles(*Builder->Flow) == Weapon);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemSlotsTest, "Mantle.Editor.BuildAnItem.TheFourSlotsAreTheSourcesClipFields",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemSlotsTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FMantleClipSlotsModel> Model = FMantleItemClips::MakeModel();
	TArray<FString> Labels;
	for (const FMantleClipSlotDef& Def : Model->Slots)
	{
		Labels.Add(Def.Label.ToString());
		TestFalse(TEXT("every slot is optional"), Def.bRequired);
		TestEqual(TEXT("and holds one clip"), Def.MaxClips, 1);
	}
	TestEqual(TEXT("Hold, Use, Equip, Put away"), FString::Join(Labels, TEXT(",")), FString(TEXT("Hold,Use,Equip,Put away")));
	TestTrue(TEXT("the preview has a body"), Model->PreviewMesh.IsValid());

	UMantleWeaponSource* Source = NewObject<UMantleWeaponSource>(GetTransientPackage());
	const FSoftObjectPath Sip(TEXT("/Game/__MantleBuildAnItemTest/AS_Sip.AS_Sip"));
	const FSoftObjectPath Away(TEXT("/Game/__MantleBuildAnItemTest/AS_Away.AS_Away"));
	Source->ClipUse = TSoftObjectPtr<UAnimSequence>(Sip);
	FMantleItemClips::ReadSource(*Model, *Source);
	TestEqual(TEXT("the source's clip shows in its slot"), Model->TotalClips(), 1);
	Model->SetClip(TEXT("putAway"), 0, Away);
	Model->RemoveClip(TEXT("use"), 0);
	FMantleItemClips::WriteSource(*Model, *Source);
	TestTrue(TEXT("a removed clip leaves its field"), Source->ClipUse.IsNull());
	TestEqual(TEXT("a picked clip reaches its field"), Source->ClipPutAway.ToSoftObjectPath().ToString(), Away.ToString());
	TestTrue(TEXT("the other fields stay empty"), Source->ClipHold.IsNull() && Source->ClipEquip.IsNull());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemPreviewTest, "Mantle.Editor.BuildAnItem.AUefnClipIsShownAsItIs",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemPreviewTest::RunTest(const FString& Parameters)
{
	using namespace MantleBuildAnItemTestPrivate;
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin))
	{
		return false;
	}
	UAnimSequence* Clip = MakeItemClip(Mannequin, TEXT("AS_ItemUefn"));
	USkeletalMesh* Body = Mannequin;
	TStrongObjectPtr<UAnimSequence> Kept;
	UAnimSequence* Shown = FMantleItemClips::MakePreview(Clip, Body, Kept, Error);
	TestTrue(FString::Printf(TEXT("a UEFN clip is shown as it is (%s)"), *Error), Shown == Clip);
	TestTrue(TEXT("on a body of its skeleton"), Body && Body->GetSkeleton() == Clip->GetSkeleton());
	const TSharedRef<FMantleClipSlotsModel> Model = FMantleItemClips::MakeModel();
	Model->SetClip(TEXT("use"), 0, FSoftObjectPath(Clip));
	TestEqual(TEXT("and has no problem"), FMantleItemClips::Problems(*Model), FString());
	DiscardClip(Clip);
	return true;
}

#endif
