// Copyright Joshua Eger. All Rights Reserved.
#include "MantleDistanceFieldSource.h"

#include "Containers/Ticker.h"
#include "Camera/PlayerCameraManager.h"
#include "DistanceFieldAtlas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IO/IoDispatcher.h"
#include "IO/IoDispatcherBackend.h"
#include "MantleDistanceFieldRefresh.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "Misc/ScopeLock.h"
#include "Serialization/BulkData.h"
#include "UObject/WeakObjectPtrTemplates.h"

DEFINE_LOG_CATEGORY_STATIC(LogMantleDistanceFields, Log, All);

// As MantleRuntimeStaticMeshBuilder.cpp does for the Nanite pages: a bulk data's chunk id and range are private and nothing public sets them.
UE_DEFINE_PRIVATE_MEMBER_PTR(FIoChunkId, GMantleDistanceFieldChunkIdPtr, FBulkData, BulkChunkId);
UE_DEFINE_PRIVATE_MEMBER_PTR(UE::BulkData::Private::FBulkMetaData, GMantleDistanceFieldMetaPtr, FBulkData, BulkMeta);

struct FMantleDistanceFieldSource::FState
{
	struct FStore
	{
		FBytes Bytes;
		TWeakObjectPtr<UStaticMesh> Mesh;
		bool bGone = false;
	};

	mutable FCriticalSection Lock;
	TMap<uint32, FStore> Stores;
	uint32 NextCounter = 1;
	FMantleDistanceFieldStats Stats;
	bool bMounted = false;
	int64 LastLogged = 0;
};

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleDistanceFieldSourcePrivate
{
	using FState = FMantleDistanceFieldSource::FState;

	/** As the Nanite pages' ids, with a magic of their own ("MNDF"). */
	constexpr uint32 ChunkMagic = 0x46444E4D;
	constexpr float PruneSeconds = 5.0f;
	constexpr float RefreshSeconds = 0.25f;

	FIoChunkId MakeChunkId(const uint32 Counter)
	{
		uint8 Id[12] = {};
		FMemory::Memcpy(Id, &ChunkMagic, sizeof(uint32));
		FMemory::Memcpy(Id + 4, &Counter, sizeof(uint32));
		Id[11] = static_cast<uint8>(EIoChunkType::BulkData);
		FIoChunkId ChunkId;
		ChunkId.Set(Id, sizeof(Id));
		return ChunkId;
	}

	bool TryGetCounter(const FIoChunkId& ChunkId, uint32& OutCounter)
	{
		uint32 Magic = 0;
		FMemory::Memcpy(&Magic, ChunkId.GetData(), sizeof(uint32));
		FMemory::Memcpy(&OutCounter, ChunkId.GetData() + 4, sizeof(uint32));
		return Magic == ChunkMagic && ChunkId.GetChunkType() == EIoChunkType::BulkData;
	}

	/** Has the global distance field made anew once the finer mips around a camera that jumped are in (FMantleDistanceFieldRefresh). */
	void RefreshAfterJump(FMantleDistanceFieldRefresh& Refresh, const int64 Served)
	{
		const UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
		const APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
		if (!Player || !Player->PlayerCameraManager || !Refresh.Step(FPlatformTime::Seconds(), Player->PlayerCameraManager->GetCameraLocation(), Served))
		{
			return;
		}
		static IConsoleVariable* const Once = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AOGlobalDistanceFieldForceUpdateOnce"));
		if (Once)
		{
			Once->Set(1);
			UE_LOG(LogMantleDistanceFields, Log, TEXT("MANTLE_DISTANCE_FIELDS the camera jumped: global distance field made anew"));
		}
	}

	/** Every read is answered where it is claimed, on the dispatcher's thread: it is one copy of at most a few megabytes. */
	class FFieldBackend final : public IIoDispatcherBackend
	{
	public:
		explicit FFieldBackend(const TSharedRef<FState, ESPMode::ThreadSafe>& InState)
			: State(InState)
		{
		}

		virtual void Initialize(TSharedRef<const FIoDispatcherBackendContext> InContext) override
		{
			Context = InContext;
		}

		virtual void Shutdown() override
		{
			Context.Reset();
		}

		virtual void ResolveIoRequests(FIoRequestList Requests, FIoRequestList& OutUnresolved) override
		{
			bool bAny = false;
			while (FIoRequestImpl* Request = Requests.PopHead())
			{
				uint32 Counter = 0;
				if (!TryGetCounter(Request->ChunkId, Counter))
				{
					OutUnresolved.AddTail(Request);
					continue;
				}
				Answer(*Request, Counter);
				Request->NextRequest = nullptr;
				(Tail ? Tail->NextRequest : Head) = Request;
				Tail = Request;
				bAny = true;
			}
			if (bAny && Context.IsValid())
			{
				Context->WakeUpDispatcherThreadDelegate.Execute();
			}
		}

		virtual FIoRequestImpl* GetCompletedIoRequests() override
		{
			FIoRequestImpl* const Done = Head;
			Head = nullptr;
			Tail = nullptr;
			return Done;
		}

		virtual void CancelIoRequest(FIoRequestImpl* Request) override
		{
		}

		virtual void UpdatePriorityForIoRequest(FIoRequestImpl* Request) override
		{
		}

		virtual bool DoesChunkExist(const FIoChunkId& ChunkId) const override
		{
			return Find(ChunkId).IsValid();
		}

		virtual TIoStatusOr<uint64> GetSizeForChunk(const FIoChunkId& ChunkId) const override
		{
			const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Bytes = Find(ChunkId);
			if (!Bytes.IsValid())
			{
				return FIoStatus(EIoErrorCode::NotFound);
			}
			return static_cast<uint64>(Bytes->Num());
		}

		virtual TIoStatusOr<FIoMappedRegion> OpenMapped(const FIoChunkId& ChunkId, const FIoReadOptions& Options) override
		{
			return FIoStatus(EIoErrorCode::NotFound);
		}

		virtual const TCHAR* GetName() const override
		{
			return TEXT("MantleDistanceFields");
		}

	private:
		TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Find(const FIoChunkId& ChunkId) const
		{
			uint32 Counter = 0;
			if (!TryGetCounter(ChunkId, Counter))
			{
				return nullptr;
			}
			FScopeLock ScopeLock(&State->Lock);
			const FState::FStore* Store = State->Stores.Find(Counter);
			return Store ? Store->Bytes.ToSharedPtr() : nullptr;
		}

		void Answer(FIoRequestImpl& Request, const uint32 Counter)
		{
			const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Bytes = Find(Request.ChunkId);
			const uint64 Offset = Request.Options.GetOffset();
			const uint64 Held = Bytes.IsValid() ? static_cast<uint64>(Bytes->Num()) : 0;
			uint64 Size = Request.Options.GetSize();
			if (Size == ~uint64(0))
			{
				Size = Offset < Held ? Held - Offset : 0;
			}
			const bool bHeld = Size > 0 && Offset <= Held && Size <= Held - Offset;
			if (Size > 0)
			{
				Request.CreateBuffer(Size);
				if (bHeld)
				{
					FMemory::Memcpy(Request.GetBuffer().GetData(), Bytes->GetData() + Offset, Size);
				}
				else
				{
					FMemory::Memset(Request.GetBuffer().GetData(), 0xFF, Size);
				}
			}
			if (!bHeld)
			{
				Request.SetFailed();
			}
			FScopeLock ScopeLock(&State->Lock);
			State->Stats.Served += bHeld ? 1 : 0;
			State->Stats.BytesServed += bHeld ? static_cast<int64>(Size) : 0;
			State->Stats.Refused += bHeld ? 0 : 1;
		}

		TSharedRef<FState, ESPMode::ThreadSafe> State;
		TSharedPtr<const FIoDispatcherBackendContext> Context;

		// The answered reads the dispatcher has not collected yet: only its own thread touches them.
		FIoRequestImpl* Head = nullptr;
		FIoRequestImpl* Tail = nullptr;
	};
}

FMantleDistanceFieldSource::FMantleDistanceFieldSource()
	: State(MakeShared<FState, ESPMode::ThreadSafe>())
{
}

FMantleDistanceFieldSource& FMantleDistanceFieldSource::Get()
{
	static FMantleDistanceFieldSource* Source = new FMantleDistanceFieldSource();
	return *Source;
}

void FMantleDistanceFieldSource::Attach(FDistanceFieldVolumeData& Field, const FBytes& Bytes, UStaticMesh* Mesh)
{
#if WITH_EDITOR
	Field.StreamableMips.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Field.StreamableMips.Realloc(Bytes->Num()), Bytes->GetData(), Bytes->Num());
	Field.StreamableMips.Unlock();
#else
	FByteBulkData& Streamed = Field.StreamableMips;
	Streamed.*GMantleDistanceFieldChunkIdPtr = Register(Bytes, Mesh);
	UE::BulkData::Private::FBulkMetaData& Meta = Streamed.*GMantleDistanceFieldMetaPtr;
	Meta.SetSize(Bytes->Num());
	Meta.SetOffset(0);
	Streamed.SetBulkDataFlags(BULKDATA_UsesIoDispatcher);
#endif
}

FIoChunkId FMantleDistanceFieldSource::Register(const FBytes& Bytes, UStaticMesh* Mesh)
{
	using namespace MantleDistanceFieldSourcePrivate;
	check(IsInGameThread());

	uint32 Counter = 0;
	bool bMountNow = false;
	{
		FScopeLock ScopeLock(&State->Lock);
		Counter = State->NextCounter++;
		State->Stores.Add(Counter, FState::FStore{ Bytes, TWeakObjectPtr<UStaticMesh>(Mesh) });
		++State->Stats.Fields;
		State->Stats.BytesHeld += Bytes->Num();
		bMountNow = !State->bMounted;
		State->bMounted = true;
	}
	if (bMountNow)
	{
		FIoDispatcher::Get().Mount(MakeShared<FFieldBackend>(State));
		FTSTicker::GetCoreTicker().AddTicker(TEXT("MantleDistanceFieldSource"), PruneSeconds, [this](float)
		{
			Prune();
			const FMantleDistanceFieldStats Stats = GetStats();
			if (Stats.Served != State->LastLogged)
			{
				State->LastLogged = Stats.Served;
				UE_LOG(LogMantleDistanceFields, Log, TEXT("MANTLE_DISTANCE_FIELDS %lld finer mips streamed in so far (%.1f MB), refused %lld; %d fields held (%.1f MB of ordinary memory)"),
					Stats.Served, Stats.BytesServed / 1048576.0, Stats.Refused, Stats.Fields, Stats.BytesHeld / 1048576.0);
			}
			return true;
		});
		FTSTicker::GetCoreTicker().AddTicker(TEXT("MantleDistanceFieldRefresh"), RefreshSeconds, [this, Refresh = FMantleDistanceFieldRefresh()](float) mutable
		{
			RefreshAfterJump(Refresh, GetStats().Served);
			return true;
		});
	}
	return MakeChunkId(Counter);
}

int32 FMantleDistanceFieldSource::Prune()
{
	check(IsInGameThread());
	FScopeLock ScopeLock(&State->Lock);
	int32 Dropped = 0;
	for (auto It = State->Stores.CreateIterator(); It; ++It)
	{
		FState::FStore& Store = It.Value();
		if (Store.bGone)
		{
			--State->Stats.Fields;
			State->Stats.BytesHeld -= Store.Bytes->Num();
			It.RemoveCurrent();
			++Dropped;
		}
		else
		{
			Store.bGone = !Store.Mesh.IsValid();
		}
	}
	return Dropped;
}

FMantleDistanceFieldStats FMantleDistanceFieldSource::GetStats() const
{
	FScopeLock ScopeLock(&State->Lock);
	return State->Stats;
}
