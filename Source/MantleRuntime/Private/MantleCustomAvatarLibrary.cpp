// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCustomAvatarLibrary.h"

#include "Async/Async.h"
#include "Engine/SkeletalMesh.h"
#include "MantleAnimClip.h"
#include "Materials/MaterialInterface.h"
#include "MantleAssetStore.h"
#include "MantlePlaceAssets.h"
#include "MantleRuntime.h"
#include "UObject/UObjectGlobals.h"

float FMantleLoadedCustomAvatar::MarkerTime(const FMantleAnimClip& Clip, const FName Name)
{
	for (const FMantleAnimClipEvent& Event : Clip.Events)
	{
		if (Event.Name == Name)
		{
			return Event.Time;
		}
	}
	return -1.0f;
}

bool FMantleLoadedCustomAvatar::HasSlot(const FName Slot) const
{
	const TArray<TSharedPtr<const FMantleAnimClip>>* Clips = Slots.Find(Slot);
	return Clips && !Clips->IsEmpty();
}

TSharedPtr<const FMantleAnimClip> FMantleLoadedCustomAvatar::FindClip(const FString& Name, FName* OutSlot) const
{
	int32 Index = INDEX_NONE;
	FName Slot = FMantleCustomAvatarSlots::SplitIndex(Name, Index);
	if (const TSharedPtr<const FMantleAnimClip>* Extra = Extras.Find(Slot))
	{
		if (OutSlot) { *OutSlot = Slot; }
		return *Extra;
	}
	for (int32 Hops = 0; Hops < 4 && !Slot.IsNone(); ++Hops)
	{
		if (const TArray<TSharedPtr<const FMantleAnimClip>>* Clips = Slots.Find(Slot); Clips && !Clips->IsEmpty())
		{
			if (OutSlot) { *OutSlot = Slot; }
			return (*Clips)[Index != INDEX_NONE ? FMath::Clamp(Index, 0, Clips->Num() - 1) : 0];
		}
		Slot = FMantleCustomAvatarSlots::FallbackOf(Slot);
	}
	return nullptr;
}

TSharedRef<FMantleCustomAvatarFacts> FMantleLoadedCustomAvatar::ToFacts() const
{
	const TSharedRef<FMantleCustomAvatarFacts> Facts = MakeShared<FMantleCustomAvatarFacts>();
	Facts->Document = DocumentId;
	Facts->Mesh = Doc.Mesh;
	if (const USkeletalMesh* Mesh = Body.Get())
	{
		// The imported bounds are the body's size in its reference pose, as the cook measures it.
		const FBox Box = Mesh->GetImportedBounds().GetBox();
		Facts->Min = FVector3f(Box.Min);
		Facts->Max = FVector3f(Box.Max);
	}
	Facts->Speeds = Doc.Speeds;
	Facts->UpperBodyBone = Doc.UpperBodyBone;
	const auto Fact = [](const FString& Id, const FMantleAnimClip& Clip)
	{
		FMantleCustomClipFact Out;
		Out.Asset = Id;
		Out.DurationSeconds = Clip.GetDuration();
		for (const FMantleAnimClipEvent& Event : Clip.Events)
		{
			Out.Markers.Emplace(Event.Name, Event.Time);
		}
		return Out;
	};
	for (const TPair<FName, TArray<FString>>& Slot : Doc.Clips)
	{
		const TArray<TSharedPtr<const FMantleAnimClip>>* Clips = Slots.Find(Slot.Key);
		TArray<FMantleCustomClipFact>& Out = Facts->Slots.Add(Slot.Key);
		for (int32 Index = 0; Clips && Index < Clips->Num() && Index < Slot.Value.Num(); ++Index)
		{
			Out.Add(Fact(Slot.Value[Index], *(*Clips)[Index]));
		}
	}
	for (const TPair<FName, FString>& Extra : Doc.Extras)
	{
		if (const TSharedPtr<const FMantleAnimClip>* Clip = Extras.Find(Extra.Key))
		{
			Facts->Extras.Add(Extra.Key, Fact(Extra.Value, **Clip));
		}
	}
	return Facts;
}

FMantleCustomAvatarLibrary& FMantleCustomAvatarLibrary::Get()
{
	// Never destroyed: its asset sets must not tear down during static destruction at exit.
	static FMantleCustomAvatarLibrary* Instance = []
	{
		// What one place loaded is let go when the next map loads; a request there loads it again.
		FCoreUObjectDelegates::PreLoadMap.AddLambda([](const FString&) { Get().Reset(); });
		return new FMantleCustomAvatarLibrary();
	}();
	return *Instance;
}

TSharedPtr<const FMantleLoadedCustomAvatar> FMantleCustomAvatarLibrary::Find(const FString& DocumentId) const
{
	const FEntry* Entry = Entries.Find(DocumentId);
	return Entry && Entry->bDone ? Entry->Loaded : nullptr;
}

bool FMantleCustomAvatarLibrary::HasFailed(const FString& DocumentId, FString* OutError) const
{
	const FEntry* Entry = Entries.Find(DocumentId);
	if (Entry && Entry->bDone && !Entry->Loaded.IsValid())
	{
		if (OutError) { *OutError = Entry->Error; }
		return true;
	}
	return false;
}

double FMantleCustomAvatarLibrary::SecondsUntilRetry(const FString& DocumentId) const
{
	const FEntry* Entry = Entries.Find(DocumentId);
	return Entry && Entry->bDone && !Entry->Loaded.IsValid() ? FMath::Max(Entry->RetryAt - FPlatformTime::Seconds(), 0.0) : 0.0;
}

void FMantleCustomAvatarLibrary::SetSettingsProvider(TFunction<bool(FMantlePlaceAssetSettings&, FString&)> Provider)
{
	SettingsProvider = MoveTemp(Provider);
}

void FMantleCustomAvatarLibrary::Reset()
{
	Entries.Reset();
}

void FMantleCustomAvatarLibrary::Finish(const FString& DocumentId, TSharedPtr<FMantleLoadedCustomAvatar> Loaded, const FString& Error)
{
	FEntry* Entry = Entries.Find(DocumentId);
	// Gone (a Reset), or answered already by a load begun before that Reset.
	if (!Entry || Entry->bDone)
	{
		return;
	}
	Entry->bDone = true;
	Entry->Loaded = Loaded;
	Entry->Error = Error;
	if (!Loaded.IsValid())
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_CUSTOM_AVATAR load of %s failed: %s"), *DocumentId, *Error);
	}
	TArray<TFunction<void(TSharedPtr<const FMantleLoadedCustomAvatar>)>> Waiters = MoveTemp(Entry->Waiters);
	if (!Loaded.IsValid())
	{
		// Kept so HasFailed can say why; a request after RetryAt loads again (a passing network error must not last the whole run).
		++Entry->Failures;
		Entry->RetryAt = FPlatformTime::Seconds() + FMath::Min(5.0 * FMath::Pow(2.0, FMath::Min(Entry->Failures - 1, 10)), 300.0);
	}
	for (const TFunction<void(TSharedPtr<const FMantleLoadedCustomAvatar>)>& Waiter : Waiters)
	{
		Waiter(Loaded);
	}
}

void FMantleCustomAvatarLibrary::Request(const FString& DocumentId, TFunction<void(TSharedPtr<const FMantleLoadedCustomAvatar>)> OnReady)
{
	check(IsInGameThread());
	if (FEntry* Existing = Entries.Find(DocumentId))
	{
		const bool bRetry = Existing->bDone && !Existing->Loaded.IsValid() && FPlatformTime::Seconds() >= Existing->RetryAt;
		if (!bRetry)
		{
			if (Existing->bDone)
			{
				OnReady(Existing->Loaded);
			}
			else
			{
				Existing->Waiters.Add(MoveTemp(OnReady));
			}
			return;
		}
		Existing->bDone = false;
	}
	FEntry& Entry = Entries.FindOrAdd(DocumentId);
	Entry.Waiters.Add(MoveTemp(OnReady));

	FMantlePlaceAssetSettings Settings = FMantlePlaceAssetSettings::ForThisProcess();
	FString Error;
	if (SettingsProvider && !SettingsProvider(Settings, Error))
	{
		Finish(DocumentId, nullptr, Error);
		return;
	}
	if (!FMantlePlaceAssets::IsUploadedId(DocumentId))
	{
		Finish(DocumentId, nullptr, TEXT("the document id is not an uploaded asset id"));
		return;
	}
	const TSharedRef<IMantleAssetResolver> Resolver = Settings.Resolver.IsValid() ? Settings.Resolver.ToSharedRef() : FMantlePlaceAssets::CreateApiResolver(false);
	const TSharedRef<FMantleAssetStore> Store = Settings.Store.IsValid() ? Settings.Store.ToSharedRef() : FMantleAssetStore::Get().AsShared();
	// The document is small plain JSON: resolve it, fetch it into memory and read it here; its parts load through a set.
	Resolver->Resolve({ DocumentId }, [DocumentId, Store, Settings, Resolver](const FMantleAssetResolveResult& Resolved)
	{
		AsyncTask(ENamedThreads::GameThread, [DocumentId, Store, Settings, Resolver, Resolved]()
		{
			FMantleCustomAvatarLibrary& Library = FMantleCustomAvatarLibrary::Get();
			const FMantleUploadedAsset* Found = Resolved.Assets.FindByPredicate([&DocumentId](const FMantleUploadedAsset& Asset) { return Asset.Id == DocumentId; });
			if (!Found || !Found->IsApproved() || Found->Kind != TEXT("customavatar"))
			{
				Library.Finish(DocumentId, nullptr, Found ? FString::Printf(TEXT("the document is %s (kind %s)"), *Found->Status, *Found->Kind)
					: (Resolved.bSuccess ? FString(TEXT("the document is unknown")) : Resolved.Error));
				return;
			}
			FMantleStoredAssetRef Ref;
			FString HashError;
			if (!FMantleContentHash::Parse(Found->CookedHash, Ref.Hash, &HashError))
			{
				Library.Finish(DocumentId, nullptr, HashError);
				return;
			}
			Ref.Url = Found->Url;
			Ref.Bytes = Found->CookedBytes;
			Store->Request(Ref, EMantleAssetLoad::Bytes, FMantleAssetDone::CreateLambda([DocumentId, Settings](const FMantleAssetResult& Fetched)
			{
				FMantleCustomAvatarLibrary& Self = FMantleCustomAvatarLibrary::Get();
				if (!Fetched.bSuccess || !Fetched.Bytes.IsValid())
				{
					Self.Finish(DocumentId, nullptr, Fetched.Error);
					return;
				}
				TSharedRef<FMantleLoadedCustomAvatar> Loaded = MakeShared<FMantleLoadedCustomAvatar>();
				Loaded->DocumentId = DocumentId;
				FString ReadError;
				if (!FMantleCustomAvatarDoc::Read(*Fetched.Bytes, Loaded->Doc, ReadError))
				{
					Self.Finish(DocumentId, nullptr, ReadError);
					return;
				}
				Self.StartParts(DocumentId, Loaded, Settings);
			}));
		});
	});
}

void FMantleCustomAvatarLibrary::StartParts(const FString& DocumentId, TSharedPtr<FMantleLoadedCustomAvatar> Loaded, const FMantlePlaceAssetSettings& Settings)
{
	const FMantleCustomAvatarDoc Doc = Loaded->Doc;
	// The entry holds it while it loads (Find answers only once it is done); the callback holds it weakly, since it holds the set.
	if (FEntry* Entry = Entries.Find(DocumentId))
	{
		// A load begun before a Reset can answer the entry made after it; this one then has nothing to add.
		if (Entry->bDone)
		{
			return;
		}
		Entry->Loaded = Loaded;
	}
	// Weakly: the loaded avatar holds the set, and the set holds this callback.
	const TWeakPtr<FMantleLoadedCustomAvatar> WeakLoaded = Loaded;
	Loaded->Set = FMantlePlaceAssets::PrepareCustomAvatar(Doc, Settings, FMantlePlaceAssetsDone::CreateLambda([DocumentId, WeakLoaded](const FMantlePlaceAssetsResult& Result)
	{
		FMantleCustomAvatarLibrary& Self = FMantleCustomAvatarLibrary::Get();
		const TSharedPtr<FMantleLoadedCustomAvatar> Ready = WeakLoaded.Pin();
		if (!Ready.IsValid())
		{
			return;
		}
		if (!Result.bSuccess)
		{
			Self.Finish(DocumentId, nullptr, Result.ErrorSummary());
			return;
		}
		FString Error;
		const FMantleCustomAvatarDoc& Parts = Ready->Doc;
		Ready->Body = FMantlePlaceAssets::FindLiveSkeletalMesh(Parts.Mesh, Error);
		if (!Ready->Body.IsValid())
		{
			Self.Finish(DocumentId, nullptr, Error);
			return;
		}
		for (const FString& Material : Parts.Materials)
		{
			Ready->Materials.Add(FMantlePlaceAssets::FindLiveMaterial(Material, Error));
		}
		for (const TPair<FName, TArray<FString>>& Slot : Parts.Clips)
		{
			TArray<TSharedPtr<const FMantleAnimClip>>& Clips = Ready->Slots.Add(Slot.Key);
			for (const FString& Id : Slot.Value)
			{
				const TSharedPtr<const FMantleAnimClip> Clip = FMantlePlaceAssets::FindLiveClip(Id, Error);
				if (!Clip.IsValid())
				{
					Self.Finish(DocumentId, nullptr, Error);
					return;
				}
				Clips.Add(Clip);
			}
		}
		for (const TPair<FName, FString>& Extra : Parts.Extras)
		{
			const TSharedPtr<const FMantleAnimClip> Clip = FMantlePlaceAssets::FindLiveClip(Extra.Value, Error);
			if (!Clip.IsValid())
			{
				Self.Finish(DocumentId, nullptr, Error);
				return;
			}
			Ready->Extras.Add(Extra.Key, Clip);
		}
		UE_LOG(LogMantle, Log, TEXT("MANTLE_CUSTOM_AVATAR loaded %s: body %s, %d material(s), %d slot(s), %d extra(s)"), *DocumentId,
			*Ready->Body->GetName(), Ready->Materials.Num(), Ready->Slots.Num(), Ready->Extras.Num());
		Self.Finish(DocumentId, Ready, FString());
	}));
}
