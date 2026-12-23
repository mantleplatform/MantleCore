// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAssetCleanup.h"
#include "MantleAvatarContract.h"
#include "MantleBuilderKind.h"
#include "MantleBuiltInMannequin.h"
#include "MantleHandAttach.h"
#include "MantleItemClips.h"
#include "MantlePlaceAssetConverter.h"
#include "MantlePreviewExport.h"
#include "MantleWeaponBuilderExport.h"
#include "MantleWeaponBuilderKind.h"
#include "MantleWeaponBuilderLogic.h"
#include "MantleWeaponDocument.h"
#include "MantleWeaponSource.h"
#include "SMantleBuilderFlow.h"
#include "SMantleWeaponBuilder.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "Widgets/Text/STextBlock.h"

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

	/** Whether Widget or anything in it that is not collapsed is a text saying Text. */
	bool ShowsText(const TSharedRef<SWidget>& Widget, const FString& Text)
	{
		if (Widget->GetVisibility() == EVisibility::Collapsed)
		{
			return false;
		}
		if (Widget->GetType() == FName(TEXT("STextBlock")) && StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString() == Text)
		{
			return true;
		}
		FChildren* Children = Widget->GetAllChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			if (ShowsText(Children->GetChildAt(Index), Text))
			{
				return true;
			}
		}
		return false;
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
	Builder->SetItemType(EItemType::Item);
	TestTrue(TEXT("the usable item hold is chosen"), Builder->Working->Hold == EMantleWeaponHold::Item);
	TestFalse(TEXT("its clips stay"), Builder->Working->ClipUse.IsNull());
	const TArray<FString> Usable = StepTitles(*Builder->Flow);
	TestTrue(TEXT("a usable item has the Animations screen"), Usable.Contains(TEXT("Animations")));
	TestFalse(TEXT("and nothing about an attack, an effect or a weapon kind"),
		Usable.Contains(TEXT("Use and effect")) || Usable.Contains(TEXT("Attack and effect")) || Usable.Contains(TEXT("What kind of weapon?")) || Usable.Contains(TEXT("Parts and sound")));
	Builder->SetItemType(EItemType::Weapon);
	TestTrue(TEXT("back to the weapon hold chosen before"), Builder->Working->Hold == EMantleWeaponHold::Pistol);
	TestTrue(TEXT("a weapon keeps no clips"), Builder->Working->ClipUse.IsNull());
	TestTrue(TEXT("the weapon screens are back"), StepTitles(*Builder->Flow) == Weapon);
	return true;
}

// The Melee key's strike can be set on every item HasStrike names: a gun, a consumable and a usable item, and not on a sword.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemStrikeRowsTest, "Mantle.Editor.BuildAnItem.EveryItemThatStrikesShowsItsNumbers",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemStrikeRowsTest::RunTest(const FString& Parameters)
{
	using namespace MantleBuildAnItemTestPrivate;
	const TPair<EMantleWeaponHold, const TCHAR*> Screens[] = {
		{ EMantleWeaponHold::Rifle, TEXT("Attack and effect") },
		{ EMantleWeaponHold::Consumable, TEXT("Use and effect") },
		{ EMantleWeaponHold::Item, TEXT("Melee strike") },
		{ EMantleWeaponHold::Melee1h, TEXT("Attack and effect") },
	};
	const TSharedRef<SMantleWeaponBuilder> Builder = SNew(SMantleWeaponBuilder);
	for (const TPair<EMantleWeaponHold, const TCHAR*>& Screen : Screens)
	{
		Builder->SetHold(Screen.Key);
		const FMantleBuilderStep* Step = Builder->Flow->GetSteps().FindByPredicate([&Screen](const FMantleBuilderStep& Each) { return Each.Title.ToString() == Screen.Value; });
		if (!TestNotNull(FString::Printf(TEXT("hold %d has the screen %s"), static_cast<int32>(Screen.Key), Screen.Value), Step))
		{
			continue;
		}
		const TSharedRef<SWidget> Content = Step->MakeContent();
		// A bound visibility is first asked for in the layout pass; before one, every row reads as visible.
		Content->SlatePrepass(1.0f);
		const bool bExpected = MantleWeaponBuilderLogic::HasStrike(*Builder->Working);
		TestEqual(TEXT("only the sword has no strike"), bExpected, Screen.Key != EMantleWeaponHold::Melee1h);
		for (const TCHAR* Label : { TEXT("Melee strike damage (0–1000)"), TEXT("Melee strike reach (50–1000 cm)"), TEXT("Melee strike knockback (0–5000 cm/s)") })
		{
			TestEqual(FString::Printf(TEXT("hold %d shows %s"), static_cast<int32>(Screen.Key), Label), ShowsText(Content, Label), bExpected);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemUsableTest, "Mantle.Editor.BuildAnItem.AUsableItemExportsNoAttackAndNoEffect",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemUsableTest::RunTest(const FString& Parameters)
{
	UMantleWeaponSource* Source = NewObject<UMantleWeaponSource>(GetTransientPackage());
	Source->DisplayName = TEXT("Lantern");
	Source->Hold = EMantleWeaponHold::Item;
	Source->ClipHold = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/__MantleBuildAnItemTest/AS_Carry.AS_Carry")));
	TMap<FName, FTransform> Points;
	Points.Add(FName(TEXT("Grip")), FTransform(FVector(0.0, 0.0, -6.0)));
	// With the grip point and without it: the point is optional.
	for (const TMap<FName, FTransform>& Placed : { Points, TMap<FName, FTransform>() })
	{
		FMantleWeaponDesc Desc;
		TArray<FText> Messages;
		if (!TestTrue(TEXT("a usable item builds"), FMantleWeaponBuilderExport::BuildDocument(*Source, Placed, TEXT("FixtureMesh"), Desc, Messages)))
		{
			for (const FText& Message : Messages) AddError(Message.ToString());
			return true;
		}
		TestTrue(TEXT("hold item, delivery signal"), Desc.GetHold() == EMantleWeaponDocHold::Item && Desc.GetDelivery() == EMantleWeaponDocDelivery::Signal);
		TestTrue(TEXT("its clip is named"), Desc.bClips && !Desc.ClipHold.IsEmpty());
		TestEqual(TEXT("the grip is written only when placed"), Desc.Socket(EMantleWeaponDocSocket::Grip).bSet, Placed.Num() > 0);
		const FString Json = FMantleWeaponDocument::Write(Desc);
		TestFalse(TEXT("no fire, consumable or effect moment"),
			Json.Contains(TEXT("\"fire\"")) || Json.Contains(TEXT("\"consumable\"")) || Json.Contains(TEXT("\"useEffectSeconds\"")));
		FMantleWeaponDesc Back;
		FString Error;
		const bool bRead = FMantleWeaponDocument::Parse(Json, Back, Error);
		TestTrue(FString::Printf(TEXT("the document reads back (%s)"), *Error), bRead);
	}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemRetargetPreviewTest, "Mantle.Editor.BuildAnItem.AnotherMannequinsClipIsShownRetargeted",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemRetargetPreviewTest::RunTest(const FString& Parameters)
{
	using namespace MantleBuildAnItemTestPrivate;
	USkeletalMesh* Manny = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/UE5_Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Manny)
	{
		AddInfo(TEXT("this project has no UE5 Mannequin: nothing to retarget"));
		return true;
	}
	// The engine's own noise about a clip made in memory and its retargeted copies: it has no curves, and compression starts before
	// the copy's import data has loaded.
	AddExpectedMessagePlain(TEXT("No animation curves found for retargeting"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	AddExpectedMessagePlain(TEXT("EnsureDependenciesAreLoaded"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	// Named afresh and not discarded: the editor still holds a handle to a retargeted clip's source, and destroying it warns in a later test.
	UAnimSequence* Clip = MakeItemClip(Manny, *FString::Printf(TEXT("AS_ItemUe5_%s"), *FGuid::NewGuid().ToString()));
	USkeletalMesh* Body = nullptr;
	TStrongObjectPtr<UAnimSequence> Kept;
	FString Error;
	UAnimSequence* Shown = FMantleItemClips::MakePreview(Clip, Body, Kept, Error);
	if (TestNotNull(FString::Printf(TEXT("the retargeted preview (%s)"), *Error), Shown))
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		TestTrue(TEXT("it is a copy that is still there"), Shown != Clip && Kept.Get() == Shown && IsValid(Shown));
		TestTrue(TEXT("on the UEFN mannequin it plays on"), Body && Body != Manny && Shown->GetSkeleton() == Body->GetSkeleton());
		TestTrue(TEXT("and as long as the clip"), FMath::IsNearlyEqual(Shown->GetPlayLength(), Clip->GetPlayLength(), 0.05f));
		TArray<FTransform> Moved;
		const int32 Pelvis = Body->GetRefSkeleton().FindRawBoneIndex(TEXT("pelvis"));
		if (TestTrue(TEXT("with a pelvis"), Pelvis != INDEX_NONE))
		{
			FTransform Start, End;
			Shown->GetBoneTransform(Start, FSkeletonPoseBoneIndex(Body->GetSkeleton()->GetReferenceSkeleton().FindRawBoneIndex(TEXT("pelvis"))), FAnimExtractContext(0.0), true);
			Shown->GetBoneTransform(End, FSkeletonPoseBoneIndex(Body->GetSkeleton()->GetReferenceSkeleton().FindRawBoneIndex(TEXT("pelvis"))), FAnimExtractContext(1.0), true);
			TestTrue(TEXT("that keeps the pelvis turn"), Start.GetRotation().AngularDistance(End.GetRotation()) > FMath::DegreesToRadians(20.0));
		}
	}
	Clip->GetOutermost()->SetDirtyFlag(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemHeldTest, "Mantle.Editor.BuildAnItem.ThePreviewHoldsTheGripInThePalm",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemHeldTest::RunTest(const FString& Parameters)
{
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin) || !TestNotNull(TEXT("a model"), Cube))
	{
		return false;
	}
	UMantleWeaponSource* Source = NewObject<UMantleWeaponSource>(GetTransientPackage());
	Source->Hold = EMantleWeaponHold::Item;
	Source->Model = Cube;
	Source->bScaleOverridden = true;
	Source->FitScale = 0.2f;
	FMantleBuilderPoint& Grip = Source->Points.AddDefaulted_GetRef();
	Grip.Role = TEXT("Grip");
	Grip.Transform = FTransform(FVector(10.0, 5.0, -30.0));
	Grip.Source = EMantleBuilderPointSource::Creator;

	const FMantlePreviewHeldItem Held = FMantleItemClips::HeldItem(*Source, Cube, Mannequin);
	const MantleHandAttach::FPalm Palm = MantleHandAttach::FindPalm(*Mannequin, false);
	TestTrue(TEXT("the model is held"), Held.Mesh.Get() == Cube);
	TestEqual(TEXT("where the game holds it"), Held.Socket, Palm.Where);
	const FVector GripAt = Held.Local.TransformPosition(Grip.Transform.GetLocation());
	TestTrue(FString::Printf(TEXT("its grip point in the palm (%s)"), *GripAt.ToString()), GripAt.Equals(Palm.Offset.GetLocation(), 0.01));
	TestTrue(TEXT("at the fitted size"), Held.Local.GetScale3D().GetAbs().Equals(FVector(0.2), 0.001));
	TestTrue(TEXT("nothing held without a model"), !FMantleItemClips::HeldItem(*Source, nullptr, Mannequin).Mesh.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemDefaultGripTest, "Mantle.Editor.BuildAnItem.AnUnmovedGripIsNotWrittenAndIsTheGamesDefault",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemDefaultGripTest::RunTest(const FString& Parameters)
{
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin) || !TestNotNull(TEXT("a model"), Cube))
	{
		return false;
	}
	const FString Name = TEXT("MantleDefaultGripTest");
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("MantleWeapons") / Name);
	ON_SCOPE_EXIT
	{
		for (const TCHAR* Prefix : { TEXT("SKM_"), TEXT("SK_") })
		{
			const FString Asset = Prefix + Name;
			if (UPackage* Package = FindPackage(nullptr, *(FString(TEXT("/Game/MantleWeapons/")) / Name / Asset)))
			{
				if (UObject* Found = FindObject<UObject>(Package, *Asset))
				{
					FMantleAssetCleanup::MoveAside({ Found });
				}
			}
		}
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
	};

	for (const EMantleWeaponHold Hold : { EMantleWeaponHold::Item, EMantleWeaponHold::Consumable })
	{
		UMantleWeaponSource* Source = NewObject<UMantleWeaponSource>(GetTransientPackage());
		Source->DisplayName = Name;
		Source->Hold = Hold;
		Source->Model = Cube;
		Source->bScaleOverridden = true;
		Source->FitScale = 0.2f;
		Source->FlipRotation = FQuat(FVector::RightVector, UE_DOUBLE_HALF_PI / 3.0);
		// Left over from a gun: not part of the item, so it must not move the mesh's bounds.
		FMantleWeaponSourcePart& Leftover = Source->Parts.AddDefaulted_GetRef();
		Leftover.Model = Cube;
		Leftover.InBody = FTransform(FVector(300.0, 0.0, -200.0));
		Source->MagazineSections.Add(Cube);

		// The builder's own points, as it keeps them in the source: guesses.
		FMantleWeaponBuilderKind Kind(MantleWeaponBuilderLogic::ToFitHold(Hold));
		Kind.SetFlipRotation(Source->FlipRotation);
		Kind.SetScaleOverride(Source->FitScale);
		Source->Points = MantleBuilderPoints::MergeGuesses({}, Kind.GuessPoints(Cube));
		FMantleBuilderPoint* Grip = Source->Points.FindByPredicate([](const FMantleBuilderPoint& Point) { return Point.Role == FName(TEXT("Grip")); });
		if (!TestNotNull(TEXT("the builder shows a grip"), Grip))
		{
			return true;
		}

		// Exports the source and returns whether its document has a grip.
		auto ExportsAGrip = [&]() -> TOptional<bool>
		{
			TArray<FText> Messages;
			FString Json;
			TSharedPtr<FJsonObject> Root;
			if (!FMantleWeaponBuilderExport::Export(*Source, Messages) || !FFileHelper::LoadFileToString(Json, *(Folder / (Name + TEXT(".weapon.json"))))
				|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
			{
				for (const FText& Message : Messages) AddError(Message.ToString());
				return {};
			}
			const TSharedPtr<FJsonObject>* Sockets = nullptr;
			return Root->TryGetObjectField(TEXT("sockets"), Sockets) && (*Sockets)->HasField(TEXT("grip"));
		};

		const TOptional<bool> Unmoved = ExportsAGrip();
		if (!TestTrue(TEXT("it exports"), Unmoved.IsSet()))
		{
			return true;
		}
		TestFalse(TEXT("an unmoved grip is not written"), Unmoved.GetValue());

		// The spot step four shows is the game's default on the exported mesh.
		const USkeletalMesh* Item = LoadObject<USkeletalMesh>(nullptr, *FString::Printf(TEXT("/Game/MantleWeapons/%s/SKM_%s.SKM_%s"), *Name, *Name, *Name));
		if (!TestNotNull(TEXT("the exported mesh"), Item))
		{
			return true;
		}
		const FTransform Default = MantleHandAttach::DefaultGripInMesh(Item->GetImportedBounds().GetBox(), false);
		const FTransform MeshToWeapon = Kind.GetLastFit().MeshToWeapon;
		const FVector ShownAt = MeshToWeapon.TransformPosition(Grip->Transform.GetLocation());
		TestTrue(FString::Printf(TEXT("shown at the default spot (%s, %s)"), *ShownAt.ToString(), *Default.GetLocation().ToString()),
			ShownAt.Equals(Default.GetLocation(), 0.01));
		TestTrue(TEXT("with its turn"), (MeshToWeapon.GetRotation() * Grip->Transform.GetRotation()).Equals(Default.GetRotation(), 0.001));
		const FMantlePreviewHeldItem Held = FMantleItemClips::HeldItem(*Source, Cube, Mannequin);
		const FTransform Expected = MeshToWeapon * Default.Inverse() * MantleHandAttach::FindPalm(*Mannequin, false).Offset;
		TestTrue(TEXT("the preview holds it as the game will"), Held.Local.Equals(Expected, 0.01));

		Grip->Transform.AddToTranslation(FVector(0.0, 0.0, 10.0));
		Grip->Source = EMantleBuilderPointSource::Creator;
		TestTrue(TEXT("a moved grip is written"), ExportsAGrip().Get(false));
		Grip->ResetToGuess();
		TestFalse(TEXT("and not once reset"), ExportsAGrip().Get(true));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemBundleClipsTest, "Mantle.Editor.BuildAnItem.TestLocallyCarriesTheItemsClips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemBundleClipsTest::RunTest(const FString& Parameters)
{
	using namespace MantleBuildAnItemTestPrivate;
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin) || !TestNotNull(TEXT("a model"), Cube))
	{
		return false;
	}
	const FString Name = TEXT("MantleBundleClipsTest");
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("MantleWeapons") / Name);
	UAnimSequence* Sip = MakeItemClip(Mannequin, TEXT("AS_BundleSip"));
	// The export saves a copy of the clip into the item's folder, and a copy of a transient clip cannot be saved.
	Sip->ClearFlags(RF_Transient);
	TArray<FString> Made = { TEXT("SKM_") + Name, TEXT("SK_") + Name };
	ON_SCOPE_EXIT
	{
		for (const FString& Asset : Made)
		{
			if (UPackage* Package = FindPackage(nullptr, *(FString(TEXT("/Game/MantleWeapons/")) / Name / Asset)))
			{
				if (UObject* Found = FindObject<UObject>(Package, *Asset))
				{
					FMantleAssetCleanup::MoveAside({ Found });
				}
			}
		}
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		DiscardClip(Sip);
	};

	UMantleWeaponSource* Source = NewObject<UMantleWeaponSource>(GetTransientPackage());
	Source->DisplayName = Name;
	Source->Hold = EMantleWeaponHold::Consumable;
	Source->Model = Cube;
	Source->bScaleOverridden = true;
	Source->FitScale = 0.2f;
	Source->ClipUse = Sip;
	TArray<FText> Messages;
	FString Json;
	TSharedPtr<FJsonObject> Root;
	if (!FMantleWeaponBuilderExport::Export(*Source, Messages) || !FFileHelper::LoadFileToString(Json, *(Folder / (Name + TEXT(".weapon.json"))))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
	{
		for (const FText& Message : Messages) AddError(Message.ToString());
		AddError(TEXT("the item did not export"));
		return false;
	}
	const TSharedPtr<FJsonObject>* Clips = nullptr;
	FString LocalName;
	if (!TestTrue(TEXT("the settings file names the Use clip"), Root->TryGetObjectField(TEXT("clips"), Clips) && (*Clips)->TryGetStringField(TEXT("use"), LocalName)))
	{
		return false;
	}
	Made.Add(LocalName);

	FMantlePlaceAssetConverter Converter;
	FMantlePlaceAssetSet Set;
	TMap<FString, FString> ClipKeys;
	TestTrue(TEXT("the clips convert"), FMantlePreviewExport::ConvertWeaponClips(FMantleWeaponToTry::FromBuilderName(Name), Json, Converter, Set, ClipKeys));
	for (const FMantleValidationIssue& Issue : Set.Issues)
	{
		AddInfo(Issue.Problem);
	}
	if (!TestEqual(TEXT("one clip, under the file's local name"), ClipKeys.Num(), 1) || !TestTrue(TEXT("that name"), ClipKeys.Contains(LocalName)))
	{
		return false;
	}
	TArray<FMantlePlaceUpload> Uploads;
	FString TakeError;
	TestTrue(TEXT("the clips are handed out to cook"), Set.TakeUploads(EMantlePlaceUploadStage::AnimClip, Uploads, TakeError));
	TestTrue(TEXT("with the item's clip among them"), Uploads.Num() == 1 && Uploads[0].Key == ClipKeys[LocalName] && Uploads[0].Bytes.Num() > 0);

	TMap<FString, FString> None;
	FMantlePlaceAssetSet Empty;
	TestTrue(TEXT("a file without clips adds none"),
		FMantlePreviewExport::ConvertWeaponClips(FMantleWeaponToTry::FromBuilderName(Name), TEXT("{\"name\":\"x\"}"), Converter, Empty, None) && None.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleBuildAnItemTurnTest, "Mantle.Editor.BuildAnItem.AnUprightTorchCanBeTurnedForward",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleBuildAnItemTurnTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderLogic;

	// The three turns together reach all 24 ways of standing a model.
	TArray<FQuat> Reached = { FQuat::Identity };
	for (int32 Index = 0; Index < Reached.Num() && Reached.Num() <= 24; ++Index)
	{
		for (const EQuarterTurn Turn : { EQuarterTurn::Around, EQuarterTurn::Forward, EQuarterTurn::Sideways })
		{
			const FQuat Next = (QuarterTurn(Turn) * Reached[Index]).GetNormalized();
			const bool bKnown = Reached.ContainsByPredicate([&Next](const FQuat& Each)
			{
				return Each.RotateVector(FVector::ForwardVector).Equals(Next.RotateVector(FVector::ForwardVector), 0.01)
					&& Each.RotateVector(FVector::UpVector).Equals(Next.RotateVector(FVector::UpVector), 0.01);
			});
			if (!bKnown)
			{
				Reached.Add(Next);
			}
		}
	}
	TestEqual(TEXT("every way round"), Reached.Num(), 24);

	// A torch standing upright: a cube drawn out along Z.
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("the engine cube"), Cube))
	{
		return false;
	}
	UStaticMesh* Torch = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	FMeshDescription* Description = Torch->GetMeshDescription(0);
	if (!TestNotNull(TEXT("its shape"), Description))
	{
		return false;
	}
	{
		TVertexAttributesRef<FVector3f> Positions = FStaticMeshAttributes(*Description).GetVertexPositions();
		for (const FVertexID Vertex : Description->Vertices().GetElementIDs())
		{
			Positions[Vertex] *= FVector3f(0.05f, 0.05f, 0.3f);
		}
		Torch->CommitMeshDescription(0);
		Torch->Build(true);
	}

	const FString Name = TEXT("MantleTorchTurnTest");
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("MantleWeapons") / Name);
	ON_SCOPE_EXIT
	{
		for (const TCHAR* Prefix : { TEXT("SKM_"), TEXT("SK_") })
		{
			const FString Asset = Prefix + Name;
			if (UPackage* Package = FindPackage(nullptr, *(FString(TEXT("/Game/MantleWeapons/")) / Name / Asset)))
			{
				if (UObject* Found = FindObject<UObject>(Package, *Asset))
				{
					FMantleAssetCleanup::MoveAside({ Found });
				}
			}
		}
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
	};

	const TSharedRef<SMantleWeaponBuilder> Builder = SNew(SMantleWeaponBuilder);
	Builder->SetItemType(EItemType::Item);
	Builder->Working->DisplayName = Name;
	Builder->SetModel(Torch);
	const FVector Top = FVector::UpVector;
	TestTrue(TEXT("it starts upright"), Builder->Kind->GetLastFit().MeshToWeapon.GetRotation().RotateVector(Top).Equals(FVector::UpVector, 0.001));
	Builder->TurnFit(QuarterTurn(EQuarterTurn::Forward));
	TestTrue(TEXT("turned, its top points forward"), Builder->Kind->GetLastFit().MeshToWeapon.GetRotation().RotateVector(Top).Equals(FVector::ForwardVector, 0.001));
	TestTrue(TEXT("the source keeps the turn"), Builder->Working->FlipRotation.RotateVector(Top).Equals(FVector::ForwardVector, 0.001));

	TArray<FText> Messages;
	if (!TestTrue(TEXT("it exports"), FMantleWeaponBuilderExport::Export(*Builder->Working, Messages)))
	{
		for (const FText& Message : Messages) AddError(Message.ToString());
		return true;
	}
	const USkeletalMesh* Item = LoadObject<USkeletalMesh>(nullptr, *FString::Printf(TEXT("/Game/MantleWeapons/%s/SKM_%s.SKM_%s"), *Name, *Name, *Name));
	if (TestNotNull(TEXT("the exported mesh"), Item))
	{
		const FVector Size = Item->GetImportedBounds().GetBox().GetSize();
		TestTrue(FString::Printf(TEXT("saved pointing forward (%s)"), *Size.ToString()), Size.X > 4.0 * Size.Y && Size.X > 4.0 * Size.Z);
	}
	return true;
}

#endif
