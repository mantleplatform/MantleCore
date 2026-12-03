// Copyright Joshua Eger. All Rights Reserved.
//
// Maintainer command: Mantle.Dev.ItemBuilderShots <Item model> <Gun model> <UEFN clip> <Directory> [Exit]
// Opens Build an item in a window and goes through it three times: a consumable (hunger) with the clip as Use, a usable item with the clip as Hold,
// and a pistol (mantle #333 P2). The type picker, each Animations screen, the consumable's "Use and effect" screen (with the Use clip set and a use time chosen before it) and the usable item's size screen (tipped forward) are photographed into <Directory> after 30 frames, and the usable item's Animations
// screen once more with its Hold clip playing and the item in the hand; each item is created (so its document is written under
// /Game/MantleWeapons/P2Shot*/), and its clip is played on the Animations screen. Nothing uploads. The editor needs to draw
// (no -nullrhi). Logs MANTLE_ITEM_SHOT lines.
#include "MantlePng.h"
#include "MantleRuntime.h"
#include "MantleWeaponBuilderLogic.h"
#include "MantleWeaponSource.h"
#include "SMantleClipSlots.h"
#include "SMantleWeaponBuilder.h"

#include "Animation/AnimSequence.h"
#include "AssetCompilingManager.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Widgets/SWindow.h"

/** Reaches into the window for Mantle.Dev.ItemBuilderShots (a friend of SMantleWeaponBuilder). */
struct FMantleItemBuilderShotAccess
{
	/** One thing to do, and the picture to take 30 frames after it (none when Picture is empty). */
	struct FShot
	{
		FString Picture;
		TFunction<void()> Do;
	};

	struct FRun
	{
		TSharedPtr<SWindow> Window;
		TSharedPtr<SMantleWeaponBuilder> Panel;
		TArray<FShot> Shots;
		FString Directory;
		int32 Index = 0;
		int32 Frames = 0;
		bool bExit = false;
		/** The step just done takes no picture. */
		bool bSkip = false;
	};

	/** The usable item's "Size and direction" screen as it opens and after "Tip forward"; the pistol's as it opens, to compare. */
	static void AddSizeShots(const TSharedRef<FRun>& Run, const FString& Prefix, const EMantleWeaponHold Hold)
	{
		using namespace MantleWeaponBuilderLogic;
		const TWeakPtr<FRun> Weak = Run;
		const int32 Count = Hold == EMantleWeaponHold::Item ? 2 : 1;
		for (int32 Part = 0; Part < Count; ++Part)
		{
			const TCHAR* const Names[] = { TEXT("_size"), TEXT("_size_tipped") };
			Run->Shots.Add({ Prefix + Names[Part], [Weak, Part]
			{
				const TSharedPtr<FRun> Held = Weak.Pin();
				SMantleWeaponBuilder& Panel = *Held->Panel;
				if (Part == 0)
				{
					const TArray<FMantleBuilderStep>& Steps = Panel.Flow->GetSteps();
					for (int32 Step = 0; Step < Steps.Num(); ++Step)
					{
						if (Steps[Step].Title.ToString() == TEXT("Size and direction"))
						{
							Panel.Flow->GoTo(Step);
						}
					}
				}
				else
				{
					Panel.TurnFit(QuarterTurn(EQuarterTurn::Forward));
				}
			} });
		}
	}

	static UObject* Load(FString Path)
	{
		if (!FPackageName::GetShortName(Path).Contains(TEXT(".")))
		{
			Path += TEXT(".") + FPackageName::GetShortName(Path);
		}
		UObject* Object = LoadObject<UObject>(nullptr, *Path);
		if (!Object)
		{
			UE_LOG(LogMantle, Error, TEXT("MANTLE_ITEM_SHOT %s did not load"), *Path);
		}
		return Object;
	}

	/** The screens of one item, from a new window on the first screen to the created item. */
	static void AddItem(const TSharedRef<FRun>& Run, const FString& Prefix, const FString& Name, const EMantleWeaponHold Hold, UObject* Model, UAnimSequence* Clip)
	{
		using namespace MantleWeaponBuilderLogic;
		const TWeakPtr<FRun> Weak = Run;
		Run->Shots.Add({ Prefix + TEXT("_0_type"), [Weak, Name, Hold]
		{
			const TSharedPtr<FRun> Held = Weak.Pin();
			Held->Panel = SNew(SMantleWeaponBuilder);
			Held->Window->SetContent(Held->Panel.ToSharedRef());
			Held->Panel->SetItemType(ItemTypeOf(Hold));
			if (ItemTypeOf(Hold) == EItemType::Weapon)
			{
				Held->Panel->SetHold(Hold);
			}
			Held->Panel->Working->DisplayName = Name;
			Held->Panel->bNameEdited = true;
			if (Hold == EMantleWeaponHold::Consumable)
			{
				// A hunger consumable, so the written document is one with an effect and its amount (mantle #333 G4).
				Held->Panel->Working->Consumable.Effect = EMantleWeaponSourceConsumableEffect::Hunger;
				Held->Panel->Working->Consumable.Amount = 40.f;
				// A use time chosen before the Use clip: the "Use and effect" picture shows it is no longer offered.
				Held->Panel->Working->Consumable.bOverrideUseSeconds = true;
			}
		} });
		// The screens' count depends on the type, which the first step picks, so each later step is queued by its place and skipped past the end.
		for (int32 Step = 1; Step < 9; ++Step)
		{
			Run->Shots.Add({ FString::Printf(TEXT("%s_%d"), *Prefix, Step), [Weak, Step, Model, Clip, Hold]
			{
				const TSharedPtr<FRun> Held = Weak.Pin();
				SMantleWeaponBuilder& Panel = *Held->Panel;
				if (Step >= Panel.Flow->GetSteps().Num())
				{
					Held->bSkip = true;
					return;
				}
				const FString Title = Panel.Flow->GetSteps()[Step].Title.ToString();
				// Pictures are of the builder's new screens only: the type picker, the Animations screen and the consumable's "Use and effect"
				// (the size screen has its own shots after the item is created). The other screens are gone through unphotographed.
				Held->bSkip = Title != TEXT("Animations") && !(Hold == EMantleWeaponHold::Consumable && Title == TEXT("Use and effect"));
				if (Panel.Working->Model.IsNull())
				{
					Panel.SetModel(Model);
				}
				if (Clip && TakesClips(Hold))
				{
					TSoftObjectPtr<UAnimSequence>& Field = Hold == EMantleWeaponHold::Item ? Panel.Working->ClipHold : Panel.Working->ClipUse;
					Field = Clip;
				}
				Panel.Flow->GoTo(Step);
				UE_LOG(LogMantle, Display, TEXT("MANTLE_ITEM_SHOT screen %d %s"), Step, *Title);
				if (Step == Panel.Flow->GetSteps().Num() - 1)
				{
					Panel.Create();
					UE_LOG(LogMantle, Display, TEXT("MANTLE_ITEM_SHOT created %s %s exported=%d"), *Panel.Working->DisplayName,
						*Panel.SourceAssetPath.ToString(), Panel.CreatedSignature.IsEmpty() ? 0 : 1);
				}
			} });
		}
		if (Clip && TakesClips(Hold))
		{
			Run->Shots.Add({ Prefix + TEXT("_play"), [Weak, Clip, Hold]
			{
				const TSharedPtr<FRun> Held = Weak.Pin();
				SMantleWeaponBuilder& Panel = *Held->Panel;
				const TArray<FMantleBuilderStep>& Steps = Panel.Flow->GetSteps();
				for (int32 Step = 0; Step < Steps.Num(); ++Step)
				{
					if (Steps[Step].Title.ToString() == TEXT("Animations"))
					{
						Panel.Flow->GoTo(Step);
					}
				}
				// Only the usable item's carry is photographed: its Hold clip with the item in the hand.
				Held->bSkip = Hold != EMantleWeaponHold::Item;
				if (const TSharedPtr<SMantleClipSlots> Slots = Panel.ClipsView.Pin())
				{
					Slots->PlayClip(Clip);
					UE_LOG(LogMantle, Display, TEXT("MANTLE_ITEM_SHOT played %s error=[%s]"), *Clip->GetName(), *Panel.ClipPreviewError);
				}
				else
				{
					UE_LOG(LogMantle, Error, TEXT("MANTLE_ITEM_SHOT no Animations screen to play on"));
				}
			} });
		}
		if (Hold != EMantleWeaponHold::Consumable)
		{
			AddSizeShots(Run, Prefix, Hold);
		}
	}

	static bool Tick(const TSharedRef<FRun>& Run)
	{
		if (!Run->Shots.IsValidIndex(Run->Index))
		{
			UE_LOG(LogMantle, Display, TEXT("MANTLE_ITEM_SHOT done"));
			Run->Window->RequestDestroyWindow();
			Run->Panel.Reset();
			if (Run->bExit)
			{
				FPlatformMisc::RequestExit(false);
			}
			return false;
		}
		const FShot& Shot = Run->Shots[Run->Index];
		if (Run->Frames == 0)
		{
			Shot.Do();
			FAssetCompilingManager::Get().FinishAllCompilation();
			if (Run->bSkip)
			{
				Run->bSkip = false;
				++Run->Index;
				return true;
			}
		}
		if (++Run->Frames <= 30)
		{
			return true;
		}
		TArray<FColor> Pixels;
		FIntVector Size;
		const FString File = FPaths::Combine(Run->Directory, Shot.Picture + TEXT(".png"));
		bool bSaved = FSlateApplication::Get().TakeScreenshot(Run->Window.ToSharedRef(), Pixels, Size);
		if (bSaved)
		{
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
			bSaved = FFileHelper::SaveArrayToFile(FMantlePng::EncodeRGBA8(Size.X, Size.Y, Pixels), *File);
		}
		UE_LOG(LogMantle, Display, TEXT("MANTLE_ITEM_SHOT %s %s"), *File, bSaved ? TEXT("saved") : TEXT("NOT saved"));
		++Run->Index;
		Run->Frames = 0;
		return true;
	}

	static void Start(const TArray<FString>& Args)
	{
		if (Args.Num() < 4)
		{
			UE_LOG(LogMantle, Error, TEXT("MANTLE_ITEM_SHOT usage: Mantle.Dev.ItemBuilderShots <Item model> <Gun model> <UEFN clip> <Directory> [Exit]"));
			return;
		}
		UObject* Item = Load(Args[0]);
		UObject* Gun = Load(Args[1]);
		UAnimSequence* Clip = Cast<UAnimSequence>(Load(Args[2]));
		if (!Item || !Gun || !Clip || !FSlateApplication::IsInitialized())
		{
			return;
		}
		static TArray<TStrongObjectPtr<UObject>> Kept;
		Kept = { TStrongObjectPtr<UObject>(Item), TStrongObjectPtr<UObject>(Gun), TStrongObjectPtr<UObject>(Clip) };
		const TSharedRef<FRun> Run = MakeShared<FRun>();
		Run->Directory = Args[3];
		Run->bExit = Args.Num() > 4 && Args[4].Equals(TEXT("Exit"), ESearchCase::IgnoreCase);
		IFileManager::Get().MakeDirectory(*Run->Directory, true);
		Run->Window = SNew(SWindow).Title(INVTEXT("Build an item")).ClientSize(FVector2D(1100.0, 900.0));
		FSlateApplication::Get().AddWindow(Run->Window.ToSharedRef());
		AddItem(Run, TEXT("consumable"), TEXT("P2Shot Potion"), EMantleWeaponHold::Consumable, Item, Clip);
		AddItem(Run, TEXT("usable"), TEXT("P2Shot Lantern"), EMantleWeaponHold::Item, Item, Clip);
		AddItem(Run, TEXT("gun"), TEXT("P2Shot Pistol"), EMantleWeaponHold::Pistol, Gun, nullptr);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(Run); }));
	}
};

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleDevItemBuilderShotPrivate
{
	FAutoConsoleCommand GItemBuilderShotsCommand(
		TEXT("Mantle.Dev.ItemBuilderShots"),
		TEXT("Mantle.Dev.ItemBuilderShots <Item model> <Gun model> <UEFN clip> <Directory> [Exit] -- goes through Build an item for a consumable, a usable item and a pistol, photographing the type picker and the Animations screens and creating each item. Nothing uploads."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&FMantleItemBuilderShotAccess::Start));
}
