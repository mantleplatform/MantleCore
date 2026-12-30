// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceTypes.h"

/**
 * Where a streamed cell's assets come from (stage 2 of large places: assets follow the cells).
 *
 * The cell streamer asks for the uploaded meshes and materials a cell's entities use when the cell has been read, builds the cell once they are
 * ready (or failed: the cell is then built without them), and gives them back when the cell comes down. Game thread.
 */
class IMantleCellAssets
{
public:
	virtual ~IMantleCellAssets() = default;

	/** The cell is wanted: its entities' meshes and materials are fetched (the ones nobody else has asked for yet). A second call for the same cell replaces the first. */
	virtual void Acquire(int32 CellIndex, const TArray<FMantleEntity>& Entities) = 0;

	/** Ids of the cell's assets that are not built yet (and have not failed), and ids that failed. Nothing pending: the cell can be built. */
	virtual void GetState(int32 CellIndex, TArray<FString>& OutPending, TArray<FString>& OutFailed) = 0;

	/**
	 * Whether nothing the cell needs is pending (GetState would give no pending ids). The streamer asks it every tick for each cell that waits, and asks GetState only once
	 * this says yes or the wait has stalled, so an implementation should make it cheap (FMantlePlaceAssets::IsHolderSettled).
	 */
	virtual bool IsSettled(int32 CellIndex)
	{
		TArray<FString> Pending;
		TArray<FString> Failed;
		GetState(CellIndex, Pending, Failed);
		return Pending.IsEmpty();
	}

	/** As Acquire, but behind everything else in the download: a square past the join's radius, asked for while the loading screen is still up. */
	virtual void AcquireLater(int32 CellIndex, const TArray<FMantleEntity>& Entities) { Acquire(CellIndex, Entities); }

	/** A cell asked for with AcquireLater comes forward to where Acquire would have put it: the join has gone on. */
	virtual void Hasten(int32 CellIndex) {}

	/** Whether a file that is not behind everything else (AcquireLater, far sets) is still to come (FMantlePlaceAssets::HasFilesStillComing). */
	virtual bool HasFilesStillComing() const { return false; }

	/** A hold that has stopped moving: says in the log what the waiting cells' assets are doing. Nothing where nothing counts them (tests). */
	virtual void LogStall(TConstArrayView<int32> CellIndexes, TConstArrayView<FString> CellNames, int32 MaxLines) {}

	/** Assets ever started for cells (the slow tick's line says how many each taken cell added). Zero where nothing counts them (tests). */
	virtual int64 GetAssetsAsked() const { return 0; }

	/** The cell no longer needs them: an asset no other cell wants is let go. */
	virtual void Release(int32 CellIndex) = 0;

	/** The cells whose models go first: what the player's gate can ask about next, then the ones around. Nothing by default. */
	virtual void SetNearCells(TConstArrayView<int32> Front, TConstArrayView<int32> Next) {}

	/** Ground markers: what the cell's assets are doing. */
	virtual FMantleGroundAssets DescribeGround(int32 CellIndex) const { return FMantleGroundAssets(); }

	/** How long the assets may spend building this tick (seconds): the streamer shares its budget with them. Negative: it stopped and no longer says. */
	virtual void SetBuildSlice(double Seconds) { (void)Seconds; }

	/** #189: where the view is, for how much texture detail the cells' materials get (FMantlePlaceAssets::SetTextureView). Every tick. */
	virtual void SetView(const FVector& Location) { (void)Location; }

	/** #189: how near full texture detail reaches, cm (FMantlePlaceAssets::SetTextureDetailReach): the live budget shortens it when textures are over at ladder 0. */
	virtual void SetTextureDetailReach(double NearCm) { (void)NearCm; }

	/** The Nanite root pages the place's meshes have attached now: the live budget (stage 8) counts them. Zero where nothing counts them (tests). */
	virtual int64 GetNaniteRootPagesAttached() const { return 0; }

	/**
	 * A number that moves whenever the place's downloads move (a byte received, an asset built or failed): the streamer's holds and asset waits give up only once it
	 * has stood still (FMantleCellStreamSettings::HoldIdleTimeoutSeconds, AssetIdleTimeoutSeconds). It may walk the whole asset set: the streamer asks a few times a second.
	 * Zero where nothing counts it (tests): then a wait gives up the idle timeout after it began.
	 */
	virtual int64 GetProgressMark() const { return 0; }
};

/**
 * The place's streaming asset set (FMantlePlaceAssets::PrepareStreaming) as the assets of one streamer's cells. A place can run more than one streamer (a standalone
 * game runs one for its solid things and one for its pictures): Slot tells their cells apart, so the same cell asked for by two of them is two holders.
 */
class MANTLERUNTIME_API FMantlePlaceCellAssets : public IMantleCellAssets
{
public:
	FMantlePlaceCellAssets(TSharedRef<FMantlePlaceAssets> InSet, int32 InSlot)
		: Set(MoveTemp(InSet))
		, Slot(InSlot)
	{
	}

	virtual void Acquire(int32 CellIndex, const TArray<FMantleEntity>& Entities) override { Set->AcquireEntityAssets(HolderOf(CellIndex), Entities); }

	virtual void AcquireLater(int32 CellIndex, const TArray<FMantleEntity>& Entities) override { Set->AcquireEntityAssets(HolderOf(CellIndex), Entities, /*bLater*/ true); }

	virtual void Hasten(int32 CellIndex) override { Set->HastenHolder(HolderOf(CellIndex)); }

	virtual bool HasFilesStillComing() const override { return Set->HasFilesStillComing(); }

	virtual void GetState(int32 CellIndex, TArray<FString>& OutPending, TArray<FString>& OutFailed) override
	{
		const FMantlePlaceAssets::FHolderAssets Assets = Set->GetHolderAssets(HolderOf(CellIndex));
		OutPending = Assets.PendingIds;
		OutFailed = Assets.FailedIds;
	}

	virtual bool IsSettled(int32 CellIndex) override { return Set->IsHolderSettled(HolderOf(CellIndex)); }

	virtual void LogStall(TConstArrayView<int32> CellIndexes, TConstArrayView<FString> CellNames, int32 MaxLines) override
	{
		TArray<TPair<int64, FString>> Holders;
		for (int32 At = 0; At < CellIndexes.Num() && At < CellNames.Num(); ++At)
		{
			Holders.Emplace(HolderOf(CellIndexes[At]), CellNames[At]);
		}
		Set->LogStall(Holders, MaxLines);
	}

	virtual int64 GetAssetsAsked() const override { return Set->GetAssetsAsked(); }

	virtual void Release(int32 CellIndex) override { Set->ReleaseEntityAssets(HolderOf(CellIndex)); }

	virtual void SetNearCells(TConstArrayView<int32> Front, TConstArrayView<int32> Next) override
	{
		TArray<int64> FrontHolders;
		TArray<int64> NextHolders;
		for (const int32 CellIndex : Front)
		{
			FrontHolders.Add(HolderOf(CellIndex));
		}
		for (const int32 CellIndex : Next)
		{
			NextHolders.Add(HolderOf(CellIndex));
		}
		Set->SetNearHolders(FrontHolders, NextHolders);
	}

	virtual void SetBuildSlice(double Seconds) override { Set->SetStreamBuildSlice(Slot, Seconds); }

	virtual FMantleGroundAssets DescribeGround(int32 CellIndex) const override { return Set->DescribeGround(HolderOf(CellIndex)); }

	virtual void SetView(const FVector& Location) override { Set->SetTextureView(Location); }

	virtual void SetTextureDetailReach(double NearCm) override { Set->SetTextureDetailReach(NearCm); }

	virtual int64 GetNaniteRootPagesAttached() const override { return Set->GetNaniteRootPagesAttached(); }

	virtual int64 GetProgressMark() const override
	{
		const FMantlePlaceAssetProgress Progress = Set->GetProgress();
		return Progress.DoneBytes + Progress.ReadyCount + Progress.FailedCount;
	}

private:
	int64 HolderOf(int32 CellIndex) const { return (static_cast<int64>(Slot) << 32) | static_cast<int64>(static_cast<uint32>(CellIndex)); }

	TSharedRef<FMantlePlaceAssets> Set;
	int32 Slot = 0;
};
