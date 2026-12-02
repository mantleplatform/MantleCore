// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCustomAvatarPublish.h"

#include "MantleApiClient.h"
#include "MantleAttribution.h"
#include "MantleAvatarContract.h"
#include "MantleAvatarConverter.h"
#include "MantleAvatarHeightFixer.h"
#include "MantleCosmeticThumbnail.h"
#include "MantleCreatorSignIn.h"
#include "MantleModelThumbnail.h"
#include "MantlePlaceAssets.h"
#include "MantleProvenance.h"
#include "MantleRuntime.h"
#include "MantleSettings.h"
#include "MantleSha256.h"
#include "MantleTestLocally.h"
#include "MantleThumbnailStore.h"

#include "Animation/AnimSequence.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Engine/SkeletalMesh.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Materials/Material.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleCustomAvatarPublishPrivate
{
	FMantleValidationIssue Issue(const EMantleIssueSeverity Severity, const FString& Problem, const FString& Remedy)
	{
		return FMantleValidationIssue{ Severity, FString(), Problem, Remedy };
	}

	/** The picture's texture key from its hash. */
	FString PictureKey(const FString& Hash)
	{
		return FString::Printf(TEXT("customavatarpicture:%s"), *Hash);
	}
}

// =============================================================================================
// The input

FString FMantleCustomAvatarInput::RendererProblem(const bool bCanRender)
{
	return bCanRender ? FString() : FString(TEXT("Materials can't be read without a renderer; publish from a normal editor."));
}

FString FMantleCustomAvatarInput::RendererProblem()
{
	return RendererProblem(FApp::CanEverRender() && !GUsingNullRHI);
}

FString FMantleCustomAvatarInput::MaterialProblemFor(const FString& MaterialName, const int32 SectionNumber, const bool bFailed)
{
	return bFailed ? FString::Printf(TEXT("Material %s on section %d didn't compile; fix it in the editor and publish again."), *MaterialName, SectionNumber) : FString();
}

FString FMantleCustomAvatarInput::MaterialProblem() const
{
	const USkeletalMesh* Mesh = Body.Get();
	if (!Mesh)
	{
		return FString();
	}
	const TArray<FSkeletalMaterial>& Materials = Mesh->GetMaterials();
	for (int32 Index = 0; Index < Materials.Num(); ++Index)
	{
		const UMaterialInterface* Material = Materials[Index].MaterialInterface;
		if (!Material)
		{
			return FString::Printf(TEXT("Section %d has no material; give it one and publish again."), Index + 1);
		}
		const FMaterialResource* Resource = Material->GetMaterialResource(ERHIFeatureLevel::SM5);
		if (Resource && (Resource->IsDefaultMaterial() || Resource->GetCompileErrors().Num() > 0))
		{
			return MaterialProblemFor(Material->GetName(), Index + 1, true);
		}
	}
	return FString();
}

FString FMantleCustomAvatarInput::Problem() const
{
	const USkeletalMesh* Mesh = Body.Get();
	if (Name.TrimStartAndEnd().IsEmpty())
	{
		return TEXT("Name the avatar.");
	}
	if (!Mesh)
	{
		return TEXT("The converted body could not be loaded. Convert the model on the Custom route again.");
	}
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	if (!Contract)
	{
		return TEXT("Mantle's limits could not be read.");
	}
	TMap<FName, int32> PerSlot;
	for (const TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>& Slot : SlotClips)
	{
		int32 Valid = 0;
		for (const TWeakObjectPtr<UAnimSequence>& Clip : Slot.Value)
		{
			Valid += Clip.IsValid() ? 1 : 0;
		}
		PerSlot.Add(Slot.Key, Valid);
	}
	TArray<FString> ExtraNames;
	for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& Extra : Extras)
	{
		ExtraNames.Add(Extra.Key);
	}
	const TArray<FString> SetProblems = FMantleCustomAvatar::CheckSet(PerSlot, ExtraNames, FMantleCustomAvatar::FLimits::FromContract(*Contract));
	if (SetProblems.Num() > 0)
	{
		return FString::Join(SetProblems, TEXT(" "));
	}
	const FReferenceSkeleton& Reference = Mesh->GetRefSkeleton();
	for (const TPair<const TCHAR*, FName>& Bone : { TPair<const TCHAR*, FName>(TEXT("eye"), EyeBone), TPair<const TCHAR*, FName>(TEXT("head"), HeadBone),
		TPair<const TCHAR*, FName>(TEXT("jaw"), JawBone), TPair<const TCHAR*, FName>(TEXT("upper body"), UpperBodyBone) })
	{
		if (!Bone.Value.IsNone() && Reference.FindRawBoneIndex(Bone.Value) == INDEX_NONE)
		{
			return FString::Printf(TEXT("The %s bone \"%s\" is not a bone of %s."), Bone.Key, *Bone.Value.ToString(), *Mesh->GetName());
		}
	}
	// Every clip must have been made for this skeleton: the version check refuses a clip whose bone table is another's.
	for (const TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>& Slot : SlotClips)
	{
		for (const TWeakObjectPtr<UAnimSequence>& Clip : Slot.Value)
		{
			if (const UAnimSequence* Sequence = Clip.Get(); Sequence && !FMantleCustomAvatar::SkeletonMatches(*Sequence, *Mesh))
			{
				return FString::Printf(TEXT("%s (%s) was not made for this skeleton. Pick an animation made for %s, or retarget it in Unreal first."), *Sequence->GetName(),
					*Slot.Key.ToString(), *Mesh->GetName());
			}
		}
	}
	for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& Extra : Extras)
	{
		if (const UAnimSequence* Sequence = Extra.Value.Get(); Sequence && !FMantleCustomAvatar::SkeletonMatches(*Sequence, *Mesh))
		{
			return FString::Printf(TEXT("%s (extra \"%s\") was not made for this skeleton. Pick an animation made for %s, or retarget it in Unreal first."), *Sequence->GetName(),
				*Extra.Key, *Mesh->GetName());
		}
	}
	for (const TPair<FName, double>& Speed : SpeedOverrides)
	{
		const FMantleCustomSlot* Slot = FMantleCustomAvatar::FindSlot(Speed.Key);
		if (!Slot || !Slot->bLocomotion || !(Speed.Value > 0.0) || !FMath::IsFinite(Speed.Value))
		{
			return FString::Printf(TEXT("A speed can only be a positive number of centimeters per second for a movement slot, not \"%s\"."), *Speed.Key.ToString());
		}
	}
	return FString();
}

// =============================================================================================
// One Custom avatar, as a publish source

FMantleCustomAvatarPublishSource::FMantleCustomAvatarPublishSource(FMantleCustomAvatarInput InInput, TSharedPtr<FMantlePlaceAssetConverter> InConverter, const bool bInPreview)
	: Input(MoveTemp(InInput))
	, Converter(MoveTemp(InConverter))
	, bPreview(bInPreview)
{
}

bool FMantleCustomAvatarPublishSource::Prepare(FMantleValidationResult& OutValidation, FString& OutMessage)
{
	OutValidation = FMantleValidationResult();
	const FString Problem = Input.Problem();
	if (!Problem.IsEmpty())
	{
		OutMessage = Problem;
		return false;
	}
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	const TArray<FString> BodyProblems = FMantleCustomAvatar::CheckBody(*Input.Body.Get(), *Contract);
	if (BodyProblems.Num() > 0)
	{
		OutMessage = FString::Join(BodyProblems, TEXT(" "));
		return false;
	}
	// The item is remembered per API and account, as a place's vehicles and weapons are (a preview remembers nothing).
	FString WhyNot;
	if (!bPreview)
	{
		LinkApi = FMantleApiClient::BaseUrlResolver();
		if (!FMantleCreatorSignIn::ResolveAccountId(LinkAccount, WhyNot))
		{
			OutMessage = WhyNot + TEXT(" Sign in again (Tools > Mantle) and choose Publish again; nothing was uploaded.");
			return false;
		}
	}
	Held.Reset();
	for (const TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>& Slot : Input.SlotClips)
	{
		for (const TWeakObjectPtr<UAnimSequence>& Clip : Slot.Value)
		{
			if (UAnimSequence* Sequence = Clip.Get())
			{
				Held.Add(TStrongObjectPtr<UObject>(Sequence));
			}
		}
	}
	for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& Extra : Input.Extras)
	{
		if (UAnimSequence* Sequence = Extra.Value.Get())
		{
			Held.Add(TStrongObjectPtr<UObject>(Sequence));
		}
	}
	Dependencies = FMantlePlaceDependencies();
	Dependencies.AddSkeletalMesh(Input.Body.Get(), Input.Name);
	// The gathered body and materials are held only weakly; keep them until the conversion is done.
	Pins.Pin(Dependencies);
	if (!Converter.IsValid())
	{
		Converter = MakeShared<FMantlePlaceAssetConverter>();
	}
	// Only a place carries Nanite files; this upload would bake them for nothing.
	Converter->bBakeNanite = false;
	return true;
}

int32 FMantleCustomAvatarPublishSource::NumConversionSteps() const
{
	// The body and its materials, then one step for the clips and the avatar.
	return FMantlePlaceAssetConverter::NumDependencySteps(Dependencies) + 1;
}

FString FMantleCustomAvatarPublishSource::ConversionStepName(int32 Step) const
{
	const int32 Gathered = FMantlePlaceAssetConverter::NumDependencySteps(Dependencies);
	return Step < Gathered ? FMantlePlaceAssetConverter::DependencyStepName(Dependencies, Step) : FString::Printf(TEXT("%s's clips"), *Input.Name);
}

void FMantleCustomAvatarPublishSource::Convert(int32 Step, FMantlePlaceAssetSet& Set)
{
	if (!Converter.IsValid())
	{
		return;
	}
	if (Step < FMantlePlaceAssetConverter::NumDependencySteps(Dependencies))
	{
		Converter->ConvertDependencyStep(Dependencies, Step, Set);
		return;
	}
	ConvertClipsAndAvatar(Set);
}

void FMantleCustomAvatarPublishSource::ConvertClipsAndAvatar(FMantlePlaceAssetSet& Set)
{
	using namespace MantleCustomAvatarPublishPrivate;
	USkeletalMesh* Body = Input.Body.Get();
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	if (!Body || !Contract)
	{
		Set.Issues.Add(Issue(EMantleIssueSeverity::Error, FString::Printf(TEXT("The Custom avatar '%s' could not be loaded."), *Input.Name),
			TEXT("Convert the model on the Custom route again, then publish again.")));
		return;
	}
	const FString SkeletalKey = FMantlePlaceAssets::SkeletalMeshKey(Body);
	if (!Set.FindSkeletalMesh(SkeletalKey))
	{
		// The body's own conversion already said why (its limits); the avatar cannot go on without it.
		return;
	}

	// The clips, in the order the slots are listed (idle first: the standing height jumps return to comes from it).
	struct FEntry
	{
		FName Slot;
		FString ExtraName;
		int32 Index = 0;
		UAnimSequence* Sequence = nullptr;
	};
	TArray<FEntry> Entries;
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		const TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>* Chosen = Input.SlotClips.FindByPredicate(
			[&Slot](const TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>& Candidate) { return Candidate.Key == Slot.Name; });
		for (int32 Index = 0; Chosen && Index < Chosen->Value.Num(); ++Index)
		{
			if (UAnimSequence* Sequence = Chosen->Value[Index].Get())
			{
				FEntry& Entry = Entries.AddDefaulted_GetRef();
				Entry.Slot = Slot.Name;
				Entry.Index = Index;
				Entry.Sequence = Sequence;
			}
		}
	}
	for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& Extra : Input.Extras)
	{
		if (UAnimSequence* Sequence = Extra.Value.Get())
		{
			FEntry& Entry = Entries.AddDefaulted_GetRef();
			Entry.ExtraName = Extra.Key;
			Entry.Sequence = Sequence;
		}
	}

	FMantleCustomAvatar::FLimits Limits = FMantleCustomAvatar::FLimits::FromContract(*Contract);
	FName HeightBoneName;
	FVector Up = FVector::UpVector;
	FMantleCustomAvatar::HeightBoneOf(*Body, HeightBoneName, Up);

	// Every clip; when the set is over its total, again at lower frame rates (30, then 20, then 15) before it is refused.
	const double SourceCap = Limits.MaxClipFrameRate;
	TArray<FMantleCustomAvatar::FClipResult> Results;
	int64 Total = 0;
	bool bFitted = false;
	for (const double Cap : { SourceCap, 30.0, 20.0, 15.0 })
	{
		if (Cap > SourceCap + 0.01)
		{
			continue;
		}
		Limits.MaxClipFrameRate = Cap;
		Results.Reset();
		Total = 0;
		TOptional<double> Standing;
		for (const FEntry& Entry : Entries)
		{
			FMantleCustomAvatar::FClipRequest Request;
			Request.Sequence = Entry.Sequence;
			Request.Mesh = Body;
			Request.Slot = Entry.Slot;
			Request.Scale = Input.Scale;
			Request.FeetZ = Input.FeetZ;
			Request.StandingUpCm = Standing;
			Request.bAutoImpact = Entry.Slot == TEXT("attack");
			if (const double* Impact = Input.ImpactSeconds.Find(Entry.Sequence->GetPathName()))
			{
				Request.ExtraMarkers.Add(TPair<FString, float>(TEXT("impact"), static_cast<float>(*Impact)));
			}
			FMantleCustomAvatar::FClipResult Result;
			FString Error;
			if (!FMantleCustomAvatar::ConvertClip(Request, Limits, Result, Error))
			{
				Set.Issues.Add(Issue(EMantleIssueSeverity::Error, FString::Printf(TEXT("The clip %s for '%s' could not be made: %s"), *Entry.Sequence->GetName(), *Input.Name, *Error),
					TEXT("Fix or replace that clip in the Custom section, then publish again.")));
				return;
			}
			if (!Result.ImpactSource.IsEmpty())
			{
				for (const FMantleAnimClipEventData& Event : Result.Clip.Events)
				{
					if (Event.Name == TEXT("impact"))
					{
						UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR impact %s %s: %.3f s (%s)"), *Entry.Slot.ToString(), *Entry.Sequence->GetName(), Event.TimeSeconds, *Result.ImpactSource);
					}
				}
			}
			if (Entry.Slot == TEXT("idle") && Entry.Index == 0)
			{
				Standing = FMantleCustomAvatar::MeanUpCm(Result.Clip, HeightBoneName, Up);
			}
			Total += Result.Bytes.Num();
			Results.Add(MoveTemp(Result));
		}
		if (Total <= Limits.MaxTotalBytes)
		{
			bFitted = true;
			break;
		}
	}
	if (!bFitted)
	{
		Set.Issues.Add(Issue(EMantleIssueSeverity::Error,
			FString::Printf(TEXT("The clips of '%s' come to %.1f MB even at 15 frames per second; one avatar's clips may come to %.0f MB."), *Input.Name,
				Total / 1048576.0, Limits.MaxTotalBytes / 1048576.0),
			TEXT("Take clips out of the slots or shorten them, then publish again.")));
		return;
	}

	FMantleConvertedCustomAvatar Avatar;
	Avatar.Path = FMantleCustomAvatarPublishSource::PathFor(Input.Name);
	Avatar.Key = KeyFor(Input.Name);
	Avatar.Name = Input.Name;
	Avatar.ImportFilename = FMantleProvenance::ImportFilenameOf(Body);
	Avatar.MeshKey = SkeletalKey;
	const TArray<FSkeletalMaterial>& BodyMaterials = Body->GetMaterials();
	for (const int32 Slot : FMantlePlaceAssets::SkeletalUploadSlots(Body))
	{
		UMaterialInterface* Material = BodyMaterials.IsValidIndex(Slot) ? BodyMaterials[Slot].MaterialInterface.Get() : nullptr;
		Avatar.MaterialKeys.Add(FMantlePlaceAssets::MaterialKey(Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface)));
	}
	Avatar.EyeBone = Input.EyeBone;
	Avatar.HeadBone = Input.HeadBone;
	Avatar.JawBone = Input.JawBone;
	Avatar.UpperBodyBone = Input.UpperBodyBone;

	ClipNotes.Reset();
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const FEntry& Entry = Entries[Index];
		FMantleCustomAvatar::FClipResult& Result = Results[Index];
		FMantleConvertedClip Clip;
		const FString SlotName = Entry.ExtraName.IsEmpty() ? Entry.Slot.ToString() : FString::Printf(TEXT("extra %s"), *Entry.ExtraName);
		Clip.Key = FString::Printf(TEXT("customclip:%s:%s:%d"), *Avatar.Path, *SlotName, Entry.Index);
		Clip.Name = FString::Printf(TEXT("%s %s"), *Input.Name, *SlotName) + (Entry.Index > 0 ? FString::Printf(TEXT(" %d"), Entry.Index + 1) : FString());
		Clip.Path = Avatar.Path;
		Clip.Frames = Result.Clip.FrameCount;
		Clip.Tracks = Result.Clip.Tracks.Num();
		Clip.SkeletonHash = Result.Clip.SkeletonHash;
		Clip.Bytes = MoveTemp(Result.Bytes);
		Clip.Hash = FMantleSha256::AssetHash(Clip.Bytes);
		UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR clip %s slot=%s frames=%d tracks=%d bytes=%d rate=%g speed=%s removedRise=%.1f"), *Entry.Sequence->GetName(), *SlotName,
			Clip.Frames, Clip.Tracks, Clip.Bytes.Num(), Result.FrameRate, Result.SpeedCmS.IsSet() ? *FString::Printf(TEXT("%.1f"), Result.SpeedCmS.GetValue()) : TEXT("none"),
			Result.RemovedRiseCm);
		if (Entry.ExtraName.IsEmpty())
		{
			TPair<FName, TArray<FString>>* Slot = Avatar.SlotClipKeys.FindByPredicate([&Entry](const TPair<FName, TArray<FString>>& Candidate) { return Candidate.Key == Entry.Slot; });
			if (!Slot)
			{
				Slot = &Avatar.SlotClipKeys.Emplace_GetRef(Entry.Slot, TArray<FString>());
			}
			Slot->Value.Add(Clip.Key);
			// The first clip's measured speed stands for the slot; a typed speed replaces it.
			if (Entry.Index == 0 && Result.SpeedCmS.IsSet())
			{
				Avatar.Speeds.Add(Entry.Slot, Result.SpeedCmS.GetValue());
			}
		}
		else
		{
			Avatar.ExtraClipKeys.Emplace(Entry.ExtraName, Clip.Key);
		}
		for (const FString& Note : Result.Notes)
		{
			ClipNotes.Add(Note);
			Set.Issues.Add(Issue(EMantleIssueSeverity::Warning, Note, TEXT("Nothing to do; this is what the converter changed so the clip fits.")));
		}
		Set.Clips.Add(MoveTemp(Clip));
	}
	for (const TPair<FName, double>& Speed : Input.SpeedOverrides)
	{
		Avatar.Speeds.Add(Speed.Key, Speed.Value);
	}

	// Its library picture: the creator's choice in the Thumbnail section, or the body in the catalog's thumbnail scene.
	{
		FMantleThumbnailChoice Choice;
		FMantleThumbnailStore::Load(Input.Name, TEXT("customavatar"), Choice, FMantleThumbnailStore::DefaultConfigFile());
		USkeletalMesh* Model = Body;
		const FMantleThumbnailResult Picture = FMantleThumbnailResolver::Resolve(Choice, FMantleThumbnailTarget::Square(),
			FMantleModelThumbnail::RenderFor([Model]() -> UObject* { return Model; }));
		if (Picture.Succeeded())
		{
			FMantleConvertedTexture Texture;
			Texture.Format = TEXT("png");
			Texture.Width = FMantleThumbnailTarget::Square().Width;
			Texture.Height = FMantleThumbnailTarget::Square().Height;
			Texture.Bytes = FMantleThumbnailResolver::ToPng(Picture, FMantleThumbnailTarget::Square());
			Texture.Hash = FMantleSha256::AssetHash(Texture.Bytes);
			Texture.Key = PictureKey(Texture.Hash);
			Texture.Name = FString::Printf(TEXT("%s library picture"), *Input.Name);
			Avatar.ThumbnailKey = Set.AddTexture(MoveTemp(Texture));
		}
		else if (Choice.Mode == EMantleThumbnailMode::Custom)
		{
			Set.Issues.Add(Issue(EMantleIssueSeverity::Error, FString::Printf(TEXT("The thumbnail's custom image for '%s' could not be used: %s"), *Input.Name, *Picture.Error),
				TEXT("Choose another picture in the Thumbnail section, then publish again.")));
			return;
		}
		else if (FMantleCosmeticThumbnail::CanCapture())
		{
			Set.Issues.Add(Issue(EMantleIssueSeverity::Warning, FString::Printf(TEXT("The thumbnail for '%s' could not be taken (%s), so its library card has no picture."), *Input.Name, *Picture.Error),
				TEXT("Publish again; if it keeps happening, choose a Custom image in the Thumbnail section.")));
		}
	}
	Set.CustomAvatars.Add(MoveTemp(Avatar));
}

bool FMantleCustomAvatarPublishSource::CollectScripts(TArray<FMantlePlaceScriptUpload>& OutScripts, FString& OutMessage)
{
	OutScripts.Reset();
	return true;
}

EMantlePlaceExportOutcome FMantleCustomAvatarPublishSource::Export(const FMantlePlaceAssetSet& Set, const TMap<FString, FString>& ScriptSourceIds,
	const TMap<FString, FString>& ScriptAuthorSourceIds, FString& OutPlaceJson, TArray<FMantleValidationIssue>& OutIssues)
{
	// A library-only source writes no place file; the session never asks.
	return EMantlePlaceExportOutcome::Failed;
}

FString FMantleCustomAvatarPublishSource::FindLibraryItem(const FString& SourcePath)
{
	return UMantleSettings::Get()->FindLibraryItemForVehicle(LinkApi, LinkAccount, SourcePath);
}

void FMantleCustomAvatarPublishSource::RememberLibraryItem(const FString& SourcePath, const FString& ItemId)
{
	UMantleSettings::GetMutable()->RememberLibraryItemForVehicle(LinkApi, LinkAccount, SourcePath, ItemId);
}

void FMantleCustomAvatarPublishSource::ForgetLibraryItem(const FString& SourcePath)
{
	UMantleSettings::GetMutable()->ForgetLibraryItemForVehicle(LinkApi, LinkAccount, SourcePath);
}

int32 FMantleCustomAvatarPublishSource::LibraryGeneration(const FString& SourcePath)
{
	return UMantleSettings::Get()->FindLibraryGenerationForVehicle(LinkApi, LinkAccount, SourcePath);
}

FString FMantleCustomAvatarPublishSource::AttributionFor(const FString& ObjectPath) const
{
	return FMantleAttribution::ForObjectPath(ObjectPath);
}

// =============================================================================================
// The section's Publish

FMantleCustomAvatarPublish& FMantleCustomAvatarPublish::Get()
{
	static FMantleCustomAvatarPublish Instance;
	return Instance;
}

bool FMantleCustomAvatarPublish::Start(FMantleCustomAvatarInput Input, const FMantleVehicleLibraryChoice& Choice, FString& OutError)
{
	if (IsBusy())
	{
		OutError = FString::Printf(TEXT("'%s' is still publishing. Wait for it to finish, then try again."), *Name);
		return false;
	}
	OutError = FMantleCustomAvatarInput::RendererProblem();
	if (OutError.IsEmpty())
	{
		OutError = Input.MaterialProblem();
	}
	if (!OutError.IsEmpty())
	{
		return false;
	}
	if (!Choice.IsReady())
	{
		OutError = TEXT("A public avatar needs the rights declaration: tick it, or choose Private.");
		return false;
	}
	OutError = Input.Problem();
	if (!OutError.IsEmpty())
	{
		return false;
	}
	Name = Input.Name;
	Source = MakeShared<FMantleCustomAvatarPublishSource>(MoveTemp(Input));
	// A go-live: the uploads wait for Mantle's approval, which a library item needs.
	Session = MakeShared<FMantlePlacePublishSession>(Source.ToSharedRef(), MakeShared<FMantleApiUploadTransport>(), /*bGoLive*/ true, FString());
	Session->VehicleChoice = Choice;
	UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR_PUBLISH started avatar=%s visibility=%s"), *Name, Choice.bPublic ? TEXT("public") : TEXT("private"));
	Session->Start();
	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FMantleCustomAvatarPublish::Tick));
	}
	return true;
}

bool FMantleCustomAvatarPublish::Tick(float DeltaSeconds)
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
		UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR_PUBLISH_DONE avatar=%s %s"), *Name, *Session->GetResult().Message);
	}
	else
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_CUSTOM_AVATAR_PUBLISH_FAILED avatar=%s %s"), *Name, *Session->GetResult().Message);
		for (const FMantleValidationIssue& Issue : Session->GetResult().Validation.Issues)
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_CUSTOM_AVATAR_PUBLISH_ISSUE %s %s"), *Issue.Problem, *Issue.Remedy);
		}
		for (const FMantleValidationIssue& Issue : Session->GetAttention())
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_CUSTOM_AVATAR_PUBLISH_ISSUE %s %s"), *Issue.Problem, *Issue.Remedy);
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
// The panel's Custom route without the panel, for a harness

namespace MantleCustomAvatarPublishPrivate
{
	// Convert on the Custom route, fill the slots by name, make every clip, and say what came out. With "publish public|private", the section's Publish.
	FAutoConsoleCommand GMantleCustomAvatarRunCommand(
		TEXT("Mantle.CustomAvatar.Run"),
		TEXT("Mantle.CustomAvatar.Run <SourceSkeletalMesh> [<SizeCm|0> [publish public|private]] [out=<package folder>] [exit] -- converts the model on the Custom route (its own size when 0), fills the movement ")
		TEXT("slots by name (the section's Find clips), makes every clip as the publish does and logs each one (MANTLE_CUSTOM_AVATAR clip ...), then with publish adds it to the library. ")
		TEXT("Logs MANTLE_CUSTOM_AVATAR_RUN_DONE ok=1 or MANTLE_CUSTOM_AVATAR_RUN_FAILED <why>."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& AllArgs)
		{
			auto Fail = [](const FString& Why) { UE_LOG(LogMantle, Error, TEXT("MANTLE_CUSTOM_AVATAR_RUN_FAILED %s"), *Why); };
			// out=<package folder> sends what the conversion writes there instead of next to the source.
			TArray<FString> Args;
			FString OutFolder;
			FString NameOverride;
			FString ImpactsFile;
			bool bExit = false;
			for (const FString& Arg : AllArgs)
			{
				if (Arg.StartsWith(TEXT("out=")))
				{
					OutFolder = Arg.Mid(4);
				}
				else if (Arg.StartsWith(TEXT("impacts=")))
				{
					// A json file {"<animation path>": seconds}: impact times for a harness (what the section's boxes type).
					ImpactsFile = Arg.Mid(8);
				}
				else if (Arg.StartsWith(TEXT("name=")))
				{
					// The avatar's name for a harness (Test locally wants letters, digits and underscores only).
					NameOverride = Arg.Mid(5);
				}
				else if (Arg == TEXT("exit"))
				{
					bExit = true;
				}
				else
				{
					Args.Add(Arg);
				}
			}
			if (Args.IsEmpty())
			{
				Fail(TEXT("usage: Mantle.CustomAvatar.Run <SourceSkeletalMesh> [<SizeCm|0> [publish public|private]]"));
				return;
			}
			if (IAssetRegistry* Registry = IAssetRegistry::Get())
			{
				Registry->WaitForCompletion();
			}
			FString Path = Args[0];
			if (!FPackageName::GetShortName(Path).Contains(TEXT(".")))
			{
				Path += TEXT(".") + FPackageName::GetShortName(Path);
			}
			USkeletalMesh* Source = LoadObject<USkeletalMesh>(nullptr, *Path);
			FString ContractError;
			const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&ContractError);
			if (!Source || !Contract)
			{
				Fail(!Source ? FString::Printf(TEXT("%s did not load"), *Path) : ContractError);
				return;
			}
			FMantleConvertOptions Options;
			Options.Slot = TEXT("avatar");
			Options.Route = EMantleAvatarRoute::Custom;
			Options.CustomSizeCm = Args.IsValidIndex(1) ? FCString::Atod(*Args[1]) : 0.0;
			Options.OutputFolder = OutFolder;
			FMantleConvertContext Context;
			FString Error;
			if (!FMantleAvatarConverter::MakeContext(Source, Options, *Contract, Context, Error))
			{
				Fail(Error);
				return;
			}
			const TArray<FMantleConvertFix> Fixes = FMantleAvatarConverter::Analyze(Context);
			for (const FString& Key : FMantleAvatarConverter::FixKeys(Fixes))
			{
				UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR fix %s"), *Key);
			}
			const FMantleConvertResult Result = FMantleAvatarConverter::Convert(Context, Fixes, Options, *Contract);
			UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR converted applied=%d failed=%d scale=%.5f"), Result.Applied.Num(), Result.Failed.Num(), Context.CustomScale);
			for (const FMantleConvertOutcome& Outcome : Result.Failed)
			{
				UE_LOG(LogMantle, Warning, TEXT("MANTLE_CUSTOM_AVATAR failed %s: %s"), *Outcome.Key, *Outcome.Reason);
			}
			for (const FMantleConvertPartCheck& Check : Result.Checks)
			{
				for (const FMantleCosmeticIssue& Issue : Check.Issues)
				{
					UE_LOG(LogMantle, Warning, TEXT("MANTLE_CUSTOM_AVATAR check %s"), *Issue.ToString());
				}
			}
			USkeletalMesh* Body = Context.Parts.IsValidIndex(0) ? Context.Parts[0].Mesh.Get() : nullptr;
			if (!Body || Result.HasBlockers())
			{
				Fail(TEXT("the body has problems the checks name above"));
				return;
			}
			FVector Extents = FVector::ZeroVector;
			double FeetZ = 0.0;
			FMantleAvatarHeightFixer::MeasureBox(*Body, Extents, FeetZ);
			UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR body %s bones=%d size=%.1f x %.1f x %.1f"), *Body->GetName(), Body->GetRefSkeleton().GetRawBoneNum(), Extents.X, Extents.Y, Extents.Z);

			FMantleCustomAvatarInput Input;
			Input.Name = NameOverride.IsEmpty() ? Context.Parts[0].Name : NameOverride;
			FString ImpactText;
			TSharedPtr<FJsonObject> ImpactJson;
			if (!ImpactsFile.IsEmpty() && FFileHelper::LoadFileToString(ImpactText, *ImpactsFile) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ImpactText), ImpactJson) && ImpactJson.IsValid())
			{
				for (const auto& Impact : ImpactJson->Values)
				{
					double Seconds = 0.0;
					if (Impact.Value->TryGetNumber(Seconds))
					{
						FString Key = *Impact.Key;
						if (!Key.Contains(TEXT(".")))
						{
							Key += TEXT(".") + FPackageName::GetShortName(Key);
						}
						Input.ImpactSeconds.Add(Key, Seconds);
					}
				}
			}
			Input.Body = Body;
			Input.Scale = Context.CustomScale;
			Input.FeetZ = Context.CustomFeetZ;
			const FMantleCustomAvatar::FPicked Picked = FMantleCustomAvatar::AutoPick(*Source);
			for (const TPair<FName, TArray<FSoftObjectPath>>& Slot : Picked.Slots)
			{
				TArray<TWeakObjectPtr<UAnimSequence>> Loaded;
				for (const FSoftObjectPath& Clip : Slot.Value)
				{
					Loaded.Add(Cast<UAnimSequence>(Clip.TryLoad()));
				}
				Input.SlotClips.Emplace(Slot.Key, MoveTemp(Loaded));
				UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR slot %s <- %d clip(s)"), *Slot.Key.ToString(), Slot.Value.Num());
			}
			UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR not used: %s"), *FString::Join(Picked.Left, TEXT(", ")));
			const FString Problem = Input.Problem();
			if (!Problem.IsEmpty())
			{
				Fail(Problem);
				return;
			}
			// Every clip as the publish makes it (idle first), with the total.
			const FMantleCustomAvatar::FLimits Limits = FMantleCustomAvatar::FLimits::FromContract(*Contract);
			FName HeightBoneName;
			FVector Up = FVector::UpVector;
			FMantleCustomAvatar::HeightBoneOf(*Body, HeightBoneName, Up);
			TOptional<double> Standing;
			int64 Total = 0;
			for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
			{
				const TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>* Chosen = Input.SlotClips.FindByPredicate(
					[&Slot](const TPair<FName, TArray<TWeakObjectPtr<UAnimSequence>>>& Candidate) { return Candidate.Key == Slot.Name; });
				for (int32 Index = 0; Chosen && Index < Chosen->Value.Num(); ++Index)
				{
					FMantleCustomAvatar::FClipRequest Request;
					Request.Sequence = Chosen->Value[Index].Get();
					Request.Mesh = Body;
					Request.Slot = Slot.Name;
					Request.Scale = Context.CustomScale;
					Request.FeetZ = Context.CustomFeetZ;
					Request.StandingUpCm = Standing;
					FMantleCustomAvatar::FClipResult Clip;
					if (!FMantleCustomAvatar::ConvertClip(Request, Limits, Clip, Error))
					{
						Fail(Error);
						return;
					}
					if (Slot.Name == TEXT("idle") && Index == 0)
					{
						Standing = FMantleCustomAvatar::MeanUpCm(Clip.Clip, HeightBoneName, Up);
					}
					Total += Clip.Bytes.Num();
					UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR clip %s slot=%s frames=%d tracks=%d events=%d bytes=%d rate=%g speed=%s removedRise=%.1f"), *Request.Sequence->GetName(),
						*Slot.Name.ToString(), Clip.Clip.FrameCount, Clip.Clip.Tracks.Num(), Clip.Clip.Events.Num(), Clip.Bytes.Num(), Clip.FrameRate,
						Clip.SpeedCmS.IsSet() ? *FString::Printf(TEXT("%.1f"), Clip.SpeedCmS.GetValue()) : TEXT("none"), Clip.RemovedRiseCm);
					for (const FString& Note : Clip.Notes)
					{
						UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR note %s"), *Note);
					}
				}
			}
			UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR clips cooked total=%lld bytes (limit %lld)"), Total, Limits.MaxTotalBytes);
			if (Args.IsValidIndex(2) && Args[2] == TEXT("publish"))
			{
				FMantleVehicleLibraryChoice Choice;
				Choice.bPublic = Args.IsValidIndex(3) && Args[3] == TEXT("public");
				Choice.bRightsDeclared = Choice.bPublic;
				if (!FMantleCustomAvatarPublish::Get().Start(MoveTemp(Input), Choice, Error))
				{
					Fail(Error);
					return;
				}
				if (bExit)
				{
					FMantleCustomAvatarPublish::Get().ExitWhenDone();
				}
				return;
			}
			if (Args.IsValidIndex(2) && Args[2] == TEXT("testlocally"))
			{
				// The section's Test locally for a harness: bundles the avatar into the open level's preview and launches the client with
				// -MantlePreviewCustomAvatar=<name>. The editor stays up; stop the client with Mantle.Preview.Stop (or by its process).
				FMantleTestLocally& TestLocally = FMantleTestLocally::Get();
				FString Notice;
				if (!TestLocally.RunWithCustomAvatar(Input, Error, Notice))
				{
					Fail(Error);
					return;
				}
				UE_LOG(LogMantle, Display, TEXT("MANTLE_TEST_LOCALLY_LAUNCHED %s client=%s %s%s%s"), *TestLocally.GetManifestFile(),
					*TestLocally.GetClient().Source, *TestLocally.GetClient().ClientVersion, Notice.IsEmpty() ? TEXT("") : TEXT(" notice="), *Notice.Replace(TEXT("\n"), TEXT(" ")));
				return;
			}
			UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR_RUN_DONE ok=1"));
		}));
}
