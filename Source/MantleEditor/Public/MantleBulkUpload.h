// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleCosmeticPackage.h"

/**
 * The resumable bulk upload (mantle#296, #143 section 6): a creator may hold 1,000 or more avatar items. The job list is
 * saved to disk after every change, so an editor restart or a crash picks up where it stopped without redoing a finished
 * item. One job is one item: the source asset, what kind of item it is, its slot, name, offers and tags.
 */
enum class EMantleBulkJobState : uint8
{
	/** Not started, or interrupted (a restart turns Running back into this). */
	Waiting,
	/** Being uploaded now. */
	Running,
	/** The item is on Mantle. */
	Done,
	/** Mantle or the plugin refused it; Message says why. Retry puts it back to Waiting. */
	Failed,
};

/** One item of the list. */
struct MANTLEEDITOR_API FMantleBulkJob
{
	/** A name unique in the list (a GUID), used by the status rows and as the resume key. */
	FString Id;
	/** The Unreal asset path of the source (a skeletal mesh, groom, animation sequence or texture). */
	FString AssetPath;
	/** LexToString(EMantleCosmeticClass): "Clothing", "Hair", "Accessory", "Avatar", "Emote", "Overlay" (any case; "garment" also means Clothing). */
	FString ClassName;
	FString Slot;
	FString Name;
	FString WearOffer;
	FString PlaceOffer;
	/** The tags as typed, comma separated. */
	FString TagsText;
	bool bRightsDeclared = false;
	/** The panel's "Authored on" body (a skeletal mesh asset path) for clothing and hair; empty lets the upload find it, as the panel does. */
	FString AuthoredOn;

	EMantleBulkJobState State = EMantleBulkJobState::Waiting;
	/** The item's id once it is created. */
	FString ItemId;
	/** What happened, in plain words: why it failed, or what it is waiting for. */
	FString Message;
	/** Whole-job attempts so far (a Retry or an automatic wait after a rate limit adds one). */
	int32 Attempts = 0;
};

/** The saved job list, apart from Slate and the network so it is tested headless. */
struct MANTLEEDITOR_API FMantleBulkJobList
{
	TArray<FMantleBulkJob> Jobs;

	/** Where the list is kept: Saved/Mantle/BulkUploads/Jobs.json. */
	static FString DefaultFile();

	/** The list as JSON, and back. A job that was Running comes back Waiting: it was interrupted. */
	FString ToJson() const;
	static bool FromJson(const FString& Json, FMantleBulkJobList& OutList, FString& OutError);

	bool Save(const FString& File) const;
	static bool Load(const FString& File, FMantleBulkJobList& OutList, FString& OutError);

	/** Adds a job (a new Id is made); false with the reason when it is not a complete job. */
	bool Add(FMantleBulkJob Job, FString& OutError);

	/** The first Waiting job, or INDEX_NONE. */
	int32 NextWaiting() const;

	/** How many jobs are in State. */
	int32 Count(EMantleBulkJobState State) const;

	/** Failed jobs go back to Waiting; returns how many. */
	int32 RetryFailed();

	/** Removes Done jobs; returns how many. */
	int32 ClearDone();

	/** The sentence a status line shows: "12 of 40 done, 1 failed, 27 waiting". */
	FString Summary() const;
};

/** What one job's work is doing, as the runner reads it. */
struct FMantleBulkWorkStatus
{
	bool bFinished = false;
	bool bSucceeded = false;
	FString ItemId;
	/** Plain words: progress, or why it failed. */
	FString Message;
	/** The failure was Mantle's hourly upload limit: the runner waits and tries again instead of failing the job. */
	bool bRateLimited = false;
};

/** Does one job's upload. The real one wraps FMantleCosmeticUploadSession; tests give a fake. */
class MANTLEEDITOR_API IMantleBulkWork
{
public:
	virtual ~IMantleBulkWork() = default;
	/** Begins the job. False with a plain sentence when it cannot start (the asset is gone, a check failed). */
	virtual bool Start(const FMantleBulkJob& Job, FString& OutError) = 0;
	/** Called every tick while the job runs. */
	virtual void Tick() = 0;
	virtual FMantleBulkWorkStatus GetStatus() const = 0;
	/** Stops sending; what was uploaded stays on Mantle. */
	virtual void Cancel() = 0;
};

/**
 * Runs the list one job at a time and saves it after every change. A job that fails because of Mantle's hourly
 * limit is not failed: it waits RateLimitWait seconds (shown in its Message) and goes again, as long as the runner runs.
 */
class MANTLEEDITOR_API FMantleBulkRunner
{
public:
	FMantleBulkRunner(FString InFile, TFunction<TSharedRef<IMantleBulkWork>()> InMakeWork, TFunction<double()> InClock = nullptr);

	/** Loads the saved list. False with the reason when the file is unreadable; a missing file is an empty list. */
	bool LoadSaved(FString& OutError);

	/** Adds jobs and saves. */
	bool Add(FMantleBulkJob Job, FString& OutError);

	/** Starts or continues the run. */
	void Start();
	/** Stops after the current send; the list stays saved. */
	void Stop();
	/** Failed jobs go back to Waiting (and the run continues if it was started). */
	void RetryFailed();
	/** One failed job goes back to Waiting. */
	void RetryOne(int32 Index);
	/** Changes the body a Failed or Waiting job was authored on (saved with the list); false for a job that is running or done. */
	bool SetAuthoredOn(int32 Index, const FString& AssetPath);
	void ClearDone();

	/** Drives the run; the panel calls it on a timer, tests with a fake clock. */
	void Tick();

	bool IsRunning() const { return bRunning; }
	const FMantleBulkJobList& GetList() const { return List; }

	/** Seconds a rate-limited job waits before it goes again. */
	float RateLimitWait = 120.0f;

private:
	void Persist();
	void StartNext();

	FString File;
	TFunction<TSharedRef<IMantleBulkWork>()> MakeWork;
	TFunction<double()> Clock;
	FMantleBulkJobList List;
	TSharedPtr<IMantleBulkWork> Work;
	int32 CurrentIndex = INDEX_NONE;
	bool bRunning = false;
	/** No job starts before this time (a rate-limit wait). */
	double NotBefore = 0.0;
};
