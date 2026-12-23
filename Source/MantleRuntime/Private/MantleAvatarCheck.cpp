// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarCheck.h"

#include "Algo/AllOf.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "MantleApiClient.h"
#include "MantleRuntime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace MantleAvatarCheckPrivate
{
	/** The map's keys ignore case but storage names do not ('Hat' and 'hat' are two names): capitals are escaped. */
	FString ExactKey(const FString& Key)
	{
		FString Out;
		for (const TCHAR Char : Key)
		{
			if (FChar::IsUpper(Char))
			{
				Out.AppendChar(TEXT('^'));
			}
			Out.AppendChar(Char);
		}
		return Out;
	}
}

FMantleAvatarCheck& FMantleAvatarCheck::Get()
{
	static FMantleAvatarCheck Instance;
	return Instance;
}

bool FMantleAvatarCheck::ParseResponse(const FString& Json, const TArray<FString>& Keys, TArray<FMantleAvatarCheckEntry>& Out, FString& OutWhyNot)
{
	Out.Reset();
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
	{
		OutWhyNot = TEXT("the avatar check answer is not a JSON object");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Results = nullptr;
	if (!Root->TryGetArrayField(TEXT("results"), Results) || Results->Num() != Keys.Num())
	{
		OutWhyNot = TEXT("the avatar check answer has no results list that matches the items asked");
		return false;
	}
	TArray<FMantleAvatarCheckEntry> Parsed;
	for (int32 i = 0; i < Results->Num(); ++i)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!(*Results)[i].IsValid() || !(*Results)[i]->TryGetObject(Object) || !Object)
		{
			OutWhyNot = FString::Printf(TEXT("results[%d] must be an object"), i);
			return false;
		}
		FMantleAvatarCheckEntry Entry;
		Entry.Key = Keys[i];
		(*Object)->TryGetBoolField(TEXT("allowed"), Entry.bAllowed);
		if (Entry.bAllowed)
		{
			double Version = 0.0;
			(*Object)->TryGetStringField(TEXT("item"), Entry.Item);
			(*Object)->TryGetNumberField(TEXT("version"), Version);
			Entry.Version = static_cast<int32>(Version);
			(*Object)->TryGetStringField(TEXT("kind"), Entry.Kind);
			(*Object)->TryGetStringField(TEXT("slot"), Entry.Slot);
			(*Object)->TryGetStringField(TEXT("skeleton"), Entry.Skeleton);
			Entry.bHasGarmentFlag = (*Object)->TryGetBoolField(TEXT("garmentCompatible"), Entry.bGarmentCompatible);
			Entry.bHasHairFlag = (*Object)->TryGetBoolField(TEXT("hairEligible"), Entry.bHairEligible);
			const TSharedPtr<FJsonObject>* CustomFacts = nullptr;
			if (Entry.Kind == TEXT("customAvatar") && (*Object)->TryGetObjectField(TEXT("custom"), CustomFacts) && CustomFacts)
			{
				TSharedRef<FMantleCustomAvatarFacts> Facts = MakeShared<FMantleCustomAvatarFacts>();
				FString FactsError;
				if (FMantleCustomAvatarFacts::FromJson(**CustomFacts, *Facts, FactsError))
				{
					Entry.Custom = Facts;
				}
				else
				{
					UE_LOG(LogMantle, Warning, TEXT("MANTLE_AVATAR_CHECK %s: the custom avatar facts are unusable: %s"), *Entry.Key, *FactsError);
					Entry.bAllowed = false;
				}
			}
			const TSharedPtr<FJsonObject>* PackFacts = nullptr;
			if (Entry.Kind == TEXT("animPack") && (*Object)->TryGetObjectField(TEXT("animPack"), PackFacts) && PackFacts)
			{
				TSharedRef<FMantleAnimPackFacts> Facts = MakeShared<FMantleAnimPackFacts>();
				FString FactsError;
				if (FMantleAnimPackFacts::FromJson(**PackFacts, *Facts, FactsError))
				{
					Entry.AnimPack = Facts;
				}
				else
				{
					UE_LOG(LogMantle, Warning, TEXT("MANTLE_AVATAR_CHECK %s: the animation pack facts are unusable: %s"), *Entry.Key, *FactsError);
					Entry.bAllowed = false;
				}
			}
			if (Entry.Item.IsEmpty() || Entry.Version < 1)
			{
				// An allowed answer that names no item or version cannot be drawn: refused.
				Entry.bAllowed = false;
			}
		}
		Parsed.Add(MoveTemp(Entry));
	}
	Out = MoveTemp(Parsed);
	return true;
}

const FMantleAvatarCheckEntry* FMantleAvatarCheck::Find(const FString& Key) const
{
	return Known.Find(MantleAvatarCheckPrivate::ExactKey(Key));
}

bool FMantleAvatarCheck::AreKnown(const TArray<FString>& Keys) const
{
	for (const FString& Key : Keys)
	{
		if (!Known.Contains(MantleAvatarCheckPrivate::ExactKey(Key)))
		{
			return false;
		}
	}
	return true;
}

void FMantleAvatarCheck::AskForPlayer(const FString& PlayerId, const TArray<FString>& Keys, TFunction<void(const TArray<FMantleAvatarCheckEntry>* Answers)> OnDone)
{
	if (Keys.IsEmpty())
	{
		const TArray<FMantleAvatarCheckEntry> None;
		OnDone(&None);
		return;
	}
	FMantleApiClient::CheckServerAvatarAsync(Keys, FMantleApiCallback::CreateLambda([Keys, OnDone](const FMantleApiResult& Response)
	{
		TArray<FMantleAvatarCheckEntry> Answers;
		FString WhyNot;
		if (Response.bSuccess && ParseResponse(Response.Body, Keys, Answers, WhyNot))
		{
			OnDone(&Answers);
			return;
		}
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_AVATAR_CHECK failed for a player's look items=%d status=%d: %s"), Keys.Num(), Response.StatusCode,
			Response.bSuccess ? *WhyNot : *Response.Message);
		OnDone(nullptr);
	}), PlayerId);
}

void FMantleAvatarCheck::Record(const TArray<FMantleAvatarCheckEntry>& Entries)
{
	for (const FMantleAvatarCheckEntry& Entry : Entries)
	{
		Known.Add(MantleAvatarCheckPrivate::ExactKey(Entry.Key), Entry);
	}
}

void FMantleAvatarCheck::RecordCustom(const FString& Name, const FString& Item, const int32 Version, TSharedRef<const FMantleCustomAvatarFacts> Facts)
{
	FMantleAvatarCheckEntry Entry;
	Entry.Key = Name;
	Entry.bAllowed = true;
	Entry.Item = Item;
	Entry.Version = Version;
	Entry.Kind = TEXT("customAvatar");
	Entry.Custom = Facts;
	Known.Add(MantleAvatarCheckPrivate::ExactKey(Name), MoveTemp(Entry));
}

void FMantleAvatarCheck::RecordAnimPack(const FString& Name, const FString& Item, const int32 Version, TSharedRef<const FMantleAnimPackFacts> Facts)
{
	FMantleAvatarCheckEntry Entry;
	Entry.Key = Name;
	Entry.bAllowed = true;
	Entry.Item = Item;
	Entry.Version = Version;
	Entry.Kind = TEXT("animPack");
	Entry.AnimPack = Facts;
	Known.Add(MantleAvatarCheckPrivate::ExactKey(Name), MoveTemp(Entry));
}

void FMantleAvatarCheck::ResetForTesting()
{
	Known.Reset();
	Queued.Reset();
	InFlight.Reset();
	GaveUp.Reset();
	Attempts.Reset();
	Waiters.Reset();
}

namespace MantleAvatarCheckPrivate
{
	bool ContainsExact(const TArray<FString>& List, const FString& Key)
	{
		return List.ContainsByPredicate([&Key](const FString& Other) { return Other.Equals(Key, ESearchCase::CaseSensitive); });
	}
}

bool FMantleAvatarCheck::IsSettled(const FString& Key) const
{
	return Find(Key) || GaveUp.ContainsByPredicate([&Key](const TPair<FString, double>& Other) { return Other.Key.Equals(Key, ESearchCase::CaseSensitive); });
}

void FMantleAvatarCheck::GiveUpForTesting(const FString& Key, const double At)
{
	GaveUp.Emplace(Key, At);
}

void FMantleAvatarCheck::ForgetOldGiveUps(const double Now)
{
	for (int32 Index = GaveUp.Num() - 1; Index >= 0; --Index)
	{
		if (Now - GaveUp[Index].Value >= RetryAfterSeconds)
		{
			Attempts.Remove(MantleAvatarCheckPrivate::ExactKey(GaveUp[Index].Key));
			GaveUp.RemoveAt(Index);
		}
	}
}

void FMantleAvatarCheck::Ask(const TArray<FString>& Keys, TFunction<void()> OnDone)
{
	using namespace MantleAvatarCheckPrivate;
	ForgetOldGiveUps(FPlatformTime::Seconds());
	bool bAllSettled = true;
	for (const FString& Key : Keys)
	{
		if (IsSettled(Key))
		{
			continue;
		}
		bAllSettled = false;
		if (!ContainsExact(Queued, Key) && !ContainsExact(InFlight, Key))
		{
			Queued.Add(Key);
		}
	}
	if (bAllSettled)
	{
		OnDone();
		return;
	}
	FWaiter& Waiter = Waiters.AddDefaulted_GetRef();
	Waiter.Keys = Keys;
	Waiter.OnDone = MoveTemp(OnDone);
	ScheduleFlush(0.0f);
}

void FMantleAvatarCheck::ScheduleFlush(const float DelaySeconds)
{
	if (bFlushScheduled)
	{
		return;
	}
	bFlushScheduled = true;
	// Next frame (or after the retry wait), so every ask of one frame shares a request.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		FMantleAvatarCheck::Get().Flush();
		return false;
	}), DelaySeconds);
}

void FMantleAvatarCheck::Flush()
{
	bFlushScheduled = false;
	// The backend takes at most 100 entries (avatar.MaxCheckEntries).
	constexpr int32 MaxPerRequest = 100;
	while (Queued.Num() > 0)
	{
		const int32 Count = FMath::Min(Queued.Num(), MaxPerRequest);
		TArray<FString> Batch(Queued.GetData(), Count);
		Queued.RemoveAt(0, Count);
		InFlight.Append(Batch);
		FMantleApiClient::CheckServerAvatarAsync(Batch, FMantleApiCallback::CreateLambda([Batch](const FMantleApiResult& Response)
		{
			FMantleAvatarCheck& Self = FMantleAvatarCheck::Get();
			for (const FString& Key : Batch)
			{
				const int32 At = Self.InFlight.IndexOfByPredicate([&Key](const FString& Other) { return Other.Equals(Key, ESearchCase::CaseSensitive); });
				if (At != INDEX_NONE)
				{
					Self.InFlight.RemoveAt(At);
				}
			}
			TArray<FMantleAvatarCheckEntry> Answers;
			FString WhyNot;
			if (Response.bSuccess && ParseResponse(Response.Body, Batch, Answers, WhyNot))
			{
				Self.Record(Answers);
			}
			else
			{
				bool bRetry = false;
				for (const FString& Key : Batch)
				{
					int32& Tries = Self.Attempts.FindOrAdd(MantleAvatarCheckPrivate::ExactKey(Key));
					if (++Tries < MaxAttempts)
					{
						Self.Queued.Add(Key);
						bRetry = true;
					}
					else
					{
						Self.GaveUp.Emplace(Key, FPlatformTime::Seconds());
					}
				}
				UE_LOG(LogMantle, Warning, TEXT("MANTLE_AVATAR_CHECK failed items=%d status=%d: %s (%s)"), Batch.Num(), Response.StatusCode,
					Response.bSuccess ? *WhyNot : *Response.Message, bRetry ? TEXT("trying again") : TEXT("giving up: these items are left off, which is not the place's refusal"));
				if (bRetry)
				{
					Self.ScheduleFlush(2.0f);
				}
			}
			Self.CompleteWaiters();
		}));
	}
}

void FMantleAvatarCheck::CompleteWaiters()
{
	TArray<FWaiter> Ready;
	for (int32 Index = Waiters.Num() - 1; Index >= 0; --Index)
	{
		const bool bSettled = Algo::AllOf(Waiters[Index].Keys, [this](const FString& Key) { return IsSettled(Key); });
		if (bSettled)
		{
			Ready.Add(MoveTemp(Waiters[Index]));
			Waiters.RemoveAt(Index);
		}
	}
	for (FWaiter& Waiter : Ready)
	{
		Waiter.OnDone();
	}
}
