// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAnimPackPublish.h"

#include "MantleAnimPack.h"
#include "MantleApiClient.h"
#include "MantleAvatarContract.h"
#include "MantleEmoteRetarget.h"
#include "MantleAttribution.h"
#include "MantleCreatorClips.h"
#include "MantleCreatorSignIn.h"
#include "MantlePlaceAssetConverter.h"
#include "MantlePlaceAssets.h"
#include "MantleRuntime.h"
#include "MantleSettings.h"
#include "MantleSha256.h"

#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/PackageName.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleAnimPackPublishPrivate
{
	FMantleValidationIssue PackIssue(const EMantleIssueSeverity Severity, const FString& Problem, const FString& Remedy)
	{
		return FMantleValidationIssue{ Severity, FString(), Problem, Remedy };
	}
}

// =============================================================================================
// The input

FString FMantleAnimPackInput::Problem() const
{
	if (Name.TrimStartAndEnd().IsEmpty())
	{
		return TEXT("Name the animation pack.");
	}
	TArray<FString> Names;
	for (const FClip& Clip : Clips)
	{
		Names.Add(Clip.Name);
	}
	const TArray<FString> PackProblems = FMantleAnimPack::CheckPack(Names);
	if (PackProblems.Num() > 0)
	{
		return FString::Join(PackProblems, TEXT(" "));
	}
	for (const FClip& Clip : Clips)
	{
		if (!Clip.Sequence.IsValid())
		{
			return FString::Printf(TEXT("The animation for the clip '%s' could not be loaded. Pick it again, then publish."), *Clip.Name);
		}
	}
	return FString();
}

// =============================================================================================
// One animation pack, as a publish source

FMantleAnimPackPublishSource::FMantleAnimPackPublishSource(FMantleAnimPackInput InInput)
	: Input(MoveTemp(InInput))
{
}

bool FMantleAnimPackPublishSource::Prepare(FMantleValidationResult& OutValidation, FString& OutMessage)
{
	OutValidation = FMantleValidationResult();
	const FString Problem = Input.Problem();
	if (!Problem.IsEmpty())
	{
		OutMessage = Problem;
		return false;
	}
	// The item is remembered per API and account, as a Custom avatar's is.
	FString WhyNot;
	LinkApi = FMantleApiClient::BaseUrlResolver();
	if (!FMantleCreatorSignIn::ResolveAccountId(LinkAccount, WhyNot))
	{
		OutMessage = WhyNot + TEXT(" Sign in again (Tools > Mantle) and choose Publish again; nothing was uploaded.");
		return false;
	}
	Held.Reset();
	for (const FMantleAnimPackInput::FClip& Clip : Input.Clips)
	{
		if (UAnimSequence* Sequence = Clip.Sequence.Get())
		{
			Held.Add(TStrongObjectPtr<UObject>(Sequence));
		}
		if (USkeletalMesh* Mesh = Clip.OwnMesh.Get())
		{
			Held.Add(TStrongObjectPtr<UObject>(Mesh));
		}
	}
	return true;
}

FString FMantleAnimPackPublishSource::ConversionStepName(int32 Step) const
{
	return FString::Printf(TEXT("%s's clips"), *Input.Name);
}

void FMantleAnimPackPublishSource::Convert(int32 Step, FMantlePlaceAssetSet& Set)
{
	using namespace MantleAnimPackPublishPrivate;
	const FMantlePlaceAssetLimits Limits = FMantlePlaceAssetLimits::FromContract();

	FMantleConvertedAnimPack Pack;
	Pack.Path = PathFor(Input.Name);
	Pack.Key = KeyFor(Input.Name);
	Pack.Name = Input.Name;

	TArray<FMantleConvertedClip> Made;
	TMap<FString, FString> SkeletonByKey;
	bool bRefused = false;
	for (const FMantleAnimPackInput::FClip& Entry : Input.Clips)
	{
		UAnimSequence* Sequence = Entry.Sequence.Get();
		if (!Sequence)
		{
			Set.Issues.Add(PackIssue(EMantleIssueSeverity::Error, FString::Printf(TEXT("The animation for the clip '%s' of '%s' could not be loaded."), *Entry.Name, *Input.Name),
				TEXT("Pick the animation again, then publish again.")));
			bRefused = true;
			continue;
		}
		// Two names on the same animation (and the same mesh choice) are converted and uploaded once, and share one asset id.
		const USkeletalMesh* OwnMeshForKey = Entry.OwnMesh.Get();
		const FString SharedKey = ClipKeyFor(Sequence->GetPathName(), OwnMeshForKey ? OwnMeshForKey->GetPathName() : FString());
		if (const FString* EarlierSkeleton = SkeletonByKey.Find(SharedKey))
		{
			FMantleConvertedAnimPack::FEntry& Shared = Pack.Entries.AddDefaulted_GetRef();
			Shared.Name = Entry.Name;
			Shared.ClipKey = SharedKey;
			Shared.Skeleton = *EarlierSkeleton;
			continue;
		}
		FMantleCreatorClip Clip;
		FString Skeleton;
		FString Error;
		if (!FMantleAnimPack::ConvertClip(Sequence, Entry.OwnMesh.Get(), Clip, Skeleton, Error))
		{
			Set.Issues.Add(PackIssue(EMantleIssueSeverity::Error, FString::Printf(TEXT("The clip '%s' (%s) of '%s' can't be used: %s"), *Entry.Name, *Sequence->GetName(), *Input.Name, *Error),
				TEXT("Pick an animation made on the UEFN Mannequin, a MetaHuman, the UE5 Mannequin or the UE4 Mannequin, or choose the mesh it was made for.")));
			bRefused = true;
			continue;
		}
		TArray<FMantleValidationIssue> Checked;
		if (!FMantleCreatorClips::CheckClip(Sequence->GetName(), Sequence, &Clip, Limits, Checked))
		{
			bRefused = true;
		}
		for (FMantleValidationIssue& Issue : Checked)
		{
			Set.Issues.Add(MoveTemp(Issue));
		}

		FMantleConvertedClip& Upload = Made.AddDefaulted_GetRef();
		Upload.Key = SharedKey;
		SkeletonByKey.Add(SharedKey, Skeleton);
		Upload.Name = FString::Printf(TEXT("%s %s"), *Input.Name, *Entry.Name);
		Upload.Path = Sequence->GetPathName();
		Upload.Frames = Clip.Frames;
		Upload.Tracks = Clip.Tracks;
		Upload.SkeletonHash = Clip.SkeletonHash;
		Upload.Bytes = MoveTemp(Clip.Bytes);
		Upload.Hash = Clip.Hash;
		UE_LOG(LogMantle, Log, TEXT("MANTLE_ANIM_PACK clip %s name=%s frames=%d tracks=%d bytes=%d skeleton=%s. %s"), *Input.Name, *Entry.Name, Upload.Frames, Upload.Tracks,
			Upload.Bytes.Num(), *Skeleton, *Clip.Note);

		FMantleConvertedAnimPack::FEntry& Item = Pack.Entries.AddDefaulted_GetRef();
		Item.Name = Entry.Name;
		Item.ClipKey = Upload.Key;
		Item.Skeleton = Skeleton;
	}
	if (bRefused)
	{
		return;
	}
	for (FMantleConvertedClip& Upload : Made)
	{
		Set.Clips.Add(MoveTemp(Upload));
	}
	Set.AnimPacks.Add(MoveTemp(Pack));
}

bool FMantleAnimPackPublishSource::CollectScripts(TArray<FMantlePlaceScriptUpload>& OutScripts, FString& OutMessage)
{
	OutScripts.Reset();
	return true;
}

EMantlePlaceExportOutcome FMantleAnimPackPublishSource::Export(const FMantlePlaceAssetSet& Set, const TMap<FString, FString>& ScriptSourceIds,
	const TMap<FString, FString>& ScriptAuthorSourceIds, FString& OutPlaceJson, TArray<FMantleValidationIssue>& OutIssues)
{
	// A library-only source writes no place file; the session never asks.
	return EMantlePlaceExportOutcome::Failed;
}

FString FMantleAnimPackPublishSource::FindLibraryItem(const FString& SourcePath)
{
	return UMantleSettings::Get()->FindLibraryItemForVehicle(LinkApi, LinkAccount, SourcePath);
}

void FMantleAnimPackPublishSource::RememberLibraryItem(const FString& SourcePath, const FString& ItemId)
{
	UMantleSettings::GetMutable()->RememberLibraryItemForVehicle(LinkApi, LinkAccount, SourcePath, ItemId);
}

void FMantleAnimPackPublishSource::ForgetLibraryItem(const FString& SourcePath)
{
	UMantleSettings::GetMutable()->ForgetLibraryItemForVehicle(LinkApi, LinkAccount, SourcePath);
}

int32 FMantleAnimPackPublishSource::LibraryGeneration(const FString& SourcePath)
{
	return UMantleSettings::Get()->FindLibraryGenerationForVehicle(LinkApi, LinkAccount, SourcePath);
}

FString FMantleAnimPackPublishSource::AttributionFor(const FString& ObjectPath) const
{
	return FMantleAttribution::ForObjectPath(ObjectPath);
}

// =============================================================================================
// The Publish button's session

FMantleAnimPackPublish& FMantleAnimPackPublish::Get()
{
	static FMantleAnimPackPublish Instance;
	return Instance;
}

bool FMantleAnimPackPublish::Start(FMantleAnimPackInput Input, const FMantleVehicleLibraryChoice& Choice, FString& OutError)
{
	if (IsBusy())
	{
		OutError = FString::Printf(TEXT("'%s' is still publishing. Wait for it to finish, then try again."), *Name);
		return false;
	}
	if (!Choice.IsReady())
	{
		OutError = TEXT("A public animation pack needs the rights declaration: tick it, or choose Private.");
		return false;
	}
	OutError = Input.Problem();
	if (!OutError.IsEmpty())
	{
		return false;
	}
	Name = Input.Name;
	Source = MakeShared<FMantleAnimPackPublishSource>(MoveTemp(Input));
	// A go-live: the uploads wait for Mantle's approval, which a library item needs.
	Session = MakeShared<FMantlePlacePublishSession>(Source.ToSharedRef(), MakeShared<FMantleApiUploadTransport>(), /*bGoLive*/ true, FString());
	Session->VehicleChoice = Choice;
	UE_LOG(LogMantle, Log, TEXT("MANTLE_ANIM_PACK_PUBLISH started pack=%s visibility=%s"), *Name, Choice.bPublic ? TEXT("public") : TEXT("private"));
	Session->Start();
	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FMantleAnimPackPublish::Tick));
	}
	return true;
}

bool FMantleAnimPackPublish::Tick(float DeltaSeconds)
{
	if (Session.IsValid() && !Session->IsFinished())
	{
		Session->Tick();
	}
	if (!Session.IsValid() || !Session->IsFinished())
	{
		return true;
	}
	if (Session->Succeeded())
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_ANIM_PACK_PUBLISH_DONE pack=%s %s"), *Name, *Session->GetResult().Message);
	}
	else
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_ANIM_PACK_PUBLISH_FAILED pack=%s %s"), *Name, *Session->GetResult().Message);
		for (const FMantleValidationIssue& Issue : Session->GetResult().Validation.Issues)
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_ANIM_PACK_PUBLISH_ISSUE %s %s"), *Issue.Problem, *Issue.Remedy);
		}
		for (const FMantleValidationIssue& Issue : Session->GetAttention())
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_ANIM_PACK_PUBLISH_ISSUE %s %s"), *Issue.Problem, *Issue.Remedy);
		}
	}
	TickerHandle.Reset();
	if (bExitWhenDone)
	{
		FPlatformMisc::RequestExit(false);
	}
	return false;
}

// =============================================================================================
// The animation pack publish without the panel, for a harness

namespace MantleAnimPackPublishPrivate
{
	// Mantle.Dev.PublishAnimPack <folder|animation path>... name=<PackName> [public|private] [exit]
	FAutoConsoleCommand GMantleDevPublishAnimPackCommand(
		TEXT("Mantle.Dev.PublishAnimPack"),
		TEXT("Mantle.Dev.PublishAnimPack <folder|animation path>... name=<PackName> [mesh=<skeletal mesh>] [public|private] [exit] -- publishes an animation pack: a folder gives every ")
		TEXT("animation under it (named by its asset name, lowercase), an animation path gives that one. A clip made on the UEFN, MetaHuman, UE5 or UE4 Mannequin is converted to UEFN; ")
		TEXT("any other clip is sampled over mesh= (all such clips) or, without it, over its animation's preview mesh. Private unless public is given. ")
		TEXT("Logs MANTLE_ANIM_PACK_PUBLISH_DONE or MANTLE_ANIM_PACK_PUBLISH_FAILED."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& AllArgs)
		{
			auto Fail = [](const FString& Why) { UE_LOG(LogMantle, Error, TEXT("MANTLE_ANIM_PACK_PUBLISH_FAILED %s"), *Why); };
			TArray<FString> Paths;
			FString PackName;
			FString MeshPath;
			bool bPublic = false;
			bool bExit = false;
			for (const FString& Arg : AllArgs)
			{
				if (Arg.StartsWith(TEXT("name=")))
				{
					PackName = Arg.Mid(5);
				}
				else if (Arg.StartsWith(TEXT("mesh=")))
				{
					MeshPath = Arg.Mid(5);
				}
				else if (Arg == TEXT("public"))
				{
					bPublic = true;
				}
				else if (Arg == TEXT("private"))
				{
					bPublic = false;
				}
				else if (Arg == TEXT("exit"))
				{
					bExit = true;
				}
				else
				{
					Paths.Add(Arg);
				}
			}
			if (Paths.IsEmpty() || PackName.IsEmpty())
			{
				Fail(TEXT("usage: Mantle.Dev.PublishAnimPack <folder|animation path>... name=<PackName> [mesh=<skeletal mesh>] [public|private] [exit]"));
				return;
			}
			IAssetRegistry* Registry = IAssetRegistry::Get();
			if (!Registry)
			{
				Fail(TEXT("the asset registry is not available"));
				return;
			}
			Registry->WaitForCompletion();
			USkeletalMesh* ForcedMesh = nullptr;
			if (!MeshPath.IsEmpty())
			{
				FString Full = MeshPath;
				if (!FPackageName::GetShortName(Full).Contains(TEXT(".")))
				{
					Full += TEXT(".") + FPackageName::GetShortName(Full);
				}
				ForcedMesh = LoadObject<USkeletalMesh>(nullptr, *Full);
				if (!ForcedMesh)
				{
					Fail(FString::Printf(TEXT("%s did not load as a skeletal mesh"), *MeshPath));
					return;
				}
			}

			// Each path: a package folder (every animation sequence under it) or one animation.
			TArray<UAnimSequence*> Found;
			for (const FString& Path : Paths)
			{
				FString Folder = Path;
				Folder.RemoveFromEnd(TEXT("/"));
				TArray<FAssetData> Assets;
				if (!Folder.Contains(TEXT(".")) && Registry->GetAssetsByPath(FName(*Folder), Assets, /*bRecursive*/ true) && Assets.Num() > 0)
				{
					Assets.RemoveAll([](const FAssetData& Asset) { return Asset.AssetClassPath != UAnimSequence::StaticClass()->GetClassPathName(); });
					Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.AssetName.LexicalLess(B.AssetName); });
					for (const FAssetData& Asset : Assets)
					{
						if (UAnimSequence* Sequence = Cast<UAnimSequence>(Asset.GetAsset()))
						{
							Found.AddUnique(Sequence);
						}
					}
					continue;
				}
				FString Full = Path;
				if (!FPackageName::GetShortName(Full).Contains(TEXT(".")))
				{
					Full += TEXT(".") + FPackageName::GetShortName(Full);
				}
				UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Full);
				if (!Sequence)
				{
					Fail(FString::Printf(TEXT("%s is neither a folder with animations nor an animation"), *Path));
					return;
				}
				Found.AddUnique(Sequence);
			}

			FMantleAnimPackInput Input;
			Input.Name = PackName;
			const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
			for (UAnimSequence* Sequence : Found)
			{
				FMantleAnimPackInput::FClip& Clip = Input.Clips.AddDefaulted_GetRef();
				Clip.Name = FMantleAnimPack::NameFrom(Sequence->GetName());
				Clip.Sequence = Sequence;
				// The clip's own rig is read as UEFN when the converter accepts it; any other rig needs a mesh to sample over.
				const bool bUefn = Contract && !FMantleEmoteRetarget::IdentifySkeleton(Sequence->GetSkeleton(), *Contract).IsEmpty();
				if (!bUefn)
				{
					Clip.OwnMesh = ForcedMesh ? ForcedMesh : Sequence->GetPreviewMesh(/*bFindIfNotSet*/ false);
				}
				UE_LOG(LogMantle, Log, TEXT("MANTLE_ANIM_PACK clip %s <- %s (%s)"), *Clip.Name, *Sequence->GetPathName(),
					bUefn ? TEXT("UEFN") : Clip.OwnMesh.IsValid() ? *Clip.OwnMesh->GetName() : TEXT("no mesh"));
			}
			FString Error;
			FMantleVehicleLibraryChoice Choice;
			Choice.bPublic = bPublic;
			Choice.bRightsDeclared = bPublic;
			if (!FMantleAnimPackPublish::Get().Start(MoveTemp(Input), Choice, Error))
			{
				Fail(Error);
				return;
			}
			if (bExit)
			{
				FMantleAnimPackPublish::Get().ExitWhenDone();
			}
		}));
}
