// Copyright Joshua Eger. All Rights Reserved.
#include "SMantleCustomAvatarSection.h"

#include "MantleAvatarContract.h"
#include "MantleCustomAvatar.h"
#include "MantleModelThumbnail.h"
#include "MantleRuntime.h"
#include "MantleTestLocally.h"
#include "MantleThumbnailStore.h"
#include "SMantleThumbnailSection.h"

#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PropertyCustomizationHelpers.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MantleCustomAvatarSection"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleCustomAvatarSectionPrivate
{
	FString SafeFileName(const FString& Name)
	{
		FString Safe;
		for (const TCHAR Char : Name)
		{
			Safe.AppendChar(FChar::IsAlnum(Char) || Char == TEXT('_') || Char == TEXT('-') ? Char : TEXT('_'));
		}
		return Safe.IsEmpty() ? FString(TEXT("avatar")) : Safe;
	}

	FLinearColor GoodColor() { return FLinearColor(0.55f, 0.80f, 0.55f); }
	FLinearColor WarnColor() { return FLinearColor(0.95f, 0.65f, 0.25f); }

	/** The clip slots as the shared control takes them. */
	void FillSlots(FMantleClipSlotsModel& Model)
	{
		Model.Slots.Reset();
		for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
		{
			FMantleClipSlotDef& Def = Model.Slots.AddDefaulted_GetRef();
			Def.Name = Slot.Name;
			Def.Label = Slot.Label;
			Def.Hint = Slot.Hint;
			Def.MaxClips = Slot.MaxClips;
			Def.bRequired = Slot.bRequired;
			Def.bSpeed = Slot.bLocomotion;
			Def.bImpact = Slot.Name == FName(TEXT("attack"));
		}
		Model.Conversion = EMantleClipConversion::SampleOnOwnMesh;
	}
}

// ---- the draft on disk ----

FString FMantleCustomAvatarDraft::FileFor(const FString& Name)
{
	return FPaths::ProjectSavedDir() / TEXT("Mantle") / TEXT("CustomAvatars") / (MantleCustomAvatarSectionPrivate::SafeFileName(Name) + TEXT(".json"));
}

FString FMantleCustomAvatarDraft::ToJson() const
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("sizeCm"), SizeCm);
	const TSharedRef<FJsonObject> Slots = MakeShared<FJsonObject>();
	for (const TPair<FName, TArray<FSoftObjectPath>>& Slot : Clips->Clips)
	{
		TArray<TSharedPtr<FJsonValue>> Paths;
		for (const FSoftObjectPath& Path : Slot.Value)
		{
			Paths.Add(MakeShared<FJsonValueString>(Path.ToString()));
		}
		Slots->SetArrayField(Slot.Key.ToString(), Paths);
	}
	Root->SetObjectField(TEXT("clips"), Slots);
	const TSharedRef<FJsonObject> Speeds = MakeShared<FJsonObject>();
	for (const TPair<FName, double>& Speed : Clips->Speeds)
	{
		Speeds->SetNumberField(Speed.Key.ToString(), Speed.Value);
	}
	Root->SetObjectField(TEXT("speeds"), Speeds);
	const TSharedRef<FJsonObject> Impacts = MakeShared<FJsonObject>();
	for (const TPair<FString, double>& Impact : Clips->Impacts)
	{
		Impacts->SetNumberField(Impact.Key, Impact.Value);
	}
	Root->SetObjectField(TEXT("impacts"), Impacts);
	TArray<TSharedPtr<FJsonValue>> ExtraValues;
	for (const FExtra& Extra : Extras)
	{
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("name"), Extra.Name);
		Entry->SetStringField(TEXT("clip"), Extra.Clip.ToString());
		ExtraValues.Add(MakeShared<FJsonValueObject>(Entry));
	}
	Root->SetArrayField(TEXT("extras"), ExtraValues);
	Root->SetStringField(TEXT("eyeBone"), EyeBone.IsNone() ? FString() : EyeBone.ToString());
	Root->SetStringField(TEXT("headBone"), HeadBone.IsNone() ? FString() : HeadBone.ToString());
	Root->SetStringField(TEXT("jawBone"), JawBone.IsNone() ? FString() : JawBone.ToString());
	Root->SetStringField(TEXT("upperBodyBone"), UpperBodyBone.IsNone() ? FString() : UpperBodyBone.ToString());
	Root->SetBoolField(TEXT("public"), Choice.bPublic);
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Root, Writer);
	return Text;
}

bool FMantleCustomAvatarDraft::FromJson(const FString& Text)
{
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		return false;
	}
	SizeCm = Root->HasField(TEXT("sizeCm")) ? Root->GetNumberField(TEXT("sizeCm")) : 0.0;
	Clips->Clips.Reset();
	Clips->Speeds.Reset();
	Clips->Impacts.Reset();
	const TSharedPtr<FJsonObject>* Slots = nullptr;
	if (Root->TryGetObjectField(TEXT("clips"), Slots) && Slots)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Slot : (*Slots)->Values)
		{
			const FName SlotName(*Slot.Key);
			const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr;
			if (FMantleCustomAvatar::FindSlot(SlotName) && Slot.Value->TryGetArray(Paths) && Paths)
			{
				for (const TSharedPtr<FJsonValue>& Path : *Paths)
				{
					FString Text2;
					if (Path->TryGetString(Text2) && !Text2.IsEmpty())
					{
						Clips->Clips.FindOrAdd(SlotName).Add(FSoftObjectPath(Text2));
					}
				}
			}
		}
	}
	const TSharedPtr<FJsonObject>* Speeds = nullptr;
	if (Root->TryGetObjectField(TEXT("speeds"), Speeds) && Speeds)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Speed : (*Speeds)->Values)
		{
			double Value = 0.0;
			if (Speed.Value->TryGetNumber(Value) && Value > 0.0)
			{
				Clips->Speeds.Add(FName(*Speed.Key), Value);
			}
		}
	}
	const TSharedPtr<FJsonObject>* ImpactValues = nullptr;
	if (Root->TryGetObjectField(TEXT("impacts"), ImpactValues) && ImpactValues)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Impact : (*ImpactValues)->Values)
		{
			double Value = 0.0;
			if (Impact.Value->TryGetNumber(Value) && Value >= 0.0)
			{
				Clips->Impacts.Add(Impact.Key, Value);
			}
		}
	}
	Extras.Reset();
	const TArray<TSharedPtr<FJsonValue>>* ExtraValues = nullptr;
	if (Root->TryGetArrayField(TEXT("extras"), ExtraValues) && ExtraValues)
	{
		for (const TSharedPtr<FJsonValue>& Value : *ExtraValues)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (Value->TryGetObject(Entry) && Entry)
			{
				FExtra Extra;
				Extra.Name = (*Entry)->GetStringField(TEXT("name"));
				Extra.Clip = FSoftObjectPath((*Entry)->GetStringField(TEXT("clip")));
				Extras.Add(MoveTemp(Extra));
			}
		}
	}
	auto ReadBone = [&Root](const TCHAR* Field)
	{
		FString Bone;
		return Root->TryGetStringField(Field, Bone) && !Bone.IsEmpty() ? FName(*Bone) : FName();
	};
	EyeBone = ReadBone(TEXT("eyeBone"));
	HeadBone = ReadBone(TEXT("headBone"));
	JawBone = ReadBone(TEXT("jawBone"));
	UpperBodyBone = ReadBone(TEXT("upperBodyBone"));
	bool bPublic = true;
	if (Root->TryGetBoolField(TEXT("public"), bPublic))
	{
		Choice.bPublic = bPublic;
	}
	return true;
}

// ---- the section ----

void SMantleCustomAvatarSection::Construct(const FArguments& InArgs)
{
	using namespace MantleCustomAvatarSectionPrivate;
	GetSource = InArgs._GetSource;
	GetConverted = InArgs._GetConverted;
	GetScale = InArgs._GetScale;
	GetFeetZ = InArgs._GetFeetZ;
	GetNameFn = InArgs._GetName;
	OnSizeChanged = InArgs._OnSizeChanged;

	FillSlots(*Draft.Clips);
	Draft.Clips->HideAsset = [this](const FAssetData& Asset)
	{
		// Only animations made for the picked avatar's skeleton (the cheap check; the exact bone-table hash is checked when it publishes).
		const USkeletalMesh* Source = GetSource ? GetSource() : nullptr;
		const USkeleton* Skeleton = Source ? Source->GetSkeleton() : nullptr;
		return Skeleton && !Skeleton->IsCompatibleForEditor(Asset);
	};
	Draft.Clips->OnChanged.BindRaw(this, &SMantleCustomAvatarSection::ClipsChanged);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("Heading", "Custom avatar"))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("Help", "The model keeps its own skeleton and plays the clips you give it, and only those: a move with no clip does nothing. It goes to your library, and a place's script puts a player or an NPC into it."))
		]
		// The size.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(STextBlock).Text(LOCTEXT("SizeLabel", "Height in cm"))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(90.0f)
				[
					SNew(SEditableTextBox)
					.HintText(LOCTEXT("SizeHint", "its own"))
					.Text_Lambda([this] { return Draft.SizeCm > 0.0 ? FText::AsNumber(Draft.SizeCm) : FText::GetEmpty(); })
					.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
					{
						const FString Trimmed = Text.ToString().TrimStartAndEnd();
						const double Value = !Trimmed.IsEmpty() && Trimmed.IsNumeric() ? FCString::Atod(*Trimmed) : 0.0;
						if (!FMath::IsNearlyEqual(Value, Draft.SizeCm))
						{
							Draft.SizeCm = FMath::Clamp(Value, 0.0, 10000.0);
							Save();
							OnSizeChanged.ExecuteIfBound();
						}
					})
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[
				SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(FText::Format(LOCTEXT("SizeHelp", "Empty keeps the model's own size. Either way it is shrunk until it fits a {0} cm box, and its clips are scaled with it."),
					FText::AsNumber(static_cast<int32>(FMantleCustomAvatar::MaxBoxCm))))
			]
		]
		// The clips.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("MovementHeading", "Movement"))
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0, 0, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("FindClips", "Find clips"))
				.ToolTipText(LOCTEXT("FindClipsTip", "Fill the empty slots with the animations made for this skeleton whose names say what they are for (Idle, WalkF, JumpStart...). Check each one."))
				.OnClicked_Lambda([this]
				{
					AutoFindStatus = AutoFill();
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[
			SNew(STextBlock).AutoWrapText(true)
			.Visibility_Lambda([this] { return AutoFindStatus.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text_Lambda([this] { return FText::FromString(AutoFindStatus); })
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SAssignNew(ClipSlots, SMantleClipSlots).Model(Draft.Clips)
		]
		// The extras.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 4)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("ExtrasHeading", "Extra clips"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeExtrasBox()
		]
		// The bones.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 4)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("BonesHeading", "Bones the game reads"))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)
		[
			MakeBoneRow(LOCTEXT("EyeBone", "Eye"), LOCTEXT("EyeBoneTip", "The first-person camera sits here. Empty: near the top of the body."), &FMantleCustomAvatarDraft::EyeBone)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)
		[
			MakeBoneRow(LOCTEXT("HeadBone", "Head"), LOCTEXT("HeadBoneTip", "The head turns to look. Empty: it does not."), &FMantleCustomAvatarDraft::HeadBone)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)
		[
			MakeBoneRow(LOCTEXT("JawBone", "Jaw"), LOCTEXT("JawBoneTip", "The mouth moves with the voice. Empty: it does not."), &FMantleCustomAvatarDraft::JawBone)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1)
		[
			MakeBoneRow(LOCTEXT("UpperBodyBone", "Upper body"),
				LOCTEXT("UpperBodyBoneTip", "Attack and hit clips play on this bone and everything under it while the legs keep walking. Empty: they play on the whole body."),
				&FMantleCustomAvatarDraft::UpperBodyBone)
		]
		// The thumbnail.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 4)
		[
			SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("ThumbnailHeading", "Thumbnail"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SAssignNew(Thumbnail, SMantleThumbnailSection)
			.Target(FMantleThumbnailTarget::Square())
			.AngleSliders(true)
			.DefaultAngle(FMantleModelThumbnail::DefaultView())
			.Choice_Lambda([this] { return ThumbnailChoice; })
			.OnChoiceChanged_Lambda([this](const FMantleThumbnailChoice& Choice)
			{
				ThumbnailChoice = Choice;
				FMantleThumbnailStore::Save(Name(), TEXT("customavatar"), ThumbnailChoice, FMantleThumbnailStore::DefaultConfigFile());
			})
			.Render(FMantleModelThumbnail::RenderFor([this]() -> UObject*
			{
				USkeletalMesh* Body = GetConverted ? GetConverted() : nullptr;
				return Body ? Body : (GetSource ? GetSource() : nullptr);
			}))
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
			.IsChecked_Lambda([this] { return Draft.Choice.bPublic ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { if (State == ECheckBoxState::Checked) { Draft.Choice.bPublic = true; Save(); } })
			[
				SNew(STextBlock).Text(LOCTEXT("PublishPublic", "Public: other creators can find it and use it in their places"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
		[
			SNew(SCheckBox)
			.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
			.IsChecked_Lambda([this] { return Draft.Choice.bPublic ? ECheckBoxState::Unchecked : ECheckBoxState::Checked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { if (State == ECheckBoxState::Checked) { Draft.Choice.bPublic = false; Save(); } })
			[
				SNew(STextBlock).Text(LOCTEXT("PublishPrivate", "Private: only you can use it"))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
		[
			SNew(SCheckBox)
			.Visibility_Lambda([this] { return Draft.Choice.bPublic ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsChecked_Lambda([this] { return Draft.Choice.bRightsDeclared ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { Draft.Choice.bRightsDeclared = State == ECheckBoxState::Checked; })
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
				.Text(LOCTEXT("Publish", "Publish"))
				.IsEnabled_Lambda([this] { return Problem().IsEmpty() && Draft.Choice.IsReady() && !FMantleCustomAvatarPublish::Get().IsBusy(); })
				.ToolTipText(LOCTEXT("PublishTip", "Uploads this avatar and its clips and adds it to your Mantle library. Publishing again after a change adds a new version; only what changed is uploaded."))
				.OnClicked(this, &SMantleCustomAvatarSection::OnPublish)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("TestLocally", "Test locally"))
				.IsEnabled_Lambda([this] { return Problem().IsEmpty() && !FMantleTestLocally::Get().IsBusy(); })
				.ToolTipText(LOCTEXT("TestLocallyTip", "Open the Mantle app offline with you playing as this avatar. Nothing is uploaded: its body, materials and clips are prepared on this computer."))
				.OnClicked(this, &SMantleCustomAvatarSection::OnTestLocally)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(12, 0, 0, 0)
			[
				SNew(STextBlock).AutoWrapText(true)
				.ColorAndOpacity_Lambda([this] { return FSlateColor(Problem().IsEmpty() ? GoodColor() : WarnColor()); })
				.Text_Lambda([this] { return FText::FromString(StatusLine()); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
		[
			SNew(STextBlock).AutoWrapText(true)
			.Visibility_Lambda([this] { return TestResult.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.ColorAndOpacity_Lambda([this] { return FSlateColor(bTestError ? WarnColor() : GoodColor()); })
			.Text_Lambda([this] { return TestResult; })
		]
	];
	RebuildExtras();
	Recompute();
}

FString SMantleCustomAvatarSection::Name() const
{
	return GetNameFn ? GetNameFn() : FString();
}

void SMantleCustomAvatarSection::Save()
{
	if (!LoadedName.IsEmpty())
	{
		FFileHelper::SaveStringToFile(Draft.ToJson(), *FMantleCustomAvatarDraft::FileFor(LoadedName));
	}
	Recompute();
}

void SMantleCustomAvatarSection::Recompute()
{
	if (!GetConverted || !GetConverted())
	{
		CachedProblem = TEXT("Convert the model first (the Custom button above), then set up its clips.");
	}
	else if (!BodyProblem.IsEmpty())
	{
		CachedProblem = BodyProblem;
	}
	else
	{
		CachedProblem = MakeInput().Problem();
	}
}

void SMantleCustomAvatarSection::ClipsChanged()
{
	Save();
}

void SMantleCustomAvatarSection::SourceChanged()
{
	if (!LoadedName.IsEmpty())
	{
		Save();
	}
	const FString NewName = Name();
	LoadedName = NewName;
	USkeletalMesh* Source = GetSource ? GetSource() : nullptr;
	FMantleCustomAvatarDraft Fresh;
	MantleCustomAvatarSectionPrivate::FillSlots(*Fresh.Clips);
	FString Text;
	const bool bHadSaved = !NewName.IsEmpty() && FFileHelper::LoadFileToString(Text, *FMantleCustomAvatarDraft::FileFor(NewName)) && Fresh.FromJson(Text);
	Draft.SizeCm = Fresh.SizeCm;
	Draft.Clips->Clips = Fresh.Clips->Clips;
	Draft.Clips->Speeds = Fresh.Clips->Speeds;
	Draft.Clips->Impacts = Fresh.Clips->Impacts;
	Draft.Extras = Fresh.Extras;
	Draft.EyeBone = Fresh.EyeBone;
	Draft.HeadBone = Fresh.HeadBone;
	Draft.JawBone = Fresh.JawBone;
	Draft.UpperBodyBone = Fresh.UpperBodyBone;
	Draft.Choice.bPublic = Fresh.Choice.bPublic;
	Draft.Choice.bRightsDeclared = false;
	Draft.Clips->PreviewMesh = Source;
	BoneChoices.Reset();
	BoneChoices.Add(MakeShared<FString>(TEXT("(none)")));
	if (Source)
	{
		for (const FMeshBoneInfo& Bone : Source->GetRefSkeleton().GetRawRefBoneInfo())
		{
			BoneChoices.Add(MakeShared<FString>(Bone.Name.ToString()));
		}
		if (!bHadSaved)
		{
			FillBoneDefaults(*Source);
		}
	}
	for (const TSharedPtr<SComboBox<TSharedPtr<FString>>>& Combo : BoneCombos)
	{
		if (Combo.IsValid())
		{
			Combo->RefreshOptions();
		}
	}
	AutoFindStatus.Reset();
	if (Source && !bHadSaved)
	{
		AutoFindStatus = AutoFill();
	}
	FMantleThumbnailStore::Load(NewName, TEXT("customavatar"), ThumbnailChoice, FMantleThumbnailStore::DefaultConfigFile());
	Refresh();
	if (Thumbnail.IsValid())
	{
		Thumbnail->Refresh();
	}
}

void SMantleCustomAvatarSection::FillBoneDefaults(const USkeletalMesh& Mesh)
{
	const TArray<FMeshBoneInfo>& Bones = Mesh.GetRefSkeleton().GetRawRefBoneInfo();
	auto FindBone = [&Bones](TFunctionRef<bool(const FString&)> Test) -> FName
	{
		for (const FMeshBoneInfo& Bone : Bones)
		{
			if (Test(Bone.Name.ToString().ToLower()))
			{
				return Bone.Name;
			}
		}
		return FName();
	};
	Draft.HeadBone = FindBone([](const FString& N) { return N == TEXT("head"); });
	Draft.JawBone = FindBone([](const FString& N) { return N.Contains(TEXT("jaw")); });
	Draft.EyeBone = FindBone([](const FString& N) { return N == TEXT("eye") || N.StartsWith(TEXT("eye_l")) || N.StartsWith(TEXT("eye_r")); });
	// The first spine bone above the pelvis: the lowest bone with "spine" in its name, in the bone table's order.
	Draft.UpperBodyBone = FindBone([](const FString& N) { return N.Contains(TEXT("spine")); });
}

FString SMantleCustomAvatarSection::AutoFill()
{
	USkeletalMesh* Source = GetSource ? GetSource() : nullptr;
	if (!Source)
	{
		return TEXT("Pick the avatar first.");
	}
	const FMantleCustomAvatar::FPicked Picked = FMantleCustomAvatar::AutoPick(*Source);
	int32 Filled = 0;
	TArray<FString> Skipped = Picked.Left;
	for (const TPair<FName, TArray<FSoftObjectPath>>& Slot : Picked.Slots)
	{
		// Only empty slots: what the creator picked stays.
		if (Draft.Clips->NumClips(Slot.Key) > 0)
		{
			for (const FSoftObjectPath& Path : Slot.Value)
			{
				Skipped.Add(FPackageName::ObjectPathToObjectName(Path.ToString()));
			}
			continue;
		}
		Draft.Clips->Clips.Add(Slot.Key, Slot.Value);
		Filled += Slot.Value.Num();
	}
	Save();
	if (ClipSlots.IsValid())
	{
		ClipSlots->Refresh();
	}
	FString Said = FString::Printf(TEXT("Filled %d clip(s) by name. Check each one."), Filled);
	if (Skipped.Num() > 0)
	{
		Said += FString::Printf(TEXT(" Not used: %s. Add one in a slot or as an extra if you want it."), *FString::Join(Skipped, TEXT(", ")));
	}
	return Said;
}

void SMantleCustomAvatarSection::Refresh()
{
	BodyProblem.Reset();
	const USkeletalMesh* Converted = GetConverted ? GetConverted() : nullptr;
	if (const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(); Converted && Contract)
	{
		BodyProblem = FString::Join(FMantleCustomAvatar::CheckBody(*Converted, *Contract), TEXT(" "));
	}
	Recompute();
	if (ClipSlots.IsValid())
	{
		ClipSlots->Refresh();
	}
	RebuildExtras();
}

TSharedRef<SWidget> SMantleCustomAvatarSection::MakeBoneRow(const FText& Label, const FText& Tooltip, FName FMantleCustomAvatarDraft::* Member)
{
	TSharedPtr<SComboBox<TSharedPtr<FString>>> Combo;
	SAssignNew(Combo, SComboBox<TSharedPtr<FString>>)
		.OptionsSource(&BoneChoices)
		.ToolTipText(Tooltip)
		.OnGenerateWidget_Lambda([](TSharedPtr<FString> Item) { return SNew(STextBlock).Text(FText::FromString(*Item)); })
		.OnSelectionChanged_Lambda([this, Member](TSharedPtr<FString> Item, ESelectInfo::Type)
		{
			if (Item.IsValid())
			{
				Draft.*Member = *Item == TEXT("(none)") ? FName() : FName(**Item);
				Save();
			}
		})
		[
			SNew(STextBlock).Text_Lambda([this, Member]
			{
				const FName Bone = Draft.*Member;
				return Bone.IsNone() ? LOCTEXT("NoBone", "(none)") : FText::FromName(Bone);
			})
		];
	BoneCombos.Add(Combo);
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(90.0f)
			[
				SNew(STextBlock).Text(Label).ToolTipText(Tooltip)
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			Combo.ToSharedRef()
		];
}

TSharedRef<SWidget> SMantleCustomAvatarSection::MakeExtrasBox()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 2)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("ExtrasHelp", "Any other clips, each with a name (lowercase letters, digits and underscores) that scripts play it by."))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SAssignNew(ExtrasBox, SVerticalBox)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
		[
			SNew(SButton)
			.Text(LOCTEXT("AddExtra", "Add an extra clip"))
			.OnClicked_Lambda([this]
			{
				int32 Number = Draft.Extras.Num() + 1;
				FString Name;
				do
				{
					Name = FString::Printf(TEXT("extra_%d"), Number++);
				}
				while (Draft.Extras.ContainsByPredicate([&Name](const FMantleCustomAvatarDraft::FExtra& Extra) { return Extra.Name == Name; }));
				Draft.Extras.Add({ Name, FSoftObjectPath() });
				Save();
				RebuildExtras();
				return FReply::Handled();
			})
		];
}

void SMantleCustomAvatarSection::RebuildExtras()
{
	if (!ExtrasBox.IsValid())
	{
		return;
	}
	ExtrasBox->ClearChildren();
	for (int32 Index = 0; Index < Draft.Extras.Num(); ++Index)
	{
		ExtrasBox->AddSlot().AutoHeight().Padding(0, 1)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(140.0f)
				[
					SNew(SEditableTextBox)
					.Text_Lambda([this, Index] { return Draft.Extras.IsValidIndex(Index) ? FText::FromString(Draft.Extras[Index].Name) : FText::GetEmpty(); })
					.OnTextCommitted_Lambda([this, Index](const FText& Text, ETextCommit::Type)
					{
						if (Draft.Extras.IsValidIndex(Index))
						{
							Draft.Extras[Index].Name = Text.ToString().TrimStartAndEnd().ToLower();
							Save();
						}
					})
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(4, 0, 0, 0)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(UAnimSequence::StaticClass())
				.DisplayThumbnail(false)
				.AllowClear(true)
				.ObjectPath_Lambda([this, Index] { return Draft.Extras.IsValidIndex(Index) ? Draft.Extras[Index].Clip.ToString() : FString(); })
				.OnShouldFilterAsset_Lambda([this](const FAssetData& Asset)
				{
					return Asset.AssetClassPath != UAnimSequence::StaticClass()->GetClassPathName() || (Draft.Clips->HideAsset && Draft.Clips->HideAsset(Asset));
				})
				.OnObjectChanged_Lambda([this, Index](const FAssetData& Asset)
				{
					if (Draft.Extras.IsValidIndex(Index))
					{
						Draft.Extras[Index].Clip = Asset.IsValid() ? Asset.ToSoftObjectPath() : FSoftObjectPath();
						Save();
					}
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
			[
				SNew(SButton)
				.Text(LOCTEXT("RemoveExtra", "Remove"))
				.OnClicked_Lambda([this, Index]
				{
					if (Draft.Extras.IsValidIndex(Index))
					{
						Draft.Extras.RemoveAt(Index);
						Save();
						RebuildExtras();
					}
					return FReply::Handled();
				})
			]
		];
	}
}

FMantleCustomAvatarInput SMantleCustomAvatarSection::MakeInput() const
{
	FMantleCustomAvatarInput Input;
	Input.Name = Name();
	Input.Body = GetConverted ? GetConverted() : nullptr;
	Input.Scale = GetScale ? GetScale() : 1.0;
	Input.FeetZ = GetFeetZ ? GetFeetZ() : 0.0;
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		const TArray<FSoftObjectPath>* Paths = Draft.Clips->Clips.Find(Slot.Name);
		if (!Paths)
		{
			continue;
		}
		TArray<TWeakObjectPtr<UAnimSequence>> Loaded;
		for (const FSoftObjectPath& Path : *Paths)
		{
			Loaded.Add(Cast<UAnimSequence>(Path.TryLoad()));
		}
		Input.SlotClips.Emplace(Slot.Name, MoveTemp(Loaded));
	}
	for (const FMantleCustomAvatarDraft::FExtra& Extra : Draft.Extras)
	{
		if (!Extra.Clip.IsNull())
		{
			Input.Extras.Emplace(Extra.Name, Cast<UAnimSequence>(Extra.Clip.TryLoad()));
		}
	}
	Input.SpeedOverrides = Draft.Clips->Speeds;
	for (const TPair<FString, double>& Impact : Draft.Clips->Impacts)
	{
		Input.ImpactSeconds.Add(Impact.Key, Impact.Value);
	}
	Input.EyeBone = Draft.EyeBone;
	Input.HeadBone = Draft.HeadBone;
	Input.JawBone = Draft.JawBone;
	Input.UpperBodyBone = Draft.UpperBodyBone;
	return Input;
}

FString SMantleCustomAvatarSection::StatusLine() const
{
	if (!PublishRefusal.IsEmpty())
	{
		return PublishRefusal.ToString();
	}
	if (!CachedProblem.IsEmpty())
	{
		return CachedProblem;
	}
	if (Draft.Choice.bPublic && !Draft.Choice.bRightsDeclared)
	{
		return TEXT("Tick the declaration to publish publicly, or choose Private.");
	}
	const FMantleCustomAvatarPublish& Publisher = FMantleCustomAvatarPublish::Get();
	const TSharedPtr<FMantlePlacePublishSession> Session = Publisher.GetSession();
	if (Session.IsValid() && Publisher.GetName().Equals(Name(), ESearchCase::IgnoreCase))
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
	return TEXT("Ready: adds this avatar to your library. A place stores it in Place Settings > Storage.");
}

FReply SMantleCustomAvatarSection::OnTestLocally()
{
	TestResult = FText::GetEmpty();
	bTestError = false;
	FString Error;
	FString Notice;
	if (FMantleTestLocally::Get().RunWithCustomAvatar(MakeInput(), Error, Notice))
	{
		TestResult = FText::FromString(Notice.IsEmpty() ? FString(TEXT("The Mantle app is opening with you as this avatar.")) : Notice);
	}
	else
	{
		TestResult = FText::FromString(Error.IsEmpty() ? FString(TEXT("The test was canceled.")) : Error);
		bTestError = !Error.IsEmpty();
	}
	return FReply::Handled();
}

FReply SMantleCustomAvatarSection::OnPublish()
{
	FString Error;
	PublishRefusal = FText::GetEmpty();
	if (!FMantleCustomAvatarPublish::Get().Start(MakeInput(), Draft.Choice, Error))
	{
		PublishRefusal = FText::FromString(Error);
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_CUSTOM_AVATAR_PUBLISH_FAILED %s"), *Error);
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
