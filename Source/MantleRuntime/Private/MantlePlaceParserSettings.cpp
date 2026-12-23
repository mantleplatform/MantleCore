// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParserShared.h"

#include "MantleEnvironmentOverride.h"
#include "MantlePlaceLimits.h"
#include "MantlePlayStyle.h"

namespace MantlePlaceParserPrivate
{
	/** An optional number of settings.environment: typed, finite and in [Min, Max], or refused. */
	void ReadEnvironmentNumber(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path,
		double Min, double Max, TOptional<double>& Out)
	{
		const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Key);
		if (!Value.IsValid())
		{
			return;
		}
		double Number = 0.0;
		// Typed, not TryGetNumberField: that one reads a numeric string as a number too.
		if (Value->Type != EJson::Number || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number))
		{
			Ctx.Fail(Join(Path, Key), TEXT("must be a number"));
			return;
		}
		if (Number < Min || Number > Max)
		{
			RangeCheck(Ctx, Number, Min, Max, Join(Path, Key));
			return;
		}
		Out = Number;
	}

	/** An optional linear luminance color of settings.environment.fog: three numbers, each 0 to MaxFogColor. */
	void ReadEnvironmentLuminance(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path,
		TOptional<FLinearColor>& Out)
	{
		if (!Obj->HasField(Key))
		{
			return;
		}
		TArray<double> Values;
		if (!ReadNumberArray(Ctx, Obj, Key, 3, Path, Values))
		{
			return;
		}
		bool bOk = true;
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			if (!FMath::IsFinite(Values[Channel]) || Values[Channel] < 0.0 || Values[Channel] > MantleEnvironmentDefaults::MaxFogColor)
			{
				RangeCheck(Ctx, Values[Channel], 0.0, MantleEnvironmentDefaults::MaxFogColor, Index(Join(Path, Key), Channel));
				bOk = false;
			}
		}
		if (bOk)
		{
			Out = FLinearColor(static_cast<float>(Values[0]), static_cast<float>(Values[1]), static_cast<float>(Values[2]));
		}
	}

	/**
	 * settings.environment.exposure: the mode (case-exact), the bias in stops and, with mode auto only, the
	 * brightness range, whose minimum is not above its maximum.
	 */
	void ReadEnvironmentExposure(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Environment, const FString& EnvironmentPath,
		TOptional<FMantleExposureSettings>& Out)
	{
		if (!Environment->HasField(TEXT("exposure")))
		{
			return;
		}
		const FString ExposurePath = Join(EnvironmentPath, TEXT("exposure"));
		const TSharedPtr<FJsonObject>* Exposure = nullptr;
		if (!Environment->TryGetObjectField(TEXT("exposure"), Exposure))
		{
			Ctx.Fail(ExposurePath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Exposure, { TEXT("mode"), TEXT("bias"), TEXT("minBrightness"), TEXT("maxBrightness") }, ExposurePath);

		FMantleExposureSettings Parsed;
		bool bModeValid = true;
		if (const TSharedPtr<FJsonValue> Mode = (*Exposure)->TryGetField(TEXT("mode")))
		{
			if (Mode->Type == EJson::String && Mode->AsString().Equals(TEXT("fixed"), ESearchCase::CaseSensitive))
			{
				Parsed.Mode = EMantleExposureMode::Fixed;
			}
			else if (Mode->Type == EJson::String && Mode->AsString().Equals(TEXT("auto"), ESearchCase::CaseSensitive))
			{
				Parsed.Mode = EMantleExposureMode::Auto;
			}
			else
			{
				Ctx.Fail(Join(ExposurePath, TEXT("mode")), TEXT("must be fixed or auto"));
				bModeValid = false;
			}
		}

		TOptional<double> Bias;
		ReadEnvironmentNumber(Ctx, *Exposure, TEXT("bias"), ExposurePath,
			-MantleEnvironmentDefaults::MaxExposureBias, MantleEnvironmentDefaults::MaxExposureBias, Bias);
		Parsed.Bias = Bias.Get(0.0);

		ReadEnvironmentNumber(Ctx, *Exposure, TEXT("minBrightness"), ExposurePath,
			MantleEnvironmentDefaults::MinExposureBrightness, MantleEnvironmentDefaults::MaxExposureBrightness, Parsed.MinBrightness);
		ReadEnvironmentNumber(Ctx, *Exposure, TEXT("maxBrightness"), ExposurePath,
			MantleEnvironmentDefaults::MinExposureBrightness, MantleEnvironmentDefaults::MaxExposureBrightness, Parsed.MaxBrightness);
		if (bModeValid && Parsed.Mode != EMantleExposureMode::Auto)
		{
			for (const TCHAR* Key : { TEXT("minBrightness"), TEXT("maxBrightness") })
			{
				if ((*Exposure)->HasField(Key))
				{
					Ctx.Fail(Join(ExposurePath, Key), TEXT("is read only with mode auto"));
				}
			}
		}
		if (Parsed.MinBrightness.IsSet() && Parsed.MaxBrightness.IsSet() && *Parsed.MinBrightness > *Parsed.MaxBrightness)
		{
			Ctx.Fail(Join(ExposurePath, TEXT("minBrightness")),
				FString::Printf(TEXT("%g is greater than maxBrightness %g"), *Parsed.MinBrightness, *Parsed.MaxBrightness));
		}
		Out = Parsed;
	}

	/** settings.environment.fog: the height fog's look, each key optional. */
	void ReadEnvironmentFog(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Environment, const FString& EnvironmentPath,
		TOptional<FMantleFogSettings>& Out)
	{
		if (!Environment->HasField(TEXT("fog")))
		{
			return;
		}
		const FString FogPath = Join(EnvironmentPath, TEXT("fog"));
		const TSharedPtr<FJsonObject>* Fog = nullptr;
		if (!Environment->TryGetObjectField(TEXT("fog"), Fog))
		{
			Ctx.Fail(FogPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(
			Ctx, *Fog,
			{ TEXT("density"), TEXT("heightFalloff"), TEXT("inscatteringColor"), TEXT("startDistance"), TEXT("directionalInscatteringColor") },
			FogPath);

		FMantleFogSettings Parsed;
		ReadEnvironmentNumber(Ctx, *Fog, TEXT("density"), FogPath, 0.0, MantleEnvironmentDefaults::MaxFogDensity, Parsed.Density);
		ReadEnvironmentNumber(Ctx, *Fog, TEXT("heightFalloff"), FogPath,
			MantleEnvironmentDefaults::MinFogHeightFalloff, MantleEnvironmentDefaults::MaxFogHeightFalloff, Parsed.HeightFalloff);
		ReadEnvironmentNumber(Ctx, *Fog, TEXT("startDistance"), FogPath, 0.0, MantleEnvironmentDefaults::MaxFogStartDistance, Parsed.StartDistance);
		ReadEnvironmentLuminance(Ctx, *Fog, TEXT("inscatteringColor"), FogPath, Parsed.InscatteringColor);
		ReadEnvironmentLuminance(Ctx, *Fog, TEXT("directionalInscatteringColor"), FogPath, Parsed.DirectionalInscatteringColor);
		Out = Parsed;
	}

	/** settings.environment.skyLight: the scale of Mantle's own sky light, and settings.environment.sun: whether the sun reaches the place. */
	void ReadEnvironmentLighting(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Environment, const FString& EnvironmentPath,
		FMantleEnvironmentSettings& Out)
	{
		if (Environment->HasField(TEXT("skyLight")))
		{
			const FString SkyPath = Join(EnvironmentPath, TEXT("skyLight"));
			const TSharedPtr<FJsonObject>* SkyLight = nullptr;
			if (!Environment->TryGetObjectField(TEXT("skyLight"), SkyLight))
			{
				Ctx.Fail(SkyPath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *SkyLight, { TEXT("intensity") }, SkyPath);
				ReadEnvironmentNumber(Ctx, *SkyLight, TEXT("intensity"), SkyPath, 0.0, 1.0, Out.SkyLightIntensity);
			}
		}
		if (Environment->HasField(TEXT("sun")))
		{
			const FString SunPath = Join(EnvironmentPath, TEXT("sun"));
			const TSharedPtr<FJsonObject>* Sun = nullptr;
			if (!Environment->TryGetObjectField(TEXT("sun"), Sun))
			{
				Ctx.Fail(SunPath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *Sun, { TEXT("direct") }, SunPath);
				bool bDirect = true;
				ReadStrictOptionalBool(Ctx, *Sun, TEXT("direct"), SunPath, bDirect);
				Out.bNoDirectSun = !bDirect;
			}
		}
		bool bOutdoors = true;
		ReadStrictOptionalBool(Ctx, Environment, TEXT("outdoors"), EnvironmentPath, bOutdoors);
		Out.bNoOutdoors = !bOutdoors;
	}

	/**
	 * settings.environment: the place's default look, each key optional, in the script API's
	 * ranges (MantleEnvironmentDefaults) as the schema, validate.py and the backend hold them.
	 */
	void ReadEnvironmentSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, FMantleEnvironmentSettings& Out)
	{
		if (!Settings->HasField(TEXT("environment")))
		{
			return;
		}
		const FString EnvironmentPath = Join(Path, TEXT("environment"));
		const TSharedPtr<FJsonObject>* Environment = nullptr;
		if (!Settings->TryGetObjectField(TEXT("environment"), Environment))
		{
			Ctx.Fail(EnvironmentPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(
			Ctx, *Environment,
			{ TEXT("clockTime"), TEXT("timeScale"), TEXT("weather"), TEXT("colorTint"), TEXT("saturation"),
			  TEXT("bloom"), TEXT("bloomThreshold"), TEXT("colorGrading"), TEXT("colorGradingIntensity"), TEXT("exposure"),
			  TEXT("fog"), TEXT("skyLight"), TEXT("sun"), TEXT("outdoors") },
			EnvironmentPath);
		ReadEnvironmentExposure(Ctx, *Environment, EnvironmentPath, Out.Exposure);
		ReadEnvironmentFog(Ctx, *Environment, EnvironmentPath, Out.Fog);
		ReadEnvironmentLighting(Ctx, *Environment, EnvironmentPath, Out);

		// 24 is the same hour as 0, as Environment.ClockTime wraps it.
		ReadEnvironmentNumber(Ctx, *Environment, TEXT("clockTime"), EnvironmentPath, 0.0, 24.0, Out.ClockTime);
		ReadEnvironmentNumber(Ctx, *Environment, TEXT("timeScale"), EnvironmentPath,
			0.0, MantleEnvironmentDefaults::MaxScriptTimeScale, Out.TimeScale);
		ReadEnvironmentNumber(Ctx, *Environment, TEXT("saturation"), EnvironmentPath,
			0.0, MantleEnvironmentDefaults::MaxScriptSaturation, Out.Saturation);
		ReadEnvironmentNumber(Ctx, *Environment, TEXT("bloom"), EnvironmentPath,
			0.0, MantleEnvironmentDefaults::MaxScriptBloom, Out.Bloom);
		ReadEnvironmentNumber(Ctx, *Environment, TEXT("bloomThreshold"), EnvironmentPath,
			0.0, MantleEnvironmentDefaults::MaxBloomThreshold, Out.BloomThreshold);
		ReadEnvironmentNumber(Ctx, *Environment, TEXT("colorGradingIntensity"), EnvironmentPath,
			0.0, 1.0, Out.ColorGradingIntensity);

		if (const TSharedPtr<FJsonValue> Grading = (*Environment)->TryGetField(TEXT("colorGrading")))
		{
			// Case-exact, as Environment.ColorGrading takes it.
			uint8 Preset = MantleEnvironmentOverrideValues::ColorGradingNone;
			if (Grading->Type == EJson::String && FMantleEnvironmentOverride::ParseColorGradingName(Grading->AsString(), Preset))
			{
				Out.ColorGrading = Preset;
			}
			else
			{
				Ctx.Fail(Join(EnvironmentPath, TEXT("colorGrading")),
					FString::Printf(TEXT("must be %s"), *FMantleEnvironmentOverride::ColorGradingNameList()));
			}
		}

		if (const TSharedPtr<FJsonValue> Weather = (*Environment)->TryGetField(TEXT("weather")))
		{
			EMantleWeatherState State = EMantleWeatherState::Clear;
			if (Weather->Type == EJson::String && MantleParseWeatherState(Weather->AsString(), State))
			{
				Out.Weather = State;
			}
			else
			{
				Ctx.Fail(Join(EnvironmentPath, TEXT("weather")), TEXT("must be one of Clear, PartlyCloudy, Overcast, Rain, Storm"));
			}
		}

		if (const TSharedPtr<FJsonValue> Tint = (*Environment)->TryGetField(TEXT("colorTint")))
		{
			// "#RRGGBB" with the hash, as the schema's pattern has it; ParseHexRgb alone would also
			// take it without.
			const FString Text = Tint->Type == EJson::String ? Tint->AsString() : FString();
			uint32 Rgb = 0;
			if (Text.Len() == 7 && Text[0] == TEXT('#') && FMantleEnvironmentOverride::ParseHexRgb(Text, Rgb))
			{
				Out.ColorTint = Rgb;
			}
			else
			{
				Ctx.Fail(Join(EnvironmentPath, TEXT("colorTint")), TEXT("must be a color \"#RRGGBB\""));
			}
		}
	}

	/** settings.placing: persistence none or server, maxPieces a whole number 1 to FMantlePlaceLimits::MaxPlacedPieces. */
	void ReadPlacingSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, FMantlePlacingSettings& Out)
	{
		if (!Settings->HasField(TEXT("placing")))
		{
			return;
		}
		const FString PlacingPath = Join(Path, TEXT("placing"));
		const TSharedPtr<FJsonObject>* Placing = nullptr;
		if (!Settings->TryGetObjectField(TEXT("placing"), Placing))
		{
			Ctx.Fail(PlacingPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Placing, { TEXT("persistence"), TEXT("maxPieces") }, PlacingPath);
		int32 Persistence = 0;
		OptionalChoice(Ctx, *Placing, TEXT("persistence"), PlacingPath, { TEXT("none"), TEXT("server") }, Persistence);
		Out.Persistence = Persistence == 1 ? EMantlePlacingPersistence::Server : EMantlePlacingPersistence::None;
		// Typed, so a string such as "100" is refused rather than read as a number.
		if (const TSharedPtr<FJsonValue> MaxPieces = (*Placing)->TryGetField(TEXT("maxPieces")))
		{
			const double Value = MaxPieces->Type == EJson::Number ? MaxPieces->AsNumber() : -1.0;
			if (MaxPieces->Type != EJson::Number || Value != FMath::FloorToDouble(Value) || Value < 1.0 || Value > FMantlePlaceLimits::MaxPlacedPieces)
			{
				Ctx.Fail(Join(PlacingPath, TEXT("maxPieces")), FString::Printf(TEXT("must be a whole number from 1 to %d"), FMantlePlaceLimits::MaxPlacedPieces));
			}
			else
			{
				Out.MaxPieces = static_cast<int32>(Value);
			}
		}
	}

	/** settings.fists: damage, reach, heavyMultiplier and chargeSeconds, each a number inside FMantlePlaceLimits' range; one left out keeps its default. */
	void ReadFistsSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, FMantleFistsSettings& Out)
	{
		if (!Settings->HasField(TEXT("fists")))
		{
			return;
		}
		const FString FistsPath = Join(Path, TEXT("fists"));
		const TSharedPtr<FJsonObject>* Fists = nullptr;
		if (!Settings->TryGetObjectField(TEXT("fists"), Fists))
		{
			Ctx.Fail(FistsPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Fists, { TEXT("damage"), TEXT("reach"), TEXT("heavyMultiplier"), TEXT("chargeSeconds") }, FistsPath);
		const auto Read = [&Ctx, Fists, &FistsPath](const TCHAR* Key, const double Min, const double Max, double& Number)
		{
			TOptional<double> Value;
			ReadEnvironmentNumber(Ctx, *Fists, Key, FistsPath, Min, Max, Value);
			Number = Value.Get(Number);
		};
		Read(TEXT("damage"), 0.0, FMantlePlaceLimits::MaxFistDamage, Out.Damage);
		Read(TEXT("reach"), FMantlePlaceLimits::MinFistReach, FMantlePlaceLimits::MaxFistReach, Out.Reach);
		Read(TEXT("heavyMultiplier"), FMantlePlaceLimits::MinFistHeavyMultiplier, FMantlePlaceLimits::MaxFistHeavyMultiplier, Out.HeavyMultiplier);
		Read(TEXT("chargeSeconds"), FMantlePlaceLimits::MinFistChargeSeconds, FMantlePlaceLimits::MaxFistChargeSeconds, Out.ChargeSeconds);
	}

	/** settings.worldItems: persistence none or server. */
	void ReadWorldItemsSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, FMantleWorldItemsSettings& Out)
	{
		if (!Settings->HasField(TEXT("worldItems")))
		{
			return;
		}
		const FString ItemsPath = Join(Path, TEXT("worldItems"));
		const TSharedPtr<FJsonObject>* WorldItems = nullptr;
		if (!Settings->TryGetObjectField(TEXT("worldItems"), WorldItems))
		{
			Ctx.Fail(ItemsPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *WorldItems, { TEXT("persistence") }, ItemsPath);
		int32 Persistence = 0;
		OptionalChoice(Ctx, *WorldItems, TEXT("persistence"), ItemsPath, { TEXT("none"), TEXT("server") }, Persistence);
		Out.Persistence = Persistence == 1 ? EMantleWorldItemsPersistence::Server : EMantleWorldItemsPersistence::None;
	}

	/** A box's minX, maxX, minY and maxY: all four required, each min below its max. False, with the errors, when it is not that. */
	bool ReadBoxSides(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Box, const FString& Path, double& MinX, double& MaxX, double& MinY, double& MaxY)
	{
		bool bAllSides = true;
		const auto ReadSide = [&](const TCHAR* Key, double& Side)
		{
			const TSharedPtr<FJsonValue> Value = Box->TryGetField(Key);
			if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Value->AsNumber()))
			{
				Ctx.Fail(Join(Path, Key), TEXT("required number is missing"));
				bAllSides = false;
				return;
			}
			Side = Value->AsNumber();
		};
		ReadSide(TEXT("minX"), MinX);
		ReadSide(TEXT("maxX"), MaxX);
		ReadSide(TEXT("minY"), MinY);
		ReadSide(TEXT("maxY"), MaxY);
		if (bAllSides && (MinX >= MaxX || MinY >= MaxY))
		{
			Ctx.Fail(Path, TEXT("each min must be below its max"));
			return false;
		}
		return bAllSides;
	}

	/**
	 * settings.minimap.image: 1 to MaxMinimapImageRows rows of 1 to MaxMinimapImageColumns asset ids, every row as long as
	 * the first, and the box the picture covers (all four sides, each min below its max). Out is left alone when anything
	 * is wrong. That each id names a Texture is the backend's to check (the skybox's rule, #454): the parser reads no
	 * asset kinds from a setting.
	 */
	void ReadMinimapImage(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Minimap, const FString& MinimapPath, FMantleMinimapImage& Out)
	{
		if (!Minimap->HasField(TEXT("image")))
		{
			return;
		}
		const FString ImagePath = Join(MinimapPath, TEXT("image"));
		const TSharedPtr<FJsonObject>* Image = nullptr;
		if (!Minimap->TryGetObjectField(TEXT("image"), Image))
		{
			Ctx.Fail(ImagePath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Image, { TEXT("tiles"), TEXT("bounds") }, ImagePath);
		FMantleMinimapImage Parsed;
		bool bAllValid = true;

		const FString TilesPath = Join(ImagePath, TEXT("tiles"));
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!(*Image)->TryGetArrayField(TEXT("tiles"), Rows))
		{
			Ctx.Fail(TilesPath, TEXT("required array is missing or not an array"));
			bAllValid = false;
		}
		else
		{
			if (Rows->Num() < 1 || Rows->Num() > FMantlePlaceLimits::MaxMinimapImageRows)
			{
				Ctx.Fail(TilesPath, FString::Printf(TEXT("has %d rows; a minimap picture has 1 to %d"), Rows->Num(), FMantlePlaceLimits::MaxMinimapImageRows));
				bAllValid = false;
			}
			for (int32 Row = 0; Row < Rows->Num(); ++Row)
			{
				const FString RowPath = Index(TilesPath, Row);
				const TArray<TSharedPtr<FJsonValue>>* Tiles = nullptr;
				if (!(*Rows)[Row].IsValid() || !(*Rows)[Row]->TryGetArray(Tiles))
				{
					Ctx.Fail(RowPath, TEXT("must be an array"));
					bAllValid = false;
					continue;
				}
				if (Tiles->Num() < 1 || Tiles->Num() > FMantlePlaceLimits::MaxMinimapImageColumns)
				{
					Ctx.Fail(RowPath, FString::Printf(TEXT("has %d tiles; a row has 1 to %d"), Tiles->Num(), FMantlePlaceLimits::MaxMinimapImageColumns));
					bAllValid = false;
				}
				else if (Parsed.Tiles.Num() > 0 && Tiles->Num() != Parsed.Tiles[0].Num())
				{
					Ctx.Fail(RowPath, FString::Printf(TEXT("has %d tiles; every row needs as many as the first (%d)"), Tiles->Num(), Parsed.Tiles[0].Num()));
					bAllValid = false;
				}
				TArray<FString>& Ids = Parsed.Tiles.AddDefaulted_GetRef();
				for (int32 Column = 0; Column < Tiles->Num(); ++Column)
				{
					const TSharedPtr<FJsonValue>& Tile = (*Tiles)[Column];
					if (!Tile.IsValid() || Tile->Type != EJson::String || !IsAssetIdShape(Tile->AsString()))
					{
						Ctx.Fail(Index(RowPath, Column), TEXT("must be an asset id (ast_ and 4 to 40 lowercase letters, digits or underscores)"));
						bAllValid = false;
						continue;
					}
					Ids.Add(Tile->AsString());
				}
			}
		}

		const FString BoundsPath = Join(ImagePath, TEXT("bounds"));
		const TSharedPtr<FJsonObject>* Bounds = nullptr;
		if (!(*Image)->TryGetObjectField(TEXT("bounds"), Bounds))
		{
			Ctx.Fail(BoundsPath, TEXT("required object is missing or not an object"));
			bAllValid = false;
		}
		else
		{
			RequireNoUnknownKeys(Ctx, *Bounds, { TEXT("minX"), TEXT("maxX"), TEXT("minY"), TEXT("maxY") }, BoundsPath);
			bAllValid &= ReadBoxSides(Ctx, *Bounds, BoundsPath, Parsed.MinX, Parsed.MaxX, Parsed.MinY, Parsed.MaxY);
		}
		if (bAllValid)
		{
			Out = MoveTemp(Parsed);
		}
	}

	/**
	 * settings.minimap: the closed set of optional keys. Enums are case-exact, numbers and booleans typed (a string such
	 * as "200" or "off" is refused) and numbers in the ranges FMantlePlaceLimits states, as the schema says.
	 */
	void ReadMinimapSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, FMantleMinimapSettings& Out)
	{
		if (!Settings->HasField(TEXT("minimap")))
		{
			return;
		}
		const FString MinimapPath = Join(Path, TEXT("minimap"));
		const TSharedPtr<FJsonObject>* Minimap = nullptr;
		if (!Settings->TryGetObjectField(TEXT("minimap"), Minimap))
		{
			Ctx.Fail(MinimapPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Minimap,
			{ TEXT("enabled"), TEXT("shape"), TEXT("anchor"), TEXT("offset"), TEXT("size"), TEXT("rim"), TEXT("rotate"),
			  TEXT("range"), TEXT("fullMap"), TEXT("players"), TEXT("image") },
			MinimapPath);

		ReadStrictOptionalBool(Ctx, *Minimap, TEXT("enabled"), MinimapPath, Out.bEnabled);
		ReadStrictOptionalBool(Ctx, *Minimap, TEXT("rim"), MinimapPath, Out.bRim);
		ReadStrictOptionalBool(Ctx, *Minimap, TEXT("fullMap"), MinimapPath, Out.bFullMap);

		// Each list is in its enum's order, so the index OptionalChoice finds is the enum value.
		int32 Shape = static_cast<int32>(Out.Shape);
		OptionalChoice(Ctx, *Minimap, TEXT("shape"), MinimapPath, { TEXT("circle"), TEXT("square") }, Shape);
		Out.Shape = static_cast<EMantleMinimapShape>(Shape);
		int32 Anchor = static_cast<int32>(Out.Anchor);
		OptionalChoice(Ctx, *Minimap, TEXT("anchor"), MinimapPath,
			{ TEXT("topLeft"), TEXT("topCenter"), TEXT("topRight"), TEXT("centerLeft"), TEXT("centerRight"),
			  TEXT("bottomLeft"), TEXT("bottomCenter"), TEXT("bottomRight") },
			Anchor);
		Out.Anchor = static_cast<EMantleMinimapAnchor>(Anchor);
		int32 Rotate = static_cast<int32>(Out.Rotate);
		OptionalChoice(Ctx, *Minimap, TEXT("rotate"), MinimapPath, { TEXT("camera"), TEXT("north") }, Rotate);
		Out.Rotate = static_cast<EMantleMinimapRotate>(Rotate);
		int32 Players = static_cast<int32>(Out.Players);
		OptionalChoice(Ctx, *Minimap, TEXT("players"), MinimapPath, { TEXT("nearby"), TEXT("off") }, Players);
		Out.Players = static_cast<EMantleMinimapPlayers>(Players);

		TOptional<double> Size;
		ReadEnvironmentNumber(Ctx, *Minimap, TEXT("size"), MinimapPath, FMantlePlaceLimits::MinMinimapSize, FMantlePlaceLimits::MaxMinimapSize, Size);
		if (Size.IsSet())
		{
			Out.Size = *Size;
		}
		TOptional<double> Range;
		ReadEnvironmentNumber(Ctx, *Minimap, TEXT("range"), MinimapPath, FMantlePlaceLimits::MinMinimapRange, FMantlePlaceLimits::MaxMinimapRange, Range);
		if (Range.IsSet())
		{
			Out.Range = *Range;
		}

		// [x, y] in dp, typed: a numeric string is refused here as it is in size and range.
		if (const TSharedPtr<FJsonValue> OffsetValue = (*Minimap)->TryGetField(TEXT("offset")))
		{
			const FString OffsetPath = Join(MinimapPath, TEXT("offset"));
			const TArray<TSharedPtr<FJsonValue>>* Offset = nullptr;
			if (!OffsetValue->TryGetArray(Offset))
			{
				Ctx.Fail(OffsetPath, TEXT("must be an array of 2 numbers"));
			}
			else if (Offset->Num() != 2)
			{
				Ctx.Fail(OffsetPath, FString::Printf(TEXT("expected 2 numbers, got %d"), Offset->Num()));
			}
			else
			{
				double Axis[2] = { Out.Offset.X, Out.Offset.Y };
				bool bBothValid = true;
				for (int32 I = 0; I < 2; ++I)
				{
					const TSharedPtr<FJsonValue>& Item = (*Offset)[I];
					if (!Item.IsValid() || Item->Type != EJson::Number || !FMath::IsFinite(Item->AsNumber()))
					{
						Ctx.Fail(Index(OffsetPath, I), TEXT("must be a number"));
						bBothValid = false;
					}
					else if (Item->AsNumber() < -FMantlePlaceLimits::MaxMinimapOffset || Item->AsNumber() > FMantlePlaceLimits::MaxMinimapOffset)
					{
						RangeCheck(Ctx, Item->AsNumber(), -FMantlePlaceLimits::MaxMinimapOffset, FMantlePlaceLimits::MaxMinimapOffset, Index(OffsetPath, I));
						bBothValid = false;
					}
					else
					{
						Axis[I] = Item->AsNumber();
					}
				}
				if (bBothValid)
				{
					Out.Offset = FVector2D(Axis[0], Axis[1]);
				}
			}
		}

		ReadMinimapImage(Ctx, *Minimap, MinimapPath, Out.Image);
	}

	/** settings.playStyle.options for TopDown: the options Player:SetPlayStyle takes, each in its range, Distance between MinDistance and MaxDistance. */
	bool ReadTopDownPlayStyleOptions(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Options, const FString& OptionsPath, FMantleTopDownOptions& Result)
	{
		bool bAllValid = true;
		for (const auto& Pair : Options->Values)
		{
			// UE 5.8 keys FJsonObject::Values by TSharedString, not FString.
			const FString OptionKey(Pair.Key.ToView());
			const FString OptionPath = Join(OptionsPath, OptionKey);
			const TSharedPtr<FJsonValue>& Value = Pair.Value;
			if (MantlePlayStyle::IsNumberOption(OptionKey))
			{
				FString Error;
				if (!Value.IsValid() || Value->Type != EJson::Number)
				{
					Ctx.Fail(OptionPath, TEXT("must be a number"));
					bAllValid = false;
				}
				else if (!MantlePlayStyle::ApplyNumber(Result, OptionKey, Value->AsNumber(), Error))
				{
					Ctx.Fail(OptionPath, Error);
					bAllValid = false;
				}
			}
			else if (MantlePlayStyle::IsFlagOption(OptionKey))
			{
				if (!Value.IsValid() || Value->Type != EJson::Boolean)
				{
					Ctx.Fail(OptionPath, TEXT("must be true or false"));
					bAllValid = false;
				}
				else
				{
					MantlePlayStyle::ApplyFlag(Result, OptionKey, Value->AsBool());
				}
			}
			else
			{
				Ctx.Fail(OptionPath, TEXT("is not a top-down play style option"));
				bAllValid = false;
			}
		}
		FString Error;
		if (bAllValid && !MantlePlayStyle::Finish(Result, Error))
		{
			// At the option at fault, as the Go validator and validate.py report it.
			Ctx.Fail(Join(OptionsPath, Result.MinDistance > Result.MaxDistance ? TEXT("MinDistance") : TEXT("Distance")), Error);
			return false;
		}
		return bAllValid;
	}

	/** settings.playStyle.options for SideScroll: Path (2 to 64 [x,y,z] points), Distance, Height, LookAhead, FieldOfView and Bounds {Min, Max}. */
	bool ReadSideScrollPlayStyleOptions(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Options, const FString& OptionsPath, FMantleSideScrollOptions& Result)
	{
		bool bAllValid = true;
		for (const auto& Pair : Options->Values)
		{
			const FString OptionKey(Pair.Key.ToView());
			const FString OptionPath = Join(OptionsPath, OptionKey);
			const TSharedPtr<FJsonValue>& Value = Pair.Value;
			FString Error;
			if (MantlePlayStyle::IsSideScrollNumberOption(OptionKey))
			{
				if (!Value.IsValid() || Value->Type != EJson::Number)
				{
					Ctx.Fail(OptionPath, TEXT("must be a number"));
					bAllValid = false;
				}
				else if (!MantlePlayStyle::ApplySideScrollNumber(Result, OptionKey, Value->AsNumber(), Error))
				{
					Ctx.Fail(OptionPath, Error);
					bAllValid = false;
				}
			}
			else if (OptionKey == TEXT("Path"))
			{
				const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
				if (!Value.IsValid() || !Value->TryGetArray(Items))
				{
					Ctx.Fail(OptionPath, TEXT("must be an array of [x, y, z] points"));
					bAllValid = false;
					continue;
				}
				TArray<FVector> Points;
				bool bPointsValid = true;
				for (int32 PointIndex = 0; PointIndex < Items->Num(); ++PointIndex)
				{
					const TArray<TSharedPtr<FJsonValue>>* Coordinates = nullptr;
					double X = 0.0;
					double Y = 0.0;
					double Z = 0.0;
					if (!(*Items)[PointIndex]->TryGetArray(Coordinates) || Coordinates->Num() != 3 || !(*Coordinates)[0]->TryGetNumber(X)
						|| !(*Coordinates)[1]->TryGetNumber(Y) || !(*Coordinates)[2]->TryGetNumber(Z))
					{
						Ctx.Fail(Index(OptionPath, PointIndex), TEXT("must be a point of three numbers [x, y, z]"));
						bPointsValid = false;
						break;
					}
					Points.Add(FVector(X, Y, Z));
				}
				if (!bPointsValid)
				{
					bAllValid = false;
				}
				else if (!MantlePlayStyle::ApplySideScrollPath(Result, Points, Error))
				{
					Ctx.Fail(OptionPath, Error);
					bAllValid = false;
				}
			}
			else if (OptionKey == TEXT("Bounds"))
			{
				const TSharedPtr<FJsonObject>* BoundsObject = nullptr;
				if (!Value.IsValid() || !Value->TryGetObject(BoundsObject))
				{
					Ctx.Fail(OptionPath, TEXT("must be an object {Min, Max}"));
					bAllValid = false;
					continue;
				}
				RequireNoUnknownKeys(Ctx, *BoundsObject, { TEXT("Min"), TEXT("Max") }, OptionPath);
				double Min = 0.0;
				double Max = 0.0;
				if (!RequireNumber(Ctx, *BoundsObject, TEXT("Min"), OptionPath, Min) || !RequireNumber(Ctx, *BoundsObject, TEXT("Max"), OptionPath, Max))
				{
					bAllValid = false;
				}
				else if (!MantlePlayStyle::ApplySideScrollBounds(Result, Min, Max, Error))
				{
					Ctx.Fail(OptionPath, Error);
					bAllValid = false;
				}
			}
			else
			{
				Ctx.Fail(OptionPath, TEXT("is not a side-scroll play style option"));
				bAllValid = false;
			}
		}
		FString Error;
		if (bAllValid && !MantlePlayStyle::FinishSideScroll(Result, Error))
		{
			Ctx.Fail(Join(OptionsPath, TEXT("Bounds")), Error);
			return false;
		}
		return bAllValid;
	}

	/**
	 * settings.playStyle: style Default, TopDown or SideScroll, and the options Player:SetPlayStyle takes for it,
	 * each in its range. Options on Default are refused. The rules are MantlePlayStyle's.
	 */
	void ReadPlayStyleSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, FMantlePlayStyle& Out)
	{
		if (!Settings->HasField(TEXT("playStyle")))
		{
			return;
		}
		const FString StylePath = Join(Path, TEXT("playStyle"));
		const TSharedPtr<FJsonObject>* PlayStyle = nullptr;
		if (!Settings->TryGetObjectField(TEXT("playStyle"), PlayStyle))
		{
			Ctx.Fail(StylePath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *PlayStyle, { TEXT("style"), TEXT("options") }, StylePath);
		FMantlePlayStyle Result;
		int32 Style = 0;
		OptionalChoice(Ctx, *PlayStyle, TEXT("style"), StylePath, { TEXT("Default"), TEXT("TopDown"), TEXT("SideScroll") }, Style);
		Result.Style = Style == 1 ? EMantlePlayStyle::TopDown : Style == 2 ? EMantlePlayStyle::SideScroll : EMantlePlayStyle::Default;
		if (!(*PlayStyle)->HasField(TEXT("options")))
		{
			Out = Result;
			return;
		}
		const FString OptionsPath = Join(StylePath, TEXT("options"));
		const TSharedPtr<FJsonObject>* Options = nullptr;
		if (!(*PlayStyle)->TryGetObjectField(TEXT("options"), Options))
		{
			Ctx.Fail(OptionsPath, TEXT("must be an object"));
			return;
		}
		if (Result.Style == EMantlePlayStyle::Default)
		{
			Ctx.Fail(OptionsPath, TEXT("is allowed only when style is TopDown or SideScroll"));
			return;
		}
		const bool bValid = Result.Style == EMantlePlayStyle::TopDown
			? ReadTopDownPlayStyleOptions(Ctx, *Options, OptionsPath, Result.TopDown)
			: ReadSideScrollPlayStyleOptions(Ctx, *Options, OptionsPath, Result.SideScroll);
		if (bValid)
		{
			Out = Result;
		}
	}
}

void MantlePlaceParserPrivate::ReadSettings(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// settings — every field optional, defaults already set
	const TSharedPtr<FJsonObject>* SettingsObj = nullptr;
	if (Root->TryGetObjectField(TEXT("settings"), SettingsObj))
	{
		RequireNoUnknownKeys(
			Ctx, *SettingsObj,
			{ TEXT("maxPlayers"), TEXT("gravity"), TEXT("skybox"), TEXT("ambientLight"),
			  TEXT("respawnMode"), TEXT("streamingDistance"), TEXT("allowCommunityServers"),
			  TEXT("allowPrivateServers"), TEXT("avatarHeight"), TEXT("environment"), TEXT("carjacking"), TEXT("water"),
			  TEXT("maxCarriedTools"), TEXT("allowToolSwap"), TEXT("killZ"), TEXT("boundary"), TEXT("placing"), TEXT("playStyle"), TEXT("worldItems"), TEXT("health"), TEXT("combat"), TEXT("fists"), TEXT("minimap") },
			TEXT("/settings"));

		double MaxPlayers = Place.Settings.MaxPlayers;
		OptionalNumber(*SettingsObj, TEXT("maxPlayers"), MaxPlayers);
		Place.Settings.MaxPlayers = static_cast<int32>(MaxPlayers);
		// Capped (MaxPlayersPerServer) below Iris's hard 128-connection-per-ReplicationSystem ceiling
		// (Engine/Source/Runtime/Net/Iris/Private/Iris/ReplicationSystem/ReplicationConnections.h,
		// not exposed to config, with a reported Linux server crash at the 128th connection).
		RangeCheck(Ctx, MaxPlayers, 1.0, FMantlePlaceLimits::MaxPlayersPerServer, TEXT("/settings/maxPlayers"));

		OptionalNumber(*SettingsObj, TEXT("gravity"), Place.Settings.Gravity);
		RangeCheck(Ctx, Place.Settings.Gravity, -FMantlePlaceLimits::MaxSettingsGravity, FMantlePlaceLimits::MaxSettingsGravity, TEXT("/settings/gravity"));
		OptionalString(*SettingsObj, TEXT("skybox"), Place.Settings.Skybox);
		OptionalString(*SettingsObj, TEXT("respawnMode"), Place.Settings.RespawnMode);
		OptionalBool(*SettingsObj, TEXT("allowCommunityServers"), Place.Settings.bAllowCommunityServers);
		OptionalBool(*SettingsObj, TEXT("allowPrivateServers"), Place.Settings.bAllowPrivateServers);
		// "player" (the default) or "uniform", case-exact as the schema's enum is.
		if (const TSharedPtr<FJsonValue> AvatarHeight = (*SettingsObj)->TryGetField(TEXT("avatarHeight")))
		{
			FString AvatarHeightValue;
			if (AvatarHeight->Type == EJson::String)
			{
				AvatarHeightValue = AvatarHeight->AsString();
			}
			const bool bPlayer = AvatarHeightValue.Equals(TEXT("player"), ESearchCase::CaseSensitive);
			const bool bUniform = AvatarHeightValue.Equals(TEXT("uniform"), ESearchCase::CaseSensitive);
			if (!bPlayer && !bUniform)
			{
				Ctx.Fail(TEXT("/settings/avatarHeight"), TEXT("must be \"player\" or \"uniform\""));
			}
			Place.Settings.bUniformAvatarHeight = bUniform;
		}
		// Typed, so a string such as "off" is refused rather than read as a boolean.
		ReadStrictOptionalBool(Ctx, *SettingsObj, TEXT("carjacking"), TEXT("/settings"), Place.Settings.bCarjacking);
		// How many Tools a Backpack holds (Fists not counted): a whole number 1 to 64, the schema's range.
		if (const TSharedPtr<FJsonValue> MaxCarried = (*SettingsObj)->TryGetField(TEXT("maxCarriedTools")))
		{
			const double Value = MaxCarried->Type == EJson::Number ? MaxCarried->AsNumber() : -1.0;
			if (MaxCarried->Type != EJson::Number || Value != FMath::FloorToDouble(Value) || Value < 1.0 || Value > 64.0)
			{
				Ctx.Fail(TEXT("/settings/maxCarriedTools"), TEXT("must be a whole number from 1 to 64"));
			}
			else
			{
				Place.Settings.MaxCarriedTools = static_cast<int32>(Value);
			}
		}
		ReadStrictOptionalBool(Ctx, *SettingsObj, TEXT("allowToolSwap"), TEXT("/settings"), Place.Settings.bAllowToolSwap);
		// Whether players have health and the built-in combat moves; both off unless the file turns them on.
		ReadStrictOptionalBool(Ctx, *SettingsObj, TEXT("health"), TEXT("/settings"), Place.Settings.bHealth);
		ReadStrictOptionalBool(Ctx, *SettingsObj, TEXT("combat"), TEXT("/settings"), Place.Settings.bCombat);
		ReadFistsSettings(Ctx, *SettingsObj, TEXT("/settings"), Place.Settings.Fists);
		// The kill floor's height in cm, any finite number; absent means the game mode works it out from the built place.
		if (const TSharedPtr<FJsonValue> KillZ = (*SettingsObj)->TryGetField(TEXT("killZ")))
		{
			if (KillZ->Type != EJson::Number || !FMath::IsFinite(KillZ->AsNumber()))
			{
				Ctx.Fail(TEXT("/settings/killZ"), TEXT("must be a number"));
			}
			else
			{
				Place.Settings.KillZ = KillZ->AsNumber();
			}
		}
		// The map boundary, a box in cm; every side required, min below max.
		if (const TSharedPtr<FJsonValue> BoundaryValue = (*SettingsObj)->TryGetField(TEXT("boundary")))
		{
			const TSharedPtr<FJsonObject>* BoundaryObj = nullptr;
			if (!BoundaryValue->TryGetObject(BoundaryObj))
			{
				Ctx.Fail(TEXT("/settings/boundary"), TEXT("expected an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *BoundaryObj, { TEXT("minX"), TEXT("maxX"), TEXT("minY"), TEXT("maxY") }, TEXT("/settings/boundary"));
				FMantleMapBoundary Box;
				if (ReadBoxSides(Ctx, *BoundaryObj, TEXT("/settings/boundary"), Box.MinX, Box.MaxX, Box.MinY, Box.MaxY))
				{
					Place.Settings.Boundary = Box;
				}
			}
		}
		ReadEnvironmentSettings(Ctx, *SettingsObj, TEXT("/settings"), Place.Settings.Environment);
		ReadWaterZone(Ctx, *SettingsObj, TEXT("/settings"), Place.Settings.Water);
		ReadPlacingSettings(Ctx, *SettingsObj, TEXT("/settings"), Place.Settings.Placing);
		ReadWorldItemsSettings(Ctx, *SettingsObj, TEXT("/settings"), Place.Settings.WorldItems);
		ReadPlayStyleSettings(Ctx, *SettingsObj, TEXT("/settings"), Place.Settings.PlayStyle);
		ReadMinimapSettings(Ctx, *SettingsObj, TEXT("/settings"), Place.Settings.Minimap);

		// Deprecated: still accepted, so existing place files parse, but nothing reads it
		// at runtime and the exporter no longer writes it.
		if ((*SettingsObj)->HasField(TEXT("ambientLight")))
		{
			ReadColor(Ctx, *SettingsObj, TEXT("ambientLight"), TEXT("/settings"), Place.Settings.AmbientLight);
		}

		// Deprecated: still accepted and still checked, so existing place files parse the
		// same, but nothing reads it at runtime and the exporter no longer writes it.
		OptionalNumber(*SettingsObj, TEXT("streamingDistance"), Place.Settings.StreamingDistance);
		RequirePositive(Ctx, Place.Settings.StreamingDistance, TEXT("/settings/streamingDistance"));
	}
	else
	{
		Ctx.Fail(TEXT("/settings"), TEXT("required object is missing"));
	}
}
