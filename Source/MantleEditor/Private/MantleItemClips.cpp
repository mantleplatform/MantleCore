// Copyright Joshua Eger. All Rights Reserved.
#include "MantleItemClips.h"

#include "MantleAvatarContract.h"
#include "MantleBuiltInMannequin.h"
#include "MantleCreatorClips.h"
#include "MantleEmoteRetarget.h"
#include "MantleHandAttach.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceValidator.h"
#include "MantleWeaponBuilderKind.h"
#include "MantleWeaponBuilderLogic.h"
#include "MantleWeaponSource.h"
#include "SMantleBuilderViewport.h"

#include "Animation/AnimSequence.h"
#include "Animation/IAnimationSequenceCompiler.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableRenderAsset.h"

#define LOCTEXT_NAMESPACE "MantleItemClips"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleItemClipsPrivate
{
	/** The slots in the order of FMantleCreatorClips::ItemSlotNames, and the source field behind each. */
	TSoftObjectPtr<UAnimSequence> UMantleWeaponSource::* const Fields[] = {
		&UMantleWeaponSource::ClipHold, &UMantleWeaponSource::ClipUse, &UMantleWeaponSource::ClipEquip, &UMantleWeaponSource::ClipPutAway };
}

TSharedRef<FMantleClipSlotsModel> FMantleItemClips::MakeModel()
{
	TSharedRef<FMantleClipSlotsModel> Model = MakeShared<FMantleClipSlotsModel>();
	Model->Conversion = EMantleClipConversion::RetargetToUefn;
	const TPair<FText, FText> Words[] = {
		{ LOCTEXT("Hold", "Hold"), LOCTEXT("HoldHint", "How it is carried. Only the upper body plays; the legs keep moving.") },
		{ LOCTEXT("Use", "Use"), LOCTEXT("UseHint", "What using it looks like: eat, drink, click.") },
		{ LOCTEXT("Equip", "Equip"), LOCTEXT("EquipHint", "Taking it out.") },
		{ LOCTEXT("PutAway", "Put away"), LOCTEXT("PutAwayHint", "Putting it away.") },
	};
	const TConstArrayView<const TCHAR*> Names = FMantleCreatorClips::ItemSlotNames();
	for (int32 Index = 0; Index < Names.Num() && Index < UE_ARRAY_COUNT(Words); ++Index)
	{
		FMantleClipSlotDef& Def = Model->Slots.AddDefaulted_GetRef();
		Def.Name = Names[Index];
		Def.Label = Words[Index].Key;
		Def.Hint = Words[Index].Value;
	}
	if (const FMantleAvatarContract* Contract = FMantleAvatarContract::Get())
	{
		Model->PreviewMesh = FMantleBuiltInMannequin::UEFNMannequin(*Contract);
	}
	return Model;
}

void FMantleItemClips::ReadSource(FMantleClipSlotsModel& Model, const UMantleWeaponSource& Source)
{
	Model.Clips.Reset();
	for (int32 Index = 0; Index < Model.Slots.Num() && Index < UE_ARRAY_COUNT(MantleItemClipsPrivate::Fields); ++Index)
	{
		const TSoftObjectPtr<UAnimSequence>& Clip = Source.*MantleItemClipsPrivate::Fields[Index];
		if (!Clip.IsNull())
		{
			Model.Clips.Add(Model.Slots[Index].Name, { Clip.ToSoftObjectPath() });
		}
	}
}

void FMantleItemClips::WriteSource(const FMantleClipSlotsModel& Model, UMantleWeaponSource& Source)
{
	for (int32 Index = 0; Index < Model.Slots.Num() && Index < UE_ARRAY_COUNT(MantleItemClipsPrivate::Fields); ++Index)
	{
		const TArray<FSoftObjectPath>* Held = Model.Clips.Find(Model.Slots[Index].Name);
		Source.*MantleItemClipsPrivate::Fields[Index] = TSoftObjectPtr<UAnimSequence>(Held && Held->Num() > 0 ? (*Held)[0] : FSoftObjectPath());
	}
}

FString FMantleItemClips::Problems(const FMantleClipSlotsModel& Model)
{
	TArray<FString> Lines;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	const FMantlePlaceAssetLimits Limits = FMantlePlaceAssetLimits::FromContract();
	for (const FMantleClipSlotDef& Def : Model.Slots)
	{
		if (Model.NumClips(Def.Name) == 0)
		{
			continue;
		}
		const UAnimSequence* Sequence = Model.Load(Def.Name, 0);
		if (!Sequence)
		{
			Lines.Add(FString::Printf(TEXT("%s: the animation could not be loaded. Pick it again."), *Def.Label.ToString()));
			continue;
		}
		const USkeleton* Skeleton = Sequence->GetSkeleton();
		if (Contract && (!Skeleton || FMantleEmoteRetarget::IdentifySkeleton(Skeleton, *Contract).IsEmpty()))
		{
			Lines.Add(FString::Printf(TEXT("%s: %s is not made for the UEFN Mannequin, a MetaHuman, the UE5 Mannequin or the UE4 Mannequin. Retarget it onto one of those and pick the result."),
				*Def.Label.ToString(), *Sequence->GetName()));
			continue;
		}
		// Another mannequin's clip is retargeted from a body of its own skeleton, so the project needs one.
		if (Contract && FMantleEmoteRetarget::IdentifySkeleton(Skeleton, *Contract) != Contract->EmoteSkeleton
			&& !FMantleEmoteRetarget::ChooseSourceMesh(const_cast<UAnimSequence*>(Sequence), nullptr))
		{
			Lines.Add(FString::Printf(TEXT("%s: no skeletal mesh in this project uses %s's skeleton, so it cannot be retargeted. Give the skeleton a preview mesh."),
				*Def.Label.ToString(), *Sequence->GetName()));
			continue;
		}
		TArray<FMantleValidationIssue> Issues;
		FMantleCreatorClips::CheckClip(Sequence->GetName(), Sequence, nullptr, Limits, Issues);
		for (const FMantleValidationIssue& Issue : Issues)
		{
			if (Issue.Severity == EMantleIssueSeverity::Error)
			{
				Lines.Add(FString::Printf(TEXT("%s: %s %s"), *Def.Label.ToString(), *Issue.Problem, *Issue.Remedy));
			}
		}
	}
	return FString::Join(Lines, TEXT("\n"));
}

UAnimSequence* FMantleItemClips::MakePreview(UAnimSequence* Clip, USkeletalMesh*& InOutBody, TStrongObjectPtr<UAnimSequence>& Kept, FString& OutError)
{
	OutError.Reset();
	if (!Clip || !Clip->GetSkeleton())
	{
		OutError = TEXT("No animation was chosen.");
		return nullptr;
	}
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&OutError);
	if (!Contract)
	{
		return nullptr;
	}
	FString Why;
	const FString SkeletonId = FMantleEmoteRetarget::IdentifySkeleton(Clip->GetSkeleton(), *Contract, &Why);
	if (SkeletonId.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s is not made for a body Mantle can use (%s)."), *Clip->GetName(), *Why);
		return nullptr;
	}
	if (SkeletonId == Contract->EmoteSkeleton)
	{
		USkeletalMesh* Own = FMantleEmoteRetarget::ChooseSourceMesh(Clip, nullptr);
		if (!Own)
		{
			OutError = FString::Printf(TEXT("No skeletal mesh in this project uses %s's skeleton, so it cannot be shown. Give the skeleton a preview mesh."), *Clip->GetName());
			return nullptr;
		}
		InOutBody = Own;
		return Clip;
	}
	USkeletalMesh* Target = FMantleBuiltInMannequin::UEFNMannequin(*Contract, &OutError);
	if (!Target)
	{
		return nullptr;
	}
	TStrongObjectPtr<UAnimSequence> Made;
	const bool bOk = FMantleEmoteRetarget::RetargetAndUse(Clip, SkeletonId, FMantleEmoteRetarget::ChooseSourceMesh(Clip, nullptr), Target, *Contract,
		[&Made, Target](UAnimSequence& Retargeted, FString& OutUseError)
		{
			// The retargeted copy is deleted as soon as this returns: a duplicate stays for the preview. Its compression runs
			// asynchronously, so let it land first.
			UAnimSequence* const Compiling[] = { &Retargeted };
			UE::Anim::IAnimSequenceCompilingManager::FinishCompilation(MakeArrayView(Compiling));
			Made.Reset(DuplicateObject<UAnimSequence>(&Retargeted, GetTransientPackage()));
			if (!Made.IsValid())
			{
				OutUseError = TEXT("the retargeted animation could not be copied.");
				return false;
			}
			Made->ClearFlags(RF_Public | RF_Standalone);
			Made->SetFlags(RF_Transient);
			Made->SetPreviewMesh(Target);
			return true;
		}, OutError);
	if (!bOk)
	{
		return nullptr;
	}
	Kept = MoveTemp(Made);
	InOutBody = Target;
	return Kept.Get();
}

FMantlePreviewHeldItem FMantleItemClips::HeldItem(const UMantleWeaponSource& Source, UObject* Model, const USkeletalMesh* Body)
{
	FMantlePreviewHeldItem Held;
	UStreamableRenderAsset* Mesh = Cast<UStreamableRenderAsset>(Model);
	if (!Mesh || !Body)
	{
		return Held;
	}
	// The same fit and grip point as the export (FMantleWeaponBuilderExport): the guess, unless the creator placed their own.
	FMantleWeaponBuilderKind Kind(MantleWeaponBuilderLogic::ToFitHold(Source.Hold));
	Kind.SetFlipRotation(Source.FlipRotation);
	Kind.SetScaleOverride(Source.bScaleOverridden ? Source.FitScale : 0.f);
	const TArray<FMantleBuilderPoint> Guesses = Kind.GuessPoints(Model);
	const FName GripRole(TEXT("Grip"));
	const FMantleBuilderPoint* Grip = nullptr;
	for (const TArray<FMantleBuilderPoint>* Points : { &Guesses, &Source.Points })
	{
		// As the export reads them: the creator's points over the guesses, the last of a name winning.
		for (const FMantleBuilderPoint& Point : *Points)
		{
			if (Point.Role == GripRole)
			{
				Grip = &Point;
			}
		}
	}
	FTransform Parent = FTransform::Identity;
	if (!Grip || (!Grip->Parent.IsNone() && !MantleBuilderViewportMath::ResolveParent(Model, Grip->Parent, Parent)))
	{
		return Held;
	}
	const FTransform InMesh = Grip->Transform * Parent;
	const FTransform MeshToWeapon = Kind.GetLastFit().MeshToWeapon;
	// The grip as the exported document has it: in the fitted item's space, unscaled.
	const FTransform GripInItem(MeshToWeapon.GetRotation() * InMesh.GetRotation(), MeshToWeapon.TransformPosition(InMesh.GetLocation()));
	const MantleHandAttach::FPalm Palm = MantleHandAttach::FindPalm(*Body, /*bRightHand*/ false);
	Held.Mesh = Mesh;
	Held.Socket = Palm.Where;
	// The creator's model fitted, then the grip in the palm, then the palm on the attach point.
	Held.Local = MeshToWeapon * GripInItem.Inverse() * Palm.Offset;
	return Held;
}

#undef LOCTEXT_NAMESPACE
