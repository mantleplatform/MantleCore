// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"

#include "MantleAnimClip.h"
#include "MantleMemoryTags.h"
#include "MantleMeshLumenData.h"
#include "MantleNaniteSideFile.h"
#include "MantlePlaceAssetLoaderShared.h"
#include "MantleRuntime.h"
#include "MantleRuntimeStaticMeshBuilder.h"
#include "MantleSkinnedMeshReader.h"
#include "MantleTerrainSurface.h"

#include "Algo/AllOf.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Tasks/Task.h"

namespace MantlePlaceAssetsPrivate
{
	EMantlePlaceTextureSlot SlotForRole(const EMantleTextureRole Role)
	{
		switch (Role)
		{
		case EMantleTextureRole::Normal: return EMantlePlaceTextureSlot::Normal;
		case EMantleTextureRole::Data: return EMantlePlaceTextureSlot::Orm;
		case EMantleTextureRole::Color:
		default: return EMantlePlaceTextureSlot::BaseColor;
		}
	}

	/** What a decoded skinned mesh holds in memory until the game thread builds it. */
	int64 SkinnedMeshBytes(const FMantleSkinnedMesh& Mesh)
	{
		SIZE_T Bytes = Mesh.Bones.GetAllocatedSize() + Mesh.ReferencePose.GetAllocatedSize();
		for (const FMantleSkinnedMeshLOD& LOD : Mesh.LODs)
		{
			Bytes += LOD.Positions.GetAllocatedSize() + LOD.Normals.GetAllocatedSize() + LOD.Tangents.GetAllocatedSize()
				+ LOD.UVs.GetAllocatedSize() + LOD.Indices.GetAllocatedSize() + LOD.InfluenceBones.GetAllocatedSize()
				+ LOD.InfluenceWeights.GetAllocatedSize() + LOD.HairCards.GetAllocatedSize();
		}
		return static_cast<int64>(Bytes);
	}
}

// ---- Fetch --------------------------------------------------------------------------------------------

TSet<FMantlePlaceAssets::FBuildKey> FMantlePlaceAssets::QueuedFilesWaitedFor() const
{
	TSet<FBuildKey> Needed;
	for (const FBuildKey& WaitingKey : WaitingMaterials)
	{
		const FBuild* Waiting = Builds.Find(WaitingKey);
		// Only a build that holds bytes while it waits can hold the budget shut.
		if (!Waiting || Waiting->State != EBuildState::WaitingForTextures || Waiting->PendingBytes <= 0)
		{
			continue;
		}
		const auto AddIfQueued = [this, &Needed](const FString& RecordKeyToCheck)
		{
			const FRecord* Record = RecordKeyToCheck.IsEmpty() ? nullptr : Records.Find(RecordKeyToCheck);
			const FBuild* Build = Record && Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
			if (Build && Build->State == EBuildState::Queued)
			{
				Needed.Add(Build->Key);
			}
		};
		for (const FString& TextureRecord : Waiting->TextureRecords)
		{
			AddIfQueued(TextureRecord);
		}
		for (const FString& PartRecord : Waiting->PartRecords)
		{
			AddIfQueued(PartRecord);
		}
	}
	return Needed;
}

TArray<FString> FMantlePlaceAssets::GetFetchLineForTests(int32& OutNotWaiting) const
{
	TArray<FString> Ids;
	OutNotWaiting = 0;
	for (int32 Tier = 0; Tier <= MantleAssetTiers::Last; ++Tier)
	{
		for (const FBuildKey& Key : FetchLines[Tier])
		{
			const FBuild* Build = Builds.Find(Key);
			if (Build && Build->State == EBuildState::Queued && Build->LineTier == Tier)
			{
				Ids.Add(Build->Id);
			}
			else
			{
				++OutNotWaiting;
			}
		}
	}
	return Ids;
}

void FMantlePlaceAssets::StartFetches()
{
	// Above MaxPendingBuildBytes only what a waiting build names starts (a mesh's Lumen and Nanite files): a decoded mesh holds its
	// bytes until those files settle, so enough waiting meshes would fill the budget and the files they wait for would never start
	// (OrbitalBase, 2026-11-22: every join stopped at 170 of 458 MB, nothing downloading, its meshes waiting for Nanite files still queued).
	TSet<FBuildKey> Needed;
	bool bNeededKnown = false;
	const double Now = FPlatformTime::Seconds();
	// Row -1: a usual queue. LineTier -1: not one of FetchLines. Starts at most Most, under Limit bytes held, and returns how many it started.
	auto StartFrom = [this, &Needed, &bNeededKnown, Now](TArray<FBuildKey>& Queue, const int32 Row, const int32 LineTier, const int64 Limit, const int32 Most)
	{
		int32 Started = 0;
		// Skipped for the budget, or waiting to be tried again: they keep their place at the front of the queue.
		TArray<FBuildKey> Held;
		// Their tier became later (a sooner holder's record left): they go to the front of that line.
		TArray<TPair<FBuildKey, uint8>> Later;
		int32 Next = 0;
		while (Next < Queue.Num() && Started < Most && FetchesInFlight < Settings.MaxOutstandingFetches)
		{
			if (PendingBuildBytes >= Limit)
			{
				if (!bNeededKnown)
				{
					Needed = QueuedFilesWaitedFor();
					bNeededKnown = true;
				}
				if (Needed.IsEmpty())
				{
					break;
				}
			}
			const FBuildKey Key = Queue[Next++];
			FBuild* Build = Builds.Find(Key);
			// An entry that no longer counts is dropped here, before the budget: none of a FetchLines entry is ever held, so none keeps the sounds waiting.
			if (!Build || Build->State != EBuildState::Queued || (LineTier >= 0 && Build->LineTier != LineTier))
			{
				continue;
			}
			const bool bOverBudget = PendingBuildBytes >= Limit;
			if (bOverBudget && !Needed.Contains(Key))
			{
				Held.Add(Key);
				continue;
			}
			// After the budget: it builds text keys, too much for every held near file every frame.
			if (Row >= 0 && NearRowOf(Key) != Row)
			{
				continue;
			}
			if (Build->NextFetchAt > Now)
			{
				// Waiting out a failed download: it keeps its place and holds nobody else up.
				Held.Add(Key);
				continue;
			}
			// Asked once, for a file about to start.
			if (const uint8 Tier = LineTier >= 0 ? TierOfBuild(Key) : 0; LineTier >= 0 && Tier > LineTier)
			{
				Build->LineTier = Tier;
				Later.Emplace(Key, Tier);
				continue;
			}
			if (bOverBudget)
			{
				Needed.Remove(Key);
				++FetchesOverBudget;
			}
			Build->State = EBuildState::Fetching;
			++FetchesInFlight;
			const TWeakPtr<FMantlePlaceAssets> Weak = AsShared();
			// A Nanite file is read from its place in the store (its head at load, a streamed page when the engine asks), never held in memory: the store verifies it (hashes the whole file once per process) and says where it is.
			Build->FetchStartedAt = FPlatformTime::Seconds();
			Build->Times.Fetch = Build->FetchStartedAt;
			// #189: so is a full-detail texture: the engine's streamer reads its top mips from the file when it wants them (a client-cut copy is decoded from the bytes).
			const bool bPathOnly = Key.Kind == EAssetKind::Nanite || (Key.Kind == EAssetKind::Texture && !MantlePlaceAssetsPrivate::IsTextureCut(Key.Variant));
			++PumpTimes.Steps[static_cast<int32>(EPumpStep::Fetches)].Items;
			Build->RequestId = Store->Request(Build->Ref, bPathOnly ? EMantleAssetLoad::PathOnly : EMantleAssetLoad::Bytes, FMantleAssetDone::CreateLambda(
				[Weak, Key](const FMantleAssetResult& Fetched)
				{
					if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
					{
						Pinned->OnFetched(Key, Fetched);
					}
				}));
			if (Row >= 0)
			{
				Store->Raise(Build->Ref.Hash);
			}
			++Started;
		}
		Queue.RemoveAt(0, Next, EAllowShrinking::No);
		Queue.Insert(Held, 0);
		for (int32 Index = Later.Num() - 1; Index >= 0; --Index)
		{
			FetchLines[Later[Index].Value].Insert(Later[Index].Key, 0);
		}
		return Started;
	};
	const double FetchStart = FPlatformTime::Seconds();
	// Near first, NearFetchRound of them to one of the usual queue. The count carries over frames: with one slot freeing at a time the usual queue still has its turn.
	// A queue that started none is not tried again this frame.
	const int64 Limit = Settings.MaxPendingBuildBytes;
	const auto StartUsual = [this, &StartFrom, Limit](const int32 Most)
	{
		int32 Started = 0;
		for (int32 Tier = 0; Tier <= MantleAssetTiers::Last && Started < Most; ++Tier)
		{
			Started += StartFrom(FetchLines[Tier], -1, Tier, Limit, Most - Started);
		}
		return Started;
	};
	bool bTryFront = !NearFetch[0].IsEmpty();
	bool bTryNext = !NearFetch[1].IsEmpty();
	bool bTryMain = true;
	while (FetchesInFlight < Settings.MaxOutstandingFetches && (bTryFront || bTryNext))
	{
		if (NearFetchesInRound >= NearFetchRound)
		{
			NearFetchesInRound = 0;
			if (bTryMain)
			{
				bTryMain = StartUsual(1) > 0;
			}
			continue;
		}
		const int32 Room = NearFetchRound - NearFetchesInRound;
		if (bTryFront)
		{
			const int32 Started = StartFrom(NearFetch[0], 0, -1, Limit + NearFrontExtraBytes, Room);
			NearFetchesInRound += Started;
			bTryFront = Started > 0;
			continue;
		}
		const int32 Started = StartFrom(NearFetch[1], 1, -1, Limit, Room);
		NearFetchesInRound += Started;
		bTryNext = Started > 0;
	}
	StartUsual(MAX_int32);
	// Sounds only once everything the place waits for has started: audio never delays a join.
	if (Algo::AllOf(FetchLines, [](const TArray<FBuildKey>& Line) { return Line.IsEmpty(); }))
	{
		StartFrom(SoundFetchQueue, -1, -1, Limit, MAX_int32);
	}
	PumpTimes.Steps[static_cast<int32>(EPumpStep::Fetches)].Seconds += FPlatformTime::Seconds() - FetchStart;
}

void FMantlePlaceAssets::OnFetched(const FBuildKey& Key, const FMantleAssetResult& Fetched)
{
	--FetchesInFlight;
	FBuild* Build = Builds.Find(Key);
	if (!Build || Build->State != EBuildState::Fetching)
	{
		return;
	}
	Build->RequestId = 0;
	if (!Fetched.bSuccess)
	{
		// A 403 or 404 from the CDN usually means the signed URL expired: resolve once more for a fresh one.
		const bool bExpired = Fetched.StatusCode == 403 || Fetched.StatusCode == 404;
		if (bExpired && Key.Kind == EAssetKind::MeshCollision)
		{
			// The part hangs on its records' SolidBuild: asked for again once, while Build (the picture) stays and keeps answering.
			bool bAnyRetried = false;
			for (const TPair<FString, FRecord>& Pair : Records)
			{
				bAnyRetried |= Pair.Value.SolidBuild.IsSet() && Pair.Value.SolidBuild.GetValue() == Key && Pair.Value.bSolidReresolved;
			}
			if (!bAnyRetried)
			{
				for (TPair<FString, FRecord>& Pair : Records)
				{
					FRecord& Record = Pair.Value;
					if (Record.SolidBuild.IsSet() && Record.SolidBuild.GetValue() == Key)
					{
						Record.SolidBuild.Reset();
						Record.bSolidReresolved = true;
						Record.bSolidPass = true;
						Record.bResolved = false;
						Record.ResolveAttempts = 0;
						Record.NextResolveAt = 0.0;
						ResolveWaiting.Add(Pair.Key);
					}
				}
				if (Build->bPinned)
				{
					Store->Unpin(Key.Hash);
				}
				UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS %s %s answered %d; resolving it again for a fresh URL"), KindName(Key.Kind), *Build->Id, Fetched.StatusCode);
				RemoveBuild(Key);
				return;
			}
		}
		else if (bExpired)
		{
			bool bAnyRetried = false;
			for (TPair<FString, FRecord>& Pair : Records)
			{
				if (Pair.Value.Build.IsSet() && Pair.Value.Build.GetValue() == Key && Pair.Value.bReresolved)
				{
					bAnyRetried = true;
				}
			}
			if (!bAnyRetried)
			{
				for (TPair<FString, FRecord>& Pair : Records)
				{
					FRecord& Record = Pair.Value;
					if (Record.Build.IsSet() && Record.Build.GetValue() == Key)
					{
						Record.Build.Reset();
						Record.bResolved = false;
						Record.bReresolved = true;
						Record.NextResolveAt = 0.0;
						ResolveWaiting.Add(Pair.Key);
					}
				}
				if (Build->bPinned)
				{
					Store->Unpin(Key.Hash);
				}
				UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS %s %s answered %d; resolving it again for a fresh URL"),
					KindName(Key.Kind), *Build->Id, Fetched.StatusCode);
				RemoveBuild(Key);
				return;
			}
		}
		if (Fetched.bTransient && Build->FetchFailures < Settings.MaxNetworkRetries)
		{
			// The network or the server, not the file: asked for again after a growing wait.
			++Build->FetchFailures;
			const double Wait = FMantleAssetStoreSettings::RetryDelay(Build->FetchFailures, 2.0, 30.0, Fetched.RetryAfterSeconds);
			Build->NextFetchAt = FPlatformTime::Seconds() + Wait;
			Build->State = EBuildState::Queued;
			if (Key.Kind == EAssetKind::Sound)
			{
				SoundFetchQueue.Add(Key);
			}
			else
			{
				AddToFetchLine(Key);
			}
			AddNear(Key);
			UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS %s %s could not be downloaded (%s); trying again in %.0f s"), KindName(Key.Kind), *Build->Id, *Fetched.Error, Wait);
			return;
		}
		FailBuild(*Build, FString::Printf(TEXT("could not be downloaded: %s"), *Fetched.Error));
		return;
	}
	Build->bFromCache = Fetched.bFromCache;
	if (!Fetched.bFromCache)
	{
		DownloadedBytes += Fetched.SizeBytes;
	}
	Build->Bytes = Fetched.Bytes;
	if (Key.Kind == EAssetKind::Texture && !Fetched.Bytes.IsValid())
	{
		Build->TexturePath = Fetched.Path;
	}
	if (Key.Kind == EAssetKind::Nanite)
	{
		// From the request to the answer: the download, when there was one, and the store's one hash of the whole file (once per process, in 1 MB pieces, nothing kept).
		Build->NanitePath = Fetched.Path;
		const double Ms = (FPlatformTime::Seconds() - Build->FetchStartedAt) * 1000.0;
		if (Fetched.bFromCache)
		{
			++NaniteCachedFetches;
			NaniteCachedFetchMs += Ms;
			NaniteCachedFetchWorstMs = FMath::Max(NaniteCachedFetchWorstMs, Ms);
			NaniteCachedFetchBytes += Fetched.SizeBytes;
		}
	}
	Build->PendingBytes = Fetched.SizeBytes;
	PendingBuildBytes += Build->PendingBytes;
	Build->State = EBuildState::Fetched;
	Build->Times.Fetched = FPlatformTime::Seconds();
	Build->Times.Unpack = 0.0;
	Build->Times.Ahead = DecodesStarted;
	Build->Times.AheadTextures = TextureDecodesStarted;
	Build->Times.AheadNear = NearDecodesStarted;
	(Key.Kind == EAssetKind::MeshCollision ? PartDecodeQueue : DecodeQueue).Add(Key);
	AddNear(Key);
}

// ---- Decode -------------------------------------------------------------------------------------------

void FMantlePlaceAssets::StartDecodes()
{
	using namespace MantlePlaceAssetsPrivate;

	const auto Unpackable = [this](const FBuildKey& Candidate, const int32 Row)
	{
		const FBuild* Found = Builds.Find(Candidate);
		return Found && Found->State == EBuildState::Fetched && (Row < 0 || NearRowOf(Candidate) == Row);
	};
	FBuildKey Key;
	bool bNear = false;
	// Files and collision parts have their own counts and lines, each near first.
	const auto TakeOne = [this, &Unpackable, &Key, &bNear]()
	{
		return (DecodesInFlight < Settings.MaxConcurrentDecodes && TakeNearTurn(NearDecode[0], NearDecode[1], DecodeQueue, NearDecodeTurn, Unpackable, Key, bNear))
			|| (PartDecodesInFlight < Settings.MaxConcurrentPartDecodes && TakeNearTurn(NearPartDecode[0], NearPartDecode[1], PartDecodeQueue, PartDecodeTurn, Unpackable, Key, bNear));
	};
	int32 FilesStarted = 0;
	while (TakeOne())
	{
		const bool bPart = Key.Kind == EAssetKind::MeshCollision;
		FilesStarted += bPart ? 0 : 1;
		++(bPart ? PartDecodeTurn : NearDecodeTurn);
		FBuild* Build = Builds.Find(Key);
		Build->State = EBuildState::Decoding;
		Build->Times.Unpack = FPlatformTime::Seconds();
		Build->Times.Ahead = DecodesStarted - Build->Times.Ahead;
		Build->Times.AheadTextures = TextureDecodesStarted - Build->Times.AheadTextures;
		Build->Times.AheadNear = NearDecodesStarted - Build->Times.AheadNear;
		NearDecodesStarted += bNear ? 1 : 0;
		++DecodesStarted;
		TextureDecodesStarted += Key.Kind == EAssetKind::Texture ? 1 : 0;
		++(bPart ? PartDecodesInFlight : DecodesInFlight);
		if (DecodeStartLog)
		{
			DecodeStartLog->Add(FString::Printf(TEXT("%s %s"), KindName(Key.Kind), *Build->Id));
		}
		++PumpTimes.Steps[static_cast<int32>(EPumpStep::Decodes)].Items;

		const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Bytes = MoveTemp(Build->Bytes);
		Build->Bytes.Reset();
		// #189: a Lumen file is an MLD3 (what the backend stores), unpacked and read by the decode task, with its distance field's rougher mips made, into here, which only the task
		// writes before it hands the build back; the mesh builds on the game thread only copy from it.
		using FLumenOut = TSharedPtr<const FMantlePreparedMeshLumen, ESPMode::ThreadSafe>;
		TSharedPtr<FLumenOut, ESPMode::ThreadSafe> LumenOut;
		if (Key.Kind == EAssetKind::Lumen)
		{
			LumenOut = MakeShared<FLumenOut, ESPMode::ThreadSafe>();
			Build->LumenFile = LumenOut;
		}
		// A Nanite file's head (its first piece, the fields and the root pages: about a MiB) is read and inflated by the decode task (a file read and an inflate are too long for the game thread) into this
		// array, and its table into this one, which only the task writes, before it hands the build back; the game thread reads them after (OnDecoded). The streamed pages stay in the file.
		TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> NaniteRaw;
		TSharedPtr<FMantleNaniteTable, ESPMode::ThreadSafe> NaniteTableOut;
		const FString NanitePath = Build->NanitePath;
		if (Key.Kind == EAssetKind::Nanite)
		{
			NaniteRaw = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
			NaniteTableOut = MakeShared<FMantleNaniteTable, ESPMode::ThreadSafe>();
			Build->NaniteFile = NaniteRaw;
			Build->NaniteTable = NaniteTableOut;
		}
		if (Key.Kind == EAssetKind::VoxelWorld || Key.Kind == EAssetKind::VoxelTile)
		{
			// Likewise; the voxel world reads its blocks and tiles on its own workers.
			Build->VoxelFile = Bytes;
		}
		// #189: a full-detail texture fetched as its place in the store: the task reads it for the engine's streamer (or whole, when it cannot stream).
		const FString TexturePath = Build->TexturePath;
		TSharedPtr<FMantleStreamedTexturePrep, ESPMode::ThreadSafe> StreamedOut;
		if (Key.Kind == EAssetKind::Texture && !TexturePath.IsEmpty())
		{
			StreamedOut = MakeShared<FMantleStreamedTexturePrep, ESPMode::ThreadSafe>();
			Build->Streamed = StreamedOut;
		}
		const int64 MaxTextureGpuBytes = Settings.MaxTextureGpuBytes;
		// A machine that draws nothing (a dedicated server) keeps only a clip's length (script API 1.113, ClipEnded), not its keys.
		const bool bClipHeaderOnly = !Settings.bRenderAssets;
		const TSharedRef<FCompletionQueue, ESPMode::ThreadSafe> Queue = Completions;
		// Background priority: the engine's foreground workers (two on this machine's default setup) run the renderer's visibility tasks, and a decode that holds them for 70 ms (a
		// 4 MB inflate, a 60,000-vertex mesh described) holds the render thread's frame with it.
		UE::Tasks::Launch(TEXT("MantlePlaceAssetDecode"), [Queue, Bytes, Key, MaxTextureGpuBytes, bClipHeaderOnly, NaniteRaw, NaniteTableOut, NanitePath, LumenOut, TexturePath, StreamedOut]()
		{
			LLM_SCOPE_BYTAG(Mantle_PlaceAssets);
			FDecodedAsset Asset;
			const TConstArrayView<uint8> View = Bytes.IsValid() ? TConstArrayView<uint8>(*Bytes) : TConstArrayView<uint8>();

			switch (Key.Kind)
			{
			case EAssetKind::Lumen:
			{
				TArray<uint8> Raw;
				if (!FMantleMeshLumenFile::Unpack(View, Raw, &Asset.Error))
				{
					Asset.Error = FString::Printf(TEXT("is %s"), Asset.Error.IsEmpty() ? TEXT("not an MLD3") : *Asset.Error);
				}
				else if (LumenOut.IsValid())
				{
					*LumenOut = FMantleMeshLumenFile::Prepare(Raw, &Asset.Error);
				}
				break;
			}

			case EAssetKind::VoxelWorld:
			case EAssetKind::VoxelTile:
				break;

			case EAssetKind::Nanite:
				// MNZ2: the table is checked from the file's size before anything is allocated or inflated (FMantleNaniteSideFile::ReadHead); only the head is read here, the MND1 in it is read by each mesh.
				if (!NaniteRaw.IsValid() || !NaniteTableOut.IsValid() || NanitePath.IsEmpty())
				{
					Asset.Error = TEXT("has nowhere to be read");
				}
				else
				{
					FMantleNaniteSideFile::ReadHead(NanitePath, *NaniteTableOut, *NaniteRaw, &Asset.Error);
				}
				break;

			case EAssetKind::Mesh:
			{
				Asset.MeshV2 = MakeShared<FMantleStaticMeshData>();
				if (!FMantleStaticMeshReader::Read(View, *Asset.MeshV2, &Asset.Error))
				{
					Asset.MeshV2.Reset();
				}
				else
				{
					// The mesh's drawing data is made here, off the game thread; the build there only hands it over. MeshBuildParams gives BuildOne the same settings.
					const FMantleStaticMeshBuildParams MeshParams = MantlePlaceAssetsPrivate::MeshBuildParams(Key.Variant);
					Asset.Prepared = MakeShared<FMantlePreparedStaticMesh>();
					if (!FMantleRuntimeStaticMeshBuilder::Prepare(*Asset.MeshV2, MeshParams, *Asset.Prepared, &Asset.Error))
					{
						Asset.MeshV2.Reset();
						Asset.Prepared.Reset();
					}
				}
				break;
			}

			case EAssetKind::MeshCollision:
			{
				// The file read again for its triangles and shapes only: no mesh descriptions.
				FMantleStaticMeshData Data;
				if (FMantleStaticMeshReader::Read(View, Data, &Asset.Error))
				{
					Asset.Collision = MakeShared<FMantlePreparedCollision>();
					if (!FMantleRuntimeStaticMeshBuilder::PrepareCollision(Data, *Asset.Collision, &Asset.Error))
					{
						Asset.Collision.Reset();
					}
				}
				break;
			}

			case EAssetKind::Material:
				Asset.Material = MakeShared<FMantlePlaceMaterialDesc>();
				if (!FMantlePlaceMaterials::ParseMaterial(View, *Asset.Material, &Asset.Error))
				{
					Asset.Material.Reset();
				}
				break;

			case EAssetKind::Texture:
			{
				FMantleTextureBuildParams Params;
				Params.Role = MantlePlaceAssetsPrivate::TextureRoleOf(Key.Variant);
				Params.MaxGpuBytes = MaxTextureGpuBytes;
				Params.LowTopDimension = MantlePlaceAssetsPrivate::IsTextureCut(Key.Variant) ? FMantlePlaceAssets::LowTextureMaxDimension : 0;
				TArray<uint8> FileBytes;
				TConstArrayView<uint8> Source = View;
				if (StreamedOut.IsValid())
				{
					// #189: streamed when the engine can stream it and the slot takes it as cooked: the role the slot wants (else the whole decode below says
					// which), and not a BC4 ORM, which PrepareForSlot expands to gray 8-bit color.
					FMantleStreamedTexturePrep Prep;
					if (FMantleRuntimeTextureBuilder::PrepareStreamed(TexturePath, Params, Prep) && Prep.Role == Params.Role
						&& !(Prep.Format == PF_BC4 && SlotForRole(Params.Role) == EMantlePlaceTextureSlot::Orm))
					{
						*StreamedOut = MoveTemp(Prep);
						break;
					}
					if (!FFileHelper::LoadFileToArray(FileBytes, *TexturePath))
					{
						Asset.Error = TEXT("could not be read from the store");
						break;
					}
					Source = FileBytes;
				}
				Asset.Texture = MakeShared<FMantleDecodedTexture>();
				if (!FMantleRuntimeTextureBuilder::Decode(Source, Params, *Asset.Texture, &Asset.Error)
					|| !FMantlePlaceMaterials::PrepareForSlot(SlotForRole(Params.Role), *Asset.Texture, &Asset.Error))
				{
					Asset.Texture.Reset();
				}
				break;
			}

			case EAssetKind::Sound:
			{
				// MAU1: the whole decode is a checked copy of the samples.
				const TSharedPtr<FMantleSoundData> Decoded = MakeShared<FMantleSoundData>();
				if (FMantleSoundReader::Read(View, *Decoded, &Asset.Error))
				{
					Asset.Sound = Decoded;
				}
				break;
			}

			case EAssetKind::SkeletalMesh:
			{
				// MSK1 role 3: a place skeletal mesh carrying its own skeleton. Avatar content is refused.
				FMantleSkinnedMeshReadResult Read = FMantleSkinnedMeshReader::Read(View);
				if (!Read.bSuccess)
				{
					Asset.Error = Read.Error;
				}
				else if (Read.Header.Role != EMantleSkinnedMeshRole::PlaceMesh)
				{
					Asset.Error = TEXT("is avatar content, not a place skeletal mesh");
				}
				else
				{
					Asset.Skinned = MakeShared<FMantleSkinnedMesh>(MoveTemp(Read.Mesh));
				}
				break;
			}

			case EAssetKind::AnimClip:
			{
				// MAN1 with its skeleton block. An emote (no skeleton of its own) is refused. A dedicated server reads the header
				// alone: how long the clip plays (FrameRate, FrameCount) and its skeleton, the bytes freed with the rest of the build.
				FMantleAnimClipReadResult Read = bClipHeaderOnly ? FMantleAnimClipReader::ReadHeader(View) : FMantleAnimClipReader::Read(View);
				if (!Read.bSuccess)
				{
					Asset.Error = Read.Error;
				}
				else if (!Read.Clip.HasSkeleton())
				{
					Asset.Error = TEXT("is an emote, not a place animation clip (it names no skeleton of its own)");
				}
				else
				{
					Asset.Clip = MakeShared<FMantleAnimClip>(MoveTemp(Read.Clip));
				}
				break;
			}

			case EAssetKind::Heightfield:
			{
				// MHF1: a checked copy of the heights; the place builder makes the meshes.
				const TSharedPtr<FMantleHeightfield> Decoded = MakeShared<FMantleHeightfield>();
				if (FMantleHeightfieldReader::Read(View, *Decoded, &Asset.Error))
				{
					Asset.Heightfield = Decoded;
				}
				break;
			}

			case EAssetKind::TerrainWeights:
			{
				// The weightmap's top level on the CPU (no mips, nothing uploaded), reduced to the
				// heaviest layer per texel; the pixels go when this task ends, unless it is a grass map
				// (variant 1), whose four channels are what the grass is sampled from.
				const bool bKeepPixels = Key.Variant == 1;
				FMantleTextureBuildParams Params;
				Params.Role = EMantleTextureRole::Data;
				Params.Mips = EMantleTextureMips::None;
				Params.MaxGpuBytes = MaxTextureGpuBytes;
				FMantleDecodedTexture Decoded;
				const TSharedPtr<FMantleTerrainWeights> Weights = MakeShared<FMantleTerrainWeights>();
				if (FMantleRuntimeTextureBuilder::Decode(View, Params, Decoded, &Asset.Error)
					&& FMantleTerrainWeights::FromDecodedTexture(Decoded, *Weights, &Asset.Error, bKeepPixels))
				{
					Asset.TerrainWeights = Weights;
				}
				break;
			}

			case EAssetKind::Vehicle:
			{
				// MVH1: the document and the body, read strictly; the game thread builds the mesh.
				const TSharedPtr<FMantleVehicleAsset> Read = MakeShared<FMantleVehicleAsset>();
				if (FMantleVehicleAssetReader::Read(View, *Read, Asset.Error))
				{
					Asset.Vehicle = Read;
				}
				break;
			}

			case EAssetKind::Weapon:
			{
				// MWP1: the weapon document, read strictly; the game thread wraps it.
				const TSharedPtr<FMantleWeaponAsset> Read = MakeShared<FMantleWeaponAsset>();
				if (FMantleWeaponAsset::Read(View, *Read, Asset.Error))
				{
					Asset.Weapon = Read;
				}
				break;
			}

			case EAssetKind::Wheel:
			{
				// MWL1: the wheel document, read strictly; the game thread wraps it once its mesh and materials settle.
				const TSharedPtr<FMantleWheelAsset> Read = MakeShared<FMantleWheelAsset>();
				if (FMantleWheelAsset::Read(View, *Read, Asset.Error))
				{
					Asset.Wheel = Read;
				}
				break;
			}
			}

			Queue->Push([Key, Asset](FMantlePlaceAssets& Self)
			{
				Self.OnDecoded(Key, Asset);
			});
		}, UE::Tasks::ETaskPriority::BackgroundNormal);
	}
	// Each new high is logged once, so a run's log shows whether the limit was reached and what it was.
	if (FilesStarted > MostFilesStartedInAPump)
	{
		MostFilesStartedInAPump = FilesStarted;
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS most files started unpacking in one pump so far: %d (limit %d)"), FilesStarted, Settings.MaxConcurrentDecodes);
	}
}

void FMantlePlaceAssets::OnDecoded(const FBuildKey& Key, const FDecodedAsset& Asset)
{
	const double DecodedStart = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		const FBuild* Decoded = Builds.Find(Key);
		NotePumpItem(EPumpStep::Completions, FPlatformTime::Seconds() - DecodedStart, KindName(Key.Kind), Decoded ? Decoded->Id : FString(TEXT("-")));
	};
	--(Key.Kind == EAssetKind::MeshCollision ? PartDecodesInFlight : DecodesInFlight);
	FBuild* Build = Builds.Find(Key);
	if (!Build || Build->State != EBuildState::Decoding)
	{
		return;
	}
	Build->Times.Unpacked = FPlatformTime::Seconds();
	// #149: a Lumen side file was read whole by the decode task; each mesh takes its own copy as it builds (FMantleMeshLumenFile::Take).
	if (Key.Kind == EAssetKind::Lumen)
	{
		if (!Asset.Error.IsEmpty() || !Build->LumenFile.IsValid() || !Build->LumenFile->IsValid())
		{
			FailBuild(*Build, Asset.Error.IsEmpty() ? FString(TEXT("is not a Lumen file this client reads (MLD3)")) : Asset.Error);
			return;
		}
		Build->Detail = FMantleMeshLumenFile::Describe(**Build->LumenFile);
		ReleasePending(*Build);
		QueueBuild(Key);
		return;
	}
	// A Nanite file is its head (read and inflated by the decode task) and its table, with the file's place in the store; each mesh reads the head as it builds (FMantleNaniteSideFile::Read)
	// and its page store reads the streamed pages from the file.
	if (Key.Kind == EAssetKind::Nanite)
	{
		const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> File = Build->NaniteFile;
		if (!Asset.Error.IsEmpty() || !File.IsValid() || File->Num() == 0 || !Build->NaniteTable.IsValid())
		{
			FailBuild(*Build, Asset.Error.IsEmpty() ? FString(TEXT("is not a Nanite file this client reads (MNZ2)")) : Asset.Error);
			return;
		}
		Build->Detail = FString::Printf(TEXT("MNZ2, %d streamed pages, head %.2f MB inflated, %.1f MB on disk"), Build->NaniteTable->PageCount(), File->Num() / 1048576.0, Build->Ref.Bytes / 1048576.0);
		// What the set holds of it: the head and the table (the streamed pages are not held).
		Build->NaniteHeld = File->Num() + Build->NaniteTable->GetAllocatedBytes();
		NaniteHeldBytes += Build->NaniteHeld;
		NaniteHeldPeakBytes = FMath::Max(NaniteHeldPeakBytes, NaniteHeldBytes);
		ReleasePending(*Build);
		QueueBuild(Key);
		return;
	}
	// A VoxelWorldData is its MBW1 bytes (only the magic is looked at here); a block tile is the texture's file.
	if (Key.Kind == EAssetKind::VoxelWorld || Key.Kind == EAssetKind::VoxelTile)
	{
		const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> File = Build->VoxelFile;
		if (!File.IsValid() || (Key.Kind == EAssetKind::VoxelWorld && (File->Num() < 4 || FMemory::Memcmp(File->GetData(), "MBW1", 4) != 0)))
		{
			FailBuild(*Build, TEXT("is not a block world file this client reads (MBW1)"));
			return;
		}
		Build->Detail = FString::Printf(TEXT("%s, %.1f KB"), Key.Kind == EAssetKind::VoxelWorld ? TEXT("MBW1") : TEXT("block tile"), File->Num() / 1024.0);
		ReleasePending(*Build);
		QueueBuild(Key);
		return;
	}
	// #189: a streamed texture is its mip table and tail (read by the decode task); the build makes the texture the engine's streamer reads the rest of from the file.
	if (Key.Kind == EAssetKind::Texture && Asset.Error.IsEmpty() && !Asset.Texture && Build->Streamed.IsValid() && Build->Streamed->Mips.Num() > 0)
	{
		ReleasePending(*Build);
		Build->PendingBytes = Build->Streamed->GetAllocatedBytes();
		PendingBuildBytes += Build->PendingBytes;
		QueueBuild(Key);
		return;
	}
	Build->Streamed.Reset();
	if (!Asset.Error.IsEmpty()
		|| (!Asset.MeshV2 && !Asset.Texture && !Asset.Material && !Asset.Sound && !Asset.Skinned && !Asset.Clip && !Asset.Heightfield && !Asset.TerrainWeights && !Asset.Vehicle && !Asset.Weapon && !Asset.Wheel && !Asset.Collision))
	{
		FailBuild(*Build, FString::Printf(TEXT("could not be read: %s"), Asset.Error.IsEmpty() ? TEXT("unknown error") : *Asset.Error));
		return;
	}

	// What the game thread now holds is the decoded form, not the download.
	ReleasePending(*Build);
	Build->PendingBytes = Asset.Collision ? Asset.Collision->GetAllocatedBytes() : Asset.MeshV2 ? Asset.MeshV2->GetAllocatedBytes() + (Asset.Prepared ? Asset.Prepared->GetAllocatedBytes() : 0) : Asset.Texture ? Asset.Texture->GetGpuBytes() : Asset.Sound ? Asset.Sound->GetAllocatedBytes()
		: Asset.Skinned ? MantlePlaceAssetsPrivate::SkinnedMeshBytes(*Asset.Skinned) : Asset.Heightfield ? Asset.Heightfield->GetAllocatedBytes()
		: Asset.TerrainWeights ? static_cast<int64>(Asset.TerrainWeights->GetAllocatedBytes())
		: Asset.Vehicle && Asset.Vehicle->Body.LODs.Num() > 0 ? static_cast<int64>(Asset.Vehicle->Body.LODs[0].NumVertices()) * 64 : 0;
	PendingBuildBytes += Build->PendingBytes;
	Build->MeshV2 = Asset.MeshV2;
	Build->Prepared = Asset.Prepared;
	Build->Collision = Asset.Collision;
	Build->Texture = Asset.Texture;
	Build->Material = Asset.Material;
	Build->Sound = Asset.Sound;
	Build->Skinned = Asset.Skinned;
	Build->Clip = Asset.Clip;
	Build->Heightfield = Asset.Heightfield;
	Build->TerrainWeights = Asset.TerrainWeights;
	Build->Vehicle = Asset.Vehicle;
	Build->Weapon = Asset.Weapon;
	Build->Wheel = Asset.Wheel;

	if (Key.Kind == EAssetKind::Weapon)
	{
		// The document names the weapon's mesh, attachments, sounds and materials: they load beside it, as a vehicle's do.
		// Queued after this build is last touched: a cached answer adds builds, which may move it.
		if (!IsUploadedId(Asset.Weapon->Mesh))
		{
			FailBuild(*Build, FString::Printf(TEXT("names mesh '%s', which is not an uploaded skeletal mesh id"), *Asset.Weapon->Mesh));
			return;
		}
		const FMantleWeaponAsset Named = *Asset.Weapon;
		const FString WeaponId = Build->Id;
		QueueBuild(Key);
		QueueWeaponPartsOf(WeaponId, Named);
		return;
	}
	if (Key.Kind == EAssetKind::Wheel)
	{
		// The document names the wheel's mesh and materials: they load beside it (off a dedicated server, which keeps the
		// document alone), and the wheel builds once they settle, as a material waits for its textures. Queued after this build
		// is last touched: a cached answer adds builds, which may move it.
		const FMantleWheelAsset Named = *Asset.Wheel;
		const FString WheelId = Build->Id;
		const TArray<FString> Parts = QueueWheelPartsOf(WheelId, Named);
		FBuild* Again = Builds.Find(Key);
		if (!Again)
		{
			return;
		}
		if (Parts.IsEmpty())
		{
			QueueBuild(Key);
		}
		else
		{
			SetPartRecords(*Again, Parts);
			Again->State = EBuildState::WaitingForTextures;
			WaitingMaterials.Add(Key);
		}
		return;
	}
	if (Key.Kind == EAssetKind::Vehicle)
	{
		// The vehicle builds now; its materials, its parts' meshes and its horn's sound load beside
		// it, as a material's textures do. Queued after this build is last touched: a cached answer adds builds, which may move it.
		const TArray<FString> MaterialIds = Asset.Vehicle->Desc.MaterialIds();
		const TArray<FString> LiveryIds = Asset.Vehicle->Desc.Liveries;
		const TArray<FString> MeshIds = Asset.Vehicle->Desc.PartMeshIds();
		const TArray<FString> SoundIds = Asset.Vehicle->Desc.SoundIds();
		const FString VehicleId = Build->Id;
		QueueBuild(Key);
		QueueMaterialsOf(VehicleId, MaterialIds);
		QueueLiveriesOf(VehicleId, LiveryIds);
		QueueMeshesOf(VehicleId, MeshIds);
		QueueSoundsOf(VehicleId, SoundIds);
		return;
	}
	// #149: a mesh with a Lumen side file waits for it to settle, as a material waits for its textures (the record is
	// in the first texture slot the wait reads); then BuildOne reads it.
	if (Key.Kind == EAssetKind::Mesh && (!Build->LumenRecord.IsEmpty() || !Build->NaniteRecord.IsEmpty()))
	{
		// The Nanite file's record is in the second slot, so the mesh waits for both.
		SetTextureRecord(*Build, 0, Build->LumenRecord);
		SetTextureRecord(*Build, 1, Build->NaniteRecord);
		Build->State = EBuildState::WaitingForTextures;
		WaitingMaterials.Add(Key);
		return;
	}
	if (Key.Kind != EAssetKind::Material)
	{
		QueueBuild(Key);
		return;
	}

	// The document is the truth about the material's textures: one record per slot (a layer blend's
	// included), read with the slot's role. Their builds are added after this build is last
	// touched (adding may move it).
	TMap<FString, FString> SlotTextures;
	for (int32 Slot = 0; Slot < MantlePlaceMaterialTextureCount; ++Slot)
	{
		const FString& TextureId = Asset.Material->Textures[Slot];
		if (TextureId.IsEmpty())
		{
			continue;
		}
		const EMantlePlaceTextureSlot SlotEnum = static_cast<EMantlePlaceTextureSlot>(Slot);
		SetTextureRecord(*Build, Slot, RecordKey(TextureId, EAssetKind::Texture, FMantlePlaceMaterials::RoleForSlot(SlotEnum)));
		TextureUsers.FindOrAdd(Build->TextureRecords[Slot]).Emplace(Key, Slot);
		SlotTextures.Add(FMantlePlaceMaterials::SlotName(SlotEnum), TextureId);
	}
	Build->State = EBuildState::WaitingForTextures;
	WaitingMaterials.Add(Key);
	const FString MaterialId = Build->Id;
	QueueTexturesOf(MaterialId, SlotTextures);
}
