// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarContract.h"
#include "MantleBuiltInMannequin.h"
#include "MantleWeaponBuilderExport.h"
#include "MantleConsumableEffect.h"
#include "MantleWeaponBuilderLogic.h"
#include "MantleWeaponDocument.h"
#include "MantleWeaponSource.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "AssetCompilingManager.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace MantleWeaponBuilderConsumableTestPrivate
{
	UMantleWeaponSource* MakeConsumable(EMantleWeaponSourceUseStyle Style)
	{
		UMantleWeaponSource* Out = NewObject<UMantleWeaponSource>();
		Out->DisplayName = TEXT("Health potion");
		Out->Hold = EMantleWeaponHold::Consumable;
		Out->Consumable.Style = Style;
		return Out;
	}

	TMap<FName, FTransform> GripPoint()
	{
		TMap<FName, FTransform> Points;
		Points.Add(FName(TEXT("Grip")), FTransform(FQuat::Identity, FVector(0.0, 0.0, -6.0)));
		return Points;
	}

	/** A clip of Frames frames at 30 per second, made in memory on Mesh's skeleton; only its length matters here. */
	UAnimSequence* MakeTimedClip(USkeletalMesh* Mesh, const TCHAR* Name, const int32 Frames)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/__MantleEffectTest/%s"), Name));
		UAnimSequence* Sequence = NewObject<UAnimSequence>(Package, Name, RF_Public | RF_Standalone | RF_Transient);
		Sequence->SetSkeleton(Mesh->GetSkeleton());
		Sequence->SetPreviewMesh(Mesh);
		IAnimationDataController& Controller = Sequence->GetController();
		Controller.InitializeModel();
		Controller.OpenBracket(FText::FromString(TEXT("Consumable effect test")), false);
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(FFrameNumber(Frames), false);
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);
		return Sequence;
	}
}

// #1025: a consumable builds a use document (no fire), in both styles, and the document survives a write and a read.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderConsumableTest, "Mantle.Editor.WeaponBuilderConsumable.ExportsBothStyles", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderConsumableTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderConsumableTestPrivate;
	for (const EMantleWeaponSourceUseStyle Style : { EMantleWeaponSourceUseStyle::EatDrink, EMantleWeaponSourceUseStyle::Use })
	{
		UMantleWeaponSource* Input = MakeConsumable(Style);
		FMantleWeaponDesc Desc;
		TArray<FText> Messages;
		const bool bBuilt = FMantleWeaponBuilderExport::BuildDocument(*Input, GripPoint(), TEXT("FixtureMesh"), Desc, Messages);
		if (!TestTrue(TEXT("a consumable builds"), bBuilt)) { for (const FText& Message : Messages) AddError(Message.ToString()); continue; }
		TestTrue(TEXT("hold is consumable"), Desc.GetHold() == EMantleWeaponDocHold::Consumable);
		TestTrue(TEXT("delivery is use"), Desc.GetDelivery() == EMantleWeaponDocDelivery::Use);
		TestTrue(TEXT("it has the consumable block"), Desc.Consumable.bSet);
		TestEqual(TEXT("the heal default"), Desc.Consumable.Value.Heal.Value, 50.0);
		TestEqual(TEXT("one use"), Desc.Consumable.Value.Uses.Value, 1);
		TestFalse(TEXT("the use time is the clip's own"), Desc.Consumable.Value.UseSeconds.bSet);
		TestTrue(TEXT("it writes the grip"), Desc.Socket(EMantleWeaponDocSocket::Grip).bSet);

		const FString Json = FMantleWeaponDocument::Write(Desc);
		TestFalse(TEXT("a use document writes no fire"), Json.Contains(TEXT("\"fire\"")));
		TestTrue(TEXT("it names the style"), Json.Contains(Style == EMantleWeaponSourceUseStyle::EatDrink ? TEXT("\"eatDrink\"") : TEXT("\"use\"")));
		FMantleWeaponDesc Back;
		FString Error;
		if (TestTrue(TEXT("the document reads back"), FMantleWeaponDocument::Parse(Json, Back, Error)))
		{
			TestEqual(TEXT("and writes the same text"), FMantleWeaponDocument::Write(Back), Json);
		}
		else
		{
			AddError(Error);
		}
	}
	return true;
}

// A use time the creator sets is written; numbers outside the allowed ranges are refused with a message, not clamped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderConsumableRangesTest, "Mantle.Editor.WeaponBuilderConsumable.RefusesBadNumbers", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderConsumableRangesTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderConsumableTestPrivate;
	UMantleWeaponSource* Input = MakeConsumable(EMantleWeaponSourceUseStyle::Use);
	Input->Consumable.bOverrideUseSeconds = true;
	Input->Consumable.UseSeconds = 2.0f;
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	TestTrue(TEXT("a chosen use time builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, GripPoint(), TEXT("FixtureMesh"), Desc, Messages));
	TestTrue(TEXT("and is written"), Desc.Consumable.Value.UseSeconds.bSet && FMath::IsNearlyEqual(Desc.Consumable.Value.UseSeconds.Value, 2.0));

	const auto Refused = [&](TFunction<void(FMantleWeaponSourceConsumable&)> Break, const TCHAR* What)
	{
		UMantleWeaponSource* Bad = MakeConsumable(EMantleWeaponSourceUseStyle::EatDrink);
		Break(Bad->Consumable);
		FMantleWeaponDesc Out;
		TArray<FText> Why;
		TestFalse(What, FMantleWeaponBuilderExport::BuildDocument(*Bad, GripPoint(), TEXT("FixtureMesh"), Out, Why));
		TestTrue(TEXT("with a message"), Why.Num() > 0);
	};
	Refused([](FMantleWeaponSourceConsumable& C) { C.Heal = 1001.f; }, TEXT("heal above 1000"));
	Refused([](FMantleWeaponSourceConsumable& C) { C.Heal = 0.f; }, TEXT("heal of 0 (use effect none instead)"));
	Refused([](FMantleWeaponSourceConsumable& C) { C.Uses = 0; }, TEXT("no uses"));
	Refused([](FMantleWeaponSourceConsumable& C) { C.bOverrideUseSeconds = true; C.UseSeconds = 0.1f; }, TEXT("use time below 0.5"));
	Refused([](FMantleWeaponSourceConsumable& C) { C.CooldownSeconds = 601.f; }, TEXT("cooldown above 600"));
	return true;
}

// "No effect" is explicit: effect none writes no heal, and the document reads back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderConsumableNoEffectTest, "Mantle.Editor.WeaponBuilderConsumable.NoEffectIsExplicit", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderConsumableNoEffectTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderConsumableTestPrivate;
	UMantleWeaponSource* Input = MakeConsumable(EMantleWeaponSourceUseStyle::Use);
	Input->Consumable.Effect = EMantleWeaponSourceConsumableEffect::None;
	Input->Consumable.Uses = 5;
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (!TestTrue(TEXT("effect none builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, GripPoint(), TEXT("FixtureMesh"), Desc, Messages))) { for (const FText& Message : Messages) AddError(Message.ToString()); return true; }
	const FString Json = FMantleWeaponDocument::Write(Desc);
	TestTrue(TEXT("it says effect none"), Json.Contains(TEXT("\"effect\"")) && Json.Contains(TEXT("\"none\"")));
	TestFalse(TEXT("and writes no heal"), Json.Contains(TEXT("\"heal\"")));
	FMantleWeaponDesc Back;
	FString Error;
	TestTrue(TEXT("the document reads back"), FMantleWeaponDocument::Parse(Json, Back, Error));
	return true;
}
// mantle #333: a consumable's clips block names the copies made in its folder; one animation in two slots is one copy, and a clip needs the consumable hold (the document check refuses it elsewhere).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderConsumableClipsTest, "Mantle.Editor.WeaponBuilderConsumable.ExportsTheClipsBlock", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderConsumableClipsTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderConsumableTestPrivate;
	UMantleWeaponSource* Input = MakeConsumable(EMantleWeaponSourceUseStyle::Use);
	Input->ClipHold = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/__MantleClipsTest/AS_Sip.AS_Sip")));
	Input->ClipUse = Input->ClipHold;
	Input->ClipPutAway = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/__MantleClipsTest/AS_Away.AS_Away")));
	FMantleWeaponDesc Desc;
	TArray<FText> Messages;
	if (!TestTrue(TEXT("a consumable with clips builds"), FMantleWeaponBuilderExport::BuildDocument(*Input, GripPoint(), TEXT("FixtureMesh"), Desc, Messages)))
	{
		for (const FText& Message : Messages) AddError(Message.ToString());
		return true;
	}
	TestTrue(TEXT("it has a clips block"), Desc.bClips);
	TestFalse(TEXT("hold names a copy"), Desc.ClipHold.IsEmpty());
	TestEqual(TEXT("one animation in two slots is one copy"), Desc.ClipUse, Desc.ClipHold);
	TestTrue(TEXT("equip is left out"), Desc.ClipEquip.IsEmpty());
	TestTrue(TEXT("putAway is another copy"), !Desc.ClipPutAway.IsEmpty() && Desc.ClipPutAway != Desc.ClipHold);

	const FString Json = FMantleWeaponDocument::Write(Desc);
	TestTrue(TEXT("the document writes the block"), Json.Contains(TEXT("\"clips\"")) && Json.Contains(TEXT("\"putAway\"")) && !Json.Contains(TEXT("\"equip\"")));
	FMantleWeaponDesc Back;
	FString Error;
	if (TestTrue(FString::Printf(TEXT("it reads back (%s)"), *Error), FMantleWeaponDocument::Parse(Json, Back, Error)))
	{
		TestEqual(TEXT("and writes the same text"), FMantleWeaponDocument::Write(Back), Json);
	}

	// No clips set: no block at all.
	UMantleWeaponSource* Plain = MakeConsumable(EMantleWeaponSourceUseStyle::Use);
	FMantleWeaponDesc PlainDesc;
	TArray<FText> PlainMessages;
	TestTrue(TEXT("a consumable without clips builds"), FMantleWeaponBuilderExport::BuildDocument(*Plain, GripPoint(), TEXT("FixtureMesh"), PlainDesc, PlainMessages));
	TestFalse(TEXT("and has no clips block"), PlainDesc.bClips);

	return true;
}

// mantle #333 G4: stamina, hunger and thirst each write their own effect and amount, no other's, and survive a write and a read.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderConsumableEffectsTest, "Mantle.Editor.WeaponBuilderConsumable.ExportsEachEffect", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderConsumableEffectsTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderConsumableTestPrivate;
	const TPair<EMantleWeaponSourceConsumableEffect, const TCHAR*> Effects[] = {
		{ EMantleWeaponSourceConsumableEffect::Stamina, TEXT("stamina") },
		{ EMantleWeaponSourceConsumableEffect::Hunger, TEXT("hunger") },
		{ EMantleWeaponSourceConsumableEffect::Thirst, TEXT("thirst") },
	};
	for (const auto& Effect : Effects)
	{
		UMantleWeaponSource* Input = MakeConsumable(EMantleWeaponSourceUseStyle::EatDrink);
		Input->Consumable.Effect = Effect.Key;
		Input->Consumable.Amount = 250.f;
		FMantleWeaponDesc Desc;
		TArray<FText> Messages;
		if (!TestTrue(FString::Printf(TEXT("%s builds"), Effect.Value), FMantleWeaponBuilderExport::BuildDocument(*Input, GripPoint(), TEXT("FixtureMesh"), Desc, Messages)))
		{
			for (const FText& Message : Messages) AddError(Message.ToString());
			continue;
		}
		const FString Json = FMantleWeaponDocument::Write(Desc);
		TestTrue(FString::Printf(TEXT("%s: the effect is named"), Effect.Value), Json.Contains(FString::Printf(TEXT("\"%s\""), Effect.Value)));
		FMantleWeaponDesc Back;
		FString Error;
		if (TestTrue(FString::Printf(TEXT("%s reads back"), Effect.Value), FMantleWeaponDocument::Parse(Json, Back, Error)))
		{
			TestEqual(TEXT("and writes the same text"), FMantleWeaponDocument::Write(Back), Json);
			const FMantleWeaponDocConsumable& C = Back.Consumable.Value;
			const TMantleWeaponDocValue<double>* const Amounts[] = { &C.Stamina, &C.Hunger, &C.Thirst };
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Amounts); ++Index)
			{
				const bool bOwn = Effects[Index].Key == Effect.Key;
				TestEqual(FString::Printf(TEXT("%s: only its own amount is written (%s)"), Effect.Value, Effects[Index].Value), Amounts[Index]->bSet, bOwn);
				if (bOwn) TestEqual(TEXT("with the number typed"), Amounts[Index]->Value, 250.0);
			}
			TestFalse(FString::Printf(TEXT("%s: no heal numbers"), Effect.Value), C.Heal.bSet || C.HealSeconds.bSet);
		}
		else
		{
			AddError(Error);
		}
		Input->Consumable.Amount = 0.f;
		TestFalse(FString::Printf(TEXT("%s: an amount of 0 is refused"), Effect.Value), FMantleWeaponBuilderExport::BuildDocument(*Input, GripPoint(), TEXT("FixtureMesh"), Desc, Messages));
		Input->Consumable.Amount = 10001.f;
		TestFalse(FString::Printf(TEXT("%s: an amount above 10000 is refused"), Effect.Value), FMantleWeaponBuilderExport::BuildDocument(*Input, GripPoint(), TEXT("FixtureMesh"), Desc, Messages));
	}
	return true;
}

// mantle #333: the hidden effect moment is 0.6 x the Use clip's length, at least 0.1 s before its end, and is written only with a Use clip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleWeaponBuilderConsumableEffectMomentTest, "Mantle.Editor.WeaponBuilderConsumable.WritesTheEffectMoment", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FMantleWeaponBuilderConsumableEffectMomentTest::RunTest(const FString& Parameters)
{
	using namespace MantleWeaponBuilderConsumableTestPrivate;
	TestEqual(TEXT("a long clip: its share"), FMantleConsumableEffect::MomentIn(2.5).Get(-1.0), 1.5);
	TestEqual(TEXT("a short clip: the margin before its end"), FMantleConsumableEffect::MomentIn(0.2).Get(-1.0), 0.1);
	TestEqual(TEXT("shorter than the margin: the start"), FMantleConsumableEffect::MomentIn(0.05).Get(-1.0), 0.0);
	TestFalse(TEXT("no length: no moment"), FMantleConsumableEffect::MomentIn(0.0).IsSet());

	FString MeshError;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&MeshError);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &MeshError) : nullptr;
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *MeshError), Mannequin))
	{
		return false;
	}
	UAnimSequence* Clip = MakeTimedClip(Mannequin, TEXT("AS_EffectUse"), 60);
	UMantleWeaponSource* Input = MakeConsumable(EMantleWeaponSourceUseStyle::Use);
	const auto Build = [this](const UMantleWeaponSource& Source)
	{
		FMantleWeaponDesc Desc;
		TArray<FText> Messages;
		if (!TestTrue(TEXT("it builds"), FMantleWeaponBuilderExport::BuildDocument(Source, GripPoint(), TEXT("FixtureMesh"), Desc, Messages)))
		{
			for (const FText& Message : Messages) AddError(Message.ToString());
		}
		return Desc;
	};

	// Without a Use clip nothing is written, even with other clips.
	Input->ClipHold = Clip;
	TestFalse(TEXT("no Use clip, no moment"), Build(*Input).UseEffectSeconds.bSet);
	TestTrue(TEXT("and no line"), FMantleConsumableEffect::Line(*Input).IsEmpty());

	Input->ClipUse = Clip;
	const FMantleWeaponDesc Desc = Build(*Input);
	TestTrue(TEXT("a Use clip writes the moment"), Desc.UseEffectSeconds.bSet);
	TestEqual(TEXT("0.6 of two seconds"), Desc.UseEffectSeconds.Value, 1.2);
	TestEqual(TEXT("the line"), FMantleConsumableEffect::Line(*Input).ToString(), FString(TEXT("The effect happens at 1.2 s.")));
	const FString Json = FMantleWeaponDocument::Write(Desc);
	FMantleWeaponDesc Back;
	FString Error;
	if (TestTrue(TEXT("the document reads back"), FMantleWeaponDocument::Parse(Json, Back, Error)))
	{
		TestEqual(TEXT("with the moment"), Back.UseEffectSeconds.Value, 1.2);
	}
	else
	{
		AddError(Error);
	}

	// The game plays the creator's clip at its own speed, so a use time chosen earlier changes nothing and is no longer offered.
	Input->Consumable.bOverrideUseSeconds = true;
	Input->Consumable.UseSeconds = 4.0f;
	TestEqual(TEXT("the document keeps clip seconds"), Build(*Input).UseEffectSeconds.Value, 1.2);
	TestEqual(TEXT("the line is the clip's own"), FMantleConsumableEffect::Line(*Input).ToString(), FString(TEXT("The effect happens at 1.2 s.")));
	TestFalse(TEXT("no use time to choose with a Use clip"), FMantleConsumableEffect::OffersUseTime(*Input));
	TestEqual(TEXT("the summary says so"), FMantleConsumableEffect::UseTimeSummary(*Input), FString(TEXT("your Use animation's length")));

	Input->ClipHold.Reset();
	Input->ClipUse.Reset();
	TestTrue(TEXT("without a Use clip the use time is offered"), FMantleConsumableEffect::OffersUseTime(*Input));
	TestEqual(TEXT("and the chosen time shows"), FMantleConsumableEffect::UseTimeSummary(*Input), FString(TEXT("4.0 seconds")));
	Input->Consumable.bOverrideUseSeconds = false;
	TestEqual(TEXT("unchosen: the animation's"), FMantleConsumableEffect::UseTimeSummary(*Input), FString(TEXT("the animation's own length")));
	// A made clip compresses in the background; thrown away before that lands, the engine warns.
	FAssetCompilingManager::Get().FinishAllCompilation();
	Clip->ClearFlags(RF_Public | RF_Standalone);
	Clip->MarkAsGarbage();
	return true;
}

#endif
