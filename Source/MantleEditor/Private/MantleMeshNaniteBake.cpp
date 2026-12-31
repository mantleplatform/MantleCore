// Copyright Joshua Eger. All Rights Reserved.
#include "MantleMeshNaniteBake.h"

#include "MantleNaniteSideFile.h"
#include "MantleRuntime.h"

#include "Engine/NaniteAssemblyData.h"
#include "Engine/StaticMesh.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Matrix3x4.h"
#include "Misc/Compression.h"
#include "Async/ParallelFor.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/EngineVersion.h"
#include "Rendering/NaniteResources.h"
#include "RenderUtils.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "zlib.h"
THIRD_PARTY_INCLUDES_END

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleMeshNaniteBakePrivate
{
	void SetReason(FString* OutReason, const FString& Reason)
	{
		if (OutReason)
		{
			*OutReason = Reason;
		}
	}

	/** An array as FArchive's TArray writes one (int32 count, then each item), refusing on load a count the bytes left cannot hold. */
	template <typename T, typename FItem>
	void SerializeArray(FArchive& Ar, TArray<T>& Items, const int64 MinItemBytes, FItem&& Item)
	{
		int32 Num = Items.Num();
		Ar << Num;
		if (Ar.IsLoading())
		{
			if (Ar.IsError() || Num < 0 || static_cast<int64>(Num) * MinItemBytes > Ar.TotalSize() - Ar.Tell())
			{
				Ar.SetError();
				return;
			}
			Items.SetNum(Num);
		}
		for (T& Each : Items)
		{
			Item(Ar, Each);
		}
	}

	template <typename T>
	void SerializePlainArray(FArchive& Ar, TArray<T>& Items)
	{
		SerializeArray(Ar, Items, sizeof(T), [](FArchive& InAr, T& Each) { InAr << Each; });
	}

	/** The engine's operator<< for each (NaniteResources.cpp), which it does not export: the same fields in the same order. */
	void SerializeNode(FArchive& Ar, Nanite::FPackedHierarchyNode& Node)
	{
		for (uint32 Index = 0; Index < NANITE_MAX_BVH_NODE_FANOUT; ++Index)
		{
			Ar << Node.LODBounds[Index];
			Ar << Node.Misc0[Index].BoxBoundsCenter;
			Ar << Node.Misc0[Index].MinLODError_MaxParentLODError;
			Ar << Node.Misc1[Index].BoxBoundsExtent;
			Ar << Node.Misc1[Index].ChildStartReference;
			Ar << Node.Misc2[Index].ResourcePageRangeKey;
			Ar << Node.Misc2[Index].GroupPartSize_AssemblyPartIndex;
			Ar << Node.Misc2[Index].NumBones_BoneIndicesOffset;
		}
	}

	void SerializePage(FArchive& Ar, Nanite::FPageStreamingState& Page)
	{
		Ar << Page.BulkOffset;
		Ar << Page.BulkSize;
		Ar << Page.PageSize;
		Ar << Page.DependenciesStart;
		Ar << Page.DependenciesNum;
		Ar << Page.MaxHierarchyDepth;
		Ar << Page.Flags;
	}

	/**
	 * Whether Resources' page table describes its RootData and StreamedBytes of streamed pages. The engine's encoder (NaniteEncode.cpp:1004-1050)
	 * appends each page's fixup chunk and page to RootData (pages below NumRootPages) or to the streamed bytes (the rest), in page order, and
	 * records BulkOffset (where it started) and BulkSize (what it appended), so each page starts where the one before it in its block ends and
	 * the last one ends at the block's end. PageSize is the page without its fixup chunk. Sums are 64-bit: the fields are uint32.
	 */
	bool PageTableFits(const Nanite::FResources& Resources, const int64 StreamedBytes, FString& OutReason)
	{
		const int32 NumPages = Resources.PageStreamingStates.Num();
		if (Resources.NumRootPages == 0)
		{
			OutReason = TEXT("it has no root pages");
			return false;
		}
		if (static_cast<int64>(Resources.NumRootPages) > NumPages)
		{
			OutReason = TEXT("its page table has fewer pages than root pages");
			return false;
		}
		int64 RootEnd = 0;
		int64 StreamedEnd = 0;
		for (int32 Index = 0; Index < NumPages; ++Index)
		{
			const Nanite::FPageStreamingState& Page = Resources.PageStreamingStates[Index];
			const bool bRoot = static_cast<uint32>(Index) < Resources.NumRootPages;
			int64& End = bRoot ? RootEnd : StreamedEnd;
			if (static_cast<int64>(Page.BulkOffset) != End || Page.BulkSize == 0 || Page.PageSize > Page.BulkSize)
			{
				OutReason = FString::Printf(TEXT("its page %d does not start where the page before it ends (%s pages)"), Index, bRoot ? TEXT("root") : TEXT("streamed"));
				return false;
			}
			End += Page.BulkSize;
		}
		if (RootEnd != Resources.RootData.Num() || StreamedEnd != StreamedBytes)
		{
			OutReason = FString::Printf(TEXT("its pages end at %lld (root) and %lld (streamed), but it holds %d and %lld bytes"), RootEnd, StreamedEnd, Resources.RootData.Num(), StreamedBytes);
			return false;
		}
		return true;
	}

	/**
	 * The mesh's streamed pages as bytes. The editor puts them in its derived-data cache once a mesh is built and drops its own copy
	 * (StaticMesh.cpp:4375-4394, :4492); the engine's own call brings them back (NaniteResources.cpp:571), after which the bulk data is in memory.
	 * A mesh without streamed pages gives none.
	 */
	bool FetchStreamedPages(const UObject* Owner, Nanite::FResources& Resources, TArray<uint8>& OutPages, FString& OutReason)
	{
		OutPages.Reset();
		if (!Resources.HasStreamingData())
		{
			return true;
		}
		// The cache answers on a worker thread. This waits for that answer, not for a size: it gives up only if the cache never answers.
		constexpr double WaitSeconds = 120.0;
		const double Deadline = FPlatformTime::Seconds() + WaitSeconds;
		bool bFailed = false;
		while (!Resources.RebuildBulkDataFromCacheAsync(Owner, bFailed))
		{
			if (FPlatformTime::Seconds() > Deadline)
			{
				OutReason = TEXT("the editor's cache did not give back its streamed Nanite pages");
				return false;
			}
			FPlatformProcess::Sleep(0.005f);
		}
		if (bFailed || !Resources.StreamablePages.IsBulkDataLoaded() || Resources.StreamablePages.GetBulkDataSize() <= 0)
		{
			OutReason = TEXT("the editor's cache could not give back its streamed Nanite pages");
			return false;
		}
		const int64 Bytes = Resources.StreamablePages.GetBulkDataSize();
		if (Bytes > MAX_int32)
		{
			// A type bound (a TArray holds at most 2 GiB), not an upload limit.
			OutReason = TEXT("its streamed Nanite pages are too large to hold");
			return false;
		}
		const uint8* Data = static_cast<const uint8*>(Resources.StreamablePages.LockReadOnly());
		OutPages.Append(Data, static_cast<int32>(Bytes));
		Resources.StreamablePages.Unlock();
		return true;
	}

	/** Nanite::FResources::SerializeInternal from RootData on (the flags are the caller's, the streamed pages are left out), then TangentPrecision (always written as 0). */
	void SerializeBody(FArchive& Ar, Nanite::FResources& Resources)
	{
		// Bytes in one go: the same layout as one at a time.
		int32 RootBytes = Resources.RootData.Num();
		Ar << RootBytes;
		if (Ar.IsLoading())
		{
			if (Ar.IsError() || RootBytes < 0 || RootBytes > Ar.TotalSize() - Ar.Tell())
			{
				Ar.SetError();
				return;
			}
			Resources.RootData.SetNumUninitialized(RootBytes);
		}
		Ar.Serialize(Resources.RootData.GetData(), RootBytes);
		SerializeArray(Ar, Resources.PageStreamingStates, 20, [](FArchive& InAr, Nanite::FPageStreamingState& Page) { SerializePage(InAr, Page); });
		SerializeArray(Ar, Resources.HierarchyNodes, sizeof(Nanite::FPackedHierarchyNode),
			[](FArchive& InAr, Nanite::FPackedHierarchyNode& Node) { SerializeNode(InAr, Node); });
		SerializePlainArray(Ar, Resources.HierarchyRootOffsets);
		SerializePlainArray(Ar, Resources.PageDependencies);
		SerializeArray(Ar, Resources.AssemblyTransforms, 48, [](FArchive& InAr, FMatrix3x4& Transform) { InAr << Transform; });
		SerializePlainArray(Ar, Resources.AssemblyBoneAttachmentData);
		SerializePlainArray(Ar, Resources.BoneIndices);
		SerializeArray(Ar, Resources.PageRangeLookup, 4, [](FArchive& InAr, Nanite::FPageRangeKey& Key) { InAr << Key.Value; });
		Ar << Resources.MeshBounds;
		Ar << Resources.NumRootPages;
		Ar << Resources.PositionPrecision;
		Ar << Resources.NormalPrecision;
		Ar << Resources.NumInputTriangles;
		Ar << Resources.NumInputVertices;
		Ar << Resources.NumClusters;
		Ar << Resources.VoxelMaterialsMask;
		Ar << Resources.NumInputCurves;
		// Field 25 is always written as 0 (nanite-v2.md): the engine does not store TangentPrecision (FResources::SerializeInternal,
		// NaniteResources.cpp, writes everything up to NumInputCurves and not this), so a Nanite build read back from the derived-data
		// cache reports 0 while a fresh build of a mesh with explicit tangents reports 7 (NaniteEncode.cpp:1478-1484). The pages carry
		// their own precision per cluster and nothing reads this member at runtime, so writing the build's value would only make the same
		// mesh give different bytes (and a different upload hash) depending on how warm the cache was. A file that holds another number
		// (an older one) is read as it is; readers ignore it.
		int32 TangentPrecision = 0;
		Ar << TangentPrecision;
		if (Ar.IsLoading())
		{
			Resources.TangentPrecision = TangentPrecision;
		}
	}
}

FString FMantleMeshNaniteFile::EngineTag()
{
	return FEngineVersion::Current().ToString(EVersionComponent::Changelist);
}

int64 FMantleMeshNaniteFile::MaxRawBytes()
{
	return FMantleNaniteSideFile::MaxInflatedBytes;
}

bool FMantleMeshNaniteFile::Pack(const TConstArrayView<uint8> Mnd1, TArray<uint8>& OutContainer, FString& OutReason)
{
	OutContainer.Reset();
	if (Mnd1.Num() == 0 || Mnd1.Num() > MaxRawBytes())
	{
		OutReason = Mnd1.Num() == 0 ? FString(TEXT("there is no Nanite data to pack"))
			: FString::Printf(TEXT("its Nanite data is %.0f MiB before compression, over the %.0f MiB a file may inflate to"),
				Mnd1.Num() / (1024.0 * 1024.0), MaxRawBytes() / (1024.0 * 1024.0));
		return false;
	}
	// Where the head ends and how long each streamed page is: the file's own page table (Read checks it against both blocks). The mesh tag is
	// the file's own: this packs what Write made, it does not compare it with a mesh. Read exactly as the archive wrote them (an int32 length
	// that counts the terminating 0, then that many 8-bit characters; 0 is an empty string). A tag written in UTF-16 (a negative length) is
	// refused: Mantle's are always ASCII ("sha256:<hex>").
	FString Tag;
	{
		int32 Offset = 8;
		for (int32 Part = 0; Part < 2; ++Part)
		{
			int32 Length = -1;
			if (Offset + 4 <= Mnd1.Num())
			{
				FMemory::Memcpy(&Length, Mnd1.GetData() + Offset, 4);
			}
			if (Mnd1.Num() < 12 || FMemory::Memcmp(Mnd1.GetData(), "MND1", 4) != 0 || Length < 0 || Length > 1024 || Offset + 4 + Length > Mnd1.Num())
			{
				OutReason = TEXT("it is not an MND1 file");
				return false;
			}
			if (Part == 1 && Length > 0)
			{
				Tag = FString(Length - 1, reinterpret_cast<const ANSICHAR*>(Mnd1.GetData() + Offset + 4));
			}
			Offset += 4 + Length;
		}
	}
	Nanite::FResources Resources;
	TArray<int32> Slots;
	int64 HeadEnd = 0;
	FString Why;
	if (!Read(Mnd1, Tag, Resources, Slots, &Why, nullptr, &HeadEnd) || Mnd1.Num() < 8 || Mnd1[4] != FormatVersion)
	{
		OutReason = Why.IsEmpty() ? FString(TEXT("it is not an MND1 version 2 file")) : FString::Printf(TEXT("it %s"), *Why);
		return false;
	}
	const int32 NumStreamed = Resources.PageStreamingStates.Num() - static_cast<int32>(Resources.NumRootPages);
	// Piece 0: the head. Pieces 1 to NumStreamed: one streamed page each, in page order (the block starts after its 4-byte length word).
	struct FSpan
	{
		int64 Start;
		int64 Length;
	};
	TArray<FSpan> Spans;
	Spans.Add({ 0, HeadEnd });
	int64 BlockStart = HeadEnd + 4;
	for (int32 Index = 0; Index < NumStreamed; ++Index)
	{
		const Nanite::FPageStreamingState& Page = Resources.PageStreamingStates[Resources.NumRootPages + Index];
		Spans.Add({ BlockStart + Page.BulkOffset, static_cast<int64>(Page.BulkSize) });
	}
	// Each piece is a zlib stream of its own at the default level (FCompression's NAME_Zlib), compressed in parallel: they share nothing.
	TArray<TArray<uint8>> Packed;
	Packed.SetNum(Spans.Num());
	TArray<uint8> Failed;
	Failed.SetNumZeroed(Spans.Num());
	ParallelFor(Spans.Num(), [&](const int32 Piece)
	{
		const FSpan& Span = Spans[Piece];
		const int32 Bound = FCompression::CompressMemoryBound(NAME_Zlib, static_cast<int32>(Span.Length));
		Packed[Piece].SetNumUninitialized(Bound);
		int32 PackedBytes = Bound;
		if (!FCompression::CompressMemory(NAME_Zlib, Packed[Piece].GetData(), PackedBytes, Mnd1.GetData() + Span.Start, static_cast<int32>(Span.Length)))
		{
			Failed[Piece] = 1;
			return;
		}
		Packed[Piece].SetNum(PackedBytes, EAllowShrinking::No);
	});
	if (Failed.Contains(1))
	{
		OutReason = TEXT("it could not be compressed");
		return false;
	}
	int64 Total = 8 + 8 * static_cast<int64>(Spans.Num());
	for (const TArray<uint8>& Piece : Packed)
	{
		Total += Piece.Num();
	}
	if (Total > MAX_int32)
	{
		OutReason = TEXT("its container does not fit in memory");
		return false;
	}
	OutContainer.Reserve(static_cast<int32>(Total));
	const auto PutU32 = [&OutContainer](const uint32 Value)
	{
		OutContainer.Add(static_cast<uint8>(Value));
		OutContainer.Add(static_cast<uint8>(Value >> 8));
		OutContainer.Add(static_cast<uint8>(Value >> 16));
		OutContainer.Add(static_cast<uint8>(Value >> 24));
	};
	OutContainer.Append(reinterpret_cast<const uint8*>("MNZ2"), 4);
	PutU32(static_cast<uint32>(Spans.Num()));
	for (int32 Piece = 0; Piece < Spans.Num(); ++Piece)
	{
		PutU32(static_cast<uint32>(Packed[Piece].Num()));
		PutU32(static_cast<uint32>(Spans[Piece].Length));
	}
	for (const TArray<uint8>& Piece : Packed)
	{
		OutContainer.Append(Piece);
	}
	return true;
}

bool FMantleMeshNaniteFile::ReadContainerTable(const TConstArrayView<uint8> Container, TArray<FContainerPiece>& OutPieces, FString* OutReason)
{
	using namespace MantleMeshNaniteBakePrivate;

	OutPieces.Reset();
	const auto GetU32 = [&Container](const int64 Offset)
	{
		const uint8* Bytes = Container.GetData() + Offset;
		return static_cast<uint32>(Bytes[0]) | (static_cast<uint32>(Bytes[1]) << 8) | (static_cast<uint32>(Bytes[2]) << 16) | (static_cast<uint32>(Bytes[3]) << 24);
	};
	if (Container.Num() < 12 || FMemory::Memcmp(Container.GetData(), "MNZ2", 4) != 0)
	{
		SetReason(OutReason, TEXT("is not an MNZ2 container"));
		return false;
	}
	const uint32 Count = GetU32(4);
	// The table must fit the file before it is read, so a damaged count never allocates.
	if (Count == 0 || 8 + 8 * static_cast<int64>(Count) > Container.Num())
	{
		SetReason(OutReason, FString::Printf(TEXT("says it has %u pieces, which its table cannot hold"), Count));
		return false;
	}
	TArray<FContainerPiece> Pieces;
	Pieces.SetNum(static_cast<int32>(Count));
	int64 Offset = 8 + 8 * static_cast<int64>(Count);
	uint64 PagesRaw = 0;
	for (uint32 Piece = 0; Piece < Count; ++Piece)
	{
		FContainerPiece& Entry = Pieces[Piece];
		Entry.Packed = GetU32(8 + 8 * static_cast<int64>(Piece));
		Entry.Raw = GetU32(12 + 8 * static_cast<int64>(Piece));
		Entry.Offset = Offset;
		// 8 is the least a zlib stream can be (header, an empty block, Adler-32); a piece inflates to something.
		if (Entry.Packed < 8 || Entry.Raw == 0 || Entry.Raw > MaxRawBytes() || (Piece == 0 && Entry.Raw < 8))
		{
			SetReason(OutReason, FString::Printf(TEXT("is damaged (piece %u has %u packed and %u raw bytes)"), Piece, Entry.Packed, Entry.Raw));
			return false;
		}
		Offset += Entry.Packed;
		if (Piece > 0)
		{
			PagesRaw += Entry.Raw;
		}
	}
	if (Offset != Container.Num())
	{
		SetReason(OutReason, FString::Printf(TEXT("is damaged (its table adds up to %lld bytes, the file has %d)"), Offset, Container.Num()));
		return false;
	}
	const uint64 Mnd1Bytes = Pieces[0].Raw + (Count > 1 ? 4 + PagesRaw : 0);
	if (Mnd1Bytes > static_cast<uint64>(MaxRawBytes()))
	{
		SetReason(OutReason, FString::Printf(TEXT("says it inflates to %llu bytes (over the %lld allowed)"), Mnd1Bytes, MaxRawBytes()));
		return false;
	}
	OutPieces = MoveTemp(Pieces);
	return true;
}

bool FMantleMeshNaniteFile::InflatePiece(const TConstArrayView<uint8> Container, const FContainerPiece& Piece, TArray<uint8>& OutBytes, FString* OutReason)
{
	using namespace MantleMeshNaniteBakePrivate;

	OutBytes.Reset();
	if (Piece.Offset < 0 || Piece.Offset + Piece.Packed > Container.Num() || Piece.Raw == 0 || Piece.Raw > MaxRawBytes())
	{
		SetReason(OutReason, TEXT("is damaged (a piece lies outside the file)"));
		return false;
	}
	OutBytes.SetNumUninitialized(static_cast<int32>(Piece.Raw));
	// zlib itself, not FCompression::UncompressMemory: that one never looks at what is left of the input after the Adler-32 (Compression.cpp
	// inflates once with Z_FINISH), so a stream followed by stray bytes would pass. Contract check 5: the stream inflates to exactly Raw bytes and
	// ends exactly at Packed.
	z_stream Stream;
	FMemory::Memzero(Stream);
	Stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(Container.GetData() + Piece.Offset));
	Stream.avail_in = Piece.Packed;
	Stream.next_out = reinterpret_cast<Bytef*>(OutBytes.GetData());
	Stream.avail_out = Piece.Raw;
	bool bExact = inflateInit2(&Stream, 15) == Z_OK;
	if (bExact)
	{
		const int Result = inflate(&Stream, Z_FINISH);
		bExact = Result == Z_STREAM_END && Stream.total_out == Piece.Raw && Stream.avail_in == 0;
		inflateEnd(&Stream);
	}
	if (!bExact)
	{
		OutBytes.Reset();
		SetReason(OutReason, TEXT("is damaged (a piece's zlib stream does not inflate to the size the table names and end where the table says)"));
		return false;
	}
	return true;
}

bool FMantleMeshNaniteFile::Unpack(const TConstArrayView<uint8> Container, TArray<uint8>& OutMnd1, FString* OutReason)
{
	OutMnd1.Reset();
	TArray<FContainerPiece> Pieces;
	if (!ReadContainerTable(Container, Pieces, OutReason))
	{
		return false;
	}
	TArray<uint8> Head;
	if (!InflatePiece(Container, Pieces[0], Head, OutReason))
	{
		return false;
	}
	TArray<uint8> Whole = MoveTemp(Head);
	if (Pieces.Num() > 1)
	{
		uint64 PagesRaw = 0;
		for (int32 Piece = 1; Piece < Pieces.Num(); ++Piece)
		{
			PagesRaw += Pieces[Piece].Raw;
		}
		Whole.Reserve(static_cast<int32>(Whole.Num() + 4 + PagesRaw));
		const uint32 Sum = static_cast<uint32>(PagesRaw);
		Whole.Add(static_cast<uint8>(Sum));
		Whole.Add(static_cast<uint8>(Sum >> 8));
		Whole.Add(static_cast<uint8>(Sum >> 16));
		Whole.Add(static_cast<uint8>(Sum >> 24));
		for (int32 Piece = 1; Piece < Pieces.Num(); ++Piece)
		{
			TArray<uint8> Page;
			if (!InflatePiece(Container, Pieces[Piece], Page, OutReason))
			{
				return false;
			}
			Whole.Append(Page);
		}
	}
	OutMnd1 = MoveTemp(Whole);
	return true;
}

bool FMantleMeshNaniteFile::ReadUploaded(const TConstArrayView<uint8> Container, const FString& MeshTag, Nanite::FResources& OutResources,
	TArray<int32>& OutSlotToPublished, FString* OutReason, TArray<uint8>* OutStreamedPages)
{
	TArray<uint8> Mnd1;
	if (!Unpack(Container, Mnd1, OutReason) || !Read(Mnd1, MeshTag, OutResources, OutSlotToPublished, OutReason, OutStreamedPages))
	{
		return false;
	}
	// Contract check 6, what the game does after inflating the head: the table must agree with the page table. Unpack and Read alone accept any
	// split of the pages whose sizes add up; this refuses one whose pieces are not the pages (a piece-to-page mapping bug in Pack).
	TArray<FContainerPiece> Pieces;
	const int32 NumStreamed = OutResources.PageStreamingStates.Num() - static_cast<int32>(OutResources.NumRootPages);
	FString TableWhy;
	bool bAgrees = ReadContainerTable(Container, Pieces, &TableWhy) && Pieces.Num() == NumStreamed + 1;
	uint64 RawBefore = 0;
	for (int32 Index = 0; bAgrees && Index < NumStreamed; ++Index)
	{
		const Nanite::FPageStreamingState& Page = OutResources.PageStreamingStates[OutResources.NumRootPages + Index];
		bAgrees = Pieces[Index + 1].Raw == Page.BulkSize && Page.BulkOffset == RawBefore;
		RawBefore += Pieces[Index + 1].Raw;
	}
	if (!bAgrees)
	{
		if (OutReason)
		{
			*OutReason = TableWhy.IsEmpty() ? FString(TEXT("is damaged (its table does not agree with its page table)")) : TableWhy;
		}
		OutResources = Nanite::FResources();
		OutSlotToPublished.Reset();
		if (OutStreamedPages)
		{
			OutStreamedPages->Reset();
		}
		return false;
	}
	return true;
}

bool FMantleMeshNaniteFile::Write(const FString& MeshTag, const TConstArrayView<int32> SlotToPublished, const Nanite::FResources& Resources,
	TArray<uint8>& OutBytes, FString& OutReason)
{
	return Write(MeshTag, SlotToPublished, Resources, TConstArrayView<uint8>(), OutBytes, OutReason);
}

bool FMantleMeshNaniteFile::Write(const FString& MeshTag, const TConstArrayView<int32> SlotToPublished, const Nanite::FResources& Resources,
	const TConstArrayView<uint8> StreamedPages, TArray<uint8>& OutBytes, FString& OutReason)
{
	using namespace MantleMeshNaniteBakePrivate;

	OutBytes.Reset();
	if (Resources.RootData.Num() == 0 || Resources.NumRootPages == 0)
	{
		OutReason = TEXT("it has no Nanite data");
		return false;
	}
	// Pages past the root pages are in the file exactly when the table has them (and the reader tells the two apart the same way).
	const bool bStreams = static_cast<uint32>(Resources.PageStreamingStates.Num()) > Resources.NumRootPages;
	if (bStreams != (StreamedPages.Num() > 0))
	{
		OutReason = bStreams ? FString::Printf(TEXT("%d of its Nanite pages stream, but their bytes were not given"), Resources.PageStreamingStates.Num() - static_cast<int32>(Resources.NumRootPages))
			: FString(TEXT("streamed Nanite bytes were given for a mesh whose pages are all root pages"));
		return false;
	}
	if (!PageTableFits(Resources, StreamedPages.Num(), OutReason))
	{
		return false;
	}
	FMemoryWriter Writer(OutBytes, /*bIsPersistent*/ true);
	uint8 Magic[4] = { 'M', 'N', 'D', '1' };
	Writer.Serialize(Magic, 4);
	uint32 Version = FormatVersion;
	FString Engine = EngineTag();
	FString Mesh = MeshTag;
	Writer << Version << Engine << Mesh;
	TArray<int32> Slots(SlotToPublished.GetData(), SlotToPublished.Num());
	SerializePlainArray(Writer, Slots);
	// The flags as a cooked build stores them: nothing of this mesh is in the editor's cache.
	uint32 Flags = Resources.ResourceFlags & ~NANITE_RESOURCE_FLAG_STREAMING_DATA_IN_DDC;
	Writer << Flags;
	SerializeBody(Writer, const_cast<Nanite::FResources&>(Resources));
	if (bStreams)
	{
		// The streamed pages as the engine holds them, after the rest: their length, then the bytes (nanite-v2.md fields 26 and 27).
		uint32 StreamedBytes = static_cast<uint32>(StreamedPages.Num());
		Writer << StreamedBytes;
		Writer.Serialize(const_cast<uint8*>(StreamedPages.GetData()), StreamedPages.Num());
	}
	return true;
}

bool FMantleMeshNaniteFile::Read(const TConstArrayView<uint8> Bytes, const FString& MeshTag, Nanite::FResources& OutResources, TArray<int32>& OutSlotToPublished,
	FString* OutReason, TArray<uint8>* OutStreamedPages, int64* OutHeadEnd)
{
	using namespace MantleMeshNaniteBakePrivate;

	OutSlotToPublished.Reset();
	if (OutHeadEnd)
	{
		*OutHeadEnd = 0;
	}
	if (OutStreamedPages)
	{
		OutStreamedPages->Reset();
	}
	if (Bytes.Num() < 8 || FMemory::Memcmp(Bytes.GetData(), "MND1", 4) != 0)
	{
		SetReason(OutReason, TEXT("is not an MND1"));
		return false;
	}
	const TArray<uint8> Copy(Bytes.GetData(), Bytes.Num());
	FMemoryReader Reader(Copy, /*bIsPersistent*/ true);
	Reader.Seek(4);
	uint32 Version = 0;
	Reader << Version;
	if (Version != 1 && Version != FormatVersion)
	{
		SetReason(OutReason, FString::Printf(TEXT("is MND1 version %u (this reads 1 and %u)"), Version, FormatVersion));
		return false;
	}
	FString Engine;
	FString Mesh;
	Reader << Engine << Mesh;
	if (Reader.IsError() || Engine != EngineTag())
	{
		SetReason(OutReason, FString::Printf(TEXT("was baked by engine %s (this is %s)"), *Engine, *EngineTag()));
		return false;
	}
	if (Mesh != MeshTag)
	{
		SetReason(OutReason, FString::Printf(TEXT("belongs to mesh %s"), *Mesh));
		return false;
	}
	SerializePlainArray(Reader, OutSlotToPublished);
	Reader << OutResources.ResourceFlags;
	SerializeBody(Reader, OutResources);
	if (OutHeadEnd)
	{
		*OutHeadEnd = Reader.Tell();
	}
	if (Reader.IsError() || OutResources.RootData.Num() == 0 || OutResources.NumRootPages == 0
		|| static_cast<uint32>(OutResources.PageStreamingStates.Num()) < OutResources.NumRootPages)
	{
		SetReason(OutReason, TEXT("is damaged"));
		return false;
	}
	// Version 1 keeps the whole mesh in memory. Version 2 has a streamed block exactly when the table has pages past its root pages:
	// its length (not 0, and the rest of the file), then the bytes.
	const bool bStreams = static_cast<uint32>(OutResources.PageStreamingStates.Num()) > OutResources.NumRootPages;
	TArray<uint8> Streamed;
	if (bStreams)
	{
		uint32 StreamedBytes = 0;
		if (Version == 1 || Reader.TotalSize() - Reader.Tell() < static_cast<int64>(sizeof(StreamedBytes)))
		{
			SetReason(OutReason, TEXT("is damaged"));
			return false;
		}
		Reader << StreamedBytes;
		if (StreamedBytes == 0 || static_cast<int64>(StreamedBytes) != Reader.TotalSize() - Reader.Tell())
		{
			SetReason(OutReason, TEXT("is damaged (its streamed pages are not the rest of the file)"));
			return false;
		}
		Streamed.SetNumUninitialized(static_cast<int32>(StreamedBytes));
		Reader.Serialize(Streamed.GetData(), Streamed.Num());
	}
	FString TableWhy;
	if (Reader.IsError() || Reader.Tell() != Reader.TotalSize() || (Version == FormatVersion && !PageTableFits(OutResources, Streamed.Num(), TableWhy)))
	{
		SetReason(OutReason, TableWhy.IsEmpty() ? FString(TEXT("is damaged")) : FString::Printf(TEXT("is damaged (%s)"), *TableWhy));
		return false;
	}
	if (OutStreamedPages)
	{
		*OutStreamedPages = MoveTemp(Streamed);
	}
	return true;
}

bool FMantleMeshNaniteBake::Bake(const UStaticMesh* Mesh, const TConstArrayView<int32> PublishedSlots, const FString& MeshTag, TArray<uint8>& OutFile,
	FString& OutReason, uint64* OutVoxelMask, bool* OutRetryable, const float KeepPercentTriangles, const uint32 TargetResidencyKB)
{
	OutFile.Reset();
	bool bRetryable = false;
	if (OutRetryable)
	{
		*OutRetryable = false;
	}
	if (!Mesh)
	{
		OutReason = TEXT("there is no mesh");
		return false;
	}
	// A mesh with a see-through section stays plain: Nanite draws opaque and cut-out surfaces only.
	for (int32 Slot = 0; Slot < Mesh->GetStaticMaterials().Num(); ++Slot)
	{
		const UMaterialInterface* Material = Mesh->GetStaticMaterials()[Slot].MaterialInterface;
		if (PublishedSlots.Contains(Slot) && Material && IsTranslucentBlendMode(*Material))
		{
			OutReason = FString::Printf(TEXT("its material %s is see-through, which Nanite does not draw"), *Material->GetName());
			return false;
		}
	}

	UPackage* Transient = GetTransientPackage();
	UStaticMesh* Copy = DuplicateObject<UStaticMesh>(const_cast<UStaticMesh*>(Mesh), Transient,
		MakeUniqueObjectName(Transient, UStaticMesh::StaticClass(), FName(*(Mesh->GetName() + TEXT("_NaniteBake")))));
	if (!Copy)
	{
		OutReason = TEXT("it could not be copied");
		if (OutRetryable)
		{
			*OutRetryable = true;
		}
		return false;
	}
	Copy->SetFlags(RF_Transient);
	FStaticMeshCompilingManager::Get().FinishCompilation({ Copy });
	// A mesh made with Unreal's fast build option (FMantleMeshBounds) keeps it, and its copy with it; a fast build makes no Nanite data.
	// The copy alone is built the normal way, from what the fast build draws: the mesh's own normals and tangents, at no build scale.
	// The engine's cache does not tell the two builds apart: its key leaves the option out (UE 5.8 StaticMesh.cpp,
	// BuildStaticMeshDerivedDataKeySuffix), and a fast build is stored under it too. FastBuildCopyMark makes the copy's key its own.
	if (Copy->bDoFastBuild)
	{
		Copy->bDoFastBuild = false;
		for (int32 Lod = 0; Lod < Copy->GetNumSourceModels(); ++Lod)
		{
			FMeshBuildSettings& Build = Copy->GetSourceModel(Lod).BuildSettings;
			Build.bRecomputeNormals = false;
			Build.bRecomputeTangents = false;
			Build.bGenerateLightmapUVs = false;
			Build.BuildScale3D = FVector::OneVector;
			Build.MinLightmapResolution = FastBuildCopyMark;
		}
	}

	bool bWritten = false;
	if (ConformToPublished(Copy, PublishedSlots, OutReason, &bRetryable))
	{
		FMeshNaniteSettings Settings = Copy->GetNaniteSettings();
		// A mesh made without Nanite gets it in the copy, with the engine's defaults; its foliage keeps its shape far away the way
		// the Medieval pack's pines do (Voxelize, which the game draws with r.Nanite.AllowVoxels=1). A Nanite mesh keeps its own settings.
		if (!Mesh->IsNaniteEnabled())
		{
			Settings.bEnabled = true;
			if (WantsVoxels(Mesh, PublishedSlots))
			{
				Settings.ShapePreservation = ENaniteShapePreservation::Voxelize;
			}
		}
		// Voxelize needs voxels on at startup (r.Nanite.AllowVoxels, which the plugin's Config/Engine.ini sets, or the project's
		// Nanite Foliage); without them the engine quietly builds plain Nanite (StaticMeshBuilder.cpp:251-258).
		if (Settings.ShapePreservation == ENaniteShapePreservation::Voxelize && !NaniteVoxelsSupported())
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_NANITE %s asks for voxels, but voxels are off in this editor (r.Nanite.AllowVoxels 0): it bakes as plain Nanite"),
				*Mesh->GetName());
		}
		// At most this much of the mesh is always in memory (32 root pages by the engine's rule, NaniteEncode.cpp:1121-1125); a mesh
		// that fits is built as if all of it were kept, and a bigger one streams the rest from the file's streamed block.
		Settings.TargetMinimumResidencyInKB = TargetResidencyKB;
		// A coarser bake (BakeToFit): the copy keeps that share of what its own settings keep.
		Settings.KeepPercentTriangles *= FMath::Clamp(KeepPercentTriangles, 0.0f, 1.0f);
		Copy->SetNaniteSettings(Settings);
		Copy->Build(/*bInSilent*/ true);
		FStaticMeshCompilingManager::Get().FinishCompilation({ Copy });

		FStaticMeshRenderData* RenderData = Copy->GetRenderData();
		if (!RenderData || !RenderData->HasValidNaniteData())
		{
			OutReason = TEXT("its copy built with no Nanite data");
			bRetryable = true;
		}
		else
		{
			if (OutVoxelMask)
			{
				*OutVoxelMask = RenderData->NaniteResourcesPtr->VoxelMaterialsMask;
			}
			// The copy's slots are the upload's glTF materials in order, so slot s is glTF material s.
			TArray<int32> Identity;
			for (int32 Slot = 0; Slot < Copy->GetStaticMaterials().Num(); ++Slot)
			{
				Identity.Add(Slot);
			}
			// A mesh bigger than its root pages has streamed pages, which the editor keeps in its cache: bring them back for the file.
			TArray<uint8> StreamedPages;
			bWritten = MantleMeshNaniteBakePrivate::FetchStreamedPages(Copy, *RenderData->NaniteResourcesPtr, StreamedPages, OutReason)
				&& FMantleMeshNaniteFile::Write(MeshTag, Identity, *RenderData->NaniteResourcesPtr, StreamedPages, OutFile, OutReason);
			bRetryable = !bWritten;
		}
	}
	Copy->ClearFlags(RF_Standalone | RF_Public);
	Copy->MarkAsGarbage();
	if (OutRetryable)
	{
		*OutRetryable = !bWritten && bRetryable;
	}
	return bWritten;
}

float FMantleMeshNaniteBake::NextKeepPercent(const float Keep, const int64 PackedBytes, const int64 RawBytes, const int64 MaxPackedBytes,
	const int64 MaxRawBytes)
{
	const double Over = FMath::Max(static_cast<double>(PackedBytes) / MaxPackedBytes, static_cast<double>(RawBytes) / MaxRawBytes);
	if (Over <= 1.0)
	{
		return Keep;
	}
	return static_cast<float>(Keep * FMath::Clamp(0.9 / Over, 0.2, 0.9));
}

float FMantleMeshNaniteBake::NextAttemptKeep(const float Keep, const int64 PackedBytes, const int64 RawBytes, const int64 PreviousPackedBytes,
	const int64 PreviousRawBytes, const int64 MaxPackedBytes, const int64 MaxRawBytes)
{
	if (DidNotShrink(PackedBytes, RawBytes, PreviousPackedBytes, PreviousRawBytes))
	{
		return 0.0f;
	}
	const float Next = NextKeepPercent(Keep, PackedBytes, RawBytes, MaxPackedBytes, MaxRawBytes);
	if (Next >= MinKeepPercentTriangles)
	{
		return Next;
	}
	// The step would skip the floor (0.04 steps to 0.008): bake there once, and give up only when Keep already is there.
	return Keep > MinKeepPercentTriangles ? MinKeepPercentTriangles : 0.0f;
}

bool FMantleMeshNaniteBake::DidNotShrink(const int64 PackedBytes, const int64 RawBytes, const int64 PreviousPackedBytes, const int64 PreviousRawBytes)
{
	return PreviousPackedBytes > 0 && PackedBytes >= PreviousPackedBytes && RawBytes >= PreviousRawBytes;
}

bool FMantleMeshNaniteBake::BakeToFit(const UStaticMesh* Mesh, const TConstArrayView<int32> PublishedSlots, const FString& MeshTag,
	TArray<uint8>& OutContainer, FString& OutReason, FMantleNaniteFit& OutFit, bool* OutRetryable, const int64 MaxPackedBytes, const int64 MaxRawBytes)
{
	OutContainer.Reset();
	OutFit = FMantleNaniteFit();
	if (OutRetryable)
	{
		*OutRetryable = false;
	}
	float Keep = 1.0f;
	int64 PreviousPackedBytes = 0;
	int64 PreviousRawBytes = 0;
	for (int32 Attempt = 0; Attempt < MaxBakes; ++Attempt)
	{
		TArray<uint8> Mnd1;
		bool bRetryable = false;
		if (!Bake(Mesh, PublishedSlots, MeshTag, Mnd1, OutReason, nullptr, &bRetryable, Keep))
		{
			if (OutRetryable)
			{
				*OutRetryable = bRetryable;
			}
			return false;
		}
		++OutFit.Bakes;
		OutFit.KeepPercentTriangles = Keep;
		const int64 RawBytes = Mnd1.Num();
		int64 PackedBytes = 0;
		// A file over the raw limit is not compressed at all (Pack would refuse it): its size says how far over it is.
		if (RawBytes <= FMantleMeshNaniteFile::MaxRawBytes())
		{
			if (!FMantleMeshNaniteFile::Pack(Mnd1, OutContainer, OutReason))
			{
				if (OutRetryable)
				{
					*OutRetryable = true;
				}
				return false;
			}
			PackedBytes = OutContainer.Num();
		}
		else
		{
			OutContainer.Reset();
			PackedBytes = FMath::Max<int64>(1, static_cast<int64>(RawBytes * 0.6));
		}
		if (Attempt == 0)
		{
			OutFit.FirstPackedBytes = PackedBytes;
			OutFit.FirstRawBytes = RawBytes;
		}
		if (OutContainer.Num() > 0 && PackedBytes <= MaxPackedBytes && RawBytes <= MaxRawBytes)
		{
			return true;
		}
		const float Next = NextAttemptKeep(Keep, PackedBytes, RawBytes, PreviousPackedBytes, PreviousRawBytes, MaxPackedBytes, MaxRawBytes);
		if (Next <= 0.0f || Attempt + 1 == MaxBakes)
		{
			OutContainer.Reset();
			OutFit.bTooBig = true;
			// A file over the raw limit was never compressed: its packed size is an estimate, so say the raw size, which is a fact.
			const FString Size = RawBytes > MaxRawBytes
				? FString::Printf(TEXT("its Nanite data is %.0f MiB uncompressed, over the %.0f MiB a file may inflate to"), RawBytes / (1024.0 * 1024.0), MaxRawBytes / (1024.0 * 1024.0))
				: FString::Printf(TEXT("its Nanite data is %.0f MiB compressed, over the %.0f MiB a file may be"), PackedBytes / (1024.0 * 1024.0), MaxPackedBytes / (1024.0 * 1024.0));
			OutReason = DidNotShrink(PackedBytes, RawBytes, PreviousPackedBytes, PreviousRawBytes)
				? FString::Printf(TEXT("%s, and baking it at %.0f%% of its triangles did not make it smaller"), *Size, Keep * 100.0f)
				: FString::Printf(TEXT("%s, even baked at %.0f%% of its triangles"), *Size, Keep * 100.0f);
			return false;
		}
		PreviousPackedBytes = PackedBytes;
		PreviousRawBytes = RawBytes;
		Keep = Next;
	}
	return false;
}

bool FMantleMeshNaniteBake::ConformAssembly(UStaticMesh* Copy, const TConstArrayView<int32> PublishedSlots, FString& OutReason, bool* OutRetryable)
{
	// An assembly's clusters name its final material list: its own sections through the SectionInfoMap, and each part's through the
	// part's MaterialRemap (NaniteAssemblyBuild.cpp, AddAssemblyPart). The parts are other meshes, so their sections cannot be cut:
	// every final slot has to be one the upload draws. Then slot s becomes glTF material s by renumbering the list and both remaps.
	const TArray<FStaticMaterial> OldMaterials = Copy->GetStaticMaterials();
	TArray<int32> ToPublished;
	ToPublished.Init(INDEX_NONE, OldMaterials.Num());
	for (int32 Published = 0; Published < PublishedSlots.Num(); ++Published)
	{
		if (!ToPublished.IsValidIndex(PublishedSlots[Published]))
		{
			OutReason = FString::Printf(TEXT("its upload names material slot %d, which the assembly does not have"), PublishedSlots[Published]);
			return false;
		}
		ToPublished[PublishedSlots[Published]] = Published;
	}
	for (int32 Slot = 0; Slot < ToPublished.Num(); ++Slot)
	{
		if (ToPublished[Slot] == INDEX_NONE)
		{
			OutReason = FString::Printf(TEXT("it is a Nanite assembly whose upload leaves out material slot %d (%s), which an assembly's parts cannot drop"),
				Slot, *OldMaterials[Slot].MaterialSlotName.ToString());
			return false;
		}
	}

	FNaniteAssemblyData& Assembly = Copy->GetNaniteSettings().NaniteAssemblyData;
	for (FNaniteAssemblyPart& Part : Assembly.Parts)
	{
		TArray<int32> Remap = Part.MaterialRemap;
		if (Remap.Num() == 0)
		{
			// Empty means the part's slots map one to one.
			const UStaticMesh* PartMesh = Cast<UStaticMesh>(Part.MeshObjectPath.TryLoad());
			if (!PartMesh)
			{
				OutReason = FString::Printf(TEXT("its assembly part %s could not be loaded"), *Part.MeshObjectPath.ToString());
				if (OutRetryable)
				{
					*OutRetryable = true;
				}
				return false;
			}
			for (int32 Slot = 0; Slot < PartMesh->GetStaticMaterials().Num(); ++Slot)
			{
				Remap.Add(Slot);
			}
		}
		for (int32& Final : Remap)
		{
			if (!ToPublished.IsValidIndex(Final))
			{
				OutReason = FString::Printf(TEXT("its assembly part %s names material slot %d, which the assembly does not have"), *Part.MeshObjectPath.ToString(), Final);
				return false;
			}
			Final = ToPublished[Final];
		}
		Part.MaterialRemap = MoveTemp(Remap);
	}

	FMeshSectionInfoMap& Sections = Copy->GetSectionInfoMap();
	for (TPair<uint32, FMeshSectionInfo>& Entry : Sections.Map)
	{
		if (ToPublished.IsValidIndex(Entry.Value.MaterialIndex))
		{
			Entry.Value.MaterialIndex = ToPublished[Entry.Value.MaterialIndex];
		}
	}
	Copy->GetOriginalSectionInfoMap().CopyFrom(Sections);

	TArray<FStaticMaterial> Materials;
	for (const int32 Slot : PublishedSlots)
	{
		Materials.Add(OldMaterials[Slot]);
	}
	Copy->SetStaticMaterials(Materials);
	return true;
}

bool FMantleMeshNaniteBake::WantsVoxels(const UStaticMesh* Mesh, const TConstArrayView<int32> PublishedSlots)
{
	if (!Mesh)
	{
		return false;
	}
	// Leaf and needle cards: a cut-out (masked) material seen from both sides, on a slot the upload draws.
	for (const int32 Slot : PublishedSlots)
	{
		const UMaterialInterface* Material = Mesh->GetStaticMaterials().IsValidIndex(Slot) ? Mesh->GetStaticMaterials()[Slot].MaterialInterface.Get() : nullptr;
		if (Material && Material->GetBlendMode() == BLEND_Masked && Material->IsTwoSided())
		{
			return true;
		}
	}
	return false;
}

bool FMantleMeshNaniteBake::ConformToPublished(UStaticMesh* Copy, const TConstArrayView<int32> PublishedSlots, FString& OutReason, bool* OutRetryable)
{
	if (!Copy || PublishedSlots.Num() == 0)
	{
		OutReason = TEXT("its upload draws no material");
		return false;
	}
	// A hi-res source model builds Nanite from something other than LOD 0's sections, which this reorders.
	if (Copy->IsHiResMeshDescriptionValid())
	{
		OutReason = TEXT("it has a hi-res source model, which the bake does not read");
		return false;
	}
	if (Copy->IsNaniteAssembly())
	{
		return ConformAssembly(Copy, PublishedSlots, OutReason, OutRetryable);
	}
	// Nanite builds from LOD 0 only; the other LODs' sections would name slots that no longer exist.
	Copy->SetNumSourceModels(1);
	FMeshDescription* Description = Copy->GetMeshDescription(0);
	if (!Description)
	{
		OutReason = TEXT("its LOD 0 has no mesh description");
		return false;
	}

	// Section s is the s-th polygon group, and draws SectionInfoMap(0, s).MaterialIndex: the asset slot that the Nanite build
	// stores in its clusters (StaticMeshBuilder.cpp, "Nanite build requires the section material indices ..."). Give each
	// section the glTF material its slot publishes as, and remove the sections the upload does not draw.
	const TArray<FStaticMaterial> OldMaterials = Copy->GetStaticMaterials();
	const FMeshSectionInfoMap OldSections = Copy->GetSectionInfoMap();
	TArray<FPolygonGroupID> Groups;
	for (const FPolygonGroupID Group : Description->PolygonGroups().GetElementIDs())
	{
		Groups.Add(Group);
	}
	TMap<FPolygonGroupID, FMeshSectionInfo> Kept;
	TArray<FTriangleID> Dropped;
	TArray<FPolygonGroupID> DroppedGroups;
	for (int32 Section = 0; Section < Groups.Num(); ++Section)
	{
		FMeshSectionInfo Info = OldSections.Get(0, Section);
		const int32 Published = PublishedSlots.Find(Info.MaterialIndex);
		if (Published == INDEX_NONE)
		{
			const TArrayView<const FTriangleID> Triangles = Description->GetPolygonGroupTriangles(Groups[Section]);
			Dropped.Append(Triangles.GetData(), Triangles.Num());
			DroppedGroups.Add(Groups[Section]);
			continue;
		}
		Info.MaterialIndex = Published;
		Kept.Add(Groups[Section], Info);
	}
	if (Kept.Num() == 0)
	{
		OutReason = TEXT("none of its sections draws a material its upload has");
		return false;
	}
	// DeleteTriangles unlinks each triangle from its corners, edges and UVs, and asserts on an id that is not set.
	// A corner or edge that is not there is a damaged mesh: refused by name, and the plain model publishes.
	int32 Damaged = 0;
	for (const FTriangleID Triangle : Dropped)
	{
		const TArrayView<const FVertexInstanceID> Corners = Description->GetTriangleVertexInstances(Triangle);
		const TArrayView<const FEdgeID> Edges = Description->GetTriangleEdges(Triangle);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (!Description->IsVertexInstanceValid(Corners[Index]) || !Description->IsEdgeValid(Edges[Index]))
			{
				++Damaged;
				break;
			}
		}
	}
	if (Damaged > 0)
	{
		OutReason = FString::Printf(TEXT("%d triangles of its LOD 0 name corners or edges it does not have (re-import the mesh)"), Damaged);
		return false;
	}
	// UV ids that are not set are ordinary: the FBX importer leaves them so where a UV set is missing (FbxMesh.cpp), and so does merging
	// meshes (FStaticMeshOperations::AppendMeshDescriptions). Nothing here looks a UV's triangles up, so that index sits the deletion out;
	// the build reads the corners' own UVs.
	Description->SuspendUVIndexing();
	Description->DeleteTriangles(Dropped); // also deletes the polygon groups it empties
	Description->ResumeUVIndexing();
	for (const FPolygonGroupID Group : DroppedGroups)
	{
		if (Description->IsPolygonGroupValid(Group))
		{
			Description->DeletePolygonGroup(Group);
		}
	}

	TArray<FStaticMaterial> Materials;
	for (const int32 Slot : PublishedSlots)
	{
		Materials.Add(OldMaterials.IsValidIndex(Slot) ? OldMaterials[Slot] : FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface)));
	}
	Copy->SetStaticMaterials(Materials);
	FMeshSectionInfoMap& Sections = Copy->GetSectionInfoMap();
	Sections.Clear();
	int32 Section = 0;
	for (const FPolygonGroupID Group : Description->PolygonGroups().GetElementIDs())
	{
		// Every group left is a kept one; an empty kept group draws nothing whatever it names.
		const FMeshSectionInfo* Info = Kept.Find(Group);
		Sections.Set(0, Section++, Info ? *Info : FMeshSectionInfo(0));
	}
	Copy->GetOriginalSectionInfoMap().CopyFrom(Sections);
	UStaticMesh::FCommitMeshDescriptionParams Params;
	Params.bMarkPackageDirty = false;
	Params.bUseHashAsGuid = true;
	Copy->CommitMeshDescription(0, Params);
	return true;
}

TArray<const UObject*> FMantleMeshNaniteBake::CacheObjects(const UStaticMesh& Mesh)
{
	TArray<const UObject*> Objects;
	Objects.Add(&Mesh);
	for (const FNaniteAssemblyPart& Part : Mesh.GetNaniteSettings().NaniteAssemblyData.Parts)
	{
		if (const UObject* PartMesh = Part.MeshObjectPath.TryLoad())
		{
			Objects.AddUnique(PartMesh);
		}
	}
	return Objects;
}

FString FMantleMeshNaniteBake::CacheSalt()
{
	// MNZ2: the cache holds the uploaded file, so a change to the container, its limits, how a too-large file is made coarser or how much
	// of a mesh stays in memory (residency; the format version too) is a new key: files cached whole-resident are made again.
	return FString::Printf(TEXT(" nanite=%u engine=%s voxels=%d assemblies=%d container=MNZ2 rawlimit=%lld bakes=%d min=%.2f residencykb=%u"), FMantleMeshNaniteFile::FormatVersion,
		*FMantleMeshNaniteFile::EngineTag(), NaniteVoxelsSupported() ? 1 : 0, NaniteAssembliesSupported() ? 1 : 0,
		FMantleMeshNaniteFile::MaxRawBytes(), MaxBakes, MinKeepPercentTriangles, FMantleMeshNaniteFile::ResidencyKB);
}
