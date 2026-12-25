// Copyright Joshua Eger. All Rights Reserved.
// Near rows: the models of the squares around a driving player go ahead of everything else still waiting to download, unpack and build.
#include "MantlePlaceAssets.h"

#include "HAL/PlatformTime.h"

void FMantlePlaceAssets::SetNearHolders(const TConstArrayView<int64> Front, const TConstArrayView<int64> Next)
{
	check(IsInGameThread());
	if (!bStreaming)
	{
		return;
	}
	TArray<FNearHolder> Sent;
	Sent.Reserve(Front.Num() + Next.Num() + NearHolders.Num());
	const auto Add = [this, &Sent](const int64 Holder, const int32 Row)
	{
		const int32 At = NearHolders.IndexOfByPredicate([Holder, Row](const FNearHolder& Near) { return Near.Holder == Holder && Near.Row == Row; });
		if (At == INDEX_NONE)
		{
			FNearHolder& Near = Sent.AddDefaulted_GetRef();
			Near.Holder = Holder;
			Near.Row = Row;
			return;
		}
		FNearHolder Near = MoveTemp(NearHolders[At]);
		NearHolders.RemoveAt(At);
		if (Near.bLeaving)
		{
			Near.bLeaving = false;
			Near.Cursor = 0;
		}
		Sent.Add(MoveTemp(Near));
	};
	for (const int64 Holder : Front)
	{
		Add(Holder, 0);
	}
	for (const int64 Holder : Next)
	{
		Add(Holder, 1);
	}
	for (FNearHolder& Gone : NearHolders)
	{
		Gone.bLeaving = true;
		Sent.Add(MoveTemp(Gone));
	}
	NearHolders = MoveTemp(Sent);
}

int32 FMantlePlaceAssets::GetNearRowOfMesh(const FString& MeshId) const
{
	const FString Key = RecordKey(MeshId, EAssetKind::Mesh, EMantleTextureRole::Color);
	for (int32 Row = 0; Row < NearRows; ++Row)
	{
		if (NearCount[Row].Contains(Key))
		{
			return Row;
		}
	}
	return INDEX_NONE;
}

void FMantlePlaceAssets::WalkNear()
{
	if (NearHolders.IsEmpty())
	{
		return;
	}
	const double Deadline = FPlatformTime::Seconds() + NearSliceSeconds;
	bool bAny = false;
	const auto OutOfTime = [&bAny, Deadline]()
	{
		if (bAny && FPlatformTime::Seconds() >= Deadline)
		{
			return true;
		}
		bAny = true;
		return false;
	};
	for (FNearHolder& Near : NearHolders)
	{
		const TArray<FMantleCellAssetNeed>* Needs = Near.bLeaving ? nullptr : CellUse.NeedsOf(Near.Holder);
		if (!Needs)
		{
			continue;
		}
		while (Near.Cursor < Needs->Num())
		{
			// Every need counts, the skipped ones too: a new list of squares that are mostly here is thousands of lookups.
			if (OutOfTime())
			{
				return;
			}
			const FMantleCellAssetNeed& Need = (*Needs)[Near.Cursor++];
			if (!Need.bMaterial && NeedStateOf(Need) == ENeedState::Pending)
			{
				MarkMesh(Near, Need.Id);
			}
		}
	}
	for (int32 Index = NearHolders.Num() - 1; Index >= 0; --Index)
	{
		FNearHolder& Near = NearHolders[Index];
		if (!Near.bLeaving)
		{
			continue;
		}
		for (auto It = Near.Marked.CreateIterator(); It; ++It)
		{
			if (OutOfTime())
			{
				return;
			}
			UnmarkNear(Near, *It);
			It.RemoveCurrent();
		}
		NearHolders.RemoveAt(Index);
	}
}

void FMantlePlaceAssets::MarkMesh(FNearHolder& Near, const FString& MeshId)
{
	TArray<FString, TInlineAllocator<5>> Keys;
	const FString MeshKey = RecordKey(MeshId, EAssetKind::Mesh, EMantleTextureRole::Color);
	Keys.Add(MeshKey);
	if (const TPair<FString, FString>* Lumen = MeshLumen.Find(MeshId))
	{
		Keys.Add(Lumen->Key);
	}
	if (const TPair<FString, FString>* Nanite = MeshNanite.Find(MeshId))
	{
		Keys.Add(Nanite->Key);
	}
	// Two ids with the same bytes share one build, which waits for the side files of the id that made it.
	const FRecord* Record = Records.Find(MeshKey);
	const FBuild* Build = Record && Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (Build)
	{
		if (!Build->LumenRecord.IsEmpty())
		{
			Keys.AddUnique(Build->LumenRecord);
		}
		if (!Build->NaniteRecord.IsEmpty())
		{
			Keys.AddUnique(Build->NaniteRecord);
		}
	}
	for (const FString& Key : Keys)
	{
		bool bAlready = false;
		Near.Marked.Add(Key, &bAlready);
		if (bAlready || ++NearCount[Near.Row].FindOrAdd(Key, 0) != 1)
		{
			continue;
		}
		if (const FRecord* Marked = Records.Find(Key))
		{
			if (Marked->Build.IsSet())
			{
				AddNear(Marked->Build.GetValue());
			}
			if (Marked->SolidBuild.IsSet())
			{
				AddNear(Marked->SolidBuild.GetValue());
			}
		}
	}
}

void FMantlePlaceAssets::UnmarkNear(FNearHolder& Near, const FString& RecordKeyToUnmark)
{
	if (int32* Count = NearCount[Near.Row].Find(RecordKeyToUnmark); Count && --*Count <= 0)
	{
		NearCount[Near.Row].Remove(RecordKeyToUnmark);
		// Front gone, next still wants it: its entry in the front line no longer counts, so it joins the next line now.
		const FRecord* Record = Near.Row == 0 ? Records.Find(RecordKeyToUnmark) : nullptr;
		if (Record && Record->Build.IsSet())
		{
			AddNear(Record->Build.GetValue());
		}
		if (Record && Record->SolidBuild.IsSet())
		{
			AddNear(Record->SolidBuild.GetValue());
		}
	}
}

int32 FMantlePlaceAssets::NearRowOf(const FBuildKey& Key) const
{
	if (NearCount[0].IsEmpty() && NearCount[1].IsEmpty())
	{
		return INDEX_NONE;
	}
	const FBuild* Build = Builds.Find(Key);
	if (!Build)
	{
		return INDEX_NONE;
	}
	// A collision part is a mesh record's; a texture's records are by role, and textures are never marked.
	const EAssetKind RecordKind = Key.Kind == EAssetKind::MeshCollision ? EAssetKind::Mesh : Key.Kind;
	int32 Best = INDEX_NONE;
	for (const FString& RecordId : Build->RecordIds)
	{
		const FString Record = RecordKey(RecordId, RecordKind, EMantleTextureRole::Color);
		if (NearCount[0].Contains(Record))
		{
			return 0;
		}
		if (NearCount[1].Contains(Record))
		{
			Best = 1;
		}
	}
	return Best;
}

void FMantlePlaceAssets::AddNear(const FBuildKey& Key)
{
	const int32 Row = NearRowOf(Key);
	const FBuild* Build = Row == INDEX_NONE || Key.Kind == EAssetKind::Sound ? nullptr : Builds.Find(Key);
	if (!Build)
	{
		return;
	}
	switch (Build->State)
	{
	case EBuildState::Queued:
		NearFetch[Row].Add(Key);
		break;
	case EBuildState::Fetched:
		(Key.Kind == EAssetKind::MeshCollision ? NearPartDecode : NearDecode)[Row].Add(Key);
		break;
	case EBuildState::Building:
		NearBuild[Row].Add(Key);
		break;
	case EBuildState::Fetching:
		Store->Raise(Build->Ref.Hash);
		break;
	default:
		break;
	}
}

bool FMantlePlaceAssets::TakeNearTurn(TArray<FBuildKey>& Front, TArray<FBuildKey>& Next, TArray<FBuildKey>& Main, const int32 Turn,
	const TFunctionRef<bool(const FBuildKey&, int32)> Ready, FBuildKey& OutKey, bool& bOutNear)
{
	const bool bMainFirst = Turn % NearTurns == NearTurns - 1;
	TArray<FBuildKey>* const Lines[3] = { bMainFirst ? &Main : &Front, bMainFirst ? &Front : &Next, bMainFirst ? &Next : &Main };
	for (TArray<FBuildKey>* const Line : Lines)
	{
		const int32 Row = Line == &Front ? 0 : Line == &Next ? 1 : -1;
		int32 Taken = 0;
		bool bFound = false;
		while (!bFound && Taken < Line->Num())
		{
			OutKey = (*Line)[Taken++];
			bFound = Ready(OutKey, Row);
		}
		Line->RemoveAt(0, Taken, EAllowShrinking::No);
		if (bFound)
		{
			bOutNear = Row >= 0;
			return true;
		}
	}
	return false;
}
