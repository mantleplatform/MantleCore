// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SMantleCosmeticPreviewViewport;
class SVerticalBox;
class SWidget;
class UAnimSequence;
class UAnimationAsset;
class UStreamableRenderAsset;
class USkeletalMesh;

/**
 * How the clips the creator picked become the clips Mantle plays (what the owner does with them; the control only says so in a line):
 * RetargetToUefn: made on a MetaHuman, UE5 or UE4 Mannequin, retargeted to the hidden human the way emotes are.
 * SampleOnOwnMesh: kept on the avatar's own skeleton (FMantleAnimClipWriter::SampleOnMesh), never retargeted (Custom avatars).
 */
enum class EMantleClipConversion : uint8
{
	RetargetToUefn,
	SampleOnOwnMesh,
};

/** One slot of a clip list: what it is called, what it is for, how many clips it holds, and whether a speed goes with it. Nothing here is specific to avatars. */
struct FMantleClipSlotDef
{
	FName Name;
	FText Label;
	FText Hint;
	int32 MaxClips = 1;
	bool bRequired = false;

	/** A "cm/s" box beside the slot (a clip that moves across the floor), empty until it is measured or typed. */
	bool bSpeed = false;

	/** An "Impact at (s)" box under each clip (an attack): when the blow lands. */
	bool bImpact = false;
};

/** A prop the preview body holds while it plays the clips. */
struct FMantlePreviewHeldItem
{
	/** A static or skeletal mesh (the owner keeps it alive); none holds nothing. */
	TWeakObjectPtr<UStreamableRenderAsset> Mesh;

	/** The bone or socket of the preview body it hangs from, and where it sits from there. */
	FName Socket;
	FTransform Local = FTransform::Identity;
};

/**
 * The shared Clips control's data (#326, built first; mantle #333's item and consumable clips use it too): the slots, the clips picked in each
 * (a clip is an animation asset), the speeds typed, and what to filter and preview on. The owner reads it when it publishes.
 */
struct FMantleClipSlotsModel
{
	TArray<FMantleClipSlotDef> Slots;

	/** The animation assets picked, by slot, in order. */
	TMap<FName, TArray<FSoftObjectPath>> Clips;

	/** Speeds (cm/s) by slot, set only for a slot whose box has a number in it. */
	TMap<FName, double> Speeds;

	/** Impact times (seconds) typed for a clip, by the clip's path (the number follows the clip, not its place in the list). */
	TMap<FString, double> Impacts;

	EMantleClipConversion Conversion = EMantleClipConversion::SampleOnOwnMesh;

	/** The body the preview plays the clips on (the picked avatar, or a mannequin), and the key the camera frames once per change of. */
	TWeakObjectPtr<USkeletalMesh> PreviewMesh;

	/** Optional: held in the preview. Refresh() the control after changing it. */
	FMantlePreviewHeldItem HeldItem;

	/** True hides an animation from the pickers (not on the body's skeleton, ...). Unset shows every animation. */
	TFunction<bool(const FAssetData&)> HideAsset;

	/** Called after any change. */
	FSimpleDelegate OnChanged;

	/**
	 * What the Play button shows for a clip, when it is not the clip as it is on PreviewMesh: returns the animation to loop and may name another
	 * body for it (InOutBody starts as PreviewMesh). Null result: the body holds its reference pose. Unset: the clip itself on PreviewMesh.
	 */
	TFunction<UAnimationAsset*(UAnimSequence* Clip, USkeletalMesh*& InOutBody)> PreviewAs;

	const FMantleClipSlotDef* Find(FName Slot) const;
	int32 NumClips(FName Slot) const;
	int32 TotalClips() const;

	/** Sets clip Index of Slot (Index == NumClips appends); a null path removes it. No more than the slot's MaxClips. */
	void SetClip(FName Slot, int32 Index, const FSoftObjectPath& Path);
	void RemoveClip(FName Slot, int32 Index);
	void SetSpeed(FName Slot, TOptional<double> Speed);

	/** Sets (or, with an unset or negative time, clears) the impact time typed for a clip. */
	void SetImpact(const FSoftObjectPath& Clip, TOptional<double> Seconds);

	/** The impact time of a clip: the one typed, else what the clip says (a notify or curve), else the fastest swing, else 40%. */
	TOptional<double> ImpactOf(const FSoftObjectPath& Clip) const;

	/** Where ImpactOf's number came from ("typed", "from notify Hit", "auto: fastest swing", "auto: 40%"); empty when there is none. */
	FString ImpactSourceOf(const FSoftObjectPath& Clip) const;

	/** The time of the first "impact" notify of Sequence, if it has one. Pure on the sequence (tested). */
	static TOptional<double> ImpactNotifyOf(const UAnimSequence* Sequence);

	/** What was found for each clip, so a redraw does not sample it again (by clip path). */
	mutable TMap<FString, TPair<double, FString>> ImpactCache;

	/** The loaded animation, or null. */
	UAnimSequence* Load(FName Slot, int32 Index) const;

	/** The labels of the required slots that hold no clip. */
	TArray<FString> MissingRequired() const;

	/**
	 * Free-named mode (an animation pack): there is no fixed slot table. The creator adds rows, each one clip with a name of their own typed in the
	 * row (the slot's Label); the control draws the name box, a Remove button and an "Add a clip" button. A row's Slots entry is named by an id
	 * ("clip_1", ...) that stays the same when the row is renamed, so Clips, Speeds and the rest keep following it. Off by default: the fixed-table
	 * callers are unchanged.
	 */
	bool bFreeNamed = false;

	/** Free-named mode: a widget drawn under each row (the owner puts what is particular to its clips there, such as the skeleton). Unset: nothing. */
	TFunction<TSharedRef<SWidget>(FName)> RowExtra;

	/** Free-named mode: adds an empty row called Name and returns its id. */
	FName AddFreeSlot(const FString& Name);

	/** Free-named mode: the row's name as typed. */
	FString NameOf(FName Slot) const;

	/** Free-named mode: renames a row (the id stays). */
	void RenameFreeSlot(FName Slot, const FString& NewName);

	/** Free-named mode: removes the row and its clip. */
	void RemoveFreeSlot(FName Slot);

	/** The next row id's number. */
	int32 NextFreeId = 1;
};

/**
 * The shared Clips control: a preview of the body, then each slot as a labeled row of pickers (the same browse box and "use selected" arrow
 * Build an item's picker has, SMantleWeaponBuilder.cpp MakeMeshOrSoundPicker), a play button that shows the clip on the preview, and a speed box
 * for a moving slot. A slot with room shows one empty picker more. It edits the model and tells it OnChanged; it publishes nothing.
 */
class SMantleClipSlots : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMantleClipSlots) : _ShowPreview(true) {}
		SLATE_ARGUMENT(TSharedPtr<FMantleClipSlotsModel>, Model)
		/** The preview above the rows (on by default). */
		SLATE_ARGUMENT(bool, ShowPreview)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Draws the rows again from the model (after the owner changed it, or its preview body). */
	void Refresh();

	/** Shows Animation looping on the preview body; null holds the reference pose. */
	void Preview(UAnimationAsset* Animation);

	/** The Play button: Clip as the model's PreviewAs shows it (itself on the preview body when unset). */
	void PlayClip(UAnimSequence* Clip);

	/** Puts the model's preview body on the stage (reference pose, camera framed on it) when it is not there already. */
	void ShowPreviewBody();

	/** The line over the rows: what happens to the clips; "Slots marked *" only when a slot is required. Pure (tested). */
	static FText HelpText(const FMantleClipSlotsModel& InModel);

	/** The line under the preview when the body shown has no mesh to draw (Mantle's built-in mannequin, drawn as a figure of its bones); empty otherwise. Pure (tested). */
	static FText BodyNote(const USkeletalMesh* Shown);

	/** The preview stands beside the rows from this width, else above them, low enough that the rows stay in sight. */
	static constexpr float WideFromWidth = 640.0f;
	static constexpr float SidePreviewWidth = 260.0f;
	static constexpr float SidePreviewHeight = 300.0f;
	static constexpr float StackedPreviewHeight = 180.0f;
	static bool IsWideEnough(float Width) { return Width >= WideFromWidth; }

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** The stage, for tests. */
	TSharedPtr<SMantleCosmeticPreviewViewport> GetPreviewViewport() const { return Viewport; }

private:
	void RebuildNow();
	void Arrange(bool bInWide);
	void ApplyHeldItem();
	void ShowClip(USkeletalMesh* Body, UAnimationAsset* Animation);
	TSharedRef<SWidget> MakePicker(FName Slot, int32 Index);
	TSharedRef<SWidget> MakeSlotRow(const FMantleClipSlotDef& Def);

	TSharedPtr<FMantleClipSlotsModel> Model;
	TSharedPtr<SVerticalBox> Rows;
	TSharedPtr<SWidget> Help;
	TSharedPtr<SWidget> Note;
	bool bWide = false;
	TSharedPtr<SMantleCosmeticPreviewViewport> Viewport;
	bool bRebuildQueued = false;
};
