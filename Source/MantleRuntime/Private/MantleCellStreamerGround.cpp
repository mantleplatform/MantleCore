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

void FMantleGroundWatch::Touch(const double Now, const bool bHolding)
{
	if (TouchedAt < 0.0)
	{
		TouchedAt = Now;
		// A join, a placement or a teleport holds: the player was put inside the reach, and did not travel there.
		bPlaced = bHolding;
	}
}

bool FMantleGroundWatch::Leave()
{
	const bool bUnsaid = TouchedAt >= 0.0 && !bSaidNo;
	TouchedAt = -1.0;
	bPlaced = false;
	bSaidNo = false;
	return bUnsaid;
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
		Ground.FindOrAdd(CellIndex).Touch(Now, bHolding);
	}
}

void FMantleCellStreamer::CheckGround()
{
	const double Now = FPlatformTime::Seconds();
	const double Reach = GroundReachCm();
	for (auto It = Ground.CreateIterator(); It; ++It)
	{
		FMantleGroundWatch& Watch = It.Value();
		const FCell* Cell = Cells.Find(It.Key());
		if (Loader->IsCellFailed(It.Key()))
		{
			It.RemoveCurrent();
			continue;
		}
		if (Cell && SquareStands(*Cell))
		{
			LogGroundReady(It.Key(), Cell, Watch, true, false);
			It.RemoveCurrent();
			continue;
		}
		if (Watch.TouchedAt >= 0.0 && FMantleCellStreamPlan::DistanceToCell(InfoOf(It.Key()), View.Location) > Reach)
		{
			const FMantleGroundWatch Before = Watch;
			if (Watch.Leave())
			{
				LogGroundReady(It.Key(), Cell, Before, false, true);
			}
		}
		if ((Cell && Cell->State == ECellState::Removing) || (!Cell && !Watch.bNamed && Watch.TouchedAt < 0.0))
		{
			It.RemoveCurrent();
		}
		else if (!Watch.bSaidNo && Watch.TouchedAt >= 0.0 && Now - Watch.TouchedAt >= MantleCellGroundPrivate::LateSeconds)
		{
			Watch.bSaidNo = true;
			LogGroundReady(It.Key(), Cell, Watch, false, false);
		}
	}
}

void FMantleCellStreamer::LogGroundReady(const int32 CellIndex, const FCell* Cell, const FMantleGroundWatch& Watch, const bool bStands, const bool bLeft) const
{
	int32 HeldBack = 0;
	if ((!FMantleFrameWork::MarksAll() && !Watch.bNamed) || !FMantleFrameWork::TakeGroundLine(EMantleGroundLine::Ready, HeldBack))
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const FMantleCellInfo& Info = InfoOf(CellIndex);
	const double Asked = Cell ? Cell->AssetsAskedAt : 0.0;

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
	// The marker's own cost, printed, so a run can tell it from the game's.
	double DescribeMs = 0.0;
	if (Cell && CellAssets.IsValid())
	{
		const double DescribeStart = FPlatformTime::Seconds();
		const FMantleGroundAssets Assets = CellAssets->DescribeGround(CellIndex);
		DescribeMs = (FPlatformTime::Seconds() - DescribeStart) * 1000.0;
		if (Assets.bHasLast)
		{
			const FMantleGroundModel& Model = Assets.Last;
			// Against when the square asked for its models; "-" for a step not reached.
			const auto Since = [Asked](const double At) { return At > 0.0 && Asked > 0.0 ? FString::Printf(TEXT("%+.1f"), At - Asked) : FString(TEXT("-")); };
			Last = FString::Printf(TEXT("last_model=%s %s fetch=%s fetched=%s unpack=%s unpacked=%s built=%s solid=%s ahead=%s"), *Model.Id,
				Model.bPart ? TEXT("part") : TEXT("first_build"), *Since(Model.Times.Fetch), *Since(Model.Times.Fetched), *Since(Model.Times.Unpack), *Since(Model.Times.Unpacked),
				*Since(Model.Times.Built), *Since(Model.Times.Solid),
				Model.Times.Ahead < 0 ? TEXT("-") : *FString::Printf(TEXT("%d (near %d, textures %d, other %d)"), Model.Times.Ahead, Model.Times.AheadNear, Model.Times.AheadTextures, Model.Times.Ahead - Model.Times.AheadNear - Model.Times.AheadTextures));
		}
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_GROUND_READY square=%s near=none asked=%s reach_in=%s placed=%s ready=%s%s%s %s describe=%.2f ms (held back %d)"), *Info.KeyString(),
		Asked > 0.0 ? *FString::Printf(TEXT("%.1f s ago"), Now - Asked) : TEXT("-"), *ReachIn, Watch.bPlaced ? TEXT("yes") : TEXT("no"), bStands ? TEXT("yes") : TEXT("no"),
		bLeft ? TEXT(" left=yes") : TEXT(""), Cell ? TEXT("") : TEXT(" state=not asked"), *Last, DescribeMs, HeldBack);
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

	TArray<int32> Waiting;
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
		Waiting.Add(CellIndex);
	}
	int32 HeldBack = 0;
	if (!FMantleFrameWork::TakeGroundLine(EMantleGroundLine::Wait, HeldBack))
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	FString Squares;
	double DescribeSeconds = 0.0;
	for (int32 At = 0; At < FMath::Min(Waiting.Num(), MantleCellGroundPrivate::SquaresNamed); ++At)
	{
		const int32 CellIndex = Waiting[At];
		const FCell* Cell = Cells.Find(CellIndex);
		const TCHAR* State = !Cell ? TEXT("not asked") : Cell->State == ECellState::Loading ? TEXT("reading")
			: Cell->State == ECellState::Assets ? TEXT("waiting for models") : TEXT("building pieces");
		Squares += FString::Printf(TEXT("%s%s %s"), Squares.IsEmpty() ? TEXT("") : TEXT("; "), *Index.Cells[CellIndex].KeyString(), State);
		if (Cell && Cell->State == ECellState::Assets && CellAssets.IsValid())
		{
			const double DescribeStart = FPlatformTime::Seconds();
			const FMantleGroundAssets Assets = CellAssets->DescribeGround(CellIndex);
			DescribeSeconds += FPlatformTime::Seconds() - DescribeStart;
			Squares += FString::Printf(TEXT(", %d of %d missing"), Assets.Missing, Assets.Total);
		}
		Squares += TEXT(", near=none");
		if (Cell && Cell->AssetsAskedAt > 0.0)
		{
			Squares += FString::Printf(TEXT(", asked %.1f s ago"), Now - Cell->AssetsAskedAt);
		}
	}
	if (Waiting.Num() > MantleCellGroundPrivate::SquaresNamed)
	{
		Squares += FString::Printf(TEXT("; and %d more"), Waiting.Num() - MantleCellGroundPrivate::SquaresNamed);
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_GROUND_WAIT body=%s speed=%.1f squares=%d: %s describe=%.2f ms (held back %d)"), *Body, SpeedCmPerSecond / 100.0, Waiting.Num(), *Squares,
		DescribeSeconds * 1000.0, HeldBack);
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
