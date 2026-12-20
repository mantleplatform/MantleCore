// Copyright Joshua Eger. All Rights Reserved.
#include "MantleDistanceFieldRefresh.h"

bool FMantleDistanceFieldRefresh::Step(const double Now, const FVector& Camera, const int64 Served)
{
	const bool bFirst = LastAt < 0.0;
	const double Passed = Now - LastAt;
	if (!bFirst && Passed <= 0.0)
	{
		return false;
	}
	const bool bFast = !bFirst && FVector::Dist(Camera, LastCamera) > FastMetersPerSecond * 100.0 * Passed;
	if (bFirst || bFast)
	{
		SlowSince = Now;
		bPending |= bFast;
	}
	if (bFirst || Served != LastServed)
	{
		ServedAt = Now;
	}
	LastCamera = Camera;
	LastServed = Served;
	LastAt = Now;
	if (!bPending || bFast || Now - SlowSince < QuietSeconds || (Now - ServedAt < QuietSeconds && Now - SlowSince < MostSeconds))
	{
		return false;
	}
	bPending = false;
	return true;
}
