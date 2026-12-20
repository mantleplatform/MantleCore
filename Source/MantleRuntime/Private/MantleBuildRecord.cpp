// Copyright Joshua Eger. All Rights Reserved.
#include "MantleBuildRecord.h"

#include "HAL/PlatformTime.h"

#include <atomic>

namespace
{
	using namespace MantleBuildRecord;

	struct FRecord
	{
		/** Odd while the record is being written. */
		std::atomic<uint32> Sequence{0};
		std::atomic<bool> bActive{false};
		TCHAR Kind[KindChars] = {};
		TCHAR Id[IdChars] = {};
		int32 Vertices = -1;
		int32 Triangles = -1;
		double StartSeconds = 0.0;
	};
	FRecord GRecord;
	std::atomic<FBeginHook> GBeginHook{nullptr};

	void CopyText(TCHAR* Out, int32 Cap, const TCHAR* In)
	{
		int32 I = 0;
		for (; In && In[I] && I < Cap - 1; ++I)
		{
			Out[I] = In[I];
		}
		Out[I] = 0;
	}
}

namespace MantleBuildRecord
{
	void Begin(const TCHAR* Kind, const TCHAR* Id, int32 Vertices, int32 Triangles)
	{
		GRecord.Sequence.fetch_add(1, std::memory_order_acq_rel);
		CopyText(GRecord.Kind, KindChars, Kind);
		CopyText(GRecord.Id, IdChars, Id);
		GRecord.Vertices = Vertices;
		GRecord.Triangles = Triangles;
		GRecord.StartSeconds = FPlatformTime::Seconds();
		GRecord.bActive.store(true, std::memory_order_release);
		GRecord.Sequence.fetch_add(1, std::memory_order_acq_rel);
		if (const FBeginHook Hook = GBeginHook.load(std::memory_order_relaxed))
		{
			Hook();
		}
	}

	void SetBeginHook(FBeginHook Hook)
	{
		GBeginHook.store(Hook, std::memory_order_relaxed);
	}

	void End()
	{
		GRecord.Sequence.fetch_add(1, std::memory_order_acq_rel);
		GRecord.bActive.store(false, std::memory_order_release);
		GRecord.Sequence.fetch_add(1, std::memory_order_acq_rel);
	}

	bool Read(FSnapshot& Out)
	{
		for (int32 Try = 0; Try < 8; ++Try)
		{
			const uint32 Before = GRecord.Sequence.load(std::memory_order_acquire);
			if ((Before & 1u) != 0)
			{
				continue; // being written: look again
			}
			if (!GRecord.bActive.load(std::memory_order_acquire))
			{
				return false;
			}
			FMemory::Memcpy(Out.Kind, GRecord.Kind, sizeof(Out.Kind));
			FMemory::Memcpy(Out.Id, GRecord.Id, sizeof(Out.Id));
			Out.Vertices = GRecord.Vertices;
			Out.Triangles = GRecord.Triangles;
			const double Start = GRecord.StartSeconds;
			std::atomic_thread_fence(std::memory_order_acquire);
			if (GRecord.Sequence.load(std::memory_order_acquire) == Before)
			{
				Out.Kind[KindChars - 1] = 0;
				Out.Id[IdChars - 1] = 0;
				Out.Seconds = FMath::Max(0.0, FPlatformTime::Seconds() - Start);
				return true;
			}
		}
		return false;
	}
}
