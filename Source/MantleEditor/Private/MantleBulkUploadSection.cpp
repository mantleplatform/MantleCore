// Copyright Joshua Eger. All Rights Reserved.
#include "MantleBulkUploadSection.h"

#include "MantleBulkUploadWork.h"
#include "MantleCosmeticPackage.h"

#include "Misc/Paths.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Engine/SkeletalMesh.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "MantleBulkUpload"

bool SMantleBulkUploadSection::IsSourceClassFor(const EMantleCosmeticClass Class, const FTopLevelAssetPath& AssetClass)
{
	const FString Name = AssetClass.GetAssetName().ToString();
	switch (Class)
	{
	case EMantleCosmeticClass::Hair: return Name == TEXT("SkeletalMesh") || Name == TEXT("StaticMesh") || Name == TEXT("GroomAsset");
	case EMantleCosmeticClass::Garment:
	case EMantleCosmeticClass::Avatar: return Name == TEXT("SkeletalMesh");
	case EMantleCosmeticClass::Accessory: return Name == TEXT("StaticMesh");
	case EMantleCosmeticClass::Emote: return Name == TEXT("AnimSequence");
	case EMantleCosmeticClass::Overlay: return Name == TEXT("Texture2D");
	}
	return false;
}

void SMantleBulkUploadSection::Construct(const FArguments& InArgs)
{
	GetDraft = InArgs._GetDraft;
	Runner = MakeShared<FMantleBulkRunner>(FMantleBulkJobList::DefaultFile(), [] { return MantleBulkUploadWork::Make(); });
	FString LoadError;
	if (!Runner->LoadSaved(LoadError))
	{
		Note = LoadError;
		bNoteError = true;
	}
	else if (Runner->GetList().Count(EMantleBulkJobState::Waiting) + Runner->GetList().Count(EMantleBulkJobState::Failed) > 0)
	{
		Note = TEXT("An earlier list is still here. Start continues with what was not finished; nothing already uploaded is sent again.");
	}
	RefreshRows();

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text(LOCTEXT("BulkIntro", "Each item uses the kind, slot, offers and tags set above. Pick the assets in the Content Browser, or a folder."))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("BulkAddSelected", "Add selected assets"))
				.OnClicked(this, &SMantleBulkUploadSection::OnAddSelected)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 6, 0)
			[
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("BulkFolderHint", "A Content Browser folder, such as /Game/Clothes"))
				.Text_Lambda([this] { return FText::FromString(FolderPath); })
				.OnTextChanged_Lambda([this](const FText& Text) { FolderPath = Text.ToString(); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("BulkAddFolder", "Add folder"))
				.OnClicked(this, &SMantleBulkUploadSection::OnAddFolder)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.Text_Lambda([this] { return Runner->IsRunning() ? LOCTEXT("BulkStop", "Stop") : LOCTEXT("BulkStart", "Start"); })
				.IsEnabled_Lambda([this] { return Runner->IsRunning() || Runner->GetList().NextWaiting() != INDEX_NONE; })
				.OnClicked_Lambda([this]
				{
					if (Runner->IsRunning()) { Runner->Stop(); } else { Runner->Start(); }
					RefreshRows();
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("BulkRetryAll", "Retry failed"))
				.IsEnabled_Lambda([this] { return Runner->GetList().Count(EMantleBulkJobState::Failed) > 0; })
				.OnClicked_Lambda([this] { Runner->RetryFailed(); RefreshRows(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("BulkClearDone", "Clear finished"))
				.IsEnabled_Lambda([this] { return !Runner->IsRunning() && Runner->GetList().Count(EMantleBulkJobState::Done) > 0; })
				.OnClicked_Lambda([this] { Runner->ClearDone(); RefreshRows(); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(STextBlock)
			.Text_Lambda([this] { return FText::FromString(Runner->GetList().Summary()); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Visibility_Lambda([this] { return Note.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.ColorAndOpacity_Lambda([this] { return bNoteError ? FSlateColor(FLinearColor(0.95f, 0.35f, 0.30f)) : FSlateColor::UseSubduedForeground(); })
			.Text_Lambda([this] { return FText::FromString(Note); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(SBox).MaxDesiredHeight(260.0f)
			[
				SAssignNew(List, SListView<TSharedPtr<int32>>)
				.ListItemsSource(&Rows)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SMantleBulkUploadSection::MakeRow)
			]
		]
	];

	RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateSP(this, &SMantleBulkUploadSection::TickBulkUpload));
}

void SMantleBulkUploadSection::RefreshRows()
{
	Rows.Reset();
	for (int32 Index = 0; Index < Runner->GetList().Jobs.Num(); ++Index)
	{
		Rows.Add(MakeShared<int32>(Index));
	}
	if (List.IsValid())
	{
		List->RequestListRefresh();
	}
}

EActiveTimerReturnType SMantleBulkUploadSection::TickBulkUpload(double, float)
{
	if (Runner->IsRunning())
	{
		// Rows read the list when they are drawn, so their text follows the run without a rebuild.
		Runner->Tick();
	}
	return EActiveTimerReturnType::Continue;
}

TSharedRef<ITableRow> SMantleBulkUploadSection::MakeRow(TSharedPtr<int32> Index, const TSharedRef<STableViewBase>& Owner)
{
	const int32 JobIndex = *Index;
	return SNew(STableRow<TSharedPtr<int32>>, Owner)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.4f).Padding(2.0f)
			[
				SNew(STextBlock)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this, JobIndex]
				{
					const FMantleBulkJobList& Jobs = Runner->GetList();
					return Jobs.Jobs.IsValidIndex(JobIndex) ? FText::FromString(FPaths::GetBaseFilename(Jobs.Jobs[JobIndex].AssetPath)) : FText::GetEmpty();
				})
			]
			+ SHorizontalBox::Slot().FillWidth(0.5f).Padding(2.0f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Font(FAppStyle::GetFontStyle("SmallFont"))
				.Text_Lambda([this, JobIndex]
				{
					const FMantleBulkJobList& Jobs = Runner->GetList();
					if (!Jobs.Jobs.IsValidIndex(JobIndex))
					{
						return FText::GetEmpty();
					}
					const FMantleBulkJob& Job = Jobs.Jobs[JobIndex];
					const TCHAR* Word = Job.State == EMantleBulkJobState::Done ? TEXT("Done")
						: Job.State == EMantleBulkJobState::Failed ? TEXT("Failed")
						: Job.State == EMantleBulkJobState::Running ? TEXT("Uploading") : TEXT("Waiting");
					return FText::FromString(Job.Message.IsEmpty() ? FString(Word) : FString::Printf(TEXT("%s: %s"), Word, *Job.Message));
				})
			]
			+ SHorizontalBox::Slot().FillWidth(0.5f).Padding(2.0f)
			[
				// A job refused because the garment was not authored on the body it was matched to: pick the right body, then Retry.
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(USkeletalMesh::StaticClass())
				.AllowClear(true)
				.DisplayThumbnail(false)
				.Visibility_Lambda([this, JobIndex]
				{
					const FMantleBulkJobList& Jobs = Runner->GetList();
					return Jobs.Jobs.IsValidIndex(JobIndex) && Jobs.Jobs[JobIndex].State == EMantleBulkJobState::Failed
						&& Jobs.Jobs[JobIndex].Message.Contains(TEXT("Authored on")) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.ObjectPath_Lambda([this, JobIndex]
				{
					const FMantleBulkJobList& Jobs = Runner->GetList();
					return Jobs.Jobs.IsValidIndex(JobIndex) ? Jobs.Jobs[JobIndex].AuthoredOn : FString();
				})
				.OnObjectChanged_Lambda([this, JobIndex](const FAssetData& Asset)
				{
					Runner->SetAuthoredOn(JobIndex, Asset.IsValid() ? Asset.GetObjectPathString() : FString());
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f)
			[
				SNew(SButton)
				.Visibility_Lambda([this, JobIndex]
				{
					const FMantleBulkJobList& Jobs = Runner->GetList();
					return Jobs.Jobs.IsValidIndex(JobIndex) && Jobs.Jobs[JobIndex].State == EMantleBulkJobState::Failed ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.Text(LOCTEXT("BulkRetryOne", "Retry"))
				.OnClicked_Lambda([this, JobIndex]
				{
					Runner->RetryOne(JobIndex);
					return FReply::Handled();
				})
			]
		];
}

void SMantleBulkUploadSection::AddAssets(const TArray<FAssetData>& Assets)
{
	const FMantleCosmeticDraft Draft = GetDraft ? GetDraft() : FMantleCosmeticDraft();
	int32 Added = 0;
	FString FirstError;
	for (const FAssetData& Asset : Assets)
	{
		FMantleBulkJob Job;
		Job.AssetPath = Asset.GetObjectPathString();
		Job.ClassName = LexToString(Draft.Class);
		Job.Slot = Draft.Slot;
		Job.Name = Asset.AssetName.ToString();
		Job.WearOffer = Draft.WearOffer;
		Job.PlaceOffer = Draft.PlaceOffer;
		Job.TagsText = Draft.TagsText;
		Job.bRightsDeclared = Draft.bRightsDeclared;
		Job.AuthoredOn = Draft.AuthoringBody.IsValid() ? Draft.AuthoringBody->GetPathName() : FString();
		FString Error;
		if (Runner->Add(MoveTemp(Job), Error))
		{
			++Added;
		}
		else if (FirstError.IsEmpty())
		{
			FirstError = Error;
		}
	}
	bNoteError = Added == 0 && !FirstError.IsEmpty();
	Note = FString::Printf(TEXT("Added %d."), Added);
	if (!FirstError.IsEmpty())
	{
		Note += TEXT(" ") + FirstError;
	}
	RefreshRows();
}

FReply SMantleBulkUploadSection::OnAddSelected()
{
	TArray<FAssetData> Selected;
	FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get().GetSelectedAssets(Selected);
	if (Selected.IsEmpty())
	{
		Note = TEXT("Select assets in the Content Browser first.");
		bNoteError = true;
		return FReply::Handled();
	}
	AddAssets(Selected);
	return FReply::Handled();
}

FReply SMantleBulkUploadSection::OnAddFolder()
{
	const FMantleCosmeticDraft Draft = GetDraft ? GetDraft() : FMantleCosmeticDraft();
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> Found;
	Registry.GetAssetsByPath(FName(*FolderPath), Found, true);
	Found.RemoveAll([&Draft](const FAssetData& Asset) { return !IsSourceClassFor(Draft.Class, Asset.AssetClassPath); });
	if (Found.IsEmpty())
	{
		Note = FString::Printf(TEXT("No assets of this kind in %s."), *FolderPath);
		bNoteError = true;
		return FReply::Handled();
	}
	Found.Sort([](const FAssetData& A, const FAssetData& B) { return A.GetObjectPathString() < B.GetObjectPathString(); });
	AddAssets(Found);
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
