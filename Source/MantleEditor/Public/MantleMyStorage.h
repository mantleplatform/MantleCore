// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Misc/DateTime.h"

struct FMantleApiResult;

/** Something that uses one of the creator's uploads (GET /assets/storage, usedBy). */
struct FMantleStoredFileUse
{
	/** place, library_item, avatar_item, profile or upload. */
	FString Type;
	FString Id;
	FString Name;
	/** Places only: live, staged, draft, preview or old. */
	FString Version;
	/** script, picture, or empty. */
	FString Via;
};

/** One upload in the creator's storage. */
struct FMantleStoredFile
{
	FString Id;
	/** Empty for an upload Mantle was never told the name of. */
	FString Name;
	FString Kind;
	int64 Bytes = 0;
	/** Zero ticks when Mantle's date could not be read. */
	FDateTime UploadedAt = FDateTime(0);
	bool bInUse = false;
	bool bCanFree = false;
	/** Why it cannot be removed: in_use, recent or in_review. */
	FString Reason;
	TArray<FMantleStoredFileUse> UsedBy;
	int32 UsedByCount = 0;
	/** Files made from this one that go with it. */
	int32 AlsoFrees = 0;
	int64 AlsoFreesBytes = 0;
};

/** One page of GET /assets/storage. */
struct FMantleStoragePage
{
	int64 UsedBytes = 0;
	/** 0: Mantle named no limit. */
	int64 LimitBytes = 0;
	int32 TotalCount = 0;
	int64 UnusedBytes = 0;
	int32 UnusedCount = 0;
	/** Mantle is still preparing uploads: nothing can be removed until it is done. */
	bool bProcessing = false;
	TArray<FMantleStoredFile> Files;
	/** Asks for the next page; empty on the last one. */
	FString Next;
};

/** What POST /assets/free did with one upload. */
struct FMantleStorageFreeResult
{
	FString Id;
	bool bFreed = false;
	FString Reason;
	TArray<FMantleStoredFileUse> UsedBy;
	int32 UsedByCount = 0;
};

/** POST /assets/free's answer. */
struct FMantleStorageFreeAnswer
{
	TArray<FMantleStorageFreeResult> Results;
	/** Files made from the removed ones are counted too. */
	int32 FreedCount = 0;
	int64 FreedBytes = 0;
};

/** The My storage window's calls and wording, apart from Slate and the network so they are tested headless. */
struct MANTLEEDITOR_API FMantleMyStorage
{
	/** The most ids one POST /assets/free takes. */
	static constexpr int32 MaxFreeIds = 1000;
	/** Files asked for at a time. */
	static constexpr int32 PageSize = 500;

	/** GET path of one page: the uploads nothing uses, or all of them. After is the page before's Next. */
	static FString MakeListPath(bool bUnusedOnly, const FString& After);
	static bool ParsePage(const FString& Body, FMantleStoragePage& Out);

	/** The bodies of POST /assets/free for Ids, MaxFreeIds at a time. */
	static TArray<FString> MakeFreeBodies(const TArray<FString>& Ids);
	static bool ParseFreeAnswer(const FString& Body, FMantleStorageFreeAnswer& Out);

	/** "50.0 GB", "1.2 MB", "4 KB". */
	static FString SizeText(int64 Bytes);
	/** "1 file", "12 files". */
	static FString FilesText(int32 Count);
	/** "texture", "skeletal mesh": the API's kind in plain words, with a capital. */
	static FString KindText(const FString& Kind);
	/** The file's name, or its kind and upload date when Mantle was never told one. */
	static FString NameText(const FMantleStoredFile& File);
	static FString DateText(const FDateTime& Date);
	/** "Garage (old version)", "Garage (old version) and 2 more"; empty when nothing uses it. */
	static FString UsedByText(const TArray<FMantleStoredFileUse>& UsedBy, int32 UsedByCount);
	/** "Kept: used by Garage (old version)." and the like. */
	static FString KeptText(const FString& Reason, const TArray<FMantleStoredFileUse>& UsedBy, int32 UsedByCount);
	/** "Also removes 2 files made from it (4 KB)", or empty. */
	static FString AlsoFreesText(const FMantleStoredFile& File);
	/** "50.0 GB of 100.0 GB used". */
	static FString UsedText(const FMantleStoragePage& Page);
	/** "412 files (7.0 GB) can be removed.", or "There is nothing to remove." */
	static FString CanRemoveText(const FMantleStoragePage& Page);
	/** "Remove 12 files (1.2 GB)?" */
	static FString ConfirmTitle(int32 Count, int64 Bytes);
	static FString ConfirmBody(bool bAlsoFrees);
	/** "Removed 12 files. Freed 1.2 GB." and, when any were kept, how many and why. Names gives the kept files their names. */
	static FString DoneText(const FMantleStorageFreeAnswer& Answer, const TMap<FString, FString>& Names);
};
