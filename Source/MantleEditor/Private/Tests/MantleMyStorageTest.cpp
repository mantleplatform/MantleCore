// Copyright Joshua Eger. All Rights Reserved.
#include "MantleApiClient.h"
#include "MantleAssetUploadQueue.h"
#include "MantleAttribution.h"
#include "MantleMyStorage.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// The My storage window's calls and wording, the names a publish sends for it, and the refusals that stop a whole upload run.
// No network and no window.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMyStorageListTest,
	"Mantle.Editor.MyStorage.List",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMyStorageListTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("the unused list"), FMantleMyStorage::MakeListPath(true, FString()), FString(TEXT("/assets/storage?show=unused&limit=500")));
	TestTrue(TEXT("a later page of all files"), FMantleMyStorage::MakeListPath(false, TEXT("a b")).EndsWith(TEXT("show=all&limit=500&after=a%20b")));

	FMantleStoragePage Page;
	const bool bRead = FMantleMyStorage::ParsePage(
		TEXT("{\"usedBytes\":53687091200,\"limitBytes\":107374182400,\"totalCount\":2,\"unusedBytes\":1288490189,\"unusedCount\":1,\"processing\":true,\"next\":\"n1\",\"assets\":[")
		TEXT("{\"id\":\"ast_u1\",\"name\":\"SM_Bench\",\"kind\":\"mesh\",\"hash\":\"sha256:1\",\"bytes\":1288490189,\"uploadedAt\":\"2026-12-01T10:00:00Z\",\"inUse\":false,\"canFree\":true,\"alsoFrees\":2,\"alsoFreesBytes\":4096},")
		TEXT("{\"id\":\"ast_u2\",\"name\":\"\",\"kind\":\"skeletal_mesh\",\"hash\":\"sha256:2\",\"bytes\":10,\"uploadedAt\":\"2026-12-02T10:00:00Z\",\"inUse\":true,\"canFree\":false,\"reason\":\"in_use\",")
		TEXT("\"usedBy\":[{\"type\":\"place\",\"id\":\"plc_1\",\"name\":\"Garage\",\"version\":\"old\"}],\"usedByCount\":3}]}"), Page);
	if (!TestTrue(TEXT("a page reads"), bRead) || !TestEqual(TEXT("with its files"), Page.Files.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("sizes over 4 GB survive"), Page.UsedBytes == 53687091200LL && Page.LimitBytes == 107374182400LL);
	TestTrue(TEXT("processing"), Page.bProcessing);
	TestEqual(TEXT("the next page"), Page.Next, FString(TEXT("n1")));
	TestEqual(TEXT("the top line"), FMantleMyStorage::UsedText(Page), FString(TEXT("50.0 GB of 100.0 GB used")));
	TestEqual(TEXT("what can go"), FMantleMyStorage::CanRemoveText(Page), FString(TEXT("1 file (1.2 GB) can be removed.")));

	const FMantleStoredFile& Bench = Page.Files[0];
	TestTrue(TEXT("the bench can go"), Bench.bCanFree && Bench.UploadedAt.GetMonth() == 12);
	TestEqual(TEXT("by its name"), FMantleMyStorage::NameText(Bench), FString(TEXT("SM_Bench")));
	TestEqual(TEXT("with what was made from it"), FMantleMyStorage::AlsoFreesText(Bench), FString(TEXT("Also removes 2 files made from it (4 KB)")));
	const FMantleStoredFile& Used = Page.Files[1];
	TestTrue(TEXT("a file with no name shows its kind"), FMantleMyStorage::NameText(Used).StartsWith(TEXT("Skeletal mesh from ")));
	TestEqual(TEXT("and why it stays"), FMantleMyStorage::KeptText(Used.Reason, Used.UsedBy, Used.UsedByCount), FString(TEXT("Kept: used by Garage (old version) and 2 more.")));

	TestTrue(TEXT("the last page has no next"), FMantleMyStorage::ParsePage(TEXT("{\"usedBytes\":0,\"limitBytes\":1,\"assets\":[],\"next\":null}"), Page) && Page.Next.IsEmpty());
	TestEqual(TEXT("nothing to remove"), FMantleMyStorage::CanRemoveText(Page), FString(TEXT("There is nothing to remove.")));
	TestFalse(TEXT("another answer is refused"), FMantleMyStorage::ParsePage(TEXT("{\"code\":\"server_error\"}"), Page));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMyStorageFreeTest,
	"Mantle.Editor.MyStorage.Free",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMyStorageFreeTest::RunTest(const FString& Parameters)
{
	TArray<FString> Ids;
	for (int32 Index = 0; Index < FMantleMyStorage::MaxFreeIds + 1; ++Index)
	{
		Ids.Add(FString::Printf(TEXT("ast_u%d"), Index));
	}
	const TArray<FString> Bodies = FMantleMyStorage::MakeFreeBodies(Ids);
	TestEqual(TEXT("a thousand and one files go in two calls"), Bodies.Num(), 2);
	TestEqual(TEXT("the last call holds the one left"), Bodies.Last(), FString(TEXT("{\"ids\":[\"ast_u1000\"]}")));
	TestEqual(TEXT("no files, no call"), FMantleMyStorage::MakeFreeBodies({}).Num(), 0);

	TestEqual(TEXT("the question"), FMantleMyStorage::ConfirmTitle(12, 1288490189), FString(TEXT("Remove 12 files (1.2 GB)?")));
	TestFalse(TEXT("says nothing of files made from them"), FMantleMyStorage::ConfirmBody(false).Contains(TEXT("made from them")));
	TestTrue(TEXT("unless some go too"), FMantleMyStorage::ConfirmBody(true).Contains(TEXT("Files made from them will be removed too.")));

	FMantleStorageFreeAnswer Answer;
	if (!TestTrue(TEXT("an answer reads"), FMantleMyStorage::ParseFreeAnswer(
		TEXT("{\"results\":[{\"id\":\"a\",\"freed\":true},{\"id\":\"b\",\"freed\":false,\"reason\":\"recent\"},{\"id\":\"c\",\"freed\":false,\"reason\":\"not_yours\"}],")
		TEXT("\"alsoFreed\":[\"d\"],\"freedCount\":2,\"freedBytes\":2097152,\"usedBytes\":5}"), Answer)))
	{
		return false;
	}
	TMap<FString, FString> Names;
	Names.Add(TEXT("b"), TEXT("SM_New"));
	TestEqual(TEXT("one already gone is not counted as kept"), FMantleMyStorage::DoneText(Answer, Names),
		FString(TEXT("Removed 2 files. Freed 2.0 MB.\n1 file was kept.\nSM_New: Kept: uploaded in the last 7 days.")));
	TestFalse(TEXT("another answer is refused"), FMantleMyStorage::ParseFreeAnswer(TEXT("{}"), Answer));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleMyStorageNamesTest,
	"Mantle.Editor.MyStorage.PublishSendsNames",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleMyStorageNamesTest::RunTest(const FString& Parameters)
{
	TMap<FString, FString> Names;
	Names.Add(TEXT("ast_u1"), TEXT("SM_Bench"));
	const TArray<TPair<FString, FString>> Entries = { { TEXT("ast_u1"), FString() }, { TEXT("ast_u2"), TEXT("Someone") } };
	TestEqual(TEXT("a file with a name carries it, one without leaves it out"), FMantleAttribution::MakeRequestBody(Entries, Names),
		FString(TEXT("{\"attributions\":[{\"id\":\"ast_u1\",\"attribution\":\"\",\"name\":\"SM_Bench\"},{\"id\":\"ast_u2\",\"attribution\":\"Someone\"}]}")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleUploadQueueAccountRefusalsTest,
	"Mantle.Editor.UploadQueue.AccountRefusalsStopTheRun",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleUploadQueueAccountRefusalsTest::RunTest(const FString& Parameters)
{
	FMantleApiResult Refused;
	Refused.StatusCode = 403;
	Refused.Message = TEXT("Your Mantle account is suspended until 2026-12-29 14:05 UTC. Reason: Spam.");
	for (const TCHAR* Code : { TEXT("account_suspended"), TEXT("storage_full") })
	{
		Refused.Code = Code;
		TestTrue(*FString::Printf(TEXT("%s stops the run"), Code), FMantleAssetUploadQueue::IsRunLevelFailure(Refused));
		TestEqual(*FString::Printf(TEXT("%s shows Mantle's words as they are"), Code), FMantleAssetUploadQueue::DescribeRunFailure(Refused, TEXT("sending 'x'")), Refused.Message);
	}
	Refused.Code = TEXT("claim_taken_down");
	TestFalse(TEXT("another 403 is that file's alone"), FMantleAssetUploadQueue::IsRunLevelFailure(Refused));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
