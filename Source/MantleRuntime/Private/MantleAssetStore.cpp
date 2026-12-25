// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAssetStore.h"

#include "MantlePreviewLaunch.h"
#include "MantleRuntime.h"

#include "Async/Async.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/Archive.h"

// Helpers carry a MantleAssetStore prefix: Unity builds put this file and its test in one
// translation unit, where two anonymous namespaces defining the same name collide.
namespace
{
	const TCHAR* const MantleAssetStoreHashPrefix = TEXT("blake3:");

	int32 MantleAssetStoreNibble(TCHAR Character)
	{
		if (Character >= TEXT('0') && Character <= TEXT('9'))
		{
			return Character - TEXT('0');
		}
		if (Character >= TEXT('a') && Character <= TEXT('f'))
		{
			return 10 + (Character - TEXT('a'));
		}
		return -1;
	}

	IPlatformFile& MantleAssetStoreFiles()
	{
		return FPlatformFileManager::Get().GetPlatformFile();
	}

	/**
	 * Hashes a file, optionally keeping its bytes. False when it cannot be opened or read, or is
	 * larger than MaxBytes. Reads in chunks when the bytes are not wanted, so verifying a 60 MB
	 * mesh for a path-only caller never holds it all in memory.
	 */
	bool MantleAssetStoreHashFile(const FString& Path, int64 MaxBytes, FBlake3Hash& OutHash, int64& OutSize,
		TArray<uint8>* OutBytes)
	{
		TUniquePtr<IFileHandle> Handle(MantleAssetStoreFiles().OpenRead(*Path));
		if (!Handle)
		{
			return false;
		}

		const int64 Size = Handle->Size();
		if (Size < 0 || Size > MaxBytes)
		{
			return false;
		}

		FBlake3 Hasher;
		if (OutBytes)
		{
			OutBytes->SetNumUninitialized(static_cast<int32>(Size));
			if (Size > 0 && !Handle->Read(OutBytes->GetData(), Size))
			{
				OutBytes->Reset();
				return false;
			}
			Hasher.Update(OutBytes->GetData(), static_cast<uint64>(Size));
		}
		else
		{
			TArray<uint8> Chunk;
			Chunk.SetNumUninitialized(static_cast<int32>(FMath::Min<int64>(FMath::Max<int64>(Size, 1), 1024 * 1024)));
			int64 Remaining = Size;
			while (Remaining > 0)
			{
				const int64 Step = FMath::Min<int64>(Remaining, Chunk.Num());
				if (!Handle->Read(Chunk.GetData(), Step))
				{
					return false;
				}
				Hasher.Update(Chunk.GetData(), static_cast<uint64>(Step));
				Remaining -= Step;
			}
		}

		OutHash = Hasher.Finalize();
		OutSize = Size;
		return true;
	}

	FMantleAssetStoreSettings MantleAssetStoreNormalize(FMantleAssetStoreSettings Settings)
	{
		if (Settings.RootDir.IsEmpty())
		{
			Settings.RootDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mantle"), TEXT("Assets"));
		}
		Settings.RootDir = FPaths::ConvertRelativePathToFull(Settings.RootDir);
		FPaths::NormalizeDirectoryName(Settings.RootDir);

		Settings.DiskBudgetBytes = FMath::Max<int64>(Settings.DiskBudgetBytes, 0);
		Settings.DiskBudgetShare = FMath::Clamp(Settings.DiskBudgetShare, 0.0, 1.0);
		Settings.DiskBudgetMinBytes = FMath::Max<int64>(Settings.DiskBudgetMinBytes, 0);
		Settings.DiskBudgetMaxBytes = FMath::Max<int64>(Settings.DiskBudgetMaxBytes, Settings.DiskBudgetMinBytes);
		Settings.MinFreeDiskBytes = FMath::Max<int64>(Settings.MinFreeDiskBytes, 0);
		Settings.EvictionLowWater = FMath::Clamp(Settings.EvictionLowWater, 0.0, 1.0);
		Settings.MaxConcurrentDownloads = FMath::Max(Settings.MaxConcurrentDownloads, 1);
		Settings.MaxAttempts = FMath::Max(Settings.MaxAttempts, 1);
		// TArray<uint8> indexes with int32; a larger asset could not be handed to anyone anyway.
		Settings.MaxAssetBytes = FMath::Clamp<int64>(Settings.MaxAssetBytes, 1, MAX_int32);
		return Settings;
	}

	bool MantleAssetStoreIsRetryable(const FMantleAssetFetchResult& Result)
	{
		if (!Result.bConnected)
		{
			return true;
		}
		const int32 Status = Result.StatusCode;
		return Status >= 500 || Status == 408 || Status == 429;
	}
}

// ---------------------------------------------------------------------------------------------
// FMantleContentHash

bool FMantleContentHash::Parse(const FString& Text, FMantleContentHash& OutHash, FString* OutError)
{
	OutHash = FMantleContentHash();

	auto Refuse = [OutError](const FString& Why)
	{
		if (OutError)
		{
			*OutError = Why;
		}
		return false;
	};

	if (!Text.StartsWith(MantleAssetStoreHashPrefix, ESearchCase::CaseSensitive))
	{
		int32 Colon = INDEX_NONE;
		if (Text.FindChar(TEXT(':'), Colon))
		{
			return Refuse(FString::Printf(
				TEXT("'%s' uses %s; the asset store verifies blake3 only."), *Text, *Text.Left(Colon)));
		}
		return Refuse(FString::Printf(TEXT("'%s' is not a content hash (blake3:<64 hex digits>)."), *Text));
	}

	const FString Hex = Text.Mid(FCString::Strlen(MantleAssetStoreHashPrefix));
	if (Hex.Len() != 64)
	{
		return Refuse(FString::Printf(TEXT("'%s' has %d hex digits; blake3 has 64."), *Text, Hex.Len()));
	}

	FBlake3Hash::ByteArray Bytes;
	for (int32 Index = 0; Index < 32; ++Index)
	{
		const int32 High = MantleAssetStoreNibble(Hex[Index * 2]);
		const int32 Low = MantleAssetStoreNibble(Hex[Index * 2 + 1]);
		if (High < 0 || Low < 0)
		{
			// Lowercase only, as the schema says: the digits become a file name, and a
			// case-insensitive file system would otherwise hold two spellings of one hash.
			return Refuse(FString::Printf(TEXT("'%s' is not lowercase hex."), *Text));
		}
		Bytes[Index] = static_cast<uint8>((High << 4) | Low);
	}

	OutHash.Digest = FBlake3Hash(Bytes);
	if (!OutHash.IsValid())
	{
		return Refuse(TEXT("The all-zero hash is not a content address."));
	}
	return true;
}

FMantleContentHash FMantleContentHash::OfBytes(const void* Data, uint64 Size)
{
	FMantleContentHash Hash;
	Hash.Digest = FBlake3::HashBuffer(Data, Size);
	return Hash;
}

FString FMantleContentHash::ToHex() const
{
	static const TCHAR* const Digits = TEXT("0123456789abcdef");
	FString Hex;
	Hex.Reserve(64);
	for (const uint8 Byte : Digest.GetBytes())
	{
		Hex.AppendChar(Digits[Byte >> 4]);
		Hex.AppendChar(Digits[Byte & 0x0F]);
	}
	return Hex;
}

FString FMantleContentHash::ToString() const
{
	return MantleAssetStoreHashPrefix + ToHex();
}

// ---------------------------------------------------------------------------------------------
// FMantleAssetSink: the partial file a download streams into, hashed as it goes.

class FMantleAssetSink final : public FArchive
{
public:
	FMantleAssetSink(const FString& InPath, int64 InMaxBytes)
		: Path(InPath)
		, MaxBytes(InMaxBytes)
	{
		SetIsSaving(true);
		SetIsPersistent(false);
	}

	virtual void Serialize(void* Data, int64 Num) override
	{
		if (Num <= 0)
		{
			return;
		}

		FScopeLock Guard(&Mutex);
		if (IsError())
		{
			return;
		}
		if (bClosed)
		{
			SetError();
			return;
		}
		if (Written + Num > MaxBytes)
		{
			// Stops the engine's HTTP layer too: it checks GetError() after every write.
			bTooLarge = true;
			SetError();
			return;
		}
		if (!EnsureOpenLocked() || !Handle->Write(static_cast<const uint8*>(Data), Num))
		{
			bWriteFailed = true;
			SetError();
			return;
		}

		Hasher.Update(Data, static_cast<uint64>(Num));
		Written += Num;
		BytesWritten.store(Written, std::memory_order_relaxed);
	}

	virtual FString GetArchiveName() const override
	{
		return TEXT("FMantleAssetSink");
	}

	/** Closes the file. False when anything could not be written. An empty body still leaves
	    an (empty) file, because an empty asset is a legitimate content address. */
	bool Finish(FBlake3Hash& OutHash, int64& OutSize)
	{
		FScopeLock Guard(&Mutex);
		if (!bClosed)
		{
			bClosed = true;
			if (!bTooLarge && !bWriteFailed && !EnsureOpenLocked())
			{
				bWriteFailed = true;
			}
			if (Handle && !Handle->Flush())
			{
				bWriteFailed = true;
			}
			Handle.Reset();
		}
		OutHash = Hasher.Finalize();
		OutSize = Written;
		return !bWriteFailed && !bTooLarge;
	}

	bool WasTooLarge() const
	{
		FScopeLock Guard(&Mutex);
		return bTooLarge;
	}

	int64 GetBytesWritten() const
	{
		return BytesWritten.load(std::memory_order_relaxed);
	}

	const FString& GetPath() const
	{
		return Path;
	}

	int64 GetMaxBytes() const
	{
		return MaxBytes;
	}

private:
	/** Opened on the first write, which is on the fetcher's thread, so the game thread that
	    starts a download never touches the disk. */
	bool EnsureOpenLocked()
	{
		if (Handle)
		{
			return true;
		}
		IPlatformFile& Files = MantleAssetStoreFiles();
		Handle.Reset(Files.OpenWrite(*Path));
		if (!Handle)
		{
			// Saved/ can be removed under a running process; make the folder once and retry.
			Files.CreateDirectoryTree(*FPaths::GetPath(Path));
			Handle.Reset(Files.OpenWrite(*Path));
		}
		return Handle.IsValid();
	}

	const FString Path;
	const int64 MaxBytes;

	mutable FCriticalSection Mutex;
	TUniquePtr<IFileHandle> Handle;
	FBlake3 Hasher;
	int64 Written = 0;
	std::atomic<int64> BytesWritten{0};
	bool bClosed = false;
	bool bTooLarge = false;
	bool bWriteFailed = false;
};

// ---------------------------------------------------------------------------------------------
// The HTTP fetcher

namespace
{
	class FMantleHttpAssetFetcher final : public IMantleAssetFetcher
	{
	public:
		/** A file under this many bytes gets the short timeouts (see FetchSized). */
		static constexpr int64 SmallFileBytes = 1024 * 1024;

		virtual void Fetch(const FString& Url, const TSharedRef<FArchive>& Sink,
			TFunction<void(const FMantleAssetFetchResult&)> OnDone) override
		{
			FetchSized(Url, Sink, 0, MoveTemp(OnDone));
		}

		virtual void FetchSized(const FString& Url, const TSharedRef<FArchive>& Sink, const int64 ExpectedBytes,
			TFunction<void(const FMantleAssetFetchResult&)> OnDone) override
		{
			if (MantlePreviewLaunch::IsRequested())
			{
				// Offline preview: no production requests. Counted, and answered off the caller's stack, as a failed download is.
				FMantlePreviewStatus::Get().NoteBlockedRequest(TEXT("asset download"));
				AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [OnDone]()
				{
					// A refusal the store reads as final: a "connected" 403, since a failed connection is retried.
					FMantleAssetFetchResult Result;
					Result.bConnected = true;
					Result.StatusCode = 403;
					Result.Error = TEXT("preview_offline");
					OnDone(Result);
				});
				return;
			}
			const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(Url);
			Request->SetVerb(TEXT("GET"));
			// No Authorization header on purpose: these are CDN URLs, often on another host, and
			// the player's Mantle token must never travel to one.
			Request->SetHeader(TEXT("Accept"), TEXT("application/octet-stream"));
			// Large meshes on slow connections take a while; a stalled one is caught by the
			// activity timeout long before the overall one.
			if (ExpectedBytes > 0 && ExpectedBytes < SmallFileBytes)
			{
				// A small file (most of a place's files are a few KB): a connection that has said nothing for 8 s is given up and tried again (a fresh connection is quick; the join log's two failures
				// waited 4 s and 22 s). The activity timeout catches a stall, so the total only has to be generous: 30 s plus the bytes at 20 KB/s, for a slow line sharing many downloads.
				Request->SetTimeout(30.0f + static_cast<float>(ExpectedBytes) / (20.0f * 1024.0f));
				Request->SetActivityTimeout(8.0f);
			}
			else
			{
				Request->SetTimeout(600.0f);
				Request->SetActivityTimeout(30.0f);
			}

			// Stream to disk, so N concurrent downloads never hold N assets in memory. An HTTP
			// implementation without streaming falls back to copying the body once at the end.
			const bool bStreams = Request->SetResponseBodyReceiveStream(Sink);

			// Completion work (hashing, renaming) goes to a background task anyway; there is no
			// reason to wait for the game thread's HTTP tick to hand it over.
			Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);

			// The store counts on exactly one OnDone. Some HTTP implementations also fire the
			// completion delegate when ProcessRequest itself fails, so both paths go through this.
			const TSharedRef<std::atomic<bool>> bAnswered = MakeShared<std::atomic<bool>>(false);

			Request->OnProcessRequestComplete().BindLambda(
				[Sink, bStreams, OnDone, bAnswered](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
				{
					if (bAnswered->exchange(true))
					{
						return;
					}
					FMantleAssetFetchResult Result;
					Result.bConnected = bConnected && Response.IsValid();
					Result.StatusCode = Response.IsValid() ? Response->GetResponseCode() : 0;
					if (Result.bConnected)
					{
						// Logged beside the decoded size: libcurl decodes a gzip body before the store sees it, and the engine's own
						// content length is the decoded count (CurlHttp.cpp sets it from the bytes read), so only the header has the wire size.
						Result.ContentEncoding = Response->GetHeader(TEXT("Content-Encoding"));
						const FString Length = Response->GetHeader(TEXT("Content-Length"));
						if (!Length.IsEmpty())
						{
							LexFromString(Result.WireBytes, *Length);
						}
						// Seconds, or an HTTP date.
						const FString RetryAfter = Response->GetHeader(TEXT("Retry-After")).TrimStartAndEnd();
						FDateTime RetryAt;
						if (RetryAfter.IsNumeric())
						{
							Result.RetryAfterSeconds = FMath::Max(FCString::Atod(*RetryAfter), 0.0);
						}
						else if (!RetryAfter.IsEmpty() && FDateTime::ParseHttpDate(RetryAfter, RetryAt))
						{
							Result.RetryAfterSeconds = FMath::Max((RetryAt - FDateTime::UtcNow()).GetTotalSeconds(), 0.0);
						}
					}
					if (!Result.bConnected)
					{
						Result.Error = TEXT("no response");
					}
					else if (!bStreams)
					{
						TArray<uint8> Content = Response->GetContent();
						if (Content.Num() > 0)
						{
							Sink->Serialize(Content.GetData(), Content.Num());
						}
					}
					OnDone(Result);
				});

			if (!Request->ProcessRequest() && !bAnswered->exchange(true))
			{
				FMantleAssetFetchResult Result;
				Result.Error = TEXT("the request could not be started");
				OnDone(Result);
			}
		}
	};

	TSharedPtr<FMantleAssetStore> GMantleDefaultAssetStore;
}

// ---------------------------------------------------------------------------------------------
// Settings

double FMantleAssetStoreSettings::RetryDelay(const int32 Failures, const double BaseSeconds, const double MaxSeconds, const double RetryAfterSeconds)
{
	const double Growing = BaseSeconds * FMath::Pow(2.0, static_cast<double>(FMath::Clamp(Failures - 1, 0, 10)));
	return FMath::Clamp(FMath::Max(Growing, RetryAfterSeconds), 0.0, FMath::Max(MaxSeconds, 0.0));
}

FMantleAssetStoreSettings FMantleAssetStoreSettings::FromConfig()
{
	FMantleAssetStoreSettings Settings;
	if (GConfig)
	{
		const TCHAR* const Section = TEXT("Mantle.AssetStore");
		int32 BudgetMB = 0;
		if (GConfig->GetInt(Section, TEXT("DiskBudgetMB"), BudgetMB, GGameIni) && BudgetMB > 0)
		{
			Settings.DiskBudgetBytes = static_cast<int64>(BudgetMB) * 1024 * 1024;
		}
		int32 Concurrent = 0;
		if (GConfig->GetInt(Section, TEXT("MaxConcurrentDownloads"), Concurrent, GGameIni) && Concurrent > 0)
		{
			Settings.MaxConcurrentDownloads = Concurrent;
		}
	}
	return Settings;
}

// ---------------------------------------------------------------------------------------------
// FMantleAssetStore: lifetime

FMantleAssetStore& FMantleAssetStore::Get()
{
	if (!GMantleDefaultAssetStore.IsValid())
	{
		GMantleDefaultAssetStore = Create(FMantleAssetStoreSettings::FromConfig(), CreateHttpFetcher());
	}
	return *GMantleDefaultAssetStore;
}

void FMantleAssetStore::ShutdownDefault()
{
	if (GMantleDefaultAssetStore.IsValid())
	{
		if (GMantleDefaultAssetStore->TickerHandle.IsValid())
		{
			FTSTicker::RemoveTicker(GMantleDefaultAssetStore->TickerHandle);
			GMantleDefaultAssetStore->TickerHandle.Reset();
		}
		GMantleDefaultAssetStore.Reset();
	}
}

TSharedRef<IMantleAssetFetcher> FMantleAssetStore::CreateHttpFetcher()
{
	return MakeShared<FMantleHttpAssetFetcher>();
}

TSharedRef<FMantleAssetStore> FMantleAssetStore::Create(
	const FMantleAssetStoreSettings& InSettings, TSharedRef<IMantleAssetFetcher> InFetcher)
{
	TSharedRef<FMantleAssetStore> Store = MakeShareable(new FMantleAssetStore(InSettings, InFetcher));
	Store->StartScan();

	if (Store->Settings.bAutoPump)
	{
		const TWeakPtr<FMantleAssetStore> Weak = Store;
		Store->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Weak](float)
			{
				if (const TSharedPtr<FMantleAssetStore> Pinned = Weak.Pin())
				{
					Pinned->Pump();
					return true;
				}
				return false;
			}));
	}
	return Store;
}

FMantleAssetStore::FMantleAssetStore(
	const FMantleAssetStoreSettings& InSettings, TSharedRef<IMantleAssetFetcher> InFetcher)
	: Settings(MantleAssetStoreNormalize(InSettings))
	, Fetcher(InFetcher)
{
	// Until the startup scan reads the drive: the fixed budget, or the smallest one sized from the drive.
	BudgetBytes = ComputeBudgetLocked(-1);
}

FMantleAssetStore::~FMantleAssetStore()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
	}
}

FString FMantleAssetStore::PathFor(const FMantleContentHash& Hash) const
{
	return FPaths::Combine(Settings.RootDir, Hash.ToHex());
}

FString FMantleAssetStore::PartialDir() const
{
	return FPaths::Combine(Settings.RootDir, TEXT(".partial"));
}

void FMantleAssetStore::LaunchTask(const TCHAR* DebugName, TUniqueFunction<void()> Body, bool bAfterScan)
{
	{
		FScopeLock Guard(&Lock);
		++PendingTasks;
	}

	TSharedRef<FMantleAssetStore> Self = AsShared();
	auto Run = [Self, Work = MoveTemp(Body)]() mutable
	{
		Work();
		FScopeLock Guard(&Self->Lock);
		--Self->PendingTasks;
	};

	if (bAfterScan)
	{
		UE::Tasks::Launch(DebugName, MoveTemp(Run), UE::Tasks::Prerequisites(ScanTask),
			UE::Tasks::ETaskPriority::BackgroundNormal);
	}
	else
	{
		UE::Tasks::Launch(DebugName, MoveTemp(Run), UE::Tasks::ETaskPriority::BackgroundNormal);
	}
}

void FMantleAssetStore::Post(TFunction<void()>&& Completion)
{
	FScopeLock Guard(&CompletionLock);
	Completions.Add(MoveTemp(Completion));
}

// ---------------------------------------------------------------------------------------------
// Startup scan

void FMantleAssetStore::StartScan()
{
	TSharedRef<FMantleAssetStore> Self = AsShared();
	ScanTask = UE::Tasks::Launch(TEXT("MantleAssetStoreScan"),
		[Self]() { Self->Scan(); },
		UE::Tasks::ETaskPriority::BackgroundNormal);
}

void FMantleAssetStore::Scan()
{
	IPlatformFile& Files = MantleAssetStoreFiles();
	Files.CreateDirectoryTree(*Settings.RootDir);
	Files.CreateDirectoryTree(*PartialDir());

	struct FFound
	{
		FMantleContentHash Hash;
		int64 Size = 0;
		FDateTime Modified;
	};
	TArray<FFound> Found;

	// Only 64-hex names are the store's; anything else in the folder is left alone.
	Files.IterateDirectoryStat(*Settings.RootDir,
		[&Found](const TCHAR* Name, const FFileStatData& Stat)
		{
			if (Stat.bIsDirectory)
			{
				return true;
			}
			FMantleContentHash Hash;
			if (FMantleContentHash::Parse(MantleAssetStoreHashPrefix + FPaths::GetCleanFilename(Name), Hash))
			{
				Found.Add({Hash, Stat.FileSize, Stat.ModificationTime});
			}
			return true;
		});

	// Partial files from a crash. Only old ones: a young one may be another process's download
	// in progress, since a local -server and -game share Saved/.
	const FDateTime Cutoff = FDateTime::UtcNow() - Settings.StalePartialAge;
	TArray<FString> Stale;
	Files.IterateDirectoryStat(*PartialDir(),
		[&Stale, Cutoff](const TCHAR* Name, const FFileStatData& Stat)
		{
			if (!Stat.bIsDirectory && Stat.ModificationTime < Cutoff)
			{
				Stale.Add(Name);
			}
			return true;
		});
	for (const FString& Path : Stale)
	{
		Files.DeleteFile(*Path);
	}

	// A file's timestamp is its last use (hits touch it), so recency survives a restart.
	Found.Sort([](const FFound& A, const FFound& B) { return A.Modified < B.Modified; });

	int32 Count = 0;
	int64 Bytes = 0;
	{
		FScopeLock Guard(&Lock);
		for (const FFound& File : Found)
		{
			if (Index.Contains(File.Hash))
			{
				continue;
			}
			FEntry& Entry = Index.Add(File.Hash);
			Entry.Size = File.Size;
			Entry.UseSerial = NextUseSerial++;
			StoredBytes += File.Size;
		}
		Count = Index.Num();
		Bytes = StoredBytes;
	}

	UE_LOG(LogMantle, Log, TEXT("Asset store at %s: %d assets, %lld bytes%s"),
		*Settings.RootDir, Count, Bytes,
		Stale.Num() > 0 ? *FString::Printf(TEXT(", removed %d stale partial downloads"), Stale.Num()) : TEXT(""));

	// The budget from the drive as it is now (it logs it); a smaller one than last run takes effect before anything is requested.
	UpdateBudget(/*bReadDisk*/ true);
	EvictToBudget();
	bScanComplete.store(true);
}

// ---------------------------------------------------------------------------------------------
// Requests

uint64 FMantleAssetStore::Request(const FMantleStoredAssetRef& Ref, EMantleAssetLoad Load, FMantleAssetDone OnDone)
{
	const bool bWantsBytes = Load == EMantleAssetLoad::Bytes;

	uint64 RequestId = 0;
	TSharedPtr<FJob> NewJob;
	FString Refusal;
	{
		FScopeLock Guard(&Lock);
		RequestId = NextRequestId++;
		RequestHashes.Add(RequestId, Ref.Hash);

		if (!Ref.Hash.IsValid())
		{
			Refusal = TEXT("The asset has no valid content hash.");
		}
		else if (Ref.Bytes > Settings.MaxAssetBytes)
		{
			Refusal = FString::Printf(TEXT("The asset is %lld bytes; the store accepts at most %lld."),
				Ref.Bytes, Settings.MaxAssetBytes);
		}
		else if (TSharedRef<FJob>* Existing = Jobs.Find(Ref.Hash))
		{
			// Coalesced: one resolve and one download per hash, however many callers ask.
			FJob& Job = Existing->Get();
			Job.Waiters.Add({RequestId, bWantsBytes, OnDone});
			if (!Ref.Url.IsEmpty())
			{
				Job.Urls.AddUnique(Ref.Url);
			}
			if (Job.ExpectedBytes <= 0 && Ref.Bytes > 0)
			{
				Job.ExpectedBytes = Ref.Bytes;
			}
			return RequestId;
		}
		else
		{
			NewJob = MakeShared<FJob>();
			NewJob->Hash = Ref.Hash;
			if (!Ref.Url.IsEmpty())
			{
				NewJob->Urls.Add(Ref.Url);
			}
			NewJob->ExpectedBytes = Ref.Bytes;
			NewJob->Waiters.Add({RequestId, bWantsBytes, OnDone});
			Jobs.Add(Ref.Hash, NewJob.ToSharedRef());
		}
	}

	if (!Refusal.IsEmpty())
	{
		FMantleAssetResult Result;
		Result.Hash = Ref.Hash;
		Result.Error = Refusal;
		UE_LOG(LogMantle, Warning, TEXT("Asset store: refused %s: %s"), *Ref.Hash.ToString(), *Refusal);
		const TWeakPtr<FMantleAssetStore> Weak = AsShared();
		Post([Weak, RequestId, OnDone, Result]()
		{
			const TSharedPtr<FMantleAssetStore> Self = Weak.Pin();
			if (Self && Self->TakeRequest(RequestId))
			{
				OnDone.ExecuteIfBound(Result);
			}
		});
		return RequestId;
	}

	const TSharedRef<FJob> Job = NewJob.ToSharedRef();
	LaunchTask(TEXT("MantleAssetStoreResolve"), [this, Job]() { Resolve(Job); }, /*bAfterScan*/ true);
	return RequestId;
}

bool FMantleAssetStore::TakeRequest(uint64 RequestId)
{
	FScopeLock Guard(&Lock);
	return RequestHashes.Remove(RequestId) > 0;
}

void FMantleAssetStore::Cancel(uint64 RequestId)
{
	FScopeLock Guard(&Lock);
	FMantleContentHash Hash;
	if (!RequestHashes.RemoveAndCopyValue(RequestId, Hash))
	{
		return;
	}

	TSharedRef<FJob>* Found = Jobs.Find(Hash);
	if (!Found)
	{
		return;
	}
	FJob& Job = Found->Get();
	Job.Waiters.RemoveAll([RequestId](const FWaiter& Waiter) { return Waiter.RequestId == RequestId; });

	// A queued download nobody wants any more is dropped (its queue entry is skipped when it
	// comes up). One already resolving or downloading finishes: the bytes are likely wanted again.
	if (Job.Waiters.Num() == 0 && Job.State == EJobState::Queued)
	{
		Jobs.Remove(Hash);
	}
}

void FMantleAssetStore::Resolve(TSharedRef<FJob> Job)
{
	const FMantleContentHash Hash = Job->Hash;
	const FString Path = PathFor(Hash);

	bool bPresent = false;
	bool bVerified = false;
	bool bWantsBytes = false;
	{
		FScopeLock Guard(&Lock);
		if (FEntry* Entry = Index.Find(Hash))
		{
			bPresent = true;
			bVerified = Entry->bVerified;
			++Entry->Readers;
		}
		for (const FWaiter& Waiter : Job->Waiters)
		{
			bWantsBytes |= Waiter.bWantsBytes;
		}
	}

	if (bPresent)
	{
		// Bytes going into memory are always re-hashed (BLAKE3 outruns the disk); a path-only
		// hit is hashed once per process, the first time it is used.
		TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> Bytes;
		bool bRead = true;
		bool bMatches = true;
		int64 ReadSize = 0;
		if (bWantsBytes || !bVerified)
		{
			if (bWantsBytes)
			{
				Bytes = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
			}
			FBlake3Hash Actual;
			bRead = MantleAssetStoreHashFile(Path, Settings.MaxAssetBytes, Actual, ReadSize, Bytes.Get());
			bMatches = bRead && Actual == Hash.Digest;
		}

		if (bMatches)
		{
			int64 Size = ReadSize;
			{
				FScopeLock Guard(&Lock);
				// Our reader count keeps eviction away; only this job's hash could remove it.
				if (FEntry* Entry = Index.Find(Hash))
				{
					--Entry->Readers;
					Entry->bVerified = true;
					Entry->UseSerial = NextUseSerial++;
					if (ReadSize > 0 && ReadSize != Entry->Size)
					{
						StoredBytes += ReadSize - Entry->Size;
						Entry->Size = ReadSize;
					}
					Size = Entry->Size;
				}
			}
			// Recency for the next process's scan. Best effort: another process may hold the file.
			MantleAssetStoreFiles().SetTimeStamp(*Path, FDateTime::UtcNow());
			Deliver(Job, /*bFromCache*/ true, Size, Bytes);
			return;
		}

		// Corrupt or gone: forget it, delete it, and fetch it again.
		{
			FScopeLock FileGuard(&FileLock);
			{
				FScopeLock Guard(&Lock);
				if (const FEntry* Entry = Index.Find(Hash))
				{
					StoredBytes -= Entry->Size;
					Index.Remove(Hash);
				}
			}
			MantleAssetStoreFiles().DeleteFile(*Path);
		}
		if (bRead)
		{
			UE_LOG(LogMantle, Warning, TEXT("Asset store: %s on disk does not match its hash; deleted, fetching it again"),
				*Hash.ToString());
		}
		else
		{
			UE_LOG(LogMantle, Warning, TEXT("Asset store: %s could not be read from disk; fetching it again"),
				*Hash.ToString());
		}
	}

	bool bHasUrl = false;
	{
		FScopeLock Guard(&Lock);
		bHasUrl = Job->Urls.Num() > 0;
	}
	if (!bHasUrl)
	{
		Fail(Job, TEXT("The asset is not in the store and no URL was given to fetch it from."), 0);
		return;
	}
	EnqueueDownload(Job);
}

void FMantleAssetStore::EnqueueDownload(const TSharedRef<FJob>& Job)
{
	FScopeLock Guard(&Lock);
	Job->State = EJobState::Queued;
	Job->QueuedSeconds = FPlatformTime::Seconds();
	QueueLocked(Job);
}

void FMantleAssetStore::QueueLocked(const TSharedRef<FJob>& Job)
{
	int32 At = DownloadQueue.Num();
	if (Job->bFront)
	{
		At = 0;
		for (int32 Queued = DownloadQueue.Num() - 1; Queued >= 0; --Queued)
		{
			const TSharedRef<FJob>* Other = Jobs.Find(DownloadQueue[Queued]);
			if (Other && (*Other)->bFront)
			{
				At = Queued + 1;
				break;
			}
		}
	}
	DownloadQueue.Insert(Job->Hash, At);
}

void FMantleAssetStore::Raise(const FMantleContentHash& Hash)
{
	FScopeLock Guard(&Lock);
	const TSharedRef<FJob>* Found = Jobs.Find(Hash);
	if (!Found || (*Found)->bFront)
	{
		return;
	}
	const TSharedRef<FJob> Job = *Found;
	Job->bFront = true;
	// Still resolving: it joins the line in front when it gets there.
	if (Job->State == EJobState::Queued)
	{
		DownloadQueue.Remove(Hash);
		QueueLocked(Job);
	}
}

// ---------------------------------------------------------------------------------------------
// The game-thread pump

void FMantleAssetStore::Pump()
{
	struct FStart
	{
		TSharedRef<FJob> Job;
		TSharedRef<FMantleAssetSink> Sink;
		FString Url;
	};
	TArray<FStart> Starts;
	const double AskedSeconds = FPlatformTime::Seconds();
	double WaitedSeconds = 0.0;
	{
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MantleAssetStore_PumpLockWait);
			Lock.Lock();
		}
		ON_SCOPE_EXIT { Lock.Unlock(); };
		WaitedSeconds = FPlatformTime::Seconds() - AskedSeconds;
		const double Now = FPlatformTime::Seconds();
		// Waiting out a failed attempt: they keep their place and hold nobody else up.
		TArray<FMantleContentHash> NotYet;
		int32 Consumed = 0;
		while (ActiveDownloads < Settings.MaxConcurrentDownloads && Consumed < DownloadQueue.Num())
		{
			const FMantleContentHash Hash = DownloadQueue[Consumed++];
			TSharedRef<FJob>* Found = Jobs.Find(Hash);
			if (!Found || (*Found)->State != EJobState::Queued || (*Found)->Urls.Num() == 0)
			{
				continue; // canceled, or a duplicate entry for a job already started
			}
			if ((*Found)->NextAttemptAt > Now)
			{
				NotYet.Add(Hash);
				continue;
			}

			const TSharedRef<FJob> Job = *Found;
			Job->State = EJobState::Downloading;
			++ActiveDownloads;

			const FString PartialPath = FPaths::Combine(PartialDir(), FString::Printf(TEXT("%s.%s.part"),
				*Hash.ToHex(), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
			const int64 Limit = Job->ExpectedBytes > 0 ? Job->ExpectedBytes : Settings.MaxAssetBytes;
			const TSharedRef<FMantleAssetSink> Sink = MakeShared<FMantleAssetSink>(PartialPath, Limit);
			Job->Sink = Sink;

			Starts.Add({Job, Sink, Job->Urls[Job->UrlIndex % Job->Urls.Num()]});
		}
		if (Consumed > 0)
		{
			DownloadQueue.RemoveAt(0, Consumed, EAllowShrinking::No);
			DownloadQueue.Insert(NotYet, 0);
		}
	}

	if (WaitedSeconds > 0.005)
	{
		UE_LOG(LogMantle, Log, TEXT("Asset store: the pump waited %.0f ms for the store's lock"), WaitedSeconds * 1000.0);
	}

	// Outside the lock: a fetcher may complete synchronously, and completion takes the lock.
	const TWeakPtr<FMantleAssetStore> Weak = AsShared();
	for (const FStart& Start : Starts)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MantleAssetStore_PumpStart);
		UE_LOG(LogMantle, Verbose, TEXT("Asset store: downloading %s"), *Start.Job->Hash.ToString());
		const TSharedRef<FJob> Job = Start.Job;
		const TSharedRef<FMantleAssetSink> Sink = Start.Sink;
		Job->StartedSeconds = FPlatformTime::Seconds();
		Fetcher->FetchSized(Start.Url, Sink, Job->ExpectedBytes, [Weak, Job, Sink](const FMantleAssetFetchResult& Result)
		{
			Job->DoneSeconds = FPlatformTime::Seconds();
			const TSharedPtr<FMantleAssetStore> Self = Weak.Pin();
			if (!Self)
			{
				// The store is gone (shutdown). Leave nothing half-written behind.
				FBlake3Hash Ignored;
				int64 IgnoredSize = 0;
				Sink->Finish(Ignored, IgnoredSize);
				MantleAssetStoreFiles().DeleteFile(*Sink->GetPath());
				return;
			}
			FMantleAssetStore* Store = Self.Get();
			Store->LaunchTask(TEXT("MantleAssetStoreFinalize"),
				[Store, Job, Sink, Result]() { Store->Finalize(Job, Sink, Result); },
				/*bAfterScan*/ false);
		});
	}

	TArray<TFunction<void()>> Ready;
	{
		FScopeLock Guard(&CompletionLock);
		Ready = MoveTemp(Completions);
		Completions.Reset();
	}
	for (TFunction<void()>& Completion : Ready)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MantleAssetStore_PumpCompletion);
		Completion();
	}
}

bool FMantleAssetStore::IsIdle() const
{
	if (!bScanComplete.load())
	{
		return false;
	}
	{
		FScopeLock Guard(&Lock);
		if (Jobs.Num() > 0 || PendingTasks > 0 || ActiveDownloads > 0)
		{
			return false;
		}
	}
	FScopeLock Guard(&CompletionLock);
	return Completions.Num() == 0;
}

bool FMantleAssetStore::WaitUntilIdle(float TimeoutSeconds)
{
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	for (;;)
	{
		Pump();
		if (IsIdle())
		{
			return true;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.001f);
	}
}

// ---------------------------------------------------------------------------------------------
// Finishing a download

bool FMantleAssetStore::RenameIntoPlace(const FMantleContentHash& Hash, const FString& To, const FString& From)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MantleAssetStore_Rename);
	const double StartSeconds = FPlatformTime::Seconds();
	if (Settings.BeforeRenameForTests)
	{
		Settings.BeforeRenameForTests(Hash);
	}
	// Windows' rename refuses to replace; a leftover file under this name is either an
	// evicted copy not deleted yet or another process's. Both are replaceable.
	IPlatformFile& Files = MantleAssetStoreFiles();
	if (Files.FileExists(*To))
	{
		Files.DeleteFile(*To);
	}
	const bool bMoved = Files.MoveFile(*To, *From);
	const double Seconds = FPlatformTime::Seconds() - StartSeconds;
	if (Seconds > 0.05)
	{
		UE_LOG(LogMantle, Log, TEXT("Asset store: renaming %s into place took %.0f ms"), *Hash.ToString(), Seconds * 1000.0);
	}
	return bMoved;
}

void FMantleAssetStore::Finalize(
	const TSharedRef<FJob>& Job, const TSharedRef<FMantleAssetSink>& Sink, const FMantleAssetFetchResult& Result)
{
	IPlatformFile& Files = MantleAssetStoreFiles();
	const FMantleContentHash Hash = Job->Hash;

	FBlake3Hash Actual;
	int64 Size = 0;
	const bool bWritten = Sink->Finish(Actual, Size);
	const bool bHttpOk = Result.bConnected && Result.StatusCode >= 200 && Result.StatusCode < 300;

	FString Error;
	bool bRetryable = true;
	bool bTransient = false;
	const bool bRefused = Result.StatusCode != 0 && (Result.StatusCode < 200 || Result.StatusCode >= 300);
	if (bRefused)
	{
		// The server's status first: an error page larger than the file is an error page, not a file that is too big.
		Error = FString::Printf(TEXT("HTTP %d"), Result.StatusCode);
		FMantleAssetFetchResult Answered = Result;
		Answered.bConnected = true;
		bRetryable = MantleAssetStoreIsRetryable(Answered);
		bTransient = bRetryable;
	}
	else if (!bWritten && !Sink->WasTooLarge() && (bHttpOk || !Result.bConnected))
	{
		// Before the network's own failures: a write that fails makes the HTTP layer drop the transfer, which arrives as "not connected". A full or read-only disk is
		// not the network's fault: a few tries, then a failure for good (bTransient stays false), so nobody downloads the file again and again.
		Error = FString::Printf(TEXT("could not write %s (is the disk full or read-only?)"), *Sink->GetPath());
	}
	else if (Sink->WasTooLarge())
	{
		// Before the network's failures: refusing the bytes is what made the HTTP layer report one.
		Error = FString::Printf(TEXT("the response is larger than the asset's %lld bytes"), Sink->GetMaxBytes());
		bRetryable = false;
	}
	else if (!bHttpOk)
	{
		Error = Result.Error.IsEmpty() ? FString(TEXT("no response")) : Result.Error;
		bRetryable = MantleAssetStoreIsRetryable(Result);
		bTransient = bRetryable;
	}
	else if (Actual != Hash.Digest)
	{
		FMantleContentHash Got;
		Got.Digest = Actual;
		Error = FString::Printf(TEXT("the downloaded bytes hash to %s"), *Got.ToString());
	}

	if (!Error.IsEmpty())
	{
		Files.DeleteFile(*Sink->GetPath());

		bool bRetry = false;
		int32 Attempt = 0;
		double WaitSeconds = 0.0;
		{
			FScopeLock Guard(&Lock);
			--ActiveDownloads;
			Job->Sink.Reset();
			Job->LastStatus = Result.StatusCode;
			Job->LastError = Error;
			Attempt = ++Job->Attempts;
			if (bRetryable && Job->Attempts < Settings.MaxAttempts)
			{
				// The next URL, when a caller supplied more than one.
				++Job->UrlIndex;
				Job->State = EJobState::Queued;
				WaitSeconds = FMantleAssetStoreSettings::RetryDelay(Job->Attempts, Settings.RetryBaseSeconds, Settings.RetryMaxSeconds, Result.RetryAfterSeconds);
				Job->NextAttemptAt = FPlatformTime::Seconds() + WaitSeconds;
				Job->QueuedSeconds = Job->NextAttemptAt;
				QueueLocked(Job);
				bRetry = true;
			}
		}

		UE_LOG(LogMantle, Warning, TEXT("Asset store: download of %s failed (attempt %d of %d): %s%s"),
			*Hash.ToString(), Attempt, Settings.MaxAttempts, *Error, bRetry ? *FString::Printf(TEXT("; retrying in %.1f s"), WaitSeconds) : TEXT(""));
		if (!bRetry)
		{
			Fail(Job, Error, Result.StatusCode, bTransient, FMath::Min(Result.RetryAfterSeconds, Settings.RetryMaxSeconds));
		}
		return;
	}

	// Verified: rename into place.
	{
		FScopeLock Guard(&Lock);
		--ActiveDownloads;
		Job->Sink.Reset();
		Job->State = EJobState::Finalizing;
	}
	const FString FinalPath = PathFor(Hash);
	bool bUsable = false;
	{
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MantleAssetStore_FinalizeFileLockWait);
			FileLock.Lock();
		}
		ON_SCOPE_EXIT { FileLock.Unlock(); };

		bUsable = RenameIntoPlace(Hash, FinalPath, Sink->GetPath());
		if (!bUsable)
		{
			Files.DeleteFile(*Sink->GetPath());

			// Another process holding its own verified copy open (Windows) blocks both the delete
			// and the rename. Its copy is as good as ours if it hashes right.
			FBlake3Hash Existing;
			int64 ExistingSize = 0;
			bUsable = MantleAssetStoreHashFile(FinalPath, Settings.MaxAssetBytes, Existing, ExistingSize, nullptr) && Existing == Hash.Digest;
			Size = ExistingSize;
		}
		// Still under FileLock, so no delete of this name can come between the rename and the entry.
		if (bUsable)
		{
			FScopeLock Guard(&Lock);
			FEntry& Entry = Index.FindOrAdd(Hash);
			StoredBytes += Size - Entry.Size;
			Entry.Size = Size;
			Entry.UseSerial = NextUseSerial++;
			Entry.bVerified = true;
		}
	}
	if (!bUsable)
	{
		Fail(Job, FString::Printf(TEXT("could not move the download into %s"), *FinalPath), 0);
		return;
	}

	// Where this file's time went: waiting for a slot, the transfer, and the work after it (hash, move, index), in ms. Then the wire:
	// the bytes the response said it sent (? when it sent no length) and how it was encoded (identity when not compressed).
	const double FinalizedSeconds = FPlatformTime::Seconds();
	UE_LOG(LogMantle, Log, TEXT("Asset store: stored %s (%lld bytes) queued_ms=%.0f transfer_ms=%.0f finalize_ms=%.0f wire=%s encoding=%s"), *Hash.ToString(), Size,
		FMath::Max(Job->StartedSeconds - Job->QueuedSeconds, 0.0) * 1000.0, FMath::Max(Job->DoneSeconds - Job->StartedSeconds, 0.0) * 1000.0,
		FMath::Max(FinalizedSeconds - Job->DoneSeconds, 0.0) * 1000.0,
		Result.WireBytes >= 0 ? *LexToString(Result.WireBytes) : TEXT("?"),
		Result.ContentEncoding.IsEmpty() ? TEXT("identity") : *Result.ContentEncoding);

	// This hash cannot be a victim: its job is still registered until Deliver.
	EvictToBudget();
	Deliver(Job, /*bFromCache*/ false, Size, nullptr);
}

void FMantleAssetStore::Deliver(const TSharedRef<FJob>& Job, bool bFromCache, int64 Size,
	TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Bytes)
{
	const FMantleContentHash Hash = Job->Hash;

	TArray<FWaiter> Waiters;
	bool bNeedBytes = false;
	{
		FScopeLock Guard(&Lock);
		if (const TSharedRef<FJob>* Registered = Jobs.Find(Hash); Registered && &Registered->Get() == &Job.Get())
		{
			Jobs.Remove(Hash);
		}
		Waiters = MoveTemp(Job->Waiters);
		Job->Waiters.Reset();

		bool bAnyWantsBytes = false;
		for (const FWaiter& Waiter : Waiters)
		{
			bAnyWantsBytes |= Waiter.bWantsBytes;
		}
		// A reader keeps eviction off the file while it is read back outside the lock.
		if (bAnyWantsBytes && !Bytes.IsValid())
		{
			if (FEntry* Entry = Index.Find(Hash))
			{
				++Entry->Readers;
				bNeedBytes = true;
			}
		}
	}

	FString ReadError;
	if (bNeedBytes)
	{
		// Downloads stream to disk, so a caller wanting bytes reads the fresh file back (from the
		// OS cache, normally). Verified again, like every read into memory.
		TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> Loaded = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
		FBlake3Hash Actual;
		int64 ReadSize = 0;
		const bool bRead = MantleAssetStoreHashFile(PathFor(Hash), Settings.MaxAssetBytes, Actual, ReadSize, Loaded.Get());
		{
			FScopeLock Guard(&Lock);
			if (FEntry* Entry = Index.Find(Hash))
			{
				--Entry->Readers;
			}
		}
		if (bRead && Actual == Hash.Digest)
		{
			Bytes = TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>(Loaded);
		}
		else
		{
			ReadError = FString::Printf(TEXT("%s could not be read back from the store."), *Hash.ToString());
		}
	}
	else if (!Bytes.IsValid())
	{
		for (const FWaiter& Waiter : Waiters)
		{
			if (Waiter.bWantsBytes)
			{
				ReadError = FString::Printf(TEXT("%s left the store before it could be read."), *Hash.ToString());
				break;
			}
		}
	}

	if (!bFromCache || !ReadError.IsEmpty())
	{
		UE_LOG(LogMantle, Verbose, TEXT("Asset store: delivering %s to %d callers%s"),
			*Hash.ToString(), Waiters.Num(), ReadError.IsEmpty() ? TEXT("") : *(TEXT(" (") + ReadError + TEXT(")")));
	}

	FMantleAssetResult Base;
	Base.bSuccess = true;
	Base.Hash = Hash;
	Base.Path = PathFor(Hash);
	Base.bFromCache = bFromCache;
	Base.SizeBytes = Size;

	const TWeakPtr<FMantleAssetStore> Weak = AsShared();
	Post([Weak, Delivered = MoveTemp(Waiters), Base, Bytes, ReadError]()
	{
		const TSharedPtr<FMantleAssetStore> Self = Weak.Pin();
		if (!Self)
		{
			return;
		}
		for (const FWaiter& Waiter : Delivered)
		{
			// Canceled after delivery was posted: stay silent, as Cancel promises.
			if (!Self->TakeRequest(Waiter.RequestId))
			{
				continue;
			}
			FMantleAssetResult Result = Base;
			if (Waiter.bWantsBytes)
			{
				if (Bytes.IsValid())
				{
					Result.Bytes = Bytes;
				}
				else
				{
					Result.bSuccess = false;
					Result.Error = ReadError;
				}
			}
			Waiter.OnDone.ExecuteIfBound(Result);
		}
	});
}

void FMantleAssetStore::Fail(const TSharedRef<FJob>& Job, const FString& Error, int32 StatusCode, const bool bTransient, const double RetryAfterSeconds)
{
	const FMantleContentHash Hash = Job->Hash;
	TArray<FWaiter> Waiters;
	{
		FScopeLock Guard(&Lock);
		if (const TSharedRef<FJob>* Registered = Jobs.Find(Hash); Registered && &Registered->Get() == &Job.Get())
		{
			Jobs.Remove(Hash);
		}
		Waiters = MoveTemp(Job->Waiters);
		Job->Waiters.Reset();
	}

	UE_LOG(LogMantle, Warning, TEXT("Asset store: could not get %s: %s"), *Hash.ToString(), *Error);

	FMantleAssetResult Result;
	Result.Hash = Hash;
	Result.Path = PathFor(Hash);
	Result.StatusCode = StatusCode;
	Result.Error = Error;
	Result.bTransient = bTransient;
	Result.RetryAfterSeconds = RetryAfterSeconds;

	const TWeakPtr<FMantleAssetStore> Weak = AsShared();
	Post([Weak, Failed = MoveTemp(Waiters), Result]()
	{
		const TSharedPtr<FMantleAssetStore> Self = Weak.Pin();
		if (!Self)
		{
			return;
		}
		for (const FWaiter& Waiter : Failed)
		{
			if (Self->TakeRequest(Waiter.RequestId))
			{
				Waiter.OnDone.ExecuteIfBound(Result);
			}
		}
	});
}

// ---------------------------------------------------------------------------------------------
// Seeding from a local copy

void FMantleAssetStore::Seed(const FMantleStoredAssetRef& Ref, const FString& SourceFile, FMantleAssetDone OnDone)
{
	const TWeakPtr<FMantleAssetStore> Weak = AsShared();
	LaunchTask(TEXT("MantleAssetStoreSeed"), [this, Weak, Ref, SourceFile, OnDone]()
	{
		const FMantleAssetResult Result = SeedFromFile(Ref, SourceFile);
		Post([Weak, OnDone, Result]()
		{
			if (Weak.Pin())
			{
				OnDone.ExecuteIfBound(Result);
			}
		});
	}, /*bAfterScan*/ true);
}

FMantleAssetResult FMantleAssetStore::SeedFromFile(const FMantleStoredAssetRef& Ref, const FString& SourceFile)
{
	IPlatformFile& Files = MantleAssetStoreFiles();
	const FMantleContentHash Hash = Ref.Hash;
	FMantleAssetResult Result;
	Result.Hash = Hash;
	Result.Path = PathFor(Hash);

	if (!Hash.IsValid())
	{
		Result.Error = TEXT("The asset has no valid content hash.");
		return Result;
	}
	{
		FScopeLock Guard(&Lock);
		if (const FEntry* Entry = Index.Find(Hash))
		{
			// Stored already (a download, or a previous run's seed): verified when it is read, like any hit.
			Result.bSuccess = true;
			Result.bFromCache = true;
			Result.SizeBytes = Entry->Size;
			return Result;
		}
	}

	// Read once, verify the bytes in memory, write those same bytes: nothing unverified reaches the store.
	TArray<uint8> Bytes;
	FBlake3Hash Actual;
	int64 Size = 0;
	if (!MantleAssetStoreHashFile(SourceFile, Settings.MaxAssetBytes, Actual, Size, &Bytes))
	{
		Result.Error = FString::Printf(TEXT("%s could not be read (or is larger than %lld bytes)"), *SourceFile, Settings.MaxAssetBytes);
	}
	else if (Ref.Bytes > 0 && Size != Ref.Bytes)
	{
		Result.Error = FString::Printf(TEXT("%s is %lld bytes, not the %lld its manifest says"), *SourceFile, Size, Ref.Bytes);
	}
	else if (Actual != Hash.Digest)
	{
		FMantleContentHash Got;
		Got.Digest = Actual;
		Result.Error = FString::Printf(TEXT("%s hashes to %s, not %s"), *SourceFile, *Got.ToString(), *Hash.ToString());
	}
	if (!Result.Error.IsEmpty())
	{
		UE_LOG(LogMantle, Warning, TEXT("Asset store: refused to seed %s: %s"), *Hash.ToString(), *Result.Error);
		return Result;
	}

	const FString PartialPath = FPaths::Combine(PartialDir(), FString::Printf(TEXT("%s.%s.part"),
		*Hash.ToHex(), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	bool bWritten = false;
	{
		TUniquePtr<IFileHandle> Handle(Files.OpenWrite(*PartialPath));
		if (!Handle)
		{
			Files.CreateDirectoryTree(*PartialDir());
			Handle.Reset(Files.OpenWrite(*PartialPath));
		}
		bWritten = Handle.IsValid() && (Bytes.Num() == 0 || Handle->Write(Bytes.GetData(), Bytes.Num())) && Handle->Flush();
	}
	if (!bWritten)
	{
		Files.DeleteFile(*PartialPath);
		Result.Error = FString::Printf(TEXT("could not write %s"), *PartialPath);
		UE_LOG(LogMantle, Warning, TEXT("Asset store: could not seed %s: %s"), *Hash.ToString(), *Result.Error);
		return Result;
	}

	// Into place under FileLock, as Finalize does: a download of the same hash may have landed meanwhile.
	bool bMoved = false;
	bool bRaced = false;
	{
		FScopeLock FileGuard(&FileLock);
		{
			FScopeLock Guard(&Lock);
			if (const FEntry* Existing = Index.Find(Hash))
			{
				bRaced = true;
				Size = Existing->Size;
			}
		}
		if (!bRaced)
		{
			bMoved = RenameIntoPlace(Hash, PathFor(Hash), PartialPath);
			if (bMoved)
			{
				FScopeLock Guard(&Lock);
				FEntry& Entry = Index.Add(Hash);
				Entry.Size = Size;
				Entry.UseSerial = NextUseSerial++;
				Entry.bVerified = true;
				StoredBytes += Size;
			}
		}
	}
	if (!bMoved)
	{
		Files.DeleteFile(*PartialPath);
	}
	if (!bMoved && !bRaced)
	{
		Result.Error = FString::Printf(TEXT("could not move the seed into %s"), *PathFor(Hash));
		UE_LOG(LogMantle, Warning, TEXT("Asset store: could not seed %s: %s"), *Hash.ToString(), *Result.Error);
		return Result;
	}

	if (bMoved)
	{
		UE_LOG(LogMantle, Log, TEXT("Asset store: seeded %s (%lld bytes) from %s"), *Hash.ToString(), Size, *SourceFile);
		EvictToBudget();
	}
	Result.bSuccess = true;
	Result.bFromCache = bRaced;
	Result.SizeBytes = Size;
	return Result;
}

// ---------------------------------------------------------------------------------------------
// Pins, eviction, queries

void FMantleAssetStore::Pin(const FMantleContentHash& Hash)
{
	FScopeLock Guard(&Lock);
	++Pins.FindOrAdd(Hash);
}

void FMantleAssetStore::Unpin(const FMantleContentHash& Hash)
{
	// #189: no eviction here. Leaving a place unpinned all of it at once and evicted it down to the budget within a minute, so a
	// rejoin downloaded it all again; and a cell let go mid-play lost its files, which came back as second downloads. Files go
	// when a new one needs the room (Finalize, Seed) or at startup.
	FScopeLock Guard(&Lock);
	int32* Count = Pins.Find(Hash);
	if (!Count)
	{
		return;
	}
	if (--(*Count) <= 0)
	{
		Pins.Remove(Hash);
	}
}

int64 FMantleAssetStore::GetBudgetBytes() const
{
	FScopeLock Guard(&Lock);
	return BudgetBytes;
}

int64 FMantleAssetStore::ComputeBudget(const FMantleAssetStoreSettings& InSettings, const int64 FreeBytes, const int64 InStoredBytes,
	const int64 ChosenBytes, const int64 DemandBytes)
{
	if (InSettings.DiskBudgetBytes > 0)
	{
		return InSettings.DiskBudgetBytes;
	}
	const int64 Demand = FMath::Max<int64>(DemandBytes, 0);
	if (FreeBytes < 0)
	{
		// The drive not read yet (or it could not be): the smallest automatic size, or the player's, or what the place needs.
		return FMath::Max(ChosenBytes > 0 ? ChosenBytes : InSettings.DiskBudgetMinBytes, Demand);
	}
	// What the store could hold: the free space plus its own files (which it may keep), so the budget does not shrink as it fills.
	const int64 Usable = FreeBytes + FMath::Max<int64>(InStoredBytes, 0);
	const int64 Share = FMath::Clamp(static_cast<int64>(static_cast<double>(Usable) * InSettings.DiskBudgetShare),
		InSettings.DiskBudgetMinBytes, InSettings.DiskBudgetMaxBytes);
	const int64 Wanted = FMath::Max(ChosenBytes > 0 ? ChosenBytes : Share, Demand);
	// Whatever asked for it, the drive keeps MinFreeDiskBytes free.
	return FMath::Clamp(Wanted, int64(0), FMath::Max<int64>(Usable - InSettings.MinFreeDiskBytes, 0));
}

int64 FMantleAssetStore::ComputeBudgetLocked(const int64 FreeBytes) const
{
	return ComputeBudget(Settings, FreeBytes, StoredBytes, ChosenBudgetBytes, PlaceDemandBytes);
}

void FMantleAssetStore::UpdateBudget(const bool bReadDisk, const bool bEvict)
{
	if (Settings.DiskBudgetBytes > 0)
	{
		return;
	}
	int64 Free = -1;
	if (bReadDisk)
	{
		uint64 TotalBytes = 0;
		uint64 FreeBytes = 0;
		if (FPlatformMisc::GetDiskTotalAndFreeSpace(Settings.RootDir, TotalBytes, FreeBytes))
		{
			Free = static_cast<int64>(FreeBytes);
		}
	}
	// The largest place's need survives a restart (else the startup scan would evict that place down to the drive share).
	const FString DemandPath = FPaths::Combine(Settings.RootDir, TEXT(".place-demand"));
	int64 DemandToSave = -1;
	bool bOver = false;
	{
		// FileLock keeps one budget update at a time on .place-demand, so an older value never overwrites a newer one.
		FScopeLock FileGuard(&FileLock);
		bool bLoad = false;
		{
			FScopeLock Guard(&Lock);
			bLoad = !bDemandLoaded;
		}
		int64 LoadedBytes = 0;
		if (bLoad)
		{
			FString Saved;
			if (!FFileHelper::LoadFileToString(Saved, *DemandPath) || !LexTryParseString(LoadedBytes, *Saved.TrimStartAndEnd()))
			{
				LoadedBytes = 0;
			}
		}
		{
			FScopeLock Guard(&Lock);
			if (bLoad)
			{
				bDemandLoaded = true;
				PlaceDemandBytes = FMath::Max(PlaceDemandBytes, LoadedBytes);
				SavedDemandBytes = PlaceDemandBytes;
			}
			if (PlaceDemandBytes != SavedDemandBytes)
			{
				SavedDemandBytes = PlaceDemandBytes;
				DemandToSave = PlaceDemandBytes;
			}
			if (Free >= 0)
			{
				FreeDiskBytes = Free;
			}
			const int64 Before = BudgetBytes;
			BudgetBytes = ComputeBudgetLocked(FreeDiskBytes);
			DemandSizedFor = PlaceDemandBytes;
			if (BudgetBytes != Before)
			{
				bWarnedOverBudget = false;
				// GB as Windows counts them (1024^3), like the Settings line.
				auto Gb = [](const int64 Bytes) { return static_cast<double>(Bytes) / (1024.0 * 1024.0 * 1024.0); };
				UE_LOG(LogMantle, Log, TEXT("Asset store: budget %.1f GB (was %.1f GB): drive free %.1f GB, stored %.1f GB, place needs %.1f GB, player's size %s, keeps %.0f GB free"),
					Gb(BudgetBytes), Gb(Before), Gb(FreeDiskBytes), Gb(StoredBytes), Gb(PlaceDemandBytes),
					ChosenBudgetBytes > 0 ? *FString::Printf(TEXT("%.0f GB"), Gb(ChosenBudgetBytes)) : TEXT("automatic"),
					Gb(Settings.MinFreeDiskBytes));
			}
			bOver = bEvict && StoredBytes > BudgetBytes;
		}
		if (DemandToSave >= 0)
		{
			FFileHelper::SaveStringToFile(LexToString(DemandToSave), *DemandPath);
		}
	}
	if (bOver)
	{
		EvictToBudget();
	}
}

void FMantleAssetStore::SetPlaceDemand(const int64 Bytes)
{
	if (Settings.DiskBudgetBytes > 0)
	{
		return;
	}
	bool bResize = false;
	{
		FScopeLock Guard(&Lock);
		// The largest need yet, kept (and saved, see UpdateBudget) until the player clears the store.
		if (Bytes <= PlaceDemandBytes)
		{
			return;
		}
		PlaceDemandBytes = Bytes;
		// Sized again when the need passes the budget, by a step rather than every file.
		constexpr int64 Step = 256ll * 1024 * 1024;
		bResize = PlaceDemandBytes > BudgetBytes && PlaceDemandBytes >= DemandSizedFor + Step;
		if (bResize)
		{
			DemandSizedFor = PlaceDemandBytes;
		}
	}
	if (bResize)
	{
		LaunchTask(TEXT("MantleAssetStoreBudget"), [this]() { UpdateBudget(/*bReadDisk*/ true, /*bEvict*/ false); }, /*bAfterScan*/ true);
	}
}

void FMantleAssetStore::SetChosenBudget(const int64 Bytes)
{
	{
		FScopeLock Guard(&Lock);
		if (ChosenBudgetBytes == FMath::Max<int64>(Bytes, 0))
		{
			return;
		}
		ChosenBudgetBytes = FMath::Max<int64>(Bytes, 0);
	}
	LaunchTask(TEXT("MantleAssetStoreBudget"), [this]() { UpdateBudget(/*bReadDisk*/ true); }, /*bAfterScan*/ true);
}

void FMantleAssetStore::RefreshBudget()
{
	// Evicts nothing: joining or leaving a place never deletes downloaded files. They go when a new one needs the room.
	LaunchTask(TEXT("MantleAssetStoreBudget"), [this]() { UpdateBudget(/*bReadDisk*/ true, /*bEvict*/ false); }, /*bAfterScan*/ true);
}

void FMantleAssetStore::ClearUnused(TFunction<void(int64 FreedBytes)> OnDone)
{
	LaunchTask(TEXT("MantleAssetStoreClear"), [this, OnDone = MoveTemp(OnDone)]() mutable
	{
		// Clearing also forgets the size a big place raised the budget to.
		{
			FScopeLock Guard(&Lock);
			PlaceDemandBytes = 0;
			DemandSizedFor = 0;
		}
		UpdateBudget(/*bReadDisk*/ true);
		int32 Files = 0;
		const int64 Freed = EvictDownTo(0, Files);
		UE_LOG(LogMantle, Log, TEXT("Asset store: cleared %d unused assets (%.1f MB)"), Files, Freed / (1024.0 * 1024.0));
		if (OnDone)
		{
			Post([OnDone = MoveTemp(OnDone), Freed]() { OnDone(Freed); });
		}
	}, /*bAfterScan*/ true);
}

bool FMantleAssetStore::IsEvictableLocked(const FMantleContentHash& Hash, const FEntry& Entry) const
{
	return Entry.Readers == 0 && !Pins.Contains(Hash) && !Jobs.Contains(Hash);
}

void FMantleAssetStore::EvictToBudget()
{
	int64 Target = 0;
	{
		FScopeLock Guard(&Lock);
		if (StoredBytes <= BudgetBytes)
		{
			bWarnedOverBudget = false;
			return;
		}
		Target = static_cast<int64>(static_cast<double>(BudgetBytes) * Settings.EvictionLowWater);
	}

	int32 Files = 0;
	EvictDownTo(Target, Files);

	FScopeLock Guard(&Lock);
	if (Files > 0)
	{
		UE_LOG(LogMantle, Log, TEXT("Asset store: evicted %d assets; %lld bytes stored (budget %lld)"), Files, StoredBytes, BudgetBytes);
	}
	if (StoredBytes > BudgetBytes && !bWarnedOverBudget)
	{
		bWarnedOverBudget = true;
		UE_LOG(LogMantle, Warning,
			TEXT("Asset store: %lld bytes in use or pinned, over the %lld-byte budget; nothing more can be evicted"),
			StoredBytes, BudgetBytes);
	}
}

int64 FMantleAssetStore::EvictDownTo(const int64 TargetBytes, int32& OutFiles)
{
	TArray<FMantleContentHash> Victims;
	int64 Freed = 0;
	{
		FScopeLock Guard(&Lock);
		TArray<TPair<int64, FMantleContentHash>> Candidates;
		for (const TPair<FMantleContentHash, FEntry>& Pair : Index)
		{
			if (IsEvictableLocked(Pair.Key, Pair.Value))
			{
				Candidates.Emplace(Pair.Value.UseSerial, Pair.Key);
			}
		}
		Candidates.Sort([](const TPair<int64, FMantleContentHash>& A, const TPair<int64, FMantleContentHash>& B)
		{
			return A.Key < B.Key;
		});

		for (const TPair<int64, FMantleContentHash>& Candidate : Candidates)
		{
			if (StoredBytes <= TargetBytes)
			{
				break;
			}
			const int64 Size = Index.FindChecked(Candidate.Value).Size;
			StoredBytes -= Size;
			Freed += Size;
			Index.Remove(Candidate.Value);
			Victims.Add(Candidate.Value);
		}
	}

	IPlatformFile& Files = MantleAssetStoreFiles();
	for (const FMantleContentHash& Victim : Victims)
	{
		if (Settings.BeforeEvictForTests)
		{
			Settings.BeforeEvictForTests(Victim);
		}
		// One file per FileLock, so a download waiting to be renamed is not held behind a long run of deletes. A
		// download of the same hash that finished meanwhile is back in the index: keep its file.
		FScopeLock FileGuard(&FileLock);
		bool bGone = false;
		{
			FScopeLock Guard(&Lock);
			bGone = !Index.Contains(Victim);
		}
		if (bGone)
		{
			Files.DeleteFile(*PathFor(Victim));
		}
	}
	OutFiles = Victims.Num();
	return Freed;
}

bool FMantleAssetStore::Contains(const FMantleContentHash& Hash) const
{
	FScopeLock Guard(&Lock);
	return Index.Contains(Hash);
}

bool FMantleAssetStore::IsPinned(const FMantleContentHash& Hash) const
{
	FScopeLock Guard(&Lock);
	return Pins.Contains(Hash);
}

void FMantleAssetStore::GetDownloadCounts(int32& OutActive, int32& OutQueued) const
{
	FScopeLock Guard(&Lock);
	OutActive = ActiveDownloads;
	OutQueued = 0;
	for (const FMantleContentHash& Hash : DownloadQueue)
	{
		const TSharedRef<FJob>* Found = Jobs.Find(Hash);
		OutQueued += (Found && (*Found)->State == EJobState::Queued) ? 1 : 0;
	}
}

FMantleAssetStore::FUsage FMantleAssetStore::GetUsage() const
{
	FScopeLock Guard(&Lock);
	FUsage Usage;
	Usage.StoredFiles = Index.Num();
	Usage.StoredBytes = StoredBytes;
	Usage.BudgetBytes = BudgetBytes;
	for (const TPair<FMantleContentHash, int32>& Pin : Pins)
	{
		if (const FEntry* Entry = Index.Find(Pin.Key))
		{
			++Usage.PinnedFiles;
			Usage.PinnedBytes += Entry->Size;
		}
	}
	return Usage;
}

int64 FMantleAssetStore::GetInFlightBytes(const FMantleContentHash& Hash) const
{
	FScopeLock Guard(&Lock);
	const TSharedRef<FJob>* Found = Jobs.Find(Hash);
	if (!Found || !(*Found)->Sink.IsValid())
	{
		return 0;
	}
	return (*Found)->Sink->GetBytesWritten();
}
