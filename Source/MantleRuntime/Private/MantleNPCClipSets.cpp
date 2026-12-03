// Copyright Joshua Eger. All Rights Reserved.
#include "MantleNPCClipSets.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "MantleAnimClip.h"
#include "MantleCustomAvatar.h"
#include "MantleCustomAvatarLibrary.h"
#include "MantleRuntime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace MantleNPCClipSetsPrivate
{
	constexpr const TCHAR* FormatName = TEXT("mantle.npcclipset/1");

	TMap<FString, TSharedPtr<const FMantleLoadedCustomAvatar>> LoadedSets;
	TMap<FString, TSharedPtr<const FMantleCustomAvatarFacts>> FactSets;
	TSet<FString> Failed;

	/** Skeleton ids are lower-case letters and digits; anything else is not a folder name of ours. */
	bool IsSkeletonId(const FString& Id)
	{
		if (Id.IsEmpty() || Id.Len() > 32)
		{
			return false;
		}
		for (const TCHAR Char : Id)
		{
			if (!((Char >= 'a' && Char <= 'z') || (Char >= '0' && Char <= '9') || Char == '_'))
			{
				return false;
			}
		}
		return true;
	}
}

FString FMantleNPCClipSets::DirectoryFor(const FString& SkeletonId)
{
	return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Avatars/NPC/ClipSets"), SkeletonId);
}

bool FMantleNPCClipSets::Has(const FString& SkeletonId)
{
	// Asked per NPC per frame: the disk is looked at once per id.
	static TMap<FString, bool> Known;
	if (const bool* Found = Known.Find(SkeletonId))
	{
		return *Found;
	}
	const bool bHas = MantleNPCClipSetsPrivate::IsSkeletonId(SkeletonId) && IFileManager::Get().FileExists(*FPaths::Combine(DirectoryFor(SkeletonId), TEXT("clipset.json")));
	if (Known.Num() < 64)
	{
		Known.Add(SkeletonId, bHas);
		UE_LOG(LogMantle, Log, TEXT("MANTLE_NPC_CLIPSET_HAS skeleton=%s found=%d dir=%s"), *SkeletonId, bHas ? 1 : 0, *FPaths::ConvertRelativePathToFull(DirectoryFor(SkeletonId)));
	}
	return bHas;
}

bool FMantleNPCClipSets::ReadSet(const FString& Directory, FMantleLoadedCustomAvatar& OutSet, FString& OutError)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(Directory, TEXT("clipset.json"))))
	{
		OutError = TEXT("clipset.json is missing");
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		OutError = TEXT("clipset.json is not JSON");
		return false;
	}
	FString Format;
	if (!Root->TryGetStringField(TEXT("format"), Format) || Format != MantleNPCClipSetsPrivate::FormatName)
	{
		OutError = FString::Printf(TEXT("clipset.json has format \"%s\", expected %s"), *Format, MantleNPCClipSetsPrivate::FormatName);
		return false;
	}
	const TSharedPtr<FJsonObject>* Clips = nullptr;
	if (!Root->TryGetObjectField(TEXT("clips"), Clips) || !Clips)
	{
		OutError = TEXT("clipset.json has no clips");
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Slot : (*Clips)->Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
		if (!Slot.Value.IsValid() || !Slot.Value->TryGetArray(Files) || !Files)
		{
			OutError = FString::Printf(TEXT("slot %s is not a list of files"), *Slot.Key);
			return false;
		}
		const FName SlotName(*Slot.Key);
		TArray<FString>& Ids = OutSet.Doc.Clips.Add(SlotName);
		TArray<TSharedPtr<const FMantleAnimClip>>& Loaded = OutSet.Slots.Add(SlotName);
		for (const TSharedPtr<FJsonValue>& File : *Files)
		{
			const FString Name = File.IsValid() ? File->AsString() : FString();
			// A file beside clipset.json, never a path out of its folder.
			if (Name.IsEmpty() || Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\")) || Name.Contains(TEXT("..")))
			{
				OutError = FString::Printf(TEXT("slot %s names a file outside its folder: \"%s\""), *Slot.Key, *Name);
				return false;
			}
			FMantleAnimClipReadResult Result = FMantleAnimClipReader::ReadFromFile(FPaths::Combine(Directory, Name));
			if (!Result.bSuccess)
			{
				OutError = FString::Printf(TEXT("%s: %s"), *Name, *Result.Error);
				return false;
			}
			Ids.Add(Name);
			Loaded.Add(MakeShared<FMantleAnimClip>(MoveTemp(Result.Clip)));
		}
	}
	const TSharedPtr<FJsonObject>* Speeds = nullptr;
	if (Root->TryGetObjectField(TEXT("speeds"), Speeds) && Speeds)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Speed : (*Speeds)->Values)
		{
			double Value = 0.0;
			if (Speed.Value.IsValid() && Speed.Value->TryGetNumber(Value) && Value > 0.0)
			{
				OutSet.Doc.Speeds.Add(FName(*Speed.Key), static_cast<float>(Value));
			}
		}
	}
	FString UpperBody;
	if (Root->TryGetStringField(TEXT("upperBodyBone"), UpperBody) && !UpperBody.IsEmpty())
	{
		OutSet.Doc.UpperBodyBone = FName(*UpperBody);
	}
	OutSet.DocumentId = FString::Printf(TEXT("npcclipset:%s"), *FPaths::GetCleanFilename(Directory));
	return true;
}

TSharedPtr<const FMantleLoadedCustomAvatar> FMantleNPCClipSets::Clips(const FString& SkeletonId)
{
	using namespace MantleNPCClipSetsPrivate;
	if (const TSharedPtr<const FMantleLoadedCustomAvatar>* Known = LoadedSets.Find(SkeletonId))
	{
		return *Known;
	}
	if (Failed.Contains(SkeletonId) || !Has(SkeletonId))
	{
		return nullptr;
	}
	const TSharedRef<FMantleLoadedCustomAvatar> Set = MakeShared<FMantleLoadedCustomAvatar>();
	FString Error;
	if (!ReadSet(DirectoryFor(SkeletonId), *Set, Error))
	{
		Failed.Add(SkeletonId);
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_NPC_CLIPSET_FAILED skeleton=%s: %s. Its NPCs stand without animation."), *SkeletonId, *Error);
		return nullptr;
	}
	LoadedSets.Add(SkeletonId, Set);
	UE_LOG(LogMantle, Log, TEXT("MANTLE_NPC_CLIPSET_LOADED skeleton=%s dir=%s"), *SkeletonId, *DirectoryFor(SkeletonId));
	return Set;
}

TSharedPtr<const FMantleCustomAvatarFacts> FMantleNPCClipSets::Facts(const FString& SkeletonId)
{
	using namespace MantleNPCClipSetsPrivate;
	if (const TSharedPtr<const FMantleCustomAvatarFacts>* Known = FactSets.Find(SkeletonId))
	{
		return *Known;
	}
	// A server decodes the set once to take each clip's length and marker times, and keeps only those: nothing is sampled, nothing is held.
	if (const TSharedPtr<const FMantleLoadedCustomAvatar> Loaded = LoadedSets.FindRef(SkeletonId))
	{
		const TSharedRef<const FMantleCustomAvatarFacts> Facts = Loaded->ToFacts();
		FactSets.Add(SkeletonId, Facts);
		return Facts;
	}
	if (!Has(SkeletonId) || Failed.Contains(SkeletonId))
	{
		return nullptr;
	}
	FMantleLoadedCustomAvatar Set;
	FString Error;
	if (!ReadSet(DirectoryFor(SkeletonId), Set, Error))
	{
		Failed.Add(SkeletonId);
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_NPC_CLIPSET_FAILED skeleton=%s: %s. Its NPCs have no attack, hit or clip timing."), *SkeletonId, *Error);
		return nullptr;
	}
	const TSharedRef<const FMantleCustomAvatarFacts> Facts = Set.ToFacts();
	FactSets.Add(SkeletonId, Facts);
	UE_LOG(LogMantle, Log, TEXT("MANTLE_NPC_CLIPSET_FACTS skeleton=%s attack=%d hit=%d death=%d walk_speed=%.1f run_speed=%.1f"), *SkeletonId,
		Facts->Count(FName(TEXT("attack"))), Facts->Count(FName(TEXT("hit"))), Facts->Count(FName(TEXT("death"))),
		Facts->Speeds.FindRef(FName(TEXT("walk"))), Facts->Speeds.FindRef(FName(TEXT("run"))));
	return Facts;
}

void FMantleNPCClipSets::Reset()
{
	MantleNPCClipSetsPrivate::LoadedSets.Reset();
	MantleNPCClipSetsPrivate::FactSets.Reset();
	MantleNPCClipSetsPrivate::Failed.Reset();
}
