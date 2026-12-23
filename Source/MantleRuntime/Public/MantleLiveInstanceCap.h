// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/** Which standing cells make way for a nearer one under a live-instance limit (Terrain grass and Scatter cells). */
namespace MantleLiveInstanceCap
{
	struct FCell
	{
		/** From the view to the cell, cm. */
		double Distance = 0.0;
		int32 Instances = 0;
	};

	/**
	 * Whether a cell of NewCount instances, NewDistance from the view, can stand under MaxLive when LiveTotal already stand. OutRelease gets the
	 * indices of the cells of Live to take down for it: the farthest first, only ones more than Margin farther than the new cell (so two cells
	 * about as near never trade places), and none when there is room already or when even those would not make it.
	 */
	inline bool MakeRoom(const TConstArrayView<FCell> Live, const double NewDistance, const int32 NewCount, const int64 LiveTotal, const int64 MaxLive,
		const double Margin, TArray<int32>& OutRelease)
	{
		OutRelease.Reset();
		int64 Over = LiveTotal + NewCount - MaxLive;
		if (Over <= 0)
		{
			return true;
		}
		TArray<int32> Farther;
		for (int32 Index = 0; Index < Live.Num(); ++Index)
		{
			if (Live[Index].Instances > 0 && Live[Index].Distance > NewDistance + Margin)
			{
				Farther.Add(Index);
			}
		}
		Farther.Sort([&Live](const int32 A, const int32 B) { return Live[A].Distance > Live[B].Distance; });
		for (const int32 Index : Farther)
		{
			OutRelease.Add(Index);
			Over -= Live[Index].Instances;
			if (Over <= 0)
			{
				return true;
			}
		}
		OutRelease.Reset();
		return false;
	}
}
