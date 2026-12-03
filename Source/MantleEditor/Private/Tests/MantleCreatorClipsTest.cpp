// Copyright Joshua Eger. All Rights Reserved.
#include "Components/SceneComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/StaticMesh.h"
#include "AssetCompilingManager.h"
#include "MantleCosmeticPreviewViewport.h"
#include "SMantleClipSlots.h"
#include "SMantleAnimPackSection.h"
#include "MantleAnimClipWriter.h"
#include "MantleAnimPack.h"
#include "MantleAnimPackPublish.h"
#include "MantleAvatarContract.h"
#include "MantleBuiltInMannequin.h"
#include "MantleCosmeticExport.h"
#include "MantleCreatorClips.h"
#include "MantlePlaceAssetConverter.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceValidator.h"
#include "MantleRuntimeSkeletalMeshBuilder.h"
#include "MantleSkeletonHash.h"
#include "MantleSkinnedMesh.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// mantle #333 P1: the shared conversion for a creator's own clips (UEFN, retarget refusal, own mesh), its checks, and how the item's
// `clips` block is read and written by uploaded id. Everything is in memory; no network.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleCreatorClipsTestPrivate
{
	/** A one-second clip made in memory on Mesh's skeleton: Bone turns 40 degrees about Z. */
	UAnimSequence* MakeClip(USkeletalMesh* Mesh, const TCHAR* Name, const FName Bone)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/__MantleCreatorClipsTest/%s"), Name));
		UAnimSequence* Sequence = NewObject<UAnimSequence>(Package, Name, RF_Public | RF_Standalone | RF_Transient);
		Sequence->SetSkeleton(Mesh->GetSkeleton());
		Sequence->SetPreviewMesh(Mesh);
		const FReferenceSkeleton& Reference = Mesh->GetRefSkeleton();
		const int32 Index = Reference.FindRawBoneIndex(Bone);
		const int32 Frames = 30;
		IAnimationDataController& Controller = Sequence->GetController();
		Controller.InitializeModel();
		Controller.OpenBracket(FText::FromString(TEXT("Creator clips test")), false);
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(FFrameNumber(Frames), false);
		if (Index != INDEX_NONE)
		{
			const FTransform Ref = Reference.GetRawRefBonePose()[Index];
			TArray<FVector> Positions;
			TArray<FQuat> Rotations;
			TArray<FVector> Scales;
			for (int32 Key = 0; Key <= Frames; ++Key)
			{
				Positions.Add(Ref.GetTranslation());
				Rotations.Add(FQuat(FVector::UpVector, FMath::DegreesToRadians(40.0 * Key / Frames)) * Ref.GetRotation());
				Scales.Add(FVector::OneVector);
			}
			Controller.AddBoneCurve(Bone, false);
			Controller.SetBoneTrackKeys(Bone, Positions, Rotations, Scales, false);
		}
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);
		return Sequence;
	}

	void Discard(UObject* Object)
	{
		// A made clip compresses in the background; thrown away before that lands, the engine warns.
		FAssetCompilingManager::Get().FinishAllCompilation();
		Object->ClearFlags(RF_Public | RF_Standalone);
		Object->MarkAsGarbage();
	}

	/** A mesh on a skeleton that is none of Mantle's: root, foo_a, foo_b. */
	USkeletalMesh* MakeForeignMesh(FString& OutError)
	{
		const TArray<FName> Bones = { TEXT("root"), TEXT("foo_a"), TEXT("foo_b") };
		const TArray<int32> Parents = { INDEX_NONE, 0, 1 };
		const TArray<FTransform> Global = { FTransform::Identity, FTransform(FVector(0.0, 0.0, 50.0)), FTransform(FVector(0.0, 0.0, 70.0)) };
		FMantleSkinnedMesh Mesh;
		if (!FMantleBuiltInMannequin::MakeMesh(Bones, Parents, Global, Mesh, OutError))
		{
			return nullptr;
		}
		FMantleSkinnedMeshBuildParams Params;
		Params.bOwnSkeleton = true;
		Params.MaxLODs = 1;
		Params.Name = TEXT("SKM_CreatorClipsTest_Foreign");
		return FMantleRuntimeSkeletalMeshBuilder::Build(Mesh, Params, &OutError);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCreatorClipsUefnTest, "Mantle.CreatorClips.ConvertsAUefnClipOverTheUefnMannequin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleCreatorClipsUefnTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin))
	{
		return false;
	}
	UAnimSequence* Sequence = MakeClip(Mannequin, TEXT("AS_CreatorUefn"), TEXT("pelvis"));
	FMantleCreatorClip Clip;
	const bool bConverted = FMantleCreatorClips::ConvertToUefn(Sequence, Clip, Error);
	Discard(Sequence);
	if (!TestTrue(FString::Printf(TEXT("a clip on the UEFN skeleton converts (%s)"), *Error), bConverted))
	{
		return false;
	}
	// The clip's bone table is the contract's uefn skeleton in its order (the backend hashes the same table), whatever mesh it was sampled over.
	const FMantleContractSkeleton* Fixture = Contract->FindSkeleton(Contract->EmoteSkeleton);
	if (!TestNotNull(TEXT("the contract's uefn skeleton"), Fixture))
	{
		return false;
	}
	TestEqual(TEXT("its skeleton hash is the uefn fixture's"), Clip.SkeletonHash, FMantleSkeletonHash::Compute(Fixture->Bones, Fixture->Parents));
	TestEqual(TEXT("one frame per 30th of a second, and the first"), Clip.Frames, 31);
	TestEqual(TEXT("the bone table is the fixture's"), Clip.Bones, Fixture->Bones.Num());
	TestTrue(TEXT("the pelvis has a track"), Clip.Tracks >= 1);
	TestTrue(TEXT("it has bytes and a hash"), Clip.Bytes.Num() > 8 && Clip.Hash.StartsWith(TEXT("sha256:")));
	TestTrue(TEXT("the file starts as MAN1"), Clip.Bytes.Num() >= 4 && FMemory::Memcmp(Clip.Bytes.GetData(), "MAN1", 4) == 0);

	TArray<FMantleValidationIssue> Issues;
	TestTrue(TEXT("it is within the place clip limits"), FMantleCreatorClips::CheckClip(TEXT("AS_CreatorUefn"), nullptr, &Clip, FMantlePlaceAssetLimits(), Issues));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCreatorClipsOtherSkeletonTest, "Mantle.CreatorClips.RefusesAnotherSkeletonAndSamplesOnAnOwnMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleCreatorClipsOtherSkeletonTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	FString Error;
	USkeletalMesh* Foreign = MakeForeignMesh(Error);
	if (!TestNotNull(FString::Printf(TEXT("a mesh on another skeleton (%s)"), *Error), Foreign))
	{
		return false;
	}
	UAnimSequence* Sequence = MakeClip(Foreign, TEXT("AS_CreatorForeign"), TEXT("foo_a"));
	ON_SCOPE_EXIT
	{
		Discard(Sequence);
		Discard(Foreign);
	};

	FMantleCreatorClip Refused;
	FString Why;
	TestFalse(TEXT("a clip on a skeleton that is none of the four is refused"), FMantleCreatorClips::ConvertToUefn(Sequence, Refused, Why));
	TestTrue(FString::Printf(TEXT("with a plain sentence that names the clip (%s)"), *Why), Why.Contains(TEXT("AS_CreatorForeign")) && Why.Contains(TEXT("UEFN Mannequin")));
	TestEqual(TEXT("and nothing is made"), Refused.Bytes.Num(), 0);

	// The own-skeleton route (Custom avatars) keeps it on the mesh's own bones.
	FMantleCreatorClip Own;
	if (!TestTrue(FString::Printf(TEXT("sampled over its own mesh (%s)"), *Error), FMantleCreatorClips::ConvertOnOwnMesh(Sequence, Foreign, Own, Error)))
	{
		return false;
	}
	TestEqual(TEXT("its skeleton hash is the mesh's"), Own.SkeletonHash, FMantleSkeletonHash::Compute(Foreign->GetRefSkeleton()));
	TestEqual(TEXT("three bones"), Own.Bones, 3);
	TestEqual(TEXT("one animated bone"), Own.Tracks, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCreatorClipsChecksTest, "Mantle.CreatorClips.ChecksEachClipAndTheWholeItem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleCreatorClipsChecksTest::RunTest(const FString& Parameters)
{
	const FMantlePlaceAssetLimits Limits;
	auto Clip = [](const int32 Bytes, const int32 Bones, const double Seconds)
	{
		FMantleCreatorClip Made;
		Made.Bytes.SetNumZeroed(Bytes);
		Made.Bones = Bones;
		Made.Seconds = Seconds;
		return Made;
	};
	auto Check = [&Limits, &Clip](const TCHAR* Name, const int32 Bytes, const int32 Bones, const double Seconds, TArray<FMantleValidationIssue>& Into)
	{
		const FMantleCreatorClip Made = Clip(Bytes, Bones, Seconds);
		return FMantleCreatorClips::CheckClip(Name, nullptr, &Made, Limits, Into);
	};
	TArray<FMantleValidationIssue> Issues;
	TestTrue(TEXT("a small clip passes"), Check(TEXT("A"), 50000, 88, 2.5, Issues));
	TestEqual(TEXT("with no issue"), Issues.Num(), 0);

	Issues.Reset();
	TestFalse(TEXT("a clip over 8 MiB cooked is refused"), Check(TEXT("Big"), (8 << 20) + 1, 88, 2.5, Issues));
	TestTrue(TEXT("naming the clip"), Issues.Num() == 1 && Issues[0].Problem.Contains(TEXT("Big")));

	Issues.Reset();
	TestFalse(TEXT("a skeleton with more than 256 bones is refused"), Check(TEXT("Bones"), 1000, 257, 2.5, Issues));
	Issues.Reset();
	TestFalse(TEXT("a clip over 60 seconds is refused"), Check(TEXT("Long"), 1000, 88, 60.5, Issues));
	Issues.Reset();
	TestTrue(TEXT("exactly 256 bones and 60 seconds pass"), Check(TEXT("Edge"), 1000, 256, 60.0, Issues));

	// All of one item's clips together: at most 8 MiB.
	const FMantleCreatorClip A = Clip(4 << 20, 88, 1.0);
	const FMantleCreatorClip B = Clip(4 << 20, 88, 1.0);
	const FMantleCreatorClip C = Clip(1, 88, 1.0);
	Issues.Reset();
	TestTrue(TEXT("two 4 MiB clips are exactly the item's room"), FMantleCreatorClips::CheckItemTotal(TArray<const FMantleCreatorClip*>{ &A, &B }, Issues));
	TestFalse(TEXT("one byte more is refused"), FMantleCreatorClips::CheckItemTotal(TArray<const FMantleCreatorClip*>{ &A, &B, &C }, Issues));
	TestTrue(TEXT("with a sentence about the item's clips together"), Issues.Num() == 1 && Issues[0].Problem.Contains(TEXT("together")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCreatorClipsDocumentTest, "Mantle.CreatorClips.TheClipsBlockIsReadAndWrittenByUploadedId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleCreatorClipsDocumentTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin))
	{
		return false;
	}
	// The builder copies each clip into the weapon's folder under the local name the file writes; here the folder is made in memory.
	const FString Weapon = TEXT("CreatorClipsTestItem");
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/MantleWeapons/%s/Hold_A"), *Weapon));
	UAnimSequence* Hold = NewObject<UAnimSequence>(Package, TEXT("Hold_A"), RF_Public | RF_Standalone | RF_Transient);
	Hold->SetSkeleton(Mannequin->GetSkeleton());
	ON_SCOPE_EXIT
	{
		Discard(Hold);
	};
	const FString OwnedId = TEXT("ast_u00000000000000000000000000000abc");
	const FString Text = FString::Printf(TEXT("{\"name\":\"%s\",\"clips\":{\"hold\":\"Hold_A\",\"use\":\"%s\"}}"), *Weapon, *OwnedId);

	// Read: a local name loads from the folder; an uploaded id (a clip from a pack the creator owns) needs nothing.
	FMantleBuiltWeaponParts Parts;
	TestEqual(TEXT("the file is accepted"), FMantlePlaceAssets::WeaponDocumentProblem(Weapon, Text, &Parts), FString());
	UAnimSequence* const* FoundHold = Parts.Clips.Find(FName(TEXT("hold")));
	TestTrue(TEXT("the hold clip is the folder's copy"), FoundHold && *FoundHold == Hold);
	TestFalse(TEXT("a slot that already names an uploaded id is not loaded"), Parts.Clips.Contains(FName(TEXT("use"))));
	TestFalse(TEXT("a slot the file leaves out is not there"), Parts.Clips.Contains(FName(TEXT("equip"))));
	const FString Missing = FMantlePlaceAssets::WeaponDocumentProblem(Weapon, Text.Replace(TEXT("Hold_A"), TEXT("NoSuchClip")), nullptr);
	TestTrue(TEXT("a clip missing from the folder is named in plain words"), Missing.Contains(TEXT("NoSuchClip")) && Missing.Contains(TEXT("hold")));

	// Write: the converted clip's key becomes its uploaded id; the id the creator copied in stays.
	FMantlePlaceAssetSet Set;
	FMantleConvertedWeapon Converted;
	Converted.Name = Weapon;
	Converted.DocumentText = Text;
	Converted.MeshKey = TEXT("skeletalmesh:/Game/Test");
	Converted.ClipKeys.Emplace(TEXT("hold"), TEXT("itemclip:/Game/Test/Hold_A"));
	Set.Uploaded.FindOrAdd(Converted.MeshKey).Id = TEXT("ast_u00000000000000000000000000000001");
	const FString HoldId = TEXT("ast_u00000000000000000000000000000002");
	Set.Uploaded.FindOrAdd(Converted.ClipKeys[0].Value).Id = HoldId;
	TArray<uint8> Bytes;
	if (!TestTrue(FString::Printf(TEXT("with every id the upload is written (%s)"), *Error), Set.WeaponBytes(Converted, Bytes, Error)))
	{
		return false;
	}
	const FUTF8ToTCHAR Utf8(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString Json(Utf8.Length(), Utf8.Get());
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("it is JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) && Root.IsValid()))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* ClipsBlock = nullptr;
	if (TestTrue(TEXT("it keeps its clips block"), Root->TryGetObjectField(TEXT("clips"), ClipsBlock) && ClipsBlock))
	{
		TestEqual(TEXT("hold names its uploaded id"), (*ClipsBlock)->GetStringField(TEXT("hold")), HoldId);
		TestEqual(TEXT("use keeps the id the creator copied in"), (*ClipsBlock)->GetStringField(TEXT("use")), OwnedId);
	}
	TestFalse(TEXT("no local name is left"), Json.Contains(TEXT("Hold_A")));

	// A clip that did not upload stops the item's upload, naming the slot.
	Set.Uploaded.Remove(Converted.ClipKeys[0].Value);
	FString Why;
	TestFalse(TEXT("a clip without an id stops the upload"), Set.WeaponBytes(Converted, Bytes, Why));
	TestTrue(TEXT("and says which"), Why.Contains(TEXT("hold")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleAnimPackTest, "Mantle.CreatorClips.AnAnimPackConvertsOnAnyRigAndWritesItsDocument",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleAnimPackTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	FString Error;
	USkeletalMesh* Foreign = MakeForeignMesh(Error);
	if (!TestNotNull(FString::Printf(TEXT("a mesh on a rig of its own (%s)"), *Error), Foreign))
	{
		return false;
	}
	UAnimSequence* Sequence = MakeClip(Foreign, TEXT("AS_PackForeign"), TEXT("foo_a"));
	ON_SCOPE_EXIT
	{
		Discard(Sequence);
		Discard(Foreign);
	};

	// Any rig: sampled over its own mesh, the document's skeleton is the mesh's hash; without a mesh a rig that is none of Mantle's is refused.
	FMantleCreatorClip Own;
	FString Skeleton;
	if (!TestTrue(FString::Printf(TEXT("a clip on its own rig converts (%s)"), *Error), FMantleAnimPack::ConvertClip(Sequence, Foreign, Own, Skeleton, Error)))
	{
		return false;
	}
	TestEqual(TEXT("its skeleton field is the rig's hash"), Skeleton, FMantleSkeletonHash::Compute(Foreign->GetRefSkeleton()));
	FMantleCreatorClip Refused;
	FString RefusedSkeleton;
	FString Why;
	TestFalse(TEXT("with no mesh it must be a Mantle body"), FMantleAnimPack::ConvertClip(Sequence, nullptr, Refused, RefusedSkeleton, Why));
	TestTrue(TEXT("and the skeleton field stays empty"), RefusedSkeleton.IsEmpty());

	// The pack's checks.
	TestEqual(TEXT("a pack with clips and names is fine"), FMantleAnimPack::CheckPack(TArray<FString>{ TEXT("wave"), TEXT("Sit") }).Num(), 0);
	TestEqual(TEXT("no clips is refused"), FMantleAnimPack::CheckPack(TArray<FString>()).Num(), 1);
	TestEqual(TEXT("a repeated name (any case) is refused"), FMantleAnimPack::CheckPack(TArray<FString>{ TEXT("wave"), TEXT("Wave") }).Num(), 1);
	TestEqual(TEXT("an empty name is refused"), FMantleAnimPack::CheckPack(TArray<FString>{ TEXT("") , TEXT("x") }).Num(), 1);
	TestEqual(TEXT("a name with a space, a dash, a slash or a leading digit is refused"),
		FMantleAnimPack::CheckPack(TArray<FString>{ TEXT("a b"), TEXT("a-b"), TEXT("a/b"), TEXT("1a") }).Num(), 4);
	TestEqual(TEXT("a name made from an asset name is usable"), FMantleAnimPack::NameFrom(TEXT("AS_Wave-01")), FString(TEXT("as_wave_01")));
	TestTrue(TEXT("even one that starts with a digit"), FMantleAnimPack::IsNameValid(FMantleAnimPack::NameFrom(TEXT("01_Sit"))));
	TArray<FString> Many;
	for (int32 Index = 0; Index <= FMantleAnimPack::MaxClips; ++Index)
	{
		Many.Add(FString::Printf(TEXT("c%d"), Index));
	}
	TestEqual(TEXT("one over the dependency limit is refused"), FMantleAnimPack::CheckPack(Many).Num(), 1);
	Many.Pop();
	TestEqual(TEXT("exactly the limit is fine"), FMantleAnimPack::CheckPack(Many).Num(), 0);

	// The largest pack the rules allow (64 clips, 64 character names, the longest ids and a skeleton hash) is far under the cook's 64 KiB document limit.
	TArray<FMantleAnimPack::FEntry> Largest;
	for (int32 Index = 0; Index < FMantleAnimPack::MaxClips; ++Index)
	{
		Largest.Add({ FString::ChrN(64, TEXT('n')), TEXT("ast_u") + FString::ChrN(32, TEXT('a')), TEXT("skel_") + FString::ChrN(16, TEXT('f')) });
	}
	TestTrue(TEXT("the largest pack's document fits"), FTCHARToUTF8(*FMantleAnimPack::WriteDocument(Largest)).Length() <= 64 * 1024);

	// The finished publish points at Avatar Storage (the backend refuses a pack in plain Storage) and gives what the entry needs.
	const FString Done = FMantleAnimPack::PublishedMessage(TEXT("Tricks"), false, 2, TEXT("itm_utricks"));
	TestEqual(TEXT("the finished message"), Done, FString(TEXT("'Tricks' is in your library (private, version 2). To use it in a place, choose Tools > Mantle > Place settings and add an Avatar Storage entry: a Name, Kind animPack, Item itm_utricks, Version 2.")));

	// The document: format, then {name, asset, skeleton} in the order given.
	const TArray<FMantleAnimPack::FEntry> Entries = { { TEXT("wave"), TEXT("ast_u1"), TEXT("uefn") }, { TEXT("spin"), TEXT("ast_u2"), Skeleton } };
	const FString Text = FMantleAnimPack::WriteDocument(Entries);
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("the document is JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("its format"), Root->GetStringField(TEXT("format")), FString(FMantleAnimPack::DocumentFormat()));
	const TArray<TSharedPtr<FJsonValue>>* Clips = nullptr;
	if (TestTrue(TEXT("it lists its clips"), Root->TryGetArrayField(TEXT("clips"), Clips) && Clips && Clips->Num() == 2))
	{
		const TSharedPtr<FJsonObject> Second = (*Clips)[1]->AsObject();
		TestEqual(TEXT("second name"), Second->GetStringField(TEXT("name")), FString(TEXT("spin")));
		TestEqual(TEXT("second asset"), Second->GetStringField(TEXT("asset")), FString(TEXT("ast_u2")));
		TestEqual(TEXT("second skeleton"), Second->GetStringField(TEXT("skeleton")), Skeleton);
	}
	return true;
}

// mantle #333 G10: the pack's publish source converts every clip into the set (no network), and once the clips have ids the document names
// them with the right skeleton field; a clip without an id is refused by name; the upload stage is the animpack kind.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleAnimPackPublishTest, "Mantle.CreatorClips.AnAnimPackPublishConvertsItsClipsAndItsDocumentNamesTheirUploadedIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleAnimPackPublishTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	FString Error;
	USkeletalMesh* Foreign = MakeForeignMesh(Error);
	if (!TestNotNull(FString::Printf(TEXT("a mesh on a rig of its own (%s)"), *Error), Foreign))
	{
		return false;
	}
	UAnimSequence* Sequence = MakeClip(Foreign, TEXT("AS_PackPublishForeign"), TEXT("foo_a"));
	ON_SCOPE_EXIT
	{
		Discard(Sequence);
		Discard(Foreign);
	};

	FMantleAnimPackInput Input;
	Input.Name = TEXT("Tricks");
	FMantleAnimPackInput::FClip& Clip = Input.Clips.AddDefaulted_GetRef();
	Clip.Name = TEXT("spin");
	Clip.Sequence = Sequence;
	Clip.OwnMesh = Foreign;
	TestTrue(TEXT("a named pack with a clip can be published"), Input.Problem().IsEmpty());
	FMantleAnimPackInput Twice = Input;
	const FMantleAnimPackInput::FClip FirstClip = Twice.Clips[0];
	Twice.Clips.Add(FirstClip);
	Twice.Clips.Last().Name = TEXT("SPIN");
	TestFalse(TEXT("a repeated name (any case) cannot"), Twice.Problem().IsEmpty());
	FMantleAnimPackInput Unnamed = Input;
	Unnamed.Name.Reset();
	TestFalse(TEXT("a pack with no name cannot"), Unnamed.Problem().IsEmpty());

	// Conversion: the clip goes into the set as an animclip, and the pack records its key and skeleton field.
	FMantleAnimPackPublishSource Source(Input);
	FMantlePlaceAssetSet Set;
	Source.Convert(0, Set);
	if (!TestEqual(TEXT("one clip converted"), Set.Clips.Num(), 1) || !TestEqual(TEXT("one pack"), Set.AnimPacks.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("the clip's key"), Set.Clips[0].Key, FMantleAnimPackPublishSource::ClipKeyFor(Sequence->GetPathName(), Foreign->GetPathName()));
	TestTrue(TEXT("the clip has bytes"), Set.Clips[0].Bytes.Num() > 0);
	const FString Hash = FMantleSkeletonHash::Compute(Foreign->GetRefSkeleton());
	TestEqual(TEXT("its skeleton field is the rig's hash"), Set.AnimPacks[0].Entries[0].Skeleton, Hash);

	// Two names on the same animation and mesh: one clip is converted and uploaded, and both entries point at its key.
	{
		FMantleAnimPackInput Shared = Input;
		FMantleAnimPackInput::FClip& Second = Shared.Clips.AddDefaulted_GetRef();
		Second.Name = TEXT("spin2");
		Second.Sequence = Sequence;
		Second.OwnMesh = Foreign;
		FMantleAnimPackPublishSource SharedSource(Shared);
		FMantlePlaceAssetSet SharedSet;
		SharedSource.Convert(0, SharedSet);
		if (TestEqual(TEXT("two names on one animation upload one clip"), SharedSet.Clips.Num(), 1) && TestEqual(TEXT("one pack for them"), SharedSet.AnimPacks.Num(), 1)
			&& TestEqual(TEXT("both names are in the pack"), SharedSet.AnimPacks[0].Entries.Num(), 2))
		{
			TestEqual(TEXT("both point at the same clip"), SharedSet.AnimPacks[0].Entries[0].ClipKey, SharedSet.AnimPacks[0].Entries[1].ClipKey);
			TestEqual(TEXT("and the same skeleton field"), SharedSet.AnimPacks[0].Entries[0].Skeleton, SharedSet.AnimPacks[0].Entries[1].Skeleton);
			SharedSet.RecordUpload(SharedSet.Clips[0].Key, TEXT("ast_u_shared"), TEXT("h"), 1);
			TArray<uint8> SharedBytes;
			FString SharedError;
			if (TestTrue(TEXT("the document is written from the one upload"), SharedSet.AnimPackBytes(SharedSet.AnimPacks[0], SharedBytes, SharedError)))
			{
				const FUTF8ToTCHAR SharedText(reinterpret_cast<const ANSICHAR*>(SharedBytes.GetData()), SharedBytes.Num());
				const FString SharedString(SharedText.Length(), SharedText.Get());
				int32 Count = 0;
				for (int32 At = SharedString.Find(TEXT("ast_u_shared")); At != INDEX_NONE; At = SharedString.Find(TEXT("ast_u_shared"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1))
				{
					++Count;
				}
				TestEqual(TEXT("the id is named by both entries"), Count, 2);
			}
		}
	}

	// A UEFN entry beside it (written by hand: no second rig needed to test the document).
	FMantleConvertedAnimPack::FEntry& Uefn = Set.AnimPacks[0].Entries.AddDefaulted_GetRef();
	Uefn.Name = TEXT("wave");
	Uefn.ClipKey = FMantleAnimPackPublishSource::ClipKeyFor(TEXT("/Game/Test/Wave"), FString());
	Uefn.Skeleton = TEXT("uefn");

	// Without ids nothing is written, and the first clip without one is named.
	TArray<uint8> Bytes;
	TestFalse(TEXT("no ids yet"), Set.AnimPackBytes(Set.AnimPacks[0], Bytes, Error));
	TestTrue(TEXT("it names the pack and the clip"), Error.Contains(TEXT("Tricks")) && Error.Contains(TEXT("spin")));
	Set.RecordUpload(Set.Clips[0].Key, TEXT("ast_u_spin"), TEXT("h"), 1);
	Error.Reset();
	TestFalse(TEXT("one clip still missing"), Set.AnimPackBytes(Set.AnimPacks[0], Bytes, Error));
	TestTrue(TEXT("it names the missing clip"), Error.Contains(TEXT("wave")));
	Set.RecordUpload(Uefn.ClipKey, TEXT("ast_u_wave"), TEXT("h"), 1);

	// The upload stage: the animpack kind, with the document's entries in order, each with its uploaded id and skeleton.
	TArray<FMantlePlaceUpload> Uploads;
	TestTrue(TEXT("the stage is taken"), Set.TakeUploads(EMantlePlaceUploadStage::AnimPack, Uploads, Error));
	if (!TestEqual(TEXT("one document upload"), Uploads.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("its cook kind"), FString(Uploads[0].Options.Kind), FString(TEXT("animpack")));
	TestFalse(TEXT("with a hash"), Uploads[0].Hash.IsEmpty());
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Uploads[0].Bytes.GetData()), Uploads[0].Bytes.Num());
	const FString Text(Converted.Length(), Converted.Get());
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("the document is JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("its format"), Root->GetStringField(TEXT("format")), FString(FMantleAnimPack::DocumentFormat()));
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (TestTrue(TEXT("it lists two clips"), Root->TryGetArrayField(TEXT("clips"), Entries) && Entries && Entries->Num() == 2))
	{
		const TSharedPtr<FJsonObject> First = (*Entries)[0]->AsObject();
		TestEqual(TEXT("first name"), First->GetStringField(TEXT("name")), FString(TEXT("spin")));
		TestEqual(TEXT("first asset is the uploaded id"), First->GetStringField(TEXT("asset")), FString(TEXT("ast_u_spin")));
		TestEqual(TEXT("first skeleton is the hash"), First->GetStringField(TEXT("skeleton")), Hash);
		const TSharedPtr<FJsonObject> Second = (*Entries)[1]->AsObject();
		TestEqual(TEXT("second asset is the uploaded id"), Second->GetStringField(TEXT("asset")), FString(TEXT("ast_u_wave")));
		TestEqual(TEXT("second skeleton is uefn"), Second->GetStringField(TEXT("skeleton")), FString(TEXT("uefn")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCreatorClipsPropBoneTest, "Mantle.CreatorClips.TheBuiltInMannequinHasEveryUefnBoneSoAPropTrackSurvives",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleCreatorClipsPropBoneTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	const FMantleContractSkeleton* Fixture = Contract ? Contract->FindSkeleton(Contract->EmoteSkeleton) : nullptr;
	USkeletalMesh* Built = FMantleBuiltInMannequin::Get(&Error);
	if (!TestNotNull(FString::Printf(TEXT("the contract's uefn skeleton and the built-in mannequin (%s)"), *Error), Fixture) || !TestNotNull(TEXT("the built-in mannequin"), Built))
	{
		return false;
	}
	for (const FName Bone : Fixture->Bones)
	{
		if (Built->GetRefSkeleton().FindRawBoneIndex(Bone) == INDEX_NONE)
		{
			AddError(FString::Printf(TEXT("the built-in mannequin lacks the uefn bone %s"), *Bone.ToString()));
		}
	}

	// A clip that moves a prop bone keeps that track (it was lost when the mannequin lacked the bone). A project's own UEFN mannequin is sampled
	// instead of the built-in one when there is one, so this half only speaks for the built-in one.
	if (FMantleCosmeticExport::FindUEFNMannequin(*Contract))
	{
		return true;
	}
	const FName PropBone(TEXT("prop_01"));
	UAnimSequence* Sequence = MakeClip(Built, TEXT("AS_CreatorProp"), PropBone);
	FMantleCreatorClip Clip;
	const bool bConverted = FMantleCreatorClips::ConvertToUefn(Sequence, Clip, Error);
	Discard(Sequence);
	if (TestTrue(FString::Printf(TEXT("a clip that only moves a prop bone converts (%s)"), *Error), bConverted))
	{
		TestEqual(TEXT("with its track"), Clip.Tracks, 1);
	}
	return true;
}

// The shared clip preview can hold a prop: it hangs from the named bone and follows the clip; none given, none shown.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCreatorClipsHeldItemTest, "Mantle.CreatorClips.ThePreviewsHeldItemFollowsTheHand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleCreatorClipsHeldItemTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not running here; the preview was not built."));
		return true;
	}
	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	UStaticMesh* Prop = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin) || !TestNotNull(TEXT("a prop"), Prop))
	{
		return false;
	}
	TSharedRef<FMantleClipSlotsModel> Model = MakeShared<FMantleClipSlotsModel>();
	Model->PreviewMesh = Mannequin;
	TSharedRef<SMantleClipSlots> Control = SNew(SMantleClipSlots).Model(Model);
	const TSharedPtr<SMantleCosmeticPreviewViewport> Stage = Control->GetPreviewViewport();
	if (!TestTrue(TEXT("the control has a preview stage"), Stage.IsValid()))
	{
		return false;
	}
	TestNull(TEXT("none given: nothing held"), Stage->GetHeldItem());

	const FName Hand(TEXT("hand_r"));
	Model->HeldItem.Mesh = Prop;
	Model->HeldItem.Socket = Hand;
	Model->HeldItem.Local = FTransform(FVector(5.0, 0.0, 0.0));
	Control->ShowPreviewBody();
	if (!TestNotNull(TEXT("the prop is held"), Stage->GetHeldItem()))
	{
		return false;
	}
	UAnimSequence* Clip = MakeClip(Mannequin, TEXT("AS_CreatorHeld"), TEXT("upperarm_r"));
	FAssetCompilingManager::Get().FinishAllCompilation();
	const FBox Framed = Stage->GetFrameBox();
	TestTrue(TEXT("the camera holds the body"), Framed.IsValid && Framed == SMantleCosmeticPreviewViewport::BodyBox(Mannequin));
	TestTrue(TEXT("the built-in mannequin is framed at a body's height, not at its one triangle's"),
		SMantleCosmeticPreviewViewport::BodyBox(FMantleBuiltInMannequin::Get()).GetSize().Z > 150.0);
	Control->Preview(Clip);
	TestTrue(TEXT("playing a clip, with a prop in hand, leaves the camera's frame as it was"), Stage->GetFrameBox() == Framed);
	const auto Follows = [&Stage, &Model, Hand]
	{
		const FVector Expected = (Model->HeldItem.Local * Stage->GetBodySocket(Hand)).GetLocation();
		return Stage->GetHeldItem() && Stage->GetHeldItem()->GetComponentLocation().Equals(Expected, 0.1);
	};
	Stage->PoseAt(0.0f);
	const FVector Start = Stage->GetBodySocket(Hand).GetLocation();
	TestTrue(TEXT("at the clip's start the prop is at the hand"), Follows());
	Stage->PoseAt(0.9f);
	TestFalse(TEXT("the clip moves the hand"), Stage->GetBodySocket(Hand).GetLocation().Equals(Start, 1.0));
	TestTrue(TEXT("and the prop with it"), Follows());

	Model->HeldItem.Socket = TEXT("no_such_bone");
	Control->ShowPreviewBody();
	TestNull(TEXT("a bone the body lacks holds nothing"), Stage->GetHeldItem());
	Discard(Clip);
	return true;
}

// A pack row says which rig its clip was made on, and Play puts that clip on the preview as players will see it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCreatorClipsPackPreviewTest, "Mantle.CreatorClips.APackRowNamesItsSourceRigAndPlaysTheClip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMantleCreatorClipsPackPreviewTest::RunTest(const FString& Parameters)
{
	using namespace MantleCreatorClipsTestPrivate;
	TestEqual(TEXT("UEFN"), SMantleAnimPackSection::RigText(TEXT("uefn"), TEXT("SK_A")), FString(TEXT("Skeleton: UEFN")));
	TestEqual(TEXT("UE4"), SMantleAnimPackSection::RigText(TEXT("ue4mannequin"), TEXT("SK_A")), FString(TEXT("Skeleton: UE4 Mannequin (converted to UEFN)")));
	TestEqual(TEXT("UE5"), SMantleAnimPackSection::RigText(TEXT("ue5mannequin"), TEXT("SK_A")), FString(TEXT("Skeleton: UE5 Mannequin (converted to UEFN)")));
	TestEqual(TEXT("MetaHuman"), SMantleAnimPackSection::RigText(TEXT("metahuman"), TEXT("SK_A")), FString(TEXT("Skeleton: MetaHuman (converted to UEFN)")));
	TestEqual(TEXT("own rig"), SMantleAnimPackSection::RigText(FString(), TEXT("SK_A")), FString(TEXT("Skeleton: Own rig: SK_A")));

	FString Error;
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
	USkeletalMesh* Mannequin = Contract ? FMantleBuiltInMannequin::UEFNMannequin(*Contract, &Error) : nullptr;
	if (!TestNotNull(FString::Printf(TEXT("the UEFN mannequin (%s)"), *Error), Mannequin))
	{
		return false;
	}
	UAnimSequence* Sequence = MakeClip(Mannequin, TEXT("AS_CreatorPackPreview"), TEXT("upperarm_r"));
	TStrongObjectPtr<UAnimSequence> Kept;
	USkeletalMesh* Body = nullptr;
	TestTrue(TEXT("a UEFN clip previews as it is"), FMantleCreatorClips::MakePreview(Sequence, Body, Kept, Error) == Sequence);
	TestTrue(TEXT("on a body of its skeleton"), Body && Body->GetSkeleton() == Sequence->GetSkeleton());

	if (FSlateApplication::IsInitialized())
	{
		TSharedRef<FMantleClipSlotsModel> Model = MakeShared<FMantleClipSlotsModel>();
		Model->PreviewAs = [Mannequin, Sequence](UAnimSequence*, USkeletalMesh*& InOutBody) -> UAnimationAsset*
		{
			InOutBody = Mannequin;
			return Sequence;
		};
		TSharedRef<SMantleClipSlots> Control = SNew(SMantleClipSlots).Model(Model);
		Control->PlayClip(Sequence);
		TestTrue(TEXT("Play shows the body the owner names"), Control->GetPreviewViewport()->GetShownBody() == Mannequin);
		TestTrue(TEXT("and plays what the owner returns"), Control->GetPreviewViewport()->GetAnimation() == Sequence);
	}
	Discard(Sequence);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
