// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * #500: which place asset the game thread is building right now, kept for crash reports. A freeze or a crash inside FMantlePlaceAssets::BuildOne used to say only
 * "building a mesh"; with this the report names the kind, the id and the size.
 *
 * One fixed record, no heap: Begin and End write it (a sequence number around the write, so a reader never sees half of it), Read copies it from any thread, the
 * crashing one included. Builds run one at a time on the game thread, so there is one writer. The cost per build is a few stores.
 */
namespace MantleBuildRecord
{
	constexpr int32 KindChars = 16;
	constexpr int32 IdChars = 96;

	struct FSnapshot
	{
		TCHAR Kind[KindChars] = {};
		TCHAR Id[IdChars] = {};
		/** -1 when not known (a texture, a sound). */
		int32 Vertices = -1;
		int32 Triangles = -1;
		/** How long the build has run when Read copied it. */
		double Seconds = 0.0;
	};

	/** A build starts: its kind ("mesh"), its id (cut to IdChars) and its size where known. */
	MANTLERUNTIME_API void Begin(const TCHAR* Kind, const TCHAR* Id, int32 Vertices = -1, int32 Triangles = -1);

	/** The build is over. */
	MANTLERUNTIME_API void End();

	/** Copies the record; false when no build is running. Any thread, no heap, never waits. */
	MANTLERUNTIME_API bool Read(FSnapshot& Out);

	/**
	 * Called at the end of Begin, inside the recorded section. Nothing sets it in a normal build; the crash-test build uses it to stop a build on purpose
	 * (Mantle.CrashTest.BuildFreeze). Cost without it: one atomic load per build.
	 */
	using FBeginHook = void (*)();
	MANTLERUNTIME_API void SetBeginHook(FBeginHook Hook);

	/** Begin on construction, End on destruction. */
	struct FScope
	{
		FScope(const TCHAR* Kind, const TCHAR* Id, int32 Vertices = -1, int32 Triangles = -1) { Begin(Kind, Id, Vertices, Triangles); }
		~FScope() { End(); }
		FScope(const FScope&) = delete;
		FScope& operator=(const FScope&) = delete;
	};
}
