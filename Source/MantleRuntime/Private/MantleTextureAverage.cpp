// Copyright Joshua Eger. All Rights Reserved.
#include "MantleTextureAverage.h"

#include "Engine/Texture.h"
#include "MantleEnvironment.h"

bool MantleKeepsTextureAverages()
{
	return FMantleEnvironment::DrawsFlatSky();
}

FLinearColor UMantleTextureAverage::WeightsAt(const double U, const double V) const
{
	if (WeightsWidth < 1 || WeightsHeight < 1 || Weights.Num() != WeightsWidth * WeightsHeight)
	{
		return FLinearColor::White;
	}
	const double X = FMath::Clamp(U * WeightsWidth - 0.5, 0.0, WeightsWidth - 1.0);
	const double Y = FMath::Clamp(V * WeightsHeight - 0.5, 0.0, WeightsHeight - 1.0);
	const int32 X0 = FMath::FloorToInt32(X);
	const int32 Y0 = FMath::FloorToInt32(Y);
	auto At = [this](const int32 Column, const int32 Row)
	{
		// Weights are plain numbers, not sRGB.
		return Weights[FMath::Min(Row, WeightsHeight - 1) * WeightsWidth + FMath::Min(Column, WeightsWidth - 1)].ReinterpretAsLinear();
	};
	const float Across = static_cast<float>(X - X0);
	return FMath::Lerp(FMath::Lerp(At(X0, Y0), At(X0 + 1, Y0), Across), FMath::Lerp(At(X0, Y0 + 1), At(X0 + 1, Y0 + 1), Across), static_cast<float>(Y - Y0));
}

const UMantleTextureAverage* UMantleTextureAverage::Of(UTexture* Texture)
{
	return Texture ? Cast<UMantleTextureAverage>(Texture->GetAssetUserDataOfClass(StaticClass())) : nullptr;
}
