// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleCustomAvatar.h"

/**
 * One answer of POST /server/avatar/check (#296 L4b): whether this server's place may use an avatar item, and which
 * version it is stored at. Key is what was asked: a storage name or an item id.
 */
struct MANTLERUNTIME_API FMantleAvatarCheckEntry
{
	FString Key;
	bool bAllowed = false;
	/** The item id, set when allowed (a storage name resolves to it). */
	FString Item;
	/** The stored version, 0 when refused. */
	int32 Version = 0;
	/** "avatarItem", "customAvatar" (#326) or "animPack" (#333). */
	FString Kind;
	/** The item's slot ("avatar", "top", "emote", ...), as the backend names it. */
	FString Slot;
	FString Skeleton;
	/** A body's answer to "can it wear clothing" (garmentCompatible); bHasGarmentFlag is false for anything else, and for a local run. */
	bool bHasGarmentFlag = false;
	bool bGarmentCompatible = true;
	/** A body's answer to "can it take hair, eyebrows, eyelashes and facial hair" (hairEligible: a converted body); bHasHairFlag as above. */
	bool bHasHairFlag = false;
	bool bHairEligible = true;

	/** A Custom avatar's facts (#326), when Kind is "customAvatar": the capsule's bounds, clip lengths and marker times. */
	TSharedPtr<const FMantleCustomAvatarFacts> Custom;

	/** An animation pack's facts (#333), when Kind is "animPack": each clip's name, asset, skeleton, length and markers. */
	TSharedPtr<const FMantleAnimPackFacts> AnimPack;
};

/**
 * The dedicated server's cache of avatar checks, kept for the process (one server runs one place's sessions, and the
 * place's revision pins what an answer means). NPCs:Spawn's AvatarItemId and look.Wearing go through it: an item the
 * place does not store is refused, so it is left off and logged. Game-thread only.
 */
class MANTLERUNTIME_API FMantleAvatarCheck
{
public:
	static FMantleAvatarCheck& Get();

	/**
	 * Reads {"results": [{item?, name?, allowed, version?, kind?, slot?, skeleton?}, ...]}, which answers Keys in order.
	 * False, with Out left empty, when the text is not that shape or has a different number of results than Keys.
	 */
	static bool ParseResponse(const FString& Json, const TArray<FString>& Keys, TArray<FMantleAvatarCheckEntry>& Out, FString& OutWhyNot);

	/** The cached answer for Key (a storage name or item id), or null when it was not asked yet or the ask failed. */
	const FMantleAvatarCheckEntry* Find(const FString& Key) const;

	/** A local run's (or a preview's) Custom avatar: Name answers as an allowed customAvatar with Facts, as the check route would (#326). */
	void RecordCustom(const FString& Name, const FString& Item, int32 Version, TSharedRef<const FMantleCustomAvatarFacts> Facts);

	/** A local run's animation pack (#333): Name answers as an allowed animPack with Facts, as the check route would. */
	void RecordAnimPack(const FString& Name, const FString& Item, int32 Version, TSharedRef<const FMantleAnimPackFacts> Facts);

	/** True when every one of Keys has an answer (allowed or refused). */
	bool AreKnown(const TArray<FString>& Keys) const;

	/**
	 * Asks the backend for the keys not known yet and calls OnDone on the game thread once each has an answer; with all
	 * known it calls OnDone before returning. Asks made in one frame go out together (at most 100 keys a request, a key
	 * already out is not asked again), so a script spawning many NPCs sends one request. A failed request is retried
	 * after a short wait, MaxAttempts times in all; a key that still has no answer stays unknown, is logged as a failed
	 * check (not as a refusal), and OnDone still runs (the caller treats an unknown key as refused). RetryAfterSeconds
	 * after giving up, a later Ask tries that key again, so a short backend outage does not last the server's life.
	 */
	void Ask(const TArray<FString>& Keys, TFunction<void()> OnDone);

	/**
	 * A check for a seated player's SetLook (#296): the player's own wardrobe items pass too. One request (Keys is at most a
	 * look's items, well under the backend's 100), not cached, because what a player holds can change. OnDone runs on the game
	 * thread with the answers in Keys order, or null when the request failed or its answer could not be read.
	 */
	static void AskForPlayer(const FString& PlayerId, const TArray<FString>& Keys, TFunction<void(const TArray<FMantleAvatarCheckEntry>* Answers)> OnDone);

	/** Test seam: records answers as if the backend had given them. */
	void Record(const TArray<FMantleAvatarCheckEntry>& Entries);
	void ResetForTesting();
	/** Test seam: Key failed every attempt at FPlatformTime At. */
	void GiveUpForTesting(const FString& Key, double At);
	/** Forgets give-ups older than RetryAfterSeconds at Now, so those keys are asked again (Ask does this). */
	void ForgetOldGiveUps(double Now);
	/** True when Key has an answer or was given up on: Ask would not ask for it. */
	bool IsSettled(const FString& Key) const;

	static constexpr double RetryAfterSeconds = 30.0;

private:
	static constexpr int32 MaxAttempts = 3;

private:
	struct FWaiter
	{
		TArray<FString> Keys;
		TFunction<void()> OnDone;
	};

	void ScheduleFlush(float DelaySeconds);
	void Flush();
	void CompleteWaiters();

	TMap<FString, FMantleAvatarCheckEntry> Known;
	/** Keys asked for and not sent yet / sent and not answered, exact spelling. */
	TArray<FString> Queued;
	TArray<FString> InFlight;
	/** Keys that failed MaxAttempts times, and when: settled without an answer until ForgetOldGiveUps drops them. */
	TArray<TPair<FString, double>> GaveUp;
	TMap<FString, int32> Attempts;
	TArray<FWaiter> Waiters;
	bool bFlushScheduled = false;
};
