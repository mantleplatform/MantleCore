// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"

#include "MantleConnection.h"
#include "MantleEngineTag.h"
#include "MantlePlaceAssetLoaderShared.h"
#include "MantleRuntime.h"
#include "MantleRuntimeStaticMeshBuilder.h"

#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace MantlePlaceAssetsPrivate
{
	/** GET /assets/:id requests in flight at once when a local server without a token resolves one id at a time. */
	constexpr int32 MaxConcurrentAssetGets = 8;

	/** A cook_info textures key: a base slot's name, or a layer blend's (layerBaseColor, layerNormal, layerOrm). */
	bool SlotFromName(const FString& Name, EMantlePlaceTextureSlot& Out)
	{
		for (int32 Slot = 0; Slot < MantlePlaceMaterialTextureCount; ++Slot)
		{
			if (Name.Equals(FMantlePlaceMaterials::SlotName(static_cast<EMantlePlaceTextureSlot>(Slot)), ESearchCase::CaseSensitive))
			{
				Out = static_cast<EMantlePlaceTextureSlot>(Slot);
				return true;
			}
		}
		return false;
	}

	/** The developer token may stand in for a server token only outside Shipping, and only from the environment. */
	bool MayUseDeveloperToken()
	{
#if UE_BUILD_SHIPPING
		return false;
#else
		return FMantleConnection::IsAuthTokenFromEnvironment() && !FMantleConnection::ResolveAuthToken().IsEmpty();
#endif
	}

	/**
	 * The API's resolver. The client asks POST /assets/resolve. The dedicated server asks POST
	 * /server/assets/resolve with its session token; without that token it can only use a
	 * developer's MANTLE_AUTH_TOKEN (non-Shipping, local runs: GET /assets/:id per id), never a player credential.
	 */
	class FMantleApiAssetResolver final : public IMantleAssetResolver
	{
	public:
		explicit FMantleApiAssetResolver(const bool bInServer)
			: bServer(bInServer)
		{
		}

		virtual void Resolve(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone) override
		{
			if (bServer)
			{
				ResolveOnServer(Ids, MoveTemp(OnDone));
				return;
			}
			FMantleApiClient::ResolveAssetsAsync(Ids, FMantleApiCallback::CreateLambda(
				[OnDone](const FMantleApiResult& Response) { OnDone(Interpret(Response)); }));
		}

	private:
		void ResolveOnServer(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone)
		{
			if (FMantleConnection::ResolveServerToken().IsEmpty())
			{
				if (MayUseDeveloperToken())
				{
					ResolveEach(Ids, MoveTemp(OnDone));
					return;
				}
				FMantleAssetResolveResult Refusal;
				// Never asked, and asking again will not change it: not to be taken for a network failure (0), which is retried for longer.
				Refusal.StatusCode = 401;
				Refusal.Error = TEXT("this dedicated server has no MANTLE_SERVER_TOKEN, so it cannot resolve uploaded assets");
				OnDone(Refusal);
				return;
			}
			FMantleApiClient::ResolveServerAssetsAsync(Ids, FMantleApiCallback::CreateLambda(
				[OnDone](const FMantleApiResult& Response) { OnDone(Interpret(Response)); }));
		}

		static FMantleAssetResolveResult Interpret(const FMantleApiResult& Response)
		{
			FMantleAssetResolveResult Resolved;
			Resolved.StatusCode = Response.StatusCode;
			if (FMantleApiClient::IsMissingRoute(Response))
			{
				// Not Mantle's own answer (its refusals carry a code): something in front of the API replied, as during a deploy. It passes, so it is retried like any server error.
				Resolved.StatusCode = 503;
				Resolved.Error = FString::Printf(TEXT("the API did not take the request (%d)"), Response.StatusCode);
				return Resolved;
			}
			if (!Response.bSuccess)
			{
				Resolved.Error = Response.Message.IsEmpty() ? FString::Printf(TEXT("the API answered %d"), Response.StatusCode) : Response.Message;
				return Resolved;
			}
			if (!FMantleApiClient::ParseResolvedAssets(Response.Body, Resolved.Assets, Resolved.Missing))
			{
				Resolved.Error = TEXT("the API's answer could not be read");
				return Resolved;
			}
			Resolved.bSuccess = true;
			return Resolved;
		}

		struct FPerIdState
		{
			TArray<FString> Queue;
			int32 InFlight = 0;
			bool bDone = false;
			FMantleAssetResolveResult Resolved;
			TFunction<void(const FMantleAssetResolveResult&)> OnDone;
		};

		static void ResolveEach(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone)
		{
			const TSharedRef<FPerIdState> State = MakeShared<FPerIdState>();
			State->Queue = Ids;
			State->OnDone = MoveTemp(OnDone);
			if (State->Queue.IsEmpty())
			{
				State->Resolved.bSuccess = true;
				State->bDone = true;
				State->OnDone(State->Resolved);
				return;
			}
			StartNext(State);
		}

		static void StartNext(const TSharedRef<FPerIdState>& State)
		{
			while (!State->bDone && State->InFlight < MaxConcurrentAssetGets && State->Queue.Num() > 0)
			{
				const FString Id = State->Queue.Pop();
				++State->InFlight;
				FMantleApiClient::GetAssetAsync(Id, FMantleApiCallback::CreateLambda([State, Id](const FMantleApiResult& Response)
				{
					--State->InFlight;
					if (Response.bSuccess)
					{
						FMantleUploadedAsset Asset;
						if (FMantleApiClient::ParseUploadedAsset(Response.Body, Asset))
						{
							State->Resolved.Assets.Add(MoveTemp(Asset));
						}
						else
						{
							State->Resolved.Failed.Add(Id, TEXT("the API's answer could not be read"));
						}
					}
					else if (Response.StatusCode == 404)
					{
						State->Resolved.Missing.Add(Id);
					}
					else
					{
						State->Resolved.Failed.Add(Id, Response.Message.IsEmpty() ? FString::Printf(TEXT("the API answered %d"), Response.StatusCode) : Response.Message);
					}

					if (!State->bDone && State->Queue.IsEmpty() && State->InFlight == 0)
					{
						State->bDone = true;
						State->Resolved.bSuccess = true;
						State->OnDone(State->Resolved);
						return;
					}
					StartNext(State);
				}));
			}
		}

		const bool bServer;
	};
}

TSharedRef<IMantleAssetResolver> FMantlePlaceAssets::CreateApiResolver(const bool bServer)
{
	return MakeShared<MantlePlaceAssetsPrivate::FMantleApiAssetResolver>(bServer);
}

// ---- Resolve ------------------------------------------------------------------------------------------

void FMantlePlaceAssets::FlushResolves()
{
	const double Now = FPlatformTime::Seconds();
	PumpTimes.Steps[static_cast<int32>(EPumpStep::Resolves)].Items = ResolveWaiting.Num();
	while (ResolvesInFlight < Settings.MaxConcurrentResolves)
	{
		// The soonest tier first (MantleAssetTiers): the ground near the player, then near cells, far sets last; in the records' order within a tier.
		TArray<FString> ByTier[MantleAssetTiers::Last + 1];
		TArray<FString> Near[NearRows];
		TSet<FString> Seen;
		// Only the records waiting for an answer: a big place holds thousands of settled ones, and this runs every frame.
		for (auto It = ResolveWaiting.CreateIterator(); It; ++It)
		{
			const FRecord* Found = Records.Find(*It);
			if (!Found || (!Found->bResolving && (Found->bResolved || Found->bFailed)))
			{
				It.RemoveCurrent();
				continue;
			}
			const FRecord& Record = *Found;
			if (Record.bResolved || Record.bResolving || Record.bFailed || Record.NextResolveAt > Now)
			{
				continue;
			}
			bool bAlreadySeen = false;
			Seen.Add(Record.Id, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				if (NearCount[0].Contains(*It))
				{
					Near[0].Add(Record.Id);
				}
				else if (NearCount[1].Contains(*It))
				{
					Near[1].Add(Record.Id);
				}
				else
				{
					ByTier[FMath::Min<uint8>(Record.Tier, MantleAssetTiers::Last)].Add(Record.Id);
				}
			}
		}
		TArray<FString> Ids;
		TSet<FString> Asked;
		for (const TArray<FString>& Row : Near)
		{
			for (const FString& Id : Row)
			{
				if (Ids.Num() < FMantleApiClient::MaxIdsPerResolve)
				{
					Ids.Add(Id);
					Asked.Add(Id);
				}
			}
		}
		for (const TArray<FString>& Tier : ByTier)
		{
			for (const FString& Id : Tier)
			{
				if (Ids.Num() >= FMantleApiClient::MaxIdsPerResolve)
				{
					break;
				}
				Asked.Add(Id);
				Ids.Add(Id);
			}
		}
		if (Ids.IsEmpty())
		{
			return;
		}
		for (const FString& Key : ResolveWaiting)
		{
			FRecord* Record = Records.Find(Key);
			if (Record && !Record->bResolved && !Record->bResolving && !Record->bFailed && Asked.Contains(Record->Id))
			{
				Record->bResolving = true;
				++Record->ResolveAttempts;
			}
		}
		++ResolvesInFlight;
		const TSharedRef<FCompletionQueue, ESPMode::ThreadSafe> Queue = Completions;
		Resolver->Resolve(Ids, [Queue, Ids](const FMantleAssetResolveResult& Resolved)
		{
			Queue->Push([Ids, Resolved](FMantlePlaceAssets& Self) { Self.OnResolved(Ids, Resolved); });
		});
	}
}

void FMantlePlaceAssets::OnResolved(const TArray<FString>& Ids, const FMantleAssetResolveResult& Resolved)
{
	--ResolvesInFlight;
	const double Now = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		NotePumpItem(EPumpStep::Completions, FPlatformTime::Seconds() - Now, nullptr, FString::Printf(TEXT("resolve answer for %d ids"), Ids.Num()));
	};

	TMap<FString, const FMantleUploadedAsset*> ById;
	for (const FMantleUploadedAsset& Asset : Resolved.Assets)
	{
		ById.Add(Asset.Id, &Asset);
		// Answers not asked for (a material's textures) are kept for the records they will become.
		ResolvedCache.Add(Asset.Id, Asset);
	}
	const TSet<FString> Missing(Resolved.Missing);
	const TSet<FString> Asked(Ids);

	// Keys first: applying an answer may add texture records, which must not happen mid-iteration.
	TArray<FString> Keys;
	for (const FString& Key : ResolveWaiting)
	{
		const FRecord* Record = Records.Find(Key);
		if (Record && Record->bResolving && Asked.Contains(Record->Id))
		{
			Keys.Add(Key);
		}
	}
	for (const FString& Key : Keys)
	{
		FRecord* Record = Records.Find(Key);
		if (!Record)
		{
			continue;
		}
		Record->bResolving = false;
		if (const FMantleUploadedAsset* const* Asset = ById.Find(Record->Id))
		{
			ApplyResolved(*Record, **Asset);
		}
		else if (Missing.Contains(Record->Id))
		{
			FailRecord(*Record, TEXT("does not exist (it may have been taken down)"));
		}
		else
		{
			FString Why = !Resolved.bSuccess ? Resolved.Error : Resolved.Failed.FindRef(Record->Id);
			if (Why.IsEmpty())
			{
				Why = TEXT("the API did not answer for it");
			}
			const bool bForNow = !Resolved.bSuccess
				&& (Resolved.StatusCode == 0 || Resolved.StatusCode >= 500 || Resolved.StatusCode == 408 || Resolved.StatusCode == 429);
			if (Record->ResolveAttempts >= Settings.MaxResolveAttempts + (bForNow ? Settings.MaxNetworkRetries : 0))
			{
				FailRecord(*Record, FString::Printf(TEXT("could not be resolved: %s"), *Why));
			}
			else
			{
				Record->NextResolveAt = Now + static_cast<double>(Record->ResolveAttempts);
				UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS retrying %s %s: %s"), KindName(Record->Kind), *Record->Id, *Why);
			}
		}
	}
}

void FMantlePlaceAssets::ApplyResolved(FRecord& Record, const FMantleUploadedAsset& InAsset)
{
	// A weapon's attachment may be a mesh or a skeletal mesh; the API says which. This record was made as a mesh: swap
	// it for a skeletal mesh one and let that one take the answer. Nothing touches Record after, which the swap removes.
	if (Record.Kind == EAssetKind::Mesh && Record.bMeshOrSkeletal && InAsset.Kind.Equals(KindName(EAssetKind::SkeletalMesh), ESearchCase::CaseSensitive))
	{
		const FString SwappedId = Record.Id;
		const FMantleUploadedAsset Answer = InAsset;
		Records.Remove(RecordKey(SwappedId, EAssetKind::Mesh, EMantleTextureRole::Color));
		ApplyResolved(EnsureRecord(SwappedId, EAssetKind::SkeletalMesh), Answer);
		return;
	}
	// #189: a cell material's texture is built from its low companion first (its cooked file's mips from 512 down); the full file is built only while something
	// near wants it (UpdateTextureDetail, which calls this again with bFullPass for the full build).
	// A texture with no companion on the server (cooked before low files, or a place not republished since) is cut on the client from its full file: the same download,
	// a build of its own (the cut variant), and the full build shares the bytes when something comes near.
	const bool bUseLow = Record.Kind == EAssetKind::Texture && Record.bStreamed && !Record.bFullPass && !Record.bLowFailed;
	const bool bClientCut = bUseLow && !InAsset.HasLowTexture();
	FMantleUploadedAsset LowAnswer;
	if (bUseLow && !bClientCut)
	{
		LowAnswer = InAsset;
		LowAnswer.Url = InAsset.LowUrl;
		LowAnswer.CookedHash = InAsset.LowCookedHash;
		LowAnswer.CookedBytes = InAsset.LowCookedBytes;
	}
	if (!Record.bFullPass)
	{
		Record.bLowTexture = bUseLow;
	}
	// The client's cut reads the full file: only a companion on the server has its own answer.
	const FMantleUploadedAsset& Asset = bUseLow && !bClientCut ? LowAnswer : InAsset;
	const TCHAR* Expected = (Record.Kind == EAssetKind::TerrainWeights || Record.Kind == EAssetKind::VoxelTile) ? KindName(EAssetKind::Texture) : KindName(Record.Kind);
	if (!Asset.Kind.Equals(Expected, ESearchCase::CaseSensitive))
	{
		FailRecord(Record, FString::Printf(TEXT("is a %s, not a %s"), *Asset.Kind, Expected));
		return;
	}
	if (Asset.IsRejected())
	{
		FailRecord(Record, Asset.CookError.IsEmpty() ? FString(TEXT("was rejected")) : FString::Printf(TEXT("was rejected: %s"), *Asset.CookError));
		return;
	}
	if (!Asset.IsApproved())
	{
		FailRecord(Record, FString::Printf(TEXT("is not approved (status %s)"), *Asset.Status));
		return;
	}
	if (Asset.Url.IsEmpty())
	{
		FailRecord(Record, TEXT("has no download URL"));
		return;
	}
	FMantleContentHash Hash;
	FString HashError;
	if (!FMantleContentHash::Parse(Asset.CookedHash, Hash, &HashError))
	{
		FailRecord(Record, FString::Printf(TEXT("has no cooked hash to verify its download against (%s)"), *HashError));
		return;
	}

	FBuildKey Key;
	Key.Hash = Hash;
	Key.Kind = Record.Kind;
	Key.Variant = static_cast<uint8>(Record.Kind == EAssetKind::Mesh ? (Record.bCollision ? 1 : 0)
		: Record.Kind == EAssetKind::Texture ? static_cast<int32>(Record.Role) | (bClientCut ? MantlePlaceAssetsPrivate::TextureCutVariant : 0)
		: Record.Kind == EAssetKind::TerrainWeights ? (Record.bKeepPixels ? 1 : 0) : 0);
	// One object, one build: a mesh made solid after it was built is the same object under both mesh variants. Two builds of it would count its Nanite pages twice.
	bool bJoinedOtherVariant = false;
	if (!Record.bSolidPass && Key.Kind == EAssetKind::Mesh && !Builds.Contains(Key))
	{
		FBuildKey Other = Key;
		Other.Variant ^= 1;
		if (FBuild* Twin = Builds.Find(Other); Twin && Twin->State == EBuildState::Ready && Twin->Object)
		{
			const TWeakObjectPtr<UObject>* Alive = MantlePlaceAssetsPrivate::GBuiltObjects.Find(
				FString::Printf(TEXT("%s:%d:%d"), *Hash.ToHex(), static_cast<int32>(Key.Kind), static_cast<int32>(Key.Variant)));
			if ((Alive && Alive->Get() == Twin->Object.Get()) || (bStreaming && Twin->bSolid))
			{
				// Joined for a collision user: the object under this key is solid (another set attached its body), though this set's build does not know it yet.
				Twin->bSolid |= Key.Variant == 1;
				Key = Other;
				bJoinedOtherVariant = true;
			}
		}
	}
	Record.bResolved = true;
	if (Record.bSolidPass)
	{
		// The collision part: a second build hung on the record; Build stays the mesh.
		Record.bSolidPass = false;
		Key.Kind = EAssetKind::MeshCollision;
		Key.Variant = 0;
		Record.SolidBuild = Key;
	}
	else
	{
		Record.Build = Key;
	}
	const FString RecordId = Record.Id;
	const EAssetKind RecordKind = Key.Kind;
	UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS resolved %s %s %s (%lld bytes)"), KindName(RecordKind), *RecordId, *Asset.CookedHash, Asset.CookedBytes);

	if (RecordKind == EAssetKind::Material && Asset.MaterialTextures.Num() > 0)
	{
		// Start on the textures now, from cookInfo; the document confirms them once it is read.
		PendingMaterialTextures.Emplace(RecordId, Asset.MaterialTextures);
	}

	// A failed collision part is never joined, even while another record still names it: the next user reads the file again.
	if (const FBuild* Failed = Builds.Find(Key); Failed && Failed->State == EBuildState::Failed && (Failed->RecordIds.IsEmpty() || Key.Kind == EAssetKind::MeshCollision))
	{
		// It failed for a record that has since left (a cell's small texture): whoever comes back for it gets a fresh try, not the old failure.
		EraseBuild(Key);
	}
	if (FBuild* Existing = Builds.Find(Key))
	{
		Existing->RecordIds.AddUnique(RecordId);
		// A model already near moves the build it joins up, with that build's side files.
		if (const FString Joined = RecordKey(RecordId, EAssetKind::Mesh, EMantleTextureRole::Color); RecordKind == EAssetKind::Mesh || RecordKind == EAssetKind::MeshCollision)
		{
			if (NearCount[0].Contains(Joined) || NearCount[1].Contains(Joined))
			{
				for (FNearHolder& Near : NearHolders)
				{
					if (!Near.bLeaving && Near.Marked.Contains(Joined))
					{
						MarkMesh(Near, RecordId);
					}
				}
				AddNear(Key);
			}
		}
		if (Existing->State == EBuildState::Queued)
		{
			Existing->Ref.Url = Asset.Url;
		}
		// Joined across variants: nothing builds, so this record's Nanite file is not read; it is let go if it is here already.
		if (const TPair<FString, FString>* Nanite = bJoinedOtherVariant ? MeshNanite.Find(RecordId) : nullptr)
		{
			DropNaniteFileIfUnused(Nanite->Key, FBuildKey());
		}
		return;
	}

	FBuild& Build = Builds.Add(Key);
	Build.Key = Key;
	Build.Id = RecordId;
	Build.RecordIds.Add(RecordId);
	Build.Ref.Hash = Hash;
	Build.Ref.Url = Asset.Url;
	Build.Ref.Bytes = FMath::Max<int64>(Asset.CookedBytes, 0);
	if (const TPair<FString, FString>* Lumen = RecordKind == EAssetKind::Mesh ? MeshLumen.Find(RecordId) : nullptr)
	{
		Build.LumenRecord = Lumen->Key;
		Build.LumenMeshTag = Lumen->Value;
	}
	if (const TPair<FString, FString>* Nanite = RecordKind == EAssetKind::Mesh ? MeshNanite.Find(RecordId) : nullptr)
	{
		Build.NaniteRecord = Nanite->Key;
		Build.NaniteMeshTag = Nanite->Value;
	}
	Store->Pin(Hash);
	Build.bPinned = true;
	if (!DemandHashes.Contains(Hash))
	{
		DemandHashes.Add(Hash);
		DemandBytes += Build.Ref.Bytes;
		Store->SetPlaceDemand(DemandBytes);
	}

	// An object an earlier set built from the same bytes, still alive: nothing to download or build.
	// A sound builds no object (its emitters make their own waves), nor does a clip (its decoded keys
	// are the build) or a heightfield (its decoded grid is the build), or terrain weights
	// (likewise), so none has anything to reuse.
	if (RecordKind != EAssetKind::MeshCollision && RecordKind != EAssetKind::Material && RecordKind != EAssetKind::Sound && RecordKind != EAssetKind::AnimClip
		&& RecordKind != EAssetKind::Heightfield && RecordKind != EAssetKind::TerrainWeights && RecordKind != EAssetKind::Lumen && RecordKind != EAssetKind::Nanite
		&& RecordKind != EAssetKind::VoxelWorld && RecordKind != EAssetKind::VoxelTile
		// A weapon is read again, not reused: queuing what its document names happens when it is decoded.
		&& RecordKind != EAssetKind::Weapon
		// Likewise a wheel: its mesh and materials are queued from its document when it is decoded.
		&& RecordKind != EAssetKind::Wheel)
	{
		const FString ObjectKey = FString::Printf(TEXT("%s:%d:%d"), *Hash.ToHex(), static_cast<int32>(Key.Kind), static_cast<int32>(Key.Variant));
		if (const TWeakObjectPtr<UObject>* Alive = MantlePlaceAssetsPrivate::GBuiltObjects.Find(ObjectKey); Alive && Alive->IsValid())
		{
			// A reused vehicle skips OnDecoded, where its materials and liveries are queued: queue them from the built
			// vehicle's document instead, at the next Pump (adding records here would move the one being applied).
			if (const UMantleBuiltVehicle* Reused = RecordKind == EAssetKind::Vehicle ? Cast<UMantleBuiltVehicle>(Alive->Get()) : nullptr)
			{
				FPendingVehicleLooks& Looks = PendingVehicleLooks.AddDefaulted_GetRef();
				Looks.VehicleId = RecordId;
				Looks.MaterialIds = Reused->Desc.MaterialIds();
				Looks.LiveryIds = Reused->Desc.Liveries;
				Looks.MeshIds = Reused->Desc.PartMeshIds();
				Looks.SoundIds = Reused->Desc.SoundIds();
			}
			// Its Nanite pages are in the engine's data while it lives, and this set holds it: counted as a built one's are.
			if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Alive->Get()); Mesh && RecordKind == EAssetKind::Mesh)
			{
				int32 RootPages = 0;
				int64 RootBytes = 0;
				FMantleRuntimeStaticMeshBuilder::GetNaniteAttached(*Mesh, RootPages, RootBytes);
				Build.NaniteRootPages = RootPages;
				NaniteRootPagesAttached += RootPages;
			}
			Build.bReused = true;
			Build.Detail = TEXT("reused from an earlier load");
			MarkReady(Build, Alive->Get());
			return;
		}
	}
	if (RecordKind == EAssetKind::Sound)
	{
		SoundFetchQueue.Add(Key);
		return;
	}
	// Kept in tier order: one sooner than the queue's last puts it out of order until StartFetches sorts it (stable: first asked first within a tier).
	if (!FetchQueue.IsEmpty() && TierOfBuild(Key) < TierOfBuild(FetchQueue.Last()))
	{
		bFetchOrderStale = true;
	}
	if (FBuild* Queued = Builds.Find(Key))
	{
		Queued->Times.Asked = Record.AskedAt;
		Queued->Times.Resolved = FPlatformTime::Seconds();
	}
	FetchQueue.Add(Key);
	AddNear(Key);
}

void FMantlePlaceAssets::QueueTexturesOf(const FString& MaterialId, const TMap<FString, FString>& SlotTextures)
{
	const FRecord* Material = Records.Find(RecordKey(MaterialId, EAssetKind::Material, EMantleTextureRole::Color));
	TGuardValue<uint8> Creating(CreatingTier, Material ? Material->Tier : MantleAssetTiers::Normal);
	for (const TPair<FString, FString>& Pair : SlotTextures)
	{
		EMantlePlaceTextureSlot Slot = EMantlePlaceTextureSlot::BaseColor;
		if (!MantlePlaceAssetsPrivate::SlotFromName(Pair.Key, Slot) || !IsUploadedId(Pair.Value))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS material %s names texture '%s' in slot '%s', which this build does not know; ignored"),
				*MaterialId, *Pair.Value, *Pair.Key);
			continue;
		}
		FRecord& Record = EnsureRecord(Pair.Value, EAssetKind::Texture, FMantlePlaceMaterials::RoleForSlot(Slot));
		if (bStreaming && bCompleted)
		{
			MaterialTextureKeys.FindOrAdd(MaterialId).AddUnique(RecordKey(Pair.Value, EAssetKind::Texture, FMantlePlaceMaterials::RoleForSlot(Slot)));
		}
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueLiveriesOf(const FString& VehicleId, const TArray<FString>& TextureIds)
{
	if (TextureIds.IsEmpty())
	{
		return;
	}
	if (!Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: it replicates a livery's index, never its pixels.
		return;
	}
	for (const FString& TextureId : TextureIds)
	{
		if (!IsUploadedId(TextureId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names livery '%s', which is not an uploaded id; ignored"),
				*VehicleId, *TextureId);
			continue;
		}
		// A livery is color with alpha as coverage (limits.json placeAssets.livery.role), read as a base color is.
		FRecord& Record = EnsureRecord(TextureId, EAssetKind::Texture, EMantleTextureRole::Color);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueMeshesOf(const FString& VehicleId, const TArray<FString>& MeshIds)
{
	if (MeshIds.IsEmpty() || !Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: a part neither collides nor weighs anything, so it needs none of them.
		return;
	}
	for (const FString& MeshId : MeshIds)
	{
		if (!IsUploadedId(MeshId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names part mesh '%s', which is not an uploaded id; ignored"),
				*VehicleId, *MeshId);
			continue;
		}
		// Its collision stays as the place asks for it (none, unless an entity uses the same mesh with collision).
		FRecord& Record = EnsureRecord(MeshId, EAssetKind::Mesh);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueSoundsOf(const FString& VehicleId, const TArray<FString>& SoundIds)
{
	if (SoundIds.IsEmpty() || !Settings.bRenderAssets)
	{
		// A dedicated server hears nothing: its cars' horns sound only on the clients.
		Result.SkippedSounds += SoundIds.Num();
		return;
	}
	for (const FString& SoundId : SoundIds)
	{
		if (!IsUploadedId(SoundId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names sound '%s', which is not an uploaded id; ignored"),
				*VehicleId, *SoundId);
			continue;
		}
		// The record an emitter's or the manifest's use of the same sound gets, so it is fetched once, after everything the
		// place waits for (it never holds the place up).
		FRecord& Record = EnsureRecord(SoundId, EAssetKind::Sound);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueMaterialsOf(const FString& VehicleId, const TArray<FString>& MaterialIds)
{
	if (!Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: the vehicle's body and physics are all it builds.
		Result.SkippedMaterials += MaterialIds.Num();
		return;
	}
	for (const FString& MaterialId : MaterialIds)
	{
		if (!IsUploadedId(MaterialId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS vehicle %s names material '%s', which is not an uploaded id; ignored"),
				*VehicleId, *MaterialId);
			continue;
		}
		FRecord& Record = EnsureRecord(MaterialId, EAssetKind::Material);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
}

void FMantlePlaceAssets::QueueWeaponPartsOf(const FString& WeaponId, const FMantleWeaponAsset& Named)
{
	// The weapon's mesh and attachments are needed everywhere: the definition is built from them on a dedicated server too.
	// An attachment is a mesh or a skeletal mesh, whichever the API answers (ApplyResolved swaps the record).
	const auto QueuePart = [this, &WeaponId](const FString& Id, const EAssetKind Kind, const bool bMeshOrSkeletal)
	{
		if (!IsUploadedId(Id))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS weapon %s names '%s', which is not an uploaded id; ignored"), *WeaponId, *Id);
			return;
		}
		FRecord& Record = EnsureRecord(Id, Kind);
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			Record.bMeshOrSkeletal = Record.bMeshOrSkeletal || bMeshOrSkeletal;
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	};
	QueuePart(Named.Mesh, EAssetKind::SkeletalMesh, false);
	for (const FString& Attachment : Named.Attachments)
	{
		// A mesh already prepared for the place, or a skeletal mesh already known, stays what it is.
		if (FindRecord(Attachment, EAssetKind::SkeletalMesh) || FindRecord(Attachment, EAssetKind::Mesh))
		{
			continue;
		}
		QueuePart(Attachment, EAssetKind::Mesh, true);
	}
	TArray<FString> MaterialIds;
	for (const FString& Material : Named.Materials)
	{
		if (!Material.IsEmpty())
		{
			MaterialIds.AddUnique(Material);
		}
	}
	// The attachments' own materials load beside the weapon's.
	for (const TPair<FString, TArray<FString>>& Attachment : Named.AttachmentMaterials)
	{
		for (const FString& Material : Attachment.Value)
		{
			if (!Material.IsEmpty())
			{
				MaterialIds.AddUnique(Material);
			}
		}
	}
	// A consumable's or an item's own clips (#333): played on its holder, and their lengths timed by the server (which reads only their headers).
	for (const FString& Clip : Named.Clips)
	{
		QueuePart(Clip, EAssetKind::AnimClip, false);
	}
	QueueMaterialsOf(WeaponId, MaterialIds);
	QueueSoundsOf(WeaponId, Named.Sounds);
	// The hotbar icon is a color texture, as a livery is; a dedicated server draws no hotbar and fetches none.
	if (!Named.Icon.IsEmpty())
	{
		QueueLiveriesOf(WeaponId, { Named.Icon });
	}
}

TArray<FString> FMantlePlaceAssets::QueueWheelPartsOf(const FString& WheelId, const FMantleWheelAsset& Named)
{
	TArray<FString> Parts;
	if (!Settings.bRenderAssets)
	{
		// A dedicated server draws nothing: a wheel is client-render-only, so it keeps the document and fetches no mesh,
		// material or texture bytes (the materials are counted as skipped).
		Result.SkippedMaterials += Named.Desc.MaterialIds.Num();
		return Parts;
	}
	if (IsUploadedId(Named.Desc.MeshId))
	{
		// No collision: a wheel on a car collides through the car's own physics.
		FRecord& Record = EnsureRecord(Named.Desc.MeshId, EAssetKind::Mesh);
		Parts.AddUnique(RecordKey(Named.Desc.MeshId, EAssetKind::Mesh, EMantleTextureRole::Color));
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
	for (const FString& MaterialId : Named.Desc.MaterialIds)
	{
		if (!IsUploadedId(MaterialId))
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS wheel %s names material '%s', which is not an uploaded id; ignored"), *WheelId, *MaterialId);
			continue;
		}
		FRecord& Record = EnsureRecord(MaterialId, EAssetKind::Material);
		Parts.AddUnique(RecordKey(MaterialId, EAssetKind::Material, EMantleTextureRole::Color));
		if (!Record.bResolved && !Record.bResolving && !Record.bFailed)
		{
			if (const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id))
			{
				const FMantleUploadedAsset Asset = *Cached;
				ApplyResolved(Record, Asset);
			}
		}
	}
	return Parts;
}
