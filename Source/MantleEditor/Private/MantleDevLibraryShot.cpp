// Copyright Joshua Eger. All Rights Reserved.
//
// Maintainer command: Mantle.Dev.LibraryAddShot <Directory> [Exit]
// Opens the Mantle Library in a window with two made-up cards (a Custom avatar and an animation pack) in place of the list, presses
// "Add to place" on both, and photographs the window into <Directory> after 30 frames. The entries go into the open level's Mantle
// Place Settings and are not saved. Nothing uploads. The editor needs to draw (no -nullrhi). Logs MANTLE_LIBRARY_SHOT lines.
#include "MantleLibraryPanel.h"
#include "MantlePng.h"
#include "MantleRuntime.h"

#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/SWindow.h"

/** Reaches into the panel for Mantle.Dev.LibraryAddShot (a friend of SMantleLibraryPanel). */
struct FMantleLibraryShotAccess
{
	static void AddMadeUpCards(SMantleLibraryPanel& Panel)
	{
		// The list asked for on opening is dropped.
		++Panel.RequestSerial;
		Panel.bLoading = false;
		Panel.bLoaded = true;
		Panel.ListError.Reset();
		Panel.Cards.Reset();
		const TCHAR* const Kinds[] = { TEXT("customAvatar"), TEXT("animPack") };
		const TCHAR* const Names[] = { TEXT("Shot wolf"), TEXT("Shot tricks") };
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FMantleLibraryCard Card;
			Card.Id = FString::Printf(TEXT("itm_u%032x"), Index + 1);
			Card.Kind = Kinds[Index];
			Card.Name = Names[Index];
			Card.CreatorName = TEXT("you");
			Card.Status = TEXT("active");
			Card.Visibility = TEXT("private");
			Card.LatestVersion = 1;
			Card.bOwned = true;
			Panel.Cards.Add(Card);
		}
		const TArray<FMantleLibraryCard> Added = Panel.Cards;
		for (const FMantleLibraryCard& Card : Added)
		{
			Panel.OnAddClicked(Card);
			UE_LOG(LogMantle, Display, TEXT("MANTLE_LIBRARY_SHOT added %s error=%d note=[%s]"), *Card.Kind, Panel.StorageNote.bError ? 1 : 0, *Panel.StorageNote.Text);
		}
		Panel.RebuildStorage();
		Panel.RebuildTiles();
	}

	static void Start(const TArray<FString>& Args)
	{
		if (Args.Num() < 1 || !FSlateApplication::IsInitialized())
		{
			UE_LOG(LogMantle, Error, TEXT("MANTLE_LIBRARY_SHOT usage: Mantle.Dev.LibraryAddShot <Directory> [Exit]"));
			return;
		}
		const FString Directory = Args[0];
		const bool bExit = Args.Num() > 1 && Args[1].Equals(TEXT("Exit"), ESearchCase::IgnoreCase);
		IFileManager::Get().MakeDirectory(*Directory, true);
		const TSharedRef<SWindow> Window = SNew(SWindow).Title(INVTEXT("Mantle Library")).ClientSize(FVector2D(1100.0, 800.0));
		const TSharedRef<SMantleLibraryPanel> Panel = SNew(SMantleLibraryPanel);
		Window->SetContent(Panel);
		FSlateApplication::Get().AddWindow(Window);
		AddMadeUpCards(*Panel);
		const TSharedRef<int32> Frames = MakeShared<int32>(0);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Window, Panel, Frames, Directory, bExit](float)
		{
			if (++*Frames <= 30)
			{
				return true;
			}
			TArray<FColor> Pixels;
			FIntVector Size;
			const FString File = FPaths::Combine(Directory, TEXT("library_add.png"));
			bool bSaved = FSlateApplication::Get().TakeScreenshot(Window, Pixels, Size);
			if (bSaved)
			{
				for (FColor& Pixel : Pixels)
				{
					Pixel.A = 255;
				}
				bSaved = FFileHelper::SaveArrayToFile(FMantlePng::EncodeRGBA8(Size.X, Size.Y, Pixels), *File);
			}
			UE_LOG(LogMantle, Display, TEXT("MANTLE_LIBRARY_SHOT %s %s"), *File, bSaved ? TEXT("saved") : TEXT("NOT saved"));
			Window->RequestDestroyWindow();
			if (bExit)
			{
				FPlatformMisc::RequestExit(false);
			}
			return false;
		}));
	}
};

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleDevLibraryShotPrivate
{
	FAutoConsoleCommand GLibraryAddShotCommand(
		TEXT("Mantle.Dev.LibraryAddShot"),
		TEXT("Mantle.Dev.LibraryAddShot <Directory> [Exit] -- presses Add to place on a made-up Custom avatar and animation pack in the Mantle Library and photographs the window. The open level is not saved. Nothing uploads."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&FMantleLibraryShotAccess::Start));
}
