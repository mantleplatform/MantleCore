// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"

#include "MantleAnimClip.h"
#include "MantleAssetLibrary.h"
#include "MantleBuildRecord.h"
#include "MantleMeshCollisionSource.h"
#include "MantleMeshLumenData.h"
#include "MantleNaniteSideFile.h"
#include "MantlePlaceAssetLoaderShared.h"
#include "MantleRuntime.h"
#include "MantleRuntimeSkeletalMeshBuilder.h"
#include "MantleRuntimeStaticMeshBuilder.h"
#include "MantleSkinnedMeshReader.h"
#include "MantleTerrainSurface.h"
#include "MantleTrace.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "MantleFrameMarks.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PhysicsEngine/BodySetup.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UObject/GarbageCollection.h"

// ---- Build --------------------------------------------------------------------------------------------

void FMantlePlaceAssets::QueueBuild(const FBuildKey& Key)
{
	if (FBuild* Build = Builds.Find(Key))
	{
		Build->State = EBuildState::Building;
		BuildQueue.Add(Key);
		AddNear(Key);
	}
}

void FMantlePlaceAssets::PromoteMaterials()
{
	PumpTimes.Steps[static_cast<int32>(EPumpStep::Materials)].Items = WaitingMaterials.Num();
	for (int32 Index = WaitingMaterials.Num() - 1; Index >= 0; --Index)
	{
		const FBuildKey Key = WaitingMaterials[Index];
		const FBuild* Build = Builds.Find(Key);
		if (!Build || Build->State != EBuildState::WaitingForTextures)
		{
			WaitingMaterials.RemoveAt(Index);
			continue;
		}
		bool bTexturesSettled = true;
		const auto IsUnsettled = [this](const FString& RecordKeyToCheck)
		{
			if (RecordKeyToCheck.IsEmpty())
			{
				return false;
			}
			const FRecord* Record = Records.Find(RecordKeyToCheck);
			if (!Record || Record->bFailed)
			{
				return false;
			}
			const FBuild* TextureBuild = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
			return !TextureBuild || !TextureBuild->IsTerminal();
		};
		for (const FString& TextureRecord : Build->TextureRecords)
		{
			if (IsUnsettled(TextureRecord))
			{
				bTexturesSettled = false;
				break;
			}
		}
		// A wheel waits for its mesh and materials the same way (a material waits for its textures).
		for (const FString& PartRecord : Build->PartRecords)
		{
			if (!bTexturesSettled)
			{
				break;
			}
			bTexturesSettled = !IsUnsettled(PartRecord);
		}
		if (bTexturesSettled)
		{
			WaitingMaterials.RemoveAt(Index);
			QueueBuild(Key);
		}
	}
}

void FMantlePlaceAssets::RunBuilds()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_RunBuilds);
	const double Streamed = GetStreamBuildSlice();
	const double Slice = (bStreaming && bCompleted && Streamed >= 0.0) ? Streamed : Settings.BuildSliceMs / 1000.0;
	const double Deadline = FPlatformTime::Seconds() + Slice;
	bool bFirst = true;
	// Meshes that wait for the next frame (their Nanite file is still being read on a worker, or the frame has taken its Nanite bytes): they go back to the front of their own queue, in order.
	// The queues: front, next, the usual one.
	TArray<FBuildKey>* const Lines[3] = { &NearBuild[0], &NearBuild[1], &BuildQueue };
	int32 Next[3] = {};
	TArray<FBuildKey> Waiting[3];
	int64 NaniteTaken = 0;
	int64 NaniteLargest = 0;
	int32 NaniteMeshes = 0;
	int32 NaniteLimited = 0;
	// Near and usual apart, so a far mesh the frame has no room for does not hold up a near one.
	bool bNaniteWaiting[2] = {};
	while (bFirst || FPlatformTime::Seconds() < Deadline)
	{
		FBuildKey Key;
		FBuild* Build = nullptr;
		int64 NaniteBytes = 0;
		const bool bMainFirst = NearBuildTurn % NearTurns == NearTurns - 1;
		for (int32 At = 0; At < 3 && !Build; ++At)
		{
			const int32 Line = bMainFirst ? (At + 2) % 3 : At;
			const int32 Usual = Line == 2 ? 1 : 0;
			// The time limit holds inside a line too: once something has built, set-aside meshes wait for the next frame.
			while (Next[Line] < Lines[Line]->Num() && (bFirst || FPlatformTime::Seconds() < Deadline))
			{
				Key = (*Lines[Line])[Next[Line]++];
				FBuild* Found = Builds.Find(Key);
				if (!Found || Found->State != EBuildState::Building || (Line < 2 && NearRowOf(Key) != Line))
				{
					continue;
				}
				NaniteBytes = 0;
				if (Found->Key.Kind == EAssetKind::Mesh)
				{
					NaniteBytes = NaniteRootBytesOf(*Found);
					if (!FMantleNaniteFrameLimit::MayBuild(NaniteTaken, NaniteBytes, bNaniteWaiting[Usual]))
					{
						// The frame has taken its Nanite data (the engine registers a frame's meshes in one go): this one and every later one with Nanite data wait.
						bNaniteWaiting[Usual] = true;
						++NaniteLimited;
						Waiting[Line].Add(Key);
						continue;
					}
					if (!NaniteReadReady(*Found))
					{
						Waiting[Line].Add(Key);
						continue;
					}
				}
				Build = Found;
				break;
			}
		}
		if (!Build)
		{
			break;
		}
		bFirst = false;
		// A turn counts only when something builds: a mesh set aside does not use it.
		++NearBuildTurn;
		// The game-thread half of an uploaded asset: the downloads and decodes ran off it.
		const double BuildStart = FPlatformTime::Seconds();
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MantlePlaceAssets_BuildOne);
			MANTLE_TRACE_SCOPE_DETAIL("MantlePlaceAssetBuild", FString::Printf(TEXT("%s %s"), KindName(Key.Kind), *Build->Id));
			// #500: a crash or freeze inside this build names the asset (MantleBuildRecord.h).
			const int32 RecordVertices = Build->MeshV2 ? Build->MeshV2->VertexCount() : -1;
			const int32 RecordTriangles = Build->MeshV2 ? Build->MeshV2->TriangleCount() : -1;
			const MantleBuildRecord::FScope BuildRecord(KindName(Key.Kind), *Build->Id, RecordVertices, RecordTriangles);
			BuildOne(*Build);
		}
		if (NaniteBytes > 0)
		{
			NaniteTaken += NaniteBytes;
			NaniteLargest = FMath::Max(NaniteLargest, NaniteBytes);
			++NaniteMeshes;
		}
		const double Elapsed = FPlatformTime::Seconds() - BuildStart;
		++GameThreadBuilds;
		GameThreadBuildSeconds += Elapsed;
		if (Elapsed > LongestBuildSeconds)
		{
			LongestBuildSeconds = Elapsed;
			// Builds is not added to while BuildOne runs, but look again rather than trust the pointer.
			const FBuild* Built = Builds.Find(Key);
			LongestBuildId = Built ? FString::Printf(TEXT("%s %s"), KindName(Key.Kind), *Built->Id) : FString(KindName(Key.Kind));
		}
		const FBuild* Done = Builds.Find(Key);
		NotePumpItem(EPumpStep::Builds, Elapsed, KindName(Key.Kind), Done ? Done->Id : FString(TEXT("-")));
	}
	for (int32 Line = 0; Line < 3; ++Line)
	{
		Lines[Line]->RemoveAt(0, Next[Line], EAllowShrinking::No);
		Lines[Line]->Insert(Waiting[Line], 0);
	}
	if (NaniteMeshes > 0)
	{
		// What this frame registers with the engine's Nanite streaming manager, to put a stall beside its bytes.
		UE_LOG(LogMantle, Log, TEXT("MANTLE_NANITE frame %llu: %d mesh(es), %lld root bytes (%.2f MiB), largest %.2f MiB, %d waiting for the next frame, %lld root pages attached"),
			static_cast<uint64>(GFrameCounter), NaniteMeshes, NaniteTaken, NaniteTaken / 1048576.0, NaniteLargest / 1048576.0, NaniteLimited, NaniteRootPagesAttached);
	}
}

bool FMantleNaniteFrameLimit::MayBuild(const int64 TakenBytes, const int64 MeshBytes, const bool bEarlierWaiting)
{
	if (MeshBytes <= 0)
	{
		return true;
	}
	if (bEarlierWaiting)
	{
		return false;
	}
	return TakenBytes <= 0 || TakenBytes + MeshBytes <= BytesPerFrame;
}

bool FMantleNaniteRootPages::Allows(const int64 Attached, const int64 MeshPages)
{
	return Attached + MeshPages <= BudgetPages;
}

int64 FMantlePlaceAssets::NaniteRootBytesOf(FBuild& Build)
{
	if (Build.NaniteRootBytes >= 0)
	{
		return Build.NaniteRootBytes;
	}
	Build.NaniteRootBytes = 0;
	if (Build.NaniteRecord.IsEmpty() || !Build.MeshV2 || !FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(true))
	{
		return 0;
	}
	const FRecord* NaniteRecord = Records.Find(Build.NaniteRecord);
	const FBuild* NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
	int64 RootBytes = 0;
	if (NaniteBuild && NaniteBuild->State == EBuildState::Ready && NaniteBuild->NaniteFile.IsValid()
		&& FMantleNaniteSideFile::PeekRootBytes(*NaniteBuild->NaniteFile, RootBytes))
	{
		Build.NaniteRootBytes = RootBytes;
	}
	return Build.NaniteRootBytes;
}

bool FMantlePlaceAssets::NaniteReadReady(FBuild& Build)
{
	if (!HeldBuildsForTests.IsEmpty() && HeldBuildsForTests.Contains(Build.Id))
	{
		return false;
	}
	if (Build.NaniteRead)
	{
		return Build.NaniteRead->bDone;
	}
	if (Build.NaniteRecord.IsEmpty() || !Build.MeshV2)
	{
		return true;
	}
	const FRecord* NaniteRecord = Records.Find(Build.NaniteRecord);
	const FBuild* NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
	if (!NaniteBuild || NaniteBuild->State != EBuildState::Ready || !NaniteBuild->NaniteFile.IsValid()
		|| !FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(true)
		|| !FMantleRuntimeStaticMeshBuilder::ShouldReadNaniteOffThread(NaniteRootBytesOf(Build)))
	{
		return true;
	}
	// The read's result (the root data, about the size of the file's root block) is in memory beside the file until the build takes it: counted with the bytes in flight, and
	// taken out again with the build's others (ReleasePending).
	const int64 ReadBytes = NaniteRootBytesOf(Build);
	Build.PendingBytes += ReadBytes;
	PendingBuildBytes += ReadBytes;
	// The task holds the file's bytes and the result, nothing of this set: the set may be gone before it ends.
	TSharedPtr<FMantlePreparedNanite, ESPMode::ThreadSafe> Read = MakeShared<FMantlePreparedNanite, ESPMode::ThreadSafe>();
	Build.NaniteRead = Read;
	const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> File = NaniteBuild->NaniteFile;
	const TSharedPtr<const FMantleNaniteTable, ESPMode::ThreadSafe> Table = NaniteBuild->NaniteTable;
	UE::Tasks::Launch(TEXT("MantleNaniteRead"), [Read, File, Table, Tag = Build.NaniteMeshTag]()
	{
		FMantleRuntimeStaticMeshBuilder::ReadNanite(*File, Tag, *Table, *Read);
	}, UE::Tasks::ETaskPriority::BackgroundNormal);
	return false;
}

FMantleStaticMeshBuildParams MantlePlaceAssetsPrivate::MeshBuildParams(const uint8 Variant)
{
	FMantleStaticMeshBuildParams Params;
	Params.bComplexCollision = (Variant & 1) != 0;
	// A dedicated server never draws, and its collision is LOD0's.
	Params.bBuildLowerLODs = !IsRunningDedicatedServer();
	Params.Name = TEXT("MantlePlaceMesh");
	return Params;
}

void FMantlePlaceAssets::BuildOne(FBuild& Build)
{
	FString Error;
	switch (Build.Key.Kind)
	{
	case EAssetKind::Mesh:
	{
		const bool bCollision = (Build.Key.Variant & 1) != 0;
		FMantleStaticMeshBuildParams Params = MantlePlaceAssetsPrivate::MeshBuildParams(Build.Key.Variant);
		Params.bCookCollisionNow = !Settings.bAsyncCollisionCook;
		// #149: the mesh's Lumen data, when its side file arrived and is this engine's and this mesh's; else none.
		FMantleMeshLumenData Lumen;
		FString LumenDetail;
		if (!Build.LumenRecord.IsEmpty())
		{
			const FRecord* LumenRecord = Records.Find(Build.LumenRecord);
			const FBuild* LumenBuild = LumenRecord && LumenRecord->Build.IsSet() ? Builds.Find(LumenRecord->Build.GetValue()) : nullptr;
			FString Reason = TEXT("did not arrive");
			if (LumenBuild && LumenBuild->State == EBuildState::Ready && LumenBuild->LumenFile.IsValid() && LumenBuild->LumenFile->IsValid()
				&& FMantleMeshLumenFile::Take(**LumenBuild->LumenFile, Build.LumenMeshTag, Lumen, &Reason))
			{
				Params.Lumen = &Lumen;
				LumenDetail = TEXT(", Lumen data");
			}
			else
			{
				UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS mesh %s Lumen data not present: it %s; built without"), *Build.Id, *Reason);
			}
		}
		// The mesh's Nanite data, when its file arrived (unpacked off the game thread) and is this engine's and this mesh's; else none and
		// the mesh draws as it is built. FMantleRuntimeStaticMeshBuilder reads it into the mesh and logs the time; the checks (tag,
		// engine, slot order, layout) are in it, so a bad file is "not present", never a failed mesh.
		const FBuild* NaniteBuild = nullptr;
		if (!Build.NaniteRecord.IsEmpty())
		{
			const FRecord* NaniteRecord = Records.Find(Build.NaniteRecord);
			NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
			const bool bFileThere = NaniteBuild && NaniteBuild->State == EBuildState::Ready && NaniteBuild->NaniteFile.IsValid() && NaniteBuild->NaniteTable.IsValid();
			NaniteFileMisses += (!bFileThere && !(NaniteBuild && NaniteBuild->State == EBuildState::Failed)) ? 1 : 0;
			if (bFileThere && Build.MeshV2
				&& FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(Params.bInitRenderResources))
			{
				Params.NaniteFile = NaniteBuild->NaniteFile.Get();
				Params.NaniteMeshTag = Build.NaniteMeshTag;
				Params.NaniteRead = Build.NaniteRead.Get();
				// The mesh's page store reads the streamed pages from this file for as long as the mesh lives, and pins it in the asset store (the build's own pin goes with the set).
				Params.NaniteTable = NaniteBuild->NaniteTable;
				Params.NanitePath = NaniteBuild->NanitePath;
				Params.NaniteAssetStore = Store;
				Params.NaniteHash = &NaniteBuild->Key.Hash;
				Params.NaniteRootPagesLeft = FMath::Max<int64>(0, FMantleNaniteRootPages::BudgetPages - NaniteRootPagesAttached);
			}
			else
			{
				UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS mesh %s Nanite data not present: it %s; built without"), *Build.Id,
					!Build.MeshV2 ? TEXT("is not an MRM2 mesh") : NaniteBuild && NaniteBuild->State == EBuildState::Failed ? *NaniteBuild->Error : TEXT("did not arrive"));
			}
		}
		UStaticMesh* Mesh = nullptr;
		if (Build.MeshV2)
		{
			const FMantleStaticMeshCollision& Simple = Build.MeshV2->Collision;
			const FString CollisionDetail = !bCollision ? FString(TEXT("none"))
				: !Simple.HasShapes() ? FString(TEXT("complex"))
				: FString::Printf(TEXT("simple%s (%d boxes, %d spheres, %d capsules, %d convex hulls)"), Simple.bSimpleAsComplex ? TEXT(" as complex") : TEXT(""),
					Simple.Boxes.Num(), Simple.Spheres.Num(), Simple.Capsules.Num(), Simple.Hulls.Num());
			TArray<FString> LODTriangles;
			for (int32 LOD = 0; LOD < Build.MeshV2->LODCount(); ++LOD)
			{
				LODTriangles.Add(FString::FromInt(Build.MeshV2->GetLOD(LOD).TriangleCount()));
			}
			Build.Detail = FString::Printf(TEXT("MRM2, %d vertices, %d triangles, %d sections, %d LOD(s) (%s triangles%s)%s, collision %s"),
				Build.MeshV2->VertexCount(), Build.MeshV2->TriangleCount(), Build.MeshV2->SlotCount(), Build.MeshV2->LODCount(),
				*FString::Join(LODTriangles, TEXT("/")), Params.bBuildLowerLODs || Build.MeshV2->LODCount() == 1 ? TEXT("") : TEXT(", LOD0 built on a server"),
				Build.MeshV2->UV1s.Num() > 0 ? TEXT(", UV1") : TEXT(""), *CollisionDetail);
			Build.Detail += LumenDetail;
			Mesh = Build.Prepared ? FMantleRuntimeStaticMeshBuilder::BuildPrepared(*Build.MeshV2, MoveTemp(*Build.Prepared), Params, &Error)
				: FMantleRuntimeStaticMeshBuilder::Build(*Build.MeshV2, Params, &Error);
		}
		Build.MeshV2.Reset();
		Build.Prepared.Reset();
		Build.NaniteRead.Reset();
		ReleasePending(Build);
		if (!Build.NaniteRecord.IsEmpty())
		{
			DropNaniteFileIfUnused(Build.NaniteRecord, Build.Key);
		}
		if (!Mesh)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		Build.Object = Mesh;
		{
			int32 RootPages = 0;
			int64 RootBytes = 0;
			FMantleRuntimeStaticMeshBuilder::GetNaniteAttached(*Mesh, RootPages, RootBytes);
			Build.NaniteRootPages = RootPages;
			NaniteRootPagesAttached += RootPages;
		}
		UBodySetup* Body = Mesh->GetBodySetup();
		if (bCollision && Settings.bAsyncCollisionCook && Body)
		{
			Build.State = EBuildState::CookingCollision;
			const TWeakPtr<FMantlePlaceAssets> Weak = AsShared();
			const FBuildKey Key = Build.Key;
			// May finish at once (inside this call) when there is nothing to cook; Build is not touched after it.
			// The engine copies the triangles for the cook here, on the game thread.
			TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_CookStart");
			Body->CreatePhysicsMeshesAsync(FOnAsyncPhysicsCookFinished::CreateLambda([Weak, Key](const bool bSucceeded)
			{
				if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
				{
					Pinned->OnCollisionCooked(Key, bSucceeded);
				}
			}));
			return;
		}
		if (bCollision)
		{
			UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS collision ready mesh %s (%s, cooked in the build)"),
				*Build.Id, *MantlePlaceAssetsPrivate::DescribeCookedCollision(Body));
		}
		MarkReady(Build, Mesh);
		return;
	}

	case EAssetKind::MeshCollision:
	{
		if (!Build.Collision)
		{
			FailBuild(Build, TEXT("could not be built: its triangles are gone"));
			return;
		}
		Build.Detail = FString::Printf(TEXT("%d vertices, %d triangles"), Build.Collision->Vertices.Num(), Build.Collision->Indices.Num());
		UMantleMeshCollisionSource* Source = FMantleRuntimeStaticMeshBuilder::MakeCollisionBody(MoveTemp(*Build.Collision));
		Build.Collision.Reset();
		ReleasePending(Build);
		Build.Object = Source;
		Build.State = EBuildState::CookingCollision;
		const TWeakPtr<FMantlePlaceAssets> Weak = AsShared();
		const FBuildKey Key = Build.Key;
		// Always off the game thread: outside the editor the other cook needs the body in a game world. May finish at once; Build is not touched after it.
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_CookStart");
		Source->Body->CreatePhysicsMeshesAsync(FOnAsyncPhysicsCookFinished::CreateLambda([Weak, Key](const bool bSucceeded)
		{
			if (const TSharedPtr<FMantlePlaceAssets> Pinned = Weak.Pin())
			{
				Pinned->OnCollisionCooked(Key, bSucceeded);
			}
		}));
		return;
	}

	case EAssetKind::Lumen:
		// #149: the downloaded MLD1 is the build; each mesh that names it reads it as it builds.
		MarkReady(Build, nullptr);
		return;

	case EAssetKind::Nanite:
	{
		// The unpacked MND1 is the build; each mesh that names it reads it as it builds. Its meshes may all be settled already
		// (reused from an earlier set, failed): then nothing will read it and it goes at once.
		MarkReady(Build, nullptr);
		const TArray<FString> Ids = Build.RecordIds;
		for (const FString& Id : Ids)
		{
			DropNaniteFileIfUnused(RecordKey(Id, EAssetKind::Nanite, EMantleTextureRole::Color), FBuildKey());
		}
		return;
	}

	case EAssetKind::VoxelWorld:
	case EAssetKind::VoxelTile:
		// Likewise the downloaded file; the voxel world reads it.
		MarkReady(Build, nullptr);
		return;

	case EAssetKind::Texture:
	{
		FMantleTextureBuildParams Params;
		Params.Role = MantlePlaceAssetsPrivate::TextureRoleOf(Build.Key.Variant);
		Params.MaxGpuBytes = Settings.MaxTextureGpuBytes;
		if (Build.Streamed.IsValid() && Build.Streamed->Mips.Num() > 0)
		{
			// #189: the tail now, the rest read from the file by the engine's streamer as the camera needs it. The texture holds the file's pin (the build's own
			// goes in MarkReady) for as long as it or a read of it lives.
			const FMantleTextureFileMip& Top = Build.Streamed->Mips[0];
			Build.Detail = FString::Printf(TEXT("%s, %dx%d %s, %d mips, streamed"), MantlePlaceAssetsPrivate::RoleName(Params.Role),
				Top.Width, Top.Height, GetPixelFormatString(Build.Streamed->Format), Build.Streamed->Mips.Num());
			Params.FilePin = MakeShared<FMantleFilePin>(Store, Build.Key.Hash);
			UTexture2D* Texture = FMantleRuntimeTextureBuilder::BuildStreamed(MoveTemp(*Build.Streamed), Params, &Error);
			Build.Streamed.Reset();
			ReleasePending(Build);
			if (!Texture)
			{
				FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
				return;
			}
			++StreamedTexturesBuilt;
			MarkReady(Build, Texture);
			return;
		}
		if (!Build.Texture)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		if (MantlePlaceAssetsPrivate::IsTextureCut(Build.Key.Variant) && Build.Texture->MipsCut == 0)
		{
			// Asked to be cut on the client, and already no larger than a low copy (or not whole blocks at 512): it is the full texture, so the records it serves
			// need no full build when something comes near (the server makes no companion for these either).
			for (const FString& Id : Build.RecordIds)
			{
				if (FRecord* Record = Records.Find(RecordKey(Id, EAssetKind::Texture, Params.Role)))
				{
					Record->bLowTexture = false;
				}
			}
		}
		Build.Detail = FString::Printf(TEXT("%s, %dx%d %s, %d mips"), MantlePlaceAssetsPrivate::RoleName(Params.Role),
			Build.Texture->GetWidth(), Build.Texture->GetHeight(), GetPixelFormatString(Build.Texture->Format), Build.Texture->Mips.Num());
		UTexture2D* Texture = FMantleRuntimeTextureBuilder::Build(MoveTemp(*Build.Texture), Params, &Error);
		Build.Texture.Reset();
		ReleasePending(Build);
		if (!Texture)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Texture);
		return;
	}

	case EAssetKind::Material:
	{
		if (!Build.Material)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		UTexture* Textures[MantlePlaceMaterialTextureCount] = {};
		int32 Bound = 0;
		for (int32 Slot = 0; Slot < MantlePlaceMaterialTextureCount; ++Slot)
		{
			const FRecord* Record = Build.TextureRecords[Slot].IsEmpty() ? nullptr : Records.Find(Build.TextureRecords[Slot]);
			const FBuild* TextureBuild = Record && Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
			// #189: the full texture when something near wants it and it is built already; else the low one, swapped later (ShowTextureDetail).
			if (const FBuild* Full = Record && Record->bWantFull && Record->FullBuild.IsSet() ? Builds.Find(Record->FullBuild.GetValue()) : nullptr;
				Full && Full->State == EBuildState::Ready && Full->Object)
			{
				TextureBuild = Full;
			}
			if (TextureBuild && TextureBuild->State == EBuildState::Ready)
			{
				Textures[Slot] = Cast<UTexture>(TextureBuild->Object.Get());
				Bound += Textures[Slot] ? 1 : 0;
			}
		}
		bool bFellBack = false;
		UMaterialInterface* Parent = FMantlePlaceMaterials::LoadPermutation(*Build.Material, &bFellBack);
		UMaterialInstanceDynamic* Instance = FMantlePlaceMaterials::BuildOnParent(Parent, *Build.Material, Textures, nullptr, NAME_None, &Error);
		Build.Detail = FString::Printf(TEXT("%s, %d textures%s"), *FMantlePlaceMaterials::PermutationName(*Build.Material),
			Bound, bFellBack ? TEXT(", on a fallback material (its permutation is missing)") : TEXT(""));
		Build.Material.Reset();
		ReleasePending(Build);
		if (!Instance)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Instance);
		return;
	}

	case EAssetKind::Sound:
	{
		if (!Build.Sound)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build here: each emitter plays the shared samples through its own
		// UMantleSoundWave. The decoded samples are the build, and stay held while the set lives.
		Build.Detail = FString::Printf(TEXT("MAU1, %d Hz, %d channel(s), %.2f s, %.1f MB decoded"), Build.Sound->SampleRate,
			Build.Sound->Channels, Build.Sound->DurationSeconds(), MantlePlaceAssetsPrivate::Megabytes(Build.Sound->GetAllocatedBytes()));
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::SkeletalMesh:
	{
		if (!Build.Skinned)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// On a transient skeleton of its own bones; nothing reads the vertices back, so the GPU
		// copy is the only one kept.
		FMantleSkinnedMeshBuildParams Params;
		Params.bOwnSkeleton = true;
		Params.bKeepCPUData = false;
		Params.Name = TEXT("MantlePlaceSkeletalMesh");
		const FMantleSkinnedMeshLOD& LOD0 = Build.Skinned->LODs[0];
		Build.Detail = FString::Printf(TEXT("MSK1, %d bones, %d vertices, %d triangles, %d sections"),
			Build.Skinned->Bones.Num(), LOD0.NumVertices(), LOD0.NumTriangles(), LOD0.Sections.Num());
		USkeletalMesh* Mesh = FMantleRuntimeSkeletalMeshBuilder::Build(*Build.Skinned, Params, &Error);
		Build.Skinned.Reset();
		ReleasePending(Build);
		if (!Mesh)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Mesh);
		return;
	}

	case EAssetKind::AnimClip:
	{
		if (!Build.Clip)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build: each SkeletalMesh samples the shared decoded keys.
		Build.Detail = FString::Printf(TEXT("MAN1, %d frames at %.0f fps (%.2f s), %d tracks, skeleton %s"), Build.Clip->FrameCount,
			Build.Clip->FrameRate, Build.Clip->GetDuration(), Build.Clip->Tracks.Num(), *Build.Clip->SkeletonHash);
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::Heightfield:
	{
		if (!Build.Heightfield)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build here: the place builder turns the heights into the terrain's chunk
		// meshes, with collision, as it spawns the Terrain entity. The decoded grid stays held.
		Build.Detail = FString::Printf(TEXT("MHF1, %d x %d samples, %g x %g cm apart, %.1f MB decoded"), Build.Heightfield->Width,
			Build.Heightfield->Height, Build.Heightfield->SpacingX, Build.Heightfield->SpacingY,
			MantlePlaceAssetsPrivate::Megabytes(Build.Heightfield->GetAllocatedBytes()));
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::TerrainWeights:
	{
		if (!Build.TerrainWeights)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// Nothing to build here either: the heaviest layer per texel is the build, and the place
		// builder hands it to the terrain's UMantleTerrainSurfaceComponent. It stays held.
		Build.Detail = FString::Printf(TEXT("terrain weights, %d x %d texels, %.1f MB"), Build.TerrainWeights->Width,
			Build.TerrainWeights->Height, MantlePlaceAssetsPrivate::Megabytes(Build.TerrainWeights->GetAllocatedBytes()));
		ReleasePending(Build);
		MarkReady(Build, nullptr);
		return;
	}

	case EAssetKind::Vehicle:
	{
		if (!Build.Vehicle)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// The body on a skeleton of its own; MantleGameplay makes the drivable definition from it.
		UMantleBuiltVehicle* Vehicle = UMantleBuiltVehicle::Build(*Build.Vehicle, GetTransientPackage(), &Error);
		const FMantleVehicleAsset& Read = *Build.Vehicle;
		Build.Detail = FString::Printf(TEXT("MVH1, %d wheels, %d bones, %d triangles, %.0f kg"), Read.Desc.Wheels.Num(), Read.Body.Bones.Num(),
			Read.Body.LODs.Num() > 0 ? Read.Body.LODs[0].NumTriangles() : 0, Read.Desc.Mass);
		Build.Vehicle.Reset();
		ReleasePending(Build);
		if (!Vehicle)
		{
			FailBuild(Build, FString::Printf(TEXT("could not be built: %s"), *Error));
			return;
		}
		MarkReady(Build, Vehicle);
		return;
	}

	case EAssetKind::Weapon:
	{
		if (!Build.Weapon)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// The document, kept: MantleGameplay builds the weapon definition from it and what it names.
		UMantleBuiltWeapon* Weapon = NewObject<UMantleBuiltWeapon>(GetTransientPackage());
		Weapon->Asset = *Build.Weapon;
		Build.Detail = FString::Printf(TEXT("MWP1, \"%s\", mesh %s, %d attachment(s), %d sound(s), %d material slot(s)"), *Weapon->Asset.Name,
			*Weapon->Asset.Mesh, Weapon->Asset.Attachments.Num(), Weapon->Asset.Sounds.Num(), Weapon->Asset.Materials.Num());
		Build.Weapon.Reset();
		ReleasePending(Build);
		MarkReady(Build, Weapon);
		return;
	}

	case EAssetKind::Wheel:
	{
		if (!Build.Wheel)
		{
			FailBuild(Build, TEXT("has nothing decoded to build"));
			return;
		}
		// The document, with the mesh and materials it names as this set built them (none off a rendering machine: a dedicated
		// server's wheel is the document alone). A mesh that did not load leaves Mesh null (the place reports it as that mesh's
		// own failure); a material that did not load is the default surface, as a vehicle part's is.
		UMantleBuiltWheel* Wheel = NewObject<UMantleBuiltWheel>(GetTransientPackage());
		Wheel->Desc = Build.Wheel->Desc;
		if (Settings.bRenderAssets)
		{
			FString Why;
			Wheel->Mesh = FindMesh(Wheel->Desc.MeshId, &Why);
			UMaterialInterface* DefaultSurface = nullptr;
			for (const FString& MaterialId : Wheel->Desc.MaterialIds)
			{
				UMaterialInterface* Material = FindMaterial(MaterialId, &Why);
				if (!Material)
				{
					if (!DefaultSurface)
					{
						DefaultSurface = FMantleAssetLibrary::Get().LoadMaterial(TEXT("ast_mat_basic"), Why);
					}
					Material = DefaultSurface;
				}
				Wheel->Materials.Add(Material);
			}
		}
		Build.Detail = FString::Printf(TEXT("MWL1, \"%s\", mesh %s, %d material slot(s), %d wheel slot(s), %s"), *Wheel->Desc.Name,
			*Wheel->Desc.MeshId, Wheel->Desc.MaterialIds.Num(), Wheel->Desc.WheelSlots.Num(),
			!Settings.bRenderAssets ? TEXT("document only") : Wheel->Mesh ? TEXT("mesh built") : TEXT("mesh not built"));
		Build.Wheel.Reset();
		ReleasePending(Build);
		MarkReady(Build, Wheel);
		return;
	}
	}
}

void FMantlePlaceAssets::OnCollisionCooked(const FBuildKey& Key, const bool bSucceeded)
{
	// Runs outside Pump (the engine's cook answers in its own task): a slow one logs itself.
	const double CookedStart = FPlatformTime::Seconds();
	++FMantleFrameWork::Current().CollisionCooked;
	ON_SCOPE_EXIT
	{
		const double Took = FPlatformTime::Seconds() - CookedStart;
		int32 HeldBack = 0;
		if (Took > SlowPumpSeconds && FMantleFrameWork::TakeLoadingLine(Took, HeldBack))
		{
			const FBuild* Done = Builds.Find(Key);
			UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS_PUMP frame %llu %.1f ms outside the pump (slowest: collision-cooked mesh %s) held_back=%d"),
				static_cast<uint64>(GFrameCounter), Took * 1000.0, Done ? *Done->Id : TEXT("-"), HeldBack);
		}
	};
	FBuild* Build = Builds.Find(Key);
	if (!Build || Build->State != EBuildState::CookingCollision)
	{
		return;
	}
	const UStaticMesh* Mesh = Cast<UStaticMesh>(Build->Object.Get());
	const UMantleMeshCollisionSource* Source = Cast<UMantleMeshCollisionSource>(Build->Object.Get());
	const UBodySetup* Body = Mesh ? Mesh->GetBodySetup() : Source ? Source->Body.Get() : nullptr;
	// bSucceeded is false when there was nothing to cook (boxes, spheres and capsules only): the body answers (CollidesAfterCook).
	if (!CollidesAfterCook(Body))
	{
		// The mesh still renders; it just does not block. Reported, never silent.
		const FString Why = TEXT("its collision could not be cooked: players and traces will pass through it");
		UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL mesh %s: %s"), *Build->Id, *Why);
		CollisionErrors.Add(FMantleParseError{ FString::Printf(TEXT("uploaded mesh %s"), *Build->Id), Why });
	}
	else
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS collision ready mesh %s (%s%s)"), *Build->Id, *MantlePlaceAssetsPrivate::DescribeCookedCollision(Body),
			bSucceeded ? TEXT("") : TEXT(", nothing to cook"));
	}
	MarkReady(*Build, Build->Object.Get());
}

void FMantlePlaceAssets::UnpinBuilt(FBuild& Build)
{
	if (Build.bPinned && Build.Key.Kind != EAssetKind::Nanite)
	{
		Store->Unpin(Build.Key.Hash);
		Build.bPinned = false;
	}
}

void FMantlePlaceAssets::MarkReady(FBuild& Build, UObject* Object)
{
	Build.Object = Object;
	Build.State = EBuildState::Ready;
	Build.Times.Built = FPlatformTime::Seconds();
	if (TArray<FString> Waiting; Build.Key.Kind == EAssetKind::Texture && FullWaiting.RemoveAndCopyValue(Build.Key, Waiting))
	{
		FullReady.Append(MoveTemp(Waiting));
	}
	const EAssetKind BuiltKind = Build.Key.Kind;
	if (BuiltKind == EAssetKind::Mesh || BuiltKind == EAssetKind::Material || BuiltKind == EAssetKind::Texture)
	{
		FLastBuilt& Last = LastBuilt[BuiltKind == EAssetKind::Mesh ? 0 : BuiltKind == EAssetKind::Material ? 1 : 2];
		Last.Id = Build.Id;
		Last.Times = Build.Times;
	}
	UnpinBuilt(Build);
	if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Object); Mesh && Build.Key.Kind == EAssetKind::Mesh)
	{
		// A reused mesh may have been made solid after it was built.
		Build.bSolid = (Build.Key.Variant & 1) != 0 || CollidesAfterCook(Mesh->GetBodySetup());
	}
	Build.Times.Solid = Build.bSolid ? Build.Times.Built : 0.0;
	if (const UTexture2D* Texture = Cast<UTexture2D>(Object); Texture && Build.TextureBytes == 0)
	{
		// What it holds on the card: the mips it uploaded (the Textures setting may have left the top ones out).
		Build.TextureBytes = Texture->CalcTextureMemorySizeEnum(TMC_ResidentMips);
		HeldTextureBytes += Build.TextureBytes;
	}
	if (Build.Key.Kind == EAssetKind::Nanite && !Build.bReused)
	{
		++NaniteFilesBuiltCount;
	}
	if (Build.Key.Kind != EAssetKind::Material && Build.Key.Kind != EAssetKind::MeshCollision && Object)
	{
		const FString ObjectKey = FString::Printf(TEXT("%s:%d:%d"), *Build.Key.Hash.ToHex(),
			static_cast<int32>(Build.Key.Kind), static_cast<int32>(Build.Key.Variant));
		TMap<FString, TWeakObjectPtr<UObject>>& Built = MantlePlaceAssetsPrivate::GBuiltObjects;
		// Nothing in it dies but at a garbage collection, so it is gone through once after each, not at every build while thousands are alive.
		static double SweptAfterGC = 0.0;
		const double LastGC = GetLastGCTime();
		const bool bSweep = Built.Num() >= 4096 && LastGC > SweptAfterGC;
		SweptAfterGC = bSweep ? LastGC : SweptAfterGC;
		if (bSweep)
		{
			const double SweepStart = FPlatformTime::Seconds();
			// Forget what has been collected since, so the map tracks what is alive, not every hash ever loaded.
			for (auto It = Built.CreateIterator(); It; ++It)
			{
				if (!It.Value().IsValid())
				{
					It.RemoveCurrent();
				}
			}
			++PumpTimes.Sweeps;
			PumpTimes.SweepSeconds += FPlatformTime::Seconds() - SweepStart;
		}
		Built.Add(ObjectKey, Object);
	}
	const TCHAR* Source = Build.bReused ? TEXT("reused") : Build.bFromCache ? TEXT("from cache") : TEXT("downloaded");
	UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS built %s %s: %s (%s, %lld bytes, %s)"),
		KindName(Build.Key.Kind), *FString::Join(Build.RecordIds, TEXT(",")), *Build.Detail, *Build.Key.Hash.ToString(), Build.Ref.Bytes, Source);
	// A mesh that is ready (built, or reused from an earlier set) reads no Nanite file any more.
	if (Build.Key.Kind == EAssetKind::Mesh && !Build.NaniteRecord.IsEmpty())
	{
		DropNaniteFileIfUnused(Build.NaniteRecord, Build.Key);
	}
}

void FMantlePlaceAssets::FailBuild(FBuild& Build, const FString& Error)
{
	// #189: a cell texture's low file that could not be had (a download that failed again after a fresh URL, a hash or a decode that failed) is not the texture
	// failing. Its records leave this build and are resolved again, and ApplyResolved builds them from the full file (bLowFailed). Only the records change here:
	// FailBuild runs inside the build loop, which no build may be added to.
	if (Build.Key.Kind == EAssetKind::Texture)
	{
		for (TPair<FString, FRecord>& Pair : Records)
		{
			FRecord& Record = Pair.Value;
			if (!Record.bLowTexture || Record.bFailed || !Record.Build.IsSet() || Record.Build.GetValue() != Build.Key)
			{
				continue;
			}
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_PLACE_ASSETS texture %s: its low file %s; building it from the full file"), *Record.Id, *Error);
			Build.RecordIds.Remove(Record.Id);
			Record.bLowFailed = true;
			Record.bLowTexture = false;
			Record.bWantFull = false;
			Record.bFullShown = false;
			Record.FullBuild.Reset();
			Record.Build.Reset();
			Record.bResolved = false;
			Record.bResolving = false;
			Record.NextResolveAt = 0.0;
			ResolveWaiting.Add(Pair.Key);
		}
	}
	Build.State = EBuildState::Failed;
	Build.Error = Error;
	// Nothing will read a failed build's file, Nanite included.
	if (Build.bPinned)
	{
		Store->Unpin(Build.Key.Hash);
		Build.bPinned = false;
	}
	Build.Bytes.Reset();
	Build.MeshV2.Reset();
	Build.Prepared.Reset();
	Build.Collision.Reset();
	Build.NaniteRead.Reset();
	Build.Texture.Reset();
	Build.Streamed.Reset();
	Build.Material.Reset();
	Build.Sound.Reset();
	Build.Skinned.Reset();
	Build.Clip.Reset();
	Build.Heightfield.Reset();
	Build.TerrainWeights.Reset();
	Build.Vehicle.Reset();
	Build.Weapon.Reset();
	Build.Wheel.Reset();
	Build.LumenFile.Reset();
	ReleaseNaniteFile(Build);
	Build.VoxelFile.Reset();
	ReleasePending(Build);
	// A mesh that failed reads no Nanite file either.
	if (Build.Key.Kind == EAssetKind::Mesh && !Build.NaniteRecord.IsEmpty())
	{
		DropNaniteFileIfUnused(Build.NaniteRecord, Build.Key);
	}
	if (Build.Key.Kind == EAssetKind::Lumen)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Lumen data %s not present: it %s"), *FString::Join(Build.RecordIds, TEXT(",")), *Error);
		return;
	}
	if (Build.Key.Kind == EAssetKind::Nanite)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_PLACE_ASSETS Nanite data %s not present: it %s"), *FString::Join(Build.RecordIds, TEXT(",")), *Error);
		return;
	}
	if (!Build.RecordIds.IsEmpty())
	{
		// A collision part is the mesh failing to be made solid, and is told as the mesh.
		UE_LOG(LogMantle, Error, TEXT("MANTLE_PLACE_ASSETS FAIL %s %s: %s"), KindName(Build.Key.Kind == EAssetKind::MeshCollision ? EAssetKind::Mesh : Build.Key.Kind),
			*FString::Join(Build.RecordIds, TEXT(",")), *Error);
	}
}

void FMantlePlaceAssets::ReleasePending(FBuild& Build)
{
	PendingBuildBytes -= Build.PendingBytes;
	Build.PendingBytes = 0;
}

void FMantlePlaceAssets::DropNaniteFileIfUnused(const FString& NaniteRecordKey, const FBuildKey& Current)
{
	// A Nanite file is the whole mesh's Nanite data, up to 100 MB inflated: kept only while a mesh that names it still has to read it.
	// A mesh record needs it until its build has run (a record not resolved yet, or its build not past Building, still does).
	const double WalkStart = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		++PumpTimes.NaniteWalks;
		PumpTimes.NaniteWalkSeconds += FPlatformTime::Seconds() - WalkStart;
	};
	for (const FString& MeshId : NaniteMeshesNaming(NaniteRecordKey))
	{
		const FRecord* MeshRecord = Records.Find(RecordKey(MeshId, EAssetKind::Mesh, EMantleTextureRole::Color));
		if (!MeshRecord || MeshRecord->bFailed)
		{
			continue;
		}
		if (!MeshRecord->Build.IsSet())
		{
			return;
		}
		const FBuild* MeshBuild = Builds.Find(MeshRecord->Build.GetValue());
		if (MeshBuild && MeshBuild->Key == Current)
		{
			continue;
		}
		if (MeshBuild && MeshBuild->State <= EBuildState::Building)
		{
			return;
		}
	}
	const FRecord* NaniteRecord = Records.Find(NaniteRecordKey);
	FBuild* NaniteBuild = NaniteRecord && NaniteRecord->Build.IsSet() ? Builds.Find(NaniteRecord->Build.GetValue()) : nullptr;
	// Only a file that has been handed over; one still being unpacked is dropped when it becomes Ready (BuildOne).
	if (NaniteBuild && NaniteBuild->State == EBuildState::Ready)
	{
		ReleaseNaniteFile(*NaniteBuild);
	}
}

void FMantlePlaceAssets::ReleaseNaniteFile(FBuild& NaniteBuild)
{
	NaniteHeldBytes -= NaniteBuild.NaniteHeld;
	NaniteBuild.NaniteHeld = 0;
	NaniteBuild.NaniteFile.Reset();
	NaniteBuild.NaniteTable.Reset();
}
