// Copyright Joshua Eger. All Rights Reserved.
#include "MantleConsumableEffect.h"
#include "MantlePlaceAssets.h"
#include "MantleWeaponSource.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"

#define LOCTEXT_NAMESPACE "MantleConsumableEffect"

double FMantleConsumableEffect::ConvertedSeconds(const UAnimSequence& Sequence)
{
	const IAnimationDataModel* Model = Sequence.GetDataModel();
	if (!Model)
	{
		return 0.0;
	}
	// As FMantleAnimClipWriter::SampleOnMesh counts the frames; retargeting keeps the length.
	const double Rate = FMantlePlaceAssetLimits::ClipFrameRate;
	return FMath::Max(0, FMath::FloorToInt32(Model->GetPlayLength() * Rate + 0.5)) / Rate;
}

TOptional<double> FMantleConsumableEffect::MomentIn(const double ClipSeconds)
{
	if (!(ClipSeconds > 0.0))
	{
		return {};
	}
	const double Seconds = FMath::Max(0.0, FMath::Min(ClipShare * ClipSeconds, ClipSeconds - EndMarginSeconds));
	return FMath::RoundToDouble(Seconds * 1000.0) / 1000.0;
}

TOptional<double> FMantleConsumableEffect::DocumentSeconds(const UMantleWeaponSource& Source)
{
	if (Source.Hold != EMantleWeaponHold::Consumable || Source.ClipUse.IsNull())
	{
		return {};
	}
	const UAnimSequence* Clip = Source.ClipUse.LoadSynchronous();
	return Clip ? MomentIn(ConvertedSeconds(*Clip)) : TOptional<double>();
}

FText FMantleConsumableEffect::Line(const UMantleWeaponSource& Source)
{
	const TOptional<double> Moment = DocumentSeconds(Source);
	if (!Moment.IsSet())
	{
		return FText::GetEmpty();
	}
	double Played = Moment.GetValue();
	if (Source.Consumable.bOverrideUseSeconds)
	{
		Played *= Source.Consumable.UseSeconds / ConvertedSeconds(*Source.ClipUse.LoadSynchronous());
	}
	FNumberFormattingOptions Format;
	Format.SetMinimumFractionalDigits(1);
	Format.SetMaximumFractionalDigits(1);
	return FText::Format(LOCTEXT("EffectAt", "The effect happens at {0} s."), FText::AsNumber(Played, &Format));
}

#undef LOCTEXT_NAMESPACE
