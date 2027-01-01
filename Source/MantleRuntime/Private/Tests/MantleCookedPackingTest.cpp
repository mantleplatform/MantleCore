// Copyright Joshua Eger. All Rights Reserved.
#include "MantleConnection.h"
#include "MantleCookedPacking.h"
#include "MantleMeshLumenData.h"
#include "MantlePlaceMaterial.h"
#include "MantleRuntimeTextureBuilder.h"
#include "MantleStaticMeshReader.h"
#include "MantleStreamedTexture.h"
#include "MantleTestMesh.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryWriter.h"

#if WITH_DEV_AUTOMATION_TESTS

// #189 steps 5 and 5a: the cook compresses textures (MTX3, an Oodle Kraken stream per mip), meshes (MRM4) and Lumen files
// (MLD3: the MRM2 or MLD1 in an envelope), read with the engine's FOodleDataCompression. The client reads only these: a file
// cooked before (MTX1, MTX2, an MRM1, a bare MRM2, an MRM3) is refused, and its place is republished. A stream that does not unpack to
// its size is refused (backend/internal/cook/packed_test.go is the writer's side). A Kraken stream has no checksum: the asset
// store's BLAKE3 check is what catches a changed byte, so these tests damage sizes and lengths, not single bytes.

namespace MantleCookedPackingTest
{
	TArray<uint8> Kraken(const TConstArrayView<uint8> Raw)
	{
		TArray<uint8> Packed = MantleCookedPacking::PackStream(Raw);
		check(!Packed.IsEmpty());
		return Packed;
	}

	void Put32(TArray<uint8>& Bytes, const int32 At, const uint32 Value)
	{
		for (int32 Byte = 0; Byte < 4; ++Byte)
		{
			Bytes[At + Byte] = static_cast<uint8>(Value >> (8 * Byte));
		}
	}

	uint32 Read32(const TArray<uint8>& Bytes, const int32 At)
	{
		return static_cast<uint32>(Bytes[At]) | (static_cast<uint32>(Bytes[At + 1]) << 8) | (static_cast<uint32>(Bytes[At + 2]) << 16) | (static_cast<uint32>(Bytes[At + 3]) << 24);
	}

	void Append32(TArray<uint8>& Bytes, const uint32 Value)
	{
		const int32 At = Bytes.AddZeroed(4);
		Put32(Bytes, At, Value);
	}

	TArray<uint8> Envelope(const ANSICHAR* Magic, const TConstArrayView<uint8> Inner)
	{
		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>(Magic), 4);
		Append32(Bytes, static_cast<uint32>(Inner.Num()));
		Bytes.Append(Kraken(Inner));
		return Bytes;
	}

	/** The blocks of an 8 x 8 BC1 texture's chain (8, 4, 2, 1), every block patterned. */
	TArray<TArray<uint8>> TextureMips()
	{
		const int32 Sizes[4] = { 8, 4, 2, 1 };
		TArray<TArray<uint8>> Mips;
		for (int32 Mip = 0; Mip < 4; ++Mip)
		{
			const int32 Blocks = FMath::Max(1, Sizes[Mip] / 4);
			TArray<uint8>& Level = Mips.AddDefaulted_GetRef();
			for (int32 Byte = 0; Byte < Blocks * Blocks * 8; ++Byte)
			{
				Level.Add(static_cast<uint8>(Mip * 37 + Byte * 11));
			}
		}
		return Mips;
	}

	/** TextureMips as an sRGB MTX3, or as the MTX1 the cook wrote before (bPacked false). */
	TArray<uint8> Texture(const bool bPacked)
	{
		const int32 Sizes[4] = { 8, 4, 2, 1 };
		const TArray<TArray<uint8>> Mips = TextureMips();
		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>(bPacked ? "MTX3" : "MTX1"), 4);
		for (const uint32 Field : { 1u, 1u, 1u, 8u, 8u, 8u, 8u, 4u })
		{
			Append32(Bytes, Field);
		}
		const int32 EntryBytes = bPacked ? 20 : 16;
		const int32 TableAt = Bytes.AddZeroed(4 * EntryBytes);
		for (int32 Mip = 0; Mip < 4; ++Mip)
		{
			const TArray<uint8> Stored = bPacked ? Kraken(Mips[Mip]) : Mips[Mip];
			const int32 Entry = TableAt + Mip * EntryBytes;
			Put32(Bytes, Entry, static_cast<uint32>(Sizes[Mip]));
			Put32(Bytes, Entry + 4, static_cast<uint32>(Sizes[Mip]));
			Put32(Bytes, Entry + 8, static_cast<uint32>(Bytes.Num()));
			Put32(Bytes, Entry + 12, static_cast<uint32>(Mips[Mip].Num()));
			if (bPacked)
			{
				Put32(Bytes, Entry + 16, static_cast<uint32>(Stored.Num()));
			}
			Bytes.Append(Stored);
		}
		return Bytes;
	}

	/** An ASTC texture (Code 13 color or data in blocks of 6 x 6 texels, 19 normal in 4 x 4), each mip's bytes its number from 1. */
	TArray<uint8> AstcTexture(const uint32 Code, const bool bSRGB, const int32 TopWidth = 16, const int32 TopHeight = 12)
	{
		const int32 Mips = FMantleRuntimeTextureBuilder::ComputeFullMipCount(TopWidth, TopHeight);
		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>("MTX3"), 4);
		for (const uint32 Field : { 1u, Code, bSRGB ? 1u : 0u, uint32(TopWidth), uint32(TopHeight), uint32(TopWidth), uint32(TopHeight), uint32(Mips) })
		{
			Append32(Bytes, Field);
		}
		const int32 TableAt = Bytes.AddZeroed(Mips * 20);
		const int32 Side = Code != 13 ? 4 : 6;
		for (int32 Mip = 0; Mip < Mips; ++Mip)
		{
			const int32 Width = FMath::Max(1, TopWidth >> Mip);
			const int32 Height = FMath::Max(1, TopHeight >> Mip);
			TArray<uint8> Blocks;
			Blocks.Init(static_cast<uint8>(Mip + 1), FMath::DivideAndRoundUp(Width, Side) * FMath::DivideAndRoundUp(Height, Side) * 16);
			const TArray<uint8> Stored = Kraken(Blocks);
			const int32 Entry = TableAt + Mip * 20;
			Put32(Bytes, Entry, static_cast<uint32>(Width));
			Put32(Bytes, Entry + 4, static_cast<uint32>(Height));
			Put32(Bytes, Entry + 8, static_cast<uint32>(Bytes.Num()));
			Put32(Bytes, Entry + 12, static_cast<uint32>(Blocks.Num()));
			Put32(Bytes, Entry + 16, static_cast<uint32>(Stored.Num()));
			Bytes.Append(Stored);
		}
		return Bytes;
	}

	FString FixturePath(const TCHAR* Name)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../schema/fixtures"), Name));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCookedPackingEnvelopeTest,
	"Mantle.Runtime.CookedPacking.Envelope",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCookedPackingEnvelopeTest::RunTest(const FString&)
{
	using namespace MantleCookedPackingTest;

	TArray<uint8> Inner;
	for (int32 Byte = 0; Byte < 5000; ++Byte)
	{
		Inner.Add(static_cast<uint8>((Byte * 7) % 13));
	}
	const TArray<uint8> Good = Envelope("MRM4", Inner);
	TArray<uint8> Out;
	FString Reason;
	TestTrue(TEXT("an envelope unpacks"), MantleCookedPacking::UnpackEnvelope(Good, "MRM4", 1 << 20, Out, &Reason));
	TestTrue(TEXT("to exactly its inner file"), Out == Inner);

	const auto Damaged = [&Good](const TFunctionRef<void(TArray<uint8>&)> Change)
	{
		TArray<uint8> Bytes = Good;
		Change(Bytes);
		return Bytes;
	};
	const TPair<const TCHAR*, TArray<uint8>> Cases[] = {
		{ TEXT("truncated"), Damaged([](TArray<uint8>& B) { B.SetNum(MantleCookedPacking::EnvelopeHeaderBytes + (B.Num() - MantleCookedPacking::EnvelopeHeaderBytes) / 2); }) },
		{ TEXT("a size a byte too big"), Damaged([&Inner](TArray<uint8>& B) { Put32(B, 4, static_cast<uint32>(Inner.Num() + 1)); }) },
		{ TEXT("a size of nothing"), Damaged([](TArray<uint8>& B) { Put32(B, 4, 0); }) },
		{ TEXT("a size past the cap"), Damaged([](TArray<uint8>& B) { Put32(B, 4, (1u << 20) + 1); }) },
		{ TEXT("another magic"), Damaged([](TArray<uint8>& B) { B[3] = 'X'; }) },
		{ TEXT("only a header"), Damaged([](TArray<uint8>& B) { B.SetNum(7); }) },
	};
	for (const TPair<const TCHAR*, TArray<uint8>>& Case : Cases)
	{
		Reason.Reset();
		TestFalse(*FString::Printf(TEXT("%s is refused"), Case.Key), MantleCookedPacking::UnpackEnvelope(Case.Value, "MRM4", 1 << 20, Out, &Reason));
		TestTrue(*FString::Printf(TEXT("%s leaves nothing and says why (%s)"), Case.Key, *Reason), Out.IsEmpty() && !Reason.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCookedPackingTextureTest,
	"Mantle.Runtime.TextureBuilder.Mtx3",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCookedPackingTextureTest::RunTest(const FString&)
{
	using namespace MantleCookedPackingTest;

	FMantleTextureBuildParams Params;
	FMantleDecodedTexture Packed;
	FString Error;
	TestTrue(*FString::Printf(TEXT("an MTX3 decodes (%s)"), *Error), FMantleRuntimeTextureBuilder::Decode(Texture(true), Params, Packed, &Error));
	TestEqual(TEXT("BC1"), Packed.Format, PF_DXT1);
	TestTrue(TEXT("sRGB color"), Packed.bSRGB && Packed.Role == EMantleTextureRole::Color);
	const TArray<TArray<uint8>> Blocks = TextureMips();
	if (TestEqual(TEXT("the whole chain"), Packed.Mips.Num(), 4))
	{
		for (int32 Mip = 0; Mip < 4; ++Mip)
		{
			TestTrue(*FString::Printf(TEXT("mip %d unpacks to its blocks"), Mip), Packed.Mips[Mip].Width == (8 >> Mip)
				&& Packed.Mips[Mip].Bytes.Num() == Blocks[Mip].Num() && FMemory::Memcmp(Packed.Mips[Mip].Bytes.GetData(), Blocks[Mip].GetData(), Blocks[Mip].Num()) == 0);
		}
	}
	FMantleDecodedTexture Old;
	Error.Reset();
	TestFalse(TEXT("an MTX1, cooked before, is refused"), FMantleRuntimeTextureBuilder::Decode(Texture(false), Params, Old, &Error));
	TestTrue(*FString::Printf(TEXT("as one to publish again (%s)"), *Error), Old.Mips.IsEmpty() && Error.Contains(TEXT("published again")));
	FMantleTextureBuildParams TopOnly;
	TopOnly.Mips = EMantleTextureMips::None;
	FMantleDecodedTexture One;
	TestTrue(TEXT("the top mip alone decodes"), FMantleRuntimeTextureBuilder::Decode(Texture(true), TopOnly, One, &Error) && One.Mips.Num() == 1);

	const TArray<uint8> Good = Texture(true);
	const auto Damaged = [&Good](const TFunctionRef<void(TArray<uint8>&)> Change)
	{
		TArray<uint8> Bytes = Good;
		Change(Bytes);
		return Bytes;
	};
	const TPair<const TCHAR*, TArray<uint8>> Cases[] = {
		{ TEXT("mip 0's stream cut short"), Damaged([](TArray<uint8>& B)
		{
			// Half of mip 0's stream is taken out, and the table moved to match, so only the stream itself is wrong.
			const uint32 Offset = Read32(B, 36 + 8);
			const uint32 Packed = Read32(B, 36 + 16);
			const uint32 Cut = Packed / 2;
			B.RemoveAt(static_cast<int32>(Offset + Packed - Cut), static_cast<int32>(Cut));
			Put32(B, 36 + 16, Packed - Cut);
			for (int32 Mip = 1; Mip < 4; ++Mip)
			{
				Put32(B, 36 + Mip * 20 + 8, Read32(B, 36 + Mip * 20 + 8) - Cut);
			}
		}) },
		{ TEXT("truncated"), Damaged([](TArray<uint8>& B) { B.SetNum(B.Num() - 1); }) },
		{ TEXT("bytes after the last mip"), Damaged([](TArray<uint8>& B) { B.Add(0); }) },
		{ TEXT("an empty stream"), Damaged([](TArray<uint8>& B) { Put32(B, 36 + 16, 0); }) },
	};
	for (const TPair<const TCHAR*, TArray<uint8>>& Case : Cases)
	{
		FMantleDecodedTexture Out;
		Error.Reset();
		TestFalse(*FString::Printf(TEXT("%s is refused"), Case.Key), FMantleRuntimeTextureBuilder::Decode(Case.Value, Params, Out, &Error));
		TestTrue(*FString::Printf(TEXT("%s leaves nothing and says why (%s)"), Case.Key, *Error), Out.Mips.IsEmpty() && Error.Contains(TEXT("MTX3")));
	}

	// ASTC, for a graphics chip without the BC formats.
	const auto Astc = [&Params](const uint32 Code, const bool bSRGB, FMantleDecodedTexture& Out, FString& Why)
	{
		Out = FMantleDecodedTexture();
		Why.Reset();
		return FMantleRuntimeTextureBuilder::Decode(AstcTexture(Code, bSRGB), Params, Out, &Why);
	};
	FMantleDecodedTexture Block6;
	TestTrue(*FString::Printf(TEXT("ASTC color decodes (%s)"), *Error), Astc(13, true, Block6, Error));
	TestTrue(TEXT("as sRGB color, 3 x 2 blocks on top"), Block6.Format == PF_ASTC_6x6 && Block6.bSRGB && Block6.Role == EMantleTextureRole::Color
		&& Block6.Mips.Num() == 5 && Block6.Mips[0].Bytes.Num() == 3 * 2 * 16);
	TestTrue(TEXT("ASTC data decodes as data"), Astc(13, false, Block6, Error) && !Block6.bSRGB && Block6.Role == EMantleTextureRole::Data);
	TestTrue(TEXT("an ASTC normal map decodes as one, in smaller blocks"), Astc(19, false, Block6, Error) && Block6.Format == PF_ASTC_4x4 && Block6.Role == EMantleTextureRole::Normal
		&& Block6.Mips[0].Bytes.Num() == 4 * 3 * 16);
	TestTrue(*FString::Printf(TEXT("and fits a material's normal slot (%s)"), *Error), FMantlePlaceMaterials::PrepareForSlot(EMantlePlaceTextureSlot::Normal, Block6, &Error));
	TestFalse(TEXT("an sRGB ASTC normal map is refused"), Astc(19, true, Block6, Error));
	for (const uint32 Unknown : { 15u, 17u })
	{
		TestFalse(*FString::Printf(TEXT("ASTC code %u is refused"), Unknown), Astc(Unknown, false, Block6, Error));
		TestTrue(*FString::Printf(TEXT("as an unknown format (%s)"), *Error), Error.Contains(TEXT("unknown block format")));
	}

	// Near things' textures stream from their file: the small mips are read with it, the rest when they are wanted.
	const FString StreamPath = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("MantleAstc"), TEXT(".mtx"));
	FMantleStreamedTexturePrep Prep;
	Error.Reset();
	const bool bPrepared = FFileHelper::SaveArrayToFile(AstcTexture(13, true, 512, 512), *StreamPath) && FMantleRuntimeTextureBuilder::PrepareStreamed(StreamPath, Params, Prep, &Error);
	IFileManager::Get().Delete(*StreamPath);
	if (TestTrue(*FString::Printf(TEXT("a big ASTC texture streams (%s)"), *Error), bPrepared && Prep.Mips.Num() == 10 && Prep.FirstTailMip > 0 && Prep.Tail.Num() == 10 - Prep.FirstTailMip))
	{
		TestTrue(TEXT("as sRGB color in 6 x 6 blocks"), Prep.Format == PF_ASTC_6x6 && Prep.bSRGB && Prep.Role == EMantleTextureRole::Color && Prep.Mips[0].Size == 86 * 86 * 16);
		TestTrue(TEXT("with its small mips read"), Prep.Tail[0][0] == Prep.FirstTailMip + 1 && Prep.Tail.Last().Num() == 16 && Prep.Tail.Last()[15] == 10);
	}

	// The converter's own phone normal map (backend/internal/cook/astc_fixture_test.go writes it): 20 x 12 of one flat slope, X 200 and Y 175. ASTC keeps a block
	// of one color as eight fixed bytes and the color itself, 16 bits a channel, so where X and Y are can be read without a decoder.
	TArray<uint8> Slope = { 0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	for (const int32 Channel : { 200, 200, 200, 175 })
	{
		Slope.Add(static_cast<uint8>(Channel));
		Slope.Add(static_cast<uint8>(Channel));
	}
	TArray<uint8> SlopeFile;
	const FString SlopePath = FixturePath(TEXT("texture-astc-normal-v1.mtx"));
	TestTrue(*FString::Printf(TEXT("the ASTC normal map fixture exists (%s)"), *SlopePath), FFileHelper::LoadFileToArray(SlopeFile, *SlopePath));
	FMantleDecodedTexture Flat;
	Error.Reset();
	const bool bFlat = FMantleRuntimeTextureBuilder::Decode(SlopeFile, Params, Flat, &Error)
		&& FMantlePlaceMaterials::PrepareForSlot(EMantlePlaceTextureSlot::Normal, Flat, &Error);
	if (TestTrue(*FString::Printf(TEXT("and is a normal map (%s)"), *Error), bFlat && Flat.Mips.Num() == 5))
	{
		TestTrue(TEXT("20 x 12 in 4 x 4 blocks, not sRGB"), Flat.Format == PF_ASTC_4x4 && !Flat.bSRGB && Flat.GetWidth() == 20 && Flat.GetHeight() == 12);
		bool bSame = true;
		for (const FMantleTextureMip& Mip : Flat.Mips)
		{
			for (int64 At = 0; At < Mip.Bytes.Num(); At += 16)
			{
				bSame &= FMemory::Memcmp(Mip.Bytes.GetData() + At, Slope.GetData(), 16) == 0;
			}
		}
		TestTrue(TEXT("with X left in red, green and blue and Y in alpha"), bSame);
	}

	// Who asks the server for ASTC.
	const auto Asks = [](const bool bPhone, const std::initializer_list<EPixelFormat> Chip)
	{
		const TArray<EPixelFormat> Formats(Chip);
		return FMantleConnection::AsksForAstc(bPhone, [&Formats](const EPixelFormat Format) { return Formats.Contains(Format); });
	};
	TestTrue(TEXT("a phone or headset asks for ASTC"), Asks(true, { PF_ASTC_6x6, PF_ASTC_4x4 }));
	TestTrue(TEXT("a phone whose chip also reads the PC formats still asks"), Asks(true, { PF_DXT1, PF_DXT5, PF_BC4, PF_BC5, PF_ASTC_6x6, PF_ASTC_4x4 }));
	TestFalse(TEXT("a phone that cannot read both block sizes does not"), Asks(true, { PF_ASTC_6x6 }));
	TestFalse(TEXT("a PC never asks"), Asks(false, { PF_DXT1, PF_DXT5, PF_BC4, PF_BC5 }));
	TestFalse(TEXT("a PC whose chip also reads ASTC never asks"), Asks(false, { PF_DXT1, PF_DXT5, PF_BC4, PF_BC5, PF_ASTC_6x6, PF_ASTC_4x4 }));
	TestFalse(TEXT("nor one that reads only ASTC"), Asks(false, { PF_ASTC_6x6, PF_ASTC_4x4 }));

	// The cook's own MTX3 (backend/internal/cook/texturecook_test.go writes it).
	TArray<uint8> Fixture;
	const FString Path = FixturePath(TEXT("texture-v1.mtx"));
	if (TestTrue(*FString::Printf(TEXT("the texture fixture exists (%s)"), *Path), FFileHelper::LoadFileToArray(Fixture, *Path)))
	{
		FMantleDecodedTexture FromCook;
		TestTrue(TEXT("the fixture is an MTX3"), MantleCookedPacking::HasMagic(Fixture, "MTX3"));
		TestTrue(*FString::Printf(TEXT("and decodes (%s)"), *Error), FMantleRuntimeTextureBuilder::Decode(Fixture, Params, FromCook, &Error));
		TestEqual(TEXT("with its full chain"), FromCook.Mips.Num(), FMantleRuntimeTextureBuilder::ComputeFullMipCount(FromCook.GetWidth(), FromCook.GetHeight()));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleCookedPackingMeshAndLumenTest,
	"Mantle.Runtime.StaticMesh.PackedFormats",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleCookedPackingMeshAndLumenTest::RunTest(const FString&)
{
	using namespace MantleCookedPackingTest;

	TestEqual(TEXT("an MRM4 unpacks to at most cook.StaticMeshMaxRawBytes"), FMantleStaticMeshReader::MaxPackedRawBytes, 512ll * 1024 * 1024);

	// The first cooked format, whole and cut to its magic: refused with the reason, nothing read.
	{
		TArray<uint8> Mrm1 = MantleTestMesh::MakeMrm1File();
		for (const int32 Bytes : { Mrm1.Num(), 4 })
		{
			Mrm1.SetNum(Bytes);
			FMantleStaticMeshData OldMesh;
			FString Error;
			TestFalse(*FString::Printf(TEXT("an MRM1 of %d bytes is refused"), Bytes), FMantleStaticMeshReader::Read(Mrm1, OldMesh, &Error));
			TestTrue(*FString::Printf(TEXT("as one to publish again (%s)"), *Error), Error.Contains(TEXT("published again")));
			TestEqual(TEXT("and leaves no mesh"), OldMesh.VertexCount(), 0);
		}
	}

	TArray<uint8> Mrm2;
	const FString Path = FixturePath(TEXT("runtime-mesh-v2.mrm"));
	if (TestTrue(*FString::Printf(TEXT("the mesh fixture exists (%s)"), *Path), FFileHelper::LoadFileToArray(Mrm2, *Path)))
	{
		const TArray<uint8> Mrm4 = Envelope("MRM4", Mrm2);
		TestTrue(TEXT("MRM4 is a static mesh's magic"), FMantleStaticMeshReader::HasMagic(Mrm4));
		TestFalse(TEXT("a bare MRM2 is not"), FMantleStaticMeshReader::HasMagic(Mrm2));
		FMantleStaticMeshData FromRaw;
		FMantleStaticMeshData FromPacked;
		FString Error;
		TestTrue(*FString::Printf(TEXT("the fixture's MRM2 reads as an MRM4's inside (%s)"), *Error), FMantleStaticMeshReader::ReadInner(Mrm2, FromRaw, &Error));
		TestTrue(*FString::Printf(TEXT("the MRM4 reads (%s)"), *Error), FMantleStaticMeshReader::Read(Mrm4, FromPacked, &Error));
		TestTrue(TEXT("to the same mesh"), FromPacked.Positions == FromRaw.Positions && FromPacked.Indices == FromRaw.Indices && FromPacked.Sections.Num() == FromRaw.Sections.Num());
		FMantleStaticMeshData OldMesh;
		Error.Reset();
		TestFalse(TEXT("a bare MRM2, cooked before, is refused"), FMantleStaticMeshReader::Read(Mrm2, OldMesh, &Error));
		TestTrue(*FString::Printf(TEXT("as one to publish again (%s)"), *Error), Error.Contains(TEXT("published again")));

		Error.Reset();
		TestFalse(TEXT("an MRM3, cooked before, is refused"), FMantleStaticMeshReader::Read(Envelope("MRM3", Mrm2), OldMesh, &Error));
		TestTrue(*FString::Printf(TEXT("as one to publish again (%s)"), *Error), Error.Contains(TEXT("published again")));

		TArray<uint8> Damaged = Mrm4;
		Damaged.SetNum(MantleCookedPacking::EnvelopeHeaderBytes + (Damaged.Num() - MantleCookedPacking::EnvelopeHeaderBytes) / 2);
		FMantleStaticMeshData Out;
		TestFalse(TEXT("a cut MRM4 is refused"), FMantleStaticMeshReader::Read(Damaged, Out, &Error));
		TestTrue(*FString::Printf(TEXT("as damaged (%s)"), *Error), Error.Contains(TEXT("damaged")));
		TestFalse(TEXT("an MRM4 inside an MRM4 is refused"), FMantleStaticMeshReader::Read(Envelope("MRM4", Mrm4), Out, &Error));
	}

	// An MLD1 header with no body, in an MLD3: Unpack gives the MLD1 back, whose header reads; Read takes only the MLD1, so nothing unpacks in it.
	const FString Mesh = TEXT("sha256:") + FString::ChrN(64, TEXT('a'));
	TArray<uint8> Mld1;
	FMemoryWriter Writer(Mld1);
	Mld1.Append(reinterpret_cast<const uint8*>("MLD1"), 4);
	Writer.Seek(4);
	uint32 Version = 1;
	FString Engine = FMantleMeshLumenFile::EngineTag();
	FString MeshTag = Mesh;
	Writer << Version << Engine << MeshTag;
	const TArray<uint8> Mld3 = Envelope("MLD3", Mld1);
	TestTrue(TEXT("an MLD3 is packed"), FMantleMeshLumenFile::IsPacked(Mld3) && !FMantleMeshLumenFile::IsPacked(Mld1));
	TArray<uint8> Unpacked;
	FString Reason;
	TestTrue(*FString::Printf(TEXT("an MLD3 unpacks (%s)"), *Reason), FMantleMeshLumenFile::Unpack(Mld3, Unpacked, &Reason));
	TestTrue(TEXT("to its MLD1"), Unpacked == Mld1);
	FString ReadEngine;
	FString ReadMesh;
	TestTrue(TEXT("whose header reads"), FMantleMeshLumenFile::ReadHeader(Unpacked, ReadEngine, ReadMesh));
	TestTrue(TEXT("as written"), ReadEngine == Engine && ReadMesh == Mesh);
	FMantleMeshLumenData Lumen;
	TestFalse(TEXT("Read does not take an MLD3"), FMantleMeshLumenFile::Read(Mld3, Mesh, Lumen, &Reason));
	TestFalse(TEXT("nor ReadHeader"), FMantleMeshLumenFile::ReadHeader(Mld3, ReadEngine, ReadMesh));
	TArray<uint8> Damaged = Mld3;
	Damaged.SetNum(MantleCookedPacking::EnvelopeHeaderBytes + 1);
	Reason.Reset();
	TestFalse(TEXT("a cut MLD3 does not unpack"), FMantleMeshLumenFile::Unpack(Damaged, Unpacked, &Reason));
	TestTrue(*FString::Printf(TEXT("as damaged (%s)"), *Reason), Unpacked.IsEmpty() && Reason.Contains(TEXT("damaged")));
	TestFalse(TEXT("an MLD1 is not unpacked"), FMantleMeshLumenFile::Unpack(Mld1, Unpacked, &Reason));
	return true;
}

#endif
