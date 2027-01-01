// Copyright Joshua Eger. All Rights Reserved.
#include "MantleRuntimeTextureBuilder.h"

#include "MantlePlaceMaterial.h"

#include "Engine/Texture2D.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "TextureResource.h"

#if WITH_DEV_AUTOMATION_TESTS

// #189: a texture the builder makes is held once, on the GPU. Its mips are marked single use, so the render resource takes the bytes
// instead of copying them and frees them after the upload; before, every mip also stayed in RAM for the texture's life (City Sample
// held about twice its textures' size). The editor keeps its copy, since a property edit or a viewer there recreates the resource.

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleRuntimeTextureBuilderTestPrivate
{
	/** A BGRA8 chain from Size x Size down to 1 x 1. Data: no Textures setting drops a mip (ComputeMipsToDrop). */
	FMantleDecodedTexture MakeChain(const int32 Size)
	{
		FMantleDecodedTexture Decoded;
		Decoded.Format = PF_B8G8R8A8;
		Decoded.Role = EMantleTextureRole::Data;
		Decoded.bSRGB = false;
		Decoded.SourceWidth = Size;
		Decoded.SourceHeight = Size;
		for (int32 Edge = Size; Edge >= 1; Edge /= 2)
		{
			FMantleTextureMip& Mip = Decoded.Mips.AddDefaulted_GetRef();
			Mip.Width = Edge;
			Mip.Height = Edge;
			Mip.Bytes.Init(128, FMantleRuntimeTextureBuilder::ComputeMipBytes(PF_B8G8R8A8, Edge, Edge));
		}
		return Decoded;
	}

	/** An 8 x 8 image of one color, as a PNG or JPEG file. */
	TArray64<uint8> Image(const EImageFormat Format, const FColor& Color)
	{
		TArray<FColor> Texels;
		Texels.Init(Color, 8 * 8);
		const TSharedPtr<IImageWrapper> Wrapper = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper")).CreateImageWrapper(Format);
		if (!Wrapper.IsValid() || !Wrapper->SetRaw(Texels.GetData(), Texels.Num() * sizeof(FColor), 8, 8, ERGBFormat::BGRA, 8))
		{
			return TArray64<uint8>();
		}
		return Wrapper->GetCompressed(100);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleTextureBuilderFreesCpuMipsTest,
	"Mantle.Runtime.TextureBuilder.FreesCpuMipsAfterUpload",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleTextureBuilderFreesCpuMipsTest::RunTest(const FString& Parameters)
{
	using namespace MantleRuntimeTextureBuilderTestPrivate;
	if (IsRunningDedicatedServer())
	{
		AddInfo(TEXT("[MantleSkip] A dedicated server builds no textures."));
		return true;
	}

	TestEqual(TEXT("the editor keeps its copy by default, the game does not"), FMantleTextureBuildParams().bKeepCpuCopy, GIsEditor);

	FMantleTextureBuildParams Game;
	Game.bKeepCpuCopy = false;
	FMantleTextureBuildParams Editor;
	Editor.bKeepCpuCopy = true;
	FString Error;
	UTexture2D* Freed = FMantleRuntimeTextureBuilder::Build(MakeChain(64), Game, &Error);
	if (!TestNotNull(*FString::Printf(TEXT("the game's texture builds (%s)"), *Error), Freed))
	{
		return false;
	}
	UTexture2D* Kept = FMantleRuntimeTextureBuilder::Build(MakeChain(64), Editor, &Error);
	if (!TestNotNull(*FString::Printf(TEXT("the editor's texture builds (%s)"), *Error), Kept))
	{
		return false;
	}

	const int32 NumMips = FMantleRuntimeTextureBuilder::ComputeFullMipCount(64, 64);
	TestEqual(TEXT("the game's texture has every mip"), Freed->GetPlatformData()->Mips.Num(), NumMips);
	TestEqual(TEXT("the editor's texture has every mip"), Kept->GetPlatformData()->Mips.Num(), NumMips);
	for (int32 Mip = 0; Mip < NumMips; ++Mip)
	{
		TestTrue(*FString::Printf(TEXT("the game's mip %d is single use"), Mip), Freed->GetPlatformData()->Mips[Mip].BulkData.IsSingleUse());
		TestFalse(*FString::Printf(TEXT("the editor's mip %d is not"), Mip), Kept->GetPlatformData()->Mips[Mip].BulkData.IsSingleUse());
	}

	if (!FApp::CanEverRender())
	{
		// UTexture::UpdateResource creates no resource without a renderer, so nothing takes the bytes; the marking is all there is to see.
		AddInfo(TEXT("[MantleSkip] No renderer (-nullrhi): only the single-use marking is checked."));
		return true;
	}

	// The resource is made in Build (UpdateResource -> CreateResource, on the game thread) and takes the single-use mips there; the
	// upload itself runs on the render thread.
	FlushRenderingCommands();
	TestNotNull(TEXT("the game's texture has a render resource"), Freed->GetResource());
	TestTrue(TEXT("the game's texture is on the GPU"), Freed->GetResource() && Freed->GetResource()->TextureRHI.IsValid());
	TestTrue(TEXT("the editor's texture is on the GPU"), Kept->GetResource() && Kept->GetResource()->TextureRHI.IsValid());
	for (int32 Mip = 0; Mip < NumMips; ++Mip)
	{
		TestFalse(*FString::Printf(TEXT("the game's mip %d is no longer in RAM"), Mip), Freed->GetPlatformData()->Mips[Mip].BulkData.IsBulkDataLoaded());
		TestTrue(*FString::Printf(TEXT("the editor's mip %d still is"), Mip), Kept->GetPlatformData()->Mips[Mip].BulkData.IsBulkDataLoaded());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleTextureBuilderAverageTest,
	"Mantle.Runtime.TextureBuilder.KeepsAverage",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/** What stays of a world's textures for the ground's own brightness: on phones and headsets only, a color picture's average and a small copy of paint weights. */
bool FMantleTextureBuilderAverageTest::RunTest(const FString& Parameters)
{
	using namespace MantleRuntimeTextureBuilderTestPrivate;
	FLinearColor Color;
	const FLinearColor Rust(FColor(200, 80, 30));
	TestTrue(TEXT("BGRA8's texel"), FMantleRuntimeTextureBuilder::AverageOfLastMip(PF_B8G8R8A8, TArray64<uint8>({ 30, 80, 200, 0 }), Color) && Color.Equals(Rust, 1.0e-4f));
	TestTrue(TEXT("ASTC's one-color block"), FMantleRuntimeTextureBuilder::AverageOfLastMip(PF_ASTC_6x6,
		TArray64<uint8>({ 0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 200, 200, 80, 80, 30, 30, 255, 255 }), Color) && Color.Equals(Rust, 1.0e-4f));
	TestFalse(TEXT("any other ASTC block says nothing"), FMantleRuntimeTextureBuilder::AverageOfLastMip(PF_ASTC_6x6,
		TArray64<uint8>({ 1, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 200, 200, 80, 80, 30, 30, 255, 255 }), Color));
	TestTrue(TEXT("BC1's endpoints"), FMantleRuntimeTextureBuilder::AverageOfLastMip(PF_DXT1, TArray64<uint8>({ 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0 }), Color)
		&& Color.Equals(FLinearColor(1.0f, 0.0f, 0.0f), 1.0e-4f));
	TestTrue(TEXT("BC3's, past its alpha"), FMantleRuntimeTextureBuilder::AverageOfLastMip(PF_DXT5,
		TArray64<uint8>({ 255, 255, 0, 0, 0, 0, 0, 0, 0x1F, 0x00, 0x1F, 0x00, 0, 0, 0, 0 }), Color) && Color.Equals(FLinearColor(0.0f, 0.0f, 1.0f), 1.0e-4f));
	TestFalse(TEXT("nothing in a normal map"), FMantleRuntimeTextureBuilder::AverageOfLastMip(PF_BC5, TArray64<uint8>({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }), Color));

	// The PC draws the full sky, so nothing is kept there.
	TestFalse(TEXT("not on the PC"), FMantleTextureBuildParams().bKeepAverage);
	if (IsRunningDedicatedServer())
	{
		return true;
	}
	const TArray64<uint8> Picture = Image(EImageFormat::PNG, FColor(200, 80, 30));
	UTexture2D* OnPC = FMantleRuntimeTextureBuilder::BuildFromBytes(TConstArrayView<uint8>(Picture.GetData(), static_cast<int32>(Picture.Num())), FMantleTextureBuildParams());
	TestTrue(TEXT("a PC's texture carries nothing more"), OnPC && !UMantleTextureAverage::Of(OnPC));

	FMantleTextureBuildParams Device;
	Device.bKeepAverage = true;
	UTexture2D* Colored = FMantleRuntimeTextureBuilder::BuildFromBytes(TConstArrayView<uint8>(Picture.GetData(), static_cast<int32>(Picture.Num())), Device);
	const UMantleTextureAverage* Kept = UMantleTextureAverage::Of(Colored);
	TestTrue(TEXT("a device's color picture keeps its average"), Kept && Kept->bHasColor && Kept->Color.Equals(Rust, 0.01f) && Kept->Weights.IsEmpty());

	Device.LODGroup = TEXTUREGROUP_Character;
	UTexture2D* Worn = FMantleRuntimeTextureBuilder::BuildFromBytes(TConstArrayView<uint8>(Picture.GetData(), static_cast<int32>(Picture.Num())), Device);
	TestTrue(TEXT("a person's does not"), Worn && !UMantleTextureAverage::Of(Worn));

	// Paint weights: the left half all red (layer 0), the right all green (layer 1).
	Device.LODGroup = TEXTUREGROUP_World;
	Device.Role = EMantleTextureRole::Data;
	FMantleDecodedTexture Weights = MakeChain(256);
	for (FMantleTextureMip& Mip : Weights.Mips)
	{
		for (int32 Texel = 0; Texel < Mip.Width * Mip.Height; ++Texel)
		{
			const bool bLeft = Texel % Mip.Width < FMath::Max(Mip.Width / 2, 1);
			const uint8 Bytes[4] = { 0, uint8(bLeft ? 0 : 255), uint8(bLeft ? 255 : 0), 0 };
			FMemory::Memcpy(Mip.Bytes.GetData() + Texel * 4, Bytes, 4);
		}
	}
	const UMantleTextureAverage* Paint = UMantleTextureAverage::Of(FMantleRuntimeTextureBuilder::Build(MoveTemp(Weights), Device));
	if (TestNotNull(TEXT("paint weights are kept"), Paint))
	{
		TestTrue(TEXT("small"), Paint->WeightsWidth == 64 && Paint->WeightsHeight == 64 && !Paint->bHasColor);
		TestTrue(TEXT("the left is layer 0"), Paint->WeightsAt(0.2, 0.5).Equals(FLinearColor(1.0f, 0.0f, 0.0f, 0.0f), 0.01f));
		TestTrue(TEXT("the right layer 1"), Paint->WeightsAt(0.9, 0.0).Equals(FLinearColor(0.0f, 1.0f, 0.0f, 0.0f), 0.01f));
		TestTrue(TEXT("half and half between"), Paint->WeightsAt(0.5, 1.0).Equals(FLinearColor(0.5f, 0.5f, 0.0f, 0.0f), 0.01f));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleTextureBuilderNormalLayoutTest,
	"Mantle.Runtime.TextureBuilder.NormalMapLayout",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

/**
 * One known slope through each route by which a PNG or JPEG becomes a normal map, and where its X and Y end up: a PC's materials read them from red and
 * green, a phone's from red and alpha.
 */
bool FMantleTextureBuilderNormalLayoutTest::RunTest(const FString& Parameters)
{
	using namespace MantleRuntimeTextureBuilderTestPrivate;
	const FColor Slope(200, 80, 220, 255);
	// JPEG and the averaged mips may each move a value a little.
	const int32 Off = 4;
	for (const bool bPhone : { false, true })
	{
		for (const EImageFormat Format : { EImageFormat::PNG, EImageFormat::JPEG })
		{
			// An outfit's texture is built as it decodes; everything in a place (materials, terrain layers, decals, vehicles, weapons) also passes PrepareForSlot.
			for (const bool bPlace : { false, true })
			{
				const FString Name = FString::Printf(TEXT("%s, %s, %s"), bPhone ? TEXT("phone") : TEXT("PC"), Format == EImageFormat::PNG ? TEXT("PNG") : TEXT("JPEG"),
					bPlace ? TEXT("place") : TEXT("outfit"));
				FMantleTextureBuildParams Params;
				Params.Role = EMantleTextureRole::Normal;
				Params.bNormalYInAlpha = bPhone;
				FMantleDecodedTexture Texture;
				FString Error;
				const TArray64<uint8> File = Image(Format, Slope);
				bool bOk = FMantleRuntimeTextureBuilder::Decode(TConstArrayView<uint8>(File.GetData(), static_cast<int32>(File.Num())), Params, Texture, &Error);
				bOk = bOk && (!bPlace || FMantlePlaceMaterials::PrepareForSlot(EMantlePlaceTextureSlot::Normal, Texture, &Error));
				if (!TestTrue(*FString::Printf(TEXT("%s is a normal map (%s)"), *Name, *Error), bOk && Texture.Mips.Num() == 4))
				{
					continue;
				}
				// A place's upload is green up; Unreal reads green down.
				const int32 WantY = bPlace ? 255 - Slope.G : Slope.G;
				for (int32 Mip = 0; Mip < Texture.Mips.Num(); ++Mip)
				{
					const TArray64<uint8>& Bytes = Texture.Mips[Mip].Bytes;
					bool bX = true;
					bool bY = true;
					for (int64 Texel = 0; Texel < Bytes.Num(); Texel += 4)
					{
						bX &= FMath::Abs(Bytes[Texel + 2] - Slope.R) <= Off;
						bY &= FMath::Abs(Bytes[Texel + (bPhone ? 3 : 1)] - WantY) <= Off;
					}
					TestTrue(*FString::Printf(TEXT("%s: mip %d has X in red"), *Name, Mip), bX);
					TestTrue(*FString::Printf(TEXT("%s: mip %d has Y in %s"), *Name, Mip, bPhone ? TEXT("alpha") : TEXT("green")), bY);
				}
			}
		}
	}

	// Only a normal map is changed: a color's alpha is how much of it shows.
	FMantleTextureBuildParams Color;
	Color.bNormalYInAlpha = true;
	FMantleDecodedTexture Seen;
	const TArray64<uint8> File = Image(EImageFormat::PNG, FColor(200, 80, 220, 130));
	TestTrue(TEXT("a phone's color keeps its alpha"), FMantleRuntimeTextureBuilder::Decode(TConstArrayView<uint8>(File.GetData(), static_cast<int32>(File.Num())), Color, Seen)
		&& Seen.Mips[0].Bytes[3] == 130);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
