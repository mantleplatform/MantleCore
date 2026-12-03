// Copyright Joshua Eger. All Rights Reserved.
#include "MantleConsumableEffect.h"
#include "MantlePlaceAssets.h"
#include "MantleWeaponSource.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Misc/PackageName.h"

#define LOCTEXT_NAMESPACE "MantleConsumableEffect"

double FMantleConsumableEffect::ConvertedSeconds(const UAnimSequence& Sequence)
{
	const IAnimationDataModel* Model = Sequence.GetDataModel();
	if (!Model)
	{
		return 0.0;
	}
	// As FMantleAnimClipWriter::SampleOnMesh counts the frames. A retargeted copy is within a frame of this, inside the end margin.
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
	// A clip that is gone has no moment (the export refuses it); asking the loader for it would only warn.
	const UAnimSequence* Clip = Source.ClipUse.Get();
	if (!Clip && FPackageName::DoesPackageExist(Source.ClipUse.ToSoftObjectPath().GetLongPackageName()))
	{
		Clip = Source.ClipUse.LoadSynchronous();
	}
	return Clip ? MomentIn(ConvertedSeconds(*Clip)) : TOptional<double>();
}

bool FMantleConsumableEffect::OffersUseTime(const UMantleWeaponSource& Source)
{
	return Source.ClipUse.IsNull();
}

FString FMantleConsumableEffect::UseTimeSummary(const UMantleWeaponSource& Source)
{
	if (!OffersUseTime(Source))
	{
		return TEXT("your Use animation's length");
	}
	return Source.Consumable.bOverrideUseSeconds ? FString::Printf(TEXT("%.1f seconds"), Source.Consumable.UseSeconds) : FString(TEXT("the animation's own length"));
}

FText FMantleConsumableEffect::Line(const UMantleWeaponSource& Source)
{
	const TOptional<double> Moment = DocumentSeconds(Source);
	if (!Moment.IsSet())
	{
		return FText::GetEmpty();
	}
	FNumberFormattingOptions Format;
	Format.SetMinimumFractionalDigits(1);
	Format.SetMaximumFractionalDigits(1);
	return FText::Format(LOCTEXT("EffectAt", "The effect happens at {0} s."), FText::AsNumber(Moment.GetValue(), &Format));
}

#undef LOCTEXT_NAMESPACE
