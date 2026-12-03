// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAnimClip.h"
#include "MantleCustomAvatar.h"
#include "MantleCustomAvatarLibrary.h"
#include "MantleNPCClipSets.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// #326 step 7: Mantle's own NPC clip sets (Content/Avatars/NPC/ClipSets) read from disk the way a staged build reads them: every skeleton's
// set decodes, has the slots the one clip player needs, times each attack's impact, and a server's facts carry lengths and marker
// times without keeping a clip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMantleNPCClipSetsTest, "Mantle.NPC.ClipSets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter)

bool FMantleNPCClipSetsTest::RunTest(const FString& Parameters)
{
	FMantleNPCClipSets::Reset();
	const TCHAR* const Skeletons[] = {TEXT("metahuman"), TEXT("ue5mannequin"), TEXT("ue4mannequin"), TEXT("uefnmannequin")};
	struct FWanted { const TCHAR* Slot; int32 Count; };
	const FWanted Wanted[] = {{TEXT("idle"), 1}, {TEXT("walk"), 1}, {TEXT("run"), 1}, {TEXT("turn_left"), 1}, {TEXT("turn_right"), 1},
		{TEXT("attack"), 3}, {TEXT("hit"), 3}, {TEXT("death"), 2}};
	for (const TCHAR* Skeleton : Skeletons)
	{
		const FString Id(Skeleton);
		TestTrue(FString::Printf(TEXT("%s has a clip set"), Skeleton), FMantleNPCClipSets::Has(Id));
		const TSharedPtr<const FMantleLoadedCustomAvatar> Set = FMantleNPCClipSets::Clips(Id);
		if (!TestTrue(FString::Printf(TEXT("%s's set reads"), Skeleton), Set.IsValid()))
		{
			continue;
		}
		for (const FWanted& Want : Wanted)
		{
			const TArray<TSharedPtr<const FMantleAnimClip>>* Clips = Set->Slots.Find(FName(Want.Slot));
			TestTrue(FString::Printf(TEXT("%s has %d %s clips"), Skeleton, Want.Count, Want.Slot), Clips && Clips->Num() >= Want.Count);
		}
		TestTrue(FString::Printf(TEXT("%s has a walk speed"), Skeleton), Set->Doc.Speeds.FindRef(FName(TEXT("walk"))) > 0.0f);
		TestTrue(FString::Printf(TEXT("%s has a run speed"), Skeleton), Set->Doc.Speeds.FindRef(FName(TEXT("run"))) > 0.0f);
		TestTrue(FString::Printf(TEXT("%s falls back from a missing slot (sprint -> run)"), Skeleton), Set->FindClip(TEXT("sprint")).IsValid());

		// A server's facts: every attack has an impact time inside its length, and the lengths are the clips' own.
		const TSharedPtr<const FMantleCustomAvatarFacts> Facts = FMantleNPCClipSets::Facts(Id);
		if (!TestTrue(FString::Printf(TEXT("%s's facts read"), Skeleton), Facts.IsValid()))
		{
			continue;
		}
		TestEqual(FString::Printf(TEXT("%s facts attack count"), Skeleton), Facts->Count(FName(TEXT("attack"))), 3);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FMantleCustomClipFact* Fact = Facts->Find(FString::Printf(TEXT("attack:%d"), Index));
			if (TestNotNull(FString::Printf(TEXT("%s attack %d fact"), Skeleton, Index), Fact))
			{
				const float Impact = Fact->MarkerTime(FName(TEXT("impact")));
				TestTrue(FString::Printf(TEXT("%s attack %d has an impact inside its %.2f s"), Skeleton, Index, Fact->DurationSeconds),
					Impact > 0.0f && Impact < Fact->DurationSeconds);
			}
		}
		const FMantleCustomClipFact* Death = Facts->Find(TEXT("death:0"));
		TestTrue(FString::Printf(TEXT("%s death has a length"), Skeleton), Death && Death->DurationSeconds > 0.0f);
	}
	TestFalse(TEXT("an unknown skeleton has no set"), FMantleNPCClipSets::Has(TEXT("nope")));
	TestFalse(TEXT("a path is not a skeleton id"), FMantleNPCClipSets::Has(TEXT("../metahuman")));
	FMantleNPCClipSets::Reset();
	return true;
}

#endif
