// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "MantleCustomAvatar.h"
#include "MantleLibraryPublish.h"
#include "MantlePlacePublishSession.h"
#include "UObject/StrongObjectPtr.h"

class UAnimSequence;
class USkeletalMesh;

/** What a Custom avatar publish is made of (#326): the converted body, the creator's size, and the clips by slot. */
struct MANTLEEDITOR_API FMantleCustomAvatarInput
{
	/** The library item's name and what it is remembered under: /Game/MantleCustomAvatars/<Name>. */
	FString Name;

	/** The converted body (the Convert step's output on the Custom route), on its own skeleton. */
	TWeakObjectPtr<USkeletalMesh> Body;

	/** The scale the size step applied to the body (FMantleAvatarConverter::CustomScaleOf); the clips take the same. */
	double Scale = 1.0;

	/** The Z the size step scaled the body about (FMantleConvertContext::CustomFeetZ). */
	double FeetZ = 0.0;

	/** Each slot's clips, in the order the creator gave them. Idle, walk, run, jump, fall and land are required. */
	TArray<TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>> SlotClips;

	/** Extra clips by name ([a-z0-9_]{1,32}, not a slot's name). */
	TArray<TPair<FString, TWeakObjectPtr<UAnimSequence>>> Extras;

	/** Speeds (cm/s) the creator typed, by slot; they replace what the clips measure. */
	TMap<FName, double> SpeedOverrides;

	/** Impact times (seconds) the creator typed, by the clip's path name (UAnimSequence::GetPathName); each becomes the clip's "impact" marker. */
	TMap<FString, double> ImpactSeconds;

	/** Bones by name; None for unset. */
	FName EyeBone;
	FName HeadBone;
	FName JawBone;
	FName UpperBodyBone;

	/** Why this input cannot be published, in plain words; empty when it can (the set, the body and the clips are all checked again at conversion). */
	FString Problem() const;

	/**
	 * Why materials cannot be read here: without a renderer (-nullrhi, or an editor that cannot render) a material's images cannot be
	 * baked, and a publish would upload white. Empty when a renderer is there. The bool form is pure (tested).
	 */
	static FString RendererProblem(bool bCanRender);
	static FString RendererProblem();

	/**
	 * A body section whose material failed to compile (the engine draws its default material instead), or that has no material, would
	 * upload as the default. Names the first such section in plain words; empty when every section's material is sound. The text form is
	 * pure (tested); the other reads the body's materials, which needs a renderer.
	 */
	static FString MaterialProblemFor(const FString& MaterialName, int32 SectionNumber, bool bFailed);
	FString MaterialProblem() const;
};

/**
 * One Custom avatar, published on its own as a library item with no place (#326), as a weapon is: its body (a place skeletal mesh on its
 * own skeleton), the materials of its slots and each clip (a place animclip) are converted and uploaded by the place publish session in
 * its library-only mode; then its document (FMantleCustomAvatar::WriteDocument) names their ids; then the avatar becomes an item of kind
 * customAvatar. A republish uploads only what changed and makes a new version; one with nothing changed adds nothing.
 */
class MANTLEEDITOR_API FMantleCustomAvatarPublishSource : public IMantlePlacePublishSource
{
public:
	UE_NONCOPYABLE(FMantleCustomAvatarPublishSource);

	/** bPreview: Test locally's offline use, which makes no account lookup (nothing is remembered or sent); only its conversion steps run. */
	explicit FMantleCustomAvatarPublishSource(FMantleCustomAvatarInput InInput, TSharedPtr<FMantlePlaceAssetConverter> InConverter = nullptr, bool bInPreview = false);

	/** What a Custom avatar named Name is remembered under. */
	static FString PathFor(const FString& Name) { return TEXT("/Game/MantleCustomAvatars/") + Name; }

	/** The key its document goes by in a FMantlePlaceAssetSet (FMantleConvertedCustomAvatar::Key). */
	static FString KeyFor(const FString& Name) { return TEXT("customavatar:") + PathFor(Name); }

	virtual FString GetLevelName() const override { return Input.Name; }
	virtual bool Prepare(FMantleValidationResult& OutValidation, FString& OutMessage) override;
	virtual int32 NumConversionSteps() const override;
	virtual FString ConversionStepName(int32 Step) const override;
	virtual void Convert(int32 Step, FMantlePlaceAssetSet& Set) override;
	virtual bool CollectScripts(TArray<FMantlePlaceScriptUpload>& OutScripts, FString& OutMessage) override;
	virtual EMantlePlaceExportOutcome Export(const FMantlePlaceAssetSet& Set, const TMap<FString, FString>& ScriptSourceIds,
		const TMap<FString, FString>& ScriptAuthorSourceIds, FString& OutPlaceJson, TArray<FMantleValidationIssue>& OutIssues) override;
	virtual FString FindPlaceId() override { return FString(); }
	virtual void RememberPlaceId(const FString& PlaceId) override {}
	virtual void ForgetPlaceId() override {}
	virtual FString FindLibraryItem(const FString& SourcePath) override;
	virtual void RememberLibraryItem(const FString& SourcePath, const FString& ItemId) override;
	virtual void ForgetLibraryItem(const FString& SourcePath) override;
	virtual int32 LibraryGeneration(const FString& SourcePath) override;
	virtual FString AttributionFor(const FString& ObjectPath) const override;
	virtual void ConversionFinished() override { Pins.Release(); }
	virtual void EndPublish() override { Pins.Release(); }
	virtual bool IsLibraryOnly() const override { return true; }

	/** The notes the clip step wrote for the creator (root motion taken out, a rate lowered...), valid after the conversion. */
	const TArray<FString>& Notes() const { return ClipNotes; }

private:
	/** The last conversion step: every clip, then the avatar record and its picture. */
	void ConvertClipsAndAvatar(FMantlePlaceAssetSet& Set);

	FMantleCustomAvatarInput Input;
	TSharedPtr<FMantlePlaceAssetConverter> Converter;
	FMantlePlaceDependencies Dependencies;
	FMantleDependencyPins Pins;
	/** The sequences are held here while the conversion runs. */
	TArray<TStrongObjectPtr<UObject>> Held;
	TArray<FString> ClipNotes;
	FString LinkApi;
	FString LinkAccount;
	bool bPreview = false;
};

/**
 * The Custom section's Publish button: one Custom avatar publish at a time, ticked by the editor, so the creator keeps working. The session
 * is kept after it ends, for its result line, until the next publish.
 */
class MANTLEEDITOR_API FMantleCustomAvatarPublish
{
public:
	static FMantleCustomAvatarPublish& Get();

	/** Starts publishing Input with Choice. False, with OutError in plain words, when another publish is running, the choice is not ready or the input cannot be published. */
	bool Start(FMantleCustomAvatarInput Input, const FMantleVehicleLibraryChoice& Choice, FString& OutError);

	bool IsBusy() const { return Session.IsValid() && !Session->IsFinished(); }

	/** For a harness: the editor exits when the running publish ends (MANTLE_CUSTOM_AVATAR_PUBLISH_DONE or _FAILED is logged first). */
	void ExitWhenDone() { bExitWhenDone = true; }

	TSharedPtr<FMantlePlacePublishSession> GetSession() const { return Session; }
	const FString& GetName() const { return Name; }
	TSharedPtr<FMantleCustomAvatarPublishSource> GetSource() const { return Source; }

private:
	bool Tick(float DeltaSeconds);

	TSharedPtr<FMantlePlacePublishSession> Session;
	TSharedPtr<FMantleCustomAvatarPublishSource> Source;
	FString Name;
	bool bExitWhenDone = false;
	FTSTicker::FDelegateHandle TickerHandle;
};
