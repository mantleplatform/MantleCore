// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarContract.h"
#include "MantleCosmeticPanel.h"
#include "MantleCustomAvatar.h"
#include "MantleCustomAvatarPublish.h"
#include "MantleTestLocally.h"
#include "Misc/App.h"
#include "MantlePlaceAssetConverter.h"
#include "MantlePreviewClient.h"
#include "MantleSettings.h"
#include "SMantleCustomAvatarSection.h"

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "SMantleClipSlots.h"
#include "MantleCosmeticThumbnail.h"
#include "MantleCosmeticPreviewViewport.h"
#include "Animation/AnimSequence.h"
#include "ReferenceSkeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "UObject/Package.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleCustomAvatarTestPrivate
{
	FMantleAnimClipTrackData TrackAt(const TCHAR* Bone, const TArray<FVector3f>& Translations)
	{
		FMantleAnimClipTrackData Track;
		Track.Bone = Bone;
		Track.Rotations.Add(FQuat4f::Identity);
		Track.Translations = Translations;
		return Track;
	}
}

// The movement set's slots: the plan's table, in numbers, and the loop rule the game and the plugin preview share.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarSlotsTest,
	"Mantle.Editor.CustomAvatar.Slots",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarSlotsTest::RunTest(const FString& Parameters)
{
	int32 Required = 0;
	int32 Capacity = 0;
	int32 Singles = 0;
	int32 Multi = 0;
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		Required += Slot.bRequired ? 1 : 0;
		Capacity += Slot.MaxClips;
		Singles += Slot.MaxClips == 1 ? 1 : 0;
		Multi += Slot.MaxClips > 1 ? 1 : 0;
	}
	TestEqual(TEXT("six required slots"), Required, 6);
	TestEqual(TEXT("21 single-clip slots (6 required and 15 optional)"), Singles, 21);
	TestEqual(TEXT("5 slots that hold several"), Multi, 5);
	TestEqual(TEXT("49 clips fill every slot, leaving 6 of the 55 for extras"), Capacity, 49);
	for (const TCHAR* Name : { TEXT("idle"), TEXT("walk"), TEXT("run"), TEXT("jump"), TEXT("fall"), TEXT("land") })
	{
		const FMantleCustomSlot* Slot = FMantleCustomAvatar::FindSlot(Name);
		TestTrue(FString::Printf(TEXT("%s is required"), Name), Slot && Slot->bRequired && Slot->MaxClips == 1);
	}
	TestEqual(TEXT("hit holds 4"), FMantleCustomAvatar::FindSlot(TEXT("hit"))->MaxClips, 4);
	TestEqual(TEXT("death holds 4"), FMantleCustomAvatar::FindSlot(TEXT("death"))->MaxClips, 4);
	TestEqual(TEXT("fidget holds 4"), FMantleCustomAvatar::FindSlot(TEXT("fidget"))->MaxClips, 4);
	TestEqual(TEXT("attack holds 8"), FMantleCustomAvatar::FindSlot(TEXT("attack"))->MaxClips, 8);
	TestEqual(TEXT("emote holds 8"), FMantleCustomAvatar::FindSlot(TEXT("emote"))->MaxClips, 8);

	// The loop list agreed with the game (mantle status/step1.md): everything else plays once.
	const TSet<FName> Loops = { TEXT("idle"), TEXT("walk"), TEXT("walk_left"), TEXT("walk_right"), TEXT("walk_back"), TEXT("run"), TEXT("sprint"),
		TEXT("crouch_idle"), TEXT("crouch_walk"), TEXT("swim_idle"), TEXT("swim"), TEXT("seated"), TEXT("turn_left"), TEXT("turn_right"), TEXT("fall") };
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		TestEqual(FString::Printf(TEXT("%s loops"), *Slot.Name.ToString()), Slot.bLoops, Loops.Contains(Slot.Name));
	}
	// Speeds mean something only for a move across the floor.
	const TSet<FName> Moving = { TEXT("walk"), TEXT("run"), TEXT("sprint"), TEXT("crouch_walk"), TEXT("swim"), TEXT("walk_left"), TEXT("walk_right"), TEXT("walk_back") };
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		TestEqual(FString::Printf(TEXT("%s moves"), *Slot.Name.ToString()), Slot.bLocomotion, Moving.Contains(Slot.Name));
	}
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		TestEqual(FString::Printf(TEXT("%s is airborne"), *Slot.Name.ToString()), Slot.bAirborne, Slot.Name == TEXT("jump") || Slot.Name == TEXT("fall") || Slot.Name == TEXT("land"));
	}

	TestTrue(TEXT("an extra name"), FMantleCustomAvatar::IsExtraNameValid(TEXT("roar_2")));
	TestFalse(TEXT("an extra is not named like a slot"), FMantleCustomAvatar::IsExtraNameValid(TEXT("idle")));
	TestFalse(TEXT("no capitals"), FMantleCustomAvatar::IsExtraNameValid(TEXT("Roar")));
	TestFalse(TEXT("no spaces"), FMantleCustomAvatar::IsExtraNameValid(TEXT("big roar")));
	TestFalse(TEXT("not empty"), FMantleCustomAvatar::IsExtraNameValid(FString()));
	TestFalse(TEXT("at most 32"), FMantleCustomAvatar::IsExtraNameValid(FString::ChrN(33, TEXT('a'))));
	TestTrue(TEXT("32 is fine"), FMantleCustomAvatar::IsExtraNameValid(FString::ChrN(32, TEXT('a'))));
	TestEqual(TEXT("an animation named as an extra"), FMantleCustomAvatar::ExtraNameFor(TEXT("Anim_SciFi_Beast06_Rage")), FString(TEXT("anim_scifi_beast06_rage")));
	TestEqual(TEXT("cut to 32"), FMantleCustomAvatar::ExtraNameFor(FString::ChrN(40, TEXT('A'))).Len(), 32);
	return true;
}

// Auto-find: an animation's name says its slot (the test beast's own names), and a name that says nothing is no slot's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarGuessSlotTest,
	"Mantle.Editor.CustomAvatar.GuessSlot",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarGuessSlotTest::RunTest(const FString& Parameters)
{
	const TPair<const TCHAR*, const TCHAR*> Cases[] = {
		{ TEXT("Anim_SciFi_Beast06_Idle1"), TEXT("idle") }, { TEXT("Anim_SciFi_Beast06_Idle2"), TEXT("idle") },
		{ TEXT("Anim_SciFi_Beast06_WalkF"), TEXT("walk") }, { TEXT("Anim_SciFi_Beast06_WalkF2"), TEXT("walk") },
		{ TEXT("Anim_SciFi_Beast06_WalkL"), TEXT("walk_left") }, { TEXT("Anim_SciFi_Beast06_WalkR"), TEXT("walk_right") },
		{ TEXT("Anim_SciFi_Beast06_WalkB"), TEXT("walk_back") }, { TEXT("Anim_SciFi_Beast06_Run"), TEXT("run") },
		{ TEXT("Anim_SciFi_Beast06_JumpStart"), TEXT("jump") }, { TEXT("Anim_SciFi_Beast06_JumpLoop"), TEXT("fall") },
		{ TEXT("Anim_SciFi_Beast06_JumpEnd"), TEXT("land") },
		{ TEXT("Anim_SciFi_Beast06_GetHitF"), TEXT("hit") }, { TEXT("Anim_SciFi_Beast06_GetHitL2"), TEXT("hit") },
		{ TEXT("Anim_SciFi_Beast06_Death1"), TEXT("death") }, { TEXT("Anim_SciFi_Beast06_Attack3"), TEXT("attack") },
		{ TEXT("CrouchWalk"), TEXT("crouch_walk") }, { TEXT("crouch_idle"), TEXT("crouch_idle") },
		{ TEXT("TurnLeft"), TEXT("turn_left") }, { TEXT("SwimIdle"), TEXT("swim_idle") }, { TEXT("Swim_Fwd"), TEXT("swim") },
		{ TEXT("Sprint"), TEXT("sprint") }, { TEXT("Fall"), TEXT("fall") }, { TEXT("Land"), TEXT("land") },
		{ TEXT("Fidget_A"), TEXT("fidget") }, { TEXT("Climb"), TEXT("climb") }, { TEXT("Seated"), TEXT("seated") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Case : Cases)
	{
		TestEqual(Case.Key, FMantleCustomAvatar::GuessSlot(Case.Key), FName(Case.Value));
	}
	TestTrue(TEXT("Rage says no slot"), FMantleCustomAvatar::GuessSlot(TEXT("Anim_SciFi_Beast06_Rage")).IsNone());
	TestTrue(TEXT("Turn180 says no side, so no slot"), FMantleCustomAvatar::GuessSlot(TEXT("Anim_SciFi_Beast06_Turn180")).IsNone());
	// Whole words: "Brunette" is not Run, "Hitchhike" is not a hit.
	TestTrue(TEXT("whole words only"), FMantleCustomAvatar::GuessSlot(TEXT("Brunette")).IsNone());
	return true;
}

// The size rule: the creator's height (or its own), then no longer than the box.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarSizeTest,
	"Mantle.Editor.CustomAvatar.Size",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarSizeTest::RunTest(const FString& Parameters)
{
	// The beast: about 232 x 121 x 208 cm. Its own size is kept when it fits the box.
	TestEqual(TEXT("its own size when it fits"), FMantleCustomAvatar::ScaleFor(FVector(232.0, 121.0, 208.0), 0.0), 1.0);
	// Chosen to the standard height 165.6: scaled by height only.
	TestEqual(TEXT("chosen height"), FMantleCustomAvatar::ScaleFor(FVector(232.0, 121.0, 208.0), 165.6), 165.6 / 208.0, 1.0e-9);
	// Longer than the box: shrunk to it.
	TestEqual(TEXT("over the box: shrunk to it"), FMantleCustomAvatar::ScaleFor(FVector(500.0, 100.0, 200.0), 0.0), 0.5, 1.0e-9);
	// A snake 40 cm tall chosen at 40 stays; asked for 200 cm tall it would be 1000 cm long, so the box wins.
	TestEqual(TEXT("a long low creature at its own height"), FMantleCustomAvatar::ScaleFor(FVector(300.0, 20.0, 40.0), 40.0), 250.0 / 300.0, 1.0e-9);
	TestEqual(TEXT("a long low creature made tall: the box wins"), FMantleCustomAvatar::ScaleFor(FVector(300.0, 20.0, 40.0), 200.0), 250.0 / 300.0, 1.0e-9);
	TestEqual(TEXT("bad extents: no scale"), FMantleCustomAvatar::ScaleFor(FVector(0.0, 0.0, 0.0), 100.0), 1.0);
	TestEqual(TEXT("a bad box: no scale change beyond the choice"), FMantleCustomAvatar::ScaleFor(FVector(100.0, 100.0, 100.0), 50.0, 0.0), 1.0);
	return true;
}

// The clip steps on clips built by hand: scale, root travel, the height bone, and the baked height of a jump.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarClipStepsTest,
	"Mantle.Editor.CustomAvatar.ClipSteps",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarClipStepsTest::RunTest(const FString& Parameters)
{
	using namespace MantleCustomAvatarTestPrivate;
	// Scale.
	FMantleAnimClipData Clip;
	Clip.FrameRate = 30.0f;
	Clip.FrameCount = 3;
	Clip.Tracks.Add(TrackAt(TEXT("pelvis"), { FVector3f(0, 0, 100), FVector3f(0, 0, 200), FVector3f(0, 0, 50) }));
	FMantleCustomAvatar::ScaleTranslations(Clip, 0.5);
	TestEqual(TEXT("scaled"), Clip.Tracks[0].Translations[1].Z, 100.0f);
	FMantleCustomAvatar::ScaleTranslations(Clip, 1.0);
	TestEqual(TEXT("scale 1 changes nothing"), Clip.Tracks[0].Translations[1].Z, 100.0f);

	// Root travel: the largest distance across the floor from the first key; height is not travel.
	FMantleAnimClipData Walk;
	Walk.FrameRate = 30.0f;
	Walk.FrameCount = 3;
	Walk.Tracks.Add(TrackAt(TEXT("root"), { FVector3f(0, 0, 0), FVector3f(30, 40, 20), FVector3f(60, 80, 0) }));
	TestEqual(TEXT("travel"), FMantleCustomAvatar::MeasureRootTravelCm(Walk, TEXT("root")), 100.0, 1.0e-6);
	TestEqual(TEXT("another bone has none"), FMantleCustomAvatar::MeasureRootTravelCm(Walk, TEXT("pelvis")), 0.0);
	FMantleAnimClipData InPlace;
	InPlace.Tracks.Add(TrackAt(TEXT("root"), { FVector3f(5, 5, 0) }));
	TestEqual(TEXT("one key: no travel"), FMantleCustomAvatar::MeasureRootTravelCm(InPlace, TEXT("root")), 0.0);

	// The height bone: root, pelvis with most of the bones under it, two IK roots.
	const TArray<int32> Parents = { INDEX_NONE, 0, 1, 2, 3, 1, 5, 0, 0 };
	TestEqual(TEXT("the pelvis carries the height"), FMantleCustomAvatar::HeightBone(Parents), 1);
	const TArray<int32> Hips = { INDEX_NONE, 0, 1, 0, 3, 0, 5 };
	TestEqual(TEXT("no child holds half the skeleton: bone 0 is the hips"), FMantleCustomAvatar::HeightBone(Hips), 0);
	TestEqual(TEXT("no bones"), FMantleCustomAvatar::HeightBone(TArray<int32>()), INDEX_NONE);

	// A jump bakes the pelvis 135 cm up; the standing height stays, a crouch below it stays.
	FMantleAnimClipData Jump;
	Jump.FrameRate = 30.0f;
	Jump.FrameCount = 4;
	Jump.Tracks.Add(TrackAt(TEXT("pelvis"), { FVector3f(1, 2, 100), FVector3f(1, 2, 90), FVector3f(1, 2, 235), FVector3f(1, 2, 101) }));
	const TOptional<double> Mean = FMantleCustomAvatar::MeanUpCm(Jump, TEXT("pelvis"), FVector::UpVector);
	TestTrue(TEXT("mean height read"), Mean.IsSet() && FMath::IsNearlyEqual(Mean.GetValue(), 131.5, 1.0e-6));
	const double Removed = FMantleCustomAvatar::RemoveBakedHeight(Jump, TEXT("pelvis"), FVector::UpVector, 100.0);
	TestEqual(TEXT("the largest rise removed"), Removed, 135.0, 1.0e-4);
	const TArray<FVector3f>& Out = Jump.Tracks[0].Translations;
	TestEqual(TEXT("standing stays"), Out[0].Z, 100.0f);
	TestEqual(TEXT("a crouch stays"), Out[1].Z, 90.0f);
	TestEqual(TEXT("the leap is gone"), Out[2].Z, 100.0f);
	TestEqual(TEXT("a hair above standing comes down to it"), Out[3].Z, 100.0f);
	TestEqual(TEXT("sideways is untouched"), Out[2].X, 1.0f);
	TestEqual(TEXT("a bone with no track: nothing to remove"), FMantleCustomAvatar::RemoveBakedHeight(Jump, TEXT("nothing"), FVector::UpVector, 100.0), 0.0);
	// A hips-rooted rig: the straight drift across the floor goes, the sway stays, the height is untouched.
	FMantleAnimClipData HipsClip;
	HipsClip.FrameRate = 30.0f;
	HipsClip.FrameCount = 5;
	HipsClip.Tracks.Add(TrackAt(TEXT("hips"), { FVector3f(0, 0, 100), FVector3f(20, 5, 101), FVector3f(40, -5, 100), FVector3f(60, 5, 101), FVector3f(80, 0, 100) }));
	TestEqual(TEXT("the drift"), FMantleCustomAvatar::RemoveHorizontalDrift(HipsClip, TEXT("hips"), FVector::UpVector), 80.0, 1.0e-4);
	const TArray<FVector3f>& Swayed = HipsClip.Tracks[0].Translations;
	TestEqual(TEXT("it ends where it began"), Swayed.Last().X, 0.0f, 1.0e-4f);
	TestEqual(TEXT("the sway stays"), Swayed[1].Y, 5.0f, 1.0e-4f);
	TestEqual(TEXT("the height stays"), Swayed[1].Z, 101.0f, 1.0e-4f);
	// Up in another space: a bone keyed with Y up.
	FMantleAnimClipData Sideways;
	Sideways.Tracks.Add(TrackAt(TEXT("hips"), { FVector3f(0, 100, 0), FVector3f(0, 240, 0) }));
	TestEqual(TEXT("up along Y"), FMantleCustomAvatar::RemoveBakedHeight(Sideways, TEXT("hips"), FVector(0, 1, 0), 100.0), 140.0, 1.0e-4);
	TestEqual(TEXT("and it lands on standing"), Sideways.Tracks[0].Translations[1].Y, 100.0f);
	return true;
}

// The set's checks: required slots, counts, extras, and the total.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarSetCheckTest,
	"Mantle.Editor.CustomAvatar.SetChecks",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarSetCheckTest::RunTest(const FString& Parameters)
{
	const FMantleCustomAvatar::FLimits Limits;
	TMap<FName, int32> Set;
	for (const TCHAR* Name : { TEXT("idle"), TEXT("walk"), TEXT("run"), TEXT("jump"), TEXT("fall"), TEXT("land") })
	{
		Set.Add(Name, 1);
	}
	TestEqual(TEXT("the six required are enough"), FMantleCustomAvatar::CheckSet(Set, TArray<FString>(), Limits).Num(), 0);

	TMap<FName, int32> Missing = Set;
	Missing.Remove(TEXT("land"));
	Missing.Remove(TEXT("idle"));
	const TArray<FString> MissingProblems = FMantleCustomAvatar::CheckSet(Missing, TArray<FString>(), Limits);
	TestEqual(TEXT("two required missing"), MissingProblems.Num(), 2);
	TestTrue(TEXT("each is named"), MissingProblems[0].Contains(TEXT("Idle")) && MissingProblems[1].Contains(TEXT("Land")));

	TMap<FName, int32> Over = Set;
	Over.Add(TEXT("hit"), 5);
	Over.Add(TEXT("attack"), 8);
	Over.Add(TEXT("walk"), 2);
	const TArray<FString> OverProblems = FMantleCustomAvatar::CheckSet(Over, TArray<FString>(), Limits);
	TestEqual(TEXT("hit over 4 and walk over 1"), OverProblems.Num(), 2);

	TestEqual(TEXT("a good extra"), FMantleCustomAvatar::CheckSet(Set, { TEXT("roar") }, Limits).Num(), 0);
	TestEqual(TEXT("an extra named like a slot, and a bad one"), FMantleCustomAvatar::CheckSet(Set, { TEXT("run"), TEXT("Bad Name") }, Limits).Num(), 2);
	TestEqual(TEXT("the same extra twice"), FMantleCustomAvatar::CheckSet(Set, { TEXT("roar"), TEXT("roar") }, Limits).Num(), 1);

	// 49 in slots plus 7 extras is 56: one over 55.
	TMap<FName, int32> Full;
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		Full.Add(Slot.Name, Slot.MaxClips);
	}
	TArray<FString> Extras;
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Extras.Add(FString::Printf(TEXT("extra_%d"), Index));
	}
	TestEqual(TEXT("55 clips is the most"), FMantleCustomAvatar::CheckSet(Full, Extras, Limits).Num(), 0);
	Extras.Add(TEXT("extra_6"));
	TestEqual(TEXT("56 is one too many"), FMantleCustomAvatar::CheckSet(Full, Extras, Limits).Num(), 1);
	return true;
}

// The document the library item names: compact JSON in the agreed shape (mantle.customavatar/1).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarDocumentTest,
	"Mantle.Editor.CustomAvatar.Document",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarDocumentTest::RunTest(const FString& Parameters)
{
	FMantleCustomAvatar::FDocument Document;
	Document.MeshId = TEXT("ast_u0000000000000000000000000000mesh");
	Document.MaterialIds = { TEXT("ast_u00000000000000000000000000mat1"), TEXT("ast_u00000000000000000000000000mat2") };
	// Slots are written in the table's order whatever order they came in.
	Document.Clips.Add({ TEXT("run"), { TEXT("ast_run") } });
	Document.Clips.Add({ TEXT("idle"), { TEXT("ast_idle") } });
	Document.Clips.Add({ TEXT("attack"), { TEXT("ast_a1"), TEXT("ast_a2") } });
	Document.Clips.Add({ TEXT("hit"), TArray<FString>() });
	Document.Extras.Add({ TEXT("roar"), TEXT("ast_roar") });
	Document.Speeds.Add(TEXT("run"), 612.34);
	Document.HeadBone = TEXT("head");
	Document.UpperBodyBone = TEXT("spine_01");
	const FString Text = FMantleCustomAvatar::WriteDocument(Document);
	TestFalse(TEXT("compact: no line breaks"), Text.Contains(TEXT("\n")));

	TSharedPtr<FJsonObject> Root;
	TestTrue(TEXT("valid JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid());
	if (!Root.IsValid())
	{
		return false;
	}
	TestEqual(TEXT("format"), Root->GetStringField(TEXT("format")), FString(TEXT("mantle.customavatar/1")));
	TestEqual(TEXT("mesh"), Root->GetStringField(TEXT("mesh")), Document.MeshId);
	TestEqual(TEXT("two materials in slot order"), Root->GetArrayField(TEXT("materials")).Num(), 2);
	TestEqual(TEXT("first material"), Root->GetArrayField(TEXT("materials"))[0]->AsString(), Document.MaterialIds[0]);
	const TSharedPtr<FJsonObject> Clips = Root->GetObjectField(TEXT("clips"));
	TestEqual(TEXT("an empty slot is left out"), Clips->Values.Num(), 3);
	TestEqual(TEXT("attack has two clips"), Clips->GetArrayField(TEXT("attack")).Num(), 2);
	TestEqual(TEXT("idle clip"), Clips->GetArrayField(TEXT("idle"))[0]->AsString(), FString(TEXT("ast_idle")));
	TestTrue(TEXT("idle is written before run"), Text.Find(TEXT("\"idle\"")) < Text.Find(TEXT("\"run\"")));
	TestEqual(TEXT("extra"), Root->GetObjectField(TEXT("extras"))->GetStringField(TEXT("roar")), FString(TEXT("ast_roar")));
	TestEqual(TEXT("speed to a tenth"), Root->GetObjectField(TEXT("speeds"))->GetNumberField(TEXT("run")), 612.3, 1.0e-6);
	TestEqual(TEXT("head bone"), Root->GetStringField(TEXT("headBone")), FString(TEXT("head")));
	TestEqual(TEXT("upper body bone"), Root->GetStringField(TEXT("upperBodyBone")), FString(TEXT("spine_01")));
	TestFalse(TEXT("no eye bone named, none written"), Root->HasField(TEXT("eyeBone")));
	TestFalse(TEXT("no jaw bone named, none written"), Root->HasField(TEXT("jawBone")));

	// Nothing optional: only the format, mesh, materials and clips.
	FMantleCustomAvatar::FDocument Bare;
	Bare.MeshId = TEXT("m");
	Bare.Clips.Add({ TEXT("idle"), { TEXT("i") } });
	TSharedPtr<FJsonObject> BareRoot;
	TestTrue(TEXT("bare document parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FMantleCustomAvatar::WriteDocument(Bare)), BareRoot) && BareRoot.IsValid());
	if (BareRoot.IsValid())
	{
		TestFalse(TEXT("no extras"), BareRoot->HasField(TEXT("extras")));
		TestFalse(TEXT("no speeds"), BareRoot->HasField(TEXT("speeds")));
	}
	return true;
}

// The upload bytes: the document names uploaded ids, and a body, material or clip without one is refused by name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarUploadBytesTest,
	"Mantle.Editor.CustomAvatar.UploadBytes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarUploadBytesTest::RunTest(const FString& Parameters)
{
	FMantlePlaceAssetSet Set;
	FMantleConvertedCustomAvatar Avatar;
	Avatar.Key = TEXT("customavatar:/Game/MantleCustomAvatars/Beast");
	Avatar.Name = TEXT("Beast");
	Avatar.MeshKey = TEXT("skeletalmesh:/Game/Beast");
	Avatar.MaterialKeys = { TEXT("material:/Game/M1") };
	Avatar.SlotClipKeys.Emplace(FName(TEXT("idle")), TArray<FString>{ TEXT("clip:idle") });
	Avatar.SlotClipKeys.Emplace(FName(TEXT("attack")), TArray<FString>{ TEXT("clip:a1"), TEXT("clip:a2") });
	Avatar.ExtraClipKeys.Emplace(TEXT("roar"), TEXT("clip:roar"));
	Avatar.Speeds.Add(TEXT("walk"), 140.0);
	Avatar.UpperBodyBone = TEXT("spine_01");

	TArray<uint8> Bytes;
	FString Error;
	TestFalse(TEXT("no body id yet"), Set.CustomAvatarBytes(Avatar, Bytes, Error));
	TestTrue(TEXT("the body is named"), Error.Contains(TEXT("Beast")) && Error.Contains(TEXT("body")));

	Set.RecordUpload(Avatar.MeshKey, TEXT("ast_u_mesh"), TEXT("h"), 1);
	Error.Reset();
	TestFalse(TEXT("no material id yet"), Set.CustomAvatarBytes(Avatar, Bytes, Error));
	Set.RecordUpload(TEXT("material:/Game/M1"), TEXT("ast_u_mat"), TEXT("h"), 1);
	Set.RecordUpload(TEXT("clip:idle"), TEXT("ast_u_idle"), TEXT("h"), 1);
	Set.RecordUpload(TEXT("clip:a1"), TEXT("ast_u_a1"), TEXT("h"), 1);
	Error.Reset();
	TestFalse(TEXT("one clip missing"), Set.CustomAvatarBytes(Avatar, Bytes, Error));
	TestTrue(TEXT("it says which slot"), Error.Contains(TEXT("attack")));
	Set.RecordUpload(TEXT("clip:a2"), TEXT("ast_u_a2"), TEXT("h"), 1);
	Error.Reset();
	TestFalse(TEXT("the extra is missing"), Set.CustomAvatarBytes(Avatar, Bytes, Error));
	TestTrue(TEXT("it names the extra"), Error.Contains(TEXT("roar")));
	Set.RecordUpload(TEXT("clip:roar"), TEXT("ast_u_roar"), TEXT("h"), 1);
	Error.Reset();
	TestTrue(TEXT("now it is written"), Set.CustomAvatarBytes(Avatar, Bytes, Error));
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString Text(Converted.Length(), Converted.Get());
	TSharedPtr<FJsonObject> Root;
	TestTrue(TEXT("valid JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid());
	if (Root.IsValid())
	{
		TestEqual(TEXT("the body's id"), Root->GetStringField(TEXT("mesh")), FString(TEXT("ast_u_mesh")));
		TestEqual(TEXT("attack, in order"), Root->GetObjectField(TEXT("clips"))->GetArrayField(TEXT("attack"))[1]->AsString(), FString(TEXT("ast_u_a2")));
		TestEqual(TEXT("walk speed"), Root->GetObjectField(TEXT("speeds"))->GetNumberField(TEXT("walk")), 140.0);
	}

	// The upload stage goes in with the set: the stage the cook kind names, after the clips.
	Set.CustomAvatars.Add(Avatar);
	TArray<FMantlePlaceUpload> Uploads;
	TestTrue(TEXT("taken"), Set.TakeUploads(EMantlePlaceUploadStage::CustomAvatar, Uploads, Error));
	TestEqual(TEXT("one upload"), Uploads.Num(), 1);
	if (Uploads.Num() == 1)
	{
		TestEqual(TEXT("its cook kind"), FString(Uploads[0].Options.Kind), FString(TEXT("customavatar")));
		TestFalse(TEXT("with a hash"), Uploads[0].Hash.IsEmpty());
	}
	return true;
}

// The creator's choices are kept on disk: written and read back the same.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarDraftTest,
	"Mantle.Editor.CustomAvatar.Draft",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarDraftTest::RunTest(const FString& Parameters)
{
	FMantleCustomAvatarDraft Draft;
	for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
	{
		FMantleClipSlotDef& Def = Draft.Clips->Slots.AddDefaulted_GetRef();
		Def.Name = Slot.Name;
		Def.MaxClips = Slot.MaxClips;
		Def.bRequired = Slot.bRequired;
	}
	Draft.SizeCm = 150.0;
	Draft.Clips->SetClip(TEXT("idle"), 0, FSoftObjectPath(TEXT("/Game/Beast/Anim_Idle1.Anim_Idle1")));
	Draft.Clips->SetClip(TEXT("attack"), 0, FSoftObjectPath(TEXT("/Game/Beast/Anim_Attack1.Anim_Attack1")));
	Draft.Clips->SetClip(TEXT("attack"), 1, FSoftObjectPath(TEXT("/Game/Beast/Anim_Attack2.Anim_Attack2")));
	Draft.Clips->SetSpeed(TEXT("walk"), 140.0);
	Draft.Extras.Add({ TEXT("roar"), FSoftObjectPath(TEXT("/Game/Beast/Anim_Rage.Anim_Rage")) });
	Draft.UpperBodyBone = TEXT("spine_01");
	Draft.Choice.bPublic = false;

	FMantleCustomAvatarDraft Back;
	TestTrue(TEXT("read back"), Back.FromJson(Draft.ToJson()));
	TestEqual(TEXT("size"), Back.SizeCm, 150.0);
	TestEqual(TEXT("idle"), Back.Clips->NumClips(TEXT("idle")), 1);
	TestEqual(TEXT("attack order"), Back.Clips->Clips.FindRef(TEXT("attack"))[1].ToString(), FString(TEXT("/Game/Beast/Anim_Attack2.Anim_Attack2")));
	TestEqual(TEXT("speed"), Back.Clips->Speeds.FindRef(TEXT("walk")), 140.0);
	TestEqual(TEXT("extras"), Back.Extras.Num(), 1);
	TestEqual(TEXT("extra's name"), Back.Extras[0].Name, FString(TEXT("roar")));
	TestEqual(TEXT("bone"), Back.UpperBodyBone, FName(TEXT("spine_01")));
	TestFalse(TEXT("private"), Back.Choice.bPublic);
	TestFalse(TEXT("the declaration is never kept"), Back.Choice.bRightsDeclared);

	// A slot holds no more clips than its count, and a name that is no slot holds none.
	Draft.Clips->SetClip(TEXT("idle"), 1, FSoftObjectPath(TEXT("/Game/Beast/Anim_Idle2.Anim_Idle2")));
	TestEqual(TEXT("idle holds one"), Draft.Clips->NumClips(TEXT("idle")), 1);
	Draft.Clips->SetClip(TEXT("not_a_slot"), 0, FSoftObjectPath(TEXT("/Game/Beast/Anim_Idle2.Anim_Idle2")));
	TestEqual(TEXT("an unknown slot holds none"), Draft.Clips->NumClips(TEXT("not_a_slot")), 0);
	Draft.Clips->RemoveClip(TEXT("attack"), 0);
	TestEqual(TEXT("a clip removed"), Draft.Clips->NumClips(TEXT("attack")), 1);
	TestEqual(TEXT("five required slots still need a clip"), Draft.Clips->MissingRequired().Num(), 5);

	// An old or broken file is not read.
	FMantleCustomAvatarDraft Broken;
	TestFalse(TEXT("not JSON"), Broken.FromJson(TEXT("nonsense")));
	return true;
}

// The Avatar door offers Custom to every creator and grays it, with why, for a model with no skeleton of its own.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarDoorTest,
	"Mantle.Editor.CustomAvatar.Door",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarDoorTest::RunTest(const FString& Parameters)
{
	using EKind = FMantleAvatarSight::EKind;
	TestTrue(TEXT("Custom is always offered"), FMantleConvertSection::Routes().Contains(EMantleAvatarRoute::Custom));
	TestTrue(TEXT("so the picker shows"), FMantleConvertSection::ShowsRoutePicker());
	TestEqual(TEXT("As is shows only while it is allowed"), FMantleConvertSection::ShowsAsIs(), UMantleSettings::AllowsAsIsAvatars());
	{
		FMantleAsIsAvatarsScope Off(false);
		TestFalse(TEXT("As is hidden"), FMantleConvertSection::ShowsAsIs());
		TestTrue(TEXT("Custom still offered"), FMantleConvertSection::Routes().Contains(EMantleAvatarRoute::Custom));
	}

	FMantleAvatarSight Skeletal;
	Skeletal.Kind = EKind::SkeletalMesh;
	Skeletal.Bones = 71;
	TestEqual(TEXT("a rigged mesh: Custom offered"), FMantleConvertSection::CustomGrayedWhy(Skeletal), FString());
	TestTrue(TEXT("and used"), FMantleConvertSection::DoorRoute(EMantleAvatarRoute::Custom, Skeletal) == EMantleAvatarRoute::Custom);

	FMantleAvatarSight Static;
	Static.Kind = EKind::StaticMesh;
	TestFalse(TEXT("a static mesh: grayed with why"), FMantleConvertSection::CustomGrayedWhy(Static).IsEmpty());
	TestTrue(TEXT("and the door goes to Convert"), FMantleConvertSection::DoorRoute(EMantleAvatarRoute::Custom, Static) == EMantleAvatarRoute::Convert);

	FMantleAvatarSight Weightless = Skeletal;
	Weightless.bUnrigged = true;
	TestFalse(TEXT("a skeleton with no weights: grayed"), FMantleConvertSection::CustomGrayedWhy(Weightless).IsEmpty());

	FMantleAvatarSight Creator;
	Creator.Kind = EKind::CreatorCharacter;
	TestFalse(TEXT("a MetaHuman Creator character: grayed"), FMantleConvertSection::CustomGrayedWhy(Creator).IsEmpty());
	FMantleAvatarSight Blueprint;
	Blueprint.Kind = EKind::Blueprint;
	TestFalse(TEXT("a MetaHuman Blueprint: grayed"), FMantleConvertSection::CustomGrayedWhy(Blueprint).IsEmpty());
	TestEqual(TEXT("nothing picked: not grayed"), FMantleConvertSection::CustomGrayedWhy(FMantleAvatarSight()), FString());

	TestEqual(TEXT("the toolset's spelling"), FString(LexToString(EMantleAvatarRoute::Custom)), FString(TEXT("custom")));
	TestEqual(TEXT("Convert's spelling is unchanged"), FString(LexToString(EMantleAvatarRoute::Convert)), FString(TEXT("convert")));
	TestEqual(TEXT("As is's spelling is unchanged"), FString(LexToString(EMantleAvatarRoute::AsIs)), FString(TEXT("asis")));
	return true;
}

// limits.json: the contract reads a Custom avatar's totals, and keeps its defaults when the file has none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarLimitsTest,
	"Mantle.Editor.CustomAvatar.Limits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarLimitsTest::RunTest(const FString& Parameters)
{
	const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
	if (!TestNotNull(TEXT("the contract loads"), Contract))
	{
		return false;
	}
	const FMantleCustomAvatar::FLimits Limits = FMantleCustomAvatar::FLimits::FromContract(*Contract);
	TestEqual(TEXT("per clip: the place clip's seconds"), Limits.MaxClipSeconds, Contract->PlaceClipMaxSeconds);
	TestEqual(TEXT("per clip: the place clip's bytes"), Limits.MaxClipBytes, Contract->PlaceClipMaxCookedBytes);
	TestEqual(TEXT("the total is the contract's"), Limits.MaxTotalBytes, Contract->CustomAvatarMaxClipTotalBytes);
	TestEqual(TEXT("128 MiB"), Contract->CustomAvatarMaxClipTotalBytes, static_cast<int64>(134217728));
	TestEqual(TEXT("55 clips"), Contract->CustomAvatarMaxClips, 55);
	TestEqual(TEXT("256 bones"), Contract->CustomAvatarMaxBones, 256);
	TestEqual(TEXT("a 250 cm box"), Contract->CustomAvatarMaxBoxCm, 250.0);
	return true;
}

// Test locally: the client is launched with the avatar's name, and the document's key is the one the export looks it up by.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarLaunchTest,
	"Mantle.Editor.CustomAvatar.Launch",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarLaunchTest::RunTest(const FString& Parameters)
{
	FMantlePreviewClientInfo Client;
	const FString Plain = MantlePreviewClient::MakeLaunchArguments(Client, TEXT("C:/Bundle/manifest.json"), TEXT("C:/User"));
	TestFalse(TEXT("no avatar: no argument"), Plain.Contains(TEXT("MantlePreviewCustomAvatar")));
	const FString With = MantlePreviewClient::MakeLaunchArguments(Client, TEXT("C:/Bundle/manifest.json"), TEXT("C:/User"), FString(), TEXT("Beast"));
	TestTrue(TEXT("the avatar's name goes on the command line"), With.Contains(TEXT("-MantlePreviewCustomAvatar=Beast")));
	TestEqual(TEXT("the document's key"), FMantleCustomAvatarPublishSource::KeyFor(TEXT("Beast")), FString(TEXT("customavatar:/Game/MantleCustomAvatars/Beast")));
	const FString Id = FMantlePlaceAssets::ProvisionalId(FMantleCustomAvatarPublishSource::KeyFor(TEXT("Beast")));
	TestTrue(TEXT("its provisional id is an asset id"), Id.StartsWith(TEXT("ast_u")) && Id.Len() == 37);
	TestEqual(TEXT("the same key gives the same id"), Id, FMantlePlaceAssets::ProvisionalId(FMantleCustomAvatarPublishSource::KeyFor(TEXT("Beast"))));
	TestNotEqual(TEXT("another avatar another id"), Id, FMantlePlaceAssets::ProvisionalId(FMantleCustomAvatarPublishSource::KeyFor(TEXT("Wolf"))));
	return true;
}


// The Clips control's preview: a model set on it is on the stage (the body mesh, the camera framed on it) before any clip plays, and
// a clip played goes to the stage. Needs Slate (a normal editor); under -nullrhi without Slate it says so and passes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleClipPreviewTest,
	"Mantle.Editor.CustomAvatar.ClipPreview",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleClipPreviewTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not running here; the preview was not built."));
		return true;
	}
	USkeletalMesh* Body = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("a skeletal mesh to stand in for the body"), Body))
	{
		return false;
	}
	TSharedRef<FMantleClipSlotsModel> Model = MakeShared<FMantleClipSlotsModel>();
	Model->PreviewMesh = Body;
	TSharedRef<SMantleClipSlots> Control = SNew(SMantleClipSlots).Model(Model);
	const TSharedPtr<SMantleCosmeticPreviewViewport> Stage = Control->GetPreviewViewport();
	if (!TestTrue(TEXT("the control has a preview stage"), Stage.IsValid()))
	{
		return false;
	}
	// Built with a model already set: it shows at once.
	TestTrue(TEXT("the stage shows the body mesh"), Stage->GetShownBody() == Body);
	TestEqual(TEXT("the camera was framed on it"), Stage->GetFramedTarget(), Body->GetPathName());
	TestTrue(TEXT("no clip plays yet (reference pose)"), Stage->GetAnimation() == nullptr);

	// A model set later (a new source): the next draw puts it on the stage.
	USkeletalMesh* Other = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	Model->PreviewMesh = nullptr;
	Control->ShowPreviewBody();
	TestTrue(TEXT("with no model the stage keeps what it had"), Stage->GetShownBody() == Body);
	Model->PreviewMesh = Other;
	Control->ShowPreviewBody();
	TestTrue(TEXT("with a model again it shows its body"), Stage->GetShownBody() == Other);

	// The selected clip plays on the stage.
	UAnimSequence* Clip = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
	Clip->SetSkeleton(Body->GetSkeleton());
	Control->Preview(Clip);
	TestTrue(TEXT("the selected clip is on the stage"), Stage->GetAnimation() == Clip);
	return true;
}


// The line over the slots mentions "Slots marked *" only when the table has a slot that needs a clip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleClipSlotsHelpTest,
	"Mantle.Editor.CustomAvatar.ClipSlotsHelp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleClipSlotsHelpTest::RunTest(const FString& Parameters)
{
	for (const EMantleClipConversion Conversion : { EMantleClipConversion::RetargetToUefn, EMantleClipConversion::SampleOnOwnMesh })
	{
		FMantleClipSlotsModel Model;
		Model.Conversion = Conversion;
		FMantleClipSlotDef& Slot = Model.Slots.AddDefaulted_GetRef();
		Slot.Name = TEXT("hold");
		TestFalse(TEXT("no slot required: the line does not speak of marked slots"), SMantleClipSlots::HelpText(Model).ToString().Contains(TEXT("marked *")));
		Model.Slots[0].bRequired = true;
		TestTrue(TEXT("a required slot: the line says what * means"), SMantleClipSlots::HelpText(Model).ToString().Contains(TEXT("Slots marked * need a clip.")));
	}
	return true;
}


// The preview holds the whole body in a view of any shape, and grows for a clip that reaches past the body at rest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleClipPreviewFramingTest,
	"Mantle.Editor.CustomAvatar.ClipPreviewFraming",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleClipPreviewFramingTest::RunTest(const FString& Parameters)
{
	const FBox Body(FVector(-90.0, -20.0, 0.0), FVector(90.0, 20.0, 185.0));
	const FRotator View(-4.0f, -70.0f, 0.0f);
	constexpr float Fov = 45.0f;
	for (const FIntPoint Size : { FIntPoint(870, 180), FIntPoint(260, 300), FIntPoint(300, 300) })
	{
		for (const int32 Constraint : { int32(AspectRatio_MaintainXFOV), int32(AspectRatio_MajorAxisFOV) })
		{
			const float Fit = SMantleCosmeticPreviewViewport::FitFieldOfView(Fov, Size, Constraint, 1.777777f);
			const FVector Camera = FMantleCosmeticThumbnail::FrameCamera(Body, View, Fit, 1.0f);
			// The tangents the engine draws with (FEditorViewportClient::CalcSceneView).
			const double Base = FMath::Tan(FMath::DegreesToRadians(static_cast<double>(Fov)) * 0.5);
			const double Shape = static_cast<double>(Size.X) / Size.Y;
			const bool bMaintainX = Constraint == AspectRatio_MaintainXFOV || Size.X > Size.Y;
			const double Vertical = bMaintainX ? Base / Shape : Base / 1.777777;
			const double Horizontal = bMaintainX ? Base : Vertical * Shape;
			const FRotationMatrix Axes(View);
			bool bInside = true;
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const FVector Point((Corner & 1) ? Body.Max.X : Body.Min.X, (Corner & 2) ? Body.Max.Y : Body.Min.Y, (Corner & 4) ? Body.Max.Z : Body.Min.Z);
				const FVector Offset = Point - Camera;
				const double Depth = Offset | Axes.GetUnitAxis(EAxis::X);
				bInside &= Depth > 0.0 && FMath::Abs(Offset | Axes.GetUnitAxis(EAxis::Y)) <= Depth * Horizontal + 0.1
					&& FMath::Abs(Offset | Axes.GetUnitAxis(EAxis::Z)) <= Depth * Vertical + 0.1;
			}
			TestTrue(FString::Printf(TEXT("head to feet is in view at %dx%d (constraint %d)"), Size.X, Size.Y, Constraint), bInside);
		}
	}
	TestEqual(TEXT("a view not laid out yet keeps its field of view"), SMantleCosmeticPreviewViewport::FitFieldOfView(Fov, FIntPoint::ZeroValue, AspectRatio_MaintainXFOV, 1.0f), Fov);

	const FBox Rest(FVector(-80.0, -5.0, 0.0), FVector(80.0, 5.0, 170.0));
	const FBox Raised(FVector(-30.0, -5.0, 0.0), FVector(30.0, 5.0, 220.0));
	const FBox Grown = SMantleCosmeticPreviewViewport::ClipFrameBox(Body, Rest, Raised);
	TestEqual(TEXT("a hand raised overhead raises the top, with the skin's reach past the bones"), Grown.Max.Z, 235.0);
	TestEqual(TEXT("the body at rest stays inside"), Grown.Min.X, Body.Min.X);
	TestTrue(TEXT("a clip within the body changes nothing"), SMantleCosmeticPreviewViewport::ClipFrameBox(Body, Rest, Rest) == Body);
	TestTrue(TEXT("the preview stands beside the slots only where there is width for both"), SMantleClipSlots::IsWideEnough(870.0f) && !SMantleClipSlots::IsWideEnough(400.0f));
	return true;
}


// A publish or Test locally where materials cannot be read (no renderer) is refused in plain words instead of uploading white.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCustomAvatarRendererTest,
	"Mantle.Editor.CustomAvatar.RendererRefusal",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarRendererTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("with a renderer nothing is refused"), FMantleCustomAvatarInput::RendererProblem(true), FString());
	const FString Refusal = FMantleCustomAvatarInput::RendererProblem(false);
	TestEqual(TEXT("without one the message says what to do"), Refusal, FString(TEXT("Materials can't be read without a renderer; publish from a normal editor.")));
	TestEqual(TEXT("a sound material is not refused"), FMantleCustomAvatarInput::MaterialProblemFor(TEXT("Mat_Armor"), 2, false), FString());
	TestEqual(TEXT("a material that did not compile is named with its section"), FMantleCustomAvatarInput::MaterialProblemFor(TEXT("Mat_Armor"), 2, true),
		FString(TEXT("Material Mat_Armor on section 2 didn't compile; fix it in the editor and publish again.")));
	TestEqual(TEXT("no body, no material problem"), FMantleCustomAvatarInput().MaterialProblem(), FString());
	if (GUsingNullRHI || !FApp::CanEverRender())
	{
		// This run has no renderer: the real entry points refuse before looking at anything else.
		FString Error;
		FMantleVehicleLibraryChoice Choice;
		Choice.bPublic = false;
		TestFalse(TEXT("Publish refuses"), FMantleCustomAvatarPublish::Get().Start(FMantleCustomAvatarInput(), Choice, Error));
		TestEqual(TEXT("with that message"), Error, Refusal);
		FString Notice;
		TestFalse(TEXT("Test locally refuses"), FMantleTestLocally::Get().RunWithCustomAvatar(FMantleCustomAvatarInput(), Error, Notice));
		TestEqual(TEXT("with that message too"), Error, Refusal);
	}
	return true;
}


// A typed impact time reaches the clip's markers: it replaces the clip's own impact notify, is clamped to the clip's length, and the
// model keeps the number with its clip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleImpactMarkerTest,
	"Mantle.Editor.CustomAvatar.ImpactMarker",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleImpactMarkerTest::RunTest(const FString& Parameters)
{
	FMantleAnimClipData Clip;
	Clip.FrameRate = 30.0f;
	Clip.FrameCount = 31; // one second
	FMantleAnimClipEventData& Footstep = Clip.Events.AddDefaulted_GetRef();
	Footstep.Name = TEXT("footstep_l");
	Footstep.TimeSeconds = 0.1f;
	FMantleAnimClipEventData& Old = Clip.Events.AddDefaulted_GetRef();
	Old.Name = TEXT("impact");
	Old.TimeSeconds = 0.2f;

	TArray<FString> Dropped;
	const TArray<TPair<FString, float>> Typed = { TPair<FString, float>(TEXT("impact"), 0.5f), TPair<FString, float>(TEXT("boom"), 0.3f) };
	FMantleCustomAvatar::ApplyExtraMarkers(Clip, Typed, Dropped);
	int32 Impacts = 0;
	float ImpactTime = -1.0f;
	for (const FMantleAnimClipEventData& Event : Clip.Events)
	{
		if (Event.Name == TEXT("impact"))
		{
			++Impacts;
			ImpactTime = Event.TimeSeconds;
		}
	}
	TestEqual(TEXT("one impact marker"), Impacts, 1);
	TestTrue(TEXT("at the typed time"), FMath::IsNearlyEqual(ImpactTime, 0.5f));
	TestEqual(TEXT("the footstep stays"), Clip.Events.Num(), 2);
	TestTrue(TEXT("a name that is not a marker is dropped"), Dropped.Contains(TEXT("boom")));

	FMantleAnimClipData Short;
	Short.FrameRate = 30.0f;
	Short.FrameCount = 16; // half a second
	TArray<FString> NoDrops;
	FMantleCustomAvatar::ApplyExtraMarkers(Short, { TPair<FString, float>(TEXT("impact"), 9.0f) }, NoDrops);
	if (TestEqual(TEXT("an impact on a clip with none"), Short.Events.Num(), 1))
	{
		TestTrue(TEXT("is clamped to the clip's length"), FMath::IsNearlyEqual(Short.Events[0].TimeSeconds, static_cast<float>(Short.DurationSeconds())));
	}

	FMantleClipSlotsModel Model;
	const FSoftObjectPath Path(TEXT("/Game/Test/Anim_Attack.Anim_Attack"));
	TestFalse(TEXT("no number typed, no notify: nothing"), Model.ImpactOf(Path).IsSet());
	Model.SetImpact(Path, 0.42);
	TestTrue(TEXT("a typed number is kept with its clip"), Model.ImpactOf(Path).IsSet() && FMath::IsNearlyEqual(Model.ImpactOf(Path).GetValue(), 0.42));
	Model.SetImpact(Path, TOptional<double>());
	TestFalse(TEXT("cleared"), Model.ImpactOf(Path).IsSet());
	return true;
}


// The default for an attack's impact: a notify or curve named like a blow wins; else the frame the fastest end bone peaks; else 40%.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleImpactDefaultTest,
	"Mantle.Editor.CustomAvatar.ImpactDefault",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleImpactDefaultTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("hit matches"), FMantleCustomAvatar::IsImpactName(TEXT("Hit")));
	TestTrue(TEXT("a name containing impact matches, in any case"), FMantleCustomAvatar::IsImpactName(TEXT("AN_ImPacT_Frame")));
	TestTrue(TEXT("damage matches"), FMantleCustomAvatar::IsImpactName(TEXT("ApplyDamage")));
	TestTrue(TEXT("strike matches"), FMantleCustomAvatar::IsImpactName(TEXT("Strike_Start")));
	TestTrue(TEXT("attack_hit matches"), FMantleCustomAvatar::IsImpactName(TEXT("attack_hit_r")));
	TestFalse(TEXT("a footstep is not an impact"), FMantleCustomAvatar::IsImpactName(TEXT("Footstep_L")));

	// A notify named like a blow gives the time, with its name as the source.
	UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
	FAnimNotifyEvent& Notify = Sequence->Notifies.AddDefaulted_GetRef();
	Notify.NotifyName = FName(TEXT("Hit"));
	Notify.SetTime(0.5f);
	const TOptional<FMantleCustomAvatar::FImpactFound> Said = FMantleCustomAvatar::FindImpactIn(*Sequence);
	if (TestTrue(TEXT("a Hit notify is found"), Said.IsSet()))
	{
		TestTrue(TEXT("at its time"), FMath::IsNearlyEqual(Said->Seconds, 0.5, 1.0e-4));
		TestEqual(TEXT("and says where it came from"), Said->Source, FString(TEXT("from notify Hit")));
	}

	// A synthetic swing: root, an arm, a hand 50 cm out; the arm sits still, then jumps 90 degrees at frame 20.
	FReferenceSkeleton Reference;
	{
		FReferenceSkeletonModifier Modifier(Reference, nullptr);
		FMeshBoneInfo Root;
		Root.Name = FName(TEXT("root"));
		Root.ParentIndex = INDEX_NONE;
		Modifier.Add(Root, FTransform::Identity);
		FMeshBoneInfo Arm;
		Arm.Name = FName(TEXT("arm_r"));
		Arm.ParentIndex = 0;
		Modifier.Add(Arm, FTransform::Identity);
		FMeshBoneInfo Hand;
		Hand.Name = FName(TEXT("hand_r"));
		Hand.ParentIndex = 1;
		Modifier.Add(Hand, FTransform(FVector(50.0, 0.0, 0.0)));
	}
	FMantleAnimClipData Clip;
	Clip.FrameRate = 30.0f;
	Clip.FrameCount = 31;
	FMantleAnimClipTrackData& ArmTrack = Clip.Tracks.AddDefaulted_GetRef();
	ArmTrack.Bone = FName(TEXT("arm_r"));
	for (int32 Frame = 0; Frame < Clip.FrameCount; ++Frame)
	{
		const FQuat Rotation(FVector::UpVector, Frame < 20 ? 0.0 : UE_HALF_PI);
		ArmTrack.Rotations.Add(FQuat4f(static_cast<float>(Rotation.X), static_cast<float>(Rotation.Y), static_cast<float>(Rotation.Z), static_cast<float>(Rotation.W)));
	}
	const TOptional<double> Swing = FMantleCustomAvatar::FastestSwingSeconds(Clip, Reference);
	if (TestTrue(TEXT("the swing is found"), Swing.IsSet()))
	{
		TestTrue(TEXT("at the frame the hand jumps"), FMath::IsNearlyEqual(Swing.GetValue(), 20.0 / 30.0, 1.0e-4));
	}

	// With nothing to find (a clip that says nothing, a body that does not move), the default is 40% of its length.
	UAnimSequence* Quiet = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
	FMantleAnimClipData Still;
	Still.FrameRate = 30.0f;
	Still.FrameCount = 31;
	const FMantleCustomAvatar::FImpactFound Fallback = FMantleCustomAvatar::AutoImpact(*Quiet, Still, Reference);
	TestTrue(TEXT("40% of the clip's length"), FMath::IsNearlyEqual(Fallback.Seconds, 0.4 * Still.DurationSeconds(), 1.0e-4));
	TestEqual(TEXT("with its source"), Fallback.Source, FString(TEXT("auto: 40%")));
	return true;
}

#endif
