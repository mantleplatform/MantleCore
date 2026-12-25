// Copyright Joshua Eger. All Rights Reserved.
#include "MantleFrameMarks.h"

#include "MantleRuntime.h"

#include "ContentStreaming.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include "UObject/UObjectGlobals.h"

namespace MantleFrameMarksPrivate
{
	/** A frame over this is always logged; so is one over MiddleTimes the middle of the last Kept frames. */
	constexpr double SlowFrameSeconds = 0.050;
	constexpr double MiddleTimes = 1.5;
	constexpr int32 Kept = 300;
	/** The middle is worked out again every this many frames. */
	constexpr int32 MiddleEvery = 30;

	struct FWatch
	{
		FMantleFrameWork Work;
		TArray<double> Last;
		int32 Next = 0;
		int32 UntilMiddle = 0;
		double Middle = 0.0;
		double FrameStart = 0.0;
		/** Garbage collection in this frame: the reachability analysis, then the rest of the same call (unhashing, and any purge done in it). */
		double CollectStart = 0.0;
		double ReachEnd = 0.0;
		double ReachSeconds = 0.0;
		double CollectRestSeconds = 0.0;
		int32 Collections = 0;
		int32 PurgesFinished = 0;
		/** An incremental purge or analysis still under way at the end of the last frame: this frame ran a slice of it. */
		bool bPurgeWasPending = false;
		bool bReachWasPending = false;

		void EndFrame()
		{
			const double Now = FPlatformTime::Seconds();
			const double Took = FrameStart > 0.0 ? Now - FrameStart : 0.0;
			FrameStart = Now;
			const bool bPurgePending = IsIncrementalPurgePending();
			const bool bReachPending = IsIncrementalReachabilityAnalysisPending();
			const bool bOver50 = Took > SlowFrameSeconds;
			const bool bOverMiddle = Middle > 0.0 && Took > Middle * MiddleTimes;
			if (bOver50 || bOverMiddle)
			{
				WriteLine(Took, bOver50, bOverMiddle, bPurgePending, bReachPending);
			}
			if (Took > 0.0)
			{
				if (Last.Num() < Kept)
				{
					Last.Add(Took);
				}
				else
				{
					Last[Next] = Took;
					Next = (Next + 1) % Kept;
				}
				if (--UntilMiddle <= 0)
				{
					UntilMiddle = MiddleEvery;
					TArray<double> Sorted = Last;
					Sorted.Sort();
					Middle = Sorted[Sorted.Num() / 2];
				}
			}
			bPurgeWasPending = bPurgePending;
			bReachWasPending = bReachPending;
			Work = FMantleFrameWork();
			ReachSeconds = 0.0;
			CollectRestSeconds = 0.0;
			Collections = 0;
			PurgesFinished = 0;
		}

		void WriteLine(const double Took, const bool bOver50, const bool bOverMiddle, const bool bPurgePending, const bool bReachPending) const
		{
			FString What;
			const auto Add = [&What](const bool bHappened, const TCHAR* Name)
			{
				if (bHappened)
				{
					What += What.IsEmpty() ? TEXT("") : TEXT(",");
					What += Name;
				}
			};
			Add(Work.CellsBuilt + Work.PiecesBuilt + Work.FarSetsBuilt + Work.ModelBuilds > 0, TEXT("built"));
			Add(Work.CellsReleased + Work.ActorsRemoved + Work.FarSetsReleased + Work.RecordDrops > 0, TEXT("released"));
			Add(Collections > 0 || bReachPending || bReachWasPending, TEXT("gc-reach"));
			Add(PurgesFinished > 0 || bPurgePending || bPurgeWasPending, TEXT("gc-purge"));
			Add(Work.SolidsBuilt + Work.RebuildStarts + Work.RebuildFinishes + Work.CollisionCooked > 0, TEXT("collision"));
			Add(Work.CellFiles + Work.Fetches + Work.Decodes + Work.Answers > 0, TEXT("reads"));
			// The engine's own texture and mesh streamer: how many things it is still bringing in.
			const int32 EngineWanting = IStreamingManager::HasShutdown() ? 0 : IStreamingManager::Get().GetNumWantingResources();
			Add(Work.TextureSwaps > 0 || Work.TextureDetailSeconds >= 0.001 || EngineWanting > 0, TEXT("textures"));
			Add(Work.TerrainBuilds + Work.TerrainSwapsIn + Work.TerrainSwapsOut > 0, TEXT("terrain"));
			// Searches count as a kind of work of their own once they take a millisecond of the frame.
			Add(Work.RebuildSearchSeconds >= 0.001, TEXT("search-rebuild"));
			Add(Work.DropSearchSeconds >= 0.001, TEXT("search-drop"));
			UE_LOG(LogMantle, Log,
				TEXT("MANTLE_FRAME_SLOW frame %llu %.1f ms (middle %.1f ms, over50=%d overmiddle=%d) what=%s | built cells=%lld pieces=%lld farsets=%lld models=%d")
				TEXT(" | released cells=%lld actors=%lld farsets=%lld records=%d | collision solids=%lld rebuild_starts=%d rebuild_finishes=%d cooked=%d")
				TEXT(" | reads cellfiles=%d fetches=%d decodes=%d answers=%d | gc collections=%d reach=%.1f ms rest=%.1f ms reach_pending=%d purge_pending=%d purges_done=%d")
				TEXT(" | textures swaps=%d detail=%.1f ms engine_wanting=%d | terrain builds=%d in=%d out=%d %.1f ms")
				TEXT(" | searches rebuild=%d %.2f ms drop=%d %.2f ms")
				TEXT(" | tick %.1f ms (remove %.1f, build %.1f, pump %.1f) at=(%.0f, %.0f, %.0f)"),
				static_cast<uint64>(GFrameCounter), Took * 1000.0, Middle * 1000.0, bOver50 ? 1 : 0, bOverMiddle ? 1 : 0, What.IsEmpty() ? TEXT("none") : *What,
				Work.CellsBuilt, Work.PiecesBuilt, Work.FarSetsBuilt, Work.ModelBuilds, Work.CellsReleased, Work.ActorsRemoved, Work.FarSetsReleased, Work.RecordDrops,
				Work.SolidsBuilt, Work.RebuildStarts, Work.RebuildFinishes, Work.CollisionCooked, Work.CellFiles, Work.Fetches, Work.Decodes, Work.Answers,
				Collections, ReachSeconds * 1000.0, CollectRestSeconds * 1000.0, bReachPending || bReachWasPending ? 1 : 0, bPurgePending || bPurgeWasPending ? 1 : 0, PurgesFinished,
				Work.TextureSwaps, Work.TextureDetailSeconds * 1000.0, EngineWanting, Work.TerrainBuilds, Work.TerrainSwapsIn, Work.TerrainSwapsOut, Work.TerrainSeconds * 1000.0,
				Work.RebuildSearches, Work.RebuildSearchSeconds * 1000.0, Work.DropSearches, Work.DropSearchSeconds * 1000.0,
				Work.TickSeconds * 1000.0, Work.RemoveSeconds * 1000.0, Work.BuildSeconds * 1000.0, Work.PumpSeconds * 1000.0, Work.At.X, Work.At.Y, Work.At.Z);
		}
	};

	static FWatch& Watch()
	{
		static FWatch* const Instance = []()
		{
			FWatch* const Made = new FWatch();
			// Never removed: the watch lives as long as the process.
			FCoreDelegates::OnEndFrame.AddLambda([Made]() { Made->EndFrame(); });
			FCoreUObjectDelegates::GetPreGarbageCollectDelegate().AddLambda([Made]()
			{
				Made->CollectStart = FPlatformTime::Seconds();
				Made->ReachEnd = 0.0;
				++Made->Collections;
			});
			FCoreUObjectDelegates::PostReachabilityAnalysis.AddLambda([Made]()
			{
				Made->ReachEnd = FPlatformTime::Seconds();
				Made->ReachSeconds += Made->ReachEnd - Made->CollectStart;
			});
			FCoreUObjectDelegates::GetPostGarbageCollect().AddLambda([Made]()
			{
				Made->CollectRestSeconds += FPlatformTime::Seconds() - (Made->ReachEnd > 0.0 ? Made->ReachEnd : Made->CollectStart);
			});
			FCoreUObjectDelegates::GetPostPurgeGarbageDelegate().AddLambda([Made]() { ++Made->PurgesFinished; });
			return Made;
		}();
		return *Instance;
	}
}

FMantleFrameWork& FMantleFrameWork::Current()
{
	return MantleFrameMarksPrivate::Watch().Work;
}
