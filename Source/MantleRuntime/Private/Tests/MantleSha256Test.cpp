// Copyright Joshua Eger. All Rights Reserved.
#include "MantleSha256.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// Uploads are named by this hash and the backend works it out again from the bytes, so it must be exactly SHA-256. The expected values are
// Python's hashlib. The lengths are the ones where the last block changes shape: 55 and 56, 63 to 65, 119 and 120.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleSha256Test,
	"Mantle.Assets.Sha256.KnownAnswers",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleSha256Test::RunTest(const FString& Parameters)
{
	struct FKnown
	{
		int32 Length;
		const TCHAR* Hex;
	};
	// Of the bytes 0, 1, 2, ... counting round at 251.
	const FKnown Known[] = {
		{0, TEXT("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")},
		{1, TEXT("6e340b9cffb37a989ca544e6bb780a2c78901d3fb33738768511a30617afa01d")},
		{55, TEXT("463eb28e72f82e0a96c0a4cc53690c571281131f672aa229e0d45ae59b598b59")},
		{56, TEXT("da2ae4d6b36748f2a318f23e7ab1dfdf45acdc9d049bd80e59de82a60895f562")},
		{63, TEXT("29af2686fd53374a36b0846694cc342177e428d1647515f078784d69cdb9e488")},
		{64, TEXT("fdeab9acf3710362bd2658cdc9a29e8f9c757fcf9811603a8c447cd1d9151108")},
		{65, TEXT("4bfd2c8b6f1eec7a2afeb48b934ee4b2694182027e6d0fc075074f2fabb31781")},
		{119, TEXT("da18797ed7c3a777f0847f429724a2d8cd5138e6ed2895c3fa1a6d39d18f7ec6")},
		{120, TEXT("f52b23db1fbb6ded89ef42a23ce0c8922c45f25c50b568a93bf1c075420bbb7c")},
		{128, TEXT("471fb943aa23c511f6f72f8d1652d9c880cfa392ad80503120547703e56a2be5")},
		{1000, TEXT("4e4c294b331f7a2099a379bec34b9f9fc03dc46ab465d998f4d683da53487e6d")},
	};
	for (const FKnown& Case : Known)
	{
		TArray<uint8> Bytes;
		for (int32 Index = 0; Index < Case.Length; ++Index)
		{
			Bytes.Add(static_cast<uint8>(Index % 251));
		}
		TestTrue(*FString::Printf(TEXT("%d bytes"), Case.Length), FMantleSha256::HexDigest(Bytes).Equals(Case.Hex, ESearchCase::CaseSensitive));
	}
	const uint8 Abc[] = {'a', 'b', 'c'};
	TestTrue(TEXT("the form the API takes"), FMantleSha256::AssetHash(MakeArrayView(Abc)).Equals(
		TEXT("sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), ESearchCase::CaseSensitive));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
