// Copyright Joshua Eger. All Rights Reserved.
#include "MantleRuntimeTextureBuilder.h"
#include "MantleCookedPacking.h"

#include "Engine/Texture2D.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "MantleRuntime.h"
#include "MantleStreamedTexture.h"
#include "Misc/CoreMisc.h"
#include "Modules/ModuleManager.h"
#include "RHIGlobals.h"
#include "Scalability.h"
#include "TextureResource.h"
#include "UObject/Package.h"

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleRuntimeTextureBuilderPrivate
{
	/** No texture Mantle builds is larger than this on a side, whatever the caller allows (the engine's mip sizes are 16-bit). */
	constexpr int32 HardMaxDimension = 8192;

	/** Enough levels for HardMaxDimension down to 1. */
	constexpr int32 MaxMips = 14;

	constexpr uint8 PngSignature[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };

	bool RefuseTexture(FString* OutError, const FString& Error)
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return false;
	}

	/** A world's color picture whose last mip is a single texel: its average goes on the texture (FMantleTextureBuildParams::bKeepAverage). */
	void KeepAverage(UTexture2D& Texture, const FMantleTextureBuildParams& Params, const EMantleTextureRole Role, const EPixelFormat Format,
		const int32 LastWidth, const int32 LastHeight, const TConstArrayView64<uint8> LastMip)
	{
		FLinearColor Color;
		if (Params.bKeepAverage && Params.LODGroup == TEXTUREGROUP_World && Role == EMantleTextureRole::Color && LastWidth == 1 && LastHeight == 1
			&& FMantleRuntimeTextureBuilder::AverageOfLastMip(Format, LastMip, Color))
		{
			UMantleTextureAverage* Average = NewObject<UMantleTextureAverage>(&Texture, NAME_None, RF_Transient);
			Average->bHasColor = true;
			Average->Color = Color;
			Texture.AddAssetUserData(Average);
		}
	}

	uint32 ReadBigEndian32(const uint8* Bytes)
	{
		return (static_cast<uint32>(Bytes[0]) << 24) | (static_cast<uint32>(Bytes[1]) << 16) | (static_cast<uint32>(Bytes[2]) << 8) | static_cast<uint32>(Bytes[3]);
	}

	/**
	 * Walks a PNG's chunk list before libpng sees it: the signature, IHDR first, every chunk's length
	 * inside the file, and IEND. The engine's PNG reader does not stop on a short read (it logs and lets
	 * libpng continue on an unfilled buffer), so a truncated download is refused here instead. Gives
	 * the IHDR's width and height.
	 */
	bool CheckPngStructure(const TConstArrayView<uint8> Bytes, int64& OutWidth, int64& OutHeight, FString* OutError)
	{
		if (Bytes.Num() < 8 + 8 + 13 + 4 || FMemory::Memcmp(Bytes.GetData(), PngSignature, 8) != 0)
		{
			return RefuseTexture(OutError, TEXT("That texture is not a complete PNG."));
		}
		int64 Offset = 8;
		bool bFirst = true;
		while (true)
		{
			if (Offset + 8 > Bytes.Num())
			{
				return RefuseTexture(OutError, TEXT("That PNG is truncated (it has no end chunk)."));
			}
			const int64 Length = ReadBigEndian32(Bytes.GetData() + Offset);
			const uint8* Type = Bytes.GetData() + Offset + 4;
			if (Length > 0x7FFFFFFF || Offset + 8 + Length + 4 > Bytes.Num())
			{
				return RefuseTexture(OutError, TEXT("That PNG is truncated or corrupt (a chunk runs past the end)."));
			}
			if (bFirst)
			{
				if (FMemory::Memcmp(Type, "IHDR", 4) != 0 || Length != 13)
				{
					return RefuseTexture(OutError, TEXT("That PNG is corrupt (it does not start with a header chunk)."));
				}
				OutWidth = ReadBigEndian32(Type + 4);
				OutHeight = ReadBigEndian32(Type + 8);
				bFirst = false;
			}
			if (FMemory::Memcmp(Type, "IEND", 4) == 0)
			{
				return true;
			}
			Offset += 8 + Length + 4;
		}
	}

	/** sRGB byte to linear light. */
	const float* SRGBToLinearTable()
	{
		static const TArray<float> Table = []
		{
			TArray<float> Values;
			Values.SetNumUninitialized(256);
			for (int32 Index = 0; Index < 256; ++Index)
			{
				const float C = Index / 255.0f;
				Values[Index] = C <= 0.04045f ? C / 12.92f : FMath::Pow((C + 0.055f) / 1.055f, 2.4f);
			}
			return Values;
		}();
		return Table.GetData();
	}

	/** Linear light (0..1) to an sRGB byte, through a table fine enough for the darks. */
	uint8 LinearToSRGBByte(const float Linear)
	{
		constexpr int32 Steps = 16384;
		static const TArray<uint8> Table = []
		{
			TArray<uint8> Values;
			Values.SetNumUninitialized(Steps + 1);
			for (int32 Index = 0; Index <= Steps; ++Index)
			{
				const float L = Index / static_cast<float>(Steps);
				const float C = L <= 0.0031308f ? L * 12.92f : 1.055f * FMath::Pow(L, 1.0f / 2.4f) - 0.055f;
				Values[Index] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32(C * 255.0f), 0, 255));
			}
			return Values;
		}();
		return Table[FMath::Clamp(FMath::RoundToInt32(Linear * Steps), 0, Steps)];
	}

	/** The next level of a BGRA8 chain: a 2x2 box per texel (edge texels repeated on odd sizes), per role. */
	void DownsampleBGRA8(const FMantleTextureMip& Source, const EMantleTextureRole Role, FMantleTextureMip& Out)
	{
		Out.Width = FMath::Max(1, Source.Width / 2);
		Out.Height = FMath::Max(1, Source.Height / 2);
		Out.Bytes.SetNumUninitialized(static_cast<int64>(Out.Width) * Out.Height * 4);
		const uint8* In = Source.Bytes.GetData();
		uint8* Dest = Out.Bytes.GetData();
		const float* ToLinear = SRGBToLinearTable();

		for (int32 Y = 0; Y < Out.Height; ++Y)
		{
			const int32 Y0 = FMath::Min(Y * 2, Source.Height - 1);
			const int32 Y1 = FMath::Min(Y * 2 + 1, Source.Height - 1);
			for (int32 X = 0; X < Out.Width; ++X)
			{
				const int32 X0 = FMath::Min(X * 2, Source.Width - 1);
				const int32 X1 = FMath::Min(X * 2 + 1, Source.Width - 1);
				const uint8* Texels[4] =
				{
					In + (static_cast<int64>(Y0) * Source.Width + X0) * 4,
					In + (static_cast<int64>(Y0) * Source.Width + X1) * 4,
					In + (static_cast<int64>(Y1) * Source.Width + X0) * 4,
					In + (static_cast<int64>(Y1) * Source.Width + X1) * 4,
				};
				uint8* Texel = Dest + (static_cast<int64>(Y) * Out.Width + X) * 4;

				// Alpha (byte 3 of B, G, R, A) is linear coverage in every role.
				Texel[3] = static_cast<uint8>((Texels[0][3] + Texels[1][3] + Texels[2][3] + Texels[3][3] + 2) / 4);

				if (Role == EMantleTextureRole::Color)
				{
					for (int32 Channel = 0; Channel < 3; ++Channel)
					{
						const float Linear = (ToLinear[Texels[0][Channel]] + ToLinear[Texels[1][Channel]] + ToLinear[Texels[2][Channel]] + ToLinear[Texels[3][Channel]]) * 0.25f;
						Texel[Channel] = LinearToSRGBByte(Linear);
					}
				}
				else if (Role == EMantleTextureRole::Normal)
				{
					// B, G, R hold z, y, x encoded as (n + 1) / 2.
					FVector3f Sum = FVector3f::ZeroVector;
					for (const uint8* Source4 : Texels)
					{
						Sum += FVector3f(Source4[2] / 127.5f - 1.0f, Source4[1] / 127.5f - 1.0f, Source4[0] / 127.5f - 1.0f);
					}
					const FVector3f Normal = Sum.GetSafeNormal(UE_SMALL_NUMBER, FVector3f(0.0f, 0.0f, 1.0f));
					Texel[2] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32((Normal.X + 1.0f) * 127.5f), 0, 255));
					Texel[1] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32((Normal.Y + 1.0f) * 127.5f), 0, 255));
					Texel[0] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32((Normal.Z + 1.0f) * 127.5f), 0, 255));
				}
				else
				{
					for (int32 Channel = 0; Channel < 3; ++Channel)
					{
						Texel[Channel] = static_cast<uint8>((Texels[0][Channel] + Texels[1][Channel] + Texels[2][Channel] + Texels[3][Channel] + 2) / 4);
					}
				}
			}
		}
	}

	uint32 ReadLittleEndian32(const uint8* Bytes)
	{
		return static_cast<uint32>(Bytes[0]) | (static_cast<uint32>(Bytes[1]) << 8) | (static_cast<uint32>(Bytes[2]) << 16) | (static_cast<uint32>(Bytes[3]) << 24);
	}

	// MTX3, the cook worker's block-compressed texture (backend/internal/cook/texturecook.go, #189 step 5a).
	// Little-endian: magic, version, format, flags, width, height, sourceWidth, sourceHeight, mipCount,
	// then mipCount x {width, height, offset, size, packedSize}, then each mip, mip 0 first and
	// contiguous, as one Oodle Kraken stream of its blocks (Oodle Texture encoded them), packedSize bytes;
	// size is the blocks unpacked. MTX1 and MTX2 (raw and zlib blocks) are not read: a place cooked before is
	// republished.
	constexpr uint32 Mtx3Version = 1;
	constexpr int64 Mtx3HeaderBytes = 36;
	constexpr int64 Mtx3MipEntryBytes = 20;
	constexpr uint32 Mtx3FlagSRGB = 1;
	/** The worker's MaxTextureDimension: no MTX mip 0 is larger on a side. */
	constexpr uint32 Mtx3MaxDimension = 2048;

	/** What phones and headsets read: color and data in 6 x 6 texel blocks, normal maps in 4 x 4. */
	bool IsAstc(const EPixelFormat Format)
	{
		return Format == PF_ASTC_6x6 || Format == PF_ASTC_4x4;
	}

	/** The pixel format of an MTX format code (1 BC1, 3 BC3, 4 BC4, 5 BC5, 13 ASTC 6x6, 19 ASTC 4x4, all UNORM); PF_Unknown for any other. 19 is a
	 * normal map as a phone's materials read it, X in red, green and blue and Y in alpha. 17, Y in green, is retired. */
	EPixelFormat Mtx3PixelFormat(const uint32 Code)
	{
		switch (Code)
		{
		case 1: return PF_DXT1;
		case 3: return PF_DXT5;
		case 4: return PF_BC4;
		case 5: return PF_BC5;
		case 13: return PF_ASTC_6x6;
		case 19: return PF_ASTC_4x4;
		default: return PF_Unknown;
		}
	}

	/**
	 * Reads an MTX3 container into Out without decoding a texel. Every field is checked against the format's
	 * rules and every mip's size and offset against the buffer before anything is allocated: the version, a
	 * known format, no unknown flags, sRGB only on BC1, BC3 and ASTC 6x6, mip 0 a multiple of 4 and at most 2048 (and
	 * Params.MaxDimension), the source size padding to it by less than a block, the full chain to 1 x 1, each
	 * mip halving with exactly its format's blocks (4 x 4 texels, 6 x 6 in ASTC 6x6) and a stream that is not empty at the next offset,
	 * and nothing after the last mip. Then the kept mips are unpacked, each stream refused unless it unpacks
	 * to exactly its blocks (MantleCookedPacking::UnpackStream). The same rules as the worker's own reader
	 * (cook.DecodeTexture).
	 */
	/** An MTX3's header and mip table, checked (ReadMtx3Table). */
	struct FMtx3Table
	{
		EPixelFormat Format = PF_Unknown;
		bool bSRGB = false;
		bool bNormal = false;
		uint32 SourceWidth = 0;
		uint32 SourceHeight = 0;
		TArray<FMantleTextureFileMip> Mips;

		/** The first mip a low copy keeps (Params.LowTopDimension), 0 for the whole chain. */
		int32 FirstMip = 0;
	};

	/**
	 * Reads and checks an MTX3's header and mip table: Head holds at least the header and the table, FileSize is the whole file's size (the mips are
	 * checked against it, not against Head). Nothing is unpacked. The rules are DecodeMtx3's.
	 */
	bool ReadMtx3Table(const TConstArrayView<uint8> Head, const int64 Size, const FMantleTextureBuildParams& Params, FMtx3Table& OutTable, FString* OutError)
	{
		const TCHAR* Name = TEXT("MTX3");
		const int64 EntryBytes = Mtx3MipEntryBytes;
		if (Head.Num() < Mtx3HeaderBytes || Size < Mtx3HeaderBytes)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture is truncated (its header is incomplete)."), Name));
		}
		const uint8* Data = Head.GetData();
		auto Field = [Data](const int64 Offset) { return ReadLittleEndian32(Data + Offset); };

		const uint32 Version = Field(4);
		if (Version != Mtx3Version)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture is version %u; this build of Mantle reads version %u."), Name, Version, Mtx3Version));
		}
		const uint32 FormatCode = Field(8);
		const EPixelFormat Format = Mtx3PixelFormat(FormatCode);
		if (Format == PF_Unknown)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture has an unknown block format (%u)."), Name, FormatCode));
		}
		const uint32 Flags = Field(12);
		if ((Flags & ~Mtx3FlagSRGB) != 0)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture has unknown flags (0x%x)."), Name, Flags));
		}
		const bool bSRGB = (Flags & Mtx3FlagSRGB) != 0;
		if (bSRGB && Format != PF_DXT1 && Format != PF_DXT5 && Format != PF_ASTC_6x6)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture is marked sRGB, which only BC1, BC3 and ASTC 6x6 can be."), Name));
		}

		const uint32 Width = Field(16);
		const uint32 Height = Field(20);
		const uint32 SourceWidth = Field(24);
		const uint32 SourceHeight = Field(28);
		const uint32 MipCount = Field(32);
		if (Width < 4 || Height < 4 || Width > Mtx3MaxDimension || Height > Mtx3MaxDimension || Width % 4 != 0 || Height % 4 != 0)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture's top mip is %u x %u; it must be a multiple of 4 and at most %u."),
				Name, Width, Height, Mtx3MaxDimension));
		}
		const uint32 MaxDimension = static_cast<uint32>(FMath::Clamp(Params.MaxDimension, 1, HardMaxDimension));
		if (Width > MaxDimension || Height > MaxDimension)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture is %u x %u; the limit is %u on a side."), Name, Width, Height, MaxDimension));
		}
		// Width and Height are at least 4 here; the additions cannot wrap (both fields were read as uint32 below 2^31 + 4).
		if (SourceWidth > Width || static_cast<uint64>(SourceWidth) + 4 <= Width || SourceHeight > Height || static_cast<uint64>(SourceHeight) + 4 <= Height)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture's source size %u x %u does not pad to %u x %u."),
				Name, SourceWidth, SourceHeight, Width, Height));
		}
		const int32 ExpectedMips = FMantleRuntimeTextureBuilder::ComputeFullMipCount(static_cast<int32>(Width), static_cast<int32>(Height));
		if (MipCount != static_cast<uint32>(ExpectedMips))
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture has %u mips; a %u x %u chain has %d."), Name, MipCount, Width, Height, ExpectedMips));
		}
		const int64 TableEnd = Mtx3HeaderBytes + static_cast<int64>(MipCount) * EntryBytes;
		if (Size < TableEnd || Head.Num() < TableEnd)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture is truncated (its mip table is incomplete)."), Name));
		}

		// #189: the low copy starts at the first mip no larger than LowTopDimension, as the worker's cook.LowTexture slices it (whole blocks, never mip 0).
		int32 FirstMip = 0;
		if (Params.LowTopDimension > 0 && Params.Mips != EMantleTextureMips::None)
		{
			for (int32 Mip = 0; Mip < ExpectedMips; ++Mip)
			{
				const uint32 MipWidth = FMath::Max(1u, Width >> Mip);
				const uint32 MipHeight = FMath::Max(1u, Height >> Mip);
				if (FMath::Max(MipWidth, MipHeight) <= static_cast<uint32>(Params.LowTopDimension))
				{
					if (Mip > 0 && MipWidth >= 4 && MipHeight >= 4 && MipWidth % 4 == 0 && MipHeight % 4 == 0)
					{
						FirstMip = Mip;
					}
					break;
				}
			}
		}
		const int32 KeptMips = Params.Mips == EMantleTextureMips::None ? 1 : ExpectedMips - FirstMip;
		const int64 Footprint = FMantleRuntimeTextureBuilder::ComputeGpuBytes(Format, static_cast<int32>(FMath::Max(1u, Width >> FirstMip)),
			static_cast<int32>(FMath::Max(1u, Height >> FirstMip)), KeptMips);
		if (Footprint < 0 || Footprint > Params.MaxGpuBytes)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %u x %u %s texture needs %lld bytes of texture memory; the budget is %lld."),
				Width, Height, Name, Footprint, Params.MaxGpuBytes));
		}

		// Every mip entry against the chain the header promises and against the buffer, before any copy.
		int64 Offset = TableEnd;
		for (uint32 Mip = 0; Mip < MipCount; ++Mip)
		{
			const int64 Entry = Mtx3HeaderBytes + static_cast<int64>(Mip) * EntryBytes;
			const uint32 MipWidth = Field(Entry);
			const uint32 MipHeight = Field(Entry + 4);
			const uint32 MipOffset = Field(Entry + 8);
			const uint32 MipSize = Field(Entry + 12);
			const uint32 MipStored = Field(Entry + 16);
			const uint32 WantWidth = FMath::Max(1u, Width >> Mip);
			const uint32 WantHeight = FMath::Max(1u, Height >> Mip);
			if (MipWidth != WantWidth || MipHeight != WantHeight)
			{
				return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture's mip %u is %u x %u; the chain needs %u x %u."),
					Name, Mip, MipWidth, MipHeight, WantWidth, WantHeight));
			}
			const int64 WantSize = FMantleRuntimeTextureBuilder::ComputeMipBytes(Format, static_cast<int32>(WantWidth), static_cast<int32>(WantHeight));
			if (WantSize < 0 || static_cast<int64>(MipSize) != WantSize)
			{
				return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture's mip %u holds %u bytes; %u x %u in its format is %lld."),
					Name, Mip, MipSize, WantWidth, WantHeight, WantSize));
			}
			if (MipStored == 0)
			{
				return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture's mip %u is stored in no bytes."), Name, Mip));
			}
			if (static_cast<int64>(MipOffset) != Offset)
			{
				return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture's mip %u starts at byte %u; it must follow the one before, at %lld."),
					Name, Mip, MipOffset, Offset));
			}
			if (Offset + static_cast<int64>(MipStored) > Size)
			{
				return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture is truncated (mip %u runs past the end)."), Name, Mip));
			}
			Offset += MipStored;
		}
		if (Offset != Size)
		{
			return RefuseTexture(OutError, FString::Printf(TEXT("That %s texture has %lld bytes after its last mip."), Name, Size - Offset));
		}

		OutTable.Format = Format;
		OutTable.bNormal = Format == PF_BC5 || Format == PF_ASTC_4x4;
		OutTable.bSRGB = bSRGB;
		OutTable.SourceWidth = SourceWidth;
		OutTable.SourceHeight = SourceHeight;
		OutTable.Mips.Reset(MipCount);
		for (uint32 Mip = 0; Mip < MipCount; ++Mip)
		{
			const int64 Entry = Mtx3HeaderBytes + static_cast<int64>(Mip) * EntryBytes;
			FMantleTextureFileMip& Level = OutTable.Mips.AddDefaulted_GetRef();
			Level.Width = static_cast<int32>(Field(Entry));
			Level.Height = static_cast<int32>(Field(Entry + 4));
			Level.Offset = static_cast<int64>(Field(Entry + 8));
			Level.Size = static_cast<int64>(Field(Entry + 12));
			Level.Packed = static_cast<int64>(Field(Entry + 16));
		}
		OutTable.FirstMip = FirstMip;
		return true;
	}

	EMantleTextureRole Mtx3Role(const FMtx3Table& Table)
	{
		return Table.bNormal ? EMantleTextureRole::Normal : (Table.bSRGB ? EMantleTextureRole::Color : EMantleTextureRole::Data);
	}

	/** See ReadMtx3Table for the rules; then the kept mips are unpacked, each stream refused unless it unpacks to exactly its blocks. */
	bool DecodeMtx3(const TConstArrayView<uint8> Bytes, const FMantleTextureBuildParams& Params, FMantleDecodedTexture& Out, FString* OutError)
	{
		FMtx3Table Table;
		if (!ReadMtx3Table(Bytes, Bytes.Num(), Params, Table, OutError))
		{
			return false;
		}

		// Everything checked: only now is anything allocated.
		const int32 FirstMip = Table.FirstMip;
		const int32 KeptMips = Params.Mips == EMantleTextureMips::None ? 1 : Table.Mips.Num() - FirstMip;
		const int32 Width = Table.Mips[0].Width;
		const int32 Height = Table.Mips[0].Height;
		Out.Format = Table.Format;
		Out.bSRGB = Table.bSRGB;
		Out.Role = Mtx3Role(Table);
		// A cut copy's source size is the top mip's share of it (UVs span the padded size, which halves with the mips).
		Out.SourceWidth = FMath::Min(FMath::Max(1, Width >> FirstMip), FMath::DivideAndRoundUp(static_cast<int32>(Table.SourceWidth), 1 << FirstMip));
		Out.SourceHeight = FMath::Min(FMath::Max(1, Height >> FirstMip), FMath::DivideAndRoundUp(static_cast<int32>(Table.SourceHeight), 1 << FirstMip));
		Out.MipsCut = FirstMip;
		Out.Mips.Reserve(KeptMips);
		for (int32 Mip = FirstMip; Mip < FirstMip + KeptMips; ++Mip)
		{
			const FMantleTextureFileMip& Entry = Table.Mips[Mip];
			FMantleTextureMip& Level = Out.Mips.AddDefaulted_GetRef();
			Level.Width = Entry.Width;
			Level.Height = Entry.Height;
			Level.Bytes.SetNumUninitialized(Entry.Size);
			FString Reason;
			if (!MantleCookedPacking::UnpackStream(Bytes.Slice(static_cast<int32>(Entry.Offset), static_cast<int32>(Entry.Packed)), Level.Bytes.GetData(), Entry.Size, &Reason))
			{
				return RefuseTexture(OutError, FString::Printf(TEXT("That MTX3 texture's mip %d is %s."), Mip, *Reason));
			}
		}
		return true;
	}

	IImageWrapperModule* GetImageWrapperModule()
	{
		static const FName ModuleName(TEXT("ImageWrapper"));
		IImageWrapperModule* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(ModuleName);
		if (!Module && IsInGameThread())
		{
			Module = FModuleManager::LoadModulePtr<IImageWrapperModule>(ModuleName);
		}
		return Module;
	}
}

int64 FMantleDecodedTexture::GetGpuBytes() const
{
	int64 Bytes = 0;
	for (const FMantleTextureMip& Mip : Mips)
	{
		Bytes += Mip.Bytes.Num();
	}
	return Bytes;
}

bool FMantleRuntimeTextureBuilder::IsSupportedFormat(const EPixelFormat Format)
{
	switch (Format)
	{
	case PF_B8G8R8A8:
	case PF_DXT1:
	case PF_DXT5:
	case PF_BC4:
	case PF_BC5:
	case PF_ASTC_6x6:
	case PF_ASTC_4x4:
		return true;
	default:
		return false;
	}
}

int64 FMantleRuntimeTextureBuilder::ComputeMipBytes(const EPixelFormat Format, const int32 Width, const int32 Height)
{
	if (!IsSupportedFormat(Format) || Width < 1 || Height < 1)
	{
		return -1;
	}
	const FPixelFormatInfo& Info = GPixelFormats[Format];
	const int64 BlocksX = FMath::DivideAndRoundUp(Width, Info.BlockSizeX);
	const int64 BlocksY = FMath::DivideAndRoundUp(Height, Info.BlockSizeY);
	return BlocksX * BlocksY * Info.BlockBytes;
}

int64 FMantleRuntimeTextureBuilder::ComputeGpuBytes(const EPixelFormat Format, int32 Width, int32 Height, const int32 NumMips)
{
	int64 Bytes = 0;
	for (int32 Mip = 0; Mip < NumMips; ++Mip)
	{
		const int64 MipBytes = ComputeMipBytes(Format, Width, Height);
		if (MipBytes < 0)
		{
			return -1;
		}
		Bytes += MipBytes;
		Width = FMath::Max(1, Width / 2);
		Height = FMath::Max(1, Height / 2);
	}
	return Bytes;
}

int32 FMantleRuntimeTextureBuilder::ComputeFullMipCount(int32 Width, int32 Height)
{
	int32 Count = 1;
	while (Width > 1 || Height > 1)
	{
		Width = FMath::Max(1, Width / 2);
		Height = FMath::Max(1, Height / 2);
		++Count;
	}
	return Count;
}

bool FMantleRuntimeTextureBuilder::Decode(const TConstArrayView<uint8> Bytes, const FMantleTextureBuildParams& Params, FMantleDecodedTexture& Out,
	FString* OutError)
{
	using namespace MantleRuntimeTextureBuilderPrivate;

	Out = FMantleDecodedTexture();
	if (Bytes.Num() < 4)
	{
		return RefuseTexture(OutError, TEXT("That texture is empty."));
	}
	if (FMemory::Memcmp(Bytes.GetData(), "MTX1", 4) == 0 || FMemory::Memcmp(Bytes.GetData(), "MTX2", 4) == 0)
	{
		return RefuseTexture(OutError, FString::Printf(TEXT("That texture is %hs, cooked before this build of Mantle; its place must be published again."),
			FMemory::Memcmp(Bytes.GetData(), "MTX1", 4) == 0 ? "MTX1" : "MTX2"));
	}
	if (FMemory::Memcmp(Bytes.GetData(), "MTX3", 4) == 0)
	{
		// Fab F9: the worker's BC container (Oodle Texture blocks, per-mip Kraken since #189 step 5a). The blocks and mips go to the GPU as they are.
		if (!DecodeMtx3(Bytes, Params, Out, OutError))
		{
			Out = FMantleDecodedTexture();
			return false;
		}
		return true;
	}

	IImageWrapperModule* Module = GetImageWrapperModule();
	if (!Module)
	{
		return RefuseTexture(OutError, TEXT("The image decoder is not loaded (decode once on the game thread first)."));
	}
	const EImageFormat Format = Module->DetectImageFormat(Bytes.GetData(), Bytes.Num());
	if (Format != EImageFormat::PNG && Format != EImageFormat::JPEG)
	{
		return RefuseTexture(OutError, TEXT("That texture is not a PNG or JPEG image."));
	}

	// Everything the header promises is checked before the pixels are decoded. A PNG's size is read
	// from its IHDR here, before libpng sees the file at all.
	const int32 MaxDimension = FMath::Clamp(Params.MaxDimension, 1, HardMaxDimension);
	auto RefuseSize = [OutError, MaxDimension](const int64 SizeX, const int64 SizeY)
	{
		return RefuseTexture(OutError, FString::Printf(TEXT("That texture is %lld x %lld; the limit is %d on a side."), SizeX, SizeY, MaxDimension));
	};
	int64 HeaderWidth = 0;
	int64 HeaderHeight = 0;
	if (Format == EImageFormat::PNG)
	{
		if (!CheckPngStructure(Bytes, HeaderWidth, HeaderHeight, OutError))
		{
			return false;
		}
		if (HeaderWidth < 1 || HeaderHeight < 1 || HeaderWidth > MaxDimension || HeaderHeight > MaxDimension)
		{
			return RefuseSize(HeaderWidth, HeaderHeight);
		}
	}

	const TSharedPtr<IImageWrapper> Wrapper = Module->CreateImageWrapper(Format);
	if (!Wrapper.IsValid() || !Wrapper->SetCompressed(Bytes.GetData(), Bytes.Num()))
	{
		return RefuseTexture(OutError, TEXT("That image's header could not be read."));
	}
	const int64 Width = Wrapper->GetWidth();
	const int64 Height = Wrapper->GetHeight();
	if (Format == EImageFormat::PNG && (Width != HeaderWidth || Height != HeaderHeight))
	{
		return RefuseTexture(OutError, TEXT("That PNG's header is inconsistent."));
	}
	if (Width < 1 || Height < 1 || Width > MaxDimension || Height > MaxDimension)
	{
		return RefuseSize(Width, Height);
	}
	const int32 W = static_cast<int32>(Width);
	const int32 H = static_cast<int32>(Height);
	const int32 NumMips = Params.Mips == EMantleTextureMips::Generate ? ComputeFullMipCount(W, H) : 1;
	const int64 Footprint = ComputeGpuBytes(PF_B8G8R8A8, W, H, NumMips);
	if (Footprint > Params.MaxGpuBytes)
	{
		return RefuseTexture(OutError, FString::Printf(TEXT("That %d x %d texture needs %lld bytes of texture memory; the budget is %lld."),
			W, H, Footprint, Params.MaxGpuBytes));
	}

	FImage Decoded;
	// IImageWrapper::GetRawImage isn't exported from the ImageWrapper module; the module's
	// DecompressImage is the engine's supported path and fills the same FImage.
	if (!Module->DecompressImage(Bytes.GetData(), Bytes.Num(), Decoded) || Decoded.SizeX != W || Decoded.SizeY != H
		|| Decoded.NumSlices != 1)
	{
		return RefuseTexture(OutError, TEXT("That image could not be decoded."));
	}

	// To BGRA8 without changing the encoding: 8-bit images keep their bytes, 16-bit ones are quantized
	// as stored. The role decides later whether the bytes are sampled as sRGB.
	FImage Converted;
	Decoded.CopyTo(Converted, ERawImageFormat::BGRA8, Decoded.GammaSpace);
	if (Converted.RawData.Num() != static_cast<int64>(W) * H * 4)
	{
		return RefuseTexture(OutError, TEXT("That image could not be converted to 8-bit color."));
	}

	Out.Format = PF_B8G8R8A8;
	Out.Role = Params.Role;
	Out.bSRGB = Params.Role == EMantleTextureRole::Color;
	Out.SourceWidth = W;
	Out.SourceHeight = H;
	FMantleTextureMip& Top = Out.Mips.AddDefaulted_GetRef();
	Top.Width = W;
	Top.Height = H;
	Top.Bytes = MoveTemp(Converted.RawData);
	while (Out.Mips.Num() < NumMips)
	{
		FMantleTextureMip Next;
		DownsampleBGRA8(Out.Mips.Last(), Params.Role, Next);
		Out.Mips.Add(MoveTemp(Next));
	}
	if (Params.Role == EMantleTextureRole::Normal && Params.bNormalYInAlpha)
	{
		Out.bNormalYInAlpha = true;
		for (FMantleTextureMip& Mip : Out.Mips)
		{
			for (int64 Offset = 0; Offset < Mip.Bytes.Num(); Offset += 4)
			{
				Mip.Bytes[Offset + 3] = Mip.Bytes[Offset + 1];
			}
		}
	}
	return true;
}

int32 FMantleRuntimeTextureBuilder::ComputeMipsToDrop(const int32 TextureQuality, const EMantleTextureRole Role, const EPixelFormat Format,
	const int32 Width, const int32 Height, const int32 NumMips)
{
	constexpr int32 MinDimension = 256;
	if (Role == EMantleTextureRole::Data)
	{
		return 0;
	}
	int32 Wanted = TextureQuality <= 0 ? 2 : (TextureQuality == 1 ? 1 : 0);
	int32 Drop = 0;
	int32 Longest = FMath::Max(Width, Height);
	while (Drop < Wanted && Drop < NumMips - 1 && Longest / 2 >= MinDimension)
	{
		Longest /= 2;
		++Drop;
	}
	// The mip kept on top must be whole blocks: a graphics card refuses a block compressed texture otherwise (1920 x 1080 halved twice is 270 high).
	// ASTC has no such rule.
	const FPixelFormatInfo& FormatInfo = GPixelFormats[Format];
	while (Drop > 0 && !MantleRuntimeTextureBuilderPrivate::IsAstc(Format) && (FMath::Max(1, Width >> Drop) % FormatInfo.BlockSizeX != 0 || FMath::Max(1, Height >> Drop) % FormatInfo.BlockSizeY != 0))
	{
		--Drop;
	}
	return Drop;
}

bool FMantleRuntimeTextureBuilder::AverageOfLastMip(const EPixelFormat Format, const TConstArrayView64<uint8> Bytes, FLinearColor& Out)
{
	if (Format == PF_B8G8R8A8 && Bytes.Num() >= 4)
	{
		Out = FLinearColor(FColor(Bytes[2], Bytes[1], Bytes[0], 255));
		return true;
	}
	if (Format == PF_ASTC_6x6 && Bytes.Num() >= 16 && FMemory::Memcmp(Bytes.GetData(), AstcOneColor, sizeof(AstcOneColor)) == 0)
	{
		Out = FLinearColor(FColor(Bytes[9], Bytes[11], Bytes[13], 255));
		return true;
	}
	const int32 Offset = Format == PF_DXT5 ? 8 : 0;
	if ((Format == PF_DXT1 || Format == PF_DXT5) && Bytes.Num() >= Offset + 4)
	{
		auto Expand = [](const uint16 C)
		{
			return FColor(uint8(((C >> 11) & 31) * 255 / 31), uint8(((C >> 5) & 63) * 255 / 63), uint8((C & 31) * 255 / 31), 255);
		};
		const FLinearColor A(Expand(uint16(Bytes[Offset] | (Bytes[Offset + 1] << 8))));
		const FLinearColor B(Expand(uint16(Bytes[Offset + 2] | (Bytes[Offset + 3] << 8))));
		Out = (A + B) * 0.5f;
		return true;
	}
	return false;
}

UTexture2D* FMantleRuntimeTextureBuilder::Build(FMantleDecodedTexture&& Decoded, const FMantleTextureBuildParams& Params, FString* OutError)
{
	using namespace MantleRuntimeTextureBuilderPrivate;

	auto Fail = [OutError](const FString& Error) -> UTexture2D*
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_TEXTURE FAIL %s"), *Error);
		RefuseTexture(OutError, Error);
		return nullptr;
	};

	if (IsRunningDedicatedServer())
	{
		return Fail(TEXT("a dedicated server does not build textures"));
	}
	if (!IsInGameThread())
	{
		return Fail(TEXT("textures are built on the game thread (decode anywhere, build there)"));
	}
	if (!IsSupportedFormat(Decoded.Format))
	{
		return Fail(FString::Printf(TEXT("pixel format %d is not one Mantle uploads"), static_cast<int32>(Decoded.Format)));
	}
	if (!GPixelFormats[Decoded.Format].Supported)
	{
		// The engine would log an error and create no resource; refuse cleanly instead (a GPU without BC support).
		return Fail(FString::Printf(TEXT("this GPU does not support %s textures"), GetPixelFormatString(Decoded.Format)));
	}
	const int32 NumMips = Decoded.Mips.Num();
	if (NumMips < 1 || NumMips > MaxMips)
	{
		return Fail(FString::Printf(TEXT("the texture has %d mips (1 to %d)"), NumMips, MaxMips));
	}
	const int32 Width = Decoded.GetWidth();
	const int32 Height = Decoded.GetHeight();
	const FPixelFormatInfo& FormatInfo = GPixelFormats[Decoded.Format];
	const bool bWholeBlocks = IsAstc(Decoded.Format) || (Width % FormatInfo.BlockSizeX == 0 && Height % FormatInfo.BlockSizeY == 0);
	if (Width < 1 || Height < 1 || Width > HardMaxDimension || Height > HardMaxDimension || !bWholeBlocks)
	{
		return Fail(FString::Printf(TEXT("the texture is %d x %d, not a usable size for its format"), Width, Height));
	}
	if (static_cast<uint32>(FMath::Max(Width, Height)) > GetMax2DTextureDimension())
	{
		return Fail(FString::Printf(TEXT("the texture is %d x %d, larger than this GPU's %u"), Width, Height, GetMax2DTextureDimension()));
	}
	int32 ExpectedWidth = Width;
	int32 ExpectedHeight = Height;
	for (int32 MipIndex = 0; MipIndex < NumMips; ++MipIndex)
	{
		const FMantleTextureMip& Mip = Decoded.Mips[MipIndex];
		if (Mip.Width != ExpectedWidth || Mip.Height != ExpectedHeight || Mip.Bytes.Num() != ComputeMipBytes(Decoded.Format, Mip.Width, Mip.Height))
		{
			return Fail(FString::Printf(TEXT("mip %d is %d x %d with %lld bytes; the chain needs %d x %d"),
				MipIndex, Mip.Width, Mip.Height, Mip.Bytes.Num(), ExpectedWidth, ExpectedHeight));
		}
		ExpectedWidth = FMath::Max(1, ExpectedWidth / 2);
		ExpectedHeight = FMath::Max(1, ExpectedHeight / 2);
	}
	const int64 Footprint = Decoded.GetGpuBytes();
	if (Footprint > Params.MaxGpuBytes)
	{
		return Fail(FString::Printf(TEXT("the texture needs %lld bytes of texture memory; the budget is %lld"), Footprint, Params.MaxGpuBytes));
	}

	// The Textures setting (see ComputeMipsToDrop): the top mips are never uploaded. Mips are independent, so the chain just starts lower.
	const int32 Drop = ComputeMipsToDrop(Scalability::GetQualityLevels().TextureQuality, Decoded.Role, Decoded.Format, Width, Height, NumMips);
	const int32 KeptWidth = Decoded.Mips[Drop].Width;
	const int32 KeptHeight = Decoded.Mips[Drop].Height;

	UObject* Outer = Params.Outer ? Params.Outer : GetTransientPackage();
	const FName Name = Params.Name.IsNone() ? NAME_None : MakeUniqueObjectName(Outer, UTexture2D::StaticClass(), Params.Name);
	UTexture2D* Texture = NewObject<UTexture2D>(Outer, Name, RF_Transient);
	// Standard per-mip layout, as UTexture2D::CreateTransient uploads it.
	Texture->bNotOfflineProcessed = true;

	FTexturePlatformData* PlatformData = new FTexturePlatformData();
	PlatformData->SizeX = KeptWidth;
	PlatformData->SizeY = KeptHeight;
	PlatformData->SetNumSlices(1);
	PlatformData->PixelFormat = Decoded.Format;
	KeepAverage(*Texture, Params, Decoded.Role, Decoded.Format, Decoded.Mips.Last().Width, Decoded.Mips.Last().Height, Decoded.Mips.Last().Bytes);
	if (Params.bKeepAverage && Decoded.Role == EMantleTextureRole::Data && Decoded.Format == PF_B8G8R8A8)
	{
		// A terrain's paint weights come as a PNG, which is decoded to this; what the server cooked does not.
		const FMantleTextureMip* Small = Decoded.Mips.FindByPredicate([](const FMantleTextureMip& Mip)
		{
			return FMath::Max(Mip.Width, Mip.Height) <= UMantleTextureAverage::MaxWeightsSize;
		});
		if (Small)
		{
			UMantleTextureAverage* Average = NewObject<UMantleTextureAverage>(Texture, NAME_None, RF_Transient);
			Average->WeightsWidth = Small->Width;
			Average->WeightsHeight = Small->Height;
			Average->Weights.SetNumUninitialized(Small->Width * Small->Height);
			FMemory::Memcpy(Average->Weights.GetData(), Small->Bytes.GetData(), Small->Bytes.Num());
			Texture->AddAssetUserData(Average);
		}
	}
	for (FMantleTextureMip& Source : Decoded.Mips)
	{
		if (&Source - Decoded.Mips.GetData() < Drop)
		{
			Source.Bytes.Empty();
			continue;
		}
		FTexture2DMipMap* Mip = new FTexture2DMipMap(Source.Width, Source.Height, 1);
		PlatformData->Mips.Add(Mip);
		Mip->BulkData.Lock(LOCK_READ_WRITE);
		void* Destination = Mip->BulkData.Realloc(Source.Bytes.Num());
		FMemory::Memcpy(Destination, Source.Bytes.GetData(), Source.Bytes.Num());
		Mip->BulkData.Unlock();
		if (!Params.bKeepCpuCopy)
		{
			// Single use: the render resource takes these bytes instead of copying them (FBulkData::GetCopy with the internal copy
			// discarded; CanDiscardInternalData), and frees them once they are on the GPU. Without it every mip stays in RAM too.
			Mip->BulkData.SetBulkDataFlags(BULKDATA_SingleUse);
		}
		Source.Bytes.Empty();
	}
	Texture->SetPlatformData(PlatformData);

	Texture->SRGB = Decoded.bSRGB;
	Texture->CompressionSettings = Decoded.Role == EMantleTextureRole::Normal ? TC_Normalmap
		: (Decoded.Role == EMantleTextureRole::Data ? TC_Masks : TC_Default);
	Texture->AddressX = Params.AddressX;
	Texture->AddressY = Params.AddressY;
	Texture->Filter = Params.Filter;
	Texture->LODGroup = Params.LODGroup;
	// All mips are inline and resident: there is nothing to stream them from.
	Texture->NeverStream = true;
	// Creates the resource here, on the game thread (UTexture2D::CreateResource), which is when single-use mips hand over their bytes.
	Texture->UpdateResource();

	UE_LOG(LogMantle, Verbose, TEXT("MANTLE_TEXTURE built %s: %d x %d, %d mips, format %s, %s, %lld bytes"),
		*Texture->GetName(), Width, Height, NumMips, GetPixelFormatString(Decoded.Format), Decoded.bSRGB ? TEXT("sRGB") : TEXT("linear"), Footprint);
	Decoded.Mips.Empty();
	return Texture;
}

UTexture2D* FMantleRuntimeTextureBuilder::BuildFromBytes(const TConstArrayView<uint8> Bytes, const FMantleTextureBuildParams& Params, FString* OutError)
{
	FMantleDecodedTexture Decoded;
	FString Error;
	if (!Decode(Bytes, Params, Decoded, &Error))
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_TEXTURE FAIL %s"), *Error);
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	}
	return Build(MoveTemp(Decoded), Params, OutError);
}

int32 FMantleRuntimeTextureBuilder::ComputeResidentMips(const EPixelFormat Format, const int32 Width, const int32 Height, const int32 NumMips)
{
	if (NumMips <= 1)
	{
		return NumMips;
	}
	// GetNumNonStreamingMipsDirect (ITextureFormat.h), which the engine uses for a texture it did not cook: at least the minimum resident count (7, so
	// 64 x 64 and down), and no streamed mip smaller than a 4 x 4 block.
	int32 Resident = FMath::Max(1, UTexture::GetStaticMinTextureResidentMipCount());
	const FPixelFormatInfo& Info = GPixelFormats[Format];
	if (Info.BlockSizeX > 1 || Info.BlockSizeY > 1)
	{
		Resident = FMath::Max(Resident, NumMips - static_cast<int32>(FMath::FloorLog2(static_cast<uint32>(FMath::Max(1, Width / 4)))));
		Resident = FMath::Max(Resident, NumMips - static_cast<int32>(FMath::FloorLog2(static_cast<uint32>(FMath::Max(1, Height / 4)))));
	}
	return FMath::Min(Resident, NumMips);
}

int64 FMantleStreamedTexturePrep::GetAllocatedBytes() const
{
	int64 Bytes = Mips.GetAllocatedSize() + Tail.GetAllocatedSize();
	for (const TArray64<uint8>& Mip : Tail)
	{
		Bytes += Mip.GetAllocatedSize();
	}
	return Bytes;
}

bool FMantleRuntimeTextureBuilder::PrepareStreamed(const FString& Path, const FMantleTextureBuildParams& Params, FMantleStreamedTexturePrep& Out, FString* OutError)
{
	using namespace MantleRuntimeTextureBuilderPrivate;

	Out = FMantleStreamedTexturePrep();
	if (Params.Mips == EMantleTextureMips::None)
	{
		return RefuseTexture(OutError, TEXT("a texture without mips does not stream"));
	}
	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	if (!File.IsValid())
	{
		return RefuseTexture(OutError, TEXT("the texture's file could not be opened"));
	}
	const int64 FileSize = File->Size();

	// The header, then the table it says is there: nothing else of the file is read until the tail.
	TArray<uint8> Head;
	Head.SetNumUninitialized(Mtx3HeaderBytes);
	if (FileSize < Mtx3HeaderBytes || !File->Read(Head.GetData(), Mtx3HeaderBytes))
	{
		return RefuseTexture(OutError, TEXT("the texture's file is truncated (its header is incomplete)"));
	}
	if (FMemory::Memcmp(Head.GetData(), "MTX3", 4) != 0)
	{
		return RefuseTexture(OutError, TEXT("only an MTX3 texture streams"));
	}
	const uint32 MipCount = ReadLittleEndian32(Head.GetData() + 32);
	if (MipCount < 1 || MipCount > static_cast<uint32>(MaxMips))
	{
		return RefuseTexture(OutError, FString::Printf(TEXT("the texture has %u mips (1 to %d)"), MipCount, MaxMips));
	}
	Head.SetNumUninitialized(static_cast<int32>(Mtx3HeaderBytes + static_cast<int64>(MipCount) * Mtx3MipEntryBytes));
	if (!File->Read(Head.GetData() + Mtx3HeaderBytes, Head.Num() - Mtx3HeaderBytes))
	{
		return RefuseTexture(OutError, TEXT("the texture's file is truncated (its mip table is incomplete)"));
	}
	FMantleTextureBuildParams WholeChain = Params;
	WholeChain.LowTopDimension = 0;
	FMtx3Table Table;
	if (!ReadMtx3Table(Head, FileSize, WholeChain, Table, OutError))
	{
		return false;
	}
	const int32 Width = Table.Mips[0].Width;
	const int32 Height = Table.Mips[0].Height;
	const int32 NumMips = Table.Mips.Num();
	if (!FMath::IsPowerOfTwo(Width) || !FMath::IsPowerOfTwo(Height))
	{
		return RefuseTexture(OutError, FString::Printf(TEXT("the texture is %d x %d; the engine streams only power-of-two textures"), Width, Height));
	}
	const int32 Resident = ComputeResidentMips(Table.Format, Width, Height, NumMips);
	if (NumMips <= Resident)
	{
		return RefuseTexture(OutError, TEXT("the texture is small enough to be all resident"));
	}

	// The tail the engine keeps resident (its non-streaming mips) is the end of the file (mips are stored mip 0 first, contiguous). The Textures setting never changes
	// it: it drops top mips only from textures of 512 and more (ComputeMipsToDrop), whose tail is 64 x 64 and down whatever is dropped.
	const int32 FirstTail = NumMips - Resident;
	const int64 TailStart = Table.Mips[FirstTail].Offset;
	TArray<uint8> Packed;
	Packed.SetNumUninitialized(static_cast<int32>(FileSize - TailStart));
	if (!File->Seek(TailStart) || !File->Read(Packed.GetData(), Packed.Num()))
	{
		return RefuseTexture(OutError, TEXT("the texture's last mips could not be read"));
	}
	File.Reset();
	Out.Tail.SetNum(Resident);
	for (int32 FileMip = FirstTail; FileMip < NumMips; ++FileMip)
	{
		const FMantleTextureFileMip& Entry = Table.Mips[FileMip];
		TArray64<uint8>& Mip = Out.Tail[FileMip - FirstTail];
		Mip.SetNumUninitialized(Entry.Size);
		FString Reason;
		if (!MantleCookedPacking::UnpackStream(TConstArrayView<uint8>(Packed.GetData() + (Entry.Offset - TailStart), static_cast<int32>(Entry.Packed)), Mip.GetData(), Entry.Size, &Reason))
		{
			Out = FMantleStreamedTexturePrep();
			return RefuseTexture(OutError, FString::Printf(TEXT("That MTX3 texture's mip %d is %s."), FileMip, *Reason));
		}
	}
	Out.Path = Path;
	Out.FileSize = FileSize;
	Out.Format = Table.Format;
	Out.bSRGB = Table.bSRGB;
	Out.Role = Mtx3Role(Table);
	Out.Mips = MoveTemp(Table.Mips);
	Out.FirstTailMip = FirstTail;
	return true;
}

UTexture2D* FMantleRuntimeTextureBuilder::BuildStreamed(FMantleStreamedTexturePrep&& Prep, const FMantleTextureBuildParams& Params, FString* OutError)
{
	using namespace MantleRuntimeTextureBuilderPrivate;

	const FString Path = Prep.Path;
	auto Fail = [OutError, &Path](const FString& Error) -> UTexture2D*
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_TEXTURE FAIL %s (%s)"), *Error, *Path);
		RefuseTexture(OutError, Error);
		return nullptr;
	};

	if (IsRunningDedicatedServer())
	{
		return Fail(TEXT("a dedicated server does not build textures"));
	}
	if (!IsInGameThread())
	{
		return Fail(TEXT("textures are built on the game thread"));
	}
	const int32 NumMips = Prep.Mips.Num();
	if (NumMips < 1 || Prep.FirstTailMip < 0 || Prep.Tail.Num() != NumMips - Prep.FirstTailMip)
	{
		return Fail(TEXT("the streamed texture was not prepared"));
	}
	const int32 Width = Prep.Mips[0].Width;
	const int32 Height = Prep.Mips[0].Height;
	if (!GPixelFormats[Prep.Format].Supported)
	{
		return Fail(FString::Printf(TEXT("this GPU does not support %s textures"), GetPixelFormatString(Prep.Format)));
	}
	if (static_cast<uint32>(FMath::Max(Width, Height)) > GetMax2DTextureDimension())
	{
		return Fail(FString::Printf(TEXT("the texture is %d x %d, larger than this GPU's %u"), Width, Height, GetMax2DTextureDimension()));
	}

	// The Textures setting drops top mips as Build does; the rest is the texture, the engine's tail of it resident.
	const int32 Drop = ComputeMipsToDrop(Scalability::GetQualityLevels().TextureQuality, Prep.Role, Prep.Format, Width, Height, NumMips);
	const int32 Kept = NumMips - Drop;
	const int32 Resident = ComputeResidentMips(Prep.Format, Prep.Mips[Drop].Width, Prep.Mips[Drop].Height, Kept);
	const int32 FirstResident = NumMips - Resident;
	if (FirstResident < Prep.FirstTailMip)
	{
		return Fail(FString::Printf(TEXT("the engine keeps %d mips resident and %d were read"), Resident, Prep.Tail.Num()));
	}

	UObject* Outer = Params.Outer ? Params.Outer : GetTransientPackage();
	const FName Name = Params.Name.IsNone() ? NAME_None : MakeUniqueObjectName(Outer, UTexture2D::StaticClass(), Params.Name);
	UTexture2D* Texture = NewObject<UTexture2D>(Outer, Name, RF_Transient);
	Texture->bNotOfflineProcessed = true;

	FTexturePlatformData* PlatformData = new FTexturePlatformData();
	PlatformData->SizeX = Prep.Mips[Drop].Width;
	PlatformData->SizeY = Prep.Mips[Drop].Height;
	PlatformData->SetNumSlices(1);
	PlatformData->PixelFormat = Prep.Format;
	int64 ResidentBytes = 0;
	int64 StreamedBytes = 0;
	for (int32 FileMip = Drop; FileMip < NumMips; ++FileMip)
	{
		const FMantleTextureFileMip& Entry = Prep.Mips[FileMip];
		FTexture2DMipMap* Mip = new FTexture2DMipMap(Entry.Width, Entry.Height, 1);
		PlatformData->Mips.Add(Mip);
		if (FileMip < FirstResident)
		{
			// Not in memory and not in a package: a cooked game counts a mip in a separate file as streamed (FTexturePlatformData::GetNumNonStreamingMips),
			// and the factory below is where the streamer gets it.
			Mip->BulkData.SetBulkDataFlags(BULKDATA_PayloadInSeparateFile);
			StreamedBytes += Entry.Size;
			continue;
		}
		const TArray64<uint8>& Source = Prep.Tail[FileMip - Prep.FirstTailMip];
		Mip->BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Mip->BulkData.Realloc(Source.Num()), Source.GetData(), Source.Num());
		Mip->BulkData.Unlock();
		if (!Params.bKeepCpuCopy)
		{
			Mip->BulkData.SetBulkDataFlags(BULKDATA_SingleUse);
		}
		ResidentBytes += Entry.Size;
	}
	KeepAverage(*Texture, Params, Prep.Role, Prep.Format, Prep.Mips.Last().Width, Prep.Mips.Last().Height, Prep.Tail.Last());
	Prep.Tail.Empty();
	Texture->SetPlatformData(PlatformData);

	Texture->SRGB = Prep.bSRGB;
	Texture->CompressionSettings = Prep.Role == EMantleTextureRole::Normal ? TC_Normalmap : (Prep.Role == EMantleTextureRole::Data ? TC_Masks : TC_Default);
	Texture->AddressX = Params.AddressX;
	Texture->AddressY = Params.AddressY;
	Texture->Filter = Params.Filter;
	Texture->LODGroup = Params.LODGroup;
	Texture->NeverStream = false;

	UMantleCachedMipsFactory* Factory = NewObject<UMantleCachedMipsFactory>(Texture, NAME_None, RF_Transient);
	TSharedRef<FMantleTextureFileTable> FileTable = MakeShared<FMantleTextureFileTable>();
	FileTable->Path = Prep.Path;
	FileTable->FileSize = Prep.FileSize;
	FileTable->Format = Prep.Format;
	FileTable->Mips = MoveTemp(Prep.Mips);
	FileTable->FirstMip = Drop;
	FileTable->Pin = Params.FilePin;
	Factory->Table = FileTable;
	Texture->AddAssetUserData(Factory);

	// The resource starts with the tail only (UTexture::GetResourcePostInitState: a streamable texture whose mips a provider gives asks for its
	// non-streaming mips), and the texture joins the streamer.
	Texture->UpdateResource();

	UE_LOG(LogMantle, Verbose, TEXT("MANTLE_TEXTURE_STREAM built %s: %d x %d, %d mips (%d resident, %lld bytes; %d streamed, %lld bytes), %s, streamable %d"),
		*Texture->GetName(), PlatformData->SizeX, PlatformData->SizeY, Kept, Resident, ResidentBytes, Kept - Resident, StreamedBytes,
		GetPixelFormatString(Prep.Format), Texture->IsStreamable() ? 1 : 0);
	return Texture;
}

UTexture2D* FMantleRuntimeTextureBuilder::BuildStreamed(const FString& Path, const FMantleTextureBuildParams& Params, FString* OutError)
{
	FMantleStreamedTexturePrep Prep;
	FString Error;
	if (!PrepareStreamed(Path, Params, Prep, &Error))
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_TEXTURE FAIL %s (%s)"), *Error, *Path);
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	}
	return BuildStreamed(MoveTemp(Prep), Params, OutError);
}
