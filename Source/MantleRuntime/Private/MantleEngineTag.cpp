// Copyright Joshua Eger. All Rights Reserved.
#include "MantleEngineTag.h"

#include "Misc/EngineVersion.h"

namespace MantleEngineTagPrivate
{
	struct FCheckedRelease
	{
		int32 Major;
		int32 Minor;
		int32 Patch;
		int32 Family;
	};

	/**
	 * The engine releases whose Nanite (MND1) and Lumen (MLD1) side files have been compared: rows with the same Family read each
	 * other's files. A release that is not here reads only its own. Add one only after comparing its engine source with a family's,
	 * and say what was compared below. The backend holds the same table (backend/internal/places/engine_tag.go; a test compares them).
	 *
	 * Family 1, checked 2026-12-03 on EpicGames/UnrealEngine tags 5.8.0-release to 5.8.4-release (paths under Engine/):
	 * - Byte-identical in all five: Source/Runtime/Engine/Public/Rendering/NaniteResources.h, .../Private/Rendering/NaniteStreamingManager.cpp,
	 *   .../Public/DistanceFieldAtlas.h, .../Private/DistanceFieldAtlas.cpp, .../Public/MeshCardBuild.h, .../Private/MeshCardRepresentation.cpp,
	 *   Source/Developer/NaniteBuilder/Private/Encode/, Shaders/Shared/NaniteDefinitions.h, Shaders/Private/Nanite/NaniteDataDecode.ush.
	 * - .../Private/Rendering/NaniteResources.cpp changes once (5.8.1, which blend modes count as translucent, line 719); the
	 *   operator<< of the hierarchy node, page streaming state and page range key (lines 290, 307, 319) are the same.
	 * - .../Public/MeshCardRepresentation.h changes once (5.8.1, TLumenCardOBB::TransformBy's arithmetic); its operator<< (line 165) is the same.
	 */
	constexpr FCheckedRelease CheckedReleases[] = {
		{ 5, 8, 0, 1 },
		{ 5, 8, 1, 1 },
		{ 5, 8, 2, 1 },
		{ 5, 8, 3, 1 },
		{ 5, 8, 4, 1 },
	};

	/** The release's family, or 0 for one nobody has checked. */
	int32 FamilyOf(const int32 Major, const int32 Minor, const int32 Patch)
	{
		for (const FCheckedRelease& Release : CheckedReleases)
		{
			if (Release.Major == Major && Release.Minor == Minor && Release.Patch == Patch)
			{
				return Release.Family;
			}
		}
		return 0;
	}

	/** A decimal number of 1 to 9 digits, nothing else. */
	bool ParseNumber(const FString& Text, int32& OutValue)
	{
		if (Text.IsEmpty() || Text.Len() > 9)
		{
			return false;
		}
		int32 Value = 0;
		for (const TCHAR Char : Text)
		{
			if (Char < TEXT('0') || Char > TEXT('9'))
			{
				return false;
			}
			Value = Value * 10 + (Char - TEXT('0'));
		}
		OutValue = Value;
		return true;
	}
}

FString MantleEngineTag::Current()
{
	const FEngineVersion& Version = FEngineVersion::Current();
	return FString::Printf(TEXT("%u.%u.%u"), Version.GetMajor(), Version.GetMinor(), Version.GetPatch());
}

bool MantleEngineTag::Parse(const FString& Tag, int32& OutMajor, int32& OutMinor, int32& OutPatch)
{
	using namespace MantleEngineTagPrivate;

	FString Release = Tag;
	int32 Dash = INDEX_NONE;
	if (Tag.FindChar(TEXT('-'), Dash))
	{
		int32 Changelist = 0;
		if (!ParseNumber(Tag.Mid(Dash + 1), Changelist))
		{
			return false;
		}
		Release = Tag.Left(Dash);
	}
	TArray<FString> Parts;
	Release.ParseIntoArray(Parts, TEXT("."), /*bCullEmpty*/ false);
	if (Parts.Num() != 3)
	{
		return false;
	}
	int32 Major = 0;
	int32 Minor = 0;
	int32 Patch = 0;
	if (!ParseNumber(Parts[0], Major) || !ParseNumber(Parts[1], Minor) || !ParseNumber(Parts[2], Patch))
	{
		return false;
	}
	OutMajor = Major;
	OutMinor = Minor;
	OutPatch = Patch;
	return true;
}

bool MantleEngineTag::Matches(const FString& FileTag, const FString& ThisTag)
{
	using namespace MantleEngineTagPrivate;

	int32 FileMajor = 0;
	int32 FileMinor = 0;
	int32 FilePatch = 0;
	int32 ThisMajor = 0;
	int32 ThisMinor = 0;
	int32 ThisPatch = 0;
	if (!Parse(FileTag, FileMajor, FileMinor, FilePatch) || !Parse(ThisTag, ThisMajor, ThisMinor, ThisPatch))
	{
		return false;
	}
	if (FileMajor == ThisMajor && FileMinor == ThisMinor && FilePatch == ThisPatch)
	{
		return true;
	}
	const int32 Family = FamilyOf(FileMajor, FileMinor, FilePatch);
	return Family != 0 && Family == FamilyOf(ThisMajor, ThisMinor, ThisPatch);
}
