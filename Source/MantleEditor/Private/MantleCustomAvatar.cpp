// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCustomAvatar.h"

#include "MantleAvatarContract.h"
#include "MantleAvatarHeightFixer.h"
#include "MantleRuntime.h"
#include "MantleSkeletonHash.h"

#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/Skeleton.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleCustomAvatarPrivate
{
	void AddSlot(TArray<FMantleCustomSlot>& Into, const TCHAR* Name, const TCHAR* Label, const TCHAR* Hint, const int32 MaxClips, const bool bRequired,
		const bool bLoops, const bool bLocomotion = false, const bool bAirborne = false)
	{
		FMantleCustomSlot& Slot = Into.AddDefaulted_GetRef();
		Slot.Name = Name;
		Slot.Label = FText::FromString(Label);
		Slot.Hint = FText::FromString(Hint);
		Slot.MaxClips = MaxClips;
		Slot.bRequired = bRequired;
		Slot.bLoops = bLoops;
		Slot.bLocomotion = bLocomotion;
		Slot.bAirborne = bAirborne;
	}

	/** An asset name as lower-case words: split at anything that is not a letter or digit, where a lower-case letter meets an upper-case one, and between letters and digits. */
	TArray<FString> Words(const FString& Name)
	{
		TArray<FString> Result;
		FString Current;
		auto Flush = [&Result, &Current]()
		{
			if (!Current.IsEmpty())
			{
				Result.Add(Current.ToLower());
				Current.Reset();
			}
		};
		for (int32 Index = 0; Index < Name.Len(); ++Index)
		{
			const TCHAR Char = Name[Index];
			if (!FChar::IsAlnum(Char))
			{
				Flush();
				continue;
			}
			if (Current.Len() > 0)
			{
				const TCHAR Last = Current[Current.Len() - 1];
				const bool bCamel = FChar::IsLower(Last) && FChar::IsUpper(Char);
				const bool bDigitEdge = FChar::IsDigit(Last) != FChar::IsDigit(Char);
				if (bCamel || bDigitEdge)
				{
					Flush();
				}
			}
			Current.AppendChar(Char);
		}
		Flush();
		return Result;
	}

	bool Has(const TArray<FString>& Words, const TCHAR* A, const TCHAR* B = nullptr, const TCHAR* C = nullptr, const TCHAR* D = nullptr)
	{
		for (const TCHAR* Candidate : { A, B, C, D })
		{
			if (Candidate && Words.Contains(FString(Candidate)))
			{
				return true;
			}
		}
		return false;
	}

	/** Mean of the bone's keys' position on Up; unset without translation keys. */
	TOptional<double> UpMean(const FMantleAnimClipTrackData& Track, const FVector& Up)
	{
		if (Track.Translations.Num() == 0)
		{
			return TOptional<double>();
		}
		double Sum = 0.0;
		for (const FVector3f& Translation : Track.Translations)
		{
			Sum += FVector::DotProduct(FVector(Translation), Up);
		}
		return Sum / Track.Translations.Num();
	}

	/** The sampling rates a clip is tried at: its own (at most Max), then 30, 20 and 15 where lower than the one before. */
	TArray<float> RatesFor(const double SourceRate, const double MaxRate)
	{
		TArray<float> Rates;
		const double Start = FMath::Clamp(SourceRate > 0.0 ? SourceRate : 30.0, 1.0, FMath::Max(1.0, MaxRate));
		Rates.Add(static_cast<float>(Start));
		for (const float Next : { 30.0f, 20.0f, 15.0f })
		{
			if (Next < Rates.Last() - 0.01f)
			{
				Rates.Add(Next);
			}
		}
		return Rates;
	}
}

// ---- slots ----

const TArray<FMantleCustomSlot>& FMantleCustomAvatar::Slots()
{
	using namespace MantleCustomAvatarPrivate;
	static const TArray<FMantleCustomSlot> Table = []()
	{
		TArray<FMantleCustomSlot> Out;
		// Required: without one of these the avatar is refused.
		AddSlot(Out, TEXT("idle"), TEXT("Idle"), TEXT("Standing still."), 1, true, true);
		AddSlot(Out, TEXT("walk"), TEXT("Walk"), TEXT("Walking forward."), 1, true, true, true);
		AddSlot(Out, TEXT("run"), TEXT("Run"), TEXT("Running forward."), 1, true, true, true);
		AddSlot(Out, TEXT("jump"), TEXT("Jump"), TEXT("Leaving the ground."), 1, true, false, false, true);
		AddSlot(Out, TEXT("fall"), TEXT("Fall"), TEXT("In the air, going down; held until it lands."), 1, true, true, false, true);
		AddSlot(Out, TEXT("land"), TEXT("Land"), TEXT("Touching the ground."), 1, true, false, false, true);
		// Optional, one clip each.
		AddSlot(Out, TEXT("walk_left"), TEXT("Walk left"), TEXT("Walking sideways to the left. Without it, Walk plays turned toward the movement."), 1, false, true, true);
		AddSlot(Out, TEXT("walk_right"), TEXT("Walk right"), TEXT("Walking sideways to the right."), 1, false, true, true);
		AddSlot(Out, TEXT("walk_back"), TEXT("Walk back"), TEXT("Walking backward."), 1, false, true, true);
		AddSlot(Out, TEXT("sprint"), TEXT("Sprint"), TEXT("Sprinting. Without it, Run plays faster."), 1, false, true, true);
		AddSlot(Out, TEXT("crouch_idle"), TEXT("Crouch idle"), TEXT("Crouched, standing still."), 1, false, true);
		AddSlot(Out, TEXT("crouch_walk"), TEXT("Crouch walk"), TEXT("Crouched, moving."), 1, false, true, true);
		AddSlot(Out, TEXT("turn_left"), TEXT("Turn left"), TEXT("Turning on the spot to the left."), 1, false, true);
		AddSlot(Out, TEXT("turn_right"), TEXT("Turn right"), TEXT("Turning on the spot to the right."), 1, false, true);
		AddSlot(Out, TEXT("swim_idle"), TEXT("Swim idle"), TEXT("In water, not moving."), 1, false, true);
		AddSlot(Out, TEXT("swim"), TEXT("Swim"), TEXT("In water, moving."), 1, false, true, true);
		AddSlot(Out, TEXT("seated"), TEXT("Seated"), TEXT("Sitting in any seat, the driver's included."), 1, false, true);
		AddSlot(Out, TEXT("climb"), TEXT("Climb"), TEXT("Climbing."), 1, false, false);
		AddSlot(Out, TEXT("vault"), TEXT("Vault"), TEXT("Vaulting over something."), 1, false, false);
		AddSlot(Out, TEXT("dodge"), TEXT("Dodge"), TEXT("Dodging."), 1, false, false);
		AddSlot(Out, TEXT("slide"), TEXT("Slide"), TEXT("Sliding."), 1, false, false);
		// Optional, several clips: the game plays the next one each time.
		AddSlot(Out, TEXT("hit"), TEXT("Hit reaction"), TEXT("Taking damage while alive. Up to 4 clips."), 4, false, false);
		AddSlot(Out, TEXT("death"), TEXT("Death"), TEXT("Dying; the last pose is held. Up to 4 clips."), 4, false, false);
		AddSlot(Out, TEXT("fidget"), TEXT("Idle fidget"), TEXT("Played by scripts while standing still. Up to 4 clips."), 4, false, false);
		AddSlot(Out, TEXT("attack"), TEXT("Attack"), TEXT("Played by scripts and by an NPC's attack. Up to 8 clips."), 8, false, false);
		AddSlot(Out, TEXT("emote"), TEXT("Emote"), TEXT("Played by scripts. Up to 8 clips."), 8, false, false);
		return Out;
	}();
	return Table;
}

const FMantleCustomSlot* FMantleCustomAvatar::FindSlot(const FName Name)
{
	return Slots().FindByPredicate([Name](const FMantleCustomSlot& Slot) { return Slot.Name == Name; });
}

bool FMantleCustomAvatar::IsMarkerAllowed(const FString& Name)
{
	return Name == TEXT("footstep_l") || Name == TEXT("footstep_r") || Name == TEXT("impact") || Name == TEXT("loop_start");
}

bool FMantleCustomAvatar::IsExtraNameValid(const FString& Name)
{
	if (Name.Len() < 1 || Name.Len() > 32 || FindSlot(FName(*Name)))
	{
		return false;
	}
	for (const TCHAR Char : Name)
	{
		const bool bOk = (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('_');
		if (!bOk)
		{
			return false;
		}
	}
	return true;
}

double FMantleCustomAvatar::ScaleFor(const FVector& Extents, const double ChosenHeightCm, const double BoxCm)
{
	if (!FMath::IsFinite(Extents.X) || !FMath::IsFinite(Extents.Y) || !FMath::IsFinite(Extents.Z) || Extents.X < 0.0 || Extents.Y < 0.0
		|| Extents.Z <= 0.0 || !(BoxCm > 0.0))
	{
		return 1.0;
	}
	double K = ChosenHeightCm > 0.0 && FMath::IsFinite(ChosenHeightCm) ? ChosenHeightCm / Extents.Z : 1.0;
	const double Longest = FMath::Max3(Extents.X, Extents.Y, Extents.Z) * K;
	if (Longest > BoxCm)
	{
		K *= BoxCm / Longest;
	}
	return K;
}

FName FMantleCustomAvatar::GuessSlot(const FString& AssetName)
{
	using namespace MantleCustomAvatarPrivate;
	const TArray<FString> W = Words(AssetName);
	const bool bLeft = Has(W, TEXT("l"), TEXT("left"));
	const bool bRight = Has(W, TEXT("r"), TEXT("right"));
	const bool bBack = Has(W, TEXT("b"), TEXT("back"), TEXT("backward"), TEXT("bwd"));
	if (Has(W, TEXT("jump")))
	{
		if (Has(W, TEXT("loop"), TEXT("air"), TEXT("fall"))) return TEXT("fall");
		if (Has(W, TEXT("end"), TEXT("land"), TEXT("landing"))) return TEXT("land");
		return TEXT("jump");
	}
	if (Has(W, TEXT("fall"), TEXT("falling"))) return TEXT("fall");
	if (Has(W, TEXT("land"), TEXT("landing"))) return TEXT("land");
	if (Has(W, TEXT("swim")))
	{
		return Has(W, TEXT("idle")) ? FName(TEXT("swim_idle")) : FName(TEXT("swim"));
	}
	if (Has(W, TEXT("crouch"), TEXT("crouching")))
	{
		return Has(W, TEXT("walk"), TEXT("move")) ? FName(TEXT("crouch_walk")) : FName(TEXT("crouch_idle"));
	}
	if (Has(W, TEXT("turn")))
	{
		if (bLeft) return TEXT("turn_left");
		if (bRight) return TEXT("turn_right");
		return NAME_None;
	}
	if (Has(W, TEXT("walk")))
	{
		if (bLeft) return TEXT("walk_left");
		if (bRight) return TEXT("walk_right");
		if (bBack) return TEXT("walk_back");
		return TEXT("walk");
	}
	if (Has(W, TEXT("sprint"))) return TEXT("sprint");
	if (Has(W, TEXT("run"), TEXT("running"))) return TEXT("run");
	if (Has(W, TEXT("fidget"))) return TEXT("fidget");
	if (Has(W, TEXT("idle"))) return TEXT("idle");
	if (Has(W, TEXT("hit"), TEXT("hurt"), TEXT("flinch"))) return TEXT("hit");
	if (Has(W, TEXT("death"), TEXT("die"), TEXT("dead"), TEXT("dying"))) return TEXT("death");
	if (Has(W, TEXT("attack"), TEXT("strike"), TEXT("slash"))) return TEXT("attack");
	if (Has(W, TEXT("seated"), TEXT("sit"), TEXT("sitting"))) return TEXT("seated");
	if (Has(W, TEXT("climb"))) return TEXT("climb");
	if (Has(W, TEXT("vault"))) return TEXT("vault");
	if (Has(W, TEXT("dodge"))) return TEXT("dodge");
	if (Has(W, TEXT("slide"))) return TEXT("slide");
	if (Has(W, TEXT("emote"), TEXT("wave"), TEXT("dance"))) return TEXT("emote");
	return NAME_None;
}

bool FMantleCustomAvatar::SkeletonMatches(const UAnimSequence& Sequence, const USkeletalMesh& Mesh)
{
	const USkeleton* Skeleton = Sequence.GetSkeleton();
	if (!Skeleton)
	{
		return false;
	}
	// The body's own skeleton asset: the clip was made for it.
	if (Skeleton == Mesh.GetSkeleton())
	{
		return true;
	}
	const FString Own = FMantleSkeletonHash::Compute(Mesh.GetRefSkeleton());
	if (!Own.IsEmpty() && Own == FMantleSkeletonHash::Compute(Skeleton->GetReferenceSkeleton()))
	{
		return true;
	}
	// Another skeleton that holds every bone of the body, each under the same parent: the clip animates it by bone name, and the
	// bone table the cook compares is the body's own (SampleOnMesh writes that).
	const FReferenceSkeleton& Body = Mesh.GetRefSkeleton();
	const FReferenceSkeleton& Other = Skeleton->GetReferenceSkeleton();
	for (const FMeshBoneInfo& Bone : Body.GetRawRefBoneInfo())
	{
		const int32 OtherIndex = Other.FindRawBoneIndex(Bone.Name);
		if (OtherIndex == INDEX_NONE)
		{
			return false;
		}
		const FName BodyParent = Bone.ParentIndex >= 0 ? Body.GetBoneName(Bone.ParentIndex) : FName();
		const FName OtherParent = Other.GetParentIndex(OtherIndex) >= 0 ? Other.GetBoneName(Other.GetParentIndex(OtherIndex)) : FName();
		if (BodyParent != OtherParent)
		{
			return false;
		}
	}
	return true;
}

FMantleCustomAvatar::FFound FMantleCustomAvatar::AutoFind(const USkeletalMesh& Mesh)
{
	FFound Found;
	const USkeleton* Skeleton = Mesh.GetSkeleton();
	if (!Skeleton)
	{
		return Found;
	}
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> Assets;
	Registry.GetAssetsByClass(UAnimSequence::StaticClass()->GetClassPathName(), Assets);
	Assets.Sort([](const FAssetData& A, const FAssetData& B)
	{
		const int32 LengthA = A.AssetName.GetStringLength();
		const int32 LengthB = B.AssetName.GetStringLength();
		return LengthA != LengthB ? LengthA < LengthB : A.PackageName.LexicalLess(B.PackageName);
	});
	for (const FAssetData& Data : Assets)
	{
		if (!Skeleton->IsCompatibleForEditor(Data))
		{
			continue;
		}
		const FName Slot = GuessSlot(Data.AssetName.ToString());
		if (Slot.IsNone())
		{
			Found.Unmatched.Add(Data);
		}
		else
		{
			Found.BySlot.FindOrAdd(Slot).Add(Data);
		}
	}
	return Found;
}

FMantleCustomAvatar::FPicked FMantleCustomAvatar::AutoPick(const USkeletalMesh& Mesh)
{
	FPicked Picked;
	const FFound Found = AutoFind(Mesh);
	for (const FMantleCustomSlot& Slot : Slots())
	{
		const TArray<FAssetData>* Candidates = Found.BySlot.Find(Slot.Name);
		if (!Candidates)
		{
			continue;
		}
		TArray<FSoftObjectPath> Chosen;
		for (const FAssetData& Candidate : *Candidates)
		{
			if (Chosen.Num() >= Slot.MaxClips)
			{
				Picked.Left.Add(Candidate.AssetName.ToString());
				continue;
			}
			// The exact check: its skeleton's bone table is the body's.
			const UAnimSequence* Sequence = Cast<UAnimSequence>(Candidate.GetAsset());
			if (Sequence && SkeletonMatches(*Sequence, Mesh))
			{
				Chosen.Add(Candidate.GetSoftObjectPath());
			}
			else
			{
				Picked.Left.Add(Candidate.AssetName.ToString());
			}
		}
		if (Chosen.Num() > 0)
		{
			Picked.Slots.Emplace(Slot.Name, MoveTemp(Chosen));
		}
	}
	for (const FAssetData& Data : Found.Unmatched)
	{
		Picked.Left.Add(Data.AssetName.ToString());
	}
	return Picked;
}

FString FMantleCustomAvatar::ExtraNameFor(const FString& AssetName)
{
	FString Name;
	for (const TCHAR Char : AssetName.ToLower())
	{
		const bool bOk = (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('0') && Char <= TEXT('9'));
		if (bOk)
		{
			Name.AppendChar(Char);
		}
		else if (Name.Len() > 0 && Name[Name.Len() - 1] != TEXT('_'))
		{
			Name.AppendChar(TEXT('_'));
		}
	}
	while (Name.EndsWith(TEXT("_")))
	{
		Name.LeftChopInline(1);
	}
	return Name.Left(32);
}

FMantleCustomAvatar::FLimits FMantleCustomAvatar::FLimits::FromContract(const FMantleAvatarContract& Contract)
{
	FLimits Limits;
	Limits.MaxClipSeconds = Contract.PlaceClipMaxSeconds;
	Limits.MaxClipFrameRate = Contract.PlaceClipMaxFrameRate;
	Limits.MaxClipBytes = Contract.PlaceClipMaxCookedBytes;
	Limits.MaxTotalBytes = Contract.CustomAvatarMaxClipTotalBytes;
	Limits.MaxClips = Contract.CustomAvatarMaxClips;
	Limits.MaxBones = Contract.CustomAvatarMaxBones;
	return Limits;
}

// ---- the clip steps ----

void FMantleCustomAvatar::ScaleTranslations(FMantleAnimClipData& Clip, const double K)
{
	if (!FMath::IsFinite(K) || FMath::IsNearlyEqual(K, 1.0, 1.0e-9))
	{
		return;
	}
	for (FMantleAnimClipTrackData& Track : Clip.Tracks)
	{
		for (FVector3f& Translation : Track.Translations)
		{
			Translation *= static_cast<float>(K);
		}
	}
}

double FMantleCustomAvatar::MeasureRootTravelCm(const FMantleAnimClipData& Clip, const FName Root)
{
	const FMantleAnimClipTrackData* Track = Clip.Tracks.FindByPredicate([Root](const FMantleAnimClipTrackData& Candidate) { return Candidate.Bone == Root; });
	if (!Track || Track->Translations.Num() < 2)
	{
		return 0.0;
	}
	const FVector3f First = Track->Translations[0];
	double Travel = 0.0;
	for (const FVector3f& Translation : Track->Translations)
	{
		Travel = FMath::Max(Travel, FVector::Dist2D(FVector(Translation), FVector(First)));
	}
	return Travel;
}

int32 FMantleCustomAvatar::HeightBone(TConstArrayView<int32> Parents)
{
	const int32 Num = Parents.Num();
	if (Num == 0)
	{
		return INDEX_NONE;
	}
	// Bones come parent first, so one backward pass sums each bone's subtree into its parent.
	TArray<int32> Subtree;
	Subtree.Init(1, Num);
	for (int32 Bone = Num - 1; Bone > 0; --Bone)
	{
		if (Parents[Bone] >= 0 && Parents[Bone] < Num)
		{
			Subtree[Parents[Bone]] += Subtree[Bone];
		}
	}
	int32 Best = 0;
	int32 BestSize = 0;
	for (int32 Bone = 1; Bone < Num; ++Bone)
	{
		if (Parents[Bone] == 0 && Subtree[Bone] > BestSize)
		{
			Best = Bone;
			BestSize = Subtree[Bone];
		}
	}
	return BestSize * 2 >= Num ? Best : 0;
}

bool FMantleCustomAvatar::HeightBoneOf(const USkeletalMesh& Mesh, FName& OutBone, FVector& OutUp)
{
	const FReferenceSkeleton& Reference = Mesh.GetRefSkeleton();
	const TArray<FMeshBoneInfo>& Info = Reference.GetRawRefBoneInfo();
	if (Info.Num() == 0)
	{
		return false;
	}
	TArray<int32> Parents;
	for (const FMeshBoneInfo& Bone : Info)
	{
		Parents.Add(Bone.ParentIndex);
	}
	const int32 Index = HeightBone(Parents);
	OutBone = Info[Index].Name;
	// A child of bone 0 keys its translation in bone 0's space: up there is world up taken back through bone 0's reference rotation.
	OutUp = Index == 0 ? FVector::UpVector : Reference.GetRawRefBonePose()[0].GetRotation().Inverse().RotateVector(FVector::UpVector);
	return true;
}

TOptional<double> FMantleCustomAvatar::MeanUpCm(const FMantleAnimClipData& Clip, const FName HeightBone, const FVector& UpAxis)
{
	const FMantleAnimClipTrackData* Track = Clip.Tracks.FindByPredicate([HeightBone](const FMantleAnimClipTrackData& Candidate) { return Candidate.Bone == HeightBone; });
	return Track ? MantleCustomAvatarPrivate::UpMean(*Track, UpAxis) : TOptional<double>();
}

double FMantleCustomAvatar::RemoveBakedHeight(FMantleAnimClipData& Clip, const FName HeightBone, const FVector& UpAxis, const double StandingUpCm)
{
	FMantleAnimClipTrackData* Track = Clip.Tracks.FindByPredicate([HeightBone](const FMantleAnimClipTrackData& Candidate) { return Candidate.Bone == HeightBone; });
	if (!Track || Track->Translations.Num() == 0 || UpAxis.IsNearlyZero())
	{
		return 0.0;
	}
	const FVector Up = UpAxis.GetSafeNormal();
	double LargestRise = 0.0;
	for (FVector3f& Translation : Track->Translations)
	{
		const double Height = FVector::DotProduct(FVector(Translation), Up);
		const double Rise = Height - StandingUpCm;
		if (Rise > 0.0)
		{
			Translation = FVector3f(FVector(Translation) - Up * Rise);
			LargestRise = FMath::Max(LargestRise, Rise);
		}
	}
	return LargestRise;
}

double FMantleCustomAvatar::RemoveHorizontalDrift(FMantleAnimClipData& Clip, const FName Bone, const FVector& Up)
{
	FMantleAnimClipTrackData* Track = Clip.Tracks.FindByPredicate([Bone](const FMantleAnimClipTrackData& Candidate) { return Candidate.Bone == Bone; });
	if (!Track || Track->Translations.Num() < 2 || Up.IsNearlyZero())
	{
		return 0.0;
	}
	const FVector UpUnit = Up.GetSafeNormal();
	const FVector Net = FVector(Track->Translations.Last()) - FVector(Track->Translations[0]);
	const FVector Drift = Net - UpUnit * FVector::DotProduct(Net, UpUnit);
	const int32 Last = Track->Translations.Num() - 1;
	for (int32 Index = 0; Index <= Last; ++Index)
	{
		Track->Translations[Index] = FVector3f(FVector(Track->Translations[Index]) - Drift * (static_cast<double>(Index) / Last));
	}
	return Drift.Size();
}

void FMantleCustomAvatar::EnsureKeys(FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference, TConstArrayView<FName> Bones)
{
	const TArray<FTransform>& BonePose = Reference.GetRawRefBonePose();
	for (const FName Bone : Bones)
	{
		const int32 BoneIndex = Reference.FindRawBoneIndex(Bone);
		if (BoneIndex == INDEX_NONE)
		{
			continue;
		}
		FMantleAnimClipTrackData* Track = Clip.Tracks.FindByPredicate([Bone](const FMantleAnimClipTrackData& Candidate) { return Candidate.Bone == Bone; });
		if (!Track)
		{
			Track = &Clip.Tracks.AddDefaulted_GetRef();
			Track->Bone = Bone;
		}
		if (Track->Rotations.Num() == 0)
		{
			Track->Rotations.Add(FQuat4f(BonePose[BoneIndex].GetRotation().GetNormalized()));
		}
		if (Track->Translations.Num() == 0)
		{
			Track->Translations.Add(FVector3f(BonePose[BoneIndex].GetTranslation()));
		}
	}
}

void FMantleCustomAvatar::DropReferencePose(FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference)
{
	const TArray<FTransform>& BonePose = Reference.GetRawRefBonePose();
	for (int32 Index = Clip.Tracks.Num() - 1; Index >= 0; --Index)
	{
		FMantleAnimClipTrackData& Track = Clip.Tracks[Index];
		const int32 BoneIndex = Reference.FindRawBoneIndex(Track.Bone);
		if (BoneIndex == INDEX_NONE)
		{
			continue;
		}
		const FVector3f RefTranslation(BonePose[BoneIndex].GetTranslation());
		bool bTranslationAtReference = true;
		for (const FVector3f& Translation : Track.Translations)
		{
			bTranslationAtReference = bTranslationAtReference && FVector3f::Distance(Translation, RefTranslation) <= 0.01f;
		}
		if (bTranslationAtReference)
		{
			Track.Translations.Reset();
		}
		const FQuat4f RefRotation(BonePose[BoneIndex].GetRotation().GetNormalized());
		bool bRotationAtReference = true;
		for (const FQuat4f& Rotation : Track.Rotations)
		{
			bRotationAtReference = bRotationAtReference && FMath::Abs(Rotation | RefRotation) >= 1.0f - 1.0e-6f;
		}
		if (bRotationAtReference && Track.Translations.Num() == 0)
		{
			Clip.Tracks.RemoveAt(Index);
		}
	}
	// A clip that moves nothing still holds a pose: one constant track on the root (a clip has at least one).
	if (Clip.Tracks.Num() == 0 && BonePose.Num() > 0)
	{
		FMantleAnimClipTrackData& Root = Clip.Tracks.AddDefaulted_GetRef();
		Root.Bone = Reference.GetBoneName(0);
		Root.Rotations.Add(FQuat4f(BonePose[0].GetRotation().GetNormalized()));
	}
}

bool FMantleCustomAvatar::IsImpactName(const FString& Name)
{
	for (const TCHAR* Word : { TEXT("hit"), TEXT("impact"), TEXT("damage"), TEXT("strike"), TEXT("attack_hit") })
	{
		if (Name.Contains(Word, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

TOptional<FMantleCustomAvatar::FImpactFound> FMantleCustomAvatar::FindImpactIn(const UAnimSequence& Sequence)
{
	for (const FAnimNotifyEvent& Notify : Sequence.Notifies)
	{
		FString Name = Notify.NotifyName.ToString();
		if (Name.IsEmpty() || Name == TEXT("None"))
		{
			Name = Notify.NotifyStateClass ? Notify.NotifyStateClass->GetName() : (Notify.Notify ? Notify.Notify->GetName() : FString());
		}
		if (IsImpactName(Name))
		{
			return FImpactFound{ static_cast<double>(Notify.GetTime()), FString::Printf(TEXT("from notify %s"), *Name) };
		}
	}
	if (const IAnimationDataModel* Model = Sequence.GetDataModel())
	{
		for (const FFloatCurve& Curve : Model->GetFloatCurves())
		{
			const FString Name = Curve.GetName().ToString();
			if (!IsImpactName(Name) || Curve.FloatCurve.GetNumKeys() == 0)
			{
				continue;
			}
			float Peak = 0.0f;
			for (const FRichCurveKey& Key : Curve.FloatCurve.GetConstRefOfKeys())
			{
				Peak = FMath::Max(Peak, FMath::Abs(Key.Value));
			}
			if (Peak <= UE_SMALL_NUMBER)
			{
				continue;
			}
			for (const FRichCurveKey& Key : Curve.FloatCurve.GetConstRefOfKeys())
			{
				if (FMath::Abs(Key.Value) >= 0.5f * Peak)
				{
					return FImpactFound{ static_cast<double>(Key.Time), FString::Printf(TEXT("from curve %s"), *Name) };
				}
			}
		}
	}
	return TOptional<FImpactFound>();
}

TOptional<double> FMantleCustomAvatar::FastestSwingSeconds(const FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference)
{
	const TArray<FMeshBoneInfo>& Info = Reference.GetRawRefBoneInfo();
	const TArray<FTransform>& RefPose = Reference.GetRawRefBonePose();
	const int32 Bones = Info.Num();
	if (Bones == 0 || Clip.FrameCount < 2 || Clip.FrameRate <= 0.0f)
	{
		return TOptional<double>();
	}
	// The end bones that can swing a blow: hands and feet (not fingers or toes) when the body has them, else the leaf farthest from the root.
	TArray<int32> Children;
	Children.Init(0, Bones);
	for (int32 Bone = 1; Bone < Bones; ++Bone)
	{
		if (Info[Bone].ParentIndex >= 0)
		{
			++Children[Info[Bone].ParentIndex];
		}
	}
	TArray<int32> Candidates;
	for (int32 Bone = 0; Bone < Bones; ++Bone)
	{
		const FString Name = Info[Bone].Name.ToString().ToLower();
		const bool bLimbEnd = (Name.Contains(TEXT("hand")) || Name.Contains(TEXT("foot")))
			&& !Name.Contains(TEXT("finger")) && !Name.Contains(TEXT("twist")) && !Name.Contains(TEXT("index")) && !Name.Contains(TEXT("thumb"))
			&& !Name.Contains(TEXT("middle")) && !Name.Contains(TEXT("ring")) && !Name.Contains(TEXT("pinky"));
		if (bLimbEnd)
		{
			Candidates.Add(Bone);
		}
	}
	TArray<FTransform> Global;
	Global.SetNum(Bones);
	auto GlobalPose = [&](int32 Frame)
	{
		for (int32 Bone = 0; Bone < Bones; ++Bone)
		{
			FTransform Local = RefPose.IsValidIndex(Bone) ? RefPose[Bone] : FTransform::Identity;
			if (const FMantleAnimClipTrackData* Track = Clip.Tracks.FindByPredicate([&](const FMantleAnimClipTrackData& T) { return T.Bone == Info[Bone].Name; }))
			{
				if (Track->Rotations.Num() > 0)
				{
					const FQuat4f& Rotation = Track->Rotations[FMath::Min(Frame, Track->Rotations.Num() - 1)];
					Local.SetRotation(FQuat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W));
				}
				if (Track->Translations.Num() > 0)
				{
					const FVector3f& T = Track->Translations[FMath::Min(Frame, Track->Translations.Num() - 1)];
					Local.SetTranslation(FVector(T.X, T.Y, T.Z));
				}
			}
			Global[Bone] = Info[Bone].ParentIndex >= 0 && Info[Bone].ParentIndex < Bone ? Local * Global[Info[Bone].ParentIndex] : Local;
		}
	};
	if (Candidates.IsEmpty())
	{
		GlobalPose(0);
		double Farthest = -1.0;
		int32 Best = INDEX_NONE;
		for (int32 Bone = 1; Bone < Bones; ++Bone)
		{
			if (Children[Bone] == 0)
			{
				const double Distance = (Global[Bone].GetLocation() - Global[0].GetLocation()).Size();
				if (Distance > Farthest)
				{
					Farthest = Distance;
					Best = Bone;
				}
			}
		}
		if (Best == INDEX_NONE)
		{
			return TOptional<double>();
		}
		Candidates.Add(Best);
	}
	TArray<FVector> Previous;
	double PeakSpeed = 0.0;
	int32 PeakFrame = INDEX_NONE;
	for (int32 Frame = 0; Frame < Clip.FrameCount; ++Frame)
	{
		GlobalPose(Frame);
		TArray<FVector> Now;
		for (const int32 Bone : Candidates)
		{
			Now.Add(Global[Bone].GetLocation());
		}
		if (Frame > 0)
		{
			for (int32 Index = 0; Index < Now.Num(); ++Index)
			{
				const double Speed = (Now[Index] - Previous[Index]).Size() * Clip.FrameRate;
				if (Speed > PeakSpeed)
				{
					PeakSpeed = Speed;
					PeakFrame = Frame;
				}
			}
		}
		Previous = MoveTemp(Now);
	}
	return PeakFrame == INDEX_NONE ? TOptional<double>() : TOptional<double>(PeakFrame / static_cast<double>(Clip.FrameRate));
}

FMantleCustomAvatar::FImpactFound FMantleCustomAvatar::AutoImpact(const UAnimSequence& Sequence, const FMantleAnimClipData& Clip, const FReferenceSkeleton& Reference)
{
	if (const TOptional<FImpactFound> Said = FindImpactIn(Sequence))
	{
		return Said.GetValue();
	}
	if (const TOptional<double> Swing = FastestSwingSeconds(Clip, Reference))
	{
		return FImpactFound{ Swing.GetValue(), TEXT("auto: fastest swing") };
	}
	return FImpactFound{ 0.4 * Clip.DurationSeconds(), TEXT("auto: 40%") };
}

void FMantleCustomAvatar::ApplyExtraMarkers(FMantleAnimClipData& Clip, const TConstArrayView<TPair<FString, float>> Markers, TArray<FString>& OutDropped)
{
	for (const TPair<FString, float>& Marker : Markers)
	{
		if (Marker.Key == TEXT("impact"))
		{
			Clip.Events.RemoveAll([](const FMantleAnimClipEventData& Event) { return Event.Name == TEXT("impact"); });
		}
	}
	for (const TPair<FString, float>& Marker : Markers)
	{
		if (IsMarkerAllowed(Marker.Key) && Clip.Events.Num() < MaxMarkersPerClip)
		{
			FMantleAnimClipEventData& Event = Clip.Events.AddDefaulted_GetRef();
			Event.Name = Marker.Key;
			Event.TimeSeconds = FMath::Clamp(Marker.Value, 0.0f, static_cast<float>(Clip.DurationSeconds()));
		}
		else
		{
			OutDropped.AddUnique(Marker.Key);
		}
	}
}

void FMantleCustomAvatar::ReadMarkers(const UAnimSequence& Sequence, FMantleAnimClipData& Clip, TArray<FString>& OutDropped)
{
	Clip.Events.Reset();
	const float Duration = static_cast<float>(Clip.DurationSeconds());
	for (const FAnimNotifyEvent& Notify : Sequence.Notifies)
	{
		const FString Name = Notify.NotifyName.ToString();
		if (IsMarkerAllowed(Name) && Clip.Events.Num() < MaxMarkersPerClip)
		{
			FMantleAnimClipEventData& Event = Clip.Events.AddDefaulted_GetRef();
			Event.Name = Name;
			Event.TimeSeconds = FMath::Clamp(Notify.GetTime(), 0.0f, Duration);
		}
		else
		{
			OutDropped.AddUnique(Name.IsEmpty() || Name == TEXT("None") ? FString(TEXT("(unnamed)")) : Name);
		}
	}
}

bool FMantleCustomAvatar::ConvertClip(const FClipRequest& Request, const FLimits& Limits, FClipResult& OutResult, FString& OutError)
{
	using namespace MantleCustomAvatarPrivate;
	OutResult = FClipResult();
	if (!Request.Sequence || !Request.Mesh)
	{
		OutError = TEXT("no animation or no body was given.");
		return false;
	}
	const FReferenceSkeleton& Reference = Request.Mesh->GetRefSkeleton();
	const TArray<FMeshBoneInfo>& Info = Reference.GetRawRefBoneInfo();
	if (Info.Num() == 0)
	{
		OutError = FString::Printf(TEXT("%s has no bones."), *Request.Mesh->GetName());
		return false;
	}
	const IAnimationDataModel* Model = Request.Sequence->GetDataModel();
	if (!Model)
	{
		OutError = FString::Printf(TEXT("%s has no animation data to read."), *Request.Sequence->GetName());
		return false;
	}
	if (Model->GetPlayLength() > Limits.MaxClipSeconds + 1.0e-6)
	{
		OutError = FString::Printf(TEXT("%s is %.1f seconds long, the limit is %g seconds."), *Request.Sequence->GetName(), Model->GetPlayLength(), Limits.MaxClipSeconds);
		return false;
	}
	const FMantleCustomSlot* Slot = FindSlot(Request.Slot);
	const FName RootName = Info[0].Name;
	TArray<FName> RootChildren;
	TArray<int32> Parents;
	for (int32 Bone = 0; Bone < Info.Num(); ++Bone)
	{
		Parents.Add(Info[Bone].ParentIndex);
		if (Bone > 0 && Info[Bone].ParentIndex == 0)
		{
			RootChildren.Add(Info[Bone].Name);
		}
	}
	FName HeightBoneName;
	FVector Up = FVector::UpVector;
	HeightBoneOf(*Request.Mesh, HeightBoneName, Up);
	const int32 HeightIndex = Reference.FindRawBoneIndex(HeightBoneName);

	const TArray<float> Rates = RatesFor(Model->GetFrameRate().AsDecimal(), Limits.MaxClipFrameRate);
	int64 LastBytes = 0;
	for (int32 Attempt = 0; Attempt < Rates.Num(); ++Attempt)
	{
		FClipResult Result;
		FMantleAnimClipData& Clip = Result.Clip;
		FString SampleError;
		if (!FMantleAnimClipWriter::SampleOnMesh(Request.Sequence, Request.Mesh, Rates[Attempt], Clip, SampleError))
		{
			OutError = SampleError;
			return false;
		}
		Result.FrameRate = Rates[Attempt];
		TArray<FString> Dropped;
		ReadMarkers(*Request.Sequence, Clip, Dropped);
		ApplyExtraMarkers(Clip, Request.ExtraMarkers, Dropped);
		if (Request.bAutoImpact)
		{
			const bool bTyped = Request.ExtraMarkers.ContainsByPredicate([](const TPair<FString, float>& Marker) { return Marker.Key == TEXT("impact"); });
			if (bTyped)
			{
				Result.ImpactSource = TEXT("typed");
			}
			else
			{
				// An impact notify already made the marker (ReadMarkers); anything else is found: what the clip says, the fastest swing, 40%.
				const FMantleAnimClipEventData* Existing = Clip.Events.FindByPredicate([](const FMantleAnimClipEventData& Event) { return Event.Name == TEXT("impact"); });
				const FImpactFound Found = AutoImpact(*Request.Sequence, Clip, Request.Mesh->GetRefSkeleton());
				if (!Existing && Clip.Events.Num() < MaxMarkersPerClip)
				{
					FMantleAnimClipEventData& Event = Clip.Events.AddDefaulted_GetRef();
					Event.Name = TEXT("impact");
					Event.TimeSeconds = FMath::Clamp(static_cast<float>(Found.Seconds), 0.0f, static_cast<float>(Clip.DurationSeconds()));
				}
				Result.ImpactSource = Existing ? FString(TEXT("from notify impact")) : Found.Source;
			}
		}
		if (Dropped.Num() > 0)
		{
			Result.Notes.Add(FString::Printf(TEXT("%s: notifies left out (only footstep_l, footstep_r, impact and loop_start are kept): %s."),
				*Request.Sequence->GetName(), *FString::Join(Dropped, TEXT(", "))));
		}
		ScaleTranslations(Clip, Request.Scale);
		// The body was scaled about its feet, which moves its root's reference by FeetZ * (1 - scale) beyond the scale: its keys move with it.
		if (!FMath::IsNearlyEqual(Request.Scale, 1.0, 1.0e-9) && Request.FeetZ != 0.0)
		{
			const FVector3f Shift(0.0f, 0.0f, static_cast<float>(Request.FeetZ * (1.0 - Request.Scale)));
			for (FMantleAnimClipTrackData& Track : Clip.Tracks)
			{
				if (Track.Bone == RootName)
				{
					for (FVector3f& Translation : Track.Translations)
					{
						Translation += Shift;
					}
				}
			}
		}

		// How fast it moves, from what the root does before that is taken out.
		const double Duration = Clip.DurationSeconds();
		if (Slot && Slot->bLocomotion && Duration > 0.0)
		{
			const double Travel = MeasureRootTravelCm(Clip, RootName);
			if (Travel > 0.5)
			{
				Result.SpeedCmS = Travel / Duration;
			}
		}
		// The root stays on the spot (the player's movement is the capsule's); its height and turn move onto its children.
		if (HeightIndex == 0)
		{
			// A rig whose root is its hips: what the root does is the pelvis's own sway, so only the straight drift across the floor goes.
			const double Drift = RemoveHorizontalDrift(Clip, RootName, FVector::UpVector);
			if (Drift > 0.5)
			{
				Result.Notes.Add(FString::Printf(TEXT("%s: it travelled %.0f cm across the floor; that is taken out so it plays on the spot."),
					*Request.Sequence->GetName(), Drift));
			}
		}
		else
		{
			EnsureKeys(Clip, Reference, RootChildren);
			FMantleAnimClipWriter::MoveRootOntoChildren(Clip, RootName, RootChildren, Reference.GetRawRefBonePose()[0], 0.5);
			if (Clip.RootMotion.bInPlace)
			{
				Result.Notes.Add(FString::Printf(TEXT("%s: it travelled %.0f cm across the floor; that is taken out so it plays on the spot."),
					*Request.Sequence->GetName(), Clip.RootMotion.TravelCm));
			}
		}
		if (Slot && Slot->bAirborne)
		{
			double Standing = 0.0;
			if (Request.StandingUpCm.IsSet())
			{
				Standing = Request.StandingUpCm.GetValue();
			}
			else
			{
				Standing = HeightIndex != INDEX_NONE ? FVector::DotProduct(Reference.GetRawRefBonePose()[HeightIndex].GetTranslation(), Up.GetSafeNormal()) : 0.0;
			}
			Result.RemovedRiseCm = RemoveBakedHeight(Clip, HeightBoneName, Up, Standing);
			if (Result.RemovedRiseCm > 0.5)
			{
				Result.Notes.Add(FString::Printf(TEXT("%s: %.0f cm of height baked into the pelvis is taken out (the game does the jump)."),
					*Request.Sequence->GetName(), Result.RemovedRiseCm));
			}
		}
		DropReferencePose(Clip, Reference);
		FMantleAnimClipWriter::Canonicalize(Clip);
		Result.Bytes = FMantleAnimClipWriter::Encode(Clip);
		LastBytes = Result.Bytes.Num();
		if (LastBytes <= Limits.MaxClipBytes)
		{
			if (Attempt > 0)
			{
				Result.Notes.Add(FString::Printf(TEXT("%s: sampled at %g frames per second (not %g) to fit the %lld-byte limit; its length is unchanged."),
					*Request.Sequence->GetName(), Rates[Attempt], Rates[0], Limits.MaxClipBytes));
			}
			OutResult = MoveTemp(Result);
			return true;
		}
	}
	OutError = FString::Printf(TEXT("%s is %lld bytes as a Mantle clip even at %g frames per second; the limit is %lld. Shorten it or take bones off it."),
		*Request.Sequence->GetName(), LastBytes, Rates.Last(), Limits.MaxClipBytes);
	return false;
}

// ---- the document ----

FString FMantleCustomAvatar::WriteDocument(const FDocument& Document)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("format"), FString(DocumentFormat()));
	Writer->WriteValue(TEXT("mesh"), Document.MeshId);
	Writer->WriteArrayStart(TEXT("materials"));
	for (const FString& Id : Document.MaterialIds)
	{
		Writer->WriteValue(Id);
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectStart(TEXT("clips"));
	for (const FMantleCustomSlot& Slot : Slots())
	{
		const FDocumentSlot* Chosen = Document.Clips.FindByPredicate([&Slot](const FDocumentSlot& Candidate) { return Candidate.Slot == Slot.Name; });
		if (!Chosen || Chosen->ClipIds.Num() == 0)
		{
			continue;
		}
		Writer->WriteArrayStart(Slot.Name.ToString());
		for (const FString& Id : Chosen->ClipIds)
		{
			Writer->WriteValue(Id);
		}
		Writer->WriteArrayEnd();
	}
	Writer->WriteObjectEnd();
	if (Document.Extras.Num() > 0)
	{
		Writer->WriteObjectStart(TEXT("extras"));
		for (const FDocumentExtra& Extra : Document.Extras)
		{
			Writer->WriteValue(Extra.Name, Extra.ClipId);
		}
		Writer->WriteObjectEnd();
	}
	if (Document.Speeds.Num() > 0)
	{
		Writer->WriteObjectStart(TEXT("speeds"));
		for (const FMantleCustomSlot& Slot : Slots())
		{
			if (const double* Speed = Document.Speeds.Find(Slot.Name))
			{
				// Whole centimeters per second are plenty: the game only matches a clip's rate to the ground speed.
				Writer->WriteValue(Slot.Name.ToString(), FMath::RoundToDouble(*Speed * 10.0) / 10.0);
			}
		}
		Writer->WriteObjectEnd();
	}
	const TPair<const TCHAR*, FName> Bones[] = { { TEXT("eyeBone"), Document.EyeBone }, { TEXT("headBone"), Document.HeadBone },
		{ TEXT("jawBone"), Document.JawBone }, { TEXT("upperBodyBone"), Document.UpperBodyBone } };
	for (const TPair<const TCHAR*, FName>& Bone : Bones)
	{
		if (!Bone.Value.IsNone())
		{
			Writer->WriteValue(FString(Bone.Key), Bone.Value.ToString());
		}
	}
	Writer->WriteObjectEnd();
	Writer->Close();
	return Text;
}

TArray<FString> FMantleCustomAvatar::CheckSet(const TMap<FName, int32>& ClipsPerSlot, const TArray<FString>& ExtraNames, const FLimits& Limits)
{
	TArray<FString> Problems;
	int32 Total = 0;
	for (const FMantleCustomSlot& Slot : Slots())
	{
		const int32* Count = ClipsPerSlot.Find(Slot.Name);
		const int32 Have = Count ? *Count : 0;
		Total += Have;
		if (Slot.bRequired && Have == 0)
		{
			Problems.Add(FString::Printf(TEXT("%s needs a clip."), *Slot.Label.ToString()));
		}
		if (Have > Slot.MaxClips)
		{
			Problems.Add(FString::Printf(TEXT("%s holds %d clip%s at most; it has %d."), *Slot.Label.ToString(), Slot.MaxClips, Slot.MaxClips == 1 ? TEXT("") : TEXT("s"), Have));
		}
	}
	TSet<FString> Seen;
	for (const FString& Name : ExtraNames)
	{
		++Total;
		if (!IsExtraNameValid(Name))
		{
			Problems.Add(FString::Printf(TEXT("\"%s\" is not a name an extra clip can have: 1 to 32 lowercase letters, digits or underscores, and not the name of a slot."), *Name));
		}
		else if (Seen.Contains(Name))
		{
			Problems.Add(FString::Printf(TEXT("Two extra clips are named \"%s\"."), *Name));
		}
		Seen.Add(Name);
	}
	if (Total > Limits.MaxClips)
	{
		Problems.Add(FString::Printf(TEXT("%d clips is more than the %d one avatar may have."), Total, Limits.MaxClips));
	}
	return Problems;
}

TArray<FString> FMantleCustomAvatar::CheckBody(const USkeletalMesh& Mesh, const FMantleAvatarContract& Contract)
{
	TArray<FString> Problems;
	const int32 Bones = Mesh.GetRefSkeleton().GetRawBoneNum();
	if (Bones < 2)
	{
		Problems.Add(FString::Printf(TEXT("%s has no skeleton to move; a Custom avatar needs its own bones."), *Mesh.GetName()));
	}
	else if (Bones > Contract.CustomAvatarMaxBones)
	{
		Problems.Add(FString::Printf(TEXT("%s has %d bones, the limit is %d."), *Mesh.GetName(), Bones, Contract.CustomAvatarMaxBones));
	}
	if (const FSkeletalMeshRenderData* Render = Mesh.GetResourceForRendering())
	{
		if (Render->LODRenderData.Num() > 0)
		{
			const FSkeletalMeshLODRenderData& Lod = Render->LODRenderData[0];
			int32 Triangles = 0;
			for (const FSkelMeshRenderSection& Section : Lod.RenderSections)
			{
				Triangles += Section.NumTriangles;
			}
			if (Triangles > Contract.AvatarBody.MaxTriangles && Contract.AvatarBody.MaxTriangles > 0)
			{
				Problems.Add(FString::Printf(TEXT("%s has %d triangles, the limit is %d."), *Mesh.GetName(), Triangles, Contract.AvatarBody.MaxTriangles));
			}
			if (Lod.RenderSections.Num() > Contract.AvatarBody.MaxSections && Contract.AvatarBody.MaxSections > 0)
			{
				Problems.Add(FString::Printf(TEXT("%s has %d sections, the limit is %d."), *Mesh.GetName(), Lod.RenderSections.Num(), Contract.AvatarBody.MaxSections));
			}
		}
	}
	FVector Extents = FVector::ZeroVector;
	double FeetZ = 0.0;
	if (FMantleAvatarHeightFixer::MeasureBox(Mesh, Extents, FeetZ))
	{
		const double Box = Contract.CustomAvatarMaxBoxCm;
		if (Extents.X > Box + 0.5 || Extents.Y > Box + 0.5 || Extents.Z > Box + 0.5)
		{
			Problems.Add(FString::Printf(TEXT("%s is %.0f by %.0f by %.0f cm; it must fit a %.0f cm box."), *Mesh.GetName(), Extents.X, Extents.Y, Extents.Z, Box));
		}
	}
	return Problems;
}
