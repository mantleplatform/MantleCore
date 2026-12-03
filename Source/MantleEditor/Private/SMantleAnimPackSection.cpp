// Copyright Joshua Eger. All Rights Reserved.
#include "SMantleAnimPackSection.h"

#include "MantleAnimPack.h"
#include "MantleAvatarContract.h"
#include "MantleBuiltInMannequin.h"
#include "MantleCreatorClips.h"
#include "MantleEmoteRetarget.h"
#include "MantleRuntime.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetData.h"
#include "Engine/SkeletalMesh.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MantleAnimPackSection"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleAnimPackSectionPrivate
{
	FLinearColor PackGoodColor() { return FLinearColor(0.55f, 0.80f, 0.55f); }
	FLinearColor PackWarnColor() { return FLinearColor(0.95f, 0.65f, 0.25f); }
}

void SMantleAnimPackSection::Construct(const FArguments& InArgs)
{
	using namespace MantleAnimPackSectionPrivate;
	Clips->bFreeNamed = true;
	Clips->Conversion = EMantleClipConversion::SampleOnOwnMesh;
	Clips->RowExtra = [this](FName Slot) { return MakeRowExtra(Slot); };
	Clips->PreviewAs = [this](UAnimSequence* Clip, USkeletalMesh*& InOutBody) { return ShowForPreview(Clip, InOutBody); };
	if (const FMantleAvatarContract* Contract = FMantleAvatarContract::Get())
	{
		Clips->PreviewMesh = FMantleBuiltInMannequin::UEFNMannequin(*Contract);
	}
	// One empty row to start with; the control's "Add a clip" makes more.
	Clips->AddFreeSlot(FString());
	Clips->OnChanged.BindRaw(this, &SMantleAnimPackSection::ClipsChanged);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("Help", "A set of named animations in your library. A place's script plays a clip as <pack>/<clip>. A clip can be made on the UEFN, MetaHuman, UE5 or UE4 Mannequin, or on a rig of your own."))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(STextBlock).Text(LOCTEXT("NameLabel", "Pack name"))
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("NameHint", "for example Dance moves"))
				.ToolTipText(LOCTEXT("NameTip", "What the pack is called in your library. Publishing again under the same name adds a new version of the same item."))
				.Text_Lambda([this] { return FText::FromString(PackName); })
				.OnTextChanged_Lambda([this](const FText& Text)
				{
					PackName = Text.ToString();
					Recompute();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("ClipsHeading", "Clips"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SAssignNew(ClipSlots, SMantleClipSlots).Model(Clips)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock).AutoWrapText(true)
			.ColorAndOpacity(FSlateColor(PackWarnColor()))
			.Visibility_Lambda([this] { return PreviewError.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.Text_Lambda([this] { return FText::FromString(PreviewError); })
		]
		// Publish.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("PublishHeading", "Publish to your library"))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(SCheckBox)
			.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
			.IsChecked_Lambda([this] { return Choice.bPublic ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { if (State == ECheckBoxState::Checked) { Choice.bPublic = true; } })
			[
				SNew(STextBlock).Text(LOCTEXT("PublishPublic", "Public: other creators can find it and use it in their places"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[
			SNew(SCheckBox)
			.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
			.IsChecked_Lambda([this] { return Choice.bPublic ? ECheckBoxState::Unchecked : ECheckBoxState::Checked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { if (State == ECheckBoxState::Checked) { Choice.bPublic = false; } })
			[
				SNew(STextBlock).Text(LOCTEXT("PublishPrivate", "Private: only you can use it"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(SCheckBox)
			.Visibility_Lambda([this] { return Choice.bPublic ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsChecked_Lambda([this] { return Choice.bRightsDeclared ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { Choice.bRightsDeclared = State == ECheckBoxState::Checked; })
			[
				SNew(STextBlock).AutoWrapText(true)
				.Text(LOCTEXT("PublishRights", "I own this content or its license permits public redistribution on Mantle"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::Get(), "PrimaryButton")
				.Text_Lambda([this]
				{
					const FMantleAnimPackPublish& Publisher = FMantleAnimPackPublish::Get();
					const TSharedPtr<FMantlePlacePublishSession> Session = Publisher.GetSession();
					const bool bDoneHere = Session.IsValid() && Session->IsFinished() && Session->Succeeded() && Publisher.GetName().Equals(PackName, ESearchCase::IgnoreCase);
					return bDoneHere ? LOCTEXT("Republish", "Republish") : LOCTEXT("Publish", "Publish");
				})
				.IsEnabled_Lambda([this] { return Problem().IsEmpty() && Choice.IsReady() && !FMantleAnimPackPublish::Get().IsBusy(); })
				.ToolTipText(LOCTEXT("PublishTip", "Uploads each clip and adds the pack to your Mantle library. Publishing again under the same name adds a new version of the same item; only what changed is uploaded."))
				.OnClicked(this, &SMantleAnimPackSection::OnPublish)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(12, 0, 0, 0)
			[
				SNew(STextBlock).AutoWrapText(true)
				.ColorAndOpacity_Lambda([this] { return FSlateColor(Problem().IsEmpty() ? PackGoodColor() : PackWarnColor()); })
				.Text_Lambda([this] { return FText::FromString(StatusLine()); })
			]
		]
	];
	Recompute();
}

// ---- what a row's animation is made on ----

const SMantleAnimPackSection::FRigInfo* SMantleAnimPackSection::RigInfoFor(const FName Slot) const
{
	const TArray<FSoftObjectPath>* Held = Clips->Clips.Find(Slot);
	if (!Held || Held->Num() == 0)
	{
		return nullptr;
	}
	const FString Key = (*Held)[0].ToString();
	if (const FRigInfo* Known = RigCache.Find(Key))
	{
		return Known;
	}
	const UAnimSequence* Sequence = Cast<UAnimSequence>((*Held)[0].TryLoad());
	if (!Sequence)
	{
		return nullptr;
	}
	FRigInfo Info;
	const USkeleton* Skeleton = Sequence->GetSkeleton();
	Info.SkeletonName = Skeleton ? Skeleton->GetName() : FString(TEXT("unknown"));
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	Info.SkeletonId = Contract && Skeleton ? FMantleEmoteRetarget::IdentifySkeleton(Skeleton, *Contract) : FString();
	Info.bUefn = !Info.SkeletonId.IsEmpty();
	if (const USkeletalMesh* Preview = Sequence->GetPreviewMesh())
	{
		Info.DefaultMeshPath = Preview->GetPathName();
	}
	return &RigCache.Add(Key, MoveTemp(Info));
}

USkeletalMesh* SMantleAnimPackSection::OwnMeshFor(const FName Slot) const
{
	const FRigInfo* Info = RigInfoFor(Slot);
	if (!Info || Info->bUefn)
	{
		return nullptr;
	}
	if (const FSoftObjectPath* Picked = MeshPicks.Find(Slot))
	{
		if (!Picked->IsNull())
		{
			return Cast<USkeletalMesh>(Picked->TryLoad());
		}
	}
	return Info->DefaultMeshPath.IsEmpty() ? nullptr : Cast<USkeletalMesh>(FSoftObjectPath(Info->DefaultMeshPath).TryLoad());
}

FString SMantleAnimPackSection::RigLine(const FName Slot) const
{
	const FRigInfo* Info = RigInfoFor(Slot);
	if (!Info)
	{
		return FString(TEXT("Skeleton: pick an animation"));
	}
	return RigText(Info->SkeletonId, Info->SkeletonName);
}

FString SMantleAnimPackSection::RigText(const FString& SkeletonId, const FString& SkeletonName)
{
	if (SkeletonId.IsEmpty())
	{
		return FString::Printf(TEXT("Skeleton: Own rig: %s"), *SkeletonName);
	}
	const TCHAR* Converted = SkeletonId == TEXT("metahuman") ? TEXT("MetaHuman")
		: SkeletonId == TEXT("ue5mannequin") ? TEXT("UE5 Mannequin")
		: SkeletonId == TEXT("ue4mannequin") ? TEXT("UE4 Mannequin") : nullptr;
	return Converted ? FString::Printf(TEXT("Skeleton: %s (converted to UEFN)"), Converted) : FString(TEXT("Skeleton: UEFN"));
}

UAnimationAsset* SMantleAnimPackSection::ShowForPreview(UAnimSequence* Clip, USkeletalMesh*& InOutBody)
{
	PreviewError.Reset();
	// The control names the clip, not its row: the first row holding it says which mesh a rig of the creator's own plays on.
	for (const FMantleClipSlotDef& Def : Clips->Slots)
	{
		if (Clips->Load(Def.Name, 0) != Clip)
		{
			continue;
		}
		const FRigInfo* Info = RigInfoFor(Def.Name);
		if (Info && !Info->bUefn)
		{
			USkeletalMesh* Own = OwnMeshFor(Def.Name);
			if (!Own || Own->GetSkeleton() != Clip->GetSkeleton())
			{
				PreviewError = FString::Printf(TEXT("Pick a mesh made for %s on the clip's row to see it."), *Info->SkeletonName);
				return nullptr;
			}
			InOutBody = Own;
			return Clip;
		}
		break;
	}
	return FMantleCreatorClips::MakePreview(Clip, InOutBody, Previewed, PreviewError);
}

TSharedRef<SWidget> SMantleAnimPackSection::MakeRowExtra(const FName Slot)
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
			.Text_Lambda([this, Slot] { return FText::FromString(RigLine(Slot)); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
		[
			SNew(SBox)
			.Visibility_Lambda([this, Slot]
			{
				const FRigInfo* Info = RigInfoFor(Slot);
				return Info && !Info->bUefn ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(LOCTEXT("MeshLabel", "Mesh to play it on"))
					.ToolTipText(LOCTEXT("MeshTip", "A clip on a rig of your own is sampled over a mesh made for that rig. Its animation's preview mesh is used until you pick another."))
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SObjectPropertyEntryBox)
					.AllowedClass(USkeletalMesh::StaticClass())
					.DisplayThumbnail(false)
					.AllowClear(true)
					.ObjectPath_Lambda([this, Slot]
					{
						if (const FSoftObjectPath* Picked = MeshPicks.Find(Slot))
						{
							if (!Picked->IsNull())
							{
								return Picked->ToString();
							}
						}
						const FRigInfo* Info = RigInfoFor(Slot);
						return Info ? Info->DefaultMeshPath : FString();
					})
					.OnShouldFilterAsset_Lambda([](const FAssetData& Asset)
					{
						return Asset.AssetClassPath != USkeletalMesh::StaticClass()->GetClassPathName();
					})
					.OnObjectChanged_Lambda([this, Slot](const FAssetData& Asset)
					{
						if (Asset.IsValid())
						{
							MeshPicks.Add(Slot, Asset.ToSoftObjectPath());
						}
						else
						{
							MeshPicks.Remove(Slot);
						}
						Recompute();
					})
				]
			]
		];
}

// ---- the input and its checks ----

FMantleAnimPackInput SMantleAnimPackSection::MakeInput() const
{
	FMantleAnimPackInput Input;
	Input.Name = PackName.TrimStartAndEnd();
	for (const FMantleClipSlotDef& Def : Clips->Slots)
	{
		const FString Name = Def.Label.ToString().TrimStartAndEnd();
		const bool bHasClip = Clips->NumClips(Def.Name) > 0;
		if (Name.IsEmpty() && !bHasClip)
		{
			// An empty row is just an unfinished row.
			continue;
		}
		FMantleAnimPackInput::FClip& Clip = Input.Clips.AddDefaulted_GetRef();
		Clip.Name = Name;
		Clip.Sequence = Clips->Load(Def.Name, 0);
		Clip.OwnMesh = OwnMeshFor(Def.Name);
	}
	return Input;
}

void SMantleAnimPackSection::Recompute()
{
	PublishRefusal = FText::GetEmpty();
	CachedProblem.Reset();
	for (const FMantleClipSlotDef& Def : Clips->Slots)
	{
		const FString Name = Def.Label.ToString().TrimStartAndEnd();
		if (Name.IsEmpty() && Clips->NumClips(Def.Name) == 0)
		{
			continue;
		}
		const FString Shown = Name.IsEmpty() ? FString(TEXT("a clip")) : FString::Printf(TEXT("the clip '%s'"), *Name);
		if (Clips->NumClips(Def.Name) == 0)
		{
			CachedProblem = FString::Printf(TEXT("Pick an animation for %s, or remove it."), *Shown);
			return;
		}
		const FRigInfo* Info = RigInfoFor(Def.Name);
		const UAnimSequence* Sequence = Clips->Load(Def.Name, 0);
		if (!Info || !Sequence)
		{
			CachedProblem = FString::Printf(TEXT("The animation for %s could not be loaded. Pick it again."), *Shown);
			return;
		}
		if (!Info->bUefn)
		{
			const USkeletalMesh* Mesh = OwnMeshFor(Def.Name);
			if (!Mesh)
			{
				CachedProblem = FString::Printf(TEXT("%s is made on its own rig (%s). Pick a mesh for that rig on its row, so the clip can be played on it."), *Shown, *Info->SkeletonName);
				return;
			}
			if (Mesh->GetSkeleton() != Sequence->GetSkeleton())
			{
				CachedProblem = FString::Printf(TEXT("The mesh picked for %s is not made for its rig (%s). Pick a mesh on that skeleton."), *Shown, *Info->SkeletonName);
				return;
			}
		}
	}
	CachedProblem = MakeInput().Problem();
}

void SMantleAnimPackSection::ClipsChanged()
{
	Recompute();
}

FString SMantleAnimPackSection::StatusLine() const
{
	if (!PublishRefusal.IsEmpty())
	{
		return PublishRefusal.ToString();
	}
	if (!CachedProblem.IsEmpty())
	{
		return CachedProblem;
	}
	if (Choice.bPublic && !Choice.bRightsDeclared)
	{
		return TEXT("Tick the declaration to publish publicly, or choose Private.");
	}
	const FMantleAnimPackPublish& Publisher = FMantleAnimPackPublish::Get();
	const TSharedPtr<FMantlePlacePublishSession> Session = Publisher.GetSession();
	if (Session.IsValid() && Publisher.GetName().Equals(PackName.TrimStartAndEnd(), ESearchCase::IgnoreCase))
	{
		if (!Session->IsFinished())
		{
			return FString::Printf(TEXT("%s (%d%%)"), *Session->GetStatusText(), FMath::RoundToInt(Session->GetProgress() * 100.f));
		}
		FString Said = Session->GetResult().Message;
		if (!Session->Succeeded())
		{
			for (const TArray<FMantleValidationIssue>* Issues : { &Session->GetResult().Validation.Issues, &Session->GetAttention() })
			{
				if (const FMantleValidationIssue* First = Issues->FindByPredicate([](const FMantleValidationIssue& Issue) { return Issue.Severity == EMantleIssueSeverity::Error; }))
				{
					Said += TEXT(" ") + First->Problem + (First->Remedy.IsEmpty() ? FString() : TEXT(" ") + First->Remedy);
					break;
				}
			}
		}
		return Said;
	}
	return TEXT("Ready: adds this pack to your library.");
}

FReply SMantleAnimPackSection::OnPublish()
{
	FString Error;
	PublishRefusal = FText::GetEmpty();
	if (!FMantleAnimPackPublish::Get().Start(MakeInput(), Choice, Error))
	{
		PublishRefusal = FText::FromString(Error);
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_ANIM_PACK_PUBLISH_FAILED %s"), *Error);
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
