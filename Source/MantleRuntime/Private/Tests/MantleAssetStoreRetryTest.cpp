// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAssetStore.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

// A failed download is tried again after a wait that grows and respects the server's Retry-After, holds no other download up meanwhile, and a failure that is only the
// network's says so (bTransient), so whoever asked can ask again later.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleAssetStoreRetryTestPrivate
{
	/** Serves Files by url, after answering each url in Failing with its failure that many times. Answers at once. */
	class FFailingFetcher final : public IMantleAssetFetcher
	{
	public:
		struct FFailure
		{
			int32 Times = 0;
			bool bConnected = false;
			int32 StatusCode = 0;
			double RetryAfterSeconds = 0.0;
			/** An error page this many bytes long comes with the failure; the sink refuses it past the file's size. */
			int32 PageBytes = 0;
		};
		TMap<FString, TArray<uint8>> Files;
		TMap<FString, FFailure> Failing;
		TArray<FString> Order;
		TArray<double> Times;

		virtual void Fetch(const FString& Url, const TSharedRef<FArchive>& Sink, TFunction<void(const FMantleAssetFetchResult&)> OnDone) override
		{
			Order.Add(Url);
			Times.Add(FPlatformTime::Seconds());
			FMantleAssetFetchResult Result;
			FFailure* Failure = Failing.Find(Url);
			if (Failure && Failure->Times > 0)
			{
				--Failure->Times;
				if (Failure->PageBytes > 0)
				{
					TArray<uint8> Page;
					Page.Init('!', Failure->PageBytes);
					Sink->Serialize(Page.GetData(), Page.Num());
				}
				Result.bConnected = Failure->bConnected;
				Result.StatusCode = Failure->StatusCode;
				Result.RetryAfterSeconds = Failure->RetryAfterSeconds;
			}
			else
			{
				TArray<uint8>& Bytes = Files.FindChecked(Url);
				Sink->Serialize(Bytes.GetData(), Bytes.Num());
				// As the engine's HTTP layer does: a sink that cannot take the bytes ends the transfer, which then looks like a dropped connection.
				Result.bConnected = !Sink->IsError();
				Result.StatusCode = Result.bConnected ? 200 : 0;
			}
			OnDone(Result);
		}

		FMantleStoredAssetRef Add(const FString& Url, const uint8 Fill)
		{
			TArray<uint8>& Bytes = Files.Add(Url);
			Bytes.Init(Fill, 100);
			FMantleStoredAssetRef Ref;
			Ref.Url = Url;
			Ref.Hash = FMantleContentHash::OfBytes(Bytes);
			Ref.Bytes = Bytes.Num();
			return Ref;
		}
	};

	TSharedRef<FMantleAssetStore> MakeStore(const TSharedRef<FFailingFetcher>& Fetcher, const double BaseSeconds, const double MaxSeconds)
	{
		FMantleAssetStoreSettings Settings;
		Settings.RootDir = FPaths::AutomationTransientDir() / TEXT("AssetStoreRetry") / FGuid::NewGuid().ToString();
		Settings.bAutoPump = false;
		Settings.MaxAttempts = 3;
		Settings.MaxConcurrentDownloads = 1;
		Settings.RetryBaseSeconds = BaseSeconds;
		Settings.RetryMaxSeconds = MaxSeconds;
		return FMantleAssetStore::Create(Settings, Fetcher);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAssetStoreRaisedTest,
	"Mantle.Runtime.AssetStore.RaisedGoesFirst",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAssetStoreRaisedTest::RunTest(const FString& Parameters)
{
	using namespace MantleAssetStoreRetryTestPrivate;

	// A file joins the line when its background resolve ends: wait for it, so the line's order is the order asked. Nothing downloads until a pump.
	const auto WaitQueued = [this](const TSharedRef<FMantleAssetStore>& Store, const int32 Count)
	{
		const double Deadline = FPlatformTime::Seconds() + 30.0;
		int32 Active = 0;
		int32 Queued = 0;
		for (Store->GetDownloadCounts(Active, Queued); Queued < Count && FPlatformTime::Seconds() < Deadline; Store->GetDownloadCounts(Active, Queued))
		{
			FPlatformProcess::Sleep(0.001f);
		}
		TestEqual(TEXT("in the line"), Queued, Count);
	};
	const auto Ignore = []() { return FMantleAssetDone::CreateLambda([](const FMantleAssetResult&) {}); };

	// An ordinary file waits out a failed try; two files raised after it keep their order, ahead of it and of another ordinary one. One raised while still resolving too.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Waiting = Fetcher->Add(TEXT("test://waiting"), 1);
		const FMantleStoredAssetRef Ordinary = Fetcher->Add(TEXT("test://ordinary"), 2);
		const FMantleStoredAssetRef First = Fetcher->Add(TEXT("test://first"), 3);
		const FMantleStoredAssetRef Second = Fetcher->Add(TEXT("test://second"), 4);
		const FMantleStoredAssetRef Third = Fetcher->Add(TEXT("test://third"), 5);
		Fetcher->Failing.Add(Waiting.Url, FFailingFetcher::FFailure{ 1, false, 0, 0.0 });
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 1.0, 5.0);
		Store->Request(Waiting, EMantleAssetLoad::Bytes, Ignore());
		WaitQueued(Store, 1);
		Store->Pump();
		Store->Request(Ordinary, EMantleAssetLoad::Bytes, Ignore());
		WaitQueued(Store, 2);
		Store->Request(First, EMantleAssetLoad::Bytes, Ignore());
		WaitQueued(Store, 3);
		Store->Request(Second, EMantleAssetLoad::Bytes, Ignore());
		WaitQueued(Store, 4);
		Store->Raise(First.Hash);
		Store->Raise(Second.Hash);
		Store->Raise(First.Hash);
		Store->Request(Third, EMantleAssetLoad::Bytes, Ignore());
		Store->Raise(Third.Hash);
		WaitQueued(Store, 5);
		TestTrue(TEXT("finishes"), Store->WaitUntilIdle(30.0f));
		const TArray<FString> Expected = { Waiting.Url, First.Url, Second.Url, Third.Url, Ordinary.Url, Waiting.Url };
		TestEqual(TEXT("raised first, in the order raised, each downloaded once"), FString::Join(Fetcher->Order, TEXT(" ")), FString::Join(Expected, TEXT(" ")));
	}
	// Raised after a failed try, it goes in front, and stays there through the next failure.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Failing = Fetcher->Add(TEXT("test://failing"), 6);
		const FMantleStoredAssetRef Ordinary = Fetcher->Add(TEXT("test://behind"), 7);
		Fetcher->Failing.Add(Failing.Url, FFailingFetcher::FFailure{ 2, false, 0, 0.0 });
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 0.01, 0.01);
		Store->Request(Failing, EMantleAssetLoad::Bytes, Ignore());
		WaitQueued(Store, 1);
		Store->Pump();
		Store->Request(Ordinary, EMantleAssetLoad::Bytes, Ignore());
		WaitQueued(Store, 2);
		Store->Raise(Failing.Hash);
		FPlatformProcess::Sleep(0.05f);
		Store->Pump();
		FPlatformProcess::Sleep(0.05f);
		TestTrue(TEXT("finishes"), Store->WaitUntilIdle(30.0f));
		const TArray<FString> Expected = { Failing.Url, Failing.Url, Failing.Url, Ordinary.Url };
		TestEqual(TEXT("its retries come before the ordinary file"), FString::Join(Fetcher->Order, TEXT(" ")), FString::Join(Expected, TEXT(" ")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAssetStoreRetryTest,
	"Mantle.Runtime.AssetStore.RetryWaits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAssetStoreRetryTest::RunTest(const FString& Parameters)
{
	using namespace MantleAssetStoreRetryTestPrivate;

	// The rule: doubling from the base, the server's own time when that is longer, never past the maximum.
	TestEqual(TEXT("first wait"), FMantleAssetStoreSettings::RetryDelay(1, 1.0, 30.0), 1.0);
	TestEqual(TEXT("second"), FMantleAssetStoreSettings::RetryDelay(2, 1.0, 30.0), 2.0);
	TestEqual(TEXT("third"), FMantleAssetStoreSettings::RetryDelay(3, 1.0, 30.0), 4.0);
	TestEqual(TEXT("the hundredth is held to the maximum"), FMantleAssetStoreSettings::RetryDelay(100, 1.0, 30.0), 30.0);
	TestEqual(TEXT("the server's time wins when longer"), FMantleAssetStoreSettings::RetryDelay(1, 1.0, 30.0, 12.0), 12.0);
	TestEqual(TEXT("not when shorter"), FMantleAssetStoreSettings::RetryDelay(3, 1.0, 30.0, 2.0), 4.0);
	TestEqual(TEXT("and within the maximum"), FMantleAssetStoreSettings::RetryDelay(1, 1.0, 30.0, 3600.0), 30.0);

	FMantleAssetResult Last;
	const auto Keep = [&Last]() { return FMantleAssetDone::CreateLambda([&Last](const FMantleAssetResult& Result) { Last = Result; }); };

	// Two dropped connections, then the file: the waits before the second and third attempts are 0.2 and 0.4 s.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Ref = Fetcher->Add(TEXT("test://dropped"), 1);
		Fetcher->Failing.Add(Ref.Url, FFailingFetcher::FFailure{ 2, false, 0, 0.0 });
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 0.2, 5.0);
		Store->Request(Ref, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("dropped twice: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("with the file"), Last.bSuccess);
		if (TestEqual(TEXT("on the third attempt"), Fetcher->Times.Num(), 3))
		{
			TestTrue(TEXT("after 0.2 s"), Fetcher->Times[1] - Fetcher->Times[0] >= 0.19);
			TestTrue(TEXT("then 0.4 s"), Fetcher->Times[2] - Fetcher->Times[1] >= 0.39);
		}
	}
	// A busy server that says when to come back.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Ref = Fetcher->Add(TEXT("test://busy"), 2);
		Fetcher->Failing.Add(Ref.Url, FFailingFetcher::FFailure{ 1, true, 503, 0.5 });
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 0.01, 5.0);
		Store->Request(Ref, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("a busy server: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("with the file"), Last.bSuccess);
		TestTrue(TEXT("not before the server's own time"), Fetcher->Times.Num() == 2 && Fetcher->Times[1] - Fetcher->Times[0] >= 0.49);
	}
	// An error page bigger than the file is the server's status, tried again, not a file that is too big for good.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Ref = Fetcher->Add(TEXT("test://errorpage"), 8);
		Fetcher->Failing.Add(Ref.Url, FFailingFetcher::FFailure{ 1, true, 503, 0.0, 5000 });
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 0.01, 0.05);
		Store->Request(Ref, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("an error page: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("with the file on the next try"), Last.bSuccess);
	}
	// Bytes that are not the file asked for, the same length or longer, are never stored.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Wrong = Fetcher->Add(TEXT("test://wrongbytes"), 9);
		const FMantleStoredAssetRef Long = Fetcher->Add(TEXT("test://toolong"), 11);
		Fetcher->Files.FindChecked(Wrong.Url).Init(10, 100);
		Fetcher->Files.FindChecked(Long.Url).Init(11, 5000);
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 0.01, 0.05);
		Last = FMantleAssetResult();
		Store->Request(Wrong, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("wrong bytes: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("and refuses them"), !Last.bSuccess && !Store->Contains(Wrong.Hash));
		Store->Request(Long, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("an oversized reply: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("and refuses it"), !Last.bSuccess && !Store->Contains(Long.Hash));
	}
	// Out of attempts: the network's failure is marked as such, the server's refusal is not (and is not tried again).
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Down = Fetcher->Add(TEXT("test://down"), 3);
		const FMantleStoredAssetRef Gone = Fetcher->Add(TEXT("test://gone"), 4);
		Fetcher->Failing.Add(Down.Url, FFailingFetcher::FFailure{ 1000, false, 0, 0.0 });
		Fetcher->Failing.Add(Gone.Url, FFailingFetcher::FFailure{ 1000, true, 404, 0.0 });
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 0.01, 0.05);
		Store->Request(Down, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("no network: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("it failed, for now"), !Last.bSuccess && Last.bTransient);
		TestEqual(TEXT("after three attempts"), Fetcher->Times.Num(), 3);
		Store->Request(Gone, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("a missing file: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("it failed for good"), !Last.bSuccess && !Last.bTransient && Last.StatusCode == 404);
		TestEqual(TEXT("after one attempt"), Fetcher->Times.Num(), 4);
	}
	// A disk that cannot be written is not the network's failure, though the transfer ends as a dropped connection: a few tries, then it failed for good and says why.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef Ref = Fetcher->Add(TEXT("test://nodisk"), 7);
		FMantleAssetStoreSettings Settings;
		Settings.RootDir = FPaths::AutomationTransientDir() / TEXT("AssetStoreRetry") / FGuid::NewGuid().ToString();
		Settings.bAutoPump = false;
		Settings.MaxAttempts = 3;
		Settings.RetryBaseSeconds = 0.01;
		Settings.RetryMaxSeconds = 0.05;
		const TSharedRef<FMantleAssetStore> Store = FMantleAssetStore::Create(Settings, Fetcher);
		TestTrue(TEXT("the store starts"), Store->WaitUntilIdle(30.0f));
		// A file where the store's folder for downloads was: no download can be opened for writing.
		const FString PartialDir = Settings.RootDir / TEXT(".partial");
		IFileManager::Get().DeleteDirectory(*PartialDir, /*RequireExists*/ false, /*Tree*/ true);
		TestTrue(TEXT("its download folder is blocked"), FFileHelper::SaveStringToFile(TEXT("x"), *PartialDir));
		Last = FMantleAssetResult();
		Store->Request(Ref, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("no disk: the store finishes"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("it failed for good"), !Last.bSuccess && !Last.bTransient);
		TestTrue(*FString::Printf(TEXT("saying the disk is why: %s"), *Last.Error), Last.Error.Contains(TEXT("could not write")));
		TestEqual(TEXT("after three attempts"), Fetcher->Times.Num(), 3);
	}
	// One download at a time: a file waiting to be tried again lets the next one through.
	{
		const TSharedRef<FFailingFetcher> Fetcher = MakeShared<FFailingFetcher>();
		const FMantleStoredAssetRef First = Fetcher->Add(TEXT("test://first"), 5);
		const FMantleStoredAssetRef Second = Fetcher->Add(TEXT("test://second"), 6);
		Fetcher->Failing.Add(First.Url, FFailingFetcher::FFailure{ 1, false, 0, 0.0 });
		const TSharedRef<FMantleAssetStore> Store = MakeStore(Fetcher, 1.0, 5.0);
		Store->Request(First, EMantleAssetLoad::Bytes, Keep());
		Store->Request(Second, EMantleAssetLoad::Bytes, Keep());
		TestTrue(TEXT("both finish"), Store->WaitUntilIdle(30.0f));
		TestTrue(TEXT("the second did not wait for the first's retry"), Fetcher->Order == TArray<FString>({ First.Url, Second.Url, First.Url }));
		TestTrue(TEXT("both are stored"), Store->Contains(First.Hash) && Store->Contains(Second.Hash));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
