// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCellStreamer.h"

#include "MantleCellAssets.h"
#include "MantleCellLoader.h"
#include "MantleCellStreamPlan.h"
#include "MantleCollisionGate.h"
#include "MantleFrameMarks.h"
#include "MantleRuntime.h"
#include "Misc/App.h"

// Ground markers: how long a solid square near the player takes to stand, and why a gate that closed had to wait. They only read and write log lines.

namespace MantleCellGroundPrivate
{
	/** A square touched this long by the gate's reach and still not standing is said once. */
	constexpr double LateSeconds = 1.0;
	constexpr int32 SquaresNamed = 6;
}

bool FMantleCellStreamer::MarksGround() const
{
	return Settings.Entities == EMantleCellEntities::CollisionOnly && FApp::CanEverRender();
}

double FMantleCellStreamer::GroundReachCm() const
{
	return FMantleCollisionGate::RadiusCm(BodyRadiusProvider ? BodyRadiusProvider() : 0.0, View.Velocity.Size());
}

bool FMantleCellStreamer::SquareStands(const FCell& Cell)
{
	return Cell.State == ECellState::Built || (Cell.State == ECellState::Ready && Cell.Cursor >= Cell.SolidPieces);
}

void FMantleCellStreamer::NoteGroundReach(const TArray<int32>& Candidates)
{
	const FMantleCellIndex& Index = Loader->GetIndex();
	const double Reach = GroundReachCm();
	const double Now = FPlatformTime::Seconds();
	for (const int32 CellIndex : Candidates)
	{
		const FMantleCellInfo& Info = Index.Cells[CellIndex];
		if (Info.Solid <= 0 || Loader->IsCellFailed(CellIndex) || FMantleCellStreamPlan::DistanceToCell(Info, View.Location) > Reach)
		{
			continue;
		}
		const FCell* Cell = Cells.Find(CellIndex);
		if (Cell && (SquareStands(*Cell) || Cell->State == ECellState::Removing))
		{
			continue;
		}
		FGroundWatch& Watch = Ground.FindOrAdd(CellIndex);
		if (Watch.TouchedAt < 0.0)
		{
			Watch.TouchedAt = Now;
			// A join, a placement or a teleport holds: the player was put inside the reach, and did not travel there.
			Watch.bPlaced = bHolding;
		}
	}
}

void FMantleCellStreamer::CheckGround()
{
	const double Now = FPlatformTime::Seconds();
	for (auto It = Ground.CreateIterator(); It; ++It)
	{
		FGroundWatch& Watch = It.Value();
		const FCell* Cell = Cells.Find(It.Key());
		if (Loader->IsCellFailed(It.Key()) || (Cell && Cell->State == ECellState::Removing) || (!Cell && !Watch.bNamed && Watch.TouchedAt < 0.0))
		{
			It.RemoveCurrent();
		}
		else if (Cell && SquareStands(*Cell))
		{
			LogGroundReady(It.Key(), *Cell, Watch, true);
			It.RemoveCurrent();
		}
		else if (Cell && !Watch.bSaidNo && Watch.TouchedAt >= 0.0 && Now - Watch.TouchedAt >= MantleCellGroundPrivate::LateSeconds)
		{
			Watch.bSaidNo = true;
			LogGroundReady(It.Key(), *Cell, Watch, false);
		}
	}
}

void FMantleCellStreamer::LogGroundReady(const int32 CellIndex, const FCell& Cell, const FGroundWatch& Watch, const bool bStands) const
{
	int32 HeldBack = 0;
	if ((!FMantleFrameWork::MarksAll() && !Watch.bNamed) || !FMantleFrameWork::TakeGroundLine(EMantleGroundLine::Ready, HeldBack))
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const FMantleCellInfo& Info = InfoOf(CellIndex);
	const double Asked = Cell.AssetsAskedAt;

	FString ReachIn = TEXT("none");
	if (Watch.TouchedAt >= 0.0)
	{
		ReachIn = FString::Printf(TEXT("-%.1f s"), Now - Watch.TouchedAt);
	}
	else if (View.Velocity.SizeSquared() > 1.0)
	{
		// Only a guide: the time until the reach gets there at this speed and direction.
		const double Reach = GroundReachCm();
		for (int32 Tenth = 1; Tenth <= 600; ++Tenth)
		{
			if (FMantleCellStreamPlan::DistanceToCell(Info, View.Location + View.Velocity * (Tenth * 0.1)) <= Reach)
			{
				ReachIn = FString::Printf(TEXT("%.1f s"), Tenth * 0.1);
				break;
			}
		}
	}

	FString Last = TEXT("last_model=-");
	if (CellAssets.IsValid())
	{
		const FMantleGroundAssets Assets = CellAssets->DescribeGround(CellIndex);
		if (Assets.bHasLast)
		{
			const FMantleGroundModel& Model = Assets.Last;
			// Against when the square asked for its models; "-" for a step not reached.
			const auto Since = [Asked](const double At) { return At > 0.0 && Asked > 0.0 ? FString::Printf(TEXT("%+.1f"), At - Asked) : FString(TEXT("-")); };
			Last = FString::Printf(TEXT("last_model=%s %s fetch=%s fetched=%s unpack=%s unpacked=%s built=%s solid=%s ahead=%d (near 0, textures %d, other %d)"), *Model.Id,
				Model.bPart ? TEXT("part") : TEXT("first_build"), *Since(Model.Times.Fetch), *Since(Model.Times.Fetched), *Since(Model.Times.Unpack), *Since(Model.Times.Unpacked),
				*Since(Model.Times.Built), *Since(Model.Times.Solid), Model.Times.Ahead, Model.Times.AheadTextures, Model.Times.Ahead - Model.Times.AheadTextures);
		}
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_GROUND_READY square=%s near=none asked=%s reach_in=%s placed=%s ready=%s %s (held back %d)"), *Info.KeyString(),
		Asked > 0.0 ? *FString::Printf(TEXT("%.1f s ago"), Now - Asked) : TEXT("-"), *ReachIn, Watch.bPlaced ? TEXT("yes") : TEXT("no"), bStands ? TEXT("yes") : TEXT("no"), *Last, HeldBack);
}

void FMantleCellStreamer::LogGroundWait(const FMantleCellAreaQuery& Query, const FString& Body, const double SpeedCmPerSecond)
{
	if (!MarksGround() || !bIndexReady || bStopped)
	{
		return;
	}
	const FMantleCellIndex& Index = Loader->GetIndex();
	FMantleCellStreamPlan::FPath Path;
	Path.Add(Query.Point);
	TArray<double> Radii;
	Radii.Init(Query.RadiusCm, Index.Levels.Num());
	TArray<int32> Near;
	FMantleCellStreamPlan::CellsNear(Index, LevelOverhangs, Radii, Path, Near);

	const double Now = FPlatformTime::Seconds();
	FString Squares;
	int32 Waiting = 0;
	for (const int32 CellIndex : Near)
	{
		const FMantleCellInfo& Info = Index.Cells[CellIndex];
		if (Info.Solid <= 0 || Loader->IsCellFailed(CellIndex) || FMantleCellStreamPlan::DistanceToCell(Info, Query.Point) > Query.RadiusCm)
		{
			continue;
		}
		const FCell* Cell = Cells.Find(CellIndex);
		if (Cell && SquareStands(*Cell))
		{
			continue;
		}
		Ground.FindOrAdd(CellIndex).bNamed = true;
		if (++Waiting > MantleCellGroundPrivate::SquaresNamed)
		{
			continue;
		}
		const TCHAR* State = !Cell ? TEXT("not asked") : Cell->State == ECellState::Loading ? TEXT("reading")
			: Cell->State == ECellState::Assets ? TEXT("waiting for models") : TEXT("building pieces");
		Squares += FString::Printf(TEXT("%s%s %s"), Squares.IsEmpty() ? TEXT("") : TEXT("; "), *Info.KeyString(), State);
		if (Cell && Cell->State == ECellState::Assets && CellAssets.IsValid())
		{
			const FMantleGroundAssets Assets = CellAssets->DescribeGround(CellIndex);
			Squares += FString::Printf(TEXT(", %d of %d missing"), Assets.Missing, Assets.Total);
		}
		Squares += TEXT(", near=none");
		if (Cell && Cell->AssetsAskedAt > 0.0)
		{
			Squares += FString::Printf(TEXT(", asked %.1f s ago"), Now - Cell->AssetsAskedAt);
		}
	}
	if (Waiting > MantleCellGroundPrivate::SquaresNamed)
	{
		Squares += FString::Printf(TEXT("; and %d more"), Waiting - MantleCellGroundPrivate::SquaresNamed);
	}
	int32 HeldBack = 0;
	if (FMantleFrameWork::TakeGroundLine(EMantleGroundLine::Wait, HeldBack))
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_GROUND_WAIT body=%s speed=%.1f squares=%d: %s (held back %d)"), *Body, SpeedCmPerSecond / 100.0, Waiting, *Squares, HeldBack);
	}
}

void FMantleCellStreamer::NotePictureReady(const int32 CellIndex, const double WaitedSeconds)
{
	if (bHolding || BuildsSolids(Settings.Entities) || !FApp::CanEverRender())
	{
		return;
	}
	const FMantleCellInfo& Info = InfoOf(CellIndex);
	const double Distance = FMantleCellStreamPlan::DistanceToCell(Info, View.Location);
	const double Reach = FMantleCellStreamPlan::ReachOf(Info, Settings);
	const bool bLate = Distance < Reach;
	++PicturesReady;
	PicturesLate += bLate ? 1 : 0;
	PictureWaitSeconds += WaitedSeconds;
	LongestPictureWaitSeconds = FMath::Max(LongestPictureWaitSeconds, WaitedSeconds);
	if (FMantleFrameWork::MarksAll())
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PICTURE_READY square=%s waited=%.2f distance=%.0f reach=%.0f late=%s"), *Info.KeyString(), WaitedSeconds, Distance / 100.0, Reach / 100.0,
			bLate ? TEXT("yes") : TEXT("no"));
	}
}
