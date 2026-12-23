// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleMyStorage.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

struct FMantleApiResult;
class SHeaderRow;

/**
 * Tools > Mantle > My storage: how full the creator's Mantle storage is, the uploads in it, and Free up space, which removes the
 * ticked ones nothing uses. Every call is asynchronous. The publish flows keep no memory of uploads between runs (each asks Mantle
 * which files it has), so a removed file is simply uploaded again when something needs it.
 */
class SMantleStoragePanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMantleStoragePanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The nomad tab: registered at module startup, opened from the Tools menu and from a publish that ran out of storage. */
	static const FName TabName;
	static void RegisterTab();
	static void UnregisterTab();
	static void OpenTab();

private:
	using FFile = TSharedPtr<FMantleStoredFile>;

	/** Lists again from the first page; bClearNote also drops the line about what was last removed. */
	void Refresh(bool bClearNote);
	void RequestPage(const FString& After);
	void OnPage(const FMantleApiResult& Result, int32 ForSerial, bool bFirst);
	void SetView(bool bInUnusedOnly);
	/** Adds the "Used by" column in All files, and takes it away in Unused. */
	void RebuildColumns();

	/** Ticks every unused file that can be removed, asking for every page of them. */
	void SelectAll();
	void RequestSelectPage(const FString& After);
	void OnSelectPage(const FMantleApiResult& Result, int32 ForSerial);
	void SetTicked(const FFile& File, bool bTicked);

	void RemoveTicked();
	void SendNextFree();
	void OnFreed(const FMantleApiResult& Result, int32 ForSerial);
	void FinishFree(const FString& Problem);

	bool IsBusy() const { return bLoading || bSelecting || bFreeing; }
	bool CanFree() const;
	int64 TickedBytes() const;
	FText StatusText() const;
	TSharedRef<ITableRow> MakeRow(FFile File, const TSharedRef<STableViewBase>& Owner);
	TSharedRef<SWidget> MakeViewChoice(const FText& Label, const FText& Tooltip, bool bForUnused);

	bool bUnusedOnly = true;
	bool bLoading = false;
	bool bLoaded = false;
	bool bSelecting = false;
	bool bFreeing = false;
	/** The question before removing is on screen. */
	bool bConfirming = false;
	/** Bumped by every new list, selection or view, so an answer to an older one is dropped. */
	int32 Serial = 0;

	/** The last page's totals; its files are in Files. */
	FMantleStoragePage Totals;
	TArray<FFile> Files;
	/** The files to remove, by id. They may be on a page the list does not show. */
	TMap<FString, FFile> Ticked;
	FString Error;
	/** What the last removal did. */
	FString Note;

	TArray<FString> FreeBodies;
	int32 FreeIndex = 0;
	FMantleStorageFreeAnswer Freed;
	TMap<FString, FString> FreeNames;

	TSharedPtr<SListView<FFile>> List;
	TSharedPtr<SHeaderRow> Header;

	friend class SMantleStorageRow;
};
