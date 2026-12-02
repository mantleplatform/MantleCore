// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleBulkUpload.h"
#include "MantleCosmeticExport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

/**
 * "Upload many at once" in the Cosmetics panel (mantle#296): pick assets in the Content Browser or a folder, apply the
 * panel's kind, slot, offers and tags to each, and let the list upload one item after another. The list is saved after
 * every change, so closing the editor or a crash loses nothing: the next start continues with what is left.
 */
class SMantleBulkUploadSection : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMantleBulkUploadSection) {}
		/** The panel's current settings: kind, slot, offers, tags and declaration are copied into each new job. */
		SLATE_ARGUMENT(TFunction<FMantleCosmeticDraft()>, GetDraft)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The Unreal asset classes a kind of item can come from, as the folder pick filters by (the selection pick takes anything). */
	static bool IsSourceClassFor(EMantleCosmeticClass Class, const FTopLevelAssetPath& AssetClass);

private:
	FReply OnAddSelected();
	FReply OnAddFolder();
	void AddAssets(const TArray<FAssetData>& Assets);
	EActiveTimerReturnType TickBulkUpload(double InCurrentTime, float InDeltaTime);
	TSharedRef<ITableRow> MakeRow(TSharedPtr<int32> Index, const TSharedRef<STableViewBase>& Owner);
	void RefreshRows();

	TFunction<FMantleCosmeticDraft()> GetDraft;
	TSharedPtr<FMantleBulkRunner> Runner;
	TArray<TSharedPtr<int32>> Rows;
	TSharedPtr<SListView<TSharedPtr<int32>>> List;
	FString FolderPath = TEXT("/Game");
	FString Note;
	bool bNoteError = false;
	FString LastSummary;
};
