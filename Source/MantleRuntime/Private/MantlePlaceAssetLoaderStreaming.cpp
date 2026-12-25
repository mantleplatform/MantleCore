// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"
#include "MantleFrameMarks.h"

#include "MantlePlaceAssetLoaderShared.h"
#include "MantleRuntime.h"

#include "Engine/Texture.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace MantlePlaceAssetsPrivate
{
	/** The time a pump spends dropping the records holders have let go (ProcessStreamedRecords), seconds: 2 ms, the same share of a frame as the cell streamer's own work budget. */
	constexpr double DropSliceSeconds = 0.002;
}

// ---- Streaming ----------------------------------------------------------------------------------------
// A set made by PrepareStreaming takes the meshes and materials of cells as they are wanted and gives them back when no cell wants them. Who wants what is FMantleCellAssetUse's;
// this is what that means for the records and builds. Everything runs on the game thread, from the caller or from Pump.

uint8 MantleAssetTiers::TierOfHolder(const int64 Holder, const TSet<int32>& UrgentSlots)
{
	const uint32 Cell = static_cast<uint32>(Holder & 0xffffffffll);
	if (Cell >= static_cast<uint32>(FarHolderBase))
	{
		return Last;
	}
	return UrgentSlots.Contains(static_cast<int32>(Holder >> 32)) ? Urgent : Normal;
}

void FMantlePlaceAssets::AcquireEntityAssets(const int64 Holder, const TArray<FMantleEntity>& Entities)
{
	check(IsInGameThread());
	if (!bStreaming)
	{
		return;
	}
	if (CellUse.NeedsOf(Holder))
	{
		// A holder holds once: what it held before goes first.
		ReleaseEntityAssets(Holder);
	}
	TArray<FMantleCellAssetNeed> Needs;
	FMantleCellAssetUse::NeedsOf(Entities, Needs);
	if (!Settings.bRenderAssets)
	{
		Needs.RemoveAll([](const FMantleCellAssetNeed& Need) { return Need.bMaterial; });
	}
	TArray<FMantleCellAssetNeed> Started;
	CellUse.Acquire(Holder, Needs, Started);
	SettleCursors.Remove(Holder);
	const uint8 Tier = MantleAssetTiers::TierOfHolder(Holder, UrgentSlots);
	TGuardValue<uint8> Creating(CreatingTier, Tier);
	StartRecordsFor(Started);
	// Needs another holder asked for first keep their records: a sooner holder hastens them (and what they name) in the download.
	if (Tier < MantleAssetTiers::Last)
	{
		for (const FMantleCellAssetNeed& Need : Needs)
		{
			if (FRecord* Record = Records.Find(RecordKey(Need.Id, Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh, EMantleTextureRole::Color)))
			{
				HastenRecord(*Record, Tier);
			}
		}
	}
}

void FMantlePlaceAssets::HastenRecord(FRecord& Record, const uint8 Tier)
{
	if (Tier >= Record.Tier)
	{
		return;
	}
	Record.Tier = Tier;
	if (Record.Build.IsSet())
	{
		// Its build may be queued: StartFetches puts the queue back in order.
		bFetchOrderStale = true;
	}
	// A mesh is built with its Nanite and Lumen data, and a material with its textures: what it waits for comes as soon as it does.
	if (Record.Kind == EAssetKind::Mesh)
	{
		for (const TMap<FString, TPair<FString, FString>>* Side : { &MeshNanite, &MeshLumen })
		{
			if (const TPair<FString, FString>* Part = Side->Find(Record.Id))
			{
				if (FRecord* PartRecord = Records.Find(Part->Key))
				{
					HastenRecord(*PartRecord, Tier);
				}
			}
		}
	}
	else if (Record.Kind == EAssetKind::Material)
	{
		if (const TArray<FString>* TextureKeys = MaterialTextureKeys.Find(Record.Id))
		{
			for (const FString& TextureKey : *TextureKeys)
			{
				if (FRecord* Texture = Records.Find(TextureKey))
				{
					HastenRecord(*Texture, Tier);
				}
			}
		}
	}
}

uint8 FMantlePlaceAssets::TierOfBuild(const FBuildKey& Key) const
{
	const FBuild* Build = Builds.Find(Key);
	if (!Build)
	{
		return MantleAssetTiers::Normal;
	}
	uint8 Tier = MantleAssetTiers::Last;
	bool bAny = false;
	for (const FString& RecordId : Build->RecordIds)
	{
		// The records are by id; a texture's may be in more than one role.
		for (const EMantleTextureRole Role : { EMantleTextureRole::Color, EMantleTextureRole::Normal, EMantleTextureRole::Data })
		{
			if (const FRecord* Record = Records.Find(RecordKey(RecordId, Key.Kind, Role)))
			{
				Tier = FMath::Min(Tier, Record->Tier);
				bAny = true;
			}
			if (Key.Kind != EAssetKind::Texture)
			{
				break;
			}
		}
	}
	return bAny ? Tier : MantleAssetTiers::Normal;
}

void FMantlePlaceAssets::StartRecordsFor(const TArray<FMantleCellAssetNeed>& Needs)
{
	TArray<FString> NewMeshes;
	for (const FMantleCellAssetNeed& Need : Needs)
	{
		const EAssetKind Kind = Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh;
		const FString Key = RecordKey(Need.Id, Kind, EMantleTextureRole::Color);
		if (!Need.bMaterial && Need.bCollision)
		{
			MeshesNeedingCollision.Add(Need.Id);
		}
		// Wanted again before it was dropped.
		PendingDrops.Remove(Key);
		FRecord* Existing = Records.Find(Key);
		if (!Existing)
		{
			FRecord& Record = EnsureRecord(Need.Id, Kind);
			// A mesh some cell has needed with collision is made with it from the start when it is made again: it is built twice at most.
			Record.bCollision = !Need.bMaterial && (Need.bCollision || bScriptsMaySpawn || MeshesNeedingCollision.Contains(Need.Id));
			if (!Need.bMaterial)
			{
				NewMeshes.Add(Need.Id);
			}
			++StreamAcquired;
			continue;
		}
		if (!Need.bMaterial && Need.bCollision)
		{
			const bool bBuiltWithCollision = Existing->Build.IsSet() && (Existing->Build->Variant & 1) != 0;
			if (!Existing->bResolved)
			{
				// Not answered yet: the answer decides the build's key from this.
				Existing->bCollision = true;
			}
			else if (!bBuiltWithCollision && !Existing->bUpgradeToCollision && !Existing->UpgradeBuild.IsSet() && !Existing->bFailed)
			{
				Existing->bUpgradeToCollision = true;
				Existing->bUpgradeFailed = false;
				PendingUpgrades.Add(Key);
			}
		}
	}
	if (!NewMeshes.IsEmpty())
	{
		if (Settings.bRenderAssets)
		{
			AddLumenRecordsFor(StreamManifestById, NewMeshes);
		}
		if (Settings.bLoadNanite)
		{
			AddNaniteRecordsFor(StreamManifestById, NewMeshes);
		}
	}
}

void FMantlePlaceAssets::ReleaseEntityAssets(const int64 Holder)
{
	check(IsInGameThread());
	if (!bStreaming)
	{
		return;
	}
	TArray<FMantleCellAssetNeed> Ended;
	CellUse.Release(Holder, Ended);
	SettleCursors.Remove(Holder);
	for (const FMantleCellAssetNeed& Need : Ended)
	{
		const FString Key = RecordKey(Need.Id, Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh, EMantleTextureRole::Color);
		const FRecord* Record = Records.Find(Key);
		// The root's own records stay for as long as the place does. Not dropped here: a holder (a far set's twins, a cell) ends dozens of records at once and each drop erases builds,
		// side files and textures, a few milliseconds to tens each (one far set's release was a 355 ms tick, City Sample 2026-11-23). They wait in PendingDrops and go a few a pump
		// inside a time slice (ProcessStreamedRecords); a holder that wants one again before then takes it back (StartRecordsFor).
		if (Record && Record->bStreamed)
		{
			PendingDrops.Add(Key);
		}
	}
}

FMantlePlaceAssets::ENeedState FMantlePlaceAssets::NeedStateOf(const FMantleCellAssetNeed& Need) const
{
	const EAssetKind Kind = Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh;
	const FRecord* Record = Records.Find(RecordKey(Need.Id, Kind, EMantleTextureRole::Color));
	if (!Record)
	{
		return ENeedState::Pending;
	}
	if (Record->bFailed)
	{
		return ENeedState::Failed;
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	const bool bWantsCollision = !Need.bMaterial && Need.bCollision;
	if (bWantsCollision && Record->bUpgradeFailed)
	{
		return ENeedState::Failed;
	}
	if (!Build || (bWantsCollision && (Record->bUpgradeToCollision || Record->UpgradeBuild.IsSet())))
	{
		return ENeedState::Pending;
	}
	if (Build->State == EBuildState::Failed)
	{
		return ENeedState::Failed;
	}
	if (Build->State != EBuildState::Ready || !Build->Object)
	{
		return ENeedState::Pending;
	}
	if (Need.bMaterial)
	{
		// #189: a material something near wants at full detail waits for its full textures (the join's near cells come up sharp); a far one is ready on its low ones.
		for (const FString& TextureKey : Build->TextureRecords)
		{
			const FRecord* Texture = TextureKey.IsEmpty() ? nullptr : Records.Find(TextureKey);
			const FBuild* Full = Texture && Texture->bWantFull && Texture->FullBuild.IsSet() ? Builds.Find(Texture->FullBuild.GetValue()) : nullptr;
			if (Full && !Full->IsTerminal())
			{
				return ENeedState::Pending;
			}
		}
	}
	return ENeedState::Ready;
}

FMantlePlaceAssets::FHolderAssets FMantlePlaceAssets::GetHolderAssets(const int64 Holder) const
{
	FHolderAssets Out;
	const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Holder);
	if (!Needs)
	{
		return Out;
	}
	for (const FMantleCellAssetNeed& Need : *Needs)
	{
		switch (NeedStateOf(Need))
		{
		case ENeedState::Pending:
			Out.PendingIds.Add(Need.Id);
			break;
		case ENeedState::Failed:
			Out.FailedIds.Add(Need.Id);
			break;
		default:
			break;
		}
	}
	return Out;
}

bool FMantlePlaceAssets::IsHolderSettled(const int64 Holder) const
{
	const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Holder);
	if (!Needs)
	{
		return true;
	}
	// From where it stopped last time: the needs before it were ready or failed then.
	int32& Cursor = SettleCursors.FindOrAdd(Holder, 0);
	if (Cursor > Needs->Num())
	{
		Cursor = 0;
	}
	for (; Cursor < Needs->Num(); ++Cursor)
	{
		++SettleLookups;
		if (NeedStateOf((*Needs)[Cursor]) == ENeedState::Pending)
		{
			return false;
		}
	}
	// At the end: one look at all of them, as GetHolderAssets does (a need passed earlier may be pending again).
	for (int32 At = 0; At < Needs->Num(); ++At)
	{
		++SettleLookups;
		if (NeedStateOf((*Needs)[At]) == ENeedState::Pending)
		{
			Cursor = At;
			return false;
		}
	}
	return true;
}

FMantlePlaceAssets::FStreamedCounts FMantlePlaceAssets::GetStreamedCounts() const
{
	FStreamedCounts Counts;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		switch (Pair.Value.Kind)
		{
		case EAssetKind::Mesh: ++Counts.Meshes; break;
		case EAssetKind::Material: ++Counts.Materials; break;
		case EAssetKind::Texture: ++Counts.Textures; break;
		case EAssetKind::Nanite: ++Counts.NaniteFiles; break;
		default: break;
		}
	}
	Counts.WantedMeshes = CellUse.DistinctMeshes();
	Counts.WantedMaterials = CellUse.DistinctMaterials();
	Counts.Holders = CellUse.HolderCount();
	Counts.DropsWaiting = PendingDrops.Num() + PendingUpgrades.Num();
	Counts.Acquired = StreamAcquired;
	Counts.Dropped = StreamDropped;
	Counts.Pumps = StreamPumps;
	Counts.PumpSeconds = StreamPumpSeconds;
	Counts.WorstPumpSeconds = StreamWorstPumpSeconds;
	Counts.NaniteFilesBuilt = NaniteFilesBuiltCount;
	Counts.NaniteFileMisses = NaniteFileMisses;
	Counts.SlowestStep = SlowestStepName;
	Counts.SlowestStepSeconds = SlowestStepSeconds;
	Counts.RebuildsStarted = RebuildsStarted;
	Counts.RebuildsFinished = RebuildsFinished;
	Counts.Searches = TotalSearches;
	Counts.SearchSeconds = TotalSearchSeconds;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FBuild* Build = Pair.Value.Build.IsSet() ? Builds.Find(Pair.Value.Build.GetValue()) : nullptr;
		Counts.NaniteInFlight += (Pair.Value.Kind == EAssetKind::Nanite && !Pair.Value.bFailed && (!Build || !Build->IsTerminal())) ? 1 : 0;
		Counts.UpgradesInFlight += Pair.Value.UpgradeBuild.IsSet() ? 1 : 0;
		Counts.LowTextures += Pair.Value.bLowTexture ? 1 : 0;
		Counts.FullTexturesWanted += Pair.Value.bWantFull ? 1 : 0;
		Counts.FullTexturesShown += Pair.Value.bFullShown ? 1 : 0;
	}
	return Counts;
}

FString FMantlePlaceAssets::DescribeStreamedRecords() const
{
	FString Out;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
		Out += FString::Printf(TEXT("[%s %s streamed=%d state=%d named=%d] "), KindName(Record.Kind), *Record.Id.Right(4), Record.bStreamed ? 1 : 0, Build ? static_cast<int32>(Build->State) : -1,
			HasRecordName(Pair.Key) ? 1 : 0);
	}
	return Out;
}

EMantleLiveAssetState FMantlePlaceAssets::OnDemandStateOf(const FString& Id, const EAssetKind Kind)
{
	if (!bStreaming || !bCompleted)
	{
		return EMantleLiveAssetState::NotPrepared;
	}
	const FMantleAssetRef* const* Entry = StreamManifestById.Find(Id);
	if (!Entry || !IsUploadedId(Id))
	{
		return EMantleLiveAssetState::NotPrepared;
	}
	const bool bMesh = Kind == EAssetKind::Mesh && (*Entry)->Kind == EMantleAssetKind::StaticMesh;
	const bool bMaterial = Kind == EAssetKind::Material && (*Entry)->Kind == EMantleAssetKind::Material && Settings.bRenderAssets;
	if (!bMesh && !bMaterial)
	{
		return EMantleLiveAssetState::NotPrepared;
	}
	// A script may spawn a mesh with collision on (the default), so it is built with it; the demand is never given back while the place stands.
	FMantleCellAssetNeed Need;
	Need.Id = Id;
	Need.bMaterial = bMaterial;
	Need.bCollision = bMesh;
	TArray<FMantleCellAssetNeed> Needs;
	Needs.Add(Need);
	TArray<FMantleCellAssetNeed> Started;
	CellUse.Acquire(NextScriptHolder--, Needs, Started);
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS on demand: a script asked for %s %s, which no cell has loaded: fetching it"), KindName(Kind), *Id);
	StartRecordsFor(Started);
	return EMantleLiveAssetState::Loading;
}

bool FMantlePlaceAssets::IsRecordNamed(const FString& Key) const
{
	const double SearchStart = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		++PumpTimes.Searches;
		PumpTimes.SearchSeconds += FPlatformTime::Seconds() - SearchStart;
	};
	for (const TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		for (const FString& Name : Pair.Value.TextureRecords)
		{
			if (Name == Key)
			{
				return true;
			}
		}
		if (Pair.Value.PartRecords.Contains(Key))
		{
			return true;
		}
	}
	for (const TPair<FString, TPair<FString, FString>>& Pair : MeshNanite)
	{
		if (Pair.Value.Key == Key)
		{
			return true;
		}
	}
	for (const TPair<FString, TPair<FString, FString>>& Pair : MeshLumen)
	{
		if (Pair.Value.Key == Key)
		{
			return true;
		}
	}
	return false;
}

void FMantlePlaceAssets::AddRecordName(const FString& Key, const FString& NaniteMesh)
{
	if (Key.IsEmpty())
	{
		return;
	}
	FRecordNames& Names = RecordNames.FindOrAdd(Key);
	++Names.Count;
	if (!NaniteMesh.IsEmpty())
	{
		Names.NaniteMeshes.Add(NaniteMesh);
	}
}

void FMantlePlaceAssets::RemoveRecordName(const FString& Key, const FString& NaniteMesh)
{
	if (Key.IsEmpty())
	{
		return;
	}
	FRecordNames* Names = RecordNames.Find(Key);
	if (!ensureMsgf(Names, TEXT("MANTLE_PLACE_ASSETS record %s lost a name it never had"), *Key))
	{
		return;
	}
	if (!NaniteMesh.IsEmpty())
	{
		Names->NaniteMeshes.RemoveSingleSwap(NaniteMesh);
	}
	if (--Names->Count <= 0)
	{
		RecordNames.Remove(Key);
	}
}

void FMantlePlaceAssets::SetTextureRecord(FBuild& Build, const int32 Slot, const FString& Key)
{
	RemoveRecordName(Build.TextureRecords[Slot]);
	Build.TextureRecords[Slot] = Key;
	AddRecordName(Key);
}

void FMantlePlaceAssets::SetPartRecords(FBuild& Build, const TArray<FString>& Keys)
{
	for (const FString& Old : Build.PartRecords)
	{
		RemoveRecordName(Old);
	}
	Build.PartRecords = Keys;
	for (const FString& Key : Keys)
	{
		AddRecordName(Key);
	}
}

void FMantlePlaceAssets::RemoveBuild(const FBuildKey& Key)
{
	if (FBuild* Build = Builds.Find(Key))
	{
		for (int32 Slot = 0; Slot < MantlePlaceMaterialTextureCount; ++Slot)
		{
			SetTextureRecord(*Build, Slot, FString());
		}
		SetPartRecords(*Build, TArray<FString>());
		Builds.Remove(Key);
	}
}

void FMantlePlaceAssets::SetSideFile(TMap<FString, TPair<FString, FString>>& Side, const FString& MeshId, const FString& Key, const FString& MeshTag)
{
	ClearSideFile(Side, MeshId);
	Side.Add(MeshId, TPair<FString, FString>(Key, MeshTag));
	AddRecordName(Key, &Side == &MeshNanite ? MeshId : FString());
}

void FMantlePlaceAssets::ClearSideFile(TMap<FString, TPair<FString, FString>>& Side, const FString& MeshId)
{
	TPair<FString, FString> Old;
	if (Side.RemoveAndCopyValue(MeshId, Old))
	{
		RemoveRecordName(Old.Key, &Side == &MeshNanite ? MeshId : FString());
	}
}

TConstArrayView<FString> FMantlePlaceAssets::NaniteMeshesNaming(const FString& Key) const
{
	const FRecordNames* Names = RecordNames.Find(Key);
	return Names ? TConstArrayView<FString>(Names->NaniteMeshes) : TConstArrayView<FString>();
}

bool FMantlePlaceAssets::CheckRecordNames(FString& OutError) const
{
	// Counted again from everything that can name a record, as the table should have it.
	TMap<FString, FRecordNames> Counted;
	const auto Count = [&Counted](const FString& Key, const FString& NaniteMesh)
	{
		if (!Key.IsEmpty())
		{
			FRecordNames& Names = Counted.FindOrAdd(Key);
			++Names.Count;
			if (!NaniteMesh.IsEmpty())
			{
				Names.NaniteMeshes.Add(NaniteMesh);
			}
		}
	};
	for (const TPair<FBuildKey, FBuild>& Pair : Builds)
	{
		for (const FString& Name : Pair.Value.TextureRecords)
		{
			Count(Name, FString());
		}
		for (const FString& Name : Pair.Value.PartRecords)
		{
			Count(Name, FString());
		}
	}
	for (const TPair<FString, TPair<FString, FString>>& Pair : MeshNanite)
	{
		Count(Pair.Value.Key, Pair.Key);
	}
	for (const TPair<FString, TPair<FString, FString>>& Pair : MeshLumen)
	{
		Count(Pair.Value.Key, FString());
	}
	for (TPair<FString, FRecordNames>& Pair : Counted)
	{
		const FRecordNames* Names = RecordNames.Find(Pair.Key);
		if (!Names || Names->Count != Pair.Value.Count)
		{
			OutError = FString::Printf(TEXT("record %s is named %d time(s), the table says %d"), *Pair.Key, Pair.Value.Count, Names ? Names->Count : 0);
			return false;
		}
		TArray<FString> Kept = Names->NaniteMeshes;
		Kept.Sort();
		Pair.Value.NaniteMeshes.Sort();
		if (Kept != Pair.Value.NaniteMeshes)
		{
			OutError = FString::Printf(TEXT("Nanite record %s is named by meshes [%s], the table says [%s]"), *Pair.Key, *FString::Join(Pair.Value.NaniteMeshes, TEXT(",")), *FString::Join(Kept, TEXT(",")));
			return false;
		}
	}
	if (RecordNames.Num() != Counted.Num())
	{
		OutError = FString::Printf(TEXT("%d record(s) are named, the table holds %d"), Counted.Num(), RecordNames.Num());
		return false;
	}
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		if (HasRecordName(Pair.Key) != IsRecordNamed(Pair.Key))
		{
			OutError = FString::Printf(TEXT("record %s: the table and the full search disagree"), *Pair.Key);
			return false;
		}
	}
	return true;
}

void FMantlePlaceAssets::EraseBuild(const FBuildKey& Key)
{
	FBuild* Build = Builds.Find(Key);
	if (!Build)
	{
		return;
	}
	if (Build->RequestId != 0)
	{
		Store->Cancel(Build->RequestId);
		Build->RequestId = 0;
	}
	if (Build->bPinned)
	{
		Store->Unpin(Build->Key.Hash);
		Build->bPinned = false;
	}
	ReleaseNaniteFile(*Build);
	ReleasePending(*Build);
	NaniteRootPagesAttached -= Build->NaniteRootPages;
	Build->NaniteRootPages = 0;
	HeldTextureBytes -= Build->TextureBytes;
	Build->TextureBytes = 0;
	FetchQueue.RemoveSingle(Key);
	SoundFetchQueue.RemoveSingle(Key);
	DecodeQueue.RemoveSingle(Key);
	BuildQueue.RemoveSingle(Key);
	WaitingMaterials.RemoveSingle(Key);
	if (Key.Kind == EAssetKind::Material)
	{
		for (const FString& TextureKey : Build->TextureRecords)
		{
			if (TArray<TPair<FBuildKey, int32>>* Users = TextureUsers.Find(TextureKey))
			{
				Users->RemoveAll([&Key](const TPair<FBuildKey, int32>& User) { return User.Key == Key; });
				if (Users->IsEmpty())
				{
					TextureUsers.Remove(TextureKey);
				}
			}
		}
	}
	RemoveBuild(Key);
}

void FMantlePlaceAssets::DropDependentRecord(const FString& Key, const bool bForce)
{
	const FRecord* Dependent = Records.Find(Key);
	if (!Dependent || (!Dependent->bStreamed && !bForce) || (HasRecordName(Key) && !bForce))
	{
		return;
	}
	if (bForce)
	{
		// The first build of a mesh made again still names its Nanite file; the file is gone and the second build must read it afresh.
		ForcedDrops.Add(Key);
	}
	if (!DropRecord(Key))
	{
		if (bForce)
		{
			// The record is still being fetched: that fetch is the one the second build waits for, so it is neither dropped now nor later when it is done.
			ForcedDrops.Remove(Key);
		}
		else
		{
			PendingDrops.Add(Key);
		}
	}
}

bool FMantlePlaceAssets::DropRecord(const FString& Key)
{
	FRecord* Record = Records.Find(Key);
	if (!Record)
	{
		return true;
	}
	const EAssetKind Kind = Record->Kind;
	const bool bMeshOrMaterial = Kind == EAssetKind::Mesh || Kind == EAssetKind::Material;
	// Wanted again, or named again by a build that came after: nothing to drop.
	if (bMeshOrMaterial ? CellUse.Users(Record->Id, Kind == EAssetKind::Material) > 0 : (!ForcedDrops.Contains(Key) && HasRecordName(Key)))
	{
		ForcedDrops.Remove(Key);
		return true;
	}
	if (Record->bResolving)
	{
		return false;
	}
	const TOptional<FBuildKey> BuildKey = Record->Build;
	FBuild* Build = BuildKey.IsSet() ? Builds.Find(BuildKey.GetValue()) : nullptr;
	if (Build && !Build->IsTerminal())
	{
		return false;
	}
	const FBuild* UpgradeBuild = Record->UpgradeBuild.IsSet() ? Builds.Find(Record->UpgradeBuild.GetValue()) : nullptr;
	if (UpgradeBuild && !UpgradeBuild->IsTerminal())
	{
		return false;
	}
	const FBuild* FullTextureBuild = Record->FullBuild.IsSet() ? Builds.Find(Record->FullBuild.GetValue()) : nullptr;
	if (FullTextureBuild && !FullTextureBuild->IsTerminal())
	{
		return false;
	}
	const FString Id = Record->Id;
	// #189: a texture's full build goes with it (nothing names the record any more, so no material draws it).
	if (Record->FullBuild.IsSet())
	{
		const FBuildKey FullKey = Record->FullBuild.GetValue();
		Record->FullBuild.Reset();
		if (FBuild* Full = Builds.Find(FullKey))
		{
			Full->RecordIds.Remove(Id);
			if (Full->RecordIds.IsEmpty())
			{
				EraseBuild(FullKey);
			}
		}
		Record = Records.Find(Key);
		if (!Record)
		{
			return true;
		}
	}
	// What hangs on the record: a mesh's side files, a material's textures.
	TArray<FString> Dependents;
	if (Record->UpgradeBuild.IsSet())
	{
		const FBuildKey UpgradeKey = Record->UpgradeBuild.GetValue();
		if (FBuild* Second = Builds.Find(UpgradeKey))
		{
			Second->RecordIds.Remove(Id);
			if (Second->RecordIds.IsEmpty())
			{
				// The build with collision names the side files of the id that made it; they go with it unless something else names them.
				if (!Second->NaniteRecord.IsEmpty())
				{
					Dependents.AddUnique(Second->NaniteRecord);
				}
				if (!Second->LumenRecord.IsEmpty())
				{
					Dependents.AddUnique(Second->LumenRecord);
				}
				EraseBuild(UpgradeKey);
			}
		}
	}
	if (Kind == EAssetKind::Mesh)
	{
		if (const TPair<FString, FString>* Lumen = MeshLumen.Find(Id))
		{
			Dependents.Add(Lumen->Key);
		}
		if (const TPair<FString, FString>* Nanite = MeshNanite.Find(Id))
		{
			Dependents.Add(Nanite->Key);
		}
		ClearSideFile(MeshLumen, Id);
		ClearSideFile(MeshNanite, Id);
		// Two ids with the same bytes share one build, which names the side files of the id that made it: they go when the build does (not before another still names them).
		if (Build)
		{
			if (!Build->NaniteRecord.IsEmpty())
			{
				Dependents.AddUnique(Build->NaniteRecord);
			}
			if (!Build->LumenRecord.IsEmpty())
			{
				Dependents.AddUnique(Build->LumenRecord);
			}
		}
	}
	else if (Kind == EAssetKind::Material)
	{
		if (Build)
		{
			for (const FString& Texture : Build->TextureRecords)
			{
				if (!Texture.IsEmpty())
				{
					Dependents.Add(Texture);
				}
			}
		}
		// The textures its answer from the API started, which a material that failed before its document was read never named in its build.
		TArray<FString> Started;
		if (MaterialTextureKeys.RemoveAndCopyValue(Id, Started))
		{
			for (const FString& Texture : Started)
			{
				Dependents.AddUnique(Texture);
			}
		}
	}
	ForcedDrops.Remove(Key);
	Records.Remove(Key);
	if (Build)
	{
		Build->RecordIds.Remove(Id);
		if (Build->RecordIds.IsEmpty())
		{
			EraseBuild(BuildKey.GetValue());
		}
	}
	ResolvedCache.Remove(Id);
	PendingUpgrades.Remove(Key);
	StreamDropped += bMeshOrMaterial ? 1 : 0;
	for (const FString& Dependent : Dependents)
	{
		DropDependentRecord(Dependent, /*bForce*/ false);
	}
	return true;
}

bool FMantlePlaceAssets::UpgradeToCollision(FRecord& Record)
{
	if (Record.bResolving)
	{
		return false;
	}
	const TOptional<FBuildKey> OldKey = Record.Build;
	FBuild* Build = OldKey.IsSet() ? Builds.Find(OldKey.GetValue()) : nullptr;
	if (Build && !Build->IsTerminal())
	{
		return false;
	}
	const FString Id = Record.Id;
	const FString Key = RecordKey(Id, EAssetKind::Mesh, EMantleTextureRole::Color);
	Record.bCollision = true;
	Record.bUpgradeToCollision = false;
	const FMantleUploadedAsset* Cached = ResolvedCache.Find(Id);
	if (!Build || !Cached)
	{
		// Nothing built to keep, or nothing known to build from: the next resolve and build take it with collision.
		if (Build)
		{
			Record.bUpgradeFailed = true;
			UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL mesh %s: needed with collision, but its answer from the API is no longer known"), *Id);
		}
		return true;
	}
	// The mesh is built again, with its side files read again: the files of the first build are gone. The record keeps answering with the first build until the second is ready.
	TArray<FString> Dependents;
	if (const TPair<FString, FString>* Lumen = MeshLumen.Find(Id))
	{
		Dependents.Add(Lumen->Key);
	}
	if (const TPair<FString, FString>* Nanite = MeshNanite.Find(Id))
	{
		Dependents.Add(Nanite->Key);
	}
	ClearSideFile(MeshLumen, Id);
	ClearSideFile(MeshNanite, Id);
	for (const FString& Dependent : Dependents)
	{
		DropDependentRecord(Dependent, /*bForce*/ true);
	}
	TArray<FString> One;
	One.Add(Id);
	if (Settings.bRenderAssets)
	{
		AddLumenRecordsFor(StreamManifestById, One);
	}
	if (Settings.bLoadNanite)
	{
		AddNaniteRecordsFor(StreamManifestById, One);
	}
	FRecord* Again = Records.Find(Key);
	if (!Again)
	{
		return true;
	}
	const FMantleUploadedAsset Asset = *Cached;
	Again->Build.Reset();
	Again->bResolved = false;
	ApplyResolved(*Again, Asset);
	Again = Records.Find(Key);
	if (Again)
	{
		const TOptional<FBuildKey> NewKey = Again->Build;
		Again->Build = OldKey;
		Again->bResolved = true;
		Again->UpgradeBuild = NewKey;
	}
	return true;
}

bool FMantlePlaceAssets::FinishUpgrade(FRecord& Record)
{
	if (!Record.UpgradeBuild.IsSet())
	{
		return true;
	}
	const FBuildKey NewKey = Record.UpgradeBuild.GetValue();
	const FBuild* NewBuild = Builds.Find(NewKey);
	if (NewBuild && !NewBuild->IsTerminal())
	{
		return false;
	}
	const FString Id = Record.Id;
	const TOptional<FBuildKey> OldKey = Record.Build;
	if (NewBuild && NewBuild->State == EBuildState::Ready)
	{
		Record.Build = NewKey;
		if (OldKey.IsSet() && !(OldKey.GetValue() == NewKey))
		{
			if (FBuild* Old = Builds.Find(OldKey.GetValue()))
			{
				Old->RecordIds.Remove(Id);
				if (Old->RecordIds.IsEmpty())
				{
					const FString OldNanite = Old->NaniteRecord;
					const FString OldLumen = Old->LumenRecord;
					EraseBuild(OldKey.GetValue());
					// The first build's side-file records go with it unless the second names them.
					for (const FString& Side : { OldNanite, OldLumen })
					{
						if (!Side.IsEmpty())
						{
							DropDependentRecord(Side, /*bForce*/ false);
						}
					}
				}
			}
		}
	}
	else
	{
		// The first build stays; a user that needs collision is told the mesh failed (the reason is in the FAIL line the build logged).
		Record.bUpgradeFailed = true;
		if (FBuild* Second = Builds.Find(NewKey))
		{
			Second->RecordIds.Remove(Id);
			if (Second->RecordIds.IsEmpty())
			{
				const FString SecondNanite = Second->NaniteRecord;
				const FString SecondLumen = Second->LumenRecord;
				EraseBuild(NewKey);
				for (const FString& Side : { SecondNanite, SecondLumen })
				{
					if (!Side.IsEmpty())
					{
						DropDependentRecord(Side, /*bForce*/ false);
					}
				}
			}
		}
	}
	Record.UpgradeBuild.Reset();
	return true;
}

void FMantlePlaceAssets::SetTextureDetailReach(const double NearCm)
{
	const double Reach = FMath::Clamp(NearCm, 0.0, FullTextureNearCm);
	if (Reach != TextureNearCm)
	{
		TextureNearCm = Reach;
		// Looked at again on the next tick, not half a second later: a shorter reach is memory to give back.
		NextTextureDetailSeconds = 0.0;
	}
}

void FMantlePlaceAssets::UpdateTextureDetail()
{
	if (!bStreaming || !bCompleted || !TextureView.IsSet())
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_TextureDetail);
	const double Now = FPlatformTime::Seconds();
	if (!TextureDetailPass.bRunning && Now < NextTextureDetailSeconds)
	{
		return;
	}
	const double Deadline = Now + TextureDetailSliceSeconds;
	FTextureDetailPass& Pass = TextureDetailPass;
	if (!Pass.bRunning)
	{
		NextTextureDetailSeconds = Now + 0.5;
		Pass.bRunning = true;
		Pass.View = TextureView.GetValue();
		CellUse.GetHeld().GenerateKeyArray(Pass.Holders);
		Pass.Holder = Pass.Need = Pass.Record = 0;
		Pass.MaterialDistanceSq.Reset();
	}

	// How near each material's users stand: the nearest of its needs' bounds over every holder (a far set's needs carry none, so it never asks for full detail).
	// A holder that went since the pass began is passed over.
	for (; Pass.Holder < Pass.Holders.Num(); ++Pass.Holder, Pass.Need = 0)
	{
		const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Pass.Holders[Pass.Holder]);
		while (Needs && Pass.Need < Needs->Num())
		{
			const FMantleCellAssetNeed& Need = (*Needs)[Pass.Need++];
			if (Need.bMaterial && Need.Bounds.IsValid)
			{
				const double DistanceSq = Need.Bounds.ComputeSquaredDistanceToPoint(Pass.View);
				double& Nearest = Pass.MaterialDistanceSq.FindOrAdd(Need.Id, TNumericLimits<double>::Max());
				Nearest = FMath::Min(Nearest, DistanceSq);
			}
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return;
			}
		}
	}

	// Each low texture: wanted at full size within FullTextureNearCm, kept until past FullTextureFarCm (walking along the edge does not swap back and forth).
	// By index, so records may come and go between two slices: one that lands behind the index is seen by the next pass.
	while (Pass.Record < Records.GetMaxIndex())
	{
		const FSetElementId Id = FSetElementId::FromInteger(Pass.Record++);
		if (Records.IsValidId(Id))
		{
			const TPair<FString, FRecord>& Pair = Records.Get(Id);
			// A record that turned out whole (cut on the client, and already 512 or smaller) lets go of a full build it was given before that was known.
			if ((Pair.Value.bLowTexture || Pair.Value.FullBuild.IsSet()) && !Pair.Value.bFailed)
			{
				UpdateTextureDetailOf(FString(Pair.Key));
			}
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			return;
		}
	}
	Pass.bRunning = false;
}

double FMantlePlaceAssets::TextureDistanceSq(const FString& TextureKey) const
{
	double Nearest = TNumericLimits<double>::Max();
	if (const TArray<TPair<FBuildKey, int32>>* Users = TextureUsers.Find(TextureKey))
	{
		for (const TPair<FBuildKey, int32>& User : *Users)
		{
			if (const FBuild* Material = Builds.Find(User.Key))
			{
				// Ids with the same bytes share one build: the nearest user of any of them counts.
				for (const FString& MaterialId : Material->RecordIds)
				{
					if (const double* Found = TextureDetailPass.MaterialDistanceSq.Find(MaterialId))
					{
						Nearest = FMath::Min(Nearest, *Found);
					}
				}
			}
		}
	}
	return Nearest;
}

void FMantlePlaceAssets::UpdateTextureDetailOf(const FString& Key)
{
	FRecord* Record = Records.Find(Key);
	if (!Record)
	{
		return;
	}
	const double DistanceSq = TextureDistanceSq(Key);
	const double Edge = Record->bWantFull ? TextureNearCm * (FullTextureFarCm / FullTextureNearCm) : TextureNearCm;
	Record->bWantFull = Record->bLowTexture && !Record->bFullFailed && DistanceSq <= Edge * Edge;

	const FBuild* Full = Record->FullBuild.IsSet() ? Builds.Find(Record->FullBuild.GetValue()) : nullptr;
	if (Record->FullBuild.IsSet() && !Full)
	{
		// The full build was taken away under it (a download that answered 403 or 404 is let go): stay low.
		Record->FullBuild.Reset();
		Record->bFullShown = false;
		Record->bFullFailed = true;
		Record->bWantFull = false;
		return;
	}
	if (Full && Full->State == EBuildState::Failed)
	{
		Record->bFullFailed = true;
		Record->bWantFull = false;
	}
	if (Record->bWantFull)
	{
		if (!Record->FullBuild.IsSet())
		{
			if (!StartFullTexture(*Record))
			{
				if (FRecord* Again = Records.Find(Key))
				{
					Again->bFullFailed = true;
					Again->bWantFull = false;
				}
			}
			return;
		}
		if (!Record->bFullShown && Full && Full->State == EBuildState::Ready && Full->Object)
		{
			ShowTextureDetail(Key, *Record, /*bFull*/ true);
			Record->bFullShown = true;
		}
	}
	else if (Record->FullBuild.IsSet())
	{
		StopFullTexture(*Record);
	}
}

bool FMantlePlaceAssets::StartFullTexture(FRecord& Record)
{
	const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id);
	FMantleContentHash Hash;
	if (!Cached || Cached->Url.IsEmpty() || !FMantleContentHash::Parse(Cached->CookedHash, Hash))
	{
		return false;
	}
	const FString Key = RecordKey(Record.Id, EAssetKind::Texture, Record.Role);
	const FMantleUploadedAsset Answer = *Cached;
	const TOptional<FBuildKey> LowKey = Record.Build;
	// ApplyResolved makes the build (shared with another record of the same bytes and role, or reused from an earlier set) and points Build at it; Build goes back to the low one.
	Record.bFullPass = true;
	Record.Build.Reset();
	Record.bResolved = false;
	ApplyResolved(Record, Answer);
	FRecord* Again = Records.Find(Key);
	if (!Again)
	{
		return false;
	}
	Again->bFullPass = false;
	const TOptional<FBuildKey> FullKey = Again->Build;
	Again->Build = LowKey;
	Again->bResolved = true;
	if (!FullKey.IsSet() || Again->bFailed)
	{
		return false;
	}
	Again->FullBuild = FullKey;
	Again->bFullShown = false;
	UE_LOG(LogMantle, Verbose, TEXT("MANTLE_PLACE_ASSETS texture %s: full detail wanted (something within %.0f m)"), *Again->Id, TextureNearCm / 100.0);
	return true;
}

bool FMantlePlaceAssets::StopFullTexture(FRecord& Record)
{
	if (!Record.FullBuild.IsSet())
	{
		return true;
	}
	const FBuildKey FullKey = Record.FullBuild.GetValue();
	FBuild* Full = Builds.Find(FullKey);
	if (Full && !Full->IsTerminal())
	{
		return false;
	}
	const FString Key = RecordKey(Record.Id, EAssetKind::Texture, Record.Role);
	if (Record.bFullShown || Full)
	{
		// Every material that draws the full texture goes back to the low one, so the full one can be collected.
		ShowTextureDetail(Key, Record, /*bFull*/ false);
	}
	Record.bFullShown = false;
	Record.FullBuild.Reset();
	if (Full)
	{
		Full->RecordIds.Remove(Record.Id);
		if (Full->RecordIds.IsEmpty())
		{
			EraseBuild(FullKey);
		}
	}
	return true;
}

void FMantlePlaceAssets::ShowTextureDetail(const FString& Key, const FRecord& Record, const bool bFull)
{
	++FMantleFrameWork::Current().TextureSwaps;
	const FBuild* Low = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
	const FBuild* Full = Record.FullBuild.IsSet() ? Builds.Find(Record.FullBuild.GetValue()) : nullptr;
	UTexture* LowTexture = Low && Low->State == EBuildState::Ready ? Cast<UTexture>(Low->Object.Get()) : nullptr;
	UTexture* FullTexture = Full && Full->State == EBuildState::Ready ? Cast<UTexture>(Full->Object.Get()) : nullptr;
	if (!LowTexture || !FullTexture)
	{
		return;
	}
	const TArray<TPair<FBuildKey, int32>>* Users = TextureUsers.Find(Key);
	if (!Users)
	{
		return;
	}
	for (const TPair<FBuildKey, int32>& User : *Users)
	{
		const FBuild* Material = Builds.Find(User.Key);
		UMaterialInstanceDynamic* Instance = Material && Material->State == EBuildState::Ready ? Cast<UMaterialInstanceDynamic>(Material->Object.Get()) : nullptr;
		if (Instance)
		{
			FMantlePlaceMaterials::SwapSlotTexture(Instance, User.Value, bFull ? LowTexture : FullTexture, bFull ? FullTexture : LowTexture);
		}
	}
}

void FMantlePlaceAssets::ProcessStreamedRecords()
{
	if (!bStreaming || !bCompleted)
	{
		return;
	}
	if (!PendingDrops.IsEmpty())
	{
		// Inside a time slice, at least one a pump (a record whose build is still in flight stays and costs nothing, so a stuck one never holds the rest up).
		const double DropDeadline = FPlatformTime::Seconds() + MantlePlaceAssetsPrivate::DropSliceSeconds;
		bool bDroppedOne = false;
		const double DropStart = FPlatformTime::Seconds();
		// Every record search (IsRecordNamed) made while letting go: what the pump counted across this loop.
		const int32 SearchesBeforeDrops = PumpTimes.Searches;
		const double SearchSecondsBeforeDrops = PumpTimes.SearchSeconds;
		for (const FString& Key : PendingDrops.Array())
		{
			if (bDroppedOne && FPlatformTime::Seconds() >= DropDeadline)
			{
				break;
			}
			const double ItemStart = FPlatformTime::Seconds();
			if (DropRecord(Key))
			{
				PendingDrops.Remove(Key);
				bDroppedOne = true;
				NotePumpItem(EPumpStep::Drops, FPlatformTime::Seconds() - ItemStart, nullptr, Key);
			}
		}
		PumpTimes.Steps[static_cast<int32>(EPumpStep::Drops)].Seconds += FPlatformTime::Seconds() - DropStart;
		FMantleFrameWork::Current().DropSearches += PumpTimes.Searches - SearchesBeforeDrops;
		FMantleFrameWork::Current().DropSearchSeconds += PumpTimes.SearchSeconds - SearchSecondsBeforeDrops;
	}
	const int32 SearchesBeforeRebuilds = PumpTimes.Searches;
	const double SearchSecondsBeforeRebuilds = PumpTimes.SearchSeconds;
	ON_SCOPE_EXIT
	{
		FMantleFrameWork::Current().RebuildSearches += PumpTimes.Searches - SearchesBeforeRebuilds;
		FMantleFrameWork::Current().RebuildSearchSeconds += PumpTimes.SearchSeconds - SearchSecondsBeforeRebuilds;
	};
	if (!PendingUpgrades.IsEmpty())
	{
		for (const FString& Key : PendingUpgrades.Array())
		{
			FRecord* Record = Records.Find(Key);
			if (!Record)
			{
				PendingUpgrades.Remove(Key);
				continue;
			}
			if (!Record->UpgradeBuild.IsSet())
			{
				if (!Record->bUpgradeToCollision)
				{
					PendingUpgrades.Remove(Key);
					continue;
				}
				const double StartStart = FPlatformTime::Seconds();
				const bool bRebuilding = UpgradeToCollision(*Record);
				const double StartTook = FPlatformTime::Seconds() - StartStart;
				PumpTimes.Steps[static_cast<int32>(EPumpStep::RebuildStarts)].Seconds += StartTook;
				if (!bRebuilding)
				{
					continue;
				}
				++RebuildsStarted;
				NotePumpItem(EPumpStep::RebuildStarts, StartTook, nullptr, Key);
				Record = Records.Find(Key);
			}
			if (!Record || !Record->UpgradeBuild.IsSet())
			{
				PendingUpgrades.Remove(Key);
				continue;
			}
			const double FinishStart = FPlatformTime::Seconds();
			const bool bFinished = FinishUpgrade(*Record);
			const double FinishTook = FPlatformTime::Seconds() - FinishStart;
			PumpTimes.Steps[static_cast<int32>(EPumpStep::RebuildFinishes)].Seconds += FinishTook;
			if (bFinished)
			{
				++RebuildsFinished;
				NotePumpItem(EPumpStep::RebuildFinishes, FinishTook, nullptr, Key);
				PendingUpgrades.Remove(Key);
			}
		}
	}
}
