// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "IO/IoChunkId.h"

/** The IO chunk ids Mantle's own dispatcher backends hand out: a 4-byte magic of the backend's own, a counter, and the bulk data type. */
namespace MantleChunkId
{
	inline FIoChunkId Make(const uint32 Magic, const uint32 Counter)
	{
		uint8 Id[12] = {};
		FMemory::Memcpy(Id, &Magic, sizeof(uint32));
		FMemory::Memcpy(Id + 4, &Counter, sizeof(uint32));
		Id[11] = static_cast<uint8>(EIoChunkType::BulkData);
		FIoChunkId ChunkId;
		ChunkId.Set(Id, sizeof(Id));
		return ChunkId;
	}

	/** The counter of an id Make made with this magic; false for any other id. */
	inline bool TryGetCounter(const uint32 Magic, const FIoChunkId& ChunkId, uint32& OutCounter)
	{
		uint32 Found = 0;
		FMemory::Memcpy(&Found, ChunkId.GetData(), sizeof(uint32));
		if (Found != Magic || ChunkId.GetChunkType() != EIoChunkType::BulkData)
		{
			return false;
		}
		FMemory::Memcpy(&OutCounter, ChunkId.GetData() + 4, sizeof(uint32));
		return true;
	}
}
