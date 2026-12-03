// Copyright Joshua Eger. All Rights Reserved.
//
// Maintainer command: Mantle.Dev.ClipSlotShots <Clip A> <Clip B> <Directory> [Exit]
// Pictures of the shared clip slots (mantle #333 P1) in a window: the Custom section on Clip A's preview mesh (wide, at the size of a small
// window, and narrow), the Animation pack section with the two clips, and a bare clip list holding a cube in its right hand while Clip A plays.
// Each picture is taken 30 frames after its step. Nothing uploads. The editor needs to draw (no -nullrhi). Logs MANTLE_CLIPSLOT_SHOT lines.
#include "MantleCosmeticPreviewViewport.h"
#include "MantlePng.h"
#include "MantleRuntime.h"
#include "SMantleAnimPackSection.h"
#include "SMantleClipSlots.h"
#include "SMantleCustomAvatarSection.h"

#include "Animation/AnimSequence.h"
#include "AssetCompilingManager.h"
#include "Containers/Ticker.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWindow.h"

/** Reaches into the sections for Mantle.Dev.ClipSlotShots (a friend of both). */
struct FMantleClipSlotShotAccess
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
		TSharedPtr<SScrollBox> Scroll;
		TSharedPtr<SMantleCustomAvatarSection> Custom;
		TSharedPtr<SMantleAnimPackSection> Pack;
		TSharedPtr<SMantleClipSlots> Bare;
		TArray<FShot> Shots;
		FString Directory;
		int32 Index = 0;
		int32 Frames = 0;
		bool bExit = false;
	};

	static UObject* Load(FString Path)
	{
		if (!FPackageName::GetShortName(Path).Contains(TEXT(".")))
		{
			Path += TEXT(".") + FPackageName::GetShortName(Path);
		}
		UObject* Object = LoadObject<UObject>(nullptr, *Path);
		if (!Object)
		{
			UE_LOG(LogMantle, Error, TEXT("MANTLE_CLIPSLOT_SHOT %s did not load"), *Path);
		}
		return Object;
	}

	static void Show(FRun& Run, const TSharedRef<SWidget>& Content, const FVector2D& Size)
	{
		SAssignNew(Run.Scroll, SScrollBox) + SScrollBox::Slot().Padding(8)[Content];
		Run.Window->Resize(Size);
		Run.Window->SetContent(SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))[Run.Scroll.ToSharedRef()]);
	}

	static bool Tick(const TSharedRef<FRun>& Run)
	{
		if (!Run->Shots.IsValidIndex(Run->Index))
		{
			UE_LOG(LogMantle, Display, TEXT("MANTLE_CLIPSLOT_SHOT done"));
			Run->Window->RequestDestroyWindow();
			const bool bExit = Run->bExit;
			Run->Shots.Reset();
			Run->Scroll.Reset();
			Run->Custom.Reset();
			Run->Pack.Reset();
			Run->Bare.Reset();
			if (bExit)
			{
				FPlatformMisc::RequestExit(false);
			}
			return false;
		}
		if (Run->Frames == 0)
		{
			Run->Shots[Run->Index].Do();
			FAssetCompilingManager::Get().FinishAllCompilation();
		}
		if (++Run->Frames <= 30)
		{
			return true;
		}
		const FString& Picture = Run->Shots[Run->Index].Picture;
		if (!Picture.IsEmpty())
		{
			TArray<FColor> Pixels;
			FIntVector Size;
			const FString File = FPaths::Combine(Run->Directory, Picture + TEXT(".png"));
			bool bSaved = FSlateApplication::Get().TakeScreenshot(Run->Window.ToSharedRef(), Pixels, Size);
			if (bSaved)
			{
				for (FColor& Pixel : Pixels)
				{
					Pixel.A = 255;
				}
				bSaved = FFileHelper::SaveArrayToFile(FMantlePng::EncodeRGBA8(Size.X, Size.Y, Pixels), *File);
			}
			UE_LOG(LogMantle, Display, TEXT("MANTLE_CLIPSLOT_SHOT %s %s"), *File, bSaved ? TEXT("saved") : TEXT("NOT saved"));
		}
		++Run->Index;
		Run->Frames = 0;
		return true;
	}

	static void Start(const TArray<FString>& Args)
	{
		if (Args.Num() < 3)
		{
			UE_LOG(LogMantle, Error, TEXT("MANTLE_CLIPSLOT_SHOT usage: Mantle.Dev.ClipSlotShots <Clip A> <Clip B> <Directory> [Exit]"));
			return;
		}
		UAnimSequence* ClipA = Cast<UAnimSequence>(Load(Args[0]));
		UAnimSequence* ClipB = Cast<UAnimSequence>(Load(Args[1]));
		USkeletalMesh* Mesh = ClipA ? ClipA->GetPreviewMesh() : nullptr;
		UStaticMesh* Cube = Cast<UStaticMesh>(Load(TEXT("/Engine/BasicShapes/Cube")));
		if (!ClipA || !ClipB || !Mesh || !Cube || !FSlateApplication::IsInitialized())
		{
			UE_LOG(LogMantle, Error, TEXT("MANTLE_CLIPSLOT_SHOT needs two animations, the first with a preview mesh"));
			return;
		}
		static TArray<TStrongObjectPtr<UObject>> Kept;
		Kept = { TStrongObjectPtr<UObject>(ClipA), TStrongObjectPtr<UObject>(ClipB), TStrongObjectPtr<UObject>(Mesh), TStrongObjectPtr<UObject>(Cube) };
		const TSharedRef<FRun> Run = MakeShared<FRun>();
		Run->Directory = Args[2];
		Run->bExit = Args.Num() > 3 && Args[3].Equals(TEXT("Exit"), ESearchCase::IgnoreCase);
		IFileManager::Get().MakeDirectory(*Run->Directory, true);
		Run->Window = SNew(SWindow).Title(INVTEXT("Clip slots")).ClientSize(FVector2D(890.0, 500.0)).SizingRule(ESizingRule::UserSized);
		FSlateApplication::Get().AddWindow(Run->Window.ToSharedRef());
		const TWeakPtr<FRun> Weak = Run;

		Run->Shots.Add({ FString(), [Weak, Mesh]
		{
			const TSharedPtr<FRun> Held = Weak.Pin();
			Held->Custom = SNew(SMantleCustomAvatarSection)
				.GetSource([Mesh] { return Mesh; })
				.GetConverted([] { return static_cast<USkeletalMesh*>(nullptr); })
				.GetScale([] { return 1.0; })
				.GetFeetZ([] { return 0.0; })
				.GetName([] { return FString(TEXT("ClipSlotShot")); });
			Held->Custom->SourceChanged();
			Show(*Held, Held->Custom.ToSharedRef(), FVector2D(890.0, 500.0));
		} });
		auto ToClips = [Weak]
		{
			const TSharedPtr<FRun> Held = Weak.Pin();
			Held->Scroll->ScrollDescendantIntoView(Held->Custom->ClipSlots, false, EDescendantScrollDestination::TopOrLeft);
		};
		Run->Shots.Add({ TEXT("custom_890x500"), ToClips });
		Run->Shots.Add({ TEXT("custom_890x500_playing"), [Weak, ClipA]
		{
			Weak.Pin()->Custom->ClipSlots->Preview(ClipA);
		} });
		Run->Shots.Add({ FString(), [Weak] { Weak.Pin()->Window->Resize(FVector2D(450.0, 800.0)); } });
		Run->Shots.Add({ TEXT("custom_narrow_450x800"), ToClips });
		Run->Shots.Add({ TEXT("pack_890x500"), [Weak, ClipA, ClipB]
		{
			const TSharedPtr<FRun> Held = Weak.Pin();
			Held->Pack = SNew(SMantleAnimPackSection);
			FMantleClipSlotsModel& Model = *Held->Pack->Clips;
			const FName First = Model.Slots[0].Name;
			Model.RenameFreeSlot(First, TEXT("drink"));
			Model.SetClip(First, 0, FSoftObjectPath(ClipA));
			const FName Second = Model.AddFreeSlot(TEXT("drink_ue4"));
			Model.SetClip(Second, 0, FSoftObjectPath(ClipB));
			Held->Pack->ClipSlots->Refresh();
			Show(*Held, Held->Pack.ToSharedRef(), FVector2D(890.0, 500.0));
		} });
		Run->Shots.Add({ TEXT("pack_playing_ue4_890x500"), [Weak, ClipB]
		{
			Weak.Pin()->Pack->ClipSlots->PlayClip(ClipB);
		} });
		Run->Shots.Add({ TEXT("held_item_890x500"), [Weak, Mesh, Cube, ClipA]
		{
			const TSharedPtr<FRun> Held = Weak.Pin();
			const TSharedRef<FMantleClipSlotsModel> Model = MakeShared<FMantleClipSlotsModel>();
			Model->PreviewMesh = Mesh;
			FMantleClipSlotDef& Slot = Model->Slots.AddDefaulted_GetRef();
			Slot.Name = TEXT("hold");
			Slot.Label = INVTEXT("Hold");
			Model->HeldItem.Mesh = Cube;
			Model->HeldItem.Socket = TEXT("hand_r");
			Model->HeldItem.Local = FTransform(FQuat::Identity, FVector::ZeroVector, FVector(0.15));
			Held->Bare = SNew(SMantleClipSlots).Model(Model);
			Show(*Held, Held->Bare.ToSharedRef(), FVector2D(890.0, 500.0));
			Held->Bare->Preview(ClipA);
		} });
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(Run); }));
	}
};

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleDevClipSlotShotPrivate
{
	FAutoConsoleCommand GClipSlotShotsCommand(
		TEXT("Mantle.Dev.ClipSlotShots"),
		TEXT("Mantle.Dev.ClipSlotShots <Clip A> <Clip B> <Directory> [Exit] -- pictures of the shared clip slots in the Custom section, the Animation pack section and with a held item. Nothing uploads."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&FMantleClipSlotShotAccess::Start));
}
