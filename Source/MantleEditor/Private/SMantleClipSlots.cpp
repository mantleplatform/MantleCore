// Copyright Joshua Eger. All Rights Reserved.
#include "SMantleClipSlots.h"

#include "MantleAnimPack.h"

#include "MantleCosmeticPreviewViewport.h"
#include "MantleBuiltInMannequin.h"

#include "Animation/AnimSequence.h"
#include "MantleAnimClipWriter.h"
#include "MantleCustomAvatar.h"
#include "AssetRegistry/AssetData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableRenderAsset.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MantleClipSlots"

// ---- the model ----

const FMantleClipSlotDef* FMantleClipSlotsModel::Find(const FName Slot) const
{
	return Slots.FindByPredicate([Slot](const FMantleClipSlotDef& Def) { return Def.Name == Slot; });
}

int32 FMantleClipSlotsModel::NumClips(const FName Slot) const
{
	const TArray<FSoftObjectPath>* Held = Clips.Find(Slot);
	return Held ? Held->Num() : 0;
}

int32 FMantleClipSlotsModel::TotalClips() const
{
	int32 Total = 0;
	for (const TPair<FName, TArray<FSoftObjectPath>>& Slot : Clips)
	{
		Total += Slot.Value.Num();
	}
	return Total;
}

void FMantleClipSlotsModel::SetClip(const FName Slot, const int32 Index, const FSoftObjectPath& Path)
{
	const FMantleClipSlotDef* Def = Find(Slot);
	if (!Def)
	{
		return;
	}
	if (Path.IsNull())
	{
		RemoveClip(Slot, Index);
		return;
	}
	TArray<FSoftObjectPath>& Held = Clips.FindOrAdd(Slot);
	if (Held.IsValidIndex(Index))
	{
		Held[Index] = Path;
	}
	else if (Held.Num() < Def->MaxClips)
	{
		Held.Add(Path);
	}
	OnChanged.ExecuteIfBound();
}

void FMantleClipSlotsModel::RemoveClip(const FName Slot, const int32 Index)
{
	if (TArray<FSoftObjectPath>* Held = Clips.Find(Slot))
	{
		if (Held->IsValidIndex(Index))
		{
			Held->RemoveAt(Index);
			if (Held->Num() == 0)
			{
				Clips.Remove(Slot);
			}
			OnChanged.ExecuteIfBound();
		}
	}
}

void FMantleClipSlotsModel::SetSpeed(const FName Slot, const TOptional<double> Speed)
{
	if (Speed.IsSet() && Speed.GetValue() > 0.0 && FMath::IsFinite(Speed.GetValue()))
	{
		Speeds.Add(Slot, Speed.GetValue());
	}
	else
	{
		Speeds.Remove(Slot);
	}
	OnChanged.ExecuteIfBound();
}

void FMantleClipSlotsModel::SetImpact(const FSoftObjectPath& Clip, const TOptional<double> Seconds)
{
	if (Seconds.IsSet() && Seconds.GetValue() >= 0.0 && FMath::IsFinite(Seconds.GetValue()))
	{
		Impacts.Add(Clip.ToString(), Seconds.GetValue());
	}
	else
	{
		Impacts.Remove(Clip.ToString());
	}
	OnChanged.ExecuteIfBound();
}

TOptional<double> FMantleClipSlotsModel::ImpactNotifyOf(const UAnimSequence* Sequence)
{
	if (Sequence)
	{
		for (const FAnimNotifyEvent& Notify : Sequence->Notifies)
		{
			if (Notify.NotifyName == FName(TEXT("impact")))
			{
				return static_cast<double>(Notify.GetTime());
			}
		}
	}
	return TOptional<double>();
}

TOptional<double> FMantleClipSlotsModel::ImpactOf(const FSoftObjectPath& Clip) const
{
	if (const double* Typed = Impacts.Find(Clip.ToString()))
	{
		return *Typed;
	}
	if (const TPair<double, FString>* Known = ImpactCache.Find(Clip.ToString()))
	{
		return Known->Key;
	}
	const UAnimSequence* Sequence = Cast<UAnimSequence>(Clip.TryLoad());
	if (!Sequence)
	{
		return TOptional<double>();
	}
	// What the clip says; else the fastest swing sampled on the preview body; else 40% of the clip's length.
	FMantleCustomAvatar::FImpactFound Found;
	if (const TOptional<FMantleCustomAvatar::FImpactFound> Said = FMantleCustomAvatar::FindImpactIn(*Sequence))
	{
		Found = Said.GetValue();
	}
	else
	{
		FMantleAnimClipData Sampled;
		FString Error;
		const USkeletalMesh* Body = PreviewMesh.Get();
		if (Body && FMantleAnimClipWriter::SampleOnMesh(Sequence, Body, 30.0f, Sampled, Error))
		{
			Found = FMantleCustomAvatar::AutoImpact(*Sequence, Sampled, Body->GetRefSkeleton());
		}
		else
		{
			Found.Seconds = 0.4 * Sequence->GetPlayLength();
			Found.Source = TEXT("auto: 40%");
		}
	}
	ImpactCache.Add(Clip.ToString(), TPair<double, FString>(Found.Seconds, Found.Source));
	return Found.Seconds;
}

FString FMantleClipSlotsModel::ImpactSourceOf(const FSoftObjectPath& Clip) const
{
	if (Impacts.Contains(Clip.ToString()))
	{
		return TEXT("typed");
	}
	ImpactOf(Clip);
	const TPair<double, FString>* Known = ImpactCache.Find(Clip.ToString());
	return Known ? Known->Value : FString();
}

UAnimSequence* FMantleClipSlotsModel::Load(const FName Slot, const int32 Index) const
{
	const TArray<FSoftObjectPath>* Held = Clips.Find(Slot);
	return Held && Held->IsValidIndex(Index) ? Cast<UAnimSequence>((*Held)[Index].TryLoad()) : nullptr;
}

TArray<FString> FMantleClipSlotsModel::MissingRequired() const
{
	TArray<FString> Missing;
	for (const FMantleClipSlotDef& Def : Slots)
	{
		if (Def.bRequired && NumClips(Def.Name) == 0)
		{
			Missing.Add(Def.Label.ToString());
		}
	}
	return Missing;
}

FName FMantleClipSlotsModel::AddFreeSlot(const FString& Name)
{
	FMantleClipSlotDef& Def = Slots.AddDefaulted_GetRef();
	Def.Name = FName(*FString::Printf(TEXT("clip_%d"), NextFreeId++));
	Def.Label = FText::FromString(Name);
	Def.MaxClips = 1;
	const FName Id = Def.Name;
	OnChanged.ExecuteIfBound();
	return Id;
}

FString FMantleClipSlotsModel::NameOf(const FName Slot) const
{
	const FMantleClipSlotDef* Def = Find(Slot);
	return Def ? Def->Label.ToString() : FString();
}

void FMantleClipSlotsModel::RenameFreeSlot(const FName Slot, const FString& NewName)
{
	if (FMantleClipSlotDef* Def = Slots.FindByPredicate([Slot](const FMantleClipSlotDef& Each) { return Each.Name == Slot; }))
	{
		Def->Label = FText::FromString(NewName);
		OnChanged.ExecuteIfBound();
	}
}

void FMantleClipSlotsModel::RemoveFreeSlot(const FName Slot)
{
	Slots.RemoveAll([Slot](const FMantleClipSlotDef& Each) { return Each.Name == Slot; });
	Clips.Remove(Slot);
	Speeds.Remove(Slot);
	OnChanged.ExecuteIfBound();
}

// ---- the widget ----

FText SMantleClipSlots::HelpText(const FMantleClipSlotsModel& InModel)
{
	if (InModel.bFreeNamed)
	{
		return LOCTEXT("FreeNamedHelp", "Give each clip a name and pick its animation. Scripts play a clip by its name.");
	}
	const FText Kept = InModel.Conversion == EMantleClipConversion::SampleOnOwnMesh
		? LOCTEXT("ConvertOwn", "Each clip is kept on this model's own skeleton. Only animations made for it are listed.")
		: LOCTEXT("ConvertRetarget", "Each clip is retargeted to Mantle's character.");
	const bool bAnyRequired = InModel.Slots.ContainsByPredicate([](const FMantleClipSlotDef& Def) { return Def.bRequired; });
	return bAnyRequired ? FText::Format(LOCTEXT("WithRequired", "{0} Slots marked * need a clip."), Kept) : Kept;
}

FText SMantleClipSlots::BodyNote(const USkeletalMesh* Shown)
{
	return Shown && FMantleBuiltInMannequin::Is(Shown)
		? LOCTEXT("NoBodyMesh", "This project has no UEFN Mannequin mesh, so the preview shows a figure of its bones.")
		: FText::GetEmpty();
}

void SMantleClipSlots::Construct(const FArguments& InArgs)
{
	Model = InArgs._Model;
	if (InArgs._ShowPreview)
	{
		SAssignNew(Viewport, SMantleCosmeticPreviewViewport);
		const auto Line = [this] { return BodyNote(Viewport.IsValid() ? Viewport->GetShownBody() : nullptr); };
		Note = SNew(STextBlock)
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Visibility_Lambda([Line] { return Line().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.Text_Lambda(Line);
	}
	SAssignNew(Rows, SVerticalBox);
	Help = SNew(STextBlock)
		.AutoWrapText(true)
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		.Text_Lambda([this] { return Model.IsValid() ? HelpText(*Model) : FText::GetEmpty(); });
	Arrange(false);
	RebuildNow();
}

void SMantleClipSlots::Arrange(bool bInWide)
{
	bWide = bInWide;
	// The widgets stay; only where they sit changes. Detached first: a widget has one parent.
	ChildSlot[SNullWidget::NullWidget];
	TSharedRef<SVerticalBox> List = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			Help.ToSharedRef()
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			Rows.ToSharedRef()
		];
	if (!Viewport.IsValid())
	{
		ChildSlot[List];
	}
	else if (bWide)
	{
		// Beside the slots, so the preview takes none of the list's height.
		ChildSlot
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, 0, 8, 0)
			[
				SNew(SBox).WidthOverride(SidePreviewWidth)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SBox).HeightOverride(SidePreviewHeight)
						[
							Viewport.ToSharedRef()
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
					[
						Note.ToSharedRef()
					]
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				List
			]
		];
	}
	else
	{
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
			[
				SNew(SBox).HeightOverride(StackedPreviewHeight)
				[
					Viewport.ToSharedRef()
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
			[
				Note.ToSharedRef()
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				List
			]
		];
	}
}

void SMantleClipSlots::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const float Width = AllottedGeometry.GetLocalSize().X;
	if (Viewport.IsValid() && Width > 0.0f && IsWideEnough(Width) != bWide)
	{
		Arrange(!bWide);
	}
}

void SMantleClipSlots::Refresh()
{
	// Not from inside a picker's own callback: the rows are rebuilt on the next tick.
	if (bRebuildQueued)
	{
		return;
	}
	bRebuildQueued = true;
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
	{
		bRebuildQueued = false;
		RebuildNow();
		return EActiveTimerReturnType::Stop;
	}));
}

void SMantleClipSlots::ShowPreviewBody()
{
	// The preview shows the model as soon as there is one, not only after a clip's Play button (an empty stage looked broken).
	if (!Viewport.IsValid() || !Model.IsValid())
	{
		return;
	}
	USkeletalMesh* Body = Model->PreviewMesh.Get();
	if (Body && Viewport->GetShownBody() != Body)
	{
		Viewport->ShowOverlay(Body, nullptr, TMap<int32, UMaterialInterface*>(), TMap<int32, UMaterialInterface*>(), false, Body->GetPathName());
	}
	ApplyHeldItem();
}

void SMantleClipSlots::Preview(UAnimationAsset* Animation)
{
	if (Model.IsValid())
	{
		ShowClip(Model->PreviewMesh.Get(), Animation);
	}
}

void SMantleClipSlots::PlayClip(UAnimSequence* Clip)
{
	if (!Model.IsValid() || !Model->PreviewAs)
	{
		Preview(Clip);
		return;
	}
	if (!Viewport.IsValid() || !Clip)
	{
		return;
	}
	USkeletalMesh* Body = Model->PreviewMesh.Get();
	UAnimationAsset* Shown = Model->PreviewAs(Clip, Body);
	ShowClip(Body, Shown);
}

void SMantleClipSlots::ShowClip(USkeletalMesh* Body, UAnimationAsset* Animation)
{
	if (!Viewport.IsValid() || !Body)
	{
		return;
	}
	Viewport->ShowOverlay(Body, nullptr, TMap<int32, UMaterialInterface*>(), TMap<int32, UMaterialInterface*>(), false, Body->GetPathName());
	// The camera stays as it frames the body (ShowOverlay moves it only for another body): a playing clip never resizes the figure.
	Viewport->SetAnimation(Animation);
	ApplyHeldItem();
}

void SMantleClipSlots::ApplyHeldItem()
{
	if (Viewport.IsValid() && Model.IsValid())
	{
		Viewport->SetHeldItem(Model->HeldItem.Mesh.Get(), Model->HeldItem.Socket, Model->HeldItem.Local);
	}
}

void SMantleClipSlots::RebuildNow()
{
	if (!Rows.IsValid() || !Model.IsValid())
	{
		return;
	}
	Rows->ClearChildren();
	ShowPreviewBody();
	for (const FMantleClipSlotDef& Def : Model->Slots)
	{
		Rows->AddSlot().AutoHeight().Padding(0, 4, 0, 0)
		[
			MakeSlotRow(Def)
		];
	}
	if (Model->bFreeNamed)
	{
		const TSharedPtr<FMantleClipSlotsModel> Held = Model;
		Rows->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("AddClip", "Add a clip"))
				.ToolTipText(LOCTEXT("AddClipTip", "Add a row: a name, and the animation it plays."))
				.OnClicked_Lambda([this, Held]
				{
					Held->AddFreeSlot(FString());
					Refresh();
					return FReply::Handled();
				})
			]
		];
	}
}

TSharedRef<SWidget> SMantleClipSlots::MakePicker(const FName Slot, const int32 Index)
{
	const TSharedPtr<FMantleClipSlotsModel> Held = Model;
	return SNew(SObjectPropertyEntryBox)
		.AllowedClass(UAnimSequence::StaticClass())
		.DisplayThumbnail(false)
		.AllowClear(true)
		.ObjectPath_Lambda([Held, Slot, Index]
		{
			const TArray<FSoftObjectPath>* Clips = Held->Clips.Find(Slot);
			return Clips && Clips->IsValidIndex(Index) ? (*Clips)[Index].ToString() : FString();
		})
		.OnShouldFilterAsset_Lambda([Held](const FAssetData& Asset)
		{
			// Only animation sequences, and only those the owner has not hidden.
			return Asset.AssetClassPath != UAnimSequence::StaticClass()->GetClassPathName() || (Held->HideAsset && Held->HideAsset(Asset));
		})
		.OnObjectChanged_Lambda([this, Held, Slot, Index](const FAssetData& Asset)
		{
			if (Held->bFreeNamed && Asset.IsValid() && Held->NameOf(Slot).IsEmpty())
			{
				// A new row takes its name from the animation (lowercase), until the creator types another.
				Held->RenameFreeSlot(Slot, FMantleAnimPack::NameFrom(Asset.AssetName.ToString()));
			}
			Held->SetClip(Slot, Index, Asset.IsValid() ? Asset.ToSoftObjectPath() : FSoftObjectPath());
			Refresh();
		});
}

TSharedRef<SWidget> SMantleClipSlots::MakeSlotRow(const FMantleClipSlotDef& Def)
{
	const FName Slot = Def.Name;
	const TSharedPtr<FMantleClipSlotsModel> Held = Model;
	const int32 Filled = Held->NumClips(Slot);
	TSharedRef<SVerticalBox> Pickers = SNew(SVerticalBox);
	// One row per clip, and one empty picker more while there is room.
	const int32 Shown = FMath::Min(Filled + 1, Def.MaxClips);
	for (int32 Index = 0; Index < Shown; ++Index)
	{
		const bool bFilled = Index < Filled;
		TSharedRef<SVerticalBox> One = SNew(SVerticalBox);
		One->AddSlot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				MakePicker(Slot, Index)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
			[
				SNew(SButton)
				.Visibility(bFilled && (!Held->bFreeNamed || Viewport.IsValid()) ? EVisibility::Visible : EVisibility::Collapsed)
				.ToolTipText(LOCTEXT("PlayTip", "Play this clip on the preview."))
				.Text(LOCTEXT("Play", "Play"))
				.OnClicked_Lambda([this, Held, Slot, Index]
				{
					PlayClip(Held->Load(Slot, Index));
					return FReply::Handled();
				})
			]
		];
		if (Def.bImpact && bFilled)
		{
			// Where the blow lands in this clip: typed here, else read from the clip's own "impact" notify.
			const FSoftObjectPath ClipPath = (*Held->Clips.Find(Slot))[Index];
			One->AddSlot().AutoHeight().Padding(0, 1, 0, 3)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(LOCTEXT("ImpactLabel", "Impact at (s)"))
					.ToolTipText(LOCTEXT("ImpactTip", "When the blow lands. Without it, damage lands as the swing starts."))
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(90.0f)
					[
						SNew(SEditableTextBox)
						.ToolTipText(LOCTEXT("ImpactTip2", "When the blow lands. Without it, damage lands as the swing starts."))
						.Text_Lambda([Held, ClipPath]
						{
							const TOptional<double> Time = Held->ImpactOf(ClipPath);
							return Time.IsSet() ? FText::AsNumber(Time.GetValue()) : FText::GetEmpty();
						})
						.OnTextCommitted_Lambda([Held, ClipPath](const FText& Text, ETextCommit::Type)
						{
							const FString Trimmed = Text.ToString().TrimStartAndEnd();
							TOptional<double> Time;
							if (!Trimmed.IsEmpty() && Trimmed.IsNumeric())
							{
								Time = FCString::Atod(*Trimmed);
							}
							Held->SetImpact(ClipPath, Time);
						})
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(8, 0, 0, 0)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.AutoWrapText(true)
					.Text_Lambda([Held, ClipPath]
					{
						return FText::Format(LOCTEXT("ImpactHint", "{0}. Type a time to change it."), FText::FromString(Held->ImpactSourceOf(ClipPath)));
					})
				]
			];
		}
		Pickers->AddSlot().AutoHeight().Padding(0, 1)
		[
			One
		];
	}
	TSharedRef<SHorizontalBox> Header = SNew(SHorizontalBox);
	if (Held->bFreeNamed)
	{
		// The creator's own name for this clip, and a way to take the row away.
		Header->AddSlot().AutoWidth()
		[
			SNew(SBox).WidthOverride(160.0f)
			[
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("ClipNameHint", "clip name"))
				.ToolTipText(LOCTEXT("ClipNameTip", "What a script plays this clip as."))
				.Text_Lambda([Held, Slot] { return FText::FromString(Held->NameOf(Slot)); })
				.OnTextCommitted_Lambda([Held, Slot](const FText& Text, ETextCommit::Type)
				{
					Held->RenameFreeSlot(Slot, Text.ToString().TrimStartAndEnd());
				})
			]
		];
		Header->AddSlot().FillWidth(1.0f)
		[
			SNullWidget::NullWidget
		];
		Header->AddSlot().AutoWidth().Padding(4, 0, 0, 0)
		[
			SNew(SButton)
			.Text(LOCTEXT("RemoveClip", "Remove"))
			.OnClicked_Lambda([this, Held, Slot]
			{
				Held->RemoveFreeSlot(Slot);
				Refresh();
				return FReply::Handled();
			})
		];
	}
	else
	{
		Header->AddSlot().AutoWidth()
		[
			SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("BoldFont"))
			.Text(Def.bRequired ? FText::Format(LOCTEXT("RequiredLabel", "{0} *"), Def.Label) : Def.Label)
		];
		Header->AddSlot().FillWidth(1.0f).Padding(8, 0, 0, 0).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
			.Text(Def.Hint)
		];
	}
	TSharedRef<SVerticalBox> Row = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			Header
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			Pickers
		];
	if (Held->bFreeNamed && Held->RowExtra)
	{
		Row->AddSlot().AutoHeight().Padding(0, 2, 0, 0)
		[
			Held->RowExtra(Slot)
		];
	}
	if (Def.bSpeed && Filled > 0)
	{
		Row->AddSlot().AutoHeight().Padding(0, 2, 0, 0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("SpeedLabel", "Speed in cm/s (optional)"))
				.ToolTipText(LOCTEXT("SpeedTip", "How fast the clip moves across the floor, so the game can match its pace to the ground speed. Left empty, it is measured from the clip when it moves, else it plays at its own pace."))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(90.0f)
				[
					SNew(SEditableTextBox)
					.Text_Lambda([Held, Slot]
					{
						const double* Speed = Held->Speeds.Find(Slot);
						return Speed ? FText::AsNumber(*Speed) : FText::GetEmpty();
					})
					.OnTextCommitted_Lambda([Held, Slot](const FText& Text, ETextCommit::Type)
					{
						const FString Trimmed = Text.ToString().TrimStartAndEnd();
						TOptional<double> Speed;
						if (!Trimmed.IsEmpty() && Trimmed.IsNumeric())
						{
							Speed = FCString::Atod(*Trimmed);
						}
						Held->SetSpeed(Slot, Speed);
					})
				]
			]
		];
	}
	return Row;
}

#undef LOCTEXT_NAMESPACE
