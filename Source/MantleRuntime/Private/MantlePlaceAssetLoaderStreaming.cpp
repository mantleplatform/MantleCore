// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"
#include "MantleFrameMarks.h"

#include "MantleMeshCollisionSource.h"
#include "MantlePlaceAssetLoaderShared.h"
#include "MantleRuntime.h"
#include "MantleRuntimeStaticMeshBuilder.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "HAL/PlatformTime.h"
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

void FMantlePlaceAssets::AcquireEntityAssets(const int64 Holder, const TArray<FMantleEntity>& Entities, const bool bLater)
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
	const uint8 Tier = bLater ? static_cast<uint8>(MantleAssetTiers::Last) : MantleAssetTiers::TierOfHolder(Holder, UrgentSlots);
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

void FMantlePlaceAssets::HastenHolder(const int64 Holder)
{
	check(IsInGameThread());
	const auto* Needs = CellUse.NeedsOf(Holder);
	if (!Needs)
	{
		return;
	}
	const uint8 Tier = MantleAssetTiers::TierOfHolder(Holder, UrgentSlots);
	for (const FMantleCellAssetNeed& Need : *Needs)
	{
		if (FRecord* Record = Records.Find(RecordKey(Need.Id, Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh, EMantleTextureRole::Color)))
		{
			HastenRecord(*Record, Tier);
		}
	}
}

bool FMantlePlaceAssets::HasFilesStillComing() const
{
	// An id not answered yet names a file nobody has asked for. One whose answer has failed once is not waited for.
	for (const auto& Pair : Records)
	{
		const FRecord& Record = Pair.Value;
		if (!Record.bResolved && !Record.bFailed && Record.Kind != EAssetKind::Sound && Record.Tier < MantleAssetTiers::Last
			&& (Record.ResolveAttempts == 0 || (Record.bResolving && Record.ResolveAttempts == 1)))
		{
			return true;
		}
	}
	for (const auto& Pair : Builds)
	{
		const FBuild& Build = Pair.Value;
		if (Pair.Key.Kind == EAssetKind::Sound || Build.LineTier >= MantleAssetTiers::Last)
		{
			continue;
		}
		// Not on disk yet. A file that has failed once does not hold the next squares back, whether it waits to be asked again or is being asked.
		if ((Build.State == EBuildState::Queued || Build.State == EBuildState::Fetching) && Build.FetchFailures == 0)
		{
			return true;
		}
		// On disk, but not read: a material (and a wheel) names its files only once it is.
		if ((Build.State == EBuildState::Fetched || Build.State == EBuildState::Decoding) && Pair.Key.Kind != EAssetKind::Mesh && Pair.Key.Kind != EAssetKind::Texture
			&& Pair.Key.Kind != EAssetKind::MeshCollision)
		{
			return true;
		}
	}
	return false;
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
		PromoteQueued(Record.Build.GetValue(), Tier);
	}
	if (Record.SolidBuild.IsSet())
	{
		PromoteQueued(Record.SolidBuild.GetValue(), Tier);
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

void FMantlePlaceAssets::AddToFetchLine(const FBuildKey& Key)
{
	const uint8 Tier = FMath::Min<uint8>(TierOfBuild(Key), MantleAssetTiers::Last);
	if (FBuild* Build = Builds.Find(Key))
	{
		Build->LineTier = Tier;
	}
	FetchLines[Tier].Add(Key);
}

void FMantlePlaceAssets::PromoteQueued(const FBuildKey& Key, const uint8 Tier)
{
	FBuild* Build = Builds.Find(Key);
	if (!Build || Build->State != EBuildState::Queued || Key.Kind == EAssetKind::Sound || Tier >= Build->LineTier)
	{
		return;
	}
	Build->LineTier = Tier;
	FetchLines[Tier].Add(Key);
}

uint8 FMantlePlaceAssets::TierOfBuild(const FBuildKey& Key) const
{
	++TierLookups;
	const FBuild* Build = Builds.Find(Key);
	if (!Build)
	{
		return MantleAssetTiers::Normal;
	}
	uint8 Tier = MantleAssetTiers::Last;
	bool bAny = false;
	// A collision part is a mesh record's.
	const EAssetKind RecordKind = Key.Kind == EAssetKind::MeshCollision ? EAssetKind::Mesh : Key.Kind;
	for (const FString& RecordId : Build->RecordIds)
	{
		// The records are by id; a texture's may be in more than one role.
		for (const EMantleTextureRole Role : { EMantleTextureRole::Color, EMantleTextureRole::Normal, EMantleTextureRole::Data })
		{
			if (const FRecord* Record = Records.Find(RecordKey(RecordId, RecordKind, Role)))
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
			const FBuild* Built = Existing->Build.IsSet() ? Builds.Find(Existing->Build.GetValue()) : nullptr;
			const bool bSolidOrComing = Built && (Built->bSolid || (Existing->Build->Variant & 1) != 0);
			if (!Existing->bResolved && !Existing->bSolidPass)
			{
				// Not answered yet: the answer decides the build's key from this.
				Existing->bCollision = true;
			}
			else if (!bSolidOrComing && !Existing->bWantSolid && !Existing->SolidBuild.IsSet() && !Existing->bFailed)
			{
				Existing->bWantSolid = true;
				Existing->bSolidFailed = false;
				Existing->bSolidReresolved = false;
				PendingSolids.Add(Key);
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
	for (FNearHolder& Near : NearHolders)
	{
		Near.bLeaving |= Near.Holder == Holder;
	}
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
	// Another id with the same bytes may have made the shared mesh solid after this one's part failed.
	if (bWantsCollision && Record->bSolidFailed && !(Build && Build->bSolid))
	{
		return ENeedState::Failed;
	}
	if (!Build || (bWantsCollision && (Record->bWantSolid || Record->bSolidPass || Record->SolidBuild.IsSet())))
	{
		return ENeedState::Pending;
	}
	if (Build->State == EBuildState::Failed)
	{
		return ENeedState::Failed;
	}
	if (Build->State != EBuildState::Ready || !Build->Object || (bWantsCollision && !Build->bSolid))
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

FMantleGroundAssets FMantlePlaceAssets::DescribeGround(const int64 Holder) const
{
	FMantleGroundAssets Out;
	const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Holder);
	if (!Needs)
	{
		return Out;
	}
	double Latest = -1.0;
	for (const FMantleCellAssetNeed& Need : *Needs)
	{
		++Out.Total;
		Out.Missing += NeedStateOf(Need) == ENeedState::Pending ? 1 : 0;
		const FRecord* Record = Need.bMaterial ? nullptr : Records.Find(RecordKey(Need.Id, EAssetKind::Mesh, EMantleTextureRole::Color));
		const FBuild* Build = Record && Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
		if (!Build)
		{
			continue;
		}
		// A part not yet attached is what the model is waiting for.
		const FBuild* Part = Record->SolidBuild.IsSet() ? Builds.Find(Record->SolidBuild.GetValue()) : nullptr;
		const FMantleGroundTimes& Times = Part ? Part->Times : Build->Times;
		const double SolidAt = !Part && Times.Solid > 0.0 ? Times.Solid : TNumericLimits<double>::Max();
		if (SolidAt > Latest)
		{
			Latest = SolidAt;
			Out.bHasLast = true;
			Out.Last.Id = Need.Id;
			Out.Last.bPart = Part || Build->bFromPart;
			Out.Last.Times = Times;
			// Still in the line: the count noted when it joined is not yet a number of files ahead of it. A model still downloading, or reused from an earlier load, never
			// joined it and has no such number (-1).
			if (Times.Unpack <= 0.0)
			{
				const bool bInLine = Times.Fetched > 0.0;
				Out.Last.Times.Ahead = bInLine ? DecodesStarted - Times.Ahead : -1;
				Out.Last.Times.AheadTextures = bInLine ? TextureDecodesStarted - Times.AheadTextures : -1;
				Out.Last.Times.AheadNear = bInLine ? NearDecodesStarted - Times.AheadNear : -1;
			}
		}
	}
	return Out;
}

void FMantlePlaceAssets::LogHoldLast() const
{
	if (!FMantleFrameWork::MarksAll())
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	// Seconds before now; a dash for a step this build never took (a material has no download of its own, say).
	const auto Ago = [Now](const double At) { return At > 0.0 ? FString::Printf(TEXT("-%.2f"), Now - At) : FString(TEXT("-")); };
	const TCHAR* const Kinds[] = { TEXT("mesh"), TEXT("material"), TEXT("texture") };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(LastBuilt); ++Index)
	{
		const FLastBuilt& Last = LastBuilt[Index];
		if (!Last.Id.IsEmpty())
		{
			const FMantleGroundTimes& Times = Last.Times;
			UE_LOG(LogMantle, Log, TEXT("MANTLE_HOLD_LAST %s %s asked=%s resolved=%s fetch=%s fetched=%s unpack=%s built=%s ahead=%d (near %d, textures %d)"), Kinds[Index], *Last.Id,
				*Ago(Times.Asked), *Ago(Times.Resolved), *Ago(Times.Fetch), *Ago(Times.Fetched), *Ago(Times.Unpack), *Ago(Times.Built), Times.Ahead, Times.AheadNear, Times.AheadTextures);
		}
	}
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
	Counts.DropsWaiting = PendingDrops.Num() + PendingSolids.Num();
	Counts.Acquired = StreamAcquired;
	Counts.Dropped = StreamDropped;
	Counts.Pumps = StreamPumps;
	Counts.PumpSeconds = StreamPumpSeconds;
	Counts.WorstPumpSeconds = StreamWorstPumpSeconds;
	Counts.NaniteFilesBuilt = NaniteFilesBuiltCount;
	Counts.NaniteFileMisses = NaniteFileMisses;
	Counts.SlowestStep = SlowestStepName;
	Counts.SlowestStepSeconds = SlowestStepSeconds;
	Counts.SolidsStarted = SolidsStarted;
	Counts.SolidsAttached = SolidsAttached;
	Counts.FullTexturesTimed = FullTexturesTimed;
	Counts.FullTextureWaitSeconds = FullTextureWaitSeconds;
	Counts.LongestFullTextureWaitSeconds = LongestFullTextureWaitSeconds;
	for (const TPair<FString, FRecord>& Pair : Records)
	{
		const FBuild* Build = Pair.Value.Build.IsSet() ? Builds.Find(Pair.Value.Build.GetValue()) : nullptr;
		Counts.NaniteInFlight += (Pair.Value.Kind == EAssetKind::Nanite && !Pair.Value.bFailed && (!Build || !Build->IsTerminal())) ? 1 : 0;
		Counts.SolidsInFlight += Pair.Value.SolidBuild.IsSet() ? 1 : 0;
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

bool FMantlePlaceAssets::CheckSolidNeeds(FString& OutError) const
{
	for (const TPair<int64, TArray<FMantleCellAssetNeed>>& Holder : CellUse.GetHeld())
	{
		for (const FMantleCellAssetNeed& Need : Holder.Value)
		{
			if (Need.bMaterial || !Need.bCollision)
			{
				continue;
			}
			const FString Key = RecordKey(Need.Id, EAssetKind::Mesh, EMantleTextureRole::Color);
			const FRecord* Record = Records.Find(Key);
			if (!Record || Record->bFailed || Record->bSolidFailed)
			{
				continue;
			}
			const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
			const bool bPartOwed = Record->bWantSolid || Record->SolidBuild.IsSet();
			if (bPartOwed && !PendingSolids.Contains(Key))
			{
				OutError = FString::Printf(TEXT("holder %lld, mesh %s: a collision part is owed and nothing looks at the record"), Holder.Key, *Need.Id);
				return false;
			}
			const bool bSolidComing = Build ? (Build->bSolid || Build->State == EBuildState::Failed || (Record->Build->Variant & 1) != 0) : Record->bCollision;
			if (!bSolidComing && !bPartOwed)
			{
				OutError = FString::Printf(TEXT("holder %lld, mesh %s: needed with collision, and nothing will make it solid or fail it"), Holder.Key, *Need.Id);
				return false;
			}
		}
	}
	return true;
}

void FMantlePlaceAssets::EraseBuild(const FBuildKey& Key)
{
	FullWaiting.Remove(Key);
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
	for (TArray<FBuildKey>& Line : FetchLines)
	{
		// Every entry: one that moved up left an old one behind.
		Line.Remove(Key);
	}
	SoundFetchQueue.RemoveSingle(Key);
	DecodeQueue.RemoveSingle(Key);
	PartDecodeQueue.RemoveSingle(Key);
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
	const FBuild* SolidPart = Record->SolidBuild.IsSet() ? Builds.Find(Record->SolidBuild.GetValue()) : nullptr;
	if (SolidPart && !SolidPart->IsTerminal())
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
	// A collision part not yet attached goes with the record; it names no side files.
	if (Record->SolidBuild.IsSet())
	{
		const FBuildKey PartKey = Record->SolidBuild.GetValue();
		if (FBuild* Part = Builds.Find(PartKey))
		{
			Part->RecordIds.Remove(Id);
			if (Part->RecordIds.IsEmpty())
			{
				EraseBuild(PartKey);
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
	PendingSolids.Remove(Key);
	StreamDropped += bMeshOrMaterial ? 1 : 0;
	for (const FString& Dependent : Dependents)
	{
		DropDependentRecord(Dependent, /*bForce*/ false);
	}
	return true;
}

bool FMantlePlaceAssets::IsBuildSolid(FBuild& Build)
{
	// Asked of the object too: a set cannot tell from its own build that another set put a body on the mesh they share.
	const UStaticMesh* Mesh = Cast<UStaticMesh>(Build.Object.Get());
	Build.bSolid |= Mesh && Build.State == EBuildState::Ready && CollidesAfterCook(Mesh->GetBodySetup());
	return Build.bSolid;
}

bool FMantlePlaceAssets::StartSolid(FRecord& Record)
{
	// The answer, or a fresh link for the part, is still on its way.
	if (Record.bResolving || Record.bSolidPass)
	{
		return false;
	}
	FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
	if (Build && !Build->IsTerminal())
	{
		return false;
	}
	if (!Build)
	{
		// Its first download was refused and it is being asked for again: the answer builds it solid from the start.
		Record.bCollision = true;
		Record.bWantSolid = false;
		return true;
	}
	if (IsBuildSolid(*Build))
	{
		// Another id with the same bytes, or another set that holds this object, made the mesh solid.
		Record.bWantSolid = false;
		return true;
	}
	const FMantleUploadedAsset* Cached = ResolvedCache.Find(Record.Id);
	if (!Cached)
	{
		Record.bSolidFailed = true;
		Record.bWantSolid = false;
		UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL mesh %s: needed with collision, but its answer from the API is no longer known"), *Record.Id);
		return true;
	}
	if (Build->State == EBuildState::Failed)
	{
		RebuildFailedAsSolid(Record);
		return true;
	}
	const FMantleUploadedAsset Asset = *Cached;
	Record.bSolidPass = true;
	Record.bResolved = false;
	ApplyResolved(Record, Asset);
	return true;
}

void FMantlePlaceAssets::RebuildFailedAsSolid(FRecord& Record)
{
	const FString Id = Record.Id;
	const FString Key = RecordKey(Id, EAssetKind::Mesh, EMantleTextureRole::Color);
	const FMantleUploadedAsset Asset = ResolvedCache.FindChecked(Id);
	const FBuildKey FailedKey = Record.Build.GetValue();
	Record.bCollision = true;
	Record.bWantSolid = false;
	Record.Build.Reset();
	// The side files the failed build names (another id's, where ids share the bytes): let go below, once this id's are made again.
	TArray<FString> FailedSides;
	if (FBuild* Failed = Builds.Find(FailedKey))
	{
		for (const FString& Side : { Failed->NaniteRecord, Failed->LumenRecord })
		{
			if (!Side.IsEmpty())
			{
				FailedSides.Add(Side);
			}
		}
		Failed->RecordIds.Remove(Id);
		if (Failed->RecordIds.IsEmpty())
		{
			EraseBuild(FailedKey);
		}
	}
	// The mesh is built again, with its side files read again: the files of the first build are gone.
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
	// Kept where something still names them.
	for (const FString& Side : FailedSides)
	{
		DropDependentRecord(Side, /*bForce*/ false);
	}
	// Records were added and removed: looked up again.
	if (FRecord* Again = Records.Find(Key))
	{
		Again->bResolved = false;
		ApplyResolved(*Again, Asset);
	}
}

bool FMantlePlaceAssets::AttachSolid(FRecord& Record)
{
	if (!Record.SolidBuild.IsSet())
	{
		return true;
	}
	const FBuildKey PartKey = Record.SolidBuild.GetValue();
	FBuild* Part = Builds.Find(PartKey);
	if (Part && !Part->IsTerminal())
	{
		return false;
	}
	FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
	// Already solid: another id with the same bytes, or another set that holds this object, attached first.
	if (!(Build && IsBuildSolid(*Build)))
	{
		UStaticMesh* Mesh = Build && Build->State == EBuildState::Ready ? Cast<UStaticMesh>(Build->Object.Get()) : nullptr;
		UMantleMeshCollisionSource* Source = Part && Part->State == EBuildState::Ready ? Cast<UMantleMeshCollisionSource>(Part->Object.Get()) : nullptr;
		if (Mesh && Source && Source->Body)
		{
			FMantleRuntimeStaticMeshBuilder::AttachCollisionBody(*Mesh, *Source);
			Build->bSolid = true;
			// The part is erased below: its times stay with the mesh.
			Build->Times = Part->Times;
			Build->Times.Solid = FPlatformTime::Seconds();
			Build->bFromPart = true;
			// A record that asks for the mesh solid from the start finds this object.
			MantlePlaceAssetsPrivate::GBuiltObjects.Add(FString::Printf(TEXT("%s:%d:1"), *Build->Key.Hash.ToHex(), static_cast<int32>(EAssetKind::Mesh)), Mesh);
		}
		else
		{
			// Every solid need ends: the reason is in the FAIL line the part logged.
			Record.bSolidFailed = true;
		}
	}
	Record.bWantSolid = false;
	Record.SolidBuild.Reset();
	if (Part)
	{
		// Erased once no record waits on it: its triangles were handed to the cook, so it is never cooked again.
		Part->RecordIds.Remove(Record.Id);
		if (Part->RecordIds.IsEmpty())
		{
			EraseBuild(PartKey);
		}
	}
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
	const double Deadline = Now + TextureDetailSliceSeconds;
	// Finished full builds first, between passes too. Only the swap: the pass's distances are half filled while it runs, so nothing is decided from them here.
	if (!FullReady.IsEmpty())
	{
		int32 Taken = 0;
		do
		{
			const FString Key = FullReady[Taken++];
			if (FRecord* Record = Records.Find(Key))
			{
				ShowFullTexture(Key, *Record);
			}
		} while (Taken < FullReady.Num() && FPlatformTime::Seconds() < Deadline);
		FullReady.RemoveAt(0, Taken);
		if (FPlatformTime::Seconds() >= Deadline && TextureDetailSliceSeconds > 0.0)
		{
			return;
		}
	}
	if (!TextureDetailPass.bRunning && Now < NextTextureDetailSeconds)
	{
		return;
	}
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
			// Built already (shared with another record, or kept): shown now. Else it is shown when the build finishes (MarkReady).
			if (FRecord* Asked = Records.Find(Key); Asked && Asked->FullBuild.IsSet())
			{
				if (const FBuild* Made = Builds.Find(Asked->FullBuild.GetValue()); Made && !Made->IsTerminal())
				{
					FullWaiting.FindOrAdd(Asked->FullBuild.GetValue()).AddUnique(Key);
				}
				else
				{
					ShowFullTexture(Key, *Asked);
				}
			}
			return;
		}
		ShowFullTexture(Key, *Record);
	}
	else if (Record->FullBuild.IsSet())
	{
		StopFullTexture(*Record);
	}
}

void FMantlePlaceAssets::ShowFullTexture(const FString& Key, FRecord& Record)
{
	if (!Record.bWantFull || Record.bFullShown || !Record.FullBuild.IsSet())
	{
		return;
	}
	const FBuild* Full = Builds.Find(Record.FullBuild.GetValue());
	if (!Full || Full->State != EBuildState::Ready || !Full->Object)
	{
		return;
	}
	ShowTextureDetail(Key, Record, /*bFull*/ true);
	Record.bFullShown = true;
	if (Record.FullAskedAt > 0.0)
	{
		const double Waited = FPlatformTime::Seconds() - Record.FullAskedAt;
		Record.FullAskedAt = 0.0;
		++FullTexturesTimed;
		FullTextureWaitSeconds += Waited;
		LongestFullTextureWaitSeconds = FMath::Max(LongestFullTextureWaitSeconds, Waited);
		if (FMantleFrameWork::MarksAll())
		{
			UE_LOG(LogMantle, Log, TEXT("MANTLE_TEXTURE_FULL %s waited=%.2f"), *Record.Id, Waited);
		}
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
	Record.FullAskedAt = FPlatformTime::Seconds();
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
	}
	ProcessPendingSolids();
}

void FMantlePlaceAssets::ProcessPendingSolids()
{
	if (PendingSolids.IsEmpty())
	{
		return;
	}
	// The squares around a driving player first (front, then next), then the soonest tier (MantleAssetTiers). Only a near part is attached past the time slice.
	constexpr int32 NotNear = 2;
	TArray<TPair<int32, FString>> Ordered;
	for (auto It = PendingSolids.CreateIterator(); It; ++It)
	{
		const FRecord* Record = Records.Find(*It);
		if (!Record || (!Record->bWantSolid && !Record->bSolidPass && !Record->SolidBuild.IsSet()))
		{
			It.RemoveCurrent();
			continue;
		}
		const int32 Rank = NearCount[0].Contains(*It) ? 0 : NearCount[1].Contains(*It) ? 1 : NotNear + static_cast<int32>(Record->Tier);
		Ordered.Emplace(Rank, *It);
	}
	Ordered.StableSort([](const TPair<int32, FString>& A, const TPair<int32, FString>& B) { return A.Key < B.Key; });

	// Attaches.
	double Deadline = FPlatformTime::Seconds() + SolidSliceSeconds;
	bool bDidOne = false;
	for (const TPair<int32, FString>& Entry : Ordered)
	{
		FRecord* Record = Records.Find(Entry.Value);
		if (!Record || !Record->SolidBuild.IsSet() || (Entry.Key >= NotNear && bDidOne && FPlatformTime::Seconds() >= Deadline))
		{
			continue;
		}
		const double Start = FPlatformTime::Seconds();
		const bool bAttached = AttachSolid(*Record);
		const double Took = FPlatformTime::Seconds() - Start;
		PumpTimes.Steps[static_cast<int32>(EPumpStep::SolidAttaches)].Seconds += Took;
		if (bAttached)
		{
			bDidOne = true;
			SolidsAttached += Record->bSolidFailed ? 0 : 1;
			NotePumpItem(EPumpStep::SolidAttaches, Took, nullptr, Entry.Value);
			PendingSolids.Remove(Entry.Value);
		}
	}

	// Starts: all inside the slice, at least one a pump. A whole square's at once took a frame of 40 ms.
	Deadline = FPlatformTime::Seconds() + SolidSliceSeconds;
	bDidOne = false;
	for (const TPair<int32, FString>& Entry : Ordered)
	{
		// Looked up each time: a rebuild of a failed mesh adds and removes records.
		FRecord* Record = Records.Find(Entry.Value);
		if (!Record || !Record->bWantSolid || Record->SolidBuild.IsSet() || (bDidOne && FPlatformTime::Seconds() >= Deadline))
		{
			continue;
		}
		const double Start = FPlatformTime::Seconds();
		const bool bStartedNow = StartSolid(*Record);
		const double Took = FPlatformTime::Seconds() - Start;
		PumpTimes.Steps[static_cast<int32>(EPumpStep::SolidStarts)].Seconds += Took;
		if (bStartedNow)
		{
			bDidOne = true;
			if (SolidStartLog)
			{
				SolidStartLog->Add(Entry.Value);
			}
			NotePumpItem(EPumpStep::SolidStarts, Took, nullptr, Entry.Value);
			Record = Records.Find(Entry.Value);
			SolidsStarted += Record && Record->SolidBuild.IsSet() ? 1 : 0;
			if (!Record || (!Record->bWantSolid && !Record->bSolidPass && !Record->SolidBuild.IsSet()))
			{
				PendingSolids.Remove(Entry.Value);
			}
		}
	}
}

// What a loading hold that has stopped moving is waiting for: a few log lines, written only then (FMantleCellStreamer::LogStall).

void FMantlePlaceAssets::LogStall(TConstArrayView<TPair<int64, FString>> Holders, const int32 MaxLines) const
{
	const double Now = FPlatformTime::Seconds();
	static const TCHAR* TierNames[] = { TEXT("urgent"), TEXT("normal"), TEXT("last") };

	// The queues' lengths, and how many of their entries no longer count.
	FString Lines;
	for (int32 Tier = 0; Tier <= MantleAssetTiers::Last; ++Tier)
	{
		int32 Dead = 0;
		for (const FBuildKey& Key : FetchLines[Tier])
		{
			const FBuild* Build = Builds.Find(Key);
			Dead += !Build || Build->State != EBuildState::Queued || Build->LineTier != Tier ? 1 : 0;
		}
		Lines += FString::Printf(TEXT("%s %d (%d dead), "), TierNames[Tier], FetchLines[Tier].Num(), Dead);
	}
	const auto DeadIn = [this](const TArray<FBuildKey>& Line, const EBuildState State)
	{
		int32 Dead = 0;
		for (const FBuildKey& Key : Line)
		{
			const FBuild* Build = Builds.Find(Key);
			Dead += !Build || Build->State != State ? 1 : 0;
		}
		return Dead;
	};
	Lines += FString::Printf(TEXT("near %d+%d, unpack %d+%d near %d+%d, build %d (%d dead) near %d+%d, waiting %d (%d dead), sounds %d, to resolve %d"),
		NearFetch[0].Num(), NearFetch[1].Num(), DecodeQueue.Num(), PartDecodeQueue.Num(), NearDecode[0].Num() + NearDecode[1].Num(), NearPartDecode[0].Num() + NearPartDecode[1].Num(),
		BuildQueue.Num(), DeadIn(BuildQueue, EBuildState::Building), NearBuild[0].Num(), NearBuild[1].Num(), WaitingMaterials.Num(), DeadIn(WaitingMaterials, EBuildState::WaitingForTextures),
		SoundFetchQueue.Num(), ResolveWaiting.Num());
	UE_LOG(LogMantle, Log, TEXT("MANTLE_STALL loader: held %.0f of %.0f MB, in flight: downloads %d, unpacks %d+%d, resolves %d; drops waiting %d, solids waiting %d; lines: %s"),
		PendingBuildBytes / 1048576.0, Settings.MaxPendingBuildBytes / 1048576.0, FetchesInFlight, DecodesInFlight, PartDecodesInFlight, ResolvesInFlight,
		PendingDrops.Num(), PendingSolids.Num(), *Lines);

	// Where a queued or waiting build is listed: by it only, a build in no line is never looked at again.
	const auto LineOf = [this](const FBuildKey& Key, const FBuild& Build) -> FString
	{
		const auto InNear = [&Key](const TArray<FBuildKey>* Rows) { return Rows[0].Contains(Key) || Rows[1].Contains(Key); };
		FString Where;
		switch (Build.State)
		{
		case EBuildState::Queued:
			if (InNear(NearFetch)) { Where = TEXT("near "); }
			if (Key.Kind == EAssetKind::Sound && SoundFetchQueue.Contains(Key)) { Where += TEXT("sounds"); }
			else if (Build.LineTier <= MantleAssetTiers::Last && FetchLines[Build.LineTier].Contains(Key)) { Where += TierNames[Build.LineTier]; }
			break;
		case EBuildState::Fetched:
			if (InNear(NearDecode) || InNear(NearPartDecode)) { Where = TEXT("near "); }
			if (DecodeQueue.Contains(Key) || PartDecodeQueue.Contains(Key)) { Where += TEXT("unpack"); }
			break;
		case EBuildState::WaitingForTextures:
			if (WaitingMaterials.Contains(Key)) { Where = TEXT("waiting"); }
			break;
		case EBuildState::Building:
			if (InNear(NearBuild)) { Where = TEXT("near "); }
			if (BuildQueue.Contains(Key)) { Where += TEXT("build"); }
			break;
		default:
			return TEXT("-");
		}
		return Where.IsEmpty() ? FString(TEXT("NO line")) : Where;
	};

	// One record: its state and, when it waits for another file, that record's key.
	const auto Describe = [this, Now, &LineOf](const FRecord& Record, const TOptional<FBuildKey>& BuildKey, FString& OutBlocker) -> FString
	{
		const FBuild* Build = BuildKey.IsSet() ? Builds.Find(BuildKey.GetValue()) : nullptr;
		if (!Build)
		{
			if (Record.bFailed)
			{
				return TEXT("failed");
			}
			return FString::Printf(TEXT("%s, no build, tier %s, %.0f s, resolving %d, attempts %d, retry in %.0f s, in resolve list %d"),
				Record.bResolved ? TEXT("resolved") : TEXT("unresolved"), TierNames[FMath::Min<int32>(Record.Tier, MantleAssetTiers::Last)], Now - Record.AskedAt, Record.bResolving ? 1 : 0,
				Record.ResolveAttempts, FMath::Max(Record.NextResolveAt - Now, 0.0), ResolveWaiting.Contains(RecordKey(Record.Id, Record.Kind, Record.Role)) ? 1 : 0);
		}
		const TCHAR* State = TEXT("?");
		double Since = 0.0;
		switch (Build->State)
		{
		case EBuildState::Queued: State = TEXT("queued"); Since = Build->Times.Resolved; break;
		case EBuildState::Fetching: State = TEXT("fetching"); Since = Build->FetchStartedAt; break;
		case EBuildState::Fetched: State = TEXT("downloaded, not unpacking yet"); Since = Build->Times.Fetched; break;
		case EBuildState::Decoding: State = TEXT("unpacking"); Since = Build->Times.Unpack; break;
		case EBuildState::WaitingForTextures: State = TEXT("waiting for a file"); Since = Build->Times.Unpacked; break;
		case EBuildState::Building: State = TEXT("ready but not built"); Since = Build->Times.Unpacked; break;
		case EBuildState::CookingCollision: State = TEXT("cooking collision"); Since = Build->Times.Unpacked; break;
		case EBuildState::Ready: State = TEXT("built"); Since = Build->Times.Built; break;
		case EBuildState::Failed: State = TEXT("failed"); break;
		}
		if (Build->State == EBuildState::WaitingForTextures)
		{
			// The first file it names that has not settled, as PromoteMaterials reads it.
			const auto Unsettled = [this](const FString& Key)
			{
				const FRecord* Other = Key.IsEmpty() ? nullptr : Records.Find(Key);
				const FBuild* OtherBuild = Other && Other->Build.IsSet() ? Builds.Find(Other->Build.GetValue()) : nullptr;
				return Other && !Other->bFailed && (!OtherBuild || !OtherBuild->IsTerminal());
			};
			for (const FString& Key : Build->TextureRecords)
			{
				if (OutBlocker.IsEmpty() && Unsettled(Key))
				{
					OutBlocker = Key;
				}
			}
			for (const FString& Key : Build->PartRecords)
			{
				if (OutBlocker.IsEmpty() && Unsettled(Key))
				{
					OutBlocker = Key;
				}
			}
		}
		return FString::Printf(TEXT("%s, line %s, %.0f s, %lld bytes, held %lld, failures %d, retry in %.0f s%s"), State, *LineOf(BuildKey.GetValue(), *Build),
			Since > 0.0 ? Now - Since : -1.0, Build->Ref.Bytes, Build->PendingBytes, Build->FetchFailures, FMath::Max(Build->NextFetchAt - Now, 0.0),
			Build->State == EBuildState::Building && Build->NaniteRead.IsValid() ? TEXT(", has a Nanite read") : TEXT(""));
	};

	TSet<FString> Seen;
	int32 Written = 0;
	int32 Pending = 0;
	for (const TPair<int64, FString>& Holder : Holders)
	{
		const TArray<FMantleCellAssetNeed>* Needs = CellUse.NeedsOf(Holder.Key);
		if (!Needs)
		{
			continue;
		}
		for (const FMantleCellAssetNeed& Need : *Needs)
		{
			if (NeedStateOf(Need) != ENeedState::Pending)
			{
				continue;
			}
			const FString Key = RecordKey(Need.Id, Need.bMaterial ? EAssetKind::Material : EAssetKind::Mesh, EMantleTextureRole::Color);
			bool bSeen = false;
			Seen.Add(Key, &bSeen);
			if (bSeen)
			{
				continue;
			}
			++Pending;
			if (Written >= MaxLines)
			{
				continue;
			}
			++Written;
			const FRecord* Record = Records.Find(Key);
			FString State = TEXT("NO record");
			if (Record)
			{
				FString Blocker;
				State = Describe(*Record, Record->Build, Blocker);
				if (Need.bCollision && !Need.bMaterial)
				{
					const FBuild* Mesh = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
					State += FString::Printf(TEXT("; collision: solid %d, want %d, pass %d, failed %d"), Mesh && Mesh->bSolid ? 1 : 0, Record->bWantSolid ? 1 : 0, Record->bSolidPass ? 1 : 0, Record->bSolidFailed ? 1 : 0);
					if (Record->SolidBuild.IsSet())
					{
						FString Unused;
						State += TEXT("; its part: ") + Describe(*Record, Record->SolidBuild, Unused);
					}
				}
				const FBuild* Own = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
				// A material that is built and still pending waits for a texture at full detail.
				if (Need.bMaterial && Own && Own->State == EBuildState::Ready)
				{
					for (const FString& TextureKey : Own->TextureRecords)
					{
						const FRecord* Texture = TextureKey.IsEmpty() ? nullptr : Records.Find(TextureKey);
						const FBuild* Full = Texture && Texture->bWantFull && Texture->FullBuild.IsSet() ? Builds.Find(Texture->FullBuild.GetValue()) : nullptr;
						if (Full && !Full->IsTerminal())
						{
							FString Unused;
							State += FString::Printf(TEXT("; full texture %s: %s"), *TextureKey, *Describe(*Texture, Texture->FullBuild, Unused));
							break;
						}
					}
				}
				// Follow what it waits for, and what that waits for.
				for (int32 Depth = 0; Depth < 2 && !Blocker.IsEmpty(); ++Depth)
				{
					const FRecord* Other = Records.Find(Blocker);
					const FString Named = Blocker;
					Blocker.Reset();
					if (Other)
					{
						State += FString::Printf(TEXT("; for %s %s: %s"), KindName(Other->Kind), *Named, *Describe(*Other, Other->Build, Blocker));
					}
				}
			}
			UE_LOG(LogMantle, Log, TEXT("MANTLE_STALL file cell=%s %s %s, holders %d: %s"), *Holder.Value, Need.bMaterial ? TEXT("material") : TEXT("mesh"), *Need.Id,
				CellUse.Users(Need.Id, Need.bMaterial), *State);
		}
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_STALL files pending %d in %d waiting cells, %d written"), Pending, Holders.Num(), Written);
}
