// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleCustomAvatarPublish.h"
#include "MantleLibraryPublish.h"
#include "MantleThumbnailChoice.h"
#include "SMantleClipSlots.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

template <typename OptionType> class SComboBox;
class SMantleThumbnailSection;
class SVerticalBox;
class USkeletalMesh;

/** What the creator has chosen for one Custom avatar, kept on disk beside the project so coming back to add or replace a clip starts nowhere. */
struct FMantleCustomAvatarDraft
{
	/** The height (cm) the creator typed; 0 keeps the model's own size (shrunk to fit the 250 cm box). */
	double SizeCm = 0.0;

	TSharedRef<FMantleClipSlotsModel> Clips = MakeShared<FMantleClipSlotsModel>();

	struct FExtra
	{
		FString Name;
		FSoftObjectPath Clip;
	};
	TArray<FExtra> Extras;

	FName EyeBone;
	FName HeadBone;
	FName JawBone;
	FName UpperBodyBone;

	FMantleVehicleLibraryChoice Choice;

	/** Where Name's draft is kept: <Project>/Saved/Mantle/CustomAvatars/<Name>.json. */
	static FString FileFor(const FString& Name);

	/** The draft's text, and back; the clip slots themselves come from FMantleCustomAvatar::Slots, so only what the creator chose is written. */
	FString ToJson() const;
	bool FromJson(const FString& Text);
};

/**
 * The Custom avatar section (#326), shown under the Avatar door when the Custom route is picked: the size, the movement clips in the
 * shared Clips control (with auto-find), extra clips, the bones the game reads, the thumbnail, and Publish to the library. The panel owns the
 * Convert steps above it; this reads the body they made. Nothing here is written until Publish.
 */
class SMantleCustomAvatarSection : public SCompoundWidget
{
	/** Mantle.Dev.ClipSlotShots sets the section up and scrolls to its clips. */
	friend struct FMantleClipSlotShotAccess;

public:
	DECLARE_DELEGATE(FOnSizeChanged);

	SLATE_BEGIN_ARGS(SMantleCustomAvatarSection) {}
		/** The character picked under Avatar (a skeletal mesh), or null. */
		SLATE_ARGUMENT(TFunction<USkeletalMesh*()>, GetSource)
		/** The body the Custom route's Convert made, or null before it ran. */
		SLATE_ARGUMENT(TFunction<USkeletalMesh*()>, GetConverted)
		/** The scale the size step applied (FMantleConvertContext::CustomScale), and the Z it scaled about (CustomFeetZ). */
		SLATE_ARGUMENT(TFunction<double()>, GetScale)
		SLATE_ARGUMENT(TFunction<double()>, GetFeetZ)
		/** What the avatar is called in the library. */
		SLATE_ARGUMENT(TFunction<FString()>, GetName)
		SLATE_EVENT(FOnSizeChanged, OnSizeChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The height the creator typed (0 for the model's own). */
	double GetSizeCm() const { return Draft.SizeCm; }

	/** Another character was picked (or none): its saved choices come back and auto-find fills the empty slots. */
	void SourceChanged();

	/** The fill of the empty slots by name, again (the Find clips button). Returns a line for the creator saying what it did. */
	FString AutoFill();

	/** Draws everything again from the draft (after the converted body or the checks changed). */
	void Refresh();

	/** The input a publish would send now, from the draft and the body. */
	FMantleCustomAvatarInput MakeInput() const;

	/** Why it cannot be published now, in plain words; empty when it can (worked out when something changed, not every frame). */
	FString Problem() const { return CachedProblem; }

	const FMantleCustomAvatarDraft& GetDraft() const { return Draft; }

private:
	void ClipsChanged();
	void Save();
	void Recompute();
	FString Name() const;
	FString StatusLine() const;
	TSharedRef<SWidget> MakeBoneRow(const FText& Label, const FText& Tooltip, FName FMantleCustomAvatarDraft::* Member);
	TSharedRef<SWidget> MakeExtrasBox();
	void RebuildExtras();
	void FillBoneDefaults(const USkeletalMesh& Mesh);
	FReply OnPublish();
	FReply OnTestLocally();

	TFunction<USkeletalMesh*()> GetSource;
	TFunction<USkeletalMesh*()> GetConverted;
	TFunction<double()> GetScale;
	TFunction<double()> GetFeetZ;
	TFunction<FString()> GetNameFn;
	FOnSizeChanged OnSizeChanged;

	FMantleCustomAvatarDraft Draft;
	/** The name Draft was loaded under, so a change of avatar saves the old one first. */
	FString LoadedName;

	TSharedPtr<SMantleClipSlots> ClipSlots;
	TSharedPtr<SVerticalBox> ExtrasBox;
	TSharedPtr<SMantleThumbnailSection> Thumbnail;
	FMantleThumbnailChoice ThumbnailChoice;

	/** The bones of the source, for the pickers; the first entry is "(none)". */
	TArray<TSharedPtr<FString>> BoneChoices;
	TArray<TSharedPtr<SComboBox<TSharedPtr<FString>>>> BoneCombos;

	/** The body's own problems (bones, triangles, box), read when the converted body changes; and the last answer of Problem. */
	FString BodyProblem;
	FString CachedProblem;

	FString AutoFindStatus;
	FText PublishRefusal;
	FText TestResult;
	bool bTestError = false;
};
