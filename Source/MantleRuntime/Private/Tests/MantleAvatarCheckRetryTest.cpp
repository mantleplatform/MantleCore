// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarCheck.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "MantleApiClient.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// The server's avatar check while the backend is failing: the request is sent again after a wait, a backend that comes back is
// believed, one that does not lets the waiting callers go without an answer, and those items are asked about again later.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleAvatarCheckRetryTestPrivate
{
	const TCHAR* const RetryItem = TEXT("itm_u0123456789abcdef0123456789abcdef");

	/** The backend in the test's hands: requests wait here until Answer, as they would on the network. Puts everything back at the end. */
	struct FHeldBackend
	{
		struct FRequest
		{
			FString Body;
			FMantleApiCallback OnDone;
		};
		TArray<FRequest> Requests;

		FHeldBackend()
		{
			FMantleAvatarCheck::Get().ResetForTesting();
			// A send another test left scheduled runs now, with nothing to send.
			Wait(2.1f);
			FMantleApiClient::ServerTokenRequestForTesting = [this](const FString& Path, const FString& Body, FMantleApiCallback OnDone)
			{
				if (Path == TEXT("/server/avatar/check"))
				{
					Requests.Add({ Body, OnDone });
				}
			};
		}

		~FHeldBackend()
		{
			FMantleApiClient::ServerTokenRequestForTesting = nullptr;
			FMantleAvatarCheck::Get().ResetForTesting();
		}

		static void Wait(const float Seconds)
		{
			FTSTicker::GetCoreTicker().Tick(Seconds);
		}

		void Answer(const int32 Request, const int32 Status, const FString& Body)
		{
			FMantleApiResult Result;
			Result.bSuccess = Status == 200;
			Result.StatusCode = Status;
			Result.Body = Body;
			Result.Message = Status == 200 ? FString() : FString(TEXT("down"));
			// A copy: the answer may send another request, which moves the array.
			const FMantleApiCallback OnDone = Requests[Request].OnDone;
			OnDone.ExecuteIfBound(Result);
		}
	};

	FString Allowed()
	{
		return FString::Printf(TEXT("{\"allowed\":true,\"item\":\"%s\",\"version\":3,\"kind\":\"avatarItem\",\"slot\":\"hat\"}"), RetryItem);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleAvatarCheckBackendDownTest,
	"Mantle.Runtime.AvatarCheck.RetriesWhileTheBackendIsDown",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleAvatarCheckBackendDownTest::RunTest(const FString& Parameters)
{
	using namespace MantleAvatarCheckRetryTestPrivate;

	FMantleAvatarCheck& Check = FMantleAvatarCheck::Get();
	AddExpectedError(TEXT("MANTLE_AVATAR_CHECK failed"), EAutomationExpectedErrorFlags::Contains, 0);

	// Fails, answers nonsense, then comes back: the callers wait through it and get the real answer.
	{
		FHeldBackend Backend;
		int32 First = 0;
		int32 Second = 0;
		Check.Ask({ TEXT("Hat") }, [&First]() { ++First; });
		Check.Ask({ TEXT("Hat"), TEXT("hat") }, [&Second]() { ++Second; });
		Backend.Wait(0.016f);
		if (!TestEqual(TEXT("two asks in one frame are one request"), Backend.Requests.Num(), 1))
		{
			return false;
		}
		TestEqual(TEXT("which names each item once"), Backend.Requests[0].Body, FString(TEXT("{\"items\":[{\"name\":\"Hat\"},{\"name\":\"hat\"}]}")));

		Backend.Answer(0, 503, FString());
		TestTrue(TEXT("a failure is not an answer: both still wait"), First == 0 && Second == 0 && !Check.IsSettled(TEXT("Hat")));
		Backend.Wait(1.0f);
		TestEqual(TEXT("not sent again at once"), Backend.Requests.Num(), 1);
		Backend.Wait(1.1f);
		if (!TestEqual(TEXT("sent again after the wait"), Backend.Requests.Num(), 2))
		{
			return false;
		}
		TestEqual(TEXT("for the same items"), Backend.Requests[1].Body, Backend.Requests[0].Body);

		Backend.Answer(1, 200, TEXT("{\"results\":[]}"));
		TestTrue(TEXT("an answer that does not match the question is a failure too"), First == 0 && Second == 0);
		Backend.Wait(2.1f);
		if (!TestEqual(TEXT("and is asked again"), Backend.Requests.Num(), 3))
		{
			return false;
		}
		Backend.Answer(2, 200, FString::Printf(TEXT("{\"results\":[%s,{\"allowed\":false}]}"), *Allowed()));
		TestTrue(TEXT("back up: each caller is told once"), First == 1 && Second == 1);
		const FMantleAvatarCheckEntry* Hat = Check.Find(TEXT("Hat"));
		TestTrue(TEXT("the allowed item is known"), Hat && Hat->bAllowed && Hat->Item == RetryItem && Hat->Version == 3);
		const FMantleAvatarCheckEntry* Lower = Check.Find(TEXT("hat"));
		TestTrue(TEXT("the other spelling is the refused one"), Lower && !Lower->bAllowed);
		Check.Ask({ TEXT("Hat") }, [&First]() { ++First; });
		Backend.Wait(2.1f);
		TestTrue(TEXT("a known item is not asked about again"), First == 2 && Backend.Requests.Num() == 3);
	}

	// Stays down: three tries, then the callers go on without an answer. Later the item gets three fresh tries.
	{
		FHeldBackend Backend;
		int32 Done = 0;
		Check.Ask({ TEXT("Boots") }, [&Done]() { ++Done; });
		for (int32 Try = 0; Try < 3; ++Try)
		{
			TestEqual(TEXT("still waiting before the last try fails"), Done, 0);
			Backend.Wait(Try == 0 ? 0.016f : 2.1f);
			if (!TestEqual(TEXT("one request a try"), Backend.Requests.Num(), Try + 1))
			{
				return false;
			}
			Backend.Answer(Try, 503, FString());
		}
		TestEqual(TEXT("given up: the caller goes on"), Done, 1);
		TestNull(TEXT("with no answer, not a refusal"), Check.Find(TEXT("Boots")));
		Backend.Wait(2.1f);
		TestEqual(TEXT("and no fourth try"), Backend.Requests.Num(), 3);
		Check.Ask({ TEXT("Boots") }, [&Done]() { ++Done; });
		TestEqual(TEXT("asked again right away: no wait for a backend that is down"), Done, 2);

		Check.ForgetOldGiveUps(FPlatformTime::Seconds() + FMantleAvatarCheck::RetryAfterSeconds + 1.0);
		Check.Ask({ TEXT("Boots") }, [&Done]() { ++Done; });
		Backend.Wait(0.016f);
		if (!TestEqual(TEXT("later it is asked about again"), Backend.Requests.Num(), 4))
		{
			return false;
		}
		Backend.Answer(3, 503, FString());
		TestEqual(TEXT("one failure does not use up the new tries"), Done, 2);
		Backend.Wait(2.1f);
		if (!TestEqual(TEXT("it is retried"), Backend.Requests.Num(), 5))
		{
			return false;
		}
		Backend.Answer(4, 200, FString::Printf(TEXT("{\"results\":[%s]}"), *Allowed()));
		TestEqual(TEXT("and answered"), Done, 3);
		const FMantleAvatarCheckEntry* Boots = Check.Find(TEXT("Boots"));
		TestTrue(TEXT("allowed after all"), Boots && Boots->bAllowed);
	}

	// A player's own check is not retried or remembered: a failure is told as one, and the next look asks afresh.
	{
		FHeldBackend Backend;
		int32 Failures = 0;
		int32 Answers = 0;
		const auto OnDone = [&Failures, &Answers](const TArray<FMantleAvatarCheckEntry>* Entries) { Entries ? ++Answers : ++Failures; };
		FMantleAvatarCheck::AskForPlayer(TEXT("usr_one"), { TEXT("Hat") }, OnDone);
		if (!TestEqual(TEXT("a player's check goes out at once"), Backend.Requests.Num(), 1))
		{
			return false;
		}
		Backend.Answer(0, 503, FString());
		TestTrue(TEXT("its failure is told"), Failures == 1 && Answers == 0);
		FMantleAvatarCheck::AskForPlayer(TEXT("usr_one"), { TEXT("Hat") }, OnDone);
		if (!TestEqual(TEXT("the next one asks again"), Backend.Requests.Num(), 2))
		{
			return false;
		}
		Backend.Answer(1, 200, FString::Printf(TEXT("{\"results\":[%s]}"), *Allowed()));
		TestTrue(TEXT("and is answered"), Failures == 1 && Answers == 1);
		TestNull(TEXT("what one player may wear is not the place's answer"), Check.Find(TEXT("Hat")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
