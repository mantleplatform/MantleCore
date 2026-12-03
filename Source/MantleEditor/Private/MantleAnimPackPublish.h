// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "MantleLibraryPublish.h"
#include "MantlePlacePublishSession.h"
#include "UObject/StrongObjectPtr.h"

class UAnimSequence;
class USkeletalMesh;

/** What an animation pack publish is made of (mantle #333 G10): the pack's name and its named clips. */
struct MANTLEEDITOR_API FMantleAnimPackInput
{
	/** One clip of the pack: its name (what a script plays as "<pack>/<name>"), its animation and the mesh it was made for. */
	struct FClip
	{
		FString Name;
		TWeakObjectPtr<UAnimSequence> Sequence;
		/** The mesh the clip is sampled over, for a clip made on the creator's own rig. Null: a clip on the UEFN, MetaHuman, UE5 or UE4 Mannequin, converted to the UEFN mannequin. */
		TWeakObjectPtr<USkeletalMesh> OwnMesh;
	};

	/** The library item's name and what it is remembered under: /Game/MantleAnimPacks/<Name>. */
	FString Name;

	/** The clips, in the order the creator gave them. */
	TArray<FClip> Clips;

	/** Why this input cannot be published, in plain words; empty when it can (each clip is checked again at conversion). */
	FString Problem() const;
};

/**
 * One animation pack, published on its own as a library item with no place: each clip is converted (FMantleAnimPack::ConvertClip), checked
 * against the place clip limits and uploaded as a place animclip by the place publish session in its library-only mode; then the pack's
 * document (FMantleAnimPack::WriteDocument) names their ids and is uploaded as kind animpack; then the pack becomes an item of kind
 * animPack. A republish makes a new version of the same item; clips that did not change are not uploaded again.
 */
class MANTLEEDITOR_API FMantleAnimPackPublishSource : public IMantlePlacePublishSource
{
public:
	UE_NONCOPYABLE(FMantleAnimPackPublishSource);

	explicit FMantleAnimPackPublishSource(FMantleAnimPackInput InInput);

	/** What an animation pack named Name is remembered under. */
	static FString PathFor(const FString& Name) { return TEXT("/Game/MantleAnimPacks/") + Name; }

	/** The key its document goes by in a FMantlePlaceAssetSet (FMantleConvertedAnimPack::Key). */
	static FString KeyFor(const FString& Name) { return TEXT("animpack:") + PathFor(Name); }

	/** The key of one clip's upload: the animation plus the mesh it is sampled over ("uefn" for the UEFN conversion), so two names on the same animation share one upload. */
	static FString ClipKeyFor(const FString& SequencePath, const FString& OwnMeshPath) { return TEXT("animpackclip:") + SequencePath + TEXT("|") + (OwnMeshPath.IsEmpty() ? FString(TEXT("uefn")) : OwnMeshPath); }

	virtual FString GetLevelName() const override { return Input.Name; }
	virtual bool Prepare(FMantleValidationResult& OutValidation, FString& OutMessage) override;
	virtual int32 NumConversionSteps() const override { return 1; }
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
	virtual void ConversionFinished() override { Held.Reset(); }
	virtual void EndPublish() override { Held.Reset(); }
	virtual bool IsLibraryOnly() const override { return true; }

private:
	FMantleAnimPackInput Input;
	/** The sequences and meshes are held here while the conversion runs. */
	TArray<TStrongObjectPtr<UObject>> Held;
	FString LinkApi;
	FString LinkAccount;
};

/** One animation pack publish at a time, ticked by the editor, so the creator keeps working. The session is kept after it ends, for its result line, until the next publish. */
class MANTLEEDITOR_API FMantleAnimPackPublish
{
public:
	static FMantleAnimPackPublish& Get();

	/** Starts publishing Input with Choice. False, with OutError in plain words, when another publish is running, the choice is not ready or the input cannot be published. */
	bool Start(FMantleAnimPackInput Input, const FMantleVehicleLibraryChoice& Choice, FString& OutError);

	bool IsBusy() const { return Session.IsValid() && !Session->IsFinished(); }

	TSharedPtr<FMantlePlacePublishSession> GetSession() const { return Session; }
	const FString& GetName() const { return Name; }

	/** Quits the editor when the running publish ends (for a harness). */
	void ExitWhenDone() { bExitWhenDone = true; }

private:
	bool Tick(float DeltaSeconds);

	TSharedPtr<FMantlePlacePublishSession> Session;
	TSharedPtr<FMantleAnimPackPublishSource> Source;
	FString Name;
	FTSTicker::FDelegateHandle TickerHandle;
	bool bExitWhenDone = false;
};
