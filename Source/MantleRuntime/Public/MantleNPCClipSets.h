// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

struct FMantleCustomAvatarFacts;
struct FMantleLoadedCustomAvatar;

/**
 * Mantle's own NPC clip sets (#326 step 7): run, attack, hit, death, walk, idle and turns for the MetaHuman skeleton and each As-is skeleton, written
 * offline as MAN1 and staged with the client (Content/Avatars/NPC/ClipSets/<skeleton>/clipset.json plus its .man1 files; tools/npc_clipsets). They
 * load into the same FMantleLoadedCustomAvatar a Custom avatar's clips do (no body), so one slot-clip player and one set of slot fallbacks serve both.
 *
 * A dedicated server takes only the facts (lengths and marker times, for the impact timers and ClipEnded) and keeps no clip.
 * Game thread; each set is read once per process.
 */
class MANTLERUNTIME_API FMantleNPCClipSets
{
public:
	/** Where a skeleton's set lives on disk (staged beside the other content). */
	static FString DirectoryFor(const FString& SkeletonId);

	/** True when Mantle ships a clip set for this skeleton id ("metahuman", "ue5mannequin", "ue4mannequin", "uefnmannequin"). */
	static bool Has(const FString& SkeletonId);

	/** The set's clips, decoded, for drawing. Null when there is no set or it did not read (logged once). */
	static TSharedPtr<const FMantleLoadedCustomAvatar> Clips(const FString& SkeletonId);

	/** The set's lengths, marker times and speeds, for a server. Null when there is no set or it did not read. */
	static TSharedPtr<const FMantleCustomAvatarFacts> Facts(const FString& SkeletonId);

	/** Reads a clipset.json (format mantle.npcclipset/1) and the clips beside it. False with the reason. Public for tests. */
	static bool ReadSet(const FString& Directory, FMantleLoadedCustomAvatar& OutSet, FString& OutError);

	/** Forgets what was read (tests). */
	static void Reset();
};
