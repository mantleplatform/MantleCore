// Copyright Joshua Eger. All Rights Reserved.
#include "MantleFrameMarks.h"

#include "MantleRuntime.h"

#include "ContentStreaming.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "UObject/UObjectGlobals.h"

namespace MantleFrameMarksPrivate
{
	/** A frame over this is logged; with -MantleFrameMarksAll, so is one over MiddleTimes the middle of the last Kept frames. */
	constexpr double SlowFrameSeconds = 0.050;
	constexpr double MiddleTimes = 1.5;
	constexpr int32 Kept = 300;
	/** The middle is worked out again every this many frames. */
	constexpr int32 MiddleEvery = 30;

	static bool LogsEverything()
	{
		static const bool bEverything = FParse::Param(FCommandLine::Get(), TEXT("MantleFrameMarksAll"));
		return bEverything;
	}

	struct FWatch
	{
		FMantleFrameWork Work;
		FMantleLogLimit Limit;
		/** A dedicated server has no frames to draw: it only empties the counts each frame. */
		bool bDraws = false;
		/** The frame lengths kept for the middle, only with -MantleFrameMarksAll. */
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
			if (!bDraws)
			{
				Work = FMantleFrameWork();
				return;
			}
			const double Now = FPlatformTime::Seconds();
			const double Took = FrameStart > 0.0 ? Now - FrameStart : 0.0;
			FrameStart = Now;
			const bool bPurgePending = IsIncrementalPurgePending();
			const bool bReachPending = IsIncrementalReachabilityAnalysisPending();
			// The engine sleeps out a frame-rate cap inside the frame (a window in the background can be held to 5 fps): that wait is not a freeze, so both tests leave it out.
			const double Busy = FMath::Max(0.0, Took - FApp::GetIdleTime());
			const bool bOver50 = Busy > SlowFrameSeconds;
			const bool bOverMiddle = Middle > 0.0 && Busy > Middle * MiddleTimes;
			int32 HeldBack = 0;
			if (LogsEverything() ? bOver50 || bOverMiddle : bOver50 && Limit.Take(Now, HeldBack))
			{
				WriteLine(Took, bOver50, bOverMiddle, bPurgePending, bReachPending, HeldBack);
			}
			if (LogsEverything() && Took > 0.0)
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

		void WriteLine(const double Took, const bool bOver50, const bool bOverMiddle, const bool bPurgePending, const bool bReachPending, const int32 HeldBack) const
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
			Add(Work.SolidsBuilt + Work.SolidStarts + Work.SolidAttaches + Work.CollisionCooked > 0, TEXT("collision"));
			Add(Work.CellFiles + Work.Fetches + Work.Decodes + Work.Answers > 0, TEXT("reads"));
			// The engine's own texture and mesh streamer: how many things it is still bringing in.
			const int32 EngineWanting = IStreamingManager::HasShutdown() ? 0 : IStreamingManager::Get().GetNumWantingResources();
			Add(Work.TextureSwaps > 0 || Work.TextureDetailSeconds >= 0.001 || EngineWanting > 0, TEXT("textures"));
			Add(Work.TerrainBuilds + Work.TerrainSwapsIn + Work.TerrainSwapsOut > 0, TEXT("terrain"));
			UE_LOG(LogMantle, Log,
				TEXT("MANTLE_FRAME_SLOW frame %llu %.1f ms (middle %.1f ms, over50=%d overmiddle=%d) what=%s | built cells=%lld pieces=%lld farsets=%lld models=%d")
				TEXT(" | released cells=%lld actors=%lld farsets=%lld records=%d | collision solids=%lld solid_starts=%d solid_attaches=%d cooked=%d")
				TEXT(" | reads cellfiles=%d fetches=%d decodes=%d answers=%d | gc collections=%d reach=%.1f ms rest=%.1f ms reach_pending=%d purge_pending=%d purges_done=%d")
				TEXT(" | textures swaps=%d detail=%.1f ms engine_wanting=%d | terrain builds=%d in=%d out=%d %.1f ms")
				TEXT(" | tick %.1f ms (remove %.1f, build %.1f, pump %.1f) at=(%.0f, %.0f, %.0f) held_back=%d"),
				static_cast<uint64>(GFrameCounter), Took * 1000.0, Middle * 1000.0, bOver50 ? 1 : 0, bOverMiddle ? 1 : 0, What.IsEmpty() ? TEXT("none") : *What,
				Work.CellsBuilt, Work.PiecesBuilt, Work.FarSetsBuilt, Work.ModelBuilds, Work.CellsReleased, Work.ActorsRemoved, Work.FarSetsReleased, Work.RecordDrops,
				Work.SolidsBuilt, Work.SolidStarts, Work.SolidAttaches, Work.CollisionCooked, Work.CellFiles, Work.Fetches, Work.Decodes, Work.Answers,
				Collections, ReachSeconds * 1000.0, CollectRestSeconds * 1000.0, bReachPending || bReachWasPending ? 1 : 0, bPurgePending || bPurgeWasPending ? 1 : 0, PurgesFinished,
				Work.TextureSwaps, Work.TextureDetailSeconds * 1000.0, EngineWanting, Work.TerrainBuilds, Work.TerrainSwapsIn, Work.TerrainSwapsOut, Work.TerrainSeconds * 1000.0,
				Work.TickSeconds * 1000.0, Work.RemoveSeconds * 1000.0, Work.BuildSeconds * 1000.0, Work.PumpSeconds * 1000.0, Work.At.X, Work.At.Y, Work.At.Z, HeldBack);
		}
	};

	static FWatch& Watch()
	{
		static FWatch* const Instance = []()
		{
			FWatch* const Made = new FWatch();
			Made->bDraws = FApp::CanEverRender();
			// Never removed: the watch lives as long as the process.
			FCoreDelegates::OnEndFrame.AddLambda([Made]() { Made->EndFrame(); });
			if (!Made->bDraws)
			{
				return Made;
			}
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

bool FMantleLogLimit::Take(const double Now, int32& OutHeldBack)
{
	if (Count == PerMinute && Now - Written[Next] < 60.0)
	{
		++Held;
		return false;
	}
	Written[Next] = Now;
	Next = (Next + 1) % PerMinute;
	Count = FMath::Min(Count + 1, PerMinute);
	OutHeldBack = Held;
	Held = 0;
	return true;
}

bool FMantleFrameWork::TakeLoadingLine(const double Seconds, int32& OutHeldBack)
{
	using namespace MantleFrameMarksPrivate;
	OutHeldBack = 0;
	if (LogsEverything())
	{
		return true;
	}
	static FMantleLogLimit Limit;
	return FApp::CanEverRender() && Seconds > SlowFrameSeconds && Limit.Take(FPlatformTime::Seconds(), OutHeldBack);
}

bool FMantleGroundLineLimit::Take(const EMantleGroundLine Kind, const double Now, const bool bEverything, const bool bDraws, int32& OutHeldBack)
{
	OutHeldBack = 0;
	return bDraws && (bEverything || Limits[static_cast<int32>(Kind)].Take(Now, OutHeldBack));
}

bool FMantleFrameWork::MarksAll()
{
	return MantleFrameMarksPrivate::LogsEverything();
}

bool FMantleFrameWork::TakeGroundLine(const EMantleGroundLine Kind, int32& OutHeldBack)
{
	static FMantleGroundLineLimit Limit;
	return Limit.Take(Kind, FPlatformTime::Seconds(), MarksAll(), FApp::CanEverRender(), OutHeldBack);
}

FMantleFrameWork& FMantleFrameWork::Current()
{
	return MantleFrameMarksPrivate::Watch().Work;
}
