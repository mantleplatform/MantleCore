// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlacePrefabs.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "MantleCoverage.h"
#include "MantleRuntime.h"
#include "MantlePlaceLimits.h"
#include "MantlePlaceWorldPartition.h"
#include "Misc/PackageName.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"

const TCHAR* const FMantlePlacePrefabs::ClientFeature = TEXT("prefabs");
const TCHAR* const FMantlePlacePrefabs::FolderName = TEXT("Prefabs");

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantlePlacePrefabsPrivate
{
	FString Md5Hex(const FString& Text)
	{
		FMD5 Md5;
		const FTCHARToUTF8 Utf8(*Text);
		Md5.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		uint8 Digest[16];
		Md5.Final(Digest);
		FString Hex;
		Hex.Reserve(32);
		for (const uint8 Byte : Digest)
		{
			Hex += FString::Printf(TEXT("%02x"), Byte);
		}
		return Hex;
	}

	/** One prefab level loaded for export, kept while its file on disk is unchanged. */
	struct FCached
	{
		FString Name;
		/** What was on disk when it was loaded, by long package name: the level's own and each nested Level Instance's level (SignatureOf). */
		TMap<FString, FString> Signatures;
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<ULevelStreaming> Streaming;
		FMantlePlaceWorldPartition::FLoadResult Nested;
		FString InstanceName;
		FString Problem;
	};

	/** Keyed by the level's long package name. Raw data only: nothing here touches a UObject when it is destroyed at exit. */
	TMap<FString, FCached>& Cache()
	{
		static TMap<FString, FCached> Entries;
		return Entries;
	}

	void Release(FCached& Entry)
	{
		UWorld* World = Entry.World.Get();
		Entry.World.Reset();
		if (!World)
		{
			return;
		}
		// The Level Instances inside it first (nested last loaded, first let go), then the level itself, then its world.
		FMantlePlaceWorldPartition::ReleaseLoaded(World, Entry.Nested);
		if (ULevelStreaming* Streaming = Entry.Streaming.Get())
		{
			Streaming->SetIsRequestingUnloadAndRemoval(true);
			World->FlushLevelStreaming();
		}
		Entry.Streaming.Reset();
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		if (World->IsRooted())
		{
			World->RemoveFromRoot();
		}
		UE_LOG(LogMantle, Log, TEXT("Prefab: let go of '%s'"), *Entry.Name);
	}

	/**
	 * What a level is on disk, for knowing when it changed: its map file's time, and the newest time and the count of the files in
	 * its external actors folder (a level with one file per actor saves an edited actor there, not in the map file).
	 */
	FString SignatureOf(const FString& PackageName)
	{
		FString Filename;
		if (!FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, FPackageName::GetMapPackageExtension()))
		{
			return FString();
		}
		FString Signature = IFileManager::Get().GetTimeStamp(*Filename).ToString();
		FString ActorsFolder;
		if (FPackageName::TryConvertLongPackageNameToFilename(ULevel::GetExternalActorsPath(PackageName), ActorsFolder))
		{
			FDateTime Newest = FDateTime::MinValue();
			int32 Files = 0;
			IFileManager::Get().IterateDirectoryStatRecursively(*ActorsFolder, [&Newest, &Files](const TCHAR*, const FFileStatData& Stat)
			{
				if (!Stat.bIsDirectory)
				{
					++Files;
					Newest = FMath::Max(Newest, Stat.ModificationTime);
				}
				return true;
			});
			Signature += FString::Printf(TEXT("|%d|%s"), Files, *Newest.ToString());
		}
		return Signature;
	}

	/** Whether every level Entry was loaded from is as it was on disk then. */
	bool IsCurrent(const FCached& Entry)
	{
		for (const TPair<FString, FString>& Level : Entry.Signatures)
		{
			if (SignatureOf(Level.Key) != Level.Value)
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * Loads the level PackageName into a world of its own, as a copy under a package name of its own (ULevelStreamingDynamic, the
	 * engine's instanced loading): the level placed in the place as a Level Instance too, or open in the editor, is never the copy
	 * this exports. Then the Level Instances inside it are loaded as Publish loads a place's (nested to MaxLevelInstanceDepth).
	 */
	FCached LoadOne(const FString& PackageName, const FString& Name)
	{
		FCached Out;
		Out.Name = Name;
		Out.Signatures.Add(PackageName, SignatureOf(PackageName));

		UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false,
			FName(*FString::Printf(TEXT("MantlePrefabWorld_%s"), *Name)), /*InWorldPackage*/ nullptr, /*bAddToRoot*/ true);
		if (!World)
		{
			Out.Problem = TEXT("could not be loaded (Unreal made no world for it). Open it once in the editor to check it, then publish again.");
			return Out;
		}
		Out.World = World;

		ULevelStreamingDynamic::FLoadLevelInstanceParams Params(World, PackageName, FTransform::Identity);
		Params.bInitiallyVisible = true;
		bool bAdded = false;
		ULevelStreamingDynamic* Streaming = ULevelStreamingDynamic::LoadLevelInstance(Params, bAdded);
		if (bAdded && Streaming)
		{
			Streaming->SetShouldBeVisibleInEditor(true);
			World->FlushLevelStreaming();
			Out.Streaming = Streaming;
			Out.InstanceName = FPackageName::GetShortName(Streaming->GetWorldAssetPackageName());
		}
		const ULevel* Loaded = Streaming ? Streaming->GetLoadedLevel() : nullptr;
		if (!Loaded || !Loaded->bIsVisible)
		{
			Out.Problem = TEXT("could not be loaded. Open it once in the editor to check it, save it, then publish again.");
			UE_LOG(LogMantle, Warning, TEXT("Prefab: '%s' (%s) would not load"), *Name, *PackageName);
			return Out;
		}
		if (Loaded->bIsPartitioned)
		{
			Out.Problem = TEXT("is a World Partition level, which a prefab can't be. Make a level without World Partition (File > New Level > Basic), move its actors there, and save it in Prefabs/ in its place.");
			return Out;
		}

		FMantlePlaceWorldPartition::LoadLevelInstances(World, Out.Nested);
		// The levels of the Level Instances inside it too: one saved on its own (a kitchen inside the apartment) reloads the prefab.
		for (const TWeakObjectPtr<UObject>& Nested : Out.Nested.LevelInstances)
		{
			if (const ILevelInstanceInterface* Instance = Cast<ILevelInstanceInterface>(Nested.Get()))
			{
				const FString NestedPackage = Instance->GetWorldAssetPackage();
				Out.Signatures.FindOrAdd(NestedPackage, SignatureOf(NestedPackage));
			}
		}
		UE_LOG(LogMantle, Log, TEXT("Prefab: loaded '%s' (%s) for the publish, with %d Level Instance(s) inside it"),
			*Name, *PackageName, Out.Nested.LevelInstances.Num());
		if (Out.Nested.LevelInstancesFailed > 0)
		{
			Out.Problem = FString::Printf(TEXT("holds %d Level Instance(s) that would not load, so what is inside them would be missing. Open the prefab level, check each Level Instance's level, and publish again."),
				Out.Nested.LevelInstancesFailed);
		}
		return Out;
	}
}

FString FMantlePlacePrefabs::PrefabsPackagePath(const UWorld* World)
{
	const UPackage* Package = World ? World->GetOutermost() : nullptr;
	if (!Package)
	{
		return FString();
	}
	const FString PackageName = Package->GetName();
	// A scratch or never-saved world has no folder to look beside (the rule GetScriptsFolder keeps).
	if (!PackageName.StartsWith(TEXT("/Game/")))
	{
		return FString();
	}
	return FPackageName::GetLongPackagePath(PackageName) / FolderName;
}

TArray<FSoftObjectPath> FMantlePlacePrefabs::FindPrefabLevels(const UWorld* World)
{
	TArray<FSoftObjectPath> Levels;
	const FString Path = PrefabsPackagePath(World);
	if (Path.IsEmpty())
	{
		return Levels;
	}
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	// A headless publish may run before the registry has scanned the folder.
	Registry.ScanPathsSynchronous({ Path }, /*bForceRescan*/ false);
	FARFilter Filter;
	Filter.PackagePaths.Add(FName(*Path));
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UWorld::StaticClass()->GetClassPathName());
	TArray<FAssetData> Found;
	Registry.GetAssets(Filter, Found);
	for (const FAssetData& Asset : Found)
	{
		Levels.Add(Asset.GetSoftObjectPath());
	}
	Levels.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.GetLongPackageName() < B.GetLongPackageName(); });
	return Levels;
}

FString FMantlePlacePrefabs::PrefabId(const FString& Name)
{
	return TEXT("pfb_") + MantlePlacePrefabsPrivate::Md5Hex(Name.ToLower());
}

FString FMantlePlacePrefabs::RootEntityId(const FString& Name)
{
	return TEXT("ent_") + MantlePlacePrefabsPrivate::Md5Hex(TEXT("prefab-root|") + Name.ToLower());
}

FString FMantlePlacePrefabs::PieceEntityId(const FString& Name, const FString& LocalId)
{
	return TEXT("ent_") + MantlePlacePrefabsPrivate::Md5Hex(Name.ToLower() + TEXT("|") + LocalId);
}

bool FMantlePlacePrefabs::IsAllowedType(EMantleEntityType Type)
{
	switch (Type)
	{
	case EMantleEntityType::StaticMesh:
	case EMantleEntityType::InstancedMesh:
	case EMantleEntityType::SkeletalMesh:
	case EMantleEntityType::Group:
	case EMantleEntityType::PointLight:
	case EMantleEntityType::SpotLight:
	case EMantleEntityType::RectLight:
	case EMantleEntityType::TriggerVolume:
	case EMantleEntityType::SoundEmitter:
	case EMantleEntityType::Decal:
	case EMantleEntityType::Text:
	case EMantleEntityType::Effect:
	case EMantleEntityType::ReflectionProbe:
		return true;
	default:
		return false;
	}
}

bool FMantlePlacePrefabs::Lift(const FString& Name, const FString& Level, const TArray<FMantleEntity>& Entities, int32 Seats,
	TSet<FString>& InOutUsedIds, FMantleExportedPrefab& Out, TArray<FMantleParseError>& OutErrors)
{
	const int32 ErrorsBefore = OutErrors.Num();
	const FString PrefabPath = FString::Printf(TEXT("/prefabs/%s"), *Name);
	Out = FMantleExportedPrefab();
	Out.Id = PrefabId(Name);
	Out.Name = Name;
	Out.Level = Level;

	auto Claim = [&InOutUsedIds](const FString& Base)
	{
		FString Id = Base;
		int32 Suffix = 2;
		while (InOutUsedIds.Contains(Id))
		{
			Id = FString::Printf(TEXT("%s_%d"), *Base.Left(36), Suffix++);
		}
		InOutUsedIds.Add(Id);
		return Id;
	};

	// The pivot: the prefab level's origin. A copy is placed by placing it.
	// Its id kept apart: adding pieces moves the array, so no reference into it outlives this block.
	const FString RootId = Claim(RootEntityId(Name));
	{
		FMantleEntity& Root = Out.Entities.AddDefaulted_GetRef();
		Root.Id = RootId;
		Root.Type = EMantleEntityType::Group;
		Root.Name = Name.Left(FMantlePlaceLimits::MaxEntityNameLength);
		Root.Transform = FTransform::Identity;
		Root.Props.Set<FMantleEmptyProps>(FMantleEmptyProps{});
	}

	if (Seats > 0)
	{
		OutErrors.Add(FMantleParseError{ PrefabPath + TEXT("/seats"),
			FString::Printf(TEXT("Prefab '%s' has %d Mantle Seat(s), which a prefab can't hold yet. Remove them from the prefab level, or place that prop in the place's own level."),
				*Name, Seats) });
	}

	// Which entities publish, and their new ids, before any parent is rewritten (children may come before their parents).
	TMap<FString, FString> NewIds;
	TArray<const FMantleEntity*> Kept;
	for (const FMantleEntity& Entity : Entities)
	{
		const EMantleEntityType Type = Entity.Type == EMantleEntityType::PlayerStart ? EMantleEntityType::Group : Entity.Type;
		if (!IsAllowedType(Type))
		{
			OutErrors.Add(FMantleParseError{ PrefabPath + TEXT("/entities/") + Entity.Id,
				FString::Printf(TEXT("Prefab '%s': '%s' is a %s, which a prefab can't hold (it belongs to the whole place). Move it to the place's own level, or remove it from the prefab level."),
					*Name, *Entity.Name, MantleEntityTypeToString(Entity.Type)) });
			continue;
		}
		if (MantlePhysicsOf(Entity))
		{
			// A simulated piece would fall away from its copy: the game refuses a physics block in a prefab.
			OutErrors.Add(FMantleParseError{ PrefabPath + TEXT("/entities/") + Entity.Id,
				FString::Printf(TEXT("Prefab '%s': '%s' simulates physics, which a prefab's pieces can't. Turn off Simulate Physics on it, or move it to the place's own level."),
					*Name, *Entity.Name) });
			continue;
		}
		NewIds.Add(Entity.Id, Claim(PieceEntityId(Name, Entity.Id)));
		Kept.Add(&Entity);
	}

	for (const FMantleEntity* Source : Kept)
	{
		FMantleEntity Piece = *Source;
		Piece.Id = NewIds.FindChecked(Source->Id);
		if (Source->Type == EMantleEntityType::PlayerStart)
		{
			// A Player Start would be a respawn spot for the whole place. In a prefab it is a marker a script finds by its name.
			Piece.Type = EMantleEntityType::Group;
			Piece.Props.Set<FMantleEmptyProps>(FMantleEmptyProps{});
		}
		// Its parent, or when that was refused the nearest kept ancestor, with the refused ones' transforms composed in, so it stays
		// where it is. None kept: under the pivot.
		const FString* Parent = nullptr;
		FString AncestorId = Source->Parent;
		for (int32 Depth = 0; !AncestorId.IsEmpty() && Depth < Entities.Num(); ++Depth)
		{
			Parent = NewIds.Find(AncestorId);
			if (Parent)
			{
				break;
			}
			const FMantleEntity* Refused = Entities.FindByPredicate([&AncestorId](const FMantleEntity& Entity) { return Entity.Id == AncestorId; });
			if (!Refused)
			{
				break;
			}
			Piece.Transform = Piece.Transform * Refused->Transform;
			AncestorId = Refused->Parent;
		}
		Piece.Parent = Parent ? *Parent : RootId;

		// Every other entity id it names, through the same new ids: an interactable's parts (their anchor and highlighted pieces).
		// One that names a refused entity names none.
		if (Piece.Interactable.IsSet())
		{
			for (FMantleInteractablePartSpec& Part : Piece.Interactable.GetValue().Parts)
			{
				if (!Part.AnchorEntity.IsEmpty())
				{
					const FString* Anchor = NewIds.Find(Part.AnchorEntity);
					Part.AnchorEntity = Anchor ? *Anchor : FString();
				}
				TArray<FString> Highlights;
				for (const FString& Highlight : Part.HighlightEntities)
				{
					if (const FString* Mapped = NewIds.Find(Highlight))
					{
						Highlights.Add(*Mapped);
					}
				}
				Part.HighlightEntities = MoveTemp(Highlights);
			}
		}
		Out.Entities.Add(MoveTemp(Piece));
	}
	return OutErrors.Num() == ErrorsBefore;
}

void FMantlePlacePrefabs::CheckCounts(const TArray<FMantleExportedPrefab>& Prefabs, TArray<FMantleParseError>& OutErrors)
{
	if (Prefabs.Num() > MaxPrefabsPerPlace)
	{
		OutErrors.Add(FMantleParseError{ TEXT("/prefabs"),
			FString::Printf(TEXT("The Prefabs folder has %d levels; a place may have at most %d prefabs. Move some levels out of Prefabs/."),
				Prefabs.Num(), MaxPrefabsPerPlace) });
	}
	int64 Total = 0;
	for (const FMantleExportedPrefab& Prefab : Prefabs)
	{
		const int32 Pieces = CountPieces(Prefab);
		Total += Pieces;
		if (Pieces > MaxPiecesPerPrefab)
		{
			OutErrors.Add(FMantleParseError{ FString::Printf(TEXT("/prefabs/%s"), *Prefab.Name),
				FString::Printf(TEXT("Prefab '%s' has %d pieces; a prefab may have at most %d. Repeated meshes are packed into one piece each, so merge or remove some actors, or split it into two prefabs."),
					*Prefab.Name, Pieces, MaxPiecesPerPrefab) });
		}
	}
	if (Total > MaxPiecesPerPlace)
	{
		OutErrors.Add(FMantleParseError{ TEXT("/prefabs"),
			FString::Printf(TEXT("The place's prefabs have %lld pieces together; a place may have at most %d. Make some prefabs smaller, or move some levels out of Prefabs/."),
				Total, MaxPiecesPerPlace) });
	}
}

TArray<FString> FMantlePlacePrefabs::CheckNames(const TArray<FSoftObjectPath>& Levels, TArray<FMantleParseError>& OutErrors)
{
	TArray<FString> Names;
	TMap<FString, FString> LevelByLowerName;
	for (const FSoftObjectPath& Level : Levels)
	{
		const FString Name = FPackageName::GetShortName(Level.GetLongPackageName());
		const FString Path = FString::Printf(TEXT("/prefabs/%s"), *Name);
		if (Name.Len() > FMantlePlaceLimits::MaxEntityNameLength)
		{
			OutErrors.Add(FMantleParseError{ Path,
				FString::Printf(TEXT("Prefab level '%s' has a name longer than %d characters, which a prefab's name may be. Rename it."),
					*Level.GetLongPackageName(), FMantlePlaceLimits::MaxEntityNameLength) });
			Names.Add(FString());
			continue;
		}
		if (const FString* Other = LevelByLowerName.Find(Name.ToLower()))
		{
			OutErrors.Add(FMantleParseError{ Path,
				FString::Printf(TEXT("Prefab levels '%s' and '%s' have the same name, and a script spawns a prefab by its name. Rename one of them."),
					**Other, *Level.GetLongPackageName()) });
			Names.Add(FString());
			continue;
		}
		LevelByLowerName.Add(Name.ToLower(), Level.GetLongPackageName());
		Names.Add(Name);
	}
	return Names;
}

FString FMantlePlacePrefabs::DescribePublished(const FMantleExportedPrefab& Prefab)
{
	return FString::Printf(TEXT("publishes as prefab '%s' with %d pieces; spawn it with Assets:SpawnLevel"), *Prefab.Name, CountPieces(Prefab));
}

void FMantlePlacePrefabs::AppendCoverage(const FString& PrefabName, const FString& SkipSubLevel, const FMantleCoverage& From, FMantleCoverage& To)
{
	const FString Prefix = FString::Printf(TEXT("Prefab '%s': "), *PrefabName);
	for (const FMantleCoverageCategory& Category : From.GetCategories())
	{
		for (int32 Outcome = 0; Outcome < UE_ARRAY_COUNT(Category.Buckets); ++Outcome)
		{
			const FMantleCoverageBucket& Bucket = Category.Buckets[Outcome];
			int64 Named = 0;
			for (const FMantleCoverageExample& Example : Bucket.Examples)
			{
				Named += Example.Count;
				if (Category.Name == MantleCoverageCategory::SubLevels && !SkipSubLevel.IsEmpty() && Example.Name == SkipSubLevel)
				{
					continue;
				}
				To.Add(Category.Name, static_cast<EMantleCoverageOutcome>(Outcome), Prefix + Example.Name, Example.Detail, Example.Count);
			}
			// Past the examples a bucket keeps by name: the rest, counted.
			if (Bucket.Count > Named)
			{
				To.Add(Category.Name, static_cast<EMantleCoverageOutcome>(Outcome), Prefix.LeftChop(2), FString(), Bucket.Count - Named);
			}
		}
	}
}

int64 FMantlePlacePrefabs::CountInstances(const TArray<FMantleExportedPrefab>& Prefabs)
{
	int64 Total = 0;
	for (const FMantleExportedPrefab& Prefab : Prefabs)
	{
		for (const FMantleEntity& Entity : Prefab.Entities)
		{
			if (const FMantleInstancedMeshProps* Props = Entity.Props.TryGet<FMantleInstancedMeshProps>())
			{
				Total += Props->Instances.Num();
			}
		}
	}
	return Total;
}

TArray<FMantlePlacePrefabs::FLoaded> FMantlePlacePrefabs::Load(const UWorld* PlaceWorld, TArray<FMantleParseError>& OutErrors)
{
	using namespace MantlePlacePrefabsPrivate;
	TArray<FLoaded> Out;
	const TArray<FSoftObjectPath> Levels = FindPrefabLevels(PlaceWorld);
	const TArray<FString> Names = CheckNames(Levels, OutErrors);

	// Let go of the levels this place no longer has (another place, or one moved out of Prefabs/).
	TSet<FString> Wanted;
	for (const FSoftObjectPath& Level : Levels)
	{
		Wanted.Add(Level.GetLongPackageName());
	}
	for (auto It = Cache().CreateIterator(); It; ++It)
	{
		if (!Wanted.Contains(It.Key()))
		{
			Release(It.Value());
			It.RemoveCurrent();
		}
	}

	for (int32 Index = 0; Index < Levels.Num(); ++Index)
	{
		if (Names[Index].IsEmpty())
		{
			continue; // refused by CheckNames
		}
		const FString PackageName = Levels[Index].GetLongPackageName();
		FCached* Cached = Cache().Find(PackageName);
		// Loaded again when it or a level nested in it changed on disk (saved since), or when what was loaded is gone.
		if (Cached && (!IsCurrent(*Cached) || (Cached->Problem.IsEmpty() && !Cached->World.IsValid())))
		{
			Release(*Cached);
			Cache().Remove(PackageName);
			Cached = nullptr;
		}
		if (!Cached)
		{
			Cached = &Cache().Add(PackageName, LoadOne(PackageName, Names[Index]));
		}

		FLoaded& Loaded = Out.AddDefaulted_GetRef();
		Loaded.Name = Names[Index];
		Loaded.Level = Levels[Index];
		Loaded.World = Cached->Problem.IsEmpty() ? Cached->World : TWeakObjectPtr<UWorld>();
		Loaded.InstanceName = Cached->InstanceName;
		Loaded.Problem = Cached->Problem;
		const UPackage* Original = FindPackage(nullptr, *PackageName);
		Loaded.bUnsaved = Original && Original->IsDirty();
	}
	return Out;
}

void FMantlePlacePrefabs::ReleaseAll()
{
	for (TPair<FString, MantlePlacePrefabsPrivate::FCached>& Entry : MantlePlacePrefabsPrivate::Cache())
	{
		MantlePlacePrefabsPrivate::Release(Entry.Value);
	}
	MantlePlacePrefabsPrivate::Cache().Reset();
}
