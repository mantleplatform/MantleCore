// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "MantleTextureAverage.generated.h"

class UTexture;

/** Whether the texture builder keeps what UMantleTextureAverage holds: on phones and standalone headsets only (FMantleEnvironment::DrawsFlatSky). */
MANTLERUNTIME_API bool MantleKeepsTextureAverages();

/**
 * What is still known of a place's texture once its picture has gone to the graphics chip, for the ground's own brightness (FMantleGroundSense):
 * a color picture's average, or a small copy of a terrain's paint weights. FMantleRuntimeTextureBuilder puts it on the texture it builds.
 */
UCLASS(MinimalAPI, Transient)
class UMantleTextureAverage : public UAssetUserData
{
	GENERATED_BODY()

public:
	/** The longest side of the paint weights' copy: 16 KB at most. */
	static constexpr int32 MaxWeightsSize = 64;

	/** Color pictures: the average, linear. */
	bool bHasColor = false;
	FLinearColor Color = FLinearColor::Black;

	/** Paint weights: WeightsWidth x WeightsHeight, row by row. Empty on a color picture. */
	int32 WeightsWidth = 0;
	int32 WeightsHeight = 0;
	TArray<FColor> Weights;

	/** The four weights (0-1, R to A) at a place on the picture, blended between texels. White without weights, as the terrain's material has it. */
	MANTLERUNTIME_API FLinearColor WeightsAt(double U, double V) const;

	/** The texture's, or null when nothing was kept. */
	static MANTLERUNTIME_API const UMantleTextureAverage* Of(UTexture* Texture);
};
