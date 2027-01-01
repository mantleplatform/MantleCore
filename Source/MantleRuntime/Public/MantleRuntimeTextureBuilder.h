// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Engine/TextureDefines.h"
#include "MantleStreamedTexture.h"
#include "MantleTextureAverage.h"
#include "PixelFormat.h"

class UObject;
class UTexture2D;

/**
 * What a texture is for, which decides how its bytes are read: color is sRGB, everything else is
 * linear. Shared by avatar items and place materials (base color and emissive are
 * Color, the normal map Normal, ORM Data).
 */
enum class EMantleTextureRole : uint8
{
	/** sRGB color (base color, emissive, hair atlases), alpha linear. Mips average in linear light. */
	Color,

	/** A tangent-space normal map, linear. Mips average the decoded normals and renormalize them. */
	Normal,

	/** Linear data (ORM, masks, coverage). Mips average each channel. */
	Data,
};

/** Whether the builder gives a texture a mip chain. */
enum class EMantleTextureMips : uint8
{
	/** The top level only (UI images, anything shown at its own size). */
	None,

	/** A box-filtered chain down to 1x1 for a decoded image; a block container's own chain as it comes. */
	Generate,
};

struct FMantleTextureBuildParams
{
	EMantleTextureRole Role = EMantleTextureRole::Color;
	EMantleTextureMips Mips = EMantleTextureMips::Generate;

	/**
	 * Largest width or height accepted, checked from the image header before anything is decoded. The
	 * catalog's texture limit is 2048.
	 */
	int32 MaxDimension = 2048;

	/**
	 * Largest GPU footprint accepted for this texture, every mip counted (ComputeGpuBytes). The default
	 * holds a 2048 x 2048 BGRA8 chain (about 21.3 MiB). A caller with an item or place budget passes what
	 * is left of it.
	 */
	int64 MaxGpuBytes = 24ll * 1024 * 1024;

	/** Sampler addressing and filtering (hair atlases want clamp). */
	TEnumAsByte<TextureAddress> AddressX = TA_Wrap;
	TEnumAsByte<TextureAddress> AddressY = TA_Wrap;
	TEnumAsByte<TextureFilter> Filter = TF_Default;

	/** Texture group (LOD bias and sampler settings come from it); characters use TEXTUREGROUP_Character. */
	TEnumAsByte<TextureGroup> LODGroup = TEXTUREGROUP_World;

	/**
	 * A PNG or JPEG normal map keeps a copy of Y in alpha. Our phone and headset builds are packaged for ASTC textures (Build-Device.ps1), and the engine
	 * compiles that flavor's materials to read a normal map's X from red and Y from alpha (LA_NORMALMAPS, UnpackNormalMap in Common.ush). A server's
	 * texture file is already laid out for the device that asked for it (FMantleConnection::AsksForAstc goes by this same switch).
	 */
	bool bNormalYInAlpha = PLATFORM_ANDROID != 0;

	/** Outer of the new texture; the transient package when null. */
	UObject* Outer = nullptr;

	/** Name of the new texture; a unique generated one when None. */
	FName Name;

	/**
	 * Keep the mips in CPU memory after the upload. Off in the game: the GPU copy is the only one, which halves what a texture
	 * costs (#189: every City Sample texture was held twice). The texture's render resource then can't be created a second time
	 * (UpdateResource would find no mips), which nothing in the game does. On in the editor, where a property edit or a viewer
	 * recreates resources.
	 */
	bool bKeepCpuCopy = GIsEditor;

	/** Keep a world's color picture's average, and a small copy of a terrain's paint weights (UMantleTextureAverage). On phones and headsets only. */
	bool bKeepAverage = MantleKeepsTextureAverages();

	/**
	 * #189: above 0, an MTX3 is decoded from its first mip no larger than this on a side, down to 1 x 1: the low copy far content draws when the server has
	 * none (the tail the worker's cook.LowTexture slices, by the same rule: only when that mip is whole 4 x 4 blocks and is not mip 0). Only those mips are
	 * unpacked. FMantleDecodedTexture::MipsCut says how many top mips were left out (0: the texture is whole, nothing could be cut). PNG and JPEG ignore it.
	 */
	int32 LowTopDimension = 0;

	/** #189: a streamed texture (BuildStreamed) shares this pin of its file for as long as it can read from it. */
	TSharedPtr<FMantleFilePin> FilePin;
};

/**
 * #189: a streamed texture read on any thread (FMantleRuntimeTextureBuilder::PrepareStreamed): its file, its mip table and the engine's non-streaming tail
 * unpacked, for BuildStreamed on the game thread. The top mips stay in the file.
 */
struct MANTLERUNTIME_API FMantleStreamedTexturePrep
{
	FString Path;
	int64 FileSize = 0;
	EPixelFormat Format = PF_Unknown;
	bool bSRGB = false;
	EMantleTextureRole Role = EMantleTextureRole::Color;

	/** The file's whole chain, mip 0 first. */
	TArray<FMantleTextureFileMip> Mips;

	/** Mips FirstTailMip to the last, unpacked. */
	int32 FirstTailMip = 0;
	TArray<TArray64<uint8>> Tail;

	int64 GetAllocatedBytes() const;
};

/** One mip level as the GPU takes it. */
struct FMantleTextureMip
{
	int32 Width = 0;
	int32 Height = 0;

	/** Exactly FMantleRuntimeTextureBuilder::ComputeMipBytes(Format, Width, Height) bytes. */
	TArray64<uint8> Bytes;
};

/**
 * A texture decoded on the CPU and ready for upload: the half of the build that needs no UObject, so
 * it can run on a worker thread. PF_B8G8R8A8 decoded from PNG/JPEG, or the BC1/BC3/BC4/BC5 blocks and
 * mips of an MTX3 container (Fab F9) unpacked as they are, without a CPU decode. Build uploads
 * either the same way.
 */
struct MANTLERUNTIME_API FMantleDecodedTexture
{
	EPixelFormat Format = PF_Unknown;

	/** Color (Role Color) is sampled as sRGB. */
	bool bSRGB = false;

	EMantleTextureRole Role = EMantleTextureRole::Color;

	/** Alpha holds a copy of Y (FMantleTextureBuildParams::bNormalYInAlpha): whoever changes green changes alpha with it. */
	bool bNormalYInAlpha = false;

	/** Mip 0 first; each level half the previous one (rounded down, at least 1). */
	TArray<FMantleTextureMip> Mips;

	/**
	 * The uploaded image's size before the cook worker padded it to whole 4 x 4 blocks (MTX3: mip 0 is
	 * up to 3 texels wider and taller; UVs span the padded size). Mip 0's size for PNG and JPEG.
	 */
	int32 SourceWidth = 0;
	int32 SourceHeight = 0;

	/** Top mips of the file left out for FMantleTextureBuildParams::LowTopDimension (0 when it was not asked for, or the texture was already that small). */
	int32 MipsCut = 0;

	int32 GetWidth() const { return Mips.Num() > 0 ? Mips[0].Width : 0; }
	int32 GetHeight() const { return Mips.Num() > 0 ? Mips[0].Height : 0; }

	/** Every mip's bytes: the texture's GPU footprint. */
	int64 GetGpuBytes() const;
};

/**
 * Turns downloaded image bytes into a transient UTexture2D at runtime (shared with the Fab track's place materials,
 * and extended with BC blocks).
 *
 *   Decode(bytes, params)   Any thread. The format is sniffed from the bytes, never trusted from a name.
 *                           MTX3 (the cooked BC container, each mip an Oodle Kraken stream; an MTX1
 *                           or MTX2 cooked before #189 step 5a is refused): every header field, mip size
 *                           and offset checked against the format's rules and the buffer before anything
 *                           is allocated, then each kept mip unpacked to exactly its size; the
 *                           pixel format and role come from the file (BC1/BC3 sRGB: Color; BC1/BC3
 *                           linear and BC4: Data; BC5: Normal), and Params.Role is not consulted. PNG or
 *                           JPEG (older ids, UI images): dimensions checked from the header against
 *                           MaxDimension before the pixels are decoded, then decoded to BGRA8 and mipped
 *                           per Params.Role. Either way the footprint is checked against MaxGpuBytes.
 *   Build(decoded, params)  Game thread. The mips become a never-streamed transient UTexture2D, sRGB or
 *                           linear per role, with its render resource created. Accepts BGRA8 and the
 *                           block formats MTX3 carries, checking every mip's size for its format.
 *
 * A dedicated server never builds textures (nothing renders there; F8 skips them): Build refuses on one.
 * Failures return false/null with the reason; nothing asserts on bad bytes.
 */
class MANTLERUNTIME_API FMantleRuntimeTextureBuilder
{
public:
	/** An ASTC block of one color ("void extent"): these eight bytes, then red, green, blue and alpha, 16 bits each, low byte first. */
	static constexpr uint8 AstcOneColor[8] = { 0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

	/**
	 * An sRGB color picture's average, linear, from its last mip (1 x 1): the texel of BGRA8, the two endpoints of BC1/BC3's color block, the color of
	 * ASTC's one-color block (a 1 x 1 mip is always one). False when the bytes do not say.
	 */
	static bool AverageOfLastMip(EPixelFormat Format, TConstArrayView64<uint8> Bytes, FLinearColor& Out);

	/** Pixel formats Build uploads: BGRA8 today, the BC formats the MTX3 container carries. */
	static bool IsSupportedFormat(EPixelFormat Format);

	/** Bytes of one mip of Format at Width x Height (block formats round up to whole blocks); -1 for an unsupported format. */
	static int64 ComputeMipBytes(EPixelFormat Format, int32 Width, int32 Height);

	/** Bytes of a Format texture with NumMips levels from Width x Height down. */
	static int64 ComputeGpuBytes(EPixelFormat Format, int32 Width, int32 Height, int32 NumMips);

	/**
	 * Top mips Build leaves out at Settings > Textures level TextureQuality (sg.TextureQuality: 0 Low, 1 Medium, 2 High, 3 Epic).
	 * These textures never stream (NeverStream), so the engine's streaming mip bias and pool size, which are what the Textures
	 * levels set, cannot reach them: Low drops two (a quarter of the texels), Medium one, High and Epic none. Data textures (masks,
	 * weights) keep every mip, a texture never drops below MinDimension on its longer side, and a block compressed one only to a mip
	 * that is whole blocks on both sides. A texture already built keeps its
	 * mips; the setting reaches the next ones built (the next place load).
	 */
	static int32 ComputeMipsToDrop(int32 TextureQuality, EMantleTextureRole Role, EPixelFormat Format, int32 Width, int32 Height, int32 NumMips);

	/** Levels in a full chain from Width x Height down to 1 x 1. */
	static int32 ComputeFullMipCount(int32 Width, int32 Height);

	/** Worker-thread half: bytes to CPU mips. False, with the reason in OutError and Out left empty, on anything it refuses. */
	static bool Decode(TConstArrayView<uint8> Bytes, const FMantleTextureBuildParams& Params, FMantleDecodedTexture& Out,
		FString* OutError = nullptr);

	/**
	 * Game-thread half: the decoded mips to a texture. Decoded's mip bytes are moved into the texture's
	 * bulk data (Decoded is left empty), which the render resource takes over and frees after the upload
	 * unless Params.bKeepCpuCopy. Null, with the reason, on a dedicated server, for an unsupported
	 * format, a malformed mip chain, or a footprint above Params.MaxGpuBytes.
	 */
	static UTexture2D* Build(FMantleDecodedTexture&& Decoded, const FMantleTextureBuildParams& Params, FString* OutError = nullptr);

	/** Both halves on the calling (game) thread. */
	static UTexture2D* BuildFromBytes(TConstArrayView<uint8> Bytes, const FMantleTextureBuildParams& Params, FString* OutError = nullptr);

	/**
	 * #189: the first half of a texture the engine's streamer manages, on ANY thread: reads the MTX3 file at Path (in the download cache) as far as its header, its mip
	 * table and its tail (ComputeResidentMips), and unpacks the tail. False, with the reason, when the texture cannot stream: not an MTX3, not a power of two (the
	 * engine streams no other size), small enough to be all resident, or a broken file. The caller then builds it whole (Decode, Build), which says what is wrong.
	 */
	static bool PrepareStreamed(const FString& Path, const FMantleTextureBuildParams& Params, FMantleStreamedTexturePrep& Out, FString* OutError = nullptr);

	/**
	 * The second half, on the game thread: the texture, with the tail resident and the top mips read from the file when the streamer wants them
	 * (UMantleCachedMipsFactory) and dropped when it doesn't. Params.FilePin keeps the file in the store while the texture or a read of it lives.
	 */
	static UTexture2D* BuildStreamed(FMantleStreamedTexturePrep&& Prep, const FMantleTextureBuildParams& Params, FString* OutError = nullptr);

	/** Both halves on the calling (game) thread. */
	static UTexture2D* BuildStreamed(const FString& Path, const FMantleTextureBuildParams& Params, FString* OutError = nullptr);

	/** The mips the engine keeps resident for a streamable texture of this size (its non-streaming tail; GetNumNonStreamingMipsDirect's rule). */
	static int32 ComputeResidentMips(EPixelFormat Format, int32 Width, int32 Height, int32 NumMips);
};
