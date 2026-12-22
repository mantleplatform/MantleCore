// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAssetStore.h"

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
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
				Result.bConnected = Failure->bConnected;
				Result.StatusCode = Failure->StatusCode;
				Result.RetryAfterSeconds = Failure->RetryAfterSeconds;
			}
			else
			{
				TArray<uint8>& Bytes = Files.FindChecked(Url);
				Sink->Serialize(Bytes.GetData(), Bytes.Num());
				Result.bConnected = true;
				Result.StatusCode = 200;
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
