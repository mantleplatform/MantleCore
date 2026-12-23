// Copyright Joshua Eger. All Rights Reserved.
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MantleApiClient.h"
#include "MantleAssetStore.h"
#include "MantleCellLoader.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceAssetsCoverage.h"
#include "MantlePlaceParser.h"
#include "MantleTestMesh.h"
#include "Engine/StaticMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

// Server plan step 2 (faster ready): a dedicated server fetches and cooks every mesh the place's manifest lists while its cells are read
// (FMantlePlaceAssets::PrepareManifestMeshes), and the place's own set, started once the cells are in, finds those meshes built instead
// of downloading, reading and cooking them again. Also the cell loader's in-flight limits from the game ini ([Mantle.CellLoader]).

// Named, not anonymous: this module builds as a unity build.
namespace MantlePlaceAssetsManifestMeshesTestPrivate
{
	const TCHAR* const UsedMesh = TEXT("ast_u00000000000000000000000000000e01");
	const TCHAR* const SpareMesh = TEXT("ast_u00000000000000000000000000000e02");
	const TCHAR* const SomeMaterial = TEXT("ast_u00000000000000000000000000000e03");

	/** The fake API: resolves the two meshes with the cooked hash of their bytes, writes down every id it is asked about. */
	class FMeshResolver : public IMantleAssetResolver
	{
	public:
		TMap<FString, TArray<uint8>> Meshes;
		TArray<FString> Asked;

		virtual void Resolve(const TArray<FString>& Ids, TFunction<void(const FMantleAssetResolveResult&)> OnDone) override
		{
			Asked.Append(Ids);
			FMantleAssetResolveResult Result;
			Result.bSuccess = true;
			for (const FString& Id : Ids)
			{
				const TArray<uint8>* Bytes = Meshes.Find(Id);
				if (!Bytes)
				{
					Result.Missing.Add(Id);
					continue;
				}
				FMantleUploadedAsset Asset;
				Asset.Id = Id;
				Asset.Hash = FString(TEXT("sha256:")) + FString::ChrN(64, TEXT('e'));
				Asset.Kind = TEXT("mesh");
				Asset.Status = TEXT("approved");
				Asset.CookState = TEXT("passed");
				Asset.ModerationState = TEXT("passed");
				Asset.Url = TEXT("test://") + Id;
				Asset.CookedHash = FMantleContentHash::OfBytes(*Bytes).ToString();
				Asset.CookedBytes = Bytes->Num();
				Result.Assets.Add(Asset);
			}
			OnDone(Result);
		}
	};

	/** The fake transport: serves the resolver's meshes by url and counts the downloads. */
	class FCountingFetcher : public IMantleAssetFetcher
	{
	public:
		TSharedPtr<FMeshResolver> Source;
		int32 Downloads = 0;
		/** The connection drops this many downloads first; how many it has dropped. */
		int32 DropFirst = 0;
		int32 Drops = 0;

		virtual void Fetch(const FString& Url, const TSharedRef<FArchive>& Sink, TFunction<void(const FMantleAssetFetchResult&)> OnDone) override
		{
			FMantleAssetFetchResult Result;
			Result.bConnected = true;
			Result.StatusCode = 404;
			if (Drops < DropFirst)
			{
				++Drops;
				Result.bConnected = false;
				Result.StatusCode = 0;
			}
			else if (const TArray<uint8>* Bytes = Source->Meshes.Find(Url.RightChop(7)))
			{
				++Downloads;
				Sink->Serialize(const_cast<uint8*>(Bytes->GetData()), Bytes->Num());
				Result.StatusCode = 200;
			}
			OnDone(Result);
		}
	};

	/** A root with a manifest of two meshes and a material: one entity uses the first mesh (with collision); the second is only listed. */
	FMantlePlace MakeRoot()
	{
		const FString Hash = FString(TEXT("sha256:")) + FString::ChrN(64, TEXT('e'));
		const FString Json = FString::Printf(
			TEXT("{\"schemaVersion\":1,\"placeId\":\"plc_earlymesh01\",\"revision\":{\"number\":1,\"state\":\"draft\"},"
				 "\"metadata\":{\"name\":\"Early Meshes\",\"authorId\":\"usr_4b1d\"},\"settings\":{},\"assets\":["
				 "{\"id\":\"%s\",\"kind\":\"StaticMesh\",\"hash\":\"%s\",\"bytes\":100},"
				 "{\"id\":\"%s\",\"kind\":\"StaticMesh\",\"hash\":\"%s\",\"bytes\":100},"
				 "{\"id\":\"%s\",\"kind\":\"Material\",\"hash\":\"%s\",\"bytes\":10}],"
				 "\"entities\":[{\"id\":\"ent_used\",\"type\":\"StaticMesh\",\"parent\":null,"
				 "\"transform\":{\"location\":[0,0,0],\"rotation\":[0,0,0],\"scale\":[1,1,1]},\"properties\":{\"mesh\":\"%s\"}}]}"),
			UsedMesh, *Hash, SpareMesh, *Hash, SomeMaterial, *Hash, UsedMesh);
		const FMantleParseResult Parsed = FMantlePlaceParser::ParseFromString(Json);
		check(Parsed.bSuccess);
		return Parsed.Place;
	}

	/** A dedicated server's settings (meshes only, for collision) on a store of its own, pumped by hand. */
	FMantlePlaceAssetSettings ServerSettings(const TSharedRef<FMeshResolver>& Resolver, const TSharedRef<FCountingFetcher>& Fetcher, const FString& StoreName)
	{
		FMantleAssetStoreSettings StoreSettings;
		StoreSettings.RootDir = FPaths::AutomationTransientDir() / StoreName;
		StoreSettings.MaxAttempts = 1;
		FMantlePlaceAssetSettings Settings;
		Settings.bAutoPump = false;
		Settings.bRenderAssets = false;
		Settings.bLoadNanite = false;
		Settings.bAsyncCollisionCook = false;
		Settings.Resolver = Resolver;
		Settings.Store = FMantleAssetStore::Create(StoreSettings, Fetcher);
		return Settings;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceAssetsManifestMeshesTest,
	"Mantle.Runtime.PlaceAssets.ManifestMeshesEarly",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceAssetsManifestMeshesTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlaceAssetsManifestMeshesTestPrivate;
	const FString Run = FGuid::NewGuid().ToString();
	const FMantlePlace Root = MakeRoot();

	// Boxes of sizes unique to this run, so no set from an earlier run (or another test) has built the same bytes.
	const float Size = 40.0f + static_cast<float>(GetTypeHash(Run) % 1000) / 100.0f;
	const TSharedRef<FMeshResolver> Resolver = MakeShared<FMeshResolver>();
	Resolver->Meshes.Add(UsedMesh, MantleTestMesh::PackBox(Size));
	Resolver->Meshes.Add(SpareMesh, MantleTestMesh::PackBox(Size + 20.0f));

	// The early set: every mesh in the manifest, the one no entity uses too, and nothing that is not a mesh.
	const TSharedRef<FCountingFetcher> EarlyFetcher = MakeShared<FCountingFetcher>();
	EarlyFetcher->Source = Resolver;
	const TSharedRef<FMantlePlaceAssets> Early = FMantlePlaceAssets::PrepareManifestMeshes(Root,
		ServerSettings(Resolver, EarlyFetcher, TEXT("ManifestMeshesEarly") / Run / TEXT("Early")), FMantlePlaceAssetsDone());
	TestTrue(TEXT("the early set completes"), Early->WaitUntilComplete(60.0f));
	TestTrue(*FString::Printf(TEXT("the early set built everything: %s"), *Early->GetResult().ErrorSummary()), Early->GetResult().bSuccess);
	TestEqual(TEXT("it built both meshes, the unused one too"), Early->GetResult().Meshes, 2);
	TestEqual(TEXT("it downloaded both"), EarlyFetcher->Downloads, 2);
	TestFalse(TEXT("it never asked about the material (a server builds none)"), Resolver->Asked.Contains(FString(SomeMaterial)));

	// The place's own set, started once the early one is done, on an empty store of its own: the mesh an entity uses is reused, not downloaded.
	Resolver->Asked.Reset();
	const TSharedRef<FCountingFetcher> PlaceFetcher = MakeShared<FCountingFetcher>();
	PlaceFetcher->Source = Resolver;
	const TSharedRef<FMantlePlaceAssets> Place = FMantlePlaceAssets::Prepare(Root,
		ServerSettings(Resolver, PlaceFetcher, TEXT("ManifestMeshesEarly") / Run / TEXT("Place")), FMantlePlaceAssetsDone());
	TestTrue(TEXT("the place's set completes"), Place->WaitUntilComplete(60.0f));
	TestTrue(*FString::Printf(TEXT("the place's set has its mesh: %s"), *Place->GetResult().ErrorSummary()), Place->GetResult().bSuccess);
	TestTrue(TEXT("it asked about the mesh its entity uses"), Resolver->Asked.Contains(FString(UsedMesh)));
	TestEqual(TEXT("and downloaded nothing: the early set had built it"), PlaceFetcher->Downloads, 0);
	FString Error;
	TestNotNull(*FString::Printf(TEXT("the mesh is live: %s"), *Error), FMantlePlaceAssets::FindLiveMesh(UsedMesh, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCellLoaderSettingsFromIniTest,
	"Mantle.Runtime.Place.Cells.LoaderSettingsFromIni",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCellLoaderSettingsFromIniTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("config"), GConfig))
	{
		return false;
	}
	const TCHAR* Section = TEXT("Mantle.CellLoader");
	const TCHAR* Keys[] = { TEXT("MaxConcurrentResolves"), TEXT("MaxOutstandingFetches"), TEXT("MaxConcurrentDecodes"), TEXT("MaxPendingMB") };
	// What the game ini has now, put back at the end.
	TMap<FString, FString> Before;
	for (const TCHAR* Key : Keys)
	{
		FString Value;
		if (GConfig->GetString(Section, Key, Value, GGameIni))
		{
			Before.Add(Key, Value);
		}
	}
	ON_SCOPE_EXIT
	{
		for (const TCHAR* Key : Keys)
		{
			if (const FString* Value = Before.Find(Key))
			{
				GConfig->SetString(Section, Key, **Value, GGameIni);
			}
			else
			{
				GConfig->RemoveKey(Section, Key, GGameIni);
			}
		}
	};

	FMantlePlaceAssetSettings Assets;
	Assets.MaxResolveAttempts = 5;
	Assets.bAutoPump = false;

	GConfig->SetInt(Section, TEXT("MaxConcurrentResolves"), 7, GGameIni);
	GConfig->SetInt(Section, TEXT("MaxOutstandingFetches"), 33, GGameIni);
	GConfig->SetInt(Section, TEXT("MaxConcurrentDecodes"), 3, GGameIni);
	GConfig->SetInt(Section, TEXT("MaxPendingMB"), 64, GGameIni);
	const FMantleCellLoaderSettings Set = FMantleCellLoaderSettings::ForThisProcess(Assets);
	TestEqual(TEXT("resolves from the ini"), Set.MaxConcurrentResolves, 7);
	TestEqual(TEXT("fetches from the ini"), Set.MaxOutstandingFetches, 33);
	TestEqual(TEXT("reads from the ini"), Set.MaxConcurrentDecodes, 3);
	TestEqual(TEXT("pending bytes from the ini"), Set.MaxPendingBytes, static_cast<int64>(64) * 1024 * 1024);
	TestEqual(TEXT("the asset settings still give the resolve attempts"), Set.MaxResolveAttempts, 5);
	TestFalse(TEXT("and the pumping"), Set.bAutoPump);

	// Nothing set, or nothing above 0: the code's own limits (what FromAssetSettings gives).
	for (const TCHAR* Key : Keys)
	{
		GConfig->RemoveKey(Section, Key, GGameIni);
	}
	GConfig->SetInt(Section, TEXT("MaxConcurrentDecodes"), 0, GGameIni);
	const FMantleCellLoaderSettings Plain = FMantleCellLoaderSettings::FromAssetSettings(Assets);
	const FMantleCellLoaderSettings Unset = FMantleCellLoaderSettings::ForThisProcess(Assets);
	TestEqual(TEXT("unset resolves are the code's"), Unset.MaxConcurrentResolves, Plain.MaxConcurrentResolves);
	TestEqual(TEXT("unset fetches are the code's"), Unset.MaxOutstandingFetches, Plain.MaxOutstandingFetches);
	TestEqual(TEXT("a read limit of 0 is ignored"), Unset.MaxConcurrentDecodes, Plain.MaxConcurrentDecodes);
	TestEqual(TEXT("unset pending bytes are the code's"), Unset.MaxPendingBytes, Plain.MaxPendingBytes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceAssetsRetryTest,
	"Mantle.Runtime.PlaceAssets.NetworkRetry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceAssetsRetryTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlaceAssetsManifestMeshesTestPrivate;
	const FString Run = FGuid::NewGuid().ToString();
	const float Size = 70.0f + static_cast<float>(GetTypeHash(Run) % 1000) / 100.0f;
	const TSharedRef<FMeshResolver> Resolver = MakeShared<FMeshResolver>();
	Resolver->Meshes.Add(UsedMesh, MantleTestMesh::PackBox(Size));

	// The connection drops the mesh's first download, and the store gives up on it (one attempt): the place asks again after a wait instead of going without the mesh.
	const TSharedRef<FCountingFetcher> Fetcher = MakeShared<FCountingFetcher>();
	Fetcher->Source = Resolver;
	Fetcher->DropFirst = 1;
	const double Started = FPlatformTime::Seconds();
	const TSharedRef<FMantlePlaceAssets> Place = FMantlePlaceAssets::Prepare(MakeRoot(),
		ServerSettings(Resolver, Fetcher, TEXT("NetworkRetry") / Run / TEXT("Back")), FMantlePlaceAssetsDone());
	TestTrue(TEXT("the set completes"), Place->WaitUntilComplete(60.0f));
	TestTrue(*FString::Printf(TEXT("with its mesh: %s"), *Place->GetResult().ErrorSummary()), Place->GetResult().bSuccess);
	TestEqual(TEXT("downloaded once the connection was back"), Fetcher->Downloads, 1);
	TestTrue(TEXT("after a wait"), FPlatformTime::Seconds() - Started >= 1.9);

	// A connection that stays down fails the asset in the end: a join does not wait for ever. It says so in two error lines, once each (none are expected before this point).
	AddExpectedError(TEXT("MANTLE_PLACE_ASSETS FAIL mesh"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("MANTLE_PLACE_ASSETS READY with 1 failed"), EAutomationExpectedErrorFlags::Contains, 1);
	Resolver->Meshes[UsedMesh] = MantleTestMesh::PackBox(Size + 20.0f);
	const TSharedRef<FCountingFetcher> Down = MakeShared<FCountingFetcher>();
	Down->Source = Resolver;
	Down->DropFirst = MAX_int32;
	FMantlePlaceAssetSettings Settings = ServerSettings(Resolver, Down, TEXT("NetworkRetry") / Run / TEXT("Down"));
	Settings.MaxNetworkRetries = 1;
	const TSharedRef<FMantlePlaceAssets> Failing = FMantlePlaceAssets::Prepare(MakeRoot(), Settings, FMantlePlaceAssetsDone());
	TestTrue(TEXT("the set still completes"), Failing->WaitUntilComplete(60.0f));
	TestFalse(TEXT("without its mesh"), Failing->GetResult().bSuccess);
	TestEqual(TEXT("after the first try and one more"), Down->Drops, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceAssetsOldMeshFormatTest,
	"Mantle.Runtime.PlaceAssets.OldMeshFormatRefused",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceAssetsOldMeshFormatTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlaceAssetsManifestMeshesTestPrivate;
	const FString Run = FGuid::NewGuid().ToString();
	const TSharedRef<FMeshResolver> Resolver = MakeShared<FMeshResolver>();
	Resolver->Meshes.Add(UsedMesh, MantleTestMesh::MakeMrm1File());
	const TSharedRef<FCountingFetcher> Fetcher = MakeShared<FCountingFetcher>();
	Fetcher->Source = Resolver;

	// A whole file of the first cooked format (MRM1): the mesh fails with a reason, and the place still finishes loading.
	AddExpectedError(TEXT("MANTLE_PLACE_ASSETS FAIL mesh"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("MANTLE_PLACE_ASSETS READY with 1 failed"), EAutomationExpectedErrorFlags::Contains, 1);
	const TSharedRef<FMantlePlaceAssets> Place = FMantlePlaceAssets::Prepare(MakeRoot(),
		ServerSettings(Resolver, Fetcher, TEXT("OldMeshFormat") / Run), FMantlePlaceAssetsDone());
	TestTrue(TEXT("the set completes"), Place->WaitUntilComplete(60.0f));
	TestFalse(TEXT("without its mesh"), Place->GetResult().bSuccess);
	const FString Summary = Place->GetResult().ErrorSummary();
	TestTrue(*FString::Printf(TEXT("and says to publish it again: %s"), *Summary), Summary.Contains(TEXT("published again")));
	FString Error;
	TestNull(TEXT("no mesh is live"), FMantlePlaceAssets::FindLiveMesh(UsedMesh, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceAssetsUseWalkTest,
	"Mantle.Runtime.PlaceAssets.UsesOneWalk",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceAssetsUseWalkTest::RunTest(const FString& Parameters)
{
	const FString ScatterMesh = TEXT("ast_u00000000000000000000000000000f01");
	const FString LayerMaterial = TEXT("ast_u00000000000000000000000000000f02");
	const FString GrassMesh = TEXT("ast_u00000000000000000000000000000f03");
	const FString Clip = TEXT("ast_u00000000000000000000000000000f04");
	const FString Heightfield = TEXT("ast_u00000000000000000000000000000f05");

	FMantlePlace Animated;
	{
		FMantleEntity& Entity = Animated.Entities.AddDefaulted_GetRef();
		FMantleSkeletalMeshProps Skeletal;
		Skeletal.Clip = Clip;
		Entity.Props.Set<FMantleSkeletalMeshProps>(MoveTemp(Skeletal));
	}
	// A creature's clip is all a place has: a dedicated server still prepares it, for ClipEnded.
	TestTrue(TEXT("a clip alone is prepared on a dedicated server"), MantlePlaceAssetsPrivate::PlaceHasUploadedAssets(Animated, false));

	FMantlePlace Scenery;
	{
		FMantleEntity& Scatter = Scenery.Entities.AddDefaulted_GetRef();
		FMantleScatterParams Params;
		Params.Meshes.AddDefaulted_GetRef().MeshId = ScatterMesh;
		Scatter.Props.Set<FMantleScatterParams>(MoveTemp(Params));
		FMantleEntity& Ground = Scenery.Entities.AddDefaulted_GetRef();
		FMantleTerrainProps Terrain;
		Terrain.Heightfield = Heightfield;
		Terrain.Layers.AddDefaulted_GetRef().Material = LayerMaterial;
		Terrain.Grass.AddDefaulted_GetRef().Mesh = GrassMesh;
		Ground.Props.Set<FMantleTerrainProps>(MoveTemp(Terrain));
	}
	const auto NoDependencies = [](const FString&, TSet<FString>&) {};
	const TSet<FString> Drawing = MantlePlaceAssetsPrivate::UploadedIdsPlaceSetTakes(Scenery, NoDependencies, true);
	TestTrue(TEXT("a terrain layer's material is the place set's, not a script extra"), Drawing.Contains(LayerMaterial));
	TestTrue(TEXT("a drawing machine builds the scatter mesh"), Drawing.Contains(ScatterMesh));
	TestTrue(TEXT("and the grass mesh"), Drawing.Contains(GrassMesh));
	const TSet<FString> Server = MantlePlaceAssetsPrivate::UploadedIdsPlaceSetTakes(Scenery, NoDependencies, false);
	TestFalse(TEXT("a server builds no scatter, so scripts still get its mesh"), Server.Contains(ScatterMesh));
	TestFalse(TEXT("nor grass"), Server.Contains(GrassMesh));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceAssetsScriptedSolidTest,
	"Mantle.Runtime.PlaceAssets.ScriptedPlaceBuildsSolidMeshes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceAssetsScriptedSolidTest::RunTest(const FString& Parameters)
{
	using namespace MantlePlaceAssetsManifestMeshesTestPrivate;
	const FString Run = FGuid::NewGuid().ToString();
	const float Size = 100.0f + static_cast<float>(GetTypeHash(Run) % 1000) / 100.0f;
	const TSharedRef<FMeshResolver> Resolver = MakeShared<FMeshResolver>();
	Resolver->Meshes.Add(UsedMesh, MantleTestMesh::PackBox(Size));
	const TSharedRef<FCountingFetcher> Fetcher = MakeShared<FCountingFetcher>();
	Fetcher->Source = Resolver;

	// The only entity that uses the mesh has no collision, but a script may spawn it solid.
	FMantlePlace Root = MakeRoot();
	Root.Entities[0].Props.Get<FMantleStaticMeshProps>().Collision = EMantleCollision::None;
	Root.Scripts.AddDefaulted();
	const TSharedRef<FMantlePlaceAssets> Place = FMantlePlaceAssets::Prepare(Root,
		ServerSettings(Resolver, Fetcher, TEXT("ScriptedSolid") / Run), FMantlePlaceAssetsDone());
	TestTrue(TEXT("the set completes"), Place->WaitUntilComplete(60.0f));
	FString Error;
	const UStaticMesh* Mesh = FMantlePlaceAssets::FindLiveMesh(UsedMesh, Error);
	if (TestNotNull(*FString::Printf(TEXT("the mesh is live: %s"), *Error), Mesh))
	{
		TestTrue(TEXT("and it blocks"), FMantlePlaceAssets::CollidesAfterCook(Mesh->GetBodySetup()));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
