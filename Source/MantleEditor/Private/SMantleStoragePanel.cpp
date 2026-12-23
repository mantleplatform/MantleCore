// Copyright Joshua Eger. All Rights Reserved.
#include "SMantleStoragePanel.h"
#include "MantleApiClient.h"
#include "MantleCreatorSignIn.h"
#include "MantlePublishPanel.h"
#include "MantlePublisher.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "MantleStoragePanel"

const FName SMantleStoragePanel::TabName(TEXT("MantleMyStorage"));

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleStoragePanelPrivate
{
	const FName ColumnTick(TEXT("Tick"));
	const FName ColumnName(TEXT("Name"));
	const FName ColumnKind(TEXT("Kind"));
	const FName ColumnSize(TEXT("Size"));
	const FName ColumnDate(TEXT("Date"));
	const FName ColumnUsedBy(TEXT("UsedBy"));

	/** Removing a thousand files is checked one by one on Mantle's side. */
	constexpr float FreeTimeoutSeconds = 120.0f;

	TSharedRef<SDockTab> SpawnStorageTab(const FSpawnTabArgs&)
	{
		return SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			.Label(LOCTEXT("TabLabel", "My storage"))
			[
				SNew(SMantleStoragePanel)
			];
	}

	bool IsPublishing()
	{
		const TSharedPtr<FMantlePlacePublishSession> Session = SMantlePublishPanel::GetSession();
		return Session.IsValid() && !Session->IsFinished();
	}

	EVisibility ShownIf(const bool bShown)
	{
		return bShown ? EVisibility::Visible : EVisibility::Collapsed;
	}
}

/** One upload in the list. */
class SMantleStorageRow : public SMultiColumnTableRow<TSharedPtr<FMantleStoredFile>>
{
public:
	SLATE_BEGIN_ARGS(SMantleStorageRow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& Owner, TSharedPtr<FMantleStoredFile> InFile, TWeakPtr<SMantleStoragePanel> InPanel)
	{
		File = InFile;
		Panel = InPanel;
		SMultiColumnTableRow<TSharedPtr<FMantleStoredFile>>::Construct(FSuperRowType::FArguments().Padding(FMargin(0, 3)), Owner);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
	{
		using namespace MantleStoragePanelPrivate;
		if (Column == ColumnTick)
		{
			const TWeakPtr<SMantleStoragePanel> WeakPanel = Panel;
			const TSharedPtr<FMantleStoredFile> Of = File;
			return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsEnabled_Lambda([WeakPanel, Of]
				{
					const TSharedPtr<SMantleStoragePanel> Shown = WeakPanel.Pin();
					return Of->bCanFree && Shown.IsValid() && !Shown->bFreeing && !Shown->bConfirming;
				})
				.IsChecked_Lambda([WeakPanel, Of]
				{
					const TSharedPtr<SMantleStoragePanel> Shown = WeakPanel.Pin();
					return Shown.IsValid() && Shown->Ticked.Contains(Of->Id) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([WeakPanel, Of](const ECheckBoxState State)
				{
					if (const TSharedPtr<SMantleStoragePanel> Shown = WeakPanel.Pin())
					{
						Shown->SetTicked(Of, State == ECheckBoxState::Checked);
					}
				})
			];
		}
		if (Column == ColumnName)
		{
			// Under the name: why it stays, or what goes with it.
			const FString Detail = File->bCanFree ? FMantleMyStorage::AlsoFreesText(*File)
				: FMantleMyStorage::KeptText(File->Reason, File->UsedBy, File->UsedByCount);
			return SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Text(FText::FromString(FMantleMyStorage::NameText(*File)))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Visibility(ShownIf(!Detail.IsEmpty()))
					.AutoWrapText(true)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(FText::FromString(Detail))
				];
		}
		FString Text;
		if (Column == ColumnKind)
		{
			Text = FMantleMyStorage::KindText(File->Kind);
		}
		else if (Column == ColumnSize)
		{
			Text = FMantleMyStorage::SizeText(File->Bytes);
		}
		else if (Column == ColumnDate)
		{
			Text = FMantleMyStorage::DateText(File->UploadedAt);
		}
		else if (Column == ColumnUsedBy)
		{
			Text = FMantleMyStorage::UsedByText(File->UsedBy, File->UsedByCount);
		}
		return SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(Text));
	}

private:
	TSharedPtr<FMantleStoredFile> File;
	TWeakPtr<SMantleStoragePanel> Panel;
};

void SMantleStoragePanel::RegisterTab()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateStatic(&MantleStoragePanelPrivate::SpawnStorageTab))
		.SetDisplayName(LOCTEXT("TabTitle", "My storage"))
		.SetTooltipText(LOCTEXT("TabTooltip", "See what your uploads take up on Mantle, and remove the ones nothing uses."))
		.SetMenuType(ETabSpawnerMenuType::Hidden);
}

void SMantleStoragePanel::UnregisterTab()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
	}
}

void SMantleStoragePanel::OpenTab()
{
	FGlobalTabmanager::Get()->TryInvokeTab(TabName);
}

TSharedRef<SWidget> SMantleStoragePanel::MakeViewChoice(const FText& Label, const FText& Tooltip, const bool bForUnused)
{
	return SNew(SCheckBox)
		.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
		.ToolTipText(Tooltip)
		.IsEnabled_Lambda([this] { return !bFreeing && !bConfirming; })
		.IsChecked_Lambda([this, bForUnused] { return bUnusedOnly == bForUnused ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([this, bForUnused](ECheckBoxState) { SetView(bForUnused); })
		[
			SNew(STextBlock).Text(Label)
		];
}

void SMantleStoragePanel::Construct(const FArguments& InArgs)
{
	using namespace MantleStoragePanelPrivate;

	Header = SNew(SHeaderRow);
	RebuildColumns();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(10.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this] { return ShownIf(bLoaded); })
				.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
				.Text_Lambda([this] { return FText::FromString(FMantleMyStorage::UsedText(Totals)); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this] { return ShownIf(bLoaded); })
				.Text_Lambda([this] { return FText::FromString(FMantleMyStorage::CanRemoveText(Totals)); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)
				[
					MakeViewChoice(LOCTEXT("Unused", "Unused"), LOCTEXT("UnusedTip", "Only the files nothing of yours uses."), true)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 16, 0)
				[
					MakeViewChoice(LOCTEXT("AllFiles", "All files"), LOCTEXT("AllFilesTip", "Every file you uploaded, and what uses it."), false)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("Refresh", "Refresh"))
					.IsEnabled_Lambda([this] { return !IsBusy() && !bConfirming; })
					.OnClicked_Lambda([this] { Refresh(true); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("SelectAll", "Select all"))
					.ToolTipText(LOCTEXT("SelectAllTip", "Tick every file that can be removed, also the ones further down the list."))
					.IsEnabled_Lambda([this] { return bLoaded && !IsBusy() && !bConfirming && Totals.UnusedCount > 0; })
					.OnClicked_Lambda([this] { SelectAll(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("ClearSelection", "Clear selection"))
					.IsEnabled_Lambda([this] { return Ticked.Num() > 0 && !IsBusy() && !bConfirming; })
					.OnClicked_Lambda([this] { Ticked.Reset(); return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this] { return ShownIf(!StatusText().IsEmpty()); })
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.ColorAndOpacity_Lambda([this] { return Error.IsEmpty() ? FSlateColor::UseForeground() : FSlateColor(FLinearColor(0.95f, 0.35f, 0.30f)); })
					.Text(this, &SMantleStoragePanel::StatusText)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("SignIn", "Sign in..."))
					.Visibility_Lambda([] { return ShownIf(!FMantleCreatorSignIn::IsSignedIn()); })
					.OnClicked_Lambda([this]
					{
						if (FMantleCreatorSignIn::EnsureSignedIn(LOCTEXT("SignInReason", "Sign in to see your storage on Mantle.")))
						{
							Refresh(true);
						}
						return FReply::Handled();
					})
				]
			]
			+ SVerticalBox::Slot().FillHeight(1.0f).Padding(0, 0, 0, 8)
			[
				SAssignNew(List, SListView<FFile>)
				.ListItemsSource(&Files)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SMantleStoragePanel::MakeRow)
				.HeaderRow(Header.ToSharedRef())
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 8)
			[
				SNew(SButton)
				.Text(LOCTEXT("LoadMore", "Show more"))
				.Visibility_Lambda([this] { return ShownIf(!Totals.Next.IsEmpty()); })
				.IsEnabled_Lambda([this] { return !IsBusy() && !bConfirming; })
				.OnClicked_Lambda([this] { RequestPage(Totals.Next); return FReply::Handled(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("KeptNote", "Files uploaded in the last 7 days can't be removed yet. Files used by a draft or by any published version of a place, old ones too, are kept."))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this] { return ShownIf(!bConfirming); })
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(&FAppStyle::Get(), "PrimaryButton")
					.Text(LOCTEXT("FreeUpSpace", "Free up space"))
					.ToolTipText(LOCTEXT("FreeUpSpaceTip", "Remove the ticked files from Mantle. You are asked first."))
					.IsEnabled(this, &SMantleStoragePanel::CanFree)
					.OnClicked_Lambda([this] { bConfirming = true; return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(10, 0, 0, 0)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text_Lambda([this]
					{
						if (Totals.bProcessing)
						{
							return LOCTEXT("Processing", "Mantle is still preparing files you just uploaded. Try again when they are done.");
						}
						if (IsPublishing())
						{
							return LOCTEXT("Publishing", "A publish is running. Try again when it is done.");
						}
						return Ticked.Num() > 0
							? FText::Format(LOCTEXT("Selected", "Selected: {0} ({1})"), FText::FromString(FMantleMyStorage::FilesText(Ticked.Num())),
								FText::FromString(FMantleMyStorage::SizeText(TickedBytes())))
							: FText::GetEmpty();
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SVerticalBox)
				.Visibility_Lambda([this] { return ShownIf(bConfirming); })
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
					.Text_Lambda([this] { return FText::FromString(FMantleMyStorage::ConfirmTitle(Ticked.Num(), TickedBytes())); })
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text_Lambda([this]
					{
						bool bAlsoFrees = false;
						for (const TPair<FString, FFile>& File : Ticked)
						{
							bAlsoFrees |= File.Value->AlsoFrees > 0;
						}
						return FText::FromString(FMantleMyStorage::ConfirmBody(bAlsoFrees));
					})
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
					[
						SNew(SButton)
						.ButtonStyle(&FAppStyle::Get(), "PrimaryButton")
						.Text(LOCTEXT("RemoveFiles", "Remove files"))
						.IsEnabled(this, &SMantleStoragePanel::CanFree)
						.OnClicked_Lambda([this] { RemoveTicked(); return FReply::Handled(); })
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("CancelRemove", "Cancel"))
						.OnClicked_Lambda([this] { bConfirming = false; return FReply::Handled(); })
					]
				]
			]
		]
	];
	Refresh(true);
}

void SMantleStoragePanel::RebuildColumns()
{
	using namespace MantleStoragePanelPrivate;
	Header->ClearColumns();
	Header->AddColumn(SHeaderRow::Column(ColumnTick).FixedWidth(32.0f).DefaultLabel(FText::GetEmpty()));
	Header->AddColumn(SHeaderRow::Column(ColumnName).FillWidth(3.0f).DefaultLabel(LOCTEXT("ColumnName", "Name")));
	Header->AddColumn(SHeaderRow::Column(ColumnKind).FillWidth(1.0f).DefaultLabel(LOCTEXT("ColumnKind", "Kind")));
	Header->AddColumn(SHeaderRow::Column(ColumnSize).FillWidth(0.8f).DefaultLabel(LOCTEXT("ColumnSize", "Size")));
	Header->AddColumn(SHeaderRow::Column(ColumnDate).FillWidth(1.0f).DefaultLabel(LOCTEXT("ColumnDate", "Uploaded")));
	if (!bUnusedOnly)
	{
		Header->AddColumn(SHeaderRow::Column(ColumnUsedBy).FillWidth(2.0f).DefaultLabel(LOCTEXT("ColumnUsedBy", "Used by")));
	}
}

TSharedRef<ITableRow> SMantleStoragePanel::MakeRow(FFile File, const TSharedRef<STableViewBase>& Owner)
{
	return SNew(SMantleStorageRow, Owner, File, TWeakPtr<SMantleStoragePanel>(SharedThis(this)));
}

FText SMantleStoragePanel::StatusText() const
{
	if (!Error.IsEmpty())
	{
		return FText::FromString(Note.IsEmpty() ? Error : Note + TEXT("\n") + Error);
	}
	if (bFreeing)
	{
		return LOCTEXT("Removing", "Removing files...");
	}
	if (bSelecting)
	{
		return LOCTEXT("Selecting", "Selecting files...");
	}
	if (bLoading && Note.IsEmpty())
	{
		return LOCTEXT("Loading", "Asking Mantle what is in your storage...");
	}
	return FText::FromString(Note);
}

bool SMantleStoragePanel::CanFree() const
{
	return bLoaded && !IsBusy() && Ticked.Num() > 0 && !Totals.bProcessing && !MantleStoragePanelPrivate::IsPublishing();
}

int64 SMantleStoragePanel::TickedBytes() const
{
	int64 Bytes = 0;
	for (const TPair<FString, FFile>& File : Ticked)
	{
		Bytes += File.Value->Bytes;
	}
	return Bytes;
}

void SMantleStoragePanel::SetTicked(const FFile& File, const bool bTicked)
{
	if (bTicked && File->bCanFree)
	{
		Ticked.Add(File->Id, File);
	}
	else
	{
		Ticked.Remove(File->Id);
	}
}

void SMantleStoragePanel::SetView(const bool bInUnusedOnly)
{
	if (bUnusedOnly != bInUnusedOnly)
	{
		bUnusedOnly = bInUnusedOnly;
		RebuildColumns();
		Refresh(true);
	}
}

void SMantleStoragePanel::Refresh(const bool bClearNote)
{
	++Serial;
	bLoading = bSelecting = bConfirming = false;
	Ticked.Reset();
	Files.Reset();
	Totals.Next.Reset();
	Error.Reset();
	if (bClearNote)
	{
		Note.Reset();
	}
	if (List.IsValid())
	{
		List->RequestListRefresh();
	}
	if (!FMantleCreatorSignIn::IsSignedIn())
	{
		bLoaded = false;
		Error = TEXT("Sign in to see your storage on Mantle.");
		return;
	}
	RequestPage(FString());
}

void SMantleStoragePanel::RequestPage(const FString& After)
{
	bLoading = true;
	Error.Reset();
	const int32 ForSerial = ++Serial;
	const bool bFirst = After.IsEmpty();
	const TWeakPtr<SMantleStoragePanel> WeakThis = SharedThis(this);
	FMantleApiClient::SendAsync(TEXT("GET"), FMantleMyStorage::MakeListPath(bUnusedOnly, After), FString(),
		FMantleApiCallback::CreateLambda([WeakThis, ForSerial, bFirst](const FMantleApiResult& Result)
		{
			if (const TSharedPtr<SMantleStoragePanel> This = WeakThis.Pin())
			{
				This->OnPage(Result, ForSerial, bFirst);
			}
		}));
}

void SMantleStoragePanel::OnPage(const FMantleApiResult& Result, const int32 ForSerial, const bool bFirst)
{
	if (ForSerial != Serial)
	{
		return;
	}
	bLoading = false;
	FMantleStoragePage Page;
	if (!Result.bSuccess)
	{
		Error = FMantlePublisher::DescribeApiFailure(Result);
		return;
	}
	if (!FMantleMyStorage::ParsePage(Result.Body, Page))
	{
		Error = TEXT("Mantle's answer about your storage could not be read.");
		return;
	}
	if (bFirst)
	{
		Files.Reset();
	}
	for (FMantleStoredFile& File : Page.Files)
	{
		Files.Add(MakeShared<FMantleStoredFile>(MoveTemp(File)));
	}
	Page.Files.Reset();
	Totals = MoveTemp(Page);
	bLoaded = true;
	List->RequestListRefresh();
}

void SMantleStoragePanel::SelectAll()
{
	Ticked.Reset();
	bSelecting = true;
	Error.Reset();
	RequestSelectPage(FString());
}

void SMantleStoragePanel::RequestSelectPage(const FString& After)
{
	const int32 ForSerial = ++Serial;
	const TWeakPtr<SMantleStoragePanel> WeakThis = SharedThis(this);
	FMantleApiClient::SendAsync(TEXT("GET"), FMantleMyStorage::MakeListPath(/*bUnusedOnly*/ true, After), FString(),
		FMantleApiCallback::CreateLambda([WeakThis, ForSerial](const FMantleApiResult& Result)
		{
			if (const TSharedPtr<SMantleStoragePanel> This = WeakThis.Pin())
			{
				This->OnSelectPage(Result, ForSerial);
			}
		}));
}

void SMantleStoragePanel::OnSelectPage(const FMantleApiResult& Result, const int32 ForSerial)
{
	if (ForSerial != Serial)
	{
		return;
	}
	FMantleStoragePage Page;
	if (!Result.bSuccess || !FMantleMyStorage::ParsePage(Result.Body, Page))
	{
		bSelecting = false;
		Ticked.Reset();
		Error = Result.bSuccess ? FString(TEXT("Mantle's answer about your storage could not be read.")) : FMantlePublisher::DescribeApiFailure(Result);
		return;
	}
	for (FMantleStoredFile& File : Page.Files)
	{
		SetTicked(MakeShared<FMantleStoredFile>(MoveTemp(File)), true);
	}
	if (!Page.Next.IsEmpty())
	{
		RequestSelectPage(Page.Next);
		return;
	}
	bSelecting = false;
}

void SMantleStoragePanel::RemoveTicked()
{
	if (!CanFree())
	{
		return;
	}
	TArray<FString> Ids;
	FreeNames.Reset();
	for (const TPair<FString, FFile>& File : Ticked)
	{
		Ids.Add(File.Key);
		FreeNames.Add(File.Key, FMantleMyStorage::NameText(*File.Value));
	}
	FreeBodies = FMantleMyStorage::MakeFreeBodies(Ids);
	FreeIndex = 0;
	Freed = FMantleStorageFreeAnswer();
	bConfirming = false;
	bFreeing = true;
	Error.Reset();
	Note.Reset();
	SendNextFree();
}

void SMantleStoragePanel::SendNextFree()
{
	const int32 ForSerial = ++Serial;
	const TWeakPtr<SMantleStoragePanel> WeakThis = SharedThis(this);
	FMantleApiClient::SendAsync(TEXT("POST"), TEXT("/assets/free"), FreeBodies[FreeIndex],
		FMantleApiCallback::CreateLambda([WeakThis, ForSerial](const FMantleApiResult& Result)
		{
			if (const TSharedPtr<SMantleStoragePanel> This = WeakThis.Pin())
			{
				This->OnFreed(Result, ForSerial);
			}
		}), MantleStoragePanelPrivate::FreeTimeoutSeconds);
}

void SMantleStoragePanel::OnFreed(const FMantleApiResult& Result, const int32 ForSerial)
{
	if (ForSerial != Serial)
	{
		return;
	}
	FMantleStorageFreeAnswer Answer;
	if (!Result.bSuccess)
	{
		FinishFree(FMantlePublisher::DescribeApiFailure(Result));
		return;
	}
	if (!FMantleMyStorage::ParseFreeAnswer(Result.Body, Answer))
	{
		FinishFree(TEXT("Mantle's answer about the removed files could not be read."));
		return;
	}
	Freed.Results.Append(MoveTemp(Answer.Results));
	Freed.FreedCount += Answer.FreedCount;
	Freed.FreedBytes += Answer.FreedBytes;
	if (++FreeIndex < FreeBodies.Num())
	{
		SendNextFree();
		return;
	}
	FinishFree(FString());
}

void SMantleStoragePanel::FinishFree(const FString& Problem)
{
	bFreeing = false;
	// A run that stopped before anything was answered has nothing to tell but the problem.
	if (Freed.Results.Num() > 0)
	{
		Note = FMantleMyStorage::DoneText(Freed, FreeNames);
	}
	if (!Problem.IsEmpty())
	{
		Note += (Note.IsEmpty() ? TEXT("") : TEXT("\n")) + Problem;
	}
	FreeBodies.Reset();
	Refresh(/*bClearNote*/ false);
}

#undef LOCTEXT_NAMESPACE
