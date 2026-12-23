// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAnimClip.h"
#include "MantleAvatarCheck.h"
#include "MantleCustomAvatar.h"
#include "MantleSkeletonHash.h"
#include "MantleSlotClipAnimInstance.h"

#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// #326 step 4: the Custom avatar's pure rules (capsule fit, slot fallbacks and looping, the locomotion choice, the document and the
// server's facts), the place clip markers, and the one clip player's timing. No world needed.

namespace MantleCustomAvatarTestPrivate
{
	TSharedPtr<FJsonObject> Parse(const FString& Json)
	{
		TSharedPtr<FJsonObject> Root;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root);
		return Root;
	}

	const TCHAR* const FactsJson = TEXT("{\"route\":\"custom\",\"document\":\"ast_u00000000000000000000000000000001\",\"mesh\":\"ast_u00000000000000000000000000000002\","
		"\"skeleton\":\"abc\",\"min\":[-60,-150,-5],\"max\":[60,150,195],\"bones\":[\"root\"],"
		"\"slots\":{\"idle\":[{\"asset\":\"ast_u00000000000000000000000000000003\",\"durationSeconds\":2.0}],"
		"\"walk\":[{\"asset\":\"ast_u00000000000000000000000000000004\",\"durationSeconds\":1.0,\"markers\":[{\"name\":\"footstep_r\",\"time\":0.6},{\"name\":\"footstep_l\",\"time\":0.1}]}],"
		"\"attack\":[{\"asset\":\"ast_u00000000000000000000000000000005\",\"durationSeconds\":1.5,\"markers\":[{\"name\":\"impact\",\"time\":0.7}]}]},"
		"\"extras\":{\"roar\":{\"asset\":\"ast_u00000000000000000000000000000006\",\"durationSeconds\":3.0}},\"speeds\":{\"walk\":150,\"run\":420},\"upperBodyBone\":\"spine_01\"}");

	FMantleAnimClip PlaceClip(const TArray<FMantleAnimClipEvent>& Events)
	{
		FMantleAnimClip Clip;
		Clip.FrameRate = 30.0f;
		Clip.FrameCount = 31;
		FMantleAnimClipTrack Track;
		Track.Bone = FName(TEXT("root"));
		Track.Rotations.Add(FQuat4f::Identity);
		Clip.Tracks.Add(Track);
		Clip.SkeletonBoneNames = { FName(TEXT("root")) };
		Clip.SkeletonBoneParents = { INDEX_NONE };
		Clip.SkeletonHash = FMantleSkeletonHash::Compute(Clip.SkeletonBoneNames, Clip.SkeletonBoneParents);
		Clip.Events = Events;
		return Clip;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCustomAvatarCapsuleTest, "Mantle.CustomAvatar.CapsuleFit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarCapsuleTest::RunTest(const FString& Parameters)
{
	// A long creature: 120 wide, 300 long, 200 tall. Half-height 100; the narrower side 120 gives radius 60.
	const FMantleCustomCapsule Beast = FMantleCustomCapsule::Fit(FVector3f(-60.0f, -150.0f, -5.0f), FVector3f(60.0f, 150.0f, 195.0f), 88.0f);
	TestTrue(TEXT("valid"), Beast.IsValid());
	TestEqual(TEXT("half height is half the height"), Beast.HalfHeight, 100.0f);
	TestEqual(TEXT("radius is half the narrower side"), Beast.Radius, 60.0f);
	// Feet (the lowest point, -5) land on the capsule's floor: the body sits 88 - 100 + 5 under the driver's origin.
	TestEqual(TEXT("the body's height offset"), Beast.BodyOffsetZ, -7.0f);

	// A flat disc: radius capped at the half-height.
	const FMantleCustomCapsule Flat = FMantleCustomCapsule::Fit(FVector3f(-200.0f, -200.0f, 0.0f), FVector3f(200.0f, 200.0f, 60.0f), 88.0f);
	TestEqual(TEXT("a wide flat body: the radius is capped at the half-height"), Flat.Radius, Flat.HalfHeight);

	// A tiny creature: both floored at 15 cm.
	const FMantleCustomCapsule Tiny = FMantleCustomCapsule::Fit(FVector3f(-2.0f, -2.0f, 0.0f), FVector3f(2.0f, 2.0f, 6.0f), 88.0f);
	TestEqual(TEXT("floor on the half-height"), Tiny.HalfHeight, 15.0f);
	TestEqual(TEXT("floor on the radius"), Tiny.Radius, 15.0f);
	TestEqual(TEXT("a step is never taller than the creature's half-height"), Tiny.ClampStepHeight(45.0f), 15.0f);

	TestFalse(TEXT("empty bounds have no capsule"), FMantleCustomCapsule::Fit(FVector3f::ZeroVector, FVector3f::ZeroVector, 88.0f).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCustomAvatarSlotsTest, "Mantle.CustomAvatar.SlotsAndLocomotion",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarSlotsTest::RunTest(const FString& Parameters)
{
	using FSlots = FMantleCustomAvatarSlots;
	TestTrue(TEXT("walk loops"), FSlots::Loops(FName(TEXT("walk"))));
	TestTrue(TEXT("fall loops"), FSlots::Loops(FName(TEXT("fall"))));
	TestFalse(TEXT("jump plays once"), FSlots::Loops(FName(TEXT("jump"))));
	TestFalse(TEXT("death plays once"), FSlots::Loops(FName(TEXT("death"))));
	TestFalse(TEXT("an extra plays once"), FSlots::Loops(FName(TEXT("roar"))));
	TestTrue(TEXT("sprint falls back to run"), (FSlots::FallbackOf(FName(TEXT("sprint")))) == FName(TEXT("run")));
	TestTrue(TEXT("crouch_walk falls back to walk"), (FSlots::FallbackOf(FName(TEXT("crouch_walk")))) == FName(TEXT("walk")));
	TestTrue(TEXT("seated falls back to idle"), (FSlots::FallbackOf(FName(TEXT("seated")))) == FName(TEXT("idle")));
	TestTrue(TEXT("hit has no fallback"), FSlots::FallbackOf(FName(TEXT("hit"))).IsNone());

	int32 Index = 0;
	TestTrue(TEXT("attack:2 names the slot"), (FSlots::SplitIndex(TEXT("attack:2"), Index)) == FName(TEXT("attack")));
	TestEqual(TEXT("and its index"), Index, 2);
	TestTrue(TEXT("a plain name has no index"), (FSlots::SplitIndex(TEXT("roar"), Index)) == FName(TEXT("roar")));
	TestEqual(TEXT("no index"), Index, static_cast<int32>(INDEX_NONE));

	// A creature with only the six required slots.
	const TSet<FName> Has = { FName(TEXT("idle")), FName(TEXT("walk")), FName(TEXT("run")), FName(TEXT("jump")), FName(TEXT("fall")), FName(TEXT("land")) };
	const auto HasSlot = [&Has](const FName Slot) { return Has.Contains(Slot); };
	FMantleCustomLocomotion Loc;
	Loc.bPlayer = true;
	TestTrue(TEXT("standing still idles"), (Loc.ChooseSlot(HasSlot, 0.0f, 0.0f)) == FName(TEXT("idle")));
	Loc.Speed = 150.0f;
	TestTrue(TEXT("a walking pace walks"), (Loc.ChooseSlot(HasSlot, 0.0f, 0.0f)) == FName(TEXT("walk")));
	Loc.Speed = 300.0f;
	TestTrue(TEXT("with no measured speeds, above 275 runs"), (Loc.ChooseSlot(HasSlot, 0.0f, 0.0f)) == FName(TEXT("run")));
	Loc.Speed = 280.0f;
	TestTrue(TEXT("with measured speeds, the midpoint of walk 150 and run 420 is 285: still a walk"), (Loc.ChooseSlot(HasSlot, 150.0f, 420.0f)) == FName(TEXT("walk")));
	Loc.Speed = 290.0f;
	TestTrue(TEXT("past the midpoint runs"), (Loc.ChooseSlot(HasSlot, 150.0f, 420.0f)) == FName(TEXT("run")));
	Loc.bSprinting = true;
	Loc.Speed = 500.0f;
	TestTrue(TEXT("a sprint with no sprint clip runs"), (Loc.ChooseSlot(HasSlot, 150.0f, 420.0f)) == FName(TEXT("run")));
	Loc.bSprinting = false;
	Loc.Speed = 150.0f;
	Loc.DirectionDegrees = 90.0f;
	TestTrue(TEXT("sideways with no strafe clip walks"), (Loc.ChooseSlot(HasSlot, 0.0f, 0.0f)) == FName(TEXT("walk")));
	Loc.bCrouched = true;
	TestTrue(TEXT("crouched with no crouch clips walks"), (Loc.ChooseSlot(HasSlot, 0.0f, 0.0f)) == FName(TEXT("walk")));
	Loc.bCrouched = false;
	Loc.bFalling = true;
	TestTrue(TEXT("in the air falls"), (Loc.ChooseSlot(HasSlot, 0.0f, 0.0f)) == FName(TEXT("fall")));
	Loc.bFalling = false;
	Loc.bSeated = true;
	TestTrue(TEXT("seated with no seated clip idles"), (Loc.ChooseSlot(HasSlot, 0.0f, 0.0f)) == FName(TEXT("idle")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCustomAvatarFactsTest, "Mantle.CustomAvatar.FactsAndDocument",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarFactsTest::RunTest(const FString& Parameters)
{
	using namespace MantleCustomAvatarTestPrivate;
	FMantleCustomAvatarFacts Facts;
	FString Error;
	const TSharedPtr<FJsonObject> Root = Parse(FactsJson);
	if (!TestTrue(TEXT("the facts parse"), Root.IsValid() && FMantleCustomAvatarFacts::FromJson(*Root, Facts, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("the capsule comes from the bounds"), Facts.Capsule(88.0f).HalfHeight, 100.0f);
	const FMantleCustomClipFact* Walk = Facts.Find(TEXT("walk"));
	if (TestNotNull(TEXT("walk"), Walk))
	{
		TestEqual(TEXT("walk is a second long"), Walk->DurationSeconds, 1.0f);
		TestTrue(TEXT("markers are sorted by time: the left foot first"), (Walk->Markers[0].Key) == FName(TEXT("footstep_l")));
		TestEqual(TEXT("a marker's time"), Walk->MarkerTime(FName(TEXT("footstep_r"))), 0.6f);
		TestTrue(TEXT("no such marker"), Walk->MarkerTime(FName(TEXT("impact"))) < 0.0f);
	}
	FName Slot;
	const FMantleCustomClipFact* Sprint = Facts.Find(TEXT("sprint"), &Slot);
	TestTrue(TEXT("a missing sprint falls back, to run, which this avatar lacks, so nothing"), Sprint == nullptr);
	const FMantleCustomClipFact* Crouch = Facts.Find(TEXT("crouch_walk"), &Slot);
	TestTrue(TEXT("crouch_walk falls back to walk"), Crouch && Slot == FName(TEXT("walk")));
	TestNotNull(TEXT("an extra by name"), Facts.Find(TEXT("roar")));
	const FMantleCustomClipFact* Attack = Facts.Find(TEXT("attack:0"));
	TestTrue(TEXT("attack:0 is the first attack"), Attack && FMath::IsNearlyEqual(Attack->MarkerTime(FName(TEXT("impact"))), 0.7f));
	TestEqual(TEXT("the speeds"), Facts.Speeds.FindRef(FName(TEXT("run"))), 420.0f);
	TestTrue(TEXT("the upper body bone"), (Facts.UpperBodyBone) == FName(TEXT("spine_01")));

	// A facts document with no bounds is refused.
	FMantleCustomAvatarFacts Bad;
	const TSharedPtr<FJsonObject> NoBounds = Parse(TEXT("{\"route\":\"custom\",\"document\":\"d\",\"mesh\":\"m\",\"min\":[0,0,0],\"max\":[0,0,0],\"slots\":{}}"));
	TestFalse(TEXT("empty bounds are refused"), FMantleCustomAvatarFacts::FromJson(*NoBounds, Bad, Error));

	// The document.
	FMantleCustomAvatarDoc Doc;
	const FString DocJson = TEXT("{\"format\":\"mantle.customavatar/1\",\"mesh\":\"ast_u00000000000000000000000000000002\",\"materials\":[\"ast_u00000000000000000000000000000007\"],"
		"\"clips\":{\"idle\":[\"ast_u00000000000000000000000000000003\"],\"walk\":[\"ast_u00000000000000000000000000000004\"],\"run\":[\"ast_u00000000000000000000000000000004\"],"
		"\"jump\":[\"ast_u00000000000000000000000000000008\"],\"fall\":[\"ast_u00000000000000000000000000000008\"],\"land\":[\"ast_u00000000000000000000000000000008\"]},"
		"\"extras\":{\"roar\":\"ast_u00000000000000000000000000000006\"},\"speeds\":{\"walk\":150.5},\"upperBodyBone\":\"spine_01\"}");
	FTCHARToUTF8 Utf8(*DocJson);
	TestTrue(TEXT("the document reads"), FMantleCustomAvatarDoc::Read(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), Doc, Error));
	TestEqual(TEXT("six distinct ids plus the body and material and the extra"), Doc.NamedIds().Num(), 6);
	TestEqual(TEXT("speed"), Doc.Speeds.FindRef(FName(TEXT("walk"))), 150.5f);
	TestTrue(TEXT("bone"), (Doc.UpperBodyBone) == FName(TEXT("spine_01")));
	const FString MissingRun = DocJson.Replace(TEXT("\"run\":[\"ast_u00000000000000000000000000000004\"],"), TEXT(""));
	FTCHARToUTF8 Utf8Missing(*MissingRun);
	TestFalse(TEXT("a required slot missing is refused"), FMantleCustomAvatarDoc::Read(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Utf8Missing.Get()), Utf8Missing.Length()), Doc, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleCustomAvatarClipTest, "Mantle.CustomAvatar.ClipMarkersAndPlayer",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCustomAvatarClipTest::RunTest(const FString& Parameters)
{
	using namespace MantleCustomAvatarTestPrivate;
	FString Error;
	// Markers on a place clip: the four names are fine.
	FMantleAnimClipEvent Step;
	Step.Name = FName(TEXT("footstep_l"));
	Step.Time = 0.5f;
	FMantleAnimClip WithMarker = PlaceClip({ Step });
	TestTrue(TEXT("a place clip may carry a footstep marker"), WithMarker.Validate(Error));
	FMantleAnimClipEvent Odd;
	Odd.Name = FName(TEXT("explode"));
	Odd.Time = 0.5f;
	FMantleAnimClip WithOdd = PlaceClip({ Odd });
	TestFalse(TEXT("an unknown marker is refused"), WithOdd.Validate(Error));
	TArray<FMantleAnimClipEvent> TooMany;
	for (int32 Index = 0; Index < 65; ++Index)
	{
		FMantleAnimClipEvent Event;
		Event.Name = FName(TEXT("impact"));
		Event.Time = 0.01f * Index;
		TooMany.Add(Event);
	}
	FMantleAnimClip WithTooMany = PlaceClip(TooMany);
	TestFalse(TEXT("more than 64 markers are refused"), WithTooMany.Validate(Error));

	// The player's timing: a one-second loop started at server time 10 is at 0.25 s at 10.25 and wraps; a one-shot holds its last frame.
	const TSharedPtr<const FMantleAnimClip> Clip = MakeShared<FMantleAnimClip>(PlaceClip({}));
	FMantleSlotClipPlay Loop;
	Loop.Clip = Clip;
	Loop.bLoop = true;
	Loop.StartServerSeconds = 10.0;
	TestTrue(TEXT("a looping clip at 0.25 s"), FMath::IsNearlyEqual(Loop.TimeAt(10.25), 0.25f, 1.0e-4f));
	TestTrue(TEXT("wraps after its length (the clip is 1 s)"), FMath::IsNearlyEqual(Loop.TimeAt(11.25), 0.25f, 1.0e-4f));
	Loop.Rate = 2.0;
	TestTrue(TEXT("twice the rate"), FMath::IsNearlyEqual(Loop.TimeAt(10.25), 0.5f, 1.0e-4f));
	Loop.Rate = 1.0;
	Loop.StartOffset = 0.5;
	TestTrue(TEXT("a late joiner starts in phase from the offset"), FMath::IsNearlyEqual(Loop.TimeAt(10.25), 0.75f, 1.0e-4f));
	Loop.StartOffset = 0.0;
	Loop.LoopStart = 0.4f;
	TestTrue(TEXT("after the first pass a loop returns to loop_start (1.25 s: 0.4 + 0.25 into the 0.6 s tail)"), FMath::IsNearlyEqual(Loop.TimeAt(11.25), 0.65f, 1.0e-4f));
	TestTrue(TEXT("a wrap fires an event after loop_start"), MantleClipEventCrossed(0.5f, 0.9f, 0.6f, 0.4f));
	TestFalse(TEXT("and not one before it, which the loop never plays again"), MantleClipEventCrossed(0.2f, 0.9f, 0.6f, 0.4f));
	TestTrue(TEXT("with no loop_start a wrap covers the start"), MantleClipEventCrossed(0.2f, 0.9f, 0.6f, -1.0f));
	FMantleSlotClipPlay Once = Loop;
	Once.bLoop = false;
	TestTrue(TEXT("a one-shot holds its last frame"), FMath::IsNearlyEqual(Once.TimeAt(20.0), 1.0f, 1.0e-4f));
	TestFalse(TEXT("not ended yet"), Once.HasEnded(10.5));
	TestTrue(TEXT("ended after its length"), Once.HasEnded(11.5));
	TestFalse(TEXT("a loop never ends"), Loop.HasEnded(100.0));
	// A clock behind the start (negative elapsed time) holds the first frame, never the loop's end.
	Loop.StartOffset = 0.3;
	Once.StartOffset = 0.3;
	TestTrue(TEXT("a looping clip before its start holds StartOffset"), FMath::IsNearlyEqual(Loop.TimeAt(9.9), 0.3f, 1.0e-4f));
	TestTrue(TEXT("a one-shot before its start holds StartOffset"), FMath::IsNearlyEqual(Once.TimeAt(9.9), 0.3f, 1.0e-4f));
	Loop.StartOffset = 0.0;
	Once.StartOffset = 0.0;
	TestTrue(TEXT("a looping clip before its start holds the first frame"), FMath::IsNearlyEqual(Loop.TimeAt(9.5), 0.0f, 1.0e-4f));
	TestTrue(TEXT("a one-shot before its start holds the first frame"), FMath::IsNearlyEqual(Once.TimeAt(9.5), 0.0f, 1.0e-4f));

	// A new clip or overlay that comes in while one is still fading goes from the pose on show, not from the outgoing clip at full weight.
	UMantleSlotClipAnimInstance* Anim = NewObject<UMantleSlotClipAnimInstance>(NewObject<USkeletalMeshComponent>());
	const FMantleSlotClipPlay Play = MakeSlotClipPlay(Clip, FName(TEXT("idle")), 0.0, 1.0);
	Anim->PlayBase(Play, true);
	Anim->PlayBase(Play, true);
	TestFalse(TEXT("a fade from a whole clip needs no held pose"), Anim->IsBaseFadingFromHeld());
	Anim->PlayBase(Play, true);
	TestTrue(TEXT("one that starts mid-fade goes from the held pose"), Anim->IsBaseFadingFromHeld());
	TestEqual(TEXT("which is asked for once"), Anim->GetBaseHoldSerial(), 1u);
	Anim->PlayOverlay(Play, FName(TEXT("spine_01")));
	TestEqual(TEXT("a first overlay fades in by its weight"), Anim->GetOverlayHoldSerial(), 0u);
	Anim->PlayOverlay(Play, FName(TEXT("spine_01")));
	TestTrue(TEXT("a second over it fades from the pose on show"), Anim->GetOverlayHoldSerial() == 1u && Anim->GetOverlayHeldAlpha() == 0.0f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
