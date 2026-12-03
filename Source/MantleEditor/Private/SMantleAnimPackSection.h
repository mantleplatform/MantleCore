// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleAnimPackPublish.h"
#include "MantleLibraryPublish.h"
#include "SMantleClipSlots.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SWidget;

/**
 * The Animation pack section (mantle #333 G10), a part of the Cosmetics panel's upload flow: a pack name, then a list of named clips in the
 * shared Clips control (its free-named mode), then Publish to the library. A clip made on the UEFN, MetaHuman, UE5 or UE4 Mannequin skeleton
 * is shown as "UEFN"; a clip on any other rig is shown as "Own rig: <skeleton>" and is sampled over a mesh on that skeleton (its animation's
 * preview mesh, or the one picked on its row). Publishing again with the same name makes a new version of the same library item.
 * Nothing is written until Publish.
 */
class SMantleAnimPackSection : public SCompoundWidget
{
	/** Mantle.Dev.ClipSlotShots sets the section up and scrolls to its clips. */
	friend struct FMantleClipSlotShotAccess;

public:
	SLATE_BEGIN_ARGS(SMantleAnimPackSection) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The input a publish would send now, from the name and the rows. */
	FMantleAnimPackInput MakeInput() const;

	/** Why it cannot be published now, in plain words; empty when it can (worked out when something changed, not every frame). */
	FString Problem() const { return CachedProblem; }

private:
	/** What a row's animation is made on, read once per animation. */
	struct FRigInfo
	{
		/** The UEFN, MetaHuman, UE5 or UE4 Mannequin skeleton: converted to UEFN, no mesh needed. */
		bool bUefn = false;
		FString SkeletonName;
		/** The animation's own preview mesh, the mesh used when none is picked on the row. */
		FString DefaultMeshPath;
	};

	const FRigInfo* RigInfoFor(FName Slot) const;
	USkeletalMesh* OwnMeshFor(FName Slot) const;
	FString RigLine(FName Slot) const;
	TSharedRef<SWidget> MakeRowExtra(FName Slot);
	void ClipsChanged();
	void Recompute();
	FString StatusLine() const;
	FReply OnPublish();

	TSharedRef<FMantleClipSlotsModel> Clips = MakeShared<FMantleClipSlotsModel>();
	TSharedPtr<SMantleClipSlots> ClipSlots;

	/** What the creator typed for the pack's name. */
	FString PackName;

	/** The mesh picked on a row, by the row's id (a clip on its own rig). */
	TMap<FName, FSoftObjectPath> MeshPicks;

	/** The rig of each animation shown, by the animation's path. */
	mutable TMap<FString, FRigInfo> RigCache;

	FMantleVehicleLibraryChoice Choice;
	FString CachedProblem;
	FText PublishRefusal;
};
