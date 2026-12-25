// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAssetStore.h"

#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

// Renaming a download into place can take a second or more on Windows. The game thread's pump must not wait for it.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleAssetStoreRenameTestPrivate
{
	/** Every url is 100 bytes of the fill it was added with, answered at once. */
	class FInstantFetcher final : public IMantleAssetFetcher
	{
	public:
		TMap<FString, TArray<uint8>> Files;

		virtual void Fetch(const FString& Url, const TSharedRef<FArchive>& Sink, TFunction<void(const FMantleAssetFetchResult&)> OnDone) override
		{
			TArray<uint8>& Bytes = Files.FindChecked(Url);
			Sink->Serialize(Bytes.GetData(), Bytes.Num());
			FMantleAssetFetchResult Result;
			Result.bConnected = true;
			Result.StatusCode = 200;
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

	/** A worker waits here until the test opens it, or for five seconds, so a test that goes wrong still ends. */
	struct FGate
	{
		std::atomic<bool> bReached{false};
		std::atomic<bool> bOpen{false};

		void Hold()
		{
			bReached = true;
			const double Deadline = FPlatformTime::Seconds() + 5.0;
			while (!bOpen && FPlatformTime::Seconds() < Deadline)
			{
				FPlatformProcess::Sleep(0.001f);
			}
		}
	};

	bool WaitFor(TFunctionRef<bool()> Done)
	{
		const double Deadline = FPlatformTime::Seconds() + 30.0;
		while (!Done() && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.001f);
		}
		return Done();
	}

	FMantleAssetStoreSettings MakeSettings()
	{
		FMantleAssetStoreSettings Settings;
		Settings.RootDir = FPaths::AutomationTransientDir() / TEXT("AssetStoreRename") / FGuid::NewGuid().ToString();
		Settings.bAutoPump = false;
		return Settings;
	}

	bool Queued(const TSharedRef<FMantleAssetStore>& Store)
	{
		int32 Active = 0;
		int32 Waiting = 0;
		Store->GetDownloadCounts(Active, Waiting);
		return Waiting == 1;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAssetStorePumpDuringRenameTest,
	"Mantle.Runtime.AssetStore.PumpDuringARename",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAssetStorePumpDuringRenameTest::RunTest(const FString& Parameters)
{
	using namespace MantleAssetStoreRenameTestPrivate;

	const TSharedRef<FInstantFetcher> Fetcher = MakeShared<FInstantFetcher>();
	const FMantleStoredAssetRef Ref = Fetcher->Add(TEXT("test://held"), 1);
	const TSharedRef<FGate> Gate = MakeShared<FGate>();
	FMantleAssetStoreSettings Settings = MakeSettings();
	Settings.BeforeRenameForTests = [Gate](const FMantleContentHash&) { Gate->Hold(); };
	const TSharedRef<FMantleAssetStore> Store = FMantleAssetStore::Create(Settings, Fetcher);

	Store->Request(Ref, EMantleAssetLoad::PathOnly, FMantleAssetDone());
	if (!TestTrue(TEXT("the download is in the line"), WaitFor([&Store]() { return Queued(Store); })))
	{
		return false;
	}
	Store->Pump();
	if (!TestTrue(TEXT("its rename has started"), WaitFor([&Gate]() { return Gate->bReached.load(); })))
	{
		return false;
	}

	const double Before = FPlatformTime::Seconds();
	Store->Pump();
	const double Took = FPlatformTime::Seconds() - Before;
	TestTrue(*FString::Printf(TEXT("the pump returned at once (%.3f s)"), Took), Took < 1.0);

	Gate->bOpen = true;
	TestTrue(TEXT("finishes"), Store->WaitUntilIdle(30.0f));
	TestTrue(TEXT("stored"), Store->Contains(Ref.Hash));
	TestTrue(TEXT("on disk"), FPlatformFileManager::Get().GetPlatformFile().FileExists(*Store->PathFor(Ref.Hash)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
