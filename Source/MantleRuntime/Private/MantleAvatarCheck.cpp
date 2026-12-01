// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarCheck.h"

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

void FMantleAvatarCheck::Record(const TArray<FMantleAvatarCheckEntry>& Entries)
{
	for (const FMantleAvatarCheckEntry& Entry : Entries)
	{
		Known.Add(MantleAvatarCheckPrivate::ExactKey(Entry.Key), Entry);
	}
}

void FMantleAvatarCheck::ResetForTesting()
{
	Known.Reset();
}

void FMantleAvatarCheck::Ask(const TArray<FString>& Keys, TFunction<void()> OnDone)
{
	TArray<FString> Unknown;
	for (const FString& Key : Keys)
	{
		if (!Find(Key) && !Unknown.ContainsByPredicate([&Key](const FString& Other) { return Other.Equals(Key, ESearchCase::CaseSensitive); }))
		{
			Unknown.Add(Key);
		}
	}
	if (Unknown.IsEmpty())
	{
		OnDone();
		return;
	}
	// The backend takes at most 100 entries (avatar.MaxCheckEntries); a look names at most a few dozen.
	constexpr int32 MaxPerRequest = 100;
	const int32 Count = FMath::Min(Unknown.Num(), MaxPerRequest);
	TArray<FString> Batch(Unknown.GetData(), Count);
	const TArray<FString> Rest(Unknown.GetData() + Count, Unknown.Num() - Count);
	FMantleApiClient::CheckServerAvatarAsync(Batch, FMantleApiCallback::CreateLambda(
		[Batch, Rest, OnDone = MoveTemp(OnDone)](const FMantleApiResult& Response) mutable
		{
			FMantleAvatarCheck& Self = FMantleAvatarCheck::Get();
			TArray<FMantleAvatarCheckEntry> Answers;
			FString WhyNot;
			if (Response.bSuccess && ParseResponse(Response.Body, Batch, Answers, WhyNot))
			{
				Self.Record(Answers);
			}
			else
			{
				UE_LOG(LogMantle, Warning, TEXT("MANTLE_AVATAR_CHECK failed items=%d status=%d: %s"), Batch.Num(), Response.StatusCode,
					Response.bSuccess ? *WhyNot : *Response.Message);
			}
			if (Rest.IsEmpty())
			{
				OnDone();
			}
			else
			{
				Self.Ask(Rest, MoveTemp(OnDone));
			}
		}));
}
