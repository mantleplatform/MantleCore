// Copyright Joshua Eger. All Rights Reserved.
//
// Maintainer command: Mantle.Dev.MakeCreatorClip <AnimSequence> <OutFile.man1>
// Converts one clip exactly as an item's clip is converted at publish, writes the MAN1 bytes and a .json beside them (skeleton
// hash, bones, frames), and logs MANTLE_CREATOR_CLIP. See FMantleCreatorClips (MantleCreatorClips.h).
#include "MantleCreatorClips.h"

#include "MantleAnimClipWriter.h"
#include "MantleAvatarContract.h"
#include "MantleBuiltInMannequin.h"
#include "MantleEmoteRetarget.h"
#include "MantlePlaceValidator.h"
#include "MantleSha256.h"
#include "MantleSkeletonHash.h"

#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/IAnimationSequenceCompiler.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogMantleCreatorClips, Log, All);

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleCreatorClipsPrivate
{
	FMantleValidationIssue Issue(const EMantleIssueSeverity Severity, const FString& Problem, const FString& Remedy)
	{
		return FMantleValidationIssue{ Severity, FString(), Problem, Remedy };
	}

	/**
	 * Samples Sequence over Mesh's bones and encodes it as a place clip. Fixture, when given (the contract's uefn skeleton): the clip's bone
	 * table is the fixture's, in the fixture's order, whatever Mesh has (the plugin's built-in mannequin lacks the prop and virtual bones
	 * that the backend's uefn skeleton carries, and a project's own mannequin may have more), so every UEFN clip hashes the same. Tracks
	 * bind by bone name, a bone with no track keeps its rest pose, and a track on a bone the fixture does not have is dropped.
	 */
	bool SampleAndEncode(const UAnimSequence* Sequence, const USkeletalMesh* Mesh, FMantleCreatorClip& Out, FString& OutError, const FMantleContractSkeleton* Fixture = nullptr)
	{
		FMantleAnimClipData Clip;
		if (!FMantleAnimClipWriter::SampleOnMesh(Sequence, Mesh, FMantlePlaceAssetLimits::ClipFrameRate, Clip, OutError))
		{
			return false;
		}
		if (Fixture)
		{
			TArray<FString> Dropped;
			for (const FMantleAnimClipTrackData& Track : Clip.Tracks)
			{
				if (Fixture->Find(Track.Bone) == INDEX_NONE)
				{
					Dropped.Add(Track.Bone.ToString());
				}
			}
			Clip.Tracks.RemoveAll([Fixture](const FMantleAnimClipTrackData& Track) { return Fixture->Find(Track.Bone) == INDEX_NONE; });
			if (!Dropped.IsEmpty())
			{
				UE_LOG(LogMantleCreatorClips, Log, TEXT("MANTLE_CREATOR_CLIP dropped %d tracks: %s (%s)"), Dropped.Num(), *FString::Join(Dropped, TEXT(", ")), *Sequence->GetName());
			}
			// Tracks the sampler never saw: the animation moves a bone the target mesh does not have. A bone the UEFN skeleton does have
			// (a prop or virtual bone the in-memory mannequin lacks) is a real loss for a held item, so it is named apart.
			TArray<FString> Missing;
			if (const IAnimationDataModel* Model = Sequence->GetDataModel())
			{
				TArray<FName> TrackNames;
				Model->GetBoneTrackNames(TrackNames);
				for (const FName TrackName : TrackNames)
				{
					if (Mesh->GetRefSkeleton().FindRawBoneIndex(TrackName) == INDEX_NONE && Fixture->Find(TrackName) != INDEX_NONE)
					{
						Missing.Add(TrackName.ToString());
					}
				}
			}
			if (!Missing.IsEmpty())
			{
				UE_LOG(LogMantleCreatorClips, Warning, TEXT("MANTLE_CREATOR_CLIP dropped %d tracks because %s has no such bone: %s (%s)"), Missing.Num(), *Mesh->GetName(),
					*FString::Join(Missing, TEXT(", ")), *Sequence->GetName());
			}
			if (Clip.Tracks.IsEmpty())
			{
				OutError = FString::Printf(TEXT("%s animates no bone of the UEFN skeleton."), *Sequence->GetName());
				return false;
			}
			Clip.SkeletonBones = Fixture->Bones;
			Clip.SkeletonParents = Fixture->Parents;
			Clip.SkeletonHash = FMantleSkeletonHash::Compute(Clip.SkeletonBones, Clip.SkeletonParents);
			FMantleAnimClipWriter::Canonicalize(Clip);
		}
		Out.Bytes = FMantleAnimClipWriter::Encode(Clip);
		Out.Hash = FMantleSha256::AssetHash(Out.Bytes);
		Out.SkeletonHash = Clip.SkeletonHash;
		Out.Frames = Clip.FrameCount;
		Out.Tracks = Clip.Tracks.Num();
		Out.Bones = Clip.SkeletonBones.Num();
		Out.Seconds = Clip.DurationSeconds();
		return true;
	}
}

UAnimSequence* FMantleCreatorClips::MakePreview(UAnimSequence* Clip, USkeletalMesh*& InOutBody, TStrongObjectPtr<UAnimSequence>& Kept, FString& OutError)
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

bool FMantleCreatorClips::ConvertToUefn(UAnimSequence* Sequence, FMantleCreatorClip& Out, FString& OutError, USkeletalMesh* PickedBody)
{
	using namespace MantleCreatorClipsPrivate;
	Out = FMantleCreatorClip();
	if (!Sequence || !Sequence->GetSkeleton())
	{
		OutError = TEXT("no animation was chosen.");
		return false;
	}
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&OutError);
	if (!Contract)
	{
		return false;
	}
	FString Why;
	const FString SkeletonId = FMantleEmoteRetarget::IdentifySkeleton(Sequence->GetSkeleton(), *Contract, &Why);
	if (SkeletonId.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s is not made for a body Mantle can use: its skeleton %s is not the UEFN Mannequin, a MetaHuman, the UE5 Mannequin or the UE4 Mannequin (%s). Retarget it onto one of those and pick the result."),
			*Sequence->GetName(), *Sequence->GetSkeleton()->GetName(), *Why);
		return false;
	}
	FString MeshError;
	USkeletalMesh* Target = FMantleBuiltInMannequin::UEFNMannequin(*Contract, &MeshError);
	if (!Target)
	{
		OutError = FString::Printf(TEXT("Mantle's UEFN mannequin is not available to play %s on (%s): reinstall the Mantle plugin."), *Sequence->GetName(), *MeshError);
		return false;
	}
	const FMantleContractSkeleton* UefnFixture = Contract->FindSkeleton(Contract->EmoteSkeleton);
	if (!UefnFixture)
	{
		OutError = FString::Printf(TEXT("Mantle's contract has no %s skeleton to write %s against: reinstall the Mantle plugin."), *Contract->EmoteSkeleton, *Sequence->GetName());
		return false;
	}
	if (SkeletonId == Contract->EmoteSkeleton)
	{
		if (!SampleAndEncode(Sequence, Target, Out, OutError, UefnFixture))
		{
			return false;
		}
		Out.Note = FString::Printf(TEXT("%s is made on the UEFN Mannequin: sampled as it is over %s."), *Sequence->GetName(), *Target->GetName());
		return true;
	}
	FString SourceFrom;
	USkeletalMesh* Source = FMantleEmoteRetarget::ChooseSourceMesh(Sequence, PickedBody, &SourceFrom);
	FString HandsNote;
	FMantleCreatorClip Made;
	const bool bOk = FMantleEmoteRetarget::RetargetAndUse(Sequence, SkeletonId, Source, Target, *Contract,
		[&Made, Sequence, Target, Fixture = UefnFixture](UAnimSequence& Retargeted, FString& OutUseError)
		{
			FString SampleError;
			if (!SampleAndEncode(&Retargeted, Target, Made, SampleError, Fixture))
			{
				OutUseError = FString::Printf(TEXT("the retargeted %s could not be read: %s"), *Sequence->GetName(), *SampleError);
				return false;
			}
			return true;
		}, OutError, &HandsNote);
	if (!bOk)
	{
		return false;
	}
	Out = MoveTemp(Made);
	UE_LOG(LogMantleCreatorClips, Log, TEXT("MANTLE_CREATOR_CLIP_RETARGETED %s skeleton=%s retargeter=%s"), *Sequence->GetPathName(), *SkeletonId,
		*FPackageName::ObjectPathToObjectName(FString(FMantleEmoteRetarget::RetargeterPathFor(SkeletonId))));
	Out.Note = FString::Printf(TEXT("%s retargeted from the %s skeleton (played on %s, %s) onto %s."), *Sequence->GetName(), *SkeletonId,
		Source ? *Source->GetName() : TEXT("none"), *SourceFrom, *Target->GetName());
	if (!HandsNote.IsEmpty())
	{
		Out.Note += TEXT(" ") + HandsNote;
	}
	return true;
}

bool FMantleCreatorClips::ConvertOnOwnMesh(const UAnimSequence* Sequence, const USkeletalMesh* Mesh, FMantleCreatorClip& Out, FString& OutError)
{
	Out = FMantleCreatorClip();
	if (!MantleCreatorClipsPrivate::SampleAndEncode(Sequence, Mesh, Out, OutError))
	{
		return false;
	}
	Out.Note = FString::Printf(TEXT("%s sampled over %s's own bones."), *Sequence->GetName(), *Mesh->GetName());
	return true;
}

bool FMantleCreatorClips::CheckClip(const FString& Name, const UAnimSequence* Sequence, const FMantleCreatorClip* Converted,
	const FMantlePlaceAssetLimits& Limits, TArray<FMantleValidationIssue>& OutIssues)
{
	using namespace MantleCreatorClipsPrivate;
	const int32 Before = OutIssues.Num();
	// Its length (and the rest FMantlePlaceAssets checks of a place clip), before anything is converted.
	FMantlePlaceAssets::CheckClip(Sequence, FString(), Limits, OutIssues);
	if (Converted)
	{
		if (Converted->Bytes.Num() > Limits.MaxClipCookedBytes)
		{
			OutIssues.Add(Issue(EMantleIssueSeverity::Error,
				FString::Printf(TEXT("Clip '%s' is %.1f MB as a Mantle clip; a clip may be at most %.0f MB."), *Name,
					Converted->Bytes.Num() / (1024.0 * 1024.0), Limits.MaxClipCookedBytes / (1024.0 * 1024.0)),
				TEXT("Shorten it, or animate fewer bones.")));
		}
		if (Converted->Bones > Limits.MaxSkeletalBones)
		{
			OutIssues.Add(Issue(EMantleIssueSeverity::Error,
				FString::Printf(TEXT("Clip '%s' is made for a skeleton with %d bones; a clip may have at most %d."), *Name, Converted->Bones, Limits.MaxSkeletalBones),
				TEXT("Make it on a skeleton with fewer bones.")));
		}
		if (!Sequence && Converted->Seconds > Limits.MaxClipSeconds + 1.0e-6)
		{
			OutIssues.Add(Issue(EMantleIssueSeverity::Error,
				FString::Printf(TEXT("Clip '%s' is %.1f s long; a clip may be at most %g s."), *Name, Converted->Seconds, Limits.MaxClipSeconds),
				TEXT("Trim the animation, or split it.")));
		}
	}
	for (int32 Index = Before; Index < OutIssues.Num(); ++Index)
	{
		if (OutIssues[Index].Severity == EMantleIssueSeverity::Error)
		{
			return false;
		}
	}
	return true;
}

TConstArrayView<const TCHAR*> FMantleCreatorClips::ItemSlotNames()
{
	static const TCHAR* const Names[] = { TEXT("hold"), TEXT("use"), TEXT("equip"), TEXT("putAway") };
	return TConstArrayView<const TCHAR*>(Names);
}

bool FMantleCreatorClips::CheckItemTotal(const TConstArrayView<const FMantleCreatorClip*> Clips, TArray<FMantleValidationIssue>& OutIssues)
{
	int64 Total = 0;
	for (const FMantleCreatorClip* Clip : Clips)
	{
		Total += Clip ? Clip->Bytes.Num() : 0;
	}
	if (Total <= MaxItemClipBytes)
	{
		return true;
	}
	OutIssues.Add(MantleCreatorClipsPrivate::Issue(EMantleIssueSeverity::Error,
		FString::Printf(TEXT("This item's clips together are %.1f MB as Mantle clips; they may be at most %.0f MB together."),
			Total / (1024.0 * 1024.0), MaxItemClipBytes / (1024.0 * 1024.0)),
		TEXT("Shorten the clips, or use fewer of them.")));
	return false;
}

namespace MantleCreatorClipsPrivate
{
	void MakeCreatorClipCommand(const TArray<FString>& Args)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogMantleCreatorClips, Error, TEXT("MANTLE_CREATOR_CLIP usage: Mantle.Dev.MakeCreatorClip <AnimSequence> <OutFile.man1>"));
			return;
		}
		UE_LOG(LogMantleCreatorClips, Log, TEXT("MANTLE_CREATOR_CLIP started %s"), *Args[0]);
		UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Args[0]);
		if (!Sequence)
		{
			UE_LOG(LogMantleCreatorClips, Error, TEXT("MANTLE_CREATOR_CLIP failed: %s did not load as an animation"), *Args[0]);
			return;
		}
		FMantleCreatorClip Clip;
		FString Error;
		const double Start = FPlatformTime::Seconds();
		if (!FMantleCreatorClips::ConvertToUefn(Sequence, Clip, Error))
		{
			UE_LOG(LogMantleCreatorClips, Error, TEXT("MANTLE_CREATOR_CLIP failed %s: %s"), *Args[0], *Error);
			return;
		}
		TArray<FMantleValidationIssue> Issues;
		const bool bFits = FMantleCreatorClips::CheckClip(Sequence->GetName(), Sequence, &Clip, FMantlePlaceAssetLimits::FromContract(), Issues);
		for (const FMantleValidationIssue& Found : Issues)
		{
			UE_LOG(LogMantleCreatorClips, Warning, TEXT("MANTLE_CREATOR_CLIP check: %s"), *Found.Problem);
		}
		const FString OutFile = FPaths::ConvertRelativePathToFull(Args[1]);
		if (!FFileHelper::SaveArrayToFile(Clip.Bytes, *OutFile))
		{
			UE_LOG(LogMantleCreatorClips, Error, TEXT("MANTLE_CREATOR_CLIP failed: %s could not be written"), *OutFile);
			return;
		}
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("source"), Sequence->GetPathName());
		Json->SetStringField(TEXT("skeletonHash"), Clip.SkeletonHash);
		Json->SetNumberField(TEXT("bones"), Clip.Bones);
		Json->SetNumberField(TEXT("tracks"), Clip.Tracks);
		Json->SetNumberField(TEXT("frames"), Clip.Frames);
		Json->SetNumberField(TEXT("seconds"), Clip.Seconds);
		Json->SetNumberField(TEXT("bytes"), Clip.Bytes.Num());
		Json->SetStringField(TEXT("assetHash"), Clip.Hash);
		Json->SetStringField(TEXT("note"), Clip.Note);
		FString JsonText;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonText);
		FJsonSerializer::Serialize(Json, Writer);
		FFileHelper::SaveStringToFile(JsonText, *(OutFile + TEXT(".json")));
		UE_LOG(LogMantleCreatorClips, Log, TEXT("MANTLE_CREATOR_CLIP done %s -> %s skeleton=%s bones=%d tracks=%d frames=%d bytes=%d fits=%d seconds=%.2f. %s"),
			*Sequence->GetPathName(), *OutFile, *Clip.SkeletonHash, Clip.Bones, Clip.Tracks, Clip.Frames, Clip.Bytes.Num(), bFits ? 1 : 0,
			FPlatformTime::Seconds() - Start, *Clip.Note);
	}

	FAutoConsoleCommand GMantleDevMakeCreatorClipCommand(
		TEXT("Mantle.Dev.MakeCreatorClip"),
		TEXT("Mantle.Dev.MakeCreatorClip <AnimSequence> <OutFile.man1> -- converts one clip as an item's clip is converted at publish (retargeted to the UEFN ")
		TEXT("mannequin, sampled over its bones) and writes the MAN1 bytes and a .json with the skeleton hash beside them."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&MakeCreatorClipCommand));
}
