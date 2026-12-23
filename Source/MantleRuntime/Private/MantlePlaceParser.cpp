// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParser.h"
#include "MantleMemoryTags.h"
#include "MantleConstraint.h"
#include "MantleCrowdWornSlots.h"
#include "MantleEnvironmentOverride.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceLimits.h"
#include "MantlePlaceStorage.h"
#include "MantlePlayStyle.h"
#include "MantleRuntime.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Containers/StringConv.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	/** Accumulates errors with a JSON-pointer-style path, matching the Python validator's output. */
	class FParseContext
	{
	public:
		TArray<FMantleParseError> Errors;

		/** An offline preview's bundle: a VehicleSpawn may carry the draft form, a raw uploaded vehicle id the bundle holds. */
		bool bAcceptDraftVehicleIds = false;

		void Fail(const FString& Path, const FString& Message)
		{
			Errors.Add(FMantleParseError{ Path, Message });
		}
	};

	FString Join(const FString& Path, const FString& Key)
	{
		return Path + TEXT("/") + Key;
	}

	FString Index(const FString& Path, int32 Idx)
	{
		return Path + TEXT("/") + FString::FromInt(Idx);
	}

	/** Enforces additionalProperties:false — an unknown property is as fatal as an unknown type. */
	void RequireNoUnknownKeys(
		FParseContext& Ctx,
		const TSharedPtr<FJsonObject>& Obj,
		std::initializer_list<const TCHAR*> Known,
		const FString& Path)
	{
		for (const auto& Pair : Obj->Values)
		{
			// UE 5.8 keys FJsonObject::Values by TSharedString, not FString.
			const FString Key(Pair.Key.ToView());

			bool bFound = false;
			for (const TCHAR* K : Known)
			{
				if (Key.Equals(K, ESearchCase::CaseSensitive))
				{
					bFound = true;
					break;
				}
			}
			if (!bFound)
			{
				Ctx.Fail(Join(Path, Key), TEXT("unknown property"));
			}
		}
	}

	bool RequireString(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, FString& Out)
	{
		// TryGetStringField also turns a number into its text, so the type is checked first: a weightmap2
		// of 7 is not a string, and neither is any other id the schema asks for as one.
		const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Key);
		if (!Value.IsValid() || Value->Type != EJson::String || !Obj->TryGetStringField(Key, Out))
		{
			Ctx.Fail(Join(Path, Key), TEXT("required string is missing or not a string"));
			return false;
		}
		return true;
	}

	void OptionalString(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, FString& Out)
	{
		Obj->TryGetStringField(Key, Out);
	}

	bool RequireNumber(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, double& Out)
	{
		if (!Obj->TryGetNumberField(Key, Out))
		{
			Ctx.Fail(Join(Path, Key), TEXT("required number is missing or not a number"));
			return false;
		}
		return true;
	}

	void OptionalNumber(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, double& Out)
	{
		double Value;
		if (Obj->TryGetNumberField(Key, Value))
		{
			Out = Value;
		}
	}

	void OptionalBool(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, bool& Out)
	{
		bool Value;
		if (Obj->TryGetBoolField(Key, Value))
		{
			Out = Value;
		}
	}

	bool IsLocale(const FString& Value)
	{
		FString Language, Region;
		if (Value.Split(TEXT("-"), &Language, &Region))
		{
			return (Language.Len() == 2 || Language.Len() == 3) && Language.ToLower() == Language
				&& Region.Len() == 2 && Region.ToUpper() == Region;
		}
		return (Value.Len() == 2 || Value.Len() == 3) && Value.ToLower() == Value;
	}

	bool IsLocalizationKey(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 96) return false;
		for (const TCHAR Character : Value)
		{
			if (!(FChar::IsAlnum(Character) || Character == TEXT('.') || Character == TEXT('_') ||
				Character == TEXT('-') || Character == TEXT(':'))) return false;
		}
		return true;
	}

	void RangeCheck(FParseContext& Ctx, double Value, double Min, double Max, const FString& Path)
	{
		if (Value < Min || Value > Max)
		{
			Ctx.Fail(Path, FString::Printf(TEXT("%g is outside the permitted range [%g, %g]"), Value, Min, Max));
		}
	}

	void RequirePositive(FParseContext& Ctx, double Value, const FString& Path)
	{
		if (Value <= 0.0)
		{
			Ctx.Fail(Path, FString::Printf(TEXT("%g must be greater than zero"), Value));
		}
	}

	/**
	 * A script path is relative to Scripts/ and must start with exactly one of the three
	 * case-exact top folders, followed by non-empty segments of path-safe characters: the
	 * schema's pattern, as the backend applies it. On success OutTopFolder names which
	 * one, for the side/path match check.
	 */
	bool IsScriptPath(const FString& Value, FString& OutTopFolder)
	{
		return FMantlePlaceLimits::IsScriptPath(Value, &OutTopFolder);
	}

	/** The side a script's path top folder implies, matching IsScriptPath's OutTopFolder. */
	const TCHAR* ExpectedSideForTopFolder(const FString& TopFolder)
	{
		if (TopFolder == TEXT("Server")) return TEXT("server");
		if (TopFolder == TEXT("Client")) return TEXT("client");
		return TEXT("shared");
	}

	/** Reads a fixed-length numeric array. */
	bool ReadNumberArray(
		FParseContext& Ctx,
		const TSharedPtr<FJsonObject>& Obj,
		const TCHAR* Key,
		int32 Expected,
		const FString& Path,
		TArray<double>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Obj->TryGetArrayField(Key, Array))
		{
			Ctx.Fail(Join(Path, Key), TEXT("required array is missing or not an array"));
			return false;
		}

		if (Array->Num() != Expected)
		{
			Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("expected %d numbers, got %d"), Expected, Array->Num()));
			return false;
		}

		Out.Reset(Expected);
		for (int32 i = 0; i < Array->Num(); ++i)
		{
			double Value = 0.0;
			if (!(*Array)[i]->TryGetNumber(Value))
			{
				Ctx.Fail(Index(Join(Path, Key), i), TEXT("expected a number"));
				return false;
			}
			Out.Add(Value);
		}
		return true;
	}

	bool ReadColor(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, FLinearColor& Out)
	{
		TArray<double> Values;
		if (!ReadNumberArray(Ctx, Obj, Key, 3, Path, Values))
		{
			return false;
		}

		bool bOk = true;
		for (int32 i = 0; i < 3; ++i)
		{
			if (Values[i] < 0.0 || Values[i] > 1.0)
			{
				Ctx.Fail(
					Index(Join(Path, Key), i),
					FString::Printf(TEXT("%g is outside the permitted range [0, 1]"), Values[i]));
				bOk = false;
			}
		}

		Out = FLinearColor(
			static_cast<float>(Values[0]),
			static_cast<float>(Values[1]),
			static_cast<float>(Values[2]));
		return bOk;
	}

	bool ReadTransform(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Parent, const FString& Path, FTransform& Out)
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		if (!Parent->TryGetObjectField(TEXT("transform"), Obj))
		{
			Ctx.Fail(Join(Path, TEXT("transform")), TEXT("required object is missing"));
			return false;
		}

		const FString TPath = Join(Path, TEXT("transform"));
		RequireNoUnknownKeys(Ctx, *Obj, { TEXT("location"), TEXT("rotation"), TEXT("scale") }, TPath);

		TArray<double> Location, Rotation, Scale;
		const bool bLoc = ReadNumberArray(Ctx, *Obj, TEXT("location"), 3, TPath, Location);
		const bool bRot = ReadNumberArray(Ctx, *Obj, TEXT("rotation"), 3, TPath, Rotation);
		const bool bScl = ReadNumberArray(Ctx, *Obj, TEXT("scale"), 3, TPath, Scale);

		if (!bLoc || !bRot || !bScl)
		{
			return false;
		}

		bool bOk = true;
		for (int32 i = 0; i < 3; ++i)
		{
			if (Scale[i] <= 0.0)
			{
				Ctx.Fail(
					Index(Join(TPath, TEXT("scale")), i),
					FString::Printf(TEXT("%g must be greater than zero"), Scale[i]));
				bOk = false;
			}
			else if (!(Scale[i] <= FMantlePlaceLimits::MaxTransformScale))
			{
				Ctx.Fail(Index(Join(TPath, TEXT("scale")), i),
					FString::Printf(TEXT("%g is larger than %g"), Scale[i], FMantlePlaceLimits::MaxTransformScale));
				bOk = false;
			}
			if (!(FMath::Abs(Location[i]) <= FMantlePlaceLimits::MaxWorldCoordinate))
			{
				Ctx.Fail(Index(Join(TPath, TEXT("location")), i),
					FString::Printf(TEXT("%g is further than %g cm from the origin"), Location[i], FMantlePlaceLimits::MaxWorldCoordinate));
				bOk = false;
			}
			if (!FMath::IsFinite(Rotation[i]))
			{
				Ctx.Fail(Index(Join(TPath, TEXT("rotation")), i), TEXT("must be a finite number"));
				bOk = false;
			}
		}

		// JSON rotation is [pitch, yaw, roll] in degrees.
		Out = FTransform(
			FRotator(Rotation[0], Rotation[1], Rotation[2]),
			FVector(Location[0], Location[1], Location[2]),
			FVector(Scale[0], Scale[1], Scale[2]));
		return bOk;
	}

	void ReadStringArray(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, TArray<FString>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Obj->TryGetArrayField(Key, Array))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Array)
			{
				FString Str;
				if (Value->TryGetString(Str))
				{
					Out.Add(Str);
				}
			}
		}
	}

	// materials is indexed by material slot: null is an unset slot, kept as an empty entry so
	// the ones after it stay on their own slots. Anything else is an error rather than
	// skipped, since skipping it would move every later override down a slot.
	void ReadMaterialSlots(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, TArray<FString>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Obj->TryGetArrayField(TEXT("materials"), Array))
		{
			for (int32 Slot = 0; Slot < Array->Num(); ++Slot)
			{
				const TSharedPtr<FJsonValue>& Value = (*Array)[Slot];
				FString Str;
				if (Value->IsNull())
				{
					Out.Add(FString());
				}
				else if (Value->Type == EJson::String && Value->TryGetString(Str))
				{
					Out.Add(Str);
				}
				else
				{
					Ctx.Fail(Index(Join(Path, TEXT("materials")), Slot), TEXT("expected a string or null"));
					Out.Add(FString());
				}
			}
		}
	}

	/**
	 * A light's optional intensityUnits. Absent leaves Out at Unitless, so every place
	 * written before the field existed builds exactly as it always did.
	 */
	void ReadLightUnits(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, EMantleLightUnits& Out)
	{
		if (!Props->HasField(TEXT("intensityUnits")))
		{
			return;
		}
		FString Units;
		if (!Props->TryGetStringField(TEXT("intensityUnits"), Units))
		{
			Ctx.Fail(Join(Path, TEXT("intensityUnits")), TEXT("must be a string"));
			return;
		}
		if (!MantleParseLightUnits(Units, Out))
		{
			Ctx.Fail(
				Join(Path, TEXT("intensityUnits")),
				FString::Printf(TEXT("'%s' is not a valid light unit (unitless, candelas, lumens, ev, nits)"), *Units));
		}
	}

	/** An optional number in [Min, Max]; absent leaves Out alone. */
	void ReadOptionalRange(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path,
		double Min, double Max, double& Out)
	{
		if (Props->HasField(Key) && RequireNumber(Ctx, Props, Key, Path, Out))
		{
			RangeCheck(Ctx, Out, Min, Max, Join(Path, Key));
		}
	}

	/**
	 * A light's optional useTemperature and temperature. Absent leaves the outputs at the
	 * defaults (no temperature, 6500 K), what every place before the fields meant.
	 */
	void ReadLightTemperature(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, bool& bOutUse, double& OutTemperature)
	{
		OptionalBool(Props, TEXT("useTemperature"), bOutUse);
		ReadOptionalRange(Ctx, Props, TEXT("temperature"), Path,
			FMantlePlaceLimits::MinLightTemperature, FMantlePlaceLimits::MaxLightTemperature, OutTemperature);
	}

	/** A Point or Spot light's optional source shape; absent is a point source. */
	void ReadLightSourceShape(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleLightSourceShape& Out)
	{
		ReadOptionalRange(Ctx, Props, TEXT("sourceRadius"), Path, 0.0, FMantlePlaceLimits::MaxLightSourceSize, Out.SourceRadius);
		ReadOptionalRange(Ctx, Props, TEXT("softSourceRadius"), Path, 0.0, FMantlePlaceLimits::MaxLightSourceSize, Out.SoftSourceRadius);
		ReadOptionalRange(Ctx, Props, TEXT("sourceLength"), Path, 0.0, FMantlePlaceLimits::MaxLightSourceSize, Out.SourceLength);
	}

	/** Prefix followed by exactly Digits characters, each a digit or, when bHex, a-f. */
	bool IsPrefixedId(const FString& Value, const TCHAR* Prefix, int32 Digits, bool bHex)
	{
		const int32 PrefixLen = FCString::Strlen(Prefix);
		if (Value.Len() != PrefixLen + Digits || !Value.StartsWith(Prefix, ESearchCase::CaseSensitive))
		{
			return false;
		}
		for (int32 i = PrefixLen; i < Value.Len(); ++i)
		{
			const TCHAR C = Value[i];
			if (!FChar::IsDigit(C) && !(bHex && C >= TEXT('a') && C <= TEXT('f')))
			{
				return false;
			}
		}
		return true;
	}

	/** An integer-valued number in [Min, Max], or a failure naming the path. */
	bool ReadBoundedInt(FParseContext& Ctx, double Value, int64 Min, int64 Max, const FString& Path, int32& Out)
	{
		if (Value != FMath::FloorToDouble(Value))
		{
			Ctx.Fail(Path, FString::Printf(TEXT("%g is not an integer"), Value));
			return false;
		}
		if (Value < static_cast<double>(Min) || Value > static_cast<double>(Max))
		{
			Ctx.Fail(Path, FString::Printf(TEXT("%g is outside the permitted range [%lld, %lld]"), Value, Min, Max));
			return false;
		}
		Out = static_cast<int32>(Value);
		return true;
	}

	/** An optional [min, max] pair inside [Lo, Hi] with min <= max; absent leaves the outputs alone. */
	bool ReadRangePair(
		FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path,
		double Lo, double Hi, bool bIntegers, double& OutMin, double& OutMax)
	{
		if (!Obj->HasField(Key))
		{
			return true;
		}
		TArray<double> Pair;
		if (!ReadNumberArray(Ctx, Obj, Key, 2, Path, Pair))
		{
			return false;
		}
		bool bOk = true;
		for (int32 i = 0; i < 2; ++i)
		{
			if (bIntegers && Pair[i] != FMath::FloorToDouble(Pair[i]))
			{
				Ctx.Fail(Index(Join(Path, Key), i), FString::Printf(TEXT("%g is not an integer"), Pair[i]));
				bOk = false;
			}
			else if (Pair[i] < Lo || Pair[i] > Hi)
			{
				Ctx.Fail(Index(Join(Path, Key), i), FString::Printf(TEXT("%g is outside the permitted range [%g, %g]"), Pair[i], Lo, Hi));
				bOk = false;
			}
		}
		if (bOk && Pair[0] > Pair[1])
		{
			Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("min %g is greater than max %g"), Pair[0], Pair[1]));
			bOk = false;
		}
		if (bOk)
		{
			OutMin = Pair[0];
			OutMax = Pair[1];
		}
		return bOk;
	}

	void ParseCrowdLane(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantleCrowdLane& Out)
	{
		RequireNoUnknownKeys(Ctx, Obj, { TEXT("points"), TEXT("width"), TEXT("twoWay") }, Path);
		const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
		if (!Obj->TryGetArrayField(TEXT("points"), Points))
		{
			Ctx.Fail(Join(Path, TEXT("points")), TEXT("required array is missing or not an array"));
		}
		else if (Points->Num() < 2 || Points->Num() > FMantlePlaceLimits::MaxCrowdLanePoints)
		{
			Ctx.Fail(
				Join(Path, TEXT("points")),
				FString::Printf(TEXT("has %d points; a lane needs 2 to %d"), Points->Num(), FMantlePlaceLimits::MaxCrowdLanePoints));
		}
		else
		{
			for (int32 i = 0; i < Points->Num(); ++i)
			{
				const TArray<TSharedPtr<FJsonValue>>* Xyz = nullptr;
				double X = 0.0, Y = 0.0, Z = 0.0;
				if (!(*Points)[i]->TryGetArray(Xyz) || Xyz->Num() != 3
					|| !(*Xyz)[0]->TryGetNumber(X) || !(*Xyz)[1]->TryGetNumber(Y) || !(*Xyz)[2]->TryGetNumber(Z))
				{
					Ctx.Fail(Index(Join(Path, TEXT("points")), i), TEXT("expected an array of 3 numbers"));
					continue;
				}
				Out.Points.Add(FVector(X, Y, Z));
			}
		}
		if (Obj->HasField(TEXT("width")) && RequireNumber(Ctx, Obj, TEXT("width"), Path, Out.Width))
		{
			RangeCheck(Ctx, Out.Width, 0.0, FMantlePlaceLimits::MaxCrowdLaneWidth, Join(Path, TEXT("width")));
		}
		OptionalBool(Obj, TEXT("twoWay"), Out.bTwoWay);
	}

	void ParseCrowdLook(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantleCrowdLook& Out)
	{
		RequireNoUnknownKeys(Ctx, Obj, { TEXT("body"), TEXT("wearing") }, Path);
		const TSharedPtr<FJsonObject>* Body = nullptr;
		const FString BodyPath = Join(Path, TEXT("body"));
		if (!Obj->TryGetObjectField(TEXT("body"), Body))
		{
			Ctx.Fail(BodyPath, TEXT("required object is missing"));
		}
		else
		{
			RequireNoUnknownKeys(Ctx, *Body, { TEXT("avatarItemId"), TEXT("skinToneId"), TEXT("eyeColorId"), TEXT("heightPct") }, BodyPath);
			if (RequireString(Ctx, *Body, TEXT("avatarItemId"), BodyPath, Out.AvatarItemId)
				&& !IsPrefixedId(Out.AvatarItemId, TEXT("itm_u"), 32, true))
			{
				Ctx.Fail(Join(BodyPath, TEXT("avatarItemId")), TEXT("is not an item id (itm_u + 32 lowercase hex)"));
			}
			// Present but not a string is an error too, as in the schema; absent means the seed picks.
			if ((*Body)->HasField(TEXT("skinToneId"))
				&& (!(*Body)->TryGetStringField(TEXT("skinToneId"), Out.SkinToneId) || !IsPrefixedId(Out.SkinToneId, TEXT("tone_"), 2, false)))
			{
				Ctx.Fail(Join(BodyPath, TEXT("skinToneId")), TEXT("is not a skin tone id (tone_ + 2 digits)"));
			}
			if ((*Body)->HasField(TEXT("eyeColorId"))
				&& (!(*Body)->TryGetStringField(TEXT("eyeColorId"), Out.EyeColorId) || !IsPrefixedId(Out.EyeColorId, TEXT("eye_"), 2, false)))
			{
				Ctx.Fail(Join(BodyPath, TEXT("eyeColorId")), TEXT("is not an eye color id (eye_ + 2 digits)"));
			}
			double Height = 0.0;
			if ((*Body)->HasField(TEXT("heightPct")) && RequireNumber(Ctx, *Body, TEXT("heightPct"), BodyPath, Height))
			{
				ReadBoundedInt(Ctx, Height, FMantlePlaceLimits::MinCrowdHeightPct, FMantlePlaceLimits::MaxCrowdHeightPct,
					Join(BodyPath, TEXT("heightPct")), Out.HeightPct);
			}
		}

		if (!Obj->HasField(TEXT("wearing")))
		{
			return;
		}
		const FString WearingPath = Join(Path, TEXT("wearing"));
		const TArray<TSharedPtr<FJsonValue>>* Wearing = nullptr;
		if (!Obj->TryGetArrayField(TEXT("wearing"), Wearing))
		{
			Ctx.Fail(WearingPath, TEXT("must be an array"));
			return;
		}
		if (Wearing->Num() > FMantlePlaceLimits::MaxCrowdLookWearing)
		{
			Ctx.Fail(WearingPath, FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxCrowdLookWearing));
			return;
		}
		TSet<FString> SlotsUsed;
		for (int32 i = 0; i < Wearing->Num(); ++i)
		{
			const FString WornPath = Index(WearingPath, i);
			const TSharedPtr<FJsonObject>* Worn = nullptr;
			if (!(*Wearing)[i]->TryGetObject(Worn))
			{
				Ctx.Fail(WornPath, TEXT("expected an object"));
				continue;
			}
			RequireNoUnknownKeys(Ctx, *Worn, { TEXT("slot"), TEXT("itemId") }, WornPath);
			FMantleCrowdWorn Entry;
			if (RequireString(Ctx, *Worn, TEXT("slot"), WornPath, Entry.Slot))
			{
				bool bSlotUsed = false;
				SlotsUsed.Add(Entry.Slot, &bSlotUsed);
				if (!MantleCrowdWornSlots::IsKnown(Entry.Slot))
				{
					Ctx.Fail(Join(WornPath, TEXT("slot")), FString::Printf(TEXT("'%s' is not a wear or accessory slot"), *Entry.Slot));
				}
				else if (bSlotUsed)
				{
					// Avatar descriptor v2 allows one item per slot (slotCap_<slot>).
					Ctx.Fail(Join(WornPath, TEXT("slot")), FString::Printf(TEXT("'%s' is worn more than once"), *Entry.Slot));
				}
			}
			if (RequireString(Ctx, *Worn, TEXT("itemId"), WornPath, Entry.ItemId) && !IsPrefixedId(Entry.ItemId, TEXT("itm_u"), 32, true))
			{
				Ctx.Fail(Join(WornPath, TEXT("itemId")), TEXT("is not an item id (itm_u + 32 lowercase hex)"));
			}
			Out.Wearing.Add(MoveTemp(Entry));
		}
	}

	void ParseCrowdVariation(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Variation, const FString& Path, FMantleCrowdSpawnerProps& P)
	{
		RequireNoUnknownKeys(Ctx, Variation, { TEXT("heightPct"), TEXT("skinTones") }, Path);
		double MinHeight = P.MinHeightPct, MaxHeight = P.MaxHeightPct;
		if (ReadRangePair(Ctx, Variation, TEXT("heightPct"), Path,
			FMantlePlaceLimits::MinCrowdHeightPct, FMantlePlaceLimits::MaxCrowdHeightPct, true, MinHeight, MaxHeight))
		{
			P.MinHeightPct = static_cast<int32>(MinHeight);
			P.MaxHeightPct = static_cast<int32>(MaxHeight);
		}
		if (!Variation->HasField(TEXT("skinTones")))
		{
			return;
		}
		const FString TonesPath = Join(Path, TEXT("skinTones"));
		const TArray<TSharedPtr<FJsonValue>>* Tones = nullptr;
		if (!Variation->TryGetArrayField(TEXT("skinTones"), Tones))
		{
			Ctx.Fail(TonesPath, TEXT("must be an array"));
			return;
		}
		if (Tones->Num() < 1 || Tones->Num() > FMantlePlaceLimits::MaxCrowdSkinTones)
		{
			Ctx.Fail(TonesPath, FString::Printf(TEXT("needs 1 to %d tones"), FMantlePlaceLimits::MaxCrowdSkinTones));
			return;
		}
		for (int32 i = 0; i < Tones->Num(); ++i)
		{
			FString Tone;
			if (!(*Tones)[i]->TryGetString(Tone) || !IsPrefixedId(Tone, TEXT("tone_"), 2, false))
			{
				Ctx.Fail(Index(TonesPath, i), TEXT("is not a skin tone id (tone_ + 2 digits)"));
			}
			else if (P.SkinTones.Contains(Tone))
			{
				Ctx.Fail(Index(TonesPath, i), FString::Printf(TEXT("'%s' is listed more than once"), *Tone));
			}
			else
			{
				P.SkinTones.Add(Tone);
			}
		}
	}

	/** One of a spawner's points of interest. That its entity is another one of the place is checked once every entity is read. */
	void ParseCrowdPointOfInterest(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantleCrowdPointOfInterest& Out)
	{
		RequireNoUnknownKeys(Ctx, Obj, { TEXT("entity"), TEXT("chance"), TEXT("lingerSeconds"), TEXT("radius") }, Path);
		RequireString(Ctx, Obj, TEXT("entity"), Path, Out.EntityId);
		if (Obj->HasField(TEXT("chance")) && RequireNumber(Ctx, Obj, TEXT("chance"), Path, Out.Chance))
		{
			RangeCheck(Ctx, Out.Chance, 0.0, 1.0, Join(Path, TEXT("chance")));
		}
		ReadRangePair(Ctx, Obj, TEXT("lingerSeconds"), Path, FMantlePlaceLimits::MinCrowdPointLingerSeconds,
			FMantlePlaceLimits::MaxCrowdPointLingerSeconds, false, Out.MinLingerSeconds, Out.MaxLingerSeconds);
		if (Obj->HasField(TEXT("radius")) && RequireNumber(Ctx, Obj, TEXT("radius"), Path, Out.Radius))
		{
			RangeCheck(Ctx, Out.Radius, 0.0, FMantlePlaceLimits::MaxCrowdPointRadius, Join(Path, TEXT("radius")));
		}
	}

	void ParseCrowdSpawner(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleCrowdSpawnerProps& P)
	{
		RequireNoUnknownKeys(
			Ctx, Props,
			{ TEXT("lanes"), TEXT("count"), TEXT("seed"), TEXT("looks"), TEXT("variation"), TEXT("walkSpeed"),
			  TEXT("idleChance"), TEXT("pointsOfInterest"), TEXT("enabled") },
			Path);

		const TArray<TSharedPtr<FJsonValue>>* Lanes = nullptr;
		if (!Props->TryGetArrayField(TEXT("lanes"), Lanes))
		{
			Ctx.Fail(Join(Path, TEXT("lanes")), TEXT("required array is missing or not an array"));
		}
		else if (Lanes->Num() < 1 || Lanes->Num() > FMantlePlaceLimits::MaxCrowdLanes)
		{
			Ctx.Fail(
				Join(Path, TEXT("lanes")),
				FString::Printf(TEXT("has %d lanes; a spawner needs 1 to %d"), Lanes->Num(), FMantlePlaceLimits::MaxCrowdLanes));
		}
		else
		{
			for (int32 i = 0; i < Lanes->Num(); ++i)
			{
				const TSharedPtr<FJsonObject>* Lane = nullptr;
				if (!(*Lanes)[i]->TryGetObject(Lane))
				{
					Ctx.Fail(Index(Join(Path, TEXT("lanes")), i), TEXT("expected an object"));
					continue;
				}
				FMantleCrowdLane Parsed;
				ParseCrowdLane(Ctx, *Lane, Index(Join(Path, TEXT("lanes")), i), Parsed);
				P.Lanes.Add(MoveTemp(Parsed));
			}
		}

		double Number = 0.0;
		if (RequireNumber(Ctx, Props, TEXT("count"), Path, Number))
		{
			ReadBoundedInt(Ctx, Number, 1, FMantlePlaceLimits::MaxCrowdCount, Join(Path, TEXT("count")), P.Count);
		}
		if (RequireNumber(Ctx, Props, TEXT("seed"), Path, Number))
		{
			ReadBoundedInt(Ctx, Number, 0, FMantlePlaceLimits::MaxCrowdSeed, Join(Path, TEXT("seed")), P.Seed);
		}

		if (Props->HasField(TEXT("looks")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Looks = nullptr;
			if (!Props->TryGetArrayField(TEXT("looks"), Looks))
			{
				Ctx.Fail(Join(Path, TEXT("looks")), TEXT("must be an array"));
			}
			else if (Looks->Num() > FMantlePlaceLimits::MaxCrowdLooks)
			{
				Ctx.Fail(Join(Path, TEXT("looks")), FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxCrowdLooks));
			}
			else
			{
				for (int32 i = 0; i < Looks->Num(); ++i)
				{
					const TSharedPtr<FJsonObject>* Look = nullptr;
					if (!(*Looks)[i]->TryGetObject(Look))
					{
						Ctx.Fail(Index(Join(Path, TEXT("looks")), i), TEXT("expected an object"));
						continue;
					}
					FMantleCrowdLook Parsed;
					ParseCrowdLook(Ctx, *Look, Index(Join(Path, TEXT("looks")), i), Parsed);
					P.Looks.Add(MoveTemp(Parsed));
				}
			}
		}

		if (Props->HasField(TEXT("variation")))
		{
			const TSharedPtr<FJsonObject>* Variation = nullptr;
			if (!Props->TryGetObjectField(TEXT("variation"), Variation))
			{
				Ctx.Fail(Join(Path, TEXT("variation")), TEXT("must be an object"));
			}
			else
			{
				ParseCrowdVariation(Ctx, *Variation, Join(Path, TEXT("variation")), P);
			}
		}

		ReadRangePair(Ctx, Props, TEXT("walkSpeed"), Path,
			FMantlePlaceLimits::MinCrowdWalkSpeed, FMantlePlaceLimits::MaxCrowdWalkSpeed, false, P.MinWalkSpeed, P.MaxWalkSpeed);
		if (Props->HasField(TEXT("idleChance")) && RequireNumber(Ctx, Props, TEXT("idleChance"), Path, P.IdleChance))
		{
			RangeCheck(Ctx, P.IdleChance, 0.0, 1.0, Join(Path, TEXT("idleChance")));
		}
		if (Props->HasField(TEXT("pointsOfInterest")))
		{
			const FString PointsPath = Join(Path, TEXT("pointsOfInterest"));
			const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
			if (!Props->TryGetArrayField(TEXT("pointsOfInterest"), Points))
			{
				Ctx.Fail(PointsPath, TEXT("must be an array"));
			}
			else if (Points->Num() > FMantlePlaceLimits::MaxCrowdPointsOfInterest)
			{
				Ctx.Fail(PointsPath, FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxCrowdPointsOfInterest));
			}
			else
			{
				for (int32 i = 0; i < Points->Num(); ++i)
				{
					const TSharedPtr<FJsonObject>* Point = nullptr;
					if (!(*Points)[i]->TryGetObject(Point))
					{
						Ctx.Fail(Index(PointsPath, i), TEXT("expected an object"));
						continue;
					}
					FMantleCrowdPointOfInterest Parsed;
					ParseCrowdPointOfInterest(Ctx, *Point, Index(PointsPath, i), Parsed);
					P.PointsOfInterest.Add(MoveTemp(Parsed));
				}
			}
		}
		OptionalBool(Props, TEXT("enabled"), P.bEnabled);
	}

	/** The mesh, materials, collision, shadow, draw distance and visibility a StaticMesh and an InstancedMesh share. */
	void ReadMeshProps(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleStaticMeshProps& P)
	{
		RequireString(Ctx, Props, TEXT("mesh"), Path, P.Mesh);
		ReadMaterialSlots(Ctx, Props, Path, P.Materials);
		if (P.Materials.Num() > FMantlePlaceLimits::MaxMaterialSlots)
		{
			Ctx.Fail(Join(Path, TEXT("materials")), FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxMaterialSlots));
		}

		FString Collision;
		if (Props->TryGetStringField(TEXT("collision"), Collision) && !MantleParseCollision(Collision, P.Collision))
		{
			Ctx.Fail(Join(Path, TEXT("collision")), FString::Printf(TEXT("'%s' is not a valid collision mode"), *Collision));
		}
		OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);

		// Collision only: never drawn, so it must collide, or it would be nothing at all.
		if (const TSharedPtr<FJsonValue> Visible = Props->TryGetField(TEXT("visible")))
		{
			const FString VisiblePath = Join(Path, TEXT("visible"));
			if (Visible->Type != EJson::Boolean)
			{
				Ctx.Fail(VisiblePath, TEXT("must be true or false"));
			}
			else
			{
				P.bVisible = Visible->AsBool();
				if (!P.bVisible && P.Collision == EMantleCollision::None)
				{
					Ctx.Fail(VisiblePath, TEXT("false needs a collision other than none; an invisible mesh that does not collide is nothing"));
				}
			}
		}
		// An invisible wall that lets sight and pointer traces through: only a collision-only mesh says so.
		if (const TSharedPtr<FJsonValue> Blocks = Props->TryGetField(TEXT("blocksVisibility")))
		{
			const FString BlocksPath = Join(Path, TEXT("blocksVisibility"));
			if (Blocks->Type != EJson::Boolean)
			{
				Ctx.Fail(BlocksPath, TEXT("must be true or false"));
			}
			else if (P.bVisible)
			{
				Ctx.Fail(BlocksPath, TEXT("is only for a collision-only mesh (visible false)"));
			}
			else
			{
				P.bBlocksVisibility = Blocks->AsBool();
			}
		}

		// A typed number in (0, MaxDrawDistance]; absent leaves 0, never culled.
		if (const TSharedPtr<FJsonValue> Distance = Props->TryGetField(TEXT("drawDistance")))
		{
			const FString DistancePath = Join(Path, TEXT("drawDistance"));
			if (Distance->Type != EJson::Number)
			{
				Ctx.Fail(DistancePath, TEXT("must be a number"));
			}
			else if (const double Value = Distance->AsNumber(); !(Value > 0.0 && Value <= FMantlePlaceLimits::MaxDrawDistance))
			{
				Ctx.Fail(DistancePath, FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Value, FMantlePlaceLimits::MaxDrawDistance));
			}
			else
			{
				P.DrawDistance = Value;
			}
		}
	}

	/**
	 * An optional surface on a mesh or a terrain layer: one of the surface names, case-exact, as
	 * the schema's enum, validate.py and the backend hold them. Left out, Out keeps Default.
	 */
	void ReadSurface(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, EMantleSurface& Out)
	{
		const TSharedPtr<FJsonValue> Value = Obj->TryGetField(TEXT("surface"));
		if (!Value.IsValid())
		{
			return;
		}
		if (Value->Type != EJson::String || !MantleParseSurface(Value->AsString(), Out))
		{
			Ctx.Fail(Join(Path, TEXT("surface")), FString::Printf(TEXT("must be one of %s"), *MantleSurfaceNameList()));
		}
	}

	/** An optional boolean in a block whose every key is typed (physics): anything else is refused. */
	void ReadStrictOptionalBool(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, bool& Out)
	{
		const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Key);
		if (!Value.IsValid())
		{
			return;
		}
		// Typed, not TryGetBoolField: that one reads a number or a string as a boolean too.
		if (Value->Type != EJson::Boolean)
		{
			Ctx.Fail(Join(Path, Key), TEXT("must be true or false"));
			return;
		}
		Out = Value->AsBool();
	}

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

	/**
	 * A StaticMesh's physics block: simulate, mass, linearDamping, angularDamping, gravity,
	 * material, each optional, each held to FMantlePlaceLimits' ranges as the schema, validate.py and the
	 * backend hold them.
	 */
	void ReadPhysicsProps(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, TOptional<FMantlePhysicsProps>& Out)
	{
		if (!Props->HasField(TEXT("physics")))
		{
			return;
		}
		const FString PhysicsPath = Join(Path, TEXT("physics"));
		const TSharedPtr<FJsonObject>* Physics = nullptr;
		if (!Props->TryGetObjectField(TEXT("physics"), Physics))
		{
			Ctx.Fail(PhysicsPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(
			Ctx, *Physics,
			{ TEXT("simulate"), TEXT("mass"), TEXT("linearDamping"), TEXT("angularDamping"), TEXT("gravity"), TEXT("material") },
			PhysicsPath);

		FMantlePhysicsProps P;
		ReadStrictOptionalBool(Ctx, *Physics, TEXT("simulate"), PhysicsPath, P.bSimulate);
		ReadStrictOptionalBool(Ctx, *Physics, TEXT("gravity"), PhysicsPath, P.bGravity);
		double Mass = 0.0;
		if ((*Physics)->HasField(TEXT("mass")) && RequireNumber(Ctx, *Physics, TEXT("mass"), PhysicsPath, Mass))
		{
			RangeCheck(Ctx, Mass, FMantlePlaceLimits::MinPhysicsMass, FMantlePlaceLimits::MaxPhysicsMass, Join(PhysicsPath, TEXT("mass")));
			P.Mass = Mass;
		}
		if ((*Physics)->HasField(TEXT("linearDamping"))
			&& RequireNumber(Ctx, *Physics, TEXT("linearDamping"), PhysicsPath, P.LinearDamping))
		{
			RangeCheck(Ctx, P.LinearDamping, 0.0, FMantlePlaceLimits::MaxPhysicsDamping, Join(PhysicsPath, TEXT("linearDamping")));
		}
		if ((*Physics)->HasField(TEXT("angularDamping"))
			&& RequireNumber(Ctx, *Physics, TEXT("angularDamping"), PhysicsPath, P.AngularDamping))
		{
			RangeCheck(Ctx, P.AngularDamping, 0.0, FMantlePlaceLimits::MaxPhysicsDamping, Join(PhysicsPath, TEXT("angularDamping")));
		}
		// One of the six presets, case-exact, as the schema's enum and the backend hold them.
		if (const TSharedPtr<FJsonValue> Material = (*Physics)->TryGetField(TEXT("material")))
		{
			if (Material->Type != EJson::String || !MantleParsePhysicsMaterial(Material->AsString(), P.Material))
			{
				Ctx.Fail(Join(PhysicsPath, TEXT("material")), TEXT("must be one of default, rubber, ice, metal, wood, stone"));
			}
		}
		Out = P;
	}

	/**
	 * An InstancedMesh's instances: 1 to FMantlePlaceLimits::MaxInstancesPerEntity arrays of
	 * [x, y, z, pitch, yaw, roll, sx, sy, sz], each scale above zero. Rotation is [pitch, yaw, roll]
	 * in degrees, as in ReadTransform. Stops at the first bad instance: a place wrong in every one
	 * of 4096 instances needs one message, not 4096.
	 */
	void ReadInstances(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, TArray<FTransform>& Out)
	{
		const FString InstancesPath = Join(Path, TEXT("instances"));
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Props->TryGetArrayField(TEXT("instances"), Array))
		{
			Ctx.Fail(InstancesPath, TEXT("required array is missing or not an array"));
			return;
		}
		if (Array->Num() == 0)
		{
			Ctx.Fail(InstancesPath, TEXT("must hold at least one instance"));
			return;
		}
		if (Array->Num() > FMantlePlaceLimits::MaxInstancesPerEntity)
		{
			Ctx.Fail(InstancesPath, FString::Printf(TEXT("has %d instances; an InstancedMesh holds at most %d"),
				Array->Num(), FMantlePlaceLimits::MaxInstancesPerEntity));
			return;
		}

		Out.Reset(Array->Num());
		for (int32 InstanceIndex = 0; InstanceIndex < Array->Num(); ++InstanceIndex)
		{
			const FString InstancePath = Index(InstancesPath, InstanceIndex);
			const TArray<TSharedPtr<FJsonValue>>* Numbers = nullptr;
			if (!(*Array)[InstanceIndex].IsValid() || !(*Array)[InstanceIndex]->TryGetArray(Numbers))
			{
				Ctx.Fail(InstancePath, TEXT("must be an array of 9 numbers"));
				return;
			}
			if (Numbers->Num() != 9)
			{
				Ctx.Fail(InstancePath, FString::Printf(
					TEXT("expected 9 numbers [x, y, z, pitch, yaw, roll, sx, sy, sz], got %d"), Numbers->Num()));
				return;
			}

			double Values[9] = {};
			for (int32 Component = 0; Component < 9; ++Component)
			{
				const TSharedPtr<FJsonValue>& Value = (*Numbers)[Component];
				if (!Value.IsValid() || Value->Type != EJson::Number || !Value->TryGetNumber(Values[Component]))
				{
					Ctx.Fail(Index(InstancePath, Component), TEXT("expected a number"));
					return;
				}
				if (Component >= 6 && Values[Component] <= 0.0)
				{
					Ctx.Fail(Index(InstancePath, Component), FString::Printf(TEXT("%g must be greater than zero"), Values[Component]));
					return;
				}
				const double Limit = Component < 3 ? FMantlePlaceLimits::MaxWorldCoordinate
					: Component >= 6 ? FMantlePlaceLimits::MaxTransformScale : TNumericLimits<double>::Max();
				if (!(FMath::Abs(Values[Component]) <= Limit))
				{
					Ctx.Fail(Index(InstancePath, Component), FString::Printf(TEXT("%g is outside the permitted range"), Values[Component]));
					return;
				}
			}

			Out.Add(FTransform(
				FRotator(Values[3], Values[4], Values[5]),
				FVector(Values[0], Values[1], Values[2]),
				FVector(Values[6], Values[7], Values[8])));
		}
	}

	/**
	 * A Terrain's grass: the schema's array plus the rules it can't state, each reported at the
	 * path the backend and validate.py use: scale in order, a cull distance whose end is above its start
	 * (so above 0), and at most FMantlePlaceLimits::MaxTerrainGrassMaps distinct maps, reported at the
	 * map of the first entry that makes one more. That a map is a Texture is checked against the
	 * manifest once the place is whole (after the entities). An optional key left out keeps
	 * FMantleTerrainGrass' default, the schema's.
	 */
	void ParseTerrainGrass(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, TArray<FMantleTerrainGrass>& Out)
	{
		const FString GrassPath = Join(Path, TEXT("grass"));
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!Props->TryGetArrayField(TEXT("grass"), Entries))
		{
			Ctx.Fail(GrassPath, TEXT("expected an array"));
			return;
		}
		if (Entries->Num() > FMantlePlaceLimits::MaxTerrainGrass)
		{
			Ctx.Fail(GrassPath, FString::Printf(TEXT("has %d entries; a Terrain holds at most %d"), Entries->Num(), FMantlePlaceLimits::MaxTerrainGrass));
		}

		TArray<FString> Maps;
		for (int32 EntryIndex = 0; EntryIndex < Entries->Num(); ++EntryIndex)
		{
			const FString EntryPath = Index(GrassPath, EntryIndex);
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (!(*Entries)[EntryIndex].IsValid() || !(*Entries)[EntryIndex]->TryGetObject(Entry))
			{
				Ctx.Fail(EntryPath, TEXT("expected an object"));
				continue;
			}
			RequireNoUnknownKeys(
				Ctx, *Entry,
				{ TEXT("map"), TEXT("channel"), TEXT("mesh"), TEXT("materials"), TEXT("density"), TEXT("scale"), TEXT("alignToSurface"),
					TEXT("randomYaw"), TEXT("cullDistance"), TEXT("castShadow") },
				EntryPath);

			FMantleTerrainGrass Parsed;
			if (RequireString(Ctx, *Entry, TEXT("map"), EntryPath, Parsed.Map))
			{
				if (Parsed.Map.IsEmpty())
				{
					Ctx.Fail(Join(EntryPath, TEXT("map")), TEXT("names no texture"));
				}
				else
				{
					// Ids are case-sensitive, and a TSet of FString compares them case-insensitively.
					bool bSeen = false;
					for (const FString& Seen : Maps)
					{
						bSeen = bSeen || Seen.Equals(Parsed.Map, ESearchCase::CaseSensitive);
					}
					if (!bSeen)
					{
						Maps.Add(Parsed.Map);
						if (Maps.Num() == FMantlePlaceLimits::MaxTerrainGrassMaps + 1)
						{
							Ctx.Fail(Join(EntryPath, TEXT("map")),
								FString::Printf(TEXT("is distinct map number %d; a Terrain's grass may use at most %d"), Maps.Num(),
									FMantlePlaceLimits::MaxTerrainGrassMaps));
						}
					}
				}
			}

			FString Channel;
			if (RequireString(Ctx, *Entry, TEXT("channel"), EntryPath, Channel))
			{
				if (Channel.Equals(TEXT("r"), ESearchCase::CaseSensitive)) { Parsed.Channel = 0; }
				else if (Channel.Equals(TEXT("g"), ESearchCase::CaseSensitive)) { Parsed.Channel = 1; }
				else if (Channel.Equals(TEXT("b"), ESearchCase::CaseSensitive)) { Parsed.Channel = 2; }
				else if (Channel.Equals(TEXT("a"), ESearchCase::CaseSensitive)) { Parsed.Channel = 3; }
				else
				{
					Ctx.Fail(Join(EntryPath, TEXT("channel")), FString::Printf(TEXT("'%s' is not r, g, b or a"), *Channel));
				}
			}

			if (RequireString(Ctx, *Entry, TEXT("mesh"), EntryPath, Parsed.Mesh) && Parsed.Mesh.IsEmpty())
			{
				Ctx.Fail(Join(EntryPath, TEXT("mesh")), TEXT("names no mesh"));
			}
			ReadMaterialSlots(Ctx, *Entry, EntryPath, Parsed.Materials);
			if (Parsed.Materials.Num() > FMantlePlaceLimits::MaxMaterialSlots)
			{
				Ctx.Fail(Join(EntryPath, TEXT("materials")), FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxMaterialSlots));
			}

			if (RequireNumber(Ctx, *Entry, TEXT("density"), EntryPath, Parsed.Density)
				&& !(Parsed.Density > 0.0 && Parsed.Density <= FMantlePlaceLimits::MaxTerrainGrassDensity))
			{
				Ctx.Fail(Join(EntryPath, TEXT("density")), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"),
					Parsed.Density, FMantlePlaceLimits::MaxTerrainGrassDensity));
			}

			// A pair out of order is refused by ReadRangePair; the cull distance's end must also pass its start.
			ReadRangePair(Ctx, *Entry, TEXT("scale"), EntryPath, FMantlePlaceLimits::MinScatterScale, FMantlePlaceLimits::MaxScatterScale,
				/*bIntegers*/ false, Parsed.MinScale, Parsed.MaxScale);
			if (ReadRangePair(Ctx, *Entry, TEXT("cullDistance"), EntryPath, 0.0, FMantlePlaceLimits::MaxTerrainGrassCullDistance,
				/*bIntegers*/ false, Parsed.CullStart, Parsed.CullEnd) && (*Entry)->HasField(TEXT("cullDistance"))
				&& !(Parsed.CullStart < Parsed.CullEnd))
			{
				Ctx.Fail(Join(EntryPath, TEXT("cullDistance")), FString::Printf(TEXT("end %g must be above start %g"), Parsed.CullEnd, Parsed.CullStart));
			}

			OptionalBool(*Entry, TEXT("alignToSurface"), Parsed.bAlignToSurface);
			OptionalBool(*Entry, TEXT("randomYaw"), Parsed.bRandomYaw);
			OptionalBool(*Entry, TEXT("castShadow"), Parsed.bCastShadow);
			Out.Add(MoveTemp(Parsed));
		}
	}

	/**
	 * A Terrain's properties: the schema's branch plus the rules it can't state, a weightmap
	 * whenever there is more than one layer and a weightmap2 exactly when there are more than
	 * four, reported at the paths the backend and validate.py use.
	 */
	void ParseTerrain(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleTerrainProps& P)
	{
		RequireNoUnknownKeys(Ctx, Props, { TEXT("heightfield"), TEXT("weightmap"), TEXT("weightmap2"), TEXT("holes"), TEXT("layers"), TEXT("castShadow"), TEXT("grass") }, Path);

		// An empty id could only fail later, at build, on every machine.
		if (RequireString(Ctx, Props, TEXT("heightfield"), Path, P.Heightfield) && P.Heightfield.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("heightfield")), TEXT("names no heightfield"));
		}
		const bool bHasWeightmap = Props->HasField(TEXT("weightmap"));
		if (bHasWeightmap && RequireString(Ctx, Props, TEXT("weightmap"), Path, P.Weightmap) && P.Weightmap.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("weightmap")), TEXT("names no texture"));
		}
		const bool bHasWeightmap2 = Props->HasField(TEXT("weightmap2"));
		if (bHasWeightmap2 && RequireString(Ctx, Props, TEXT("weightmap2"), Path, P.Weightmap2) && P.Weightmap2.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("weightmap2")), TEXT("names no texture"));
		}

		if (Props->HasField(TEXT("holes")) && RequireString(Ctx, Props, TEXT("holes"), Path, P.Holes) && P.Holes.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("holes")), TEXT("names no texture"));
		}

		const FString LayersPath = Join(Path, TEXT("layers"));
		const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
		if (!Props->TryGetArrayField(TEXT("layers"), Layers))
		{
			Ctx.Fail(LayersPath, TEXT("required array is missing or not an array"));
		}
		else
		{
			if (Layers->Num() < 1 || Layers->Num() > FMantlePlaceLimits::MaxTerrainLayers)
			{
				Ctx.Fail(LayersPath, FString::Printf(TEXT("has %d layers; a Terrain needs 1 to %d"), Layers->Num(), FMantlePlaceLimits::MaxTerrainLayers));
			}
			if (Layers->Num() > 1 && !bHasWeightmap)
			{
				Ctx.Fail(Join(Path, TEXT("weightmap")), TEXT("is required when a Terrain has more than one layer"));
			}
			if (Layers->Num() > 4 && !bHasWeightmap2)
			{
				Ctx.Fail(Join(Path, TEXT("weightmap2")), TEXT("is required when a Terrain has more than 4 layers"));
			}
			if (Layers->Num() <= 4 && bHasWeightmap2)
			{
				Ctx.Fail(Join(Path, TEXT("weightmap2")), FString::Printf(TEXT("is only for layers 4 to 7; this Terrain has %d layers"), Layers->Num()));
			}
			for (int32 LayerIndex = 0; LayerIndex < Layers->Num(); ++LayerIndex)
			{
				const FString LayerPath = Index(LayersPath, LayerIndex);
				const TSharedPtr<FJsonObject>* Layer = nullptr;
				if (!(*Layers)[LayerIndex].IsValid() || !(*Layers)[LayerIndex]->TryGetObject(Layer))
				{
					Ctx.Fail(LayerPath, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Layer, { TEXT("material"), TEXT("tiling"), TEXT("surface") }, LayerPath);
				FMantleTerrainLayer Parsed;
				if (RequireString(Ctx, *Layer, TEXT("material"), LayerPath, Parsed.Material) && Parsed.Material.IsEmpty())
				{
					Ctx.Fail(Join(LayerPath, TEXT("material")), TEXT("names no material"));
				}
				if ((*Layer)->HasField(TEXT("tiling")) && RequireNumber(Ctx, *Layer, TEXT("tiling"), LayerPath, Parsed.Tiling)
					&& (Parsed.Tiling <= 0.0 || Parsed.Tiling > FMantlePlaceLimits::MaxTerrainTilingCm))
				{
					Ctx.Fail(Join(LayerPath, TEXT("tiling")), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"),
						Parsed.Tiling, FMantlePlaceLimits::MaxTerrainTilingCm));
				}
				ReadSurface(Ctx, *Layer, LayerPath, Parsed.Surface);
				P.Layers.Add(MoveTemp(Parsed));
			}
		}
		OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);
		if (Props->HasField(TEXT("grass")))
		{
			ParseTerrainGrass(Ctx, Props, Path, P.Grass);
		}
	}

	/** A string key the schema limits to one of Names, else Fail. Out is the index; a missing key keeps it. */
	void OptionalChoice(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path,
		TConstArrayView<const TCHAR*> Names, int32& Out)
	{
		if (!Obj->HasField(Key))
		{
			return;
		}
		FString Value;
		if (!RequireString(Ctx, Obj, Key, Path, Value))
		{
			return;
		}
		for (int32 I = 0; I < Names.Num(); ++I)
		{
			if (Value.Equals(Names[I], ESearchCase::CaseSensitive))
			{
				Out = I;
				return;
			}
		}
		Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("'%s' is not one of %s"), *Value, *FString::Join(Names, TEXT(", "))));
	}

	/** A whole number key in [Min, Max], else Fail. A missing key keeps Out. */
	void OptionalWhole(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, int32 Min, int32 Max, int32& Out)
	{
		double Value = 0.0;
		if (!Obj->HasField(Key) || !RequireNumber(Ctx, Obj, Key, Path, Value))
		{
			return;
		}
		if (Value != FMath::RoundToDouble(Value) || Value < Min || Value > Max)
		{
			Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("%g is not a whole number from %d to %d"), Value, Min, Max));
			return;
		}
		Out = int32(Value);
	}

	/** A VoxelWorld block type: the schema's blockType, every rule reported at its own key. */
	void ParseVoxelBlockType(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantleVoxelBlockTypeProps& P)
	{
		RequireNoUnknownKeys(Ctx, Obj, { TEXT("name"), TEXT("all"), TEXT("top"), TEXT("side"), TEXT("bottom"), TEXT("render"), TEXT("solid"),
			TEXT("liquid"), TEXT("light"), TEXT("hardness"), TEXT("surface"), TEXT("drops"), TEXT("tags") }, Path);
		if (RequireString(Ctx, Obj, TEXT("name"), Path, P.Name))
		{
			bool bChars = !P.Name.IsEmpty() && P.Name.Len() <= FMantlePlaceLimits::MaxVoxelBlockNameLength;
			for (const TCHAR C : P.Name)
			{
				bChars &= (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '_';
			}
			if (!bChars)
			{
				Ctx.Fail(Join(Path, TEXT("name")), FString::Printf(TEXT("'%s' is not 1 to %d of a-z, 0-9 and _"), *P.Name, FMantlePlaceLimits::MaxVoxelBlockNameLength));
			}
			else if (P.Name == TEXT("air"))
			{
				Ctx.Fail(Join(Path, TEXT("name")), TEXT("'air' is the empty block, not a block type"));
			}
		}
		FString All;
		auto Tile = [&](const TCHAR* Key, FString& Out)
		{
			if (Obj->HasField(Key) && RequireString(Ctx, Obj, Key, Path, Out) && Out.IsEmpty())
			{
				Ctx.Fail(Join(Path, Key), TEXT("names no texture"));
			}
		};
		Tile(TEXT("all"), All);
		Tile(TEXT("top"), P.Top);
		Tile(TEXT("side"), P.Side);
		Tile(TEXT("bottom"), P.Bottom);
		if (All.IsEmpty() && (P.Top.IsEmpty() || P.Side.IsEmpty() || P.Bottom.IsEmpty()))
		{
			Ctx.Fail(Join(Path, TEXT("all")), TEXT("is required unless top, side and bottom are all given"));
		}
		for (FString* Face : { &P.Top, &P.Side, &P.Bottom })
		{
			if (Face->IsEmpty())
			{
				*Face = All;
			}
		}
		int32 Render = 0;
		OptionalChoice(Ctx, Obj, TEXT("render"), Path, { TEXT("opaque"), TEXT("cutout"), TEXT("translucent") }, Render);
		P.Render = EMantleVoxelRenderClass(Render);
		OptionalBool(Obj, TEXT("solid"), P.bSolid);
		OptionalBool(Obj, TEXT("liquid"), P.bLiquid);
		if (P.bLiquid && P.bSolid)
		{
			Ctx.Fail(Join(Path, TEXT("liquid")), TEXT("a liquid is not solid: give solid false with it"));
		}
		OptionalWhole(Ctx, Obj, TEXT("light"), Path, 0, FMantlePlaceLimits::MaxVoxelBlockLight, P.Light);
		if (Obj->HasField(TEXT("hardness")) && RequireNumber(Ctx, Obj, TEXT("hardness"), Path, P.Hardness)
			&& P.Hardness != -1.0 && (P.Hardness < 0.0 || P.Hardness > FMantlePlaceLimits::MaxVoxelBlockHardness))
		{
			Ctx.Fail(Join(Path, TEXT("hardness")), FString::Printf(TEXT("%g is neither -1 (unbreakable) nor 0 to %g seconds"), P.Hardness, FMantlePlaceLimits::MaxVoxelBlockHardness));
		}
		ReadSurface(Ctx, Obj, Path, P.Surface);
		if (Obj->HasField(TEXT("drops")) && RequireString(Ctx, Obj, TEXT("drops"), Path, P.Drops)
			&& (P.Drops.IsEmpty() || P.Drops.Len() > FMantlePlaceLimits::MaxVoxelBlockDropsLength))
		{
			Ctx.Fail(Join(Path, TEXT("drops")), FString::Printf(TEXT("is %d characters; 1 to %d"), P.Drops.Len(), FMantlePlaceLimits::MaxVoxelBlockDropsLength));
		}
		const TArray<TSharedPtr<FJsonValue>>* Tags = nullptr;
		if (Obj->HasField(TEXT("tags")))
		{
			if (!Obj->TryGetArrayField(TEXT("tags"), Tags))
			{
				Ctx.Fail(Join(Path, TEXT("tags")), TEXT("expected an array of strings"));
			}
			else if (Tags->Num() > FMantlePlaceLimits::MaxVoxelBlockTags)
			{
				Ctx.Fail(Join(Path, TEXT("tags")), FString::Printf(TEXT("has %d tags; at most %d"), Tags->Num(), FMantlePlaceLimits::MaxVoxelBlockTags));
			}
			else
			{
				for (int32 I = 0; I < Tags->Num(); ++I)
				{
					FString Tag;
					if (!(*Tags)[I].IsValid() || !(*Tags)[I]->TryGetString(Tag) || Tag.IsEmpty() || Tag.Len() > FMantlePlaceLimits::MaxVoxelBlockTagLength)
					{
						Ctx.Fail(Index(Join(Path, TEXT("tags")), I), FString::Printf(TEXT("expected a string of 1 to %d characters"), FMantlePlaceLimits::MaxVoxelBlockTagLength));
						continue;
					}
					P.Tags.Add(Tag);
				}
			}
		}
	}

	/** A VoxelWorld's properties: the schema's branch; one per place and a still transform are checked with the place. */
	void ParseVoxelWorld(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleVoxelWorldProps& P)
	{
		RequireNoUnknownKeys(Ctx, Props, { TEXT("size"), TEXT("blockTypes"), TEXT("world"), TEXT("tileSize"), TEXT("filter"), TEXT("edit"),
			TEXT("persistence"), TEXT("look") }, Path);
		const FString SizePath = Join(Path, TEXT("size"));
		const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
		if (!Props->TryGetArrayField(TEXT("size"), Size) || Size->Num() != 3)
		{
			Ctx.Fail(SizePath, TEXT("required [x, y, z] in blocks is missing or not 3 numbers"));
		}
		else
		{
			const int32 Max[3] = { FMantlePlaceLimits::MaxVoxelWorldSizeXY, FMantlePlaceLimits::MaxVoxelWorldSizeXY, FMantlePlaceLimits::MaxVoxelWorldSizeZ };
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				double Value = 0.0;
				const int32 Step = FMantlePlaceLimits::VoxelSectionSize;
				if (!(*Size)[Axis].IsValid() || !(*Size)[Axis]->TryGetNumber(Value) || Value != FMath::RoundToDouble(Value)
					|| Value < Step || Value > Max[Axis] || int32(Value) % Step != 0)
				{
					Ctx.Fail(Index(SizePath, Axis), FString::Printf(TEXT("expected a multiple of %d blocks from %d to %d"), Step, Step, Max[Axis]));
					continue;
				}
				P.Size[Axis] = int32(Value);
			}
		}
		const FString TypesPath = Join(Path, TEXT("blockTypes"));
		const TArray<TSharedPtr<FJsonValue>>* Types = nullptr;
		if (!Props->TryGetArrayField(TEXT("blockTypes"), Types))
		{
			Ctx.Fail(TypesPath, TEXT("required array is missing or not an array"));
		}
		else if (Types->Num() < 1 || Types->Num() > FMantlePlaceLimits::MaxVoxelBlockTypes)
		{
			Ctx.Fail(TypesPath, FString::Printf(TEXT("has %d block types; a VoxelWorld needs 1 to %d"), Types->Num(), FMantlePlaceLimits::MaxVoxelBlockTypes));
		}
		else
		{
			TSet<FString> Names;
			for (int32 I = 0; I < Types->Num(); ++I)
			{
				const FString TypePath = Index(TypesPath, I);
				const TSharedPtr<FJsonObject>* Type = nullptr;
				if (!(*Types)[I].IsValid() || !(*Types)[I]->TryGetObject(Type))
				{
					Ctx.Fail(TypePath, TEXT("expected an object"));
					continue;
				}
				FMantleVoxelBlockTypeProps Parsed;
				ParseVoxelBlockType(Ctx, *Type, TypePath, Parsed);
				if (!Parsed.Name.IsEmpty())
				{
					bool bAlready = false;
					Names.Add(Parsed.Name, &bAlready);
					if (bAlready)
					{
						Ctx.Fail(Join(TypePath, TEXT("name")), FString::Printf(TEXT("'%s' names an earlier block type too"), *Parsed.Name));
					}
				}
				P.BlockTypes.Add(MoveTemp(Parsed));
			}
			const int32 Tiles = P.TileTextures().Num();
			if (Tiles > FMantlePlaceLimits::MaxVoxelTileTextures)
			{
				Ctx.Fail(TypesPath, FString::Printf(TEXT("use %d different tile textures; at most %d"), Tiles, FMantlePlaceLimits::MaxVoxelTileTextures));
			}
		}
		if (Props->HasField(TEXT("world")) && RequireString(Ctx, Props, TEXT("world"), Path, P.World) && P.World.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("world")), TEXT("names no VoxelWorldData"));
		}
		if (Props->HasField(TEXT("tileSize")))
		{
			int32 TileSize = 0;
			OptionalWhole(Ctx, Props, TEXT("tileSize"), Path, 16, 128, TileSize);
			if (TileSize != 0 && TileSize != 16 && TileSize != 32 && TileSize != 64 && TileSize != 128)
			{
				Ctx.Fail(Join(Path, TEXT("tileSize")), FString::Printf(TEXT("%d is not 16, 32, 64 or 128"), TileSize));
			}
			else if (TileSize != 0)
			{
				P.TileSize = TileSize;
			}
		}
		int32 Filter = 0;
		OptionalChoice(Ctx, Props, TEXT("filter"), Path, { TEXT("nearest"), TEXT("linear") }, Filter);
		P.bLinearFilter = Filter == 1;
		int32 Edit = 0;
		OptionalChoice(Ctx, Props, TEXT("edit"), Path, { TEXT("all"), TEXT("none"), TEXT("script") }, Edit);
		P.Edit = EMantleVoxelEdit(Edit);
		int32 Persistence = 0;
		OptionalChoice(Ctx, Props, TEXT("persistence"), Path, { TEXT("none"), TEXT("server"), TEXT("place") }, Persistence);
		P.Persistence = EMantleVoxelPersistence(Persistence);
		int32 Look = 0;
		OptionalChoice(Ctx, Props, TEXT("look"), Path, { TEXT("blocky"), TEXT("smooth") }, Look);
		P.bSmooth = Look == 1;
		if (P.bSmooth && P.BlockTypes.Num() > FMantlePlaceLimits::MaxVoxelSmoothMaterials)
		{
			Ctx.Fail(TypesPath, FString::Printf(TEXT("has %d block types; a smooth VoxelWorld's are its ground materials, at most %d"), P.BlockTypes.Num(),
				FMantlePlaceLimits::MaxVoxelSmoothMaterials));
		}
	}

	/** The Effect keys only the sprites archetype takes, the schema's order. */
	const TCHAR* const EffectSpritesKeys[] = {
		TEXT("texture"), TEXT("blend"), TEXT("colorEnd"), TEXT("alpha"), TEXT("alphaEnd"), TEXT("fadeIn"), TEXT("sizeMin"), TEXT("sizeMax"),
		TEXT("sizeEndScale"), TEXT("lifetimeMin"), TEXT("lifetimeMax"), TEXT("velocityMin"), TEXT("velocityMax"), TEXT("acceleration"),
		TEXT("shape"), TEXT("maxParticles"), TEXT("subImages"), TEXT("subImageMode")
	};

	/** An optional number in [Min, Max] that records whether it was there. */
	bool ReadEffectNumber(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path, double Min, double Max, double& Out)
	{
		if (!Props->HasField(Key))
		{
			return false;
		}
		const double Before = Out;
		ReadOptionalRange(Ctx, Props, Key, Path, Min, Max, Out);
		if (Out < Min || Out > Max)
		{
			Out = Before; // refused: the default stands, the failure is recorded
		}
		return true;
	}

	/** An optional three-number vector with each number in [-Limit, Limit]; true when it was there. */
	bool ReadEffectVector(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path, double Limit, FVector& Out)
	{
		if (!Props->HasField(Key))
		{
			return false;
		}
		TArray<double> Values;
		if (!ReadNumberArray(Ctx, Props, Key, 3, Path, Values))
		{
			return true;
		}
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			RangeCheck(Ctx, Values[Axis], -Limit, Limit, Index(Join(Path, Key), Axis));
			Out[Axis] = FMath::Clamp(Values[Axis], -Limit, Limit);
		}
		return true;
	}

	/**
	 * A sprites Effect's keys, for an Effect whose archetype parsed: the sprites keys refused on every
	 * other archetype, size, speed and lifetime refused on sprites (each at the stray key), then each sprites key
	 * held to the schema's range, the min and max pairs in order (reported at the max, velocity per axis), and
	 * a shape that carries exactly its type's keys. A value that fails keeps its default; the failure is recorded.
	 * The backend (effectSprites) and validate.py (check_effect_sprites_rules) report each at the same path.
	 */
	void ParseEffectSprites(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, const bool bSprites, FMantleEffectProps& P)
	{
		if (!bSprites)
		{
			for (const TCHAR* Key : EffectSpritesKeys)
			{
				if (Props->HasField(Key))
				{
					Ctx.Fail(Join(Path, Key), TEXT("is only valid with the sprites archetype"));
				}
			}
			return;
		}
		for (const TCHAR* Key : { TEXT("size"), TEXT("speed"), TEXT("lifetime") })
		{
			if (Props->HasField(Key))
			{
				Ctx.Fail(Join(Path, Key),
					TEXT("is not used by the sprites archetype; use its own sizeMin and sizeMax, lifetimeMin and lifetimeMax, velocityMin and velocityMax"));
			}
		}
		FMantleSpritesSettings& S = P.Sprites;

		if (Props->HasField(TEXT("texture")) && (!Props->TryGetStringField(TEXT("texture"), P.TextureId) || P.TextureId.IsEmpty()))
		{
			Ctx.Fail(Join(Path, TEXT("texture")), TEXT("must name a texture"));
			P.TextureId.Reset();
		}
		if (Props->HasField(TEXT("blend")))
		{
			FString Blend;
			if (!Props->TryGetStringField(TEXT("blend"), Blend) || !FMantleEffects::ParseBlend(Blend, S.Blend))
			{
				Ctx.Fail(Join(Path, TEXT("blend")), TEXT("must be translucent or additive"));
			}
		}
		const bool bHasColorEnd = Props->HasField(TEXT("colorEnd"));
		if (bHasColorEnd)
		{
			ReadColor(Ctx, Props, TEXT("colorEnd"), Path, S.ColorEnd);
		}
		else
		{
			S.ColorEnd = P.Look.Color;
		}
		ReadEffectNumber(Ctx, Props, TEXT("alpha"), Path, 0.0, 1.0, S.Alpha);
		ReadEffectNumber(Ctx, Props, TEXT("alphaEnd"), Path, 0.0, 1.0, S.AlphaEnd);
		ReadEffectNumber(Ctx, Props, TEXT("fadeIn"), Path, 0.0, 1.0, S.FadeIn);
		ReadEffectNumber(Ctx, Props, TEXT("sizeEndScale"), Path, 0.0, FMantlePlaceLimits::MaxSpriteEndScale, S.SizeEndScale);

		const bool bHasSizeMin = ReadEffectNumber(Ctx, Props, TEXT("sizeMin"), Path, FMantlePlaceLimits::MinSpriteSize, FMantlePlaceLimits::MaxEffectSize, S.SizeMin);
		const bool bHasSizeMax = ReadEffectNumber(Ctx, Props, TEXT("sizeMax"), Path, FMantlePlaceLimits::MinSpriteSize, FMantlePlaceLimits::MaxEffectSize, S.SizeMax);
		FMantleEffects::ResolveSpritesPair(bHasSizeMin, bHasSizeMax, S.SizeMin, S.SizeMax);
		if (bHasSizeMin && bHasSizeMax && S.SizeMin > S.SizeMax)
		{
			Ctx.Fail(Join(Path, TEXT("sizeMax")), FString::Printf(TEXT("%g is below sizeMin %g"), S.SizeMax, S.SizeMin));
			S.SizeMax = S.SizeMin;
		}
		const bool bHasLifetimeMin = ReadEffectNumber(Ctx, Props, TEXT("lifetimeMin"), Path, FMantlePlaceLimits::MinEffectLifetime, FMantlePlaceLimits::MaxEffectLifetime, S.LifetimeMin);
		const bool bHasLifetimeMax = ReadEffectNumber(Ctx, Props, TEXT("lifetimeMax"), Path, FMantlePlaceLimits::MinEffectLifetime, FMantlePlaceLimits::MaxEffectLifetime, S.LifetimeMax);
		FMantleEffects::ResolveSpritesPair(bHasLifetimeMin, bHasLifetimeMax, S.LifetimeMin, S.LifetimeMax);
		if (bHasLifetimeMin && bHasLifetimeMax && S.LifetimeMin > S.LifetimeMax)
		{
			Ctx.Fail(Join(Path, TEXT("lifetimeMax")), FString::Printf(TEXT("%g is below lifetimeMin %g"), S.LifetimeMax, S.LifetimeMin));
			S.LifetimeMax = S.LifetimeMin;
		}

		const bool bHasVelocityMin = ReadEffectVector(Ctx, Props, TEXT("velocityMin"), Path, FMantlePlaceLimits::MaxSpriteVector, S.VelocityMin);
		const bool bHasVelocityMax = ReadEffectVector(Ctx, Props, TEXT("velocityMax"), Path, FMantlePlaceLimits::MaxSpriteVector, S.VelocityMax);
		FMantleEffects::ResolveSpritesVectorPair(bHasVelocityMin, bHasVelocityMax, S.VelocityMin, S.VelocityMax);
		if (bHasVelocityMin && bHasVelocityMax
			&& (S.VelocityMin.X > S.VelocityMax.X || S.VelocityMin.Y > S.VelocityMax.Y || S.VelocityMin.Z > S.VelocityMax.Z))
		{
			Ctx.Fail(Join(Path, TEXT("velocityMax")), TEXT("velocityMax is below velocityMin on an axis"));
			S.VelocityMax = FVector(
				FMath::Max(S.VelocityMin.X, S.VelocityMax.X), FMath::Max(S.VelocityMin.Y, S.VelocityMax.Y), FMath::Max(S.VelocityMin.Z, S.VelocityMax.Z));
		}
		ReadEffectVector(Ctx, Props, TEXT("acceleration"), Path, FMantlePlaceLimits::MaxSpriteVector, S.Acceleration);

		if (Props->HasField(TEXT("maxParticles")))
		{
			double Count = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("maxParticles"), Path, Count))
			{
				ReadBoundedInt(Ctx, Count, 1, FMantlePlaceLimits::MaxSpriteParticles, Join(Path, TEXT("maxParticles")), S.MaxParticles);
			}
		}

		// A flipbook sheet: [columns, rows], each a whole number of 1 to 16, and how a particle picks its frame.
		if (Props->HasField(TEXT("subImages")))
		{
			TArray<double> Sheet;
			if (ReadNumberArray(Ctx, Props, TEXT("subImages"), 2, Path, Sheet))
			{
				const FString SheetPath = Join(Path, TEXT("subImages"));
				ReadBoundedInt(Ctx, Sheet[0], 1, FMantlePlaceLimits::MaxSpriteSubImages, Index(SheetPath, 0), S.SubImageColumns);
				ReadBoundedInt(Ctx, Sheet[1], 1, FMantlePlaceLimits::MaxSpriteSubImages, Index(SheetPath, 1), S.SubImageRows);
			}
		}
		if (Props->HasField(TEXT("subImageMode")))
		{
			FString Mode;
			const TSharedPtr<FJsonValue> ModeValue = Props->TryGetField(TEXT("subImageMode"));
			if (!ModeValue.IsValid() || ModeValue->Type != EJson::String || !Props->TryGetStringField(TEXT("subImageMode"), Mode)
				|| !FMantleEffects::ParseSubImageMode(Mode, S.SubImageMode))
			{
				Ctx.Fail(Join(Path, TEXT("subImageMode")), TEXT("must be random or overLife"));
			}
		}

		if (!Props->HasField(TEXT("shape")))
		{
			return;
		}
		const FString ShapePath = Join(Path, TEXT("shape"));
		const TSharedPtr<FJsonObject>* Shape = nullptr;
		if (!Props->TryGetObjectField(TEXT("shape"), Shape) || !Shape || !Shape->IsValid())
		{
			Ctx.Fail(ShapePath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Shape, { TEXT("type"), TEXT("halfExtent"), TEXT("radius"), TEXT("height") }, ShapePath);
		FString TypeName;
		if (!RequireString(Ctx, *Shape, TEXT("type"), ShapePath, TypeName))
		{
			return;
		}
		if (!FMantleEffects::ParseShape(TypeName, S.Shape))
		{
			Ctx.Fail(Join(ShapePath, TEXT("type")), FString::Printf(TEXT("'%s' is not a spawn shape (point, box, sphere or cylinder)"), *TypeName));
			return;
		}
		const bool bBox = S.Shape == EMantleSpritesShape::Box;
		const bool bSphere = S.Shape == EMantleSpritesShape::Sphere;
		const bool bCylinder = S.Shape == EMantleSpritesShape::Cylinder;
		for (const TCHAR* Key : { TEXT("halfExtent"), TEXT("radius"), TEXT("height") })
		{
			const bool bUsed = FCString::Strcmp(Key, TEXT("halfExtent")) == 0 ? bBox
				: FCString::Strcmp(Key, TEXT("radius")) == 0 ? (bSphere || bCylinder)
				: bCylinder;
			const bool bHas = (*Shape)->HasField(Key);
			if (bHas && !bUsed)
			{
				Ctx.Fail(Join(ShapePath, Key), FString::Printf(TEXT("is not used by a %s shape"), FMantleEffects::ShapeName(S.Shape)));
			}
			else if (!bHas && bUsed)
			{
				Ctx.Fail(Join(ShapePath, Key), FString::Printf(TEXT("is required by a %s shape"), FMantleEffects::ShapeName(S.Shape)));
			}
		}
		if (bBox && (*Shape)->HasField(TEXT("halfExtent")))
		{
			ReadEffectVector(Ctx, *Shape, TEXT("halfExtent"), ShapePath, FMantlePlaceLimits::MaxSpriteShapeLength, S.BoxHalfExtent);
			// The vector reader allows negatives; a half extent starts at 0.
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (S.BoxHalfExtent[Axis] < 0.0)
				{
					Ctx.Fail(Index(Join(ShapePath, TEXT("halfExtent")), Axis), FString::Printf(TEXT("%g is outside the permitted range [0, %g]"),
						S.BoxHalfExtent[Axis], FMantlePlaceLimits::MaxSpriteShapeLength));
					S.BoxHalfExtent[Axis] = 0.0;
				}
			}
		}
		if (bSphere)
		{
			ReadEffectNumber(Ctx, *Shape, TEXT("radius"), ShapePath, 0.0, FMantlePlaceLimits::MaxSpriteShapeLength, S.SphereRadius);
		}
		if (bCylinder)
		{
			ReadEffectNumber(Ctx, *Shape, TEXT("radius"), ShapePath, 0.0, FMantlePlaceLimits::MaxSpriteShapeLength, S.CylinderRadius);
			ReadEffectNumber(Ctx, *Shape, TEXT("height"), ShapePath, 0.0, FMantlePlaceLimits::MaxSpriteShapeLength, S.CylinderHeight);
		}
	}

	/** Two numbers at Path (a path point, an exclusion's center or half extent); false, reported, when it is not. */
	bool ReadScatterPair(FParseContext& Ctx, const TSharedPtr<FJsonValue>& Value, const FString& Path, FVector2D& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(Array) || Array->Num() != 2
			|| (*Array)[0]->Type != EJson::Number || (*Array)[1]->Type != EJson::Number)
		{
			Ctx.Fail(Path, TEXT("expected two numbers [x, y]"));
			return false;
		}
		Out = FVector2D((*Array)[0]->AsNumber(), (*Array)[1]->AsNumber());
		return true;
	}

	/** A number in [-MaxScatterCoordinate, MaxScatterCoordinate], or reported. */
	bool CheckScatterCoordinate(FParseContext& Ctx, const double Value, const FString& Path)
	{
		if (!(FMath::Abs(Value) <= FMantlePlaceLimits::MaxScatterCoordinate))
		{
			Ctx.Fail(Path, FString::Printf(TEXT("%g is outside the permitted range [-%g, %g]"), Value, FMantlePlaceLimits::MaxScatterCoordinate,
				FMantlePlaceLimits::MaxScatterCoordinate));
			return false;
		}
		return true;
	}

	/** A "path" key: 2 to MaxScatterPathPoints [x, y] points, each reported at its own path. */
	void ReadScatterPath(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Object, const FString& Path, TArray<FVector2D>& Out)
	{
		const FString PointsPath = Join(Path, TEXT("path"));
		const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
		if (!Object->TryGetArrayField(TEXT("path"), Points))
		{
			Ctx.Fail(PointsPath, TEXT("required array is missing or not an array"));
			return;
		}
		if (Points->Num() < 2 || Points->Num() > FMantlePlaceLimits::MaxScatterPathPoints)
		{
			Ctx.Fail(PointsPath, FString::Printf(TEXT("has %d points; a path takes 2 to %d"), Points->Num(), FMantlePlaceLimits::MaxScatterPathPoints));
		}
		for (int32 PointIndex = 0; PointIndex < Points->Num(); ++PointIndex)
		{
			FVector2D Point;
			const FString PointPath = Index(PointsPath, PointIndex);
			if (ReadScatterPair(Ctx, (*Points)[PointIndex], PointPath, Point))
			{
				CheckScatterCoordinate(Ctx, Point.X, Index(PointPath, 0));
				CheckScatterCoordinate(Ctx, Point.Y, Index(PointPath, 1));
				Out.Add(Point);
			}
		}
	}

	/**
	 * A Scatter's drawDistance, terrain placement, shape, exclusions and clusters (#169): each key at its own path,
	 * a key that needs another refused, as validate.py and the backend do.
	 */
	void ParseScatterPlacementAndShape(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleScatterParams& P)
	{
		if (const TSharedPtr<FJsonValue> Distance = Props->TryGetField(TEXT("drawDistance")))
		{
			const FString DistancePath = Join(Path, TEXT("drawDistance"));
			if (Distance->Type != EJson::Number)
			{
				Ctx.Fail(DistancePath, TEXT("must be a number"));
			}
			else if (const double Value = Distance->AsNumber(); !(Value > 0.0 && Value <= FMantlePlaceLimits::MaxDrawDistance))
			{
				Ctx.Fail(DistancePath, FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Value, FMantlePlaceLimits::MaxDrawDistance));
			}
			else
			{
				P.DrawDistance = Value;
			}
		}

		if (Props->HasField(TEXT("placement")))
		{
			FString Placement;
			if (RequireString(Ctx, Props, TEXT("placement"), Path, Placement) && !FMantleScatter::ParsePlacement(Placement, P.Placement))
			{
				Ctx.Fail(Join(Path, TEXT("placement")), FString::Printf(TEXT("'%s' is not box or terrain"), *Placement));
			}
		}
		const bool bTerrain = P.Placement == EMantleScatterPlacement::Terrain;
		ReadOptionalRange(Ctx, Props, TEXT("maxSlopeDegrees"), Path, 0.0, 90.0, P.MaxSlopeDegrees);
		// The minimum slope (#188): 0 to 90 and at most the maximum, reported at the maximum like the height pair.
		ReadOptionalRange(Ctx, Props, TEXT("minSlopeDegrees"), Path, 0.0, 90.0, P.MinSlopeDegrees);
		if (Props->HasField(TEXT("minSlopeDegrees")) && Props->HasField(TEXT("maxSlopeDegrees")) && P.MaxSlopeDegrees < P.MinSlopeDegrees)
		{
			Ctx.Fail(Join(Path, TEXT("maxSlopeDegrees")),
				FString::Printf(TEXT("maxSlopeDegrees %g is below minSlopeDegrees %g"), P.MaxSlopeDegrees, P.MinSlopeDegrees));
		}
		for (const TCHAR* Key : { TEXT("minHeight"), TEXT("maxHeight") })
		{
			if (!Props->HasField(Key))
			{
				continue;
			}
			double Height = 0.0;
			if (RequireNumber(Ctx, Props, Key, Path, Height) && CheckScatterCoordinate(Ctx, Height, Join(Path, Key)))
			{
				(Key[1] == TEXT('i') ? P.MinHeight : P.MaxHeight) = Height;
			}
		}
		if (P.MinHeight.IsSet() && P.MaxHeight.IsSet() && P.MinHeight.GetValue() > P.MaxHeight.GetValue())
		{
			Ctx.Fail(Join(Path, TEXT("maxHeight")),
				FString::Printf(TEXT("maxHeight %g is below minHeight %g"), P.MaxHeight.GetValue(), P.MinHeight.GetValue()));
		}
		// The paint-layer filter (#187): a layer index and a lower and/or upper weight; each needs the other.
		if (Props->HasField(TEXT("paintLayer")))
		{
			double Layer = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("paintLayer"), Path, Layer))
			{
				ReadBoundedInt(Ctx, Layer, 0, FMantlePlaceLimits::MaxTerrainLayers - 1, Join(Path, TEXT("paintLayer")), P.PaintLayer);
			}
		}
		for (const TCHAR* Key : { TEXT("minLayerWeight"), TEXT("maxLayerWeight") })
		{
			if (!Props->HasField(Key))
			{
				continue;
			}
			double Weight = 0.0;
			if (RequireNumber(Ctx, Props, Key, Path, Weight))
			{
				RangeCheck(Ctx, Weight, 0.0, 1.0, Join(Path, Key));
				(Key[1] == TEXT('i') ? P.MinLayerWeight : P.MaxLayerWeight) = Weight;
			}
		}
		if (P.MinLayerWeight.IsSet() && P.MaxLayerWeight.IsSet() && P.MinLayerWeight.GetValue() > P.MaxLayerWeight.GetValue())
		{
			Ctx.Fail(Join(Path, TEXT("maxLayerWeight")),
				FString::Printf(TEXT("maxLayerWeight %g is below minLayerWeight %g"), P.MaxLayerWeight.GetValue(), P.MinLayerWeight.GetValue()));
		}
		if (Props->HasField(TEXT("paintLayer")) && !Props->HasField(TEXT("minLayerWeight")) && !Props->HasField(TEXT("maxLayerWeight")))
		{
			Ctx.Fail(Join(Path, TEXT("paintLayer")), TEXT("paintLayer needs minLayerWeight or maxLayerWeight"));
		}
		for (const TCHAR* Key : { TEXT("minLayerWeight"), TEXT("maxLayerWeight") })
		{
			if (Props->HasField(Key) && !Props->HasField(TEXT("paintLayer")))
			{
				Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("%s needs paintLayer"), Key));
			}
		}
		if (!bTerrain)
		{
			for (const TCHAR* Key : { TEXT("maxSlopeDegrees"), TEXT("minSlopeDegrees"), TEXT("minHeight"), TEXT("maxHeight"), TEXT("paintLayer"), TEXT("minLayerWeight"), TEXT("maxLayerWeight") })
			{
				if (Props->HasField(Key))
				{
					Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("%s only applies where placement is \"terrain\""), Key));
				}
			}
			// alignment is parsed before placement, so the ground alignment (#188) is checked here, at its own key.
			if (P.Alignment == EMantleScatterAlignment::Ground)
			{
				Ctx.Fail(Join(Path, TEXT("alignment")), TEXT("alignment ground only applies where placement is \"terrain\""));
			}
		}

		if (Props->HasField(TEXT("shape")))
		{
			FString Shape;
			if (RequireString(Ctx, Props, TEXT("shape"), Path, Shape) && !FMantleScatter::ParseShape(Shape, P.Shape))
			{
				Ctx.Fail(Join(Path, TEXT("shape")), FString::Printf(TEXT("'%s' is not box, disc or path"), *Shape));
			}
		}
		const auto RefuseUnlessShape = [&](const TCHAR* Key, const EMantleScatterShape Needed)
		{
			if (Props->HasField(Key) && P.Shape != Needed)
			{
				Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("%s is only used where shape is \"%s\""), Key, FMantleScatter::ShapeName(Needed)));
				return false;
			}
			return true;
		};
		if (RefuseUnlessShape(TEXT("radius"), EMantleScatterShape::Disc))
		{
			if (P.Shape == EMantleScatterShape::Disc)
			{
				if (RequireNumber(Ctx, Props, TEXT("radius"), Path, P.Radius)
					&& !(P.Radius > 0.0 && P.Radius <= FMantlePlaceLimits::MaxScatterRadius))
				{
					Ctx.Fail(Join(Path, TEXT("radius")),
						FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), P.Radius, FMantlePlaceLimits::MaxScatterRadius));
				}
			}
		}
		const bool bPathOk = RefuseUnlessShape(TEXT("path"), EMantleScatterShape::Path);
		const bool bWidthOk = RefuseUnlessShape(TEXT("width"), EMantleScatterShape::Path);
		if (bPathOk && P.Shape == EMantleScatterShape::Path)
		{
			ReadScatterPath(Ctx, Props, Path, P.Path);
		}
		if (bWidthOk && P.Shape == EMantleScatterShape::Path
			&& RequireNumber(Ctx, Props, TEXT("width"), Path, P.Width)
			&& !(P.Width > 0.0 && P.Width <= FMantlePlaceLimits::MaxScatterPathWidth))
		{
			Ctx.Fail(Join(Path, TEXT("width")),
				FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), P.Width, FMantlePlaceLimits::MaxScatterPathWidth));
		}

		// pathStep (#190): a fixed step along a path, 1 cm to the coordinate range; only where shape is path.
		if (RefuseUnlessShape(TEXT("pathStep"), EMantleScatterShape::Path) && P.Shape == EMantleScatterShape::Path && Props->HasField(TEXT("pathStep")))
		{
			double Step = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("pathStep"), Path, Step))
			{
				if (!(Step >= FMantlePlaceLimits::MinScatterPathStep && Step <= FMantlePlaceLimits::MaxScatterCoordinate))
				{
					Ctx.Fail(Join(Path, TEXT("pathStep")), FString::Printf(TEXT("%g is outside the permitted range [%g, %g]"), Step,
						FMantlePlaceLimits::MinScatterPathStep, FMantlePlaceLimits::MaxScatterCoordinate));
				}
				else
				{
					P.PathStep = Step;
				}
			}
		}
		if (Props->HasField(TEXT("minSpacing")))
		{
			double Value = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("minSpacing"), Path, Value))
			{
				if (!(Value > 0.0 && Value <= FMantlePlaceLimits::MaxScatterMinSpacing))
				{
					Ctx.Fail(Join(Path, TEXT("minSpacing")),
						FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Value, FMantlePlaceLimits::MaxScatterMinSpacing));
				}
				else
				{
					P.MinSpacing = Value;
				}
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* Exclusions = nullptr;
		if (Props->HasField(TEXT("exclusions")))
		{
			const FString ExclusionsPath = Join(Path, TEXT("exclusions"));
			if (!Props->TryGetArrayField(TEXT("exclusions"), Exclusions))
			{
				Ctx.Fail(ExclusionsPath, TEXT("expected an array"));
			}
			else
			{
				if (Exclusions->Num() > FMantlePlaceLimits::MaxScatterExclusions)
				{
					Ctx.Fail(ExclusionsPath, FString::Printf(TEXT("has %d exclusions; a Scatter takes at most %d"), Exclusions->Num(),
						FMantlePlaceLimits::MaxScatterExclusions));
				}
				for (int32 ExclusionIndex = 0; ExclusionIndex < Exclusions->Num(); ++ExclusionIndex)
				{
					const FString ExclusionPath = Index(ExclusionsPath, ExclusionIndex);
					const TSharedPtr<FJsonObject>* Exclusion = nullptr;
					if (!(*Exclusions)[ExclusionIndex].IsValid() || !(*Exclusions)[ExclusionIndex]->TryGetObject(Exclusion))
					{
						Ctx.Fail(ExclusionPath, TEXT("expected an object"));
						continue;
					}
					RequireNoUnknownKeys(Ctx, *Exclusion, { TEXT("center"), TEXT("halfExtent") }, ExclusionPath);
					FMantleScatterExclusion Parsed;
					const FString CenterPath = Join(ExclusionPath, TEXT("center"));
					const FString HalfPath = Join(ExclusionPath, TEXT("halfExtent"));
					if (ReadScatterPair(Ctx, (*Exclusion)->TryGetField(TEXT("center")), CenterPath, Parsed.Center))
					{
						CheckScatterCoordinate(Ctx, Parsed.Center.X, Index(CenterPath, 0));
						CheckScatterCoordinate(Ctx, Parsed.Center.Y, Index(CenterPath, 1));
					}
					if (ReadScatterPair(Ctx, (*Exclusion)->TryGetField(TEXT("halfExtent")), HalfPath, Parsed.HalfExtent))
					{
						for (int32 Axis = 0; Axis < 2; ++Axis)
						{
							const double Half = Axis == 0 ? Parsed.HalfExtent.X : Parsed.HalfExtent.Y;
							if (!(Half > 0.0 && Half <= FMantlePlaceLimits::MaxScatterHalfExtent))
							{
								Ctx.Fail(Index(HalfPath, Axis), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Half,
									FMantlePlaceLimits::MaxScatterHalfExtent));
							}
						}
					}
					P.Exclusions.Add(Parsed);
				}
			}
		}

		// pathExclusions (#190): strips no instance stands in, each a polyline of 2 to 64 points and a width.
		if (Props->HasField(TEXT("pathExclusions")))
		{
			const FString StripsPath = Join(Path, TEXT("pathExclusions"));
			const TArray<TSharedPtr<FJsonValue>>* Strips = nullptr;
			if (!Props->TryGetArrayField(TEXT("pathExclusions"), Strips))
			{
				Ctx.Fail(StripsPath, TEXT("expected an array"));
			}
			else
			{
				if (Strips->Num() > FMantlePlaceLimits::MaxScatterExclusions)
				{
					Ctx.Fail(StripsPath, FString::Printf(TEXT("has %d path exclusions; a Scatter takes at most %d"), Strips->Num(),
						FMantlePlaceLimits::MaxScatterExclusions));
				}
				for (int32 StripIndex = 0; StripIndex < Strips->Num(); ++StripIndex)
				{
					const FString StripPath = Index(StripsPath, StripIndex);
					const TSharedPtr<FJsonObject>* Strip = nullptr;
					if (!(*Strips)[StripIndex].IsValid() || !(*Strips)[StripIndex]->TryGetObject(Strip))
					{
						Ctx.Fail(StripPath, TEXT("expected an object"));
						continue;
					}
					RequireNoUnknownKeys(Ctx, *Strip, { TEXT("path"), TEXT("width") }, StripPath);
					FMantleScatterPathExclusion Parsed;
					ReadScatterPath(Ctx, *Strip, StripPath, Parsed.Path);
					if (RequireNumber(Ctx, *Strip, TEXT("width"), StripPath, Parsed.Width)
						&& !(Parsed.Width > 0.0 && Parsed.Width <= FMantlePlaceLimits::MaxScatterPathWidth))
					{
						Ctx.Fail(Join(StripPath, TEXT("width")),
							FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Parsed.Width, FMantlePlaceLimits::MaxScatterPathWidth));
					}
					P.PathExclusions.Add(MoveTemp(Parsed));
				}
			}
		}

		if (const TSharedPtr<FJsonValue> Collision = Props->TryGetField(TEXT("collision")))
		{
			if (Collision->Type != EJson::Boolean)
			{
				Ctx.Fail(Join(Path, TEXT("collision")), TEXT("must be true or false"));
			}
			else
			{
				P.bCollision = Collision->AsBool();
			}
		}

		const bool bHasCount = Props->HasField(TEXT("clusterCount"));
		const bool bHasRadius = Props->HasField(TEXT("clusterRadius"));
		if (bHasCount)
		{
			double Count = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("clusterCount"), Path, Count))
			{
				ReadBoundedInt(Ctx, Count, 1, FMantlePlaceLimits::MaxScatterClusters, Join(Path, TEXT("clusterCount")), P.ClusterCount);
			}
		}
		if (bHasRadius
			&& RequireNumber(Ctx, Props, TEXT("clusterRadius"), Path, P.ClusterRadius)
			&& !(P.ClusterRadius > 0.0 && P.ClusterRadius <= FMantlePlaceLimits::MaxScatterClusterRadius))
		{
			Ctx.Fail(Join(Path, TEXT("clusterRadius")),
				FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), P.ClusterRadius, FMantlePlaceLimits::MaxScatterClusterRadius));
		}
		if (bHasCount != bHasRadius)
		{
			Ctx.Fail(Join(Path, bHasCount ? TEXT("clusterRadius") : TEXT("clusterCount")), TEXT("clusterCount and clusterRadius go together"));
		}
		// Clusters pick random places; a fixed step along a path (#190) does not (reported at the count, whatever else is wrong with the step).
		if (bHasCount && Props->HasField(TEXT("pathStep")))
		{
			Ctx.Fail(Join(Path, TEXT("clusterCount")), TEXT("clusterCount cannot be combined with pathStep: instances sit at a fixed step"));
		}
	}

	/**
	 * A Scatter's properties: the schema's branch plus the rules it can't state (a scale range in
	 * order, at least one mesh that weighs more than 0, and the instance count its box and density make),
	 * each reported at the path the backend and validate.py use. An optional key left out keeps
	 * FMantleScatterParams' default, the schema's.
	 */
	void ParseScatter(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleScatterParams& P)
	{
		RequireNoUnknownKeys(
			Ctx, Props,
			{ TEXT("seed"), TEXT("halfExtent"), TEXT("density"), TEXT("scale"), TEXT("alignment"), TEXT("maxTilt"), TEXT("meshes"),
				TEXT("drawDistance"), TEXT("placement"), TEXT("maxSlopeDegrees"), TEXT("minSlopeDegrees"), TEXT("minHeight"), TEXT("maxHeight"), TEXT("paintLayer"), TEXT("minLayerWeight"), TEXT("maxLayerWeight"), TEXT("shape"),
				TEXT("radius"), TEXT("path"), TEXT("width"), TEXT("exclusions"), TEXT("clusterCount"), TEXT("clusterRadius"), TEXT("collision"),
				TEXT("minSpacing"), TEXT("pathStep"), TEXT("pathExclusions") },
			Path);
		const int32 ErrorsBefore = Ctx.Errors.Num();

		if (Props->HasField(TEXT("seed")))
		{
			double Seed = 0.0;
			if (RequireNumber(Ctx, Props, TEXT("seed"), Path, Seed))
			{
				ReadBoundedInt(Ctx, Seed, 0, FMantlePlaceLimits::MaxScatterSeed, Join(Path, TEXT("seed")), P.Seed);
			}
		}

		TArray<double> Half;
		if (ReadNumberArray(Ctx, Props, TEXT("halfExtent"), 3, Path, Half))
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				// X and Y above 0, Z (a flat layer's) 0 or more.
				const bool bTooSmall = Axis < 2 ? !(Half[Axis] > 0.0) : !(Half[Axis] >= 0.0);
				if (bTooSmall || Half[Axis] > FMantlePlaceLimits::MaxScatterHalfExtent)
				{
					Ctx.Fail(Index(Join(Path, TEXT("halfExtent")), Axis),
						FString::Printf(TEXT("%g is outside the permitted range %s0, %g]"), Half[Axis], Axis < 2 ? TEXT("(") : TEXT("["),
							FMantlePlaceLimits::MaxScatterHalfExtent));
				}
			}
			P.HalfExtent = FVector(Half[0], Half[1], Half[2]);
		}

		if (RequireNumber(Ctx, Props, TEXT("density"), Path, P.Density) && !(P.Density >= 0.0))
		{
			Ctx.Fail(Join(Path, TEXT("density")), FString::Printf(TEXT("%g must be 0 or more instances per square meter"), P.Density));
		}
		ReadRangePair(Ctx, Props, TEXT("scale"), Path, FMantlePlaceLimits::MinScatterScale, FMantlePlaceLimits::MaxScatterScale,
			/*bIntegers*/ false, P.MinScale, P.MaxScale);

		if (Props->HasField(TEXT("alignment")))
		{
			FString Alignment;
			if (RequireString(Ctx, Props, TEXT("alignment"), Path, Alignment) && !FMantleScatter::ParseAlignment(Alignment, P.Alignment))
			{
				Ctx.Fail(Join(Path, TEXT("alignment")), FString::Printf(TEXT("'%s' is not upright, tilted, tumbled or ground"), *Alignment));
			}
		}
		ReadOptionalRange(Ctx, Props, TEXT("maxTilt"), Path, 0.0, FMantlePlaceLimits::MaxScatterTilt, P.MaxTiltDegrees);
		ParseScatterPlacementAndShape(Ctx, Props, Path, P);

		const FString MeshesPath = Join(Path, TEXT("meshes"));
		const TArray<TSharedPtr<FJsonValue>>* Meshes = nullptr;
		if (!Props->TryGetArrayField(TEXT("meshes"), Meshes))
		{
			Ctx.Fail(MeshesPath, TEXT("required array is missing or not an array"));
		}
		else
		{
			if (Meshes->Num() < 1 || Meshes->Num() > FMantlePlaceLimits::MaxScatterMeshes)
			{
				Ctx.Fail(MeshesPath, FString::Printf(TEXT("has %d meshes; a Scatter takes 1 to %d"), Meshes->Num(), FMantlePlaceLimits::MaxScatterMeshes));
			}
			int32 TotalWeight = 0;
			for (int32 MeshIndex = 0; MeshIndex < Meshes->Num(); ++MeshIndex)
			{
				const FString MeshPath = Index(MeshesPath, MeshIndex);
				const TSharedPtr<FJsonObject>* Mesh = nullptr;
				if (!(*Meshes)[MeshIndex].IsValid() || !(*Meshes)[MeshIndex]->TryGetObject(Mesh))
				{
					Ctx.Fail(MeshPath, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Mesh, { TEXT("mesh"), TEXT("weight"), TEXT("materials") }, MeshPath);
				FMantleScatterMesh Parsed;
				// An empty id could only fail later, at build, on every machine.
				if (RequireString(Ctx, *Mesh, TEXT("mesh"), MeshPath, Parsed.MeshId) && Parsed.MeshId.IsEmpty())
				{
					Ctx.Fail(Join(MeshPath, TEXT("mesh")), TEXT("names no mesh"));
				}
				if ((*Mesh)->HasField(TEXT("weight")))
				{
					double Weight = 0.0;
					if (RequireNumber(Ctx, *Mesh, TEXT("weight"), MeshPath, Weight))
					{
						ReadBoundedInt(Ctx, Weight, 0, FMantlePlaceLimits::MaxScatterMeshWeight, Join(MeshPath, TEXT("weight")), Parsed.Weight);
					}
				}
				ReadMaterialSlots(Ctx, *Mesh, MeshPath, Parsed.Materials);
				if (Parsed.Materials.Num() > FMantlePlaceLimits::MaxMaterialSlots)
				{
					Ctx.Fail(Join(MeshPath, TEXT("materials")), FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxMaterialSlots));
				}
				TotalWeight += FMath::Max(Parsed.Weight, 0);
				P.Meshes.Add(MoveTemp(Parsed));
			}
			if (Meshes->Num() > 0 && TotalWeight == 0)
			{
				Ctx.Fail(MeshesPath, TEXT("every mesh weighs 0; at least one must weigh more"));
			}
		}

		// The instance count its box and density make, once everything it depends on read cleanly.
		FString Why;
		if (Ctx.Errors.Num() == ErrorsBefore && FMantleScatter::CountFor(P, Why) < 0)
		{
			// A path step's count is the step's (#190): reported there, as validate.py and the backend do.
			Ctx.Fail(Join(Path, P.PathStep > 0.0 ? TEXT("pathStep") : TEXT("density")), Why);
		}
	}

	/** An optional three-number key (a Constraint's anchors and axis); false when absent or refused. */
	bool ReadOptionalVector(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path, FVector& Out)
	{
		TArray<double> Values;
		if (!Props->HasField(Key) || !ReadNumberArray(Ctx, Props, Key, 3, Path, Values))
		{
			return false;
		}
		Out = FVector(Values[0], Values[1], Values[2]);
		return true;
	}

	/**
	 * A Constraint's properties: the schema's branch, including its if/else (axis for a hinge, a
	 * slider or a ball; limits and motor for a hinge or a slider; swingLimit and twistLimit for a
	 * ball; length for a rope), reported at the paths the backend and validate.py use. A motor's
	 * position target inside the limits spans keys, so the schema says it in prose; it is checked
	 * here. What entityA and entityB name is checked once every entity is read.
	 */
	void ParseConstraint(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleConstraintProps& P)
	{
		RequireNoUnknownKeys(
			Ctx, Props,
			{ TEXT("type"), TEXT("entityA"), TEXT("entityB"), TEXT("anchorA"), TEXT("anchorB"), TEXT("axis"), TEXT("limits"),
			  TEXT("swingLimit"), TEXT("twistLimit"), TEXT("motor"), TEXT("length"), TEXT("breakForce") },
			Path);

		FString Type;
		const bool bHasType = Props->HasField(TEXT("type"));
		const bool bTypeString = RequireString(Ctx, Props, TEXT("type"), Path, Type);
		const bool bKnownType = bTypeString && MantleParseConstraintType(Type, P.Type);
		if (bTypeString && !bKnownType)
		{
			Ctx.Fail(Join(Path, TEXT("type")), FString::Printf(TEXT("'%s' is not a constraint type (weld, hinge, rope, slider, ball)"), *Type));
		}
		RequireString(Ctx, Props, TEXT("entityA"), Path, P.EntityA);
		if (Props->HasField(TEXT("entityB")) && !Props->TryGetStringField(TEXT("entityB"), P.EntityB))
		{
			Ctx.Fail(Join(Path, TEXT("entityB")), TEXT("must be a string"));
		}
		ReadOptionalVector(Ctx, Props, TEXT("anchorA"), Path, P.AnchorA);
		FVector AnchorB = FVector::ZeroVector;
		if (ReadOptionalVector(Ctx, Props, TEXT("anchorB"), Path, AnchorB))
		{
			P.AnchorB = AnchorB;
		}

		// The schema's if/else: a type refuses another type's keys. A missing type is reported above
		// and restricts nothing, as in the schema.
		auto OnlyFor = [&Ctx, &Props, &Path, &Type, bHasType](const TCHAR* Key, std::initializer_list<const TCHAR*> Owners, const TCHAR* OwnersText)
		{
			if (!Props->HasField(Key))
			{
				return false;
			}
			if (bHasType)
			{
				bool bOwned = false;
				for (const TCHAR* Owner : Owners)
				{
					bOwned = bOwned || Type.Equals(Owner, ESearchCase::CaseSensitive);
				}
				if (!bOwned)
				{
					Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("is only for %s"), OwnersText));
					return false;
				}
			}
			return true;
		};
		if (OnlyFor(TEXT("axis"), { TEXT("hinge"), TEXT("slider"), TEXT("ball") }, TEXT("a hinge, a slider or a ball"))
			&& ReadOptionalVector(Ctx, Props, TEXT("axis"), Path, P.Axis) && P.Axis.IsZero())
		{
			Ctx.Fail(Join(Path, TEXT("axis")), TEXT("must not be [0, 0, 0]; give the direction the joint turns about or moves along"));
		}
		TArray<double> Limits;
		if (OnlyFor(TEXT("limits"), { TEXT("hinge"), TEXT("slider") }, TEXT("a hinge or a slider"))
			&& ReadNumberArray(Ctx, Props, TEXT("limits"), 2, Path, Limits))
		{
			const double Most = P.Type == EMantleConstraintType::Slider ? FMantlePlaceLimits::MaxSliderTravel : FMantlePlaceLimits::MaxHingeAngle;
			const FString LimitsPath = Join(Path, TEXT("limits"));
			const int32 ErrorsBefore = Ctx.Errors.Num();
			RangeCheck(Ctx, Limits[0], -Most, 0.0, Index(LimitsPath, 0));
			RangeCheck(Ctx, Limits[1], 0.0, Most, Index(LimitsPath, 1));
			if (Ctx.Errors.Num() == ErrorsBefore)
			{
				P.bLimited = true;
				P.LimitMin = Limits[0];
				P.LimitMax = Limits[1];
			}
		}
		double Number = 0.0;
		if (OnlyFor(TEXT("swingLimit"), { TEXT("ball") }, TEXT("a ball")) && RequireNumber(Ctx, Props, TEXT("swingLimit"), Path, Number))
		{
			if (Number <= 0.0 || Number > FMantlePlaceLimits::MaxBallAngle)
			{
				Ctx.Fail(Join(Path, TEXT("swingLimit")), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Number, FMantlePlaceLimits::MaxBallAngle));
			}
			P.SwingLimit = Number;
		}
		if (OnlyFor(TEXT("twistLimit"), { TEXT("ball") }, TEXT("a ball")) && RequireNumber(Ctx, Props, TEXT("twistLimit"), Path, Number))
		{
			RangeCheck(Ctx, Number, 0.0, FMantlePlaceLimits::MaxBallAngle, Join(Path, TEXT("twistLimit")));
			P.TwistLimit = Number;
		}
		if (OnlyFor(TEXT("motor"), { TEXT("hinge"), TEXT("slider") }, TEXT("a hinge or a slider")))
		{
			const FString MotorPath = Join(Path, TEXT("motor"));
			const TSharedPtr<FJsonObject>* MotorObject = nullptr;
			if (!Props->TryGetObjectField(TEXT("motor"), MotorObject))
			{
				Ctx.Fail(MotorPath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *MotorObject, { TEXT("mode"), TEXT("target"), TEXT("maxForce"), TEXT("maxSpeed") }, MotorPath);
				FMantleConstraintMotor Motor;
				FString Mode;
				const int32 ErrorsBefore = Ctx.Errors.Num();
				if (RequireString(Ctx, *MotorObject, TEXT("mode"), MotorPath, Mode) && !MantleParseMotorMode(Mode, Motor.Mode))
				{
					Ctx.Fail(Join(MotorPath, TEXT("mode")), FString::Printf(TEXT("'%s' is not a motor mode (position, speed)"), *Mode));
				}
				const bool bModeRead = Ctx.Errors.Num() == ErrorsBefore;
				if (RequireNumber(Ctx, *MotorObject, TEXT("maxForce"), MotorPath, Motor.MaxForce)
					&& (Motor.MaxForce <= 0.0 || Motor.MaxForce > FMantlePlaceLimits::MaxMotorForce))
				{
					Ctx.Fail(Join(MotorPath, TEXT("maxForce")),
						FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Motor.MaxForce, FMantlePlaceLimits::MaxMotorForce));
				}
				if (RequireNumber(Ctx, *MotorObject, TEXT("target"), MotorPath, Motor.Target) && bModeRead && bKnownType)
				{
					const FString TargetPath = Join(MotorPath, TEXT("target"));
					const double Most = FMantleConstraints::MotorTargetMost(P.Type, Motor.Mode);
					const int32 TargetErrorsBefore = Ctx.Errors.Num();
					RangeCheck(Ctx, Motor.Target, -Most, Most, TargetPath);
					if (Ctx.Errors.Num() == TargetErrorsBefore && Motor.Mode == EMantleMotorMode::Position && P.bLimited
						&& (Motor.Target < P.LimitMin || Motor.Target > P.LimitMax))
					{
						Ctx.Fail(TargetPath, FString::Printf(TEXT("%g is outside the joint's limits [%g, %g]"), Motor.Target, P.LimitMin, P.LimitMax));
					}
				}
				if ((*MotorObject)->HasField(TEXT("maxSpeed")))
				{
					const FString SpeedPath = Join(MotorPath, TEXT("maxSpeed"));
					double MaxSpeed = 0.0;
					if (bModeRead && Motor.Mode != EMantleMotorMode::Position)
					{
						Ctx.Fail(SpeedPath, TEXT("is only for a position motor"));
					}
					else if (RequireNumber(Ctx, *MotorObject, TEXT("maxSpeed"), MotorPath, MaxSpeed) && bKnownType)
					{
						const double Most = FMantleConstraints::MotorTargetMost(P.Type, EMantleMotorMode::Speed);
						if (MaxSpeed <= 0.0 || MaxSpeed > Most)
						{
							Ctx.Fail(SpeedPath, FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), MaxSpeed, Most));
						}
						Motor.MaxSpeed = MaxSpeed;
					}
				}
				P.Motor = Motor;
			}
		}
		if (OnlyFor(TEXT("length"), { TEXT("rope") }, TEXT("a rope")) && RequireNumber(Ctx, Props, TEXT("length"), Path, Number))
		{
			if (Number <= 0.0 || Number > FMantlePlaceLimits::MaxRopeLength)
			{
				Ctx.Fail(Join(Path, TEXT("length")), FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Number, FMantlePlaceLimits::MaxRopeLength));
			}
			P.Length = Number;
		}
		if (Props->HasField(TEXT("breakForce")) && RequireNumber(Ctx, Props, TEXT("breakForce"), Path, Number))
		{
			if (Number <= 0.0 || Number > FMantlePlaceLimits::MaxConstraintBreakForce)
			{
				Ctx.Fail(Join(Path, TEXT("breakForce")),
					FString::Printf(TEXT("%g is outside the permitted range (0, %g]"), Number, FMantlePlaceLimits::MaxConstraintBreakForce));
			}
			P.BreakForce = Number;
		}
	}

	/** An optional typed number in [Min, Max] (a ReflectionProbe's): a string is not one, and a refused value leaves Out alone. */
	void ReadProbeNumber(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path,
		double Min, double Max, double& Out)
	{
		const TSharedPtr<FJsonValue> Value = Props->TryGetField(Key);
		if (!Value.IsValid())
		{
			return;
		}
		if (Value->Type != EJson::Number)
		{
			Ctx.Fail(Join(Path, Key), TEXT("must be a number"));
			return;
		}
		const double Number = Value->AsNumber();
		RangeCheck(Ctx, Number, Min, Max, Join(Path, Key));
		if (Number >= Min && Number <= Max)
		{
			Out = Number;
		}
	}

	/**
	 * A ReflectionProbe's properties: the schema's branch, including its `not` (a box takes halfExtent and
	 * may take transitionDistance, a sphere takes influenceRadius, and a key the other shape owns is refused), each
	 * reported at the key as the backend does. A key left out keeps FMantleReflectionProbeProps' default, the schema's.
	 */
	void ParseReflectionProbe(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleReflectionProbeProps& P)
	{
		RequireNoUnknownKeys(
			Ctx, Props,
			{ TEXT("shape"), TEXT("halfExtent"), TEXT("influenceRadius"), TEXT("transitionDistance"), TEXT("brightness"), TEXT("skylightScale") },
			Path);

		FString Shape;
		if (RequireString(Ctx, Props, TEXT("shape"), Path, Shape))
		{
			if (!MantleParseReflectionProbeShape(Shape, P.Shape))
			{
				Ctx.Fail(Join(Path, TEXT("shape")), FString::Printf(TEXT("'%s' is not a probe shape (box or sphere)"), *Shape));
			}
			else
			{
				const bool bBox = P.Shape == EMantleReflectionProbeShape::Box;
				const TCHAR* const Name = MantleReflectionProbeShapeToString(P.Shape);
				const TCHAR* const Needed = bBox ? TEXT("halfExtent") : TEXT("influenceRadius");
				if (!Props->HasField(Needed))
				{
					Ctx.Fail(Join(Path, Needed), FString::Printf(TEXT("is required by a %s shape"), Name));
				}
				for (const TCHAR* Key : { TEXT("influenceRadius"), TEXT("halfExtent"), TEXT("transitionDistance") })
				{
					// The radius is a sphere's; the half extent and the transition distance are a box's.
					const bool bUsed = FCString::Strcmp(Key, TEXT("influenceRadius")) == 0 ? !bBox : bBox;
					if (Props->HasField(Key) && !bUsed)
					{
						Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("is not used by a %s shape"), Name));
					}
				}
			}
		}

		if (Props->HasField(TEXT("halfExtent")))
		{
			TArray<double> Half;
			if (ReadNumberArray(Ctx, Props, TEXT("halfExtent"), 3, Path, Half))
			{
				bool bInRange = true;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const int32 ErrorsBefore = Ctx.Errors.Num();
					RangeCheck(Ctx, Half[Axis], FMantlePlaceLimits::MinReflectionProbeExtent, FMantlePlaceLimits::MaxReflectionProbeExtent,
						Index(Join(Path, TEXT("halfExtent")), Axis));
					bInRange = bInRange && Ctx.Errors.Num() == ErrorsBefore;
				}
				if (bInRange)
				{
					P.HalfExtent = FVector(Half[0], Half[1], Half[2]);
				}
			}
		}
		ReadProbeNumber(Ctx, Props, TEXT("influenceRadius"), Path,
			FMantlePlaceLimits::MinReflectionProbeRadius, FMantlePlaceLimits::MaxReflectionProbeRadius, P.InfluenceRadius);
		ReadProbeNumber(Ctx, Props, TEXT("transitionDistance"), Path,
			FMantlePlaceLimits::MinReflectionProbeTransition, FMantlePlaceLimits::MaxReflectionProbeTransition, P.TransitionDistance);
		ReadProbeNumber(Ctx, Props, TEXT("brightness"), Path, 0.0, FMantlePlaceLimits::MaxReflectionProbeBrightness, P.Brightness);
		ReadProbeNumber(Ctx, Props, TEXT("skylightScale"), Path, 0.0, 1.0, P.SkylightScale);
	}

	/**
	 * A Text entity's properties: only `text` is required; a key left out keeps
	 * FMantleTextProps' default. The color is linear RGBA.
	 */
	void ParseText(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleTextProps& P)
	{
		RequireNoUnknownKeys(Ctx, Props,
			{ TEXT("text"), TEXT("color"), TEXT("worldSize"), TEXT("horizontalAlignment"), TEXT("verticalAlignment"), TEXT("xScale"), TEXT("yScale") },
			Path);
		if (RequireString(Ctx, Props, TEXT("text"), Path, P.Text))
		{
			const int32 Length = FMantlePlaceParser::CodePointLength(P.Text);
			if (Length < 1 || Length > FMantlePlaceLimits::MaxTextLength)
			{
				Ctx.Fail(Join(Path, TEXT("text")),
					FString::Printf(TEXT("is %d characters; it must be 1 to %d"), Length, FMantlePlaceLimits::MaxTextLength));
			}
		}
		if (Props->HasField(TEXT("color")))
		{
			TArray<double> Values;
			if (ReadNumberArray(Ctx, Props, TEXT("color"), 4, Path, Values))
			{
				for (int32 Channel = 0; Channel < 4; ++Channel)
				{
					RangeCheck(Ctx, Values[Channel], 0.0, 1.0, Index(Join(Path, TEXT("color")), Channel));
				}
				P.Color = FLinearColor(static_cast<float>(Values[0]), static_cast<float>(Values[1]), static_cast<float>(Values[2]), static_cast<float>(Values[3]));
			}
		}
		ReadProbeNumber(Ctx, Props, TEXT("worldSize"), Path, FMantlePlaceLimits::MinTextWorldSize, FMantlePlaceLimits::MaxTextWorldSize, P.WorldSize);
		ReadProbeNumber(Ctx, Props, TEXT("xScale"), Path, FMantlePlaceLimits::MinTextScale, FMantlePlaceLimits::MaxTextScale, P.XScale);
		ReadProbeNumber(Ctx, Props, TEXT("yScale"), Path, FMantlePlaceLimits::MinTextScale, FMantlePlaceLimits::MaxTextScale, P.YScale);
		FString Alignment;
		if (Props->TryGetStringField(TEXT("horizontalAlignment"), Alignment) && !MantleParseTextHorizontalAlignment(Alignment, P.HorizontalAlignment))
		{
			Ctx.Fail(Join(Path, TEXT("horizontalAlignment")), FString::Printf(TEXT("'%s' is not left, center or right"), *Alignment));
		}
		if (Props->TryGetStringField(TEXT("verticalAlignment"), Alignment) && !MantleParseTextVerticalAlignment(Alignment, P.VerticalAlignment))
		{
			Ctx.Fail(Join(Path, TEXT("verticalAlignment")), FString::Printf(TEXT("'%s' is not top, center, bottom or baseline"), *Alignment));
		}
	}


	/** An optional [x, y] extent, each axis in [FMantlePlaceLimits::MinWaterExtent, MaxWaterExtent] (a WaterBody's oceanExtent, the Water Zone's zoneExtent). */
	void ReadWaterExtent2(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, TOptional<FVector2D>& Out)
	{
		if (!Obj->HasField(Key))
		{
			return;
		}
		TArray<double> Values;
		if (!ReadNumberArray(Ctx, Obj, Key, 2, Path, Values))
		{
			return;
		}
		const int32 ErrorsBefore = Ctx.Errors.Num();
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			RangeCheck(Ctx, Values[Axis], FMantlePlaceLimits::MinWaterExtent, FMantlePlaceLimits::MaxWaterExtent, Index(Join(Path, Key), Axis));
		}
		if (Ctx.Errors.Num() == ErrorsBefore)
		{
			Out = FVector2D(Values[0], Values[1]);
		}
	}

	/** A required [x, y, z] of any numbers (a spline point's location or tangent). */
	void ReadWaterVector(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path, FVector& Out)
	{
		TArray<double> Values;
		if (ReadNumberArray(Ctx, Obj, Key, 3, Path, Values))
		{
			Out = FVector(Values[0], Values[1], Values[2]);
		}
	}

	/** An optional linear RGB color (a WaterBody's look): a color left out is left unset. */
	void ReadWaterLookColor(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Look, const TCHAR* Key, const FString& Path, TOptional<FLinearColor>& Out)
	{
		if (!Look->HasField(Key))
		{
			return;
		}
		FLinearColor Color;
		if (ReadColor(Ctx, Look, Key, Path, Color))
		{
			Out = Color;
		}
	}

	/** One spline point of a WaterBody: width and velocity are a river's, and a river's width is required. */
	void ParseWaterSplinePoint(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Point, const FString& Path, bool bTypeKnown,
		EMantleWaterBodyType Type, FMantleWaterSplinePoint& P)
	{
		RequireNoUnknownKeys(Ctx, Point,
			{ TEXT("location"), TEXT("arriveTangent"), TEXT("leaveTangent"), TEXT("depth"), TEXT("width"), TEXT("velocity"), TEXT("interp") },
			Path);
		ReadWaterVector(Ctx, Point, TEXT("location"), Path, P.Location);
		ReadWaterVector(Ctx, Point, TEXT("arriveTangent"), Path, P.ArriveTangent);
		ReadWaterVector(Ctx, Point, TEXT("leaveTangent"), Path, P.LeaveTangent);
		if (RequireNumber(Ctx, Point, TEXT("depth"), Path, P.Depth))
		{
			RangeCheck(Ctx, P.Depth, FMantlePlaceLimits::MinWaterSplineDepth, FMantlePlaceLimits::MaxWaterSplineDepth, Join(Path, TEXT("depth")));
		}
		const bool bRiver = bTypeKnown && Type == EMantleWaterBodyType::River;
		if (bTypeKnown && !bRiver)
		{
			for (const TCHAR* Key : { TEXT("width"), TEXT("velocity") })
			{
				if (Point->HasField(Key))
				{
					Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("is not used by a %s body"), MantleWaterBodyTypeToString(Type)));
				}
			}
		}
		else
		{
			if (bRiver)
			{
				if (!Point->HasField(TEXT("width")))
				{
					Ctx.Fail(Join(Path, TEXT("width")), TEXT("is required by a river body"));
				}
			}
			ReadProbeNumber(Ctx, Point, TEXT("width"), Path, FMantlePlaceLimits::MinWaterRiverWidth, FMantlePlaceLimits::MaxWaterRiverWidth, P.Width);
			ReadProbeNumber(Ctx, Point, TEXT("velocity"), Path, 0.0, FMantlePlaceLimits::MaxWaterRiverVelocity, P.Velocity);
		}
		FString Interp;
		if (Point->HasField(TEXT("interp")))
		{
			if (!Point->TryGetStringField(TEXT("interp"), Interp) || !MantleParseWaterSplinePointType(Interp, P.Interp))
			{
				Ctx.Fail(Join(Path, TEXT("interp")), TEXT("is not curve, linear, constant, curveClamped or curveCustomTangent"));
			}
		}
	}

	/**
	 * A WaterBody's properties: the schema's branch and its `if`/`not`, each failure reported at the
	 * key as the backend does. bodyType decides which keys apply: lake, river and ocean take a spline and refuse a mesh,
	 * custom takes a mesh and refuses a spline; width and velocity are a river point's; waves are never a river's;
	 * collisionExtent, oceanExtent and centerOnZone are an ocean's. A key left out keeps FMantleWaterBodyProps' default.
	 */
	void ParseWaterBody(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const FString& Path, FMantleWaterBodyProps& P)
	{
		RequireNoUnknownKeys(Ctx, Props,
			{ TEXT("bodyType"), TEXT("spline"), TEXT("mesh"), TEXT("waves"), TEXT("look"), TEXT("collision"),
			  TEXT("collisionHeightOffset"), TEXT("collisionExtent"), TEXT("oceanExtent"), TEXT("centerOnZone") },
			Path);

		bool bTypeKnown = false;
		FString BodyType;
		if (RequireString(Ctx, Props, TEXT("bodyType"), Path, BodyType))
		{
			bTypeKnown = MantleParseWaterBodyType(BodyType, P.BodyType);
			if (!bTypeKnown)
			{
				Ctx.Fail(Join(Path, TEXT("bodyType")), FString::Printf(TEXT("'%s' is not a water body type (lake, river, ocean or custom)"), *BodyType));
			}
		}
		if (bTypeKnown)
		{
			const bool bCustom = P.BodyType == EMantleWaterBodyType::Custom;
			const TCHAR* const Name = MantleWaterBodyTypeToString(P.BodyType);
			if (!Props->HasField(bCustom ? TEXT("mesh") : TEXT("spline")))
			{
				Ctx.Fail(Join(Path, bCustom ? TEXT("mesh") : TEXT("spline")), FString::Printf(TEXT("is required by a %s body"), Name));
			}
			if (Props->HasField(bCustom ? TEXT("spline") : TEXT("mesh")))
			{
				Ctx.Fail(Join(Path, bCustom ? TEXT("spline") : TEXT("mesh")), FString::Printf(TEXT("is not used by a %s body"), Name));
			}
			if (P.BodyType == EMantleWaterBodyType::River && Props->HasField(TEXT("waves")))
			{
				Ctx.Fail(Join(Path, TEXT("waves")), TEXT("is not used by a river body"));
			}
			if (P.BodyType != EMantleWaterBodyType::Ocean)
			{
				for (const TCHAR* Key : { TEXT("collisionExtent"), TEXT("oceanExtent"), TEXT("centerOnZone") })
				{
					if (Props->HasField(Key))
					{
						Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("is not used by a %s body"), Name));
					}
				}
			}
		}

		if (Props->HasField(TEXT("spline")))
		{
			const FString SplinePath = Join(Path, TEXT("spline"));
			const TSharedPtr<FJsonObject>* Spline = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
			if (!Props->TryGetObjectField(TEXT("spline"), Spline))
			{
				Ctx.Fail(SplinePath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *Spline, { TEXT("points") }, SplinePath);
				const FString PointsPath = Join(SplinePath, TEXT("points"));
				if (!(*Spline)->TryGetArrayField(TEXT("points"), Points))
				{
					Ctx.Fail(PointsPath, TEXT("required array is missing or not an array"));
				}
				else
				{
					const bool bLoop = bTypeKnown && (P.BodyType == EMantleWaterBodyType::Lake || P.BodyType == EMantleWaterBodyType::Ocean);
					const int32 MinPoints = bLoop ? FMantlePlaceLimits::MinWaterLoopPoints : FMantlePlaceLimits::MinWaterRiverPoints;
					if (Points->Num() < MinPoints)
					{
						Ctx.Fail(PointsPath, FString::Printf(TEXT("has %d points; a %s needs at least %d"), Points->Num(),
							bTypeKnown ? *(FString(MantleWaterBodyTypeToString(P.BodyType)) + TEXT(" spline")) : TEXT("spline"), MinPoints));
					}
					if (Points->Num() > FMantlePlaceLimits::MaxWaterSplinePointsPerBody)
					{
						Ctx.Fail(PointsPath, FString::Printf(TEXT("has %d points; a body may have at most %d"), Points->Num(),
							FMantlePlaceLimits::MaxWaterSplinePointsPerBody));
					}
					for (int32 i = 0; i < Points->Num(); ++i)
					{
						const TSharedPtr<FJsonObject>* Point = nullptr;
						if (!(*Points)[i]->TryGetObject(Point))
						{
							Ctx.Fail(Index(PointsPath, i), TEXT("must be an object"));
							continue;
						}
						FMantleWaterSplinePoint Parsed;
						ParseWaterSplinePoint(Ctx, *Point, Index(PointsPath, i), bTypeKnown, P.BodyType, Parsed);
						P.SplinePoints.Add(Parsed);
					}
				}
			}
		}

		if (Props->HasField(TEXT("mesh")))
		{
			if (RequireString(Ctx, Props, TEXT("mesh"), Path, P.MeshId) && P.MeshId.IsEmpty())
			{
				Ctx.Fail(Join(Path, TEXT("mesh")), TEXT("must name an asset"));
			}
		}

		if (Props->HasField(TEXT("waves")))
		{
			const FString WavesPath = Join(Path, TEXT("waves"));
			const TSharedPtr<FJsonObject>* Waves = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!Props->TryGetObjectField(TEXT("waves"), Waves))
			{
				Ctx.Fail(WavesPath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *Waves, { TEXT("list") }, WavesPath);
				const FString ListPath = Join(WavesPath, TEXT("list"));
				if (!(*Waves)->TryGetArrayField(TEXT("list"), List))
				{
					Ctx.Fail(ListPath, TEXT("required array is missing or not an array"));
				}
				else
				{
					if (List->Num() < 1 || List->Num() > FMantlePlaceLimits::MaxWaterWavesPerBody)
					{
						Ctx.Fail(ListPath, FString::Printf(TEXT("has %d waves; expected 1 to %d"), List->Num(), FMantlePlaceLimits::MaxWaterWavesPerBody));
					}
					for (int32 i = 0; i < List->Num(); ++i)
					{
						const FString WavePath = Index(ListPath, i);
						const TSharedPtr<FJsonObject>* Wave = nullptr;
						if (!(*List)[i]->TryGetObject(Wave))
						{
							Ctx.Fail(WavePath, TEXT("must be an object"));
							continue;
						}
						RequireNoUnknownKeys(Ctx, *Wave,
							{ TEXT("wavelength"), TEXT("amplitude"), TEXT("steepness"), TEXT("directionDeg"), TEXT("phaseOffset") }, WavePath);
						FMantleWaterWave Parsed;
						if (RequireNumber(Ctx, *Wave, TEXT("wavelength"), WavePath, Parsed.Wavelength))
						{
							RangeCheck(Ctx, Parsed.Wavelength, FMantlePlaceLimits::MinWaterWavelength, FMantlePlaceLimits::MaxWaterWavelength,
								Join(WavePath, TEXT("wavelength")));
						}
						if (RequireNumber(Ctx, *Wave, TEXT("amplitude"), WavePath, Parsed.Amplitude))
						{
							RangeCheck(Ctx, Parsed.Amplitude, 0.0, FMantlePlaceLimits::MaxWaterAmplitude, Join(WavePath, TEXT("amplitude")));
						}
						if (RequireNumber(Ctx, *Wave, TEXT("steepness"), WavePath, Parsed.Steepness))
						{
							RangeCheck(Ctx, Parsed.Steepness, 0.0, 1.0, Join(WavePath, TEXT("steepness")));
						}
						if (RequireNumber(Ctx, *Wave, TEXT("directionDeg"), WavePath, Parsed.DirectionDeg))
						{
							RangeCheck(Ctx, Parsed.DirectionDeg, -180.0, 180.0, Join(WavePath, TEXT("directionDeg")));
						}
						ReadProbeNumber(Ctx, *Wave, TEXT("phaseOffset"), WavePath,
							-FMantlePlaceLimits::MaxWaterPhaseOffset, FMantlePlaceLimits::MaxWaterPhaseOffset, Parsed.PhaseOffset);
						P.Waves.Add(Parsed);
					}
				}
			}
		}

		if (Props->HasField(TEXT("look")))
		{
			const FString LookPath = Join(Path, TEXT("look"));
			const TSharedPtr<FJsonObject>* Look = nullptr;
			if (!Props->TryGetObjectField(TEXT("look"), Look))
			{
				Ctx.Fail(LookPath, TEXT("must be an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *Look, { TEXT("albedo"), TEXT("scattering"), TEXT("absorption") }, LookPath);
				ReadWaterLookColor(Ctx, *Look, TEXT("albedo"), LookPath, P.Albedo);
				ReadWaterLookColor(Ctx, *Look, TEXT("scattering"), LookPath, P.Scattering);
				ReadWaterLookColor(Ctx, *Look, TEXT("absorption"), LookPath, P.Absorption);
			}
		}

		ReadStrictOptionalBool(Ctx, Props, TEXT("collision"), Path, P.bCollision);
		if (Props->HasField(TEXT("collisionHeightOffset")))
		{
			double Offset = 0.0;
			ReadProbeNumber(Ctx, Props, TEXT("collisionHeightOffset"), Path,
				-FMantlePlaceLimits::MaxWaterCollisionShift, FMantlePlaceLimits::MaxWaterCollisionShift, Offset);
			if (Offset >= -FMantlePlaceLimits::MaxWaterCollisionShift && Offset <= FMantlePlaceLimits::MaxWaterCollisionShift)
			{
				P.CollisionHeightOffset = Offset;
			}
		}
		if (Props->HasField(TEXT("collisionExtent")))
		{
			TArray<double> Values;
			if (ReadNumberArray(Ctx, Props, TEXT("collisionExtent"), 3, Path, Values))
			{
				const int32 ErrorsBefore = Ctx.Errors.Num();
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					RangeCheck(Ctx, Values[Axis], FMantlePlaceLimits::MinWaterExtent, FMantlePlaceLimits::MaxWaterExtent,
						Index(Join(Path, TEXT("collisionExtent")), Axis));
				}
				if (Ctx.Errors.Num() == ErrorsBefore)
				{
					P.CollisionExtent = FVector(Values[0], Values[1], Values[2]);
				}
			}
		}
		TOptional<FVector2D> OceanExtent;
		ReadWaterExtent2(Ctx, Props, TEXT("oceanExtent"), Path, OceanExtent);
		P.OceanExtent = OceanExtent;
		if (Props->HasField(TEXT("centerOnZone")))
		{
			bool bCenter = false;
			ReadStrictOptionalBool(Ctx, Props, TEXT("centerOnZone"), Path, bCenter);
			P.CenterOnZone = bCenter;
		}
	}

	/** settings.water, the place's Water Zone: every key optional. */
	void ReadWaterZone(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Settings, const FString& Path, TOptional<FMantleWaterZone>& Out)
	{
		if (!Settings->HasField(TEXT("water")))
		{
			return;
		}
		const FString WaterPath = Join(Path, TEXT("water"));
		const TSharedPtr<FJsonObject>* Water = nullptr;
		if (!Settings->TryGetObjectField(TEXT("water"), Water))
		{
			Ctx.Fail(WaterPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Water, { TEXT("zoneExtent"), TEXT("zoneLocation"), TEXT("zoneYawDeg"), TEXT("textureResolution"), TEXT("farSea") },
			WaterPath);
		FMantleWaterZone Zone;
		TOptional<FVector2D> Extent;
		ReadWaterExtent2(Ctx, *Water, TEXT("zoneExtent"), WaterPath, Extent);
		if (Extent.IsSet())
		{
			Zone.ZoneExtent = Extent.GetValue();
		}
		if ((*Water)->HasField(TEXT("zoneLocation")))
		{
			ReadWaterVector(Ctx, *Water, TEXT("zoneLocation"), WaterPath, Zone.ZoneLocation);
		}
		ReadProbeNumber(Ctx, *Water, TEXT("zoneYawDeg"), WaterPath, -180.0, 180.0, Zone.ZoneYawDeg);
		// The water info texture: [x, y], each a whole number of pixels.
		if ((*Water)->HasField(TEXT("textureResolution")))
		{
			TArray<double> Size;
			if (ReadNumberArray(Ctx, *Water, TEXT("textureResolution"), 2, WaterPath, Size))
			{
				const FString SizePath = Join(WaterPath, TEXT("textureResolution"));
				FIntPoint Resolution = Zone.TextureResolution;
				const bool bX = ReadBoundedInt(Ctx, Size[0], FMantlePlaceLimits::MinWaterTextureResolution, FMantlePlaceLimits::MaxWaterTextureResolution,
					Index(SizePath, 0), Resolution.X);
				const bool bY = ReadBoundedInt(Ctx, Size[1], FMantlePlaceLimits::MinWaterTextureResolution, FMantlePlaceLimits::MaxWaterTextureResolution,
					Index(SizePath, 1), Resolution.Y);
				if (bX && bY)
				{
					Zone.TextureResolution = Resolution;
				}
			}
		}
		ReadStrictOptionalBool(Ctx, *Water, TEXT("farSea"), WaterPath, Zone.bFarSea);
		Out = Zone;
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

	/** An asset id as the schema's assetId says it: "ast_" and 4 to 40 lowercase letters, digits or an underscore. */
	bool IsAssetIdShape(const FString& Value)
	{
		if (Value.Len() < 8 || Value.Len() > 44 || !Value.StartsWith(TEXT("ast_"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		for (int32 At = 4; At < Value.Len(); ++At)
		{
			const TCHAR Character = Value[At];
			if (!((Character >= TEXT('a') && Character <= TEXT('z')) || (Character >= TEXT('0') && Character <= TEXT('9')) || Character == TEXT('_')))
			{
				return false;
			}
		}
		return true;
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

	/** A socket's name or kind: [A-Za-z0-9_], 1 to FMantlePlaceLimits::MaxMeshSocketNameLength characters. */
	bool IsSocketIdentifier(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > FMantlePlaceLimits::MaxMeshSocketNameLength)
		{
			return false;
		}
		for (const TCHAR Char : Value)
		{
			if (Char > 127 || !(FChar::IsAlnum(Char) || Char == TEXT('_')))
			{
				return false;
			}
		}
		return true;
	}

	/** A socket's required string key that must be an identifier (name, kind); the failure is at the key. */
	bool ReadSocketIdentifier(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Socket, const TCHAR* Key, const FString& Path, FString& Out)
	{
		if (!RequireString(Ctx, Socket, Key, Path, Out))
		{
			return false;
		}
		if (!IsSocketIdentifier(Out))
		{
			Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("'%s' must be 1 to %d letters, digits or underscores"), *Out, FMantlePlaceLimits::MaxMeshSocketNameLength));
			return false;
		}
		return true;
	}

	/**
	 * A socket's three-number array (position, rotation): finite numbers, and with Limit above zero each within it. Required
	 * here; the caller checks HasField first for an optional key.
	 */
	bool ReadSocketTriple(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Socket, const TCHAR* Key, const FString& Path, double Limit, double (&Out)[3])
	{
		const FString KeyPath = Join(Path, Key);
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Socket->TryGetArrayField(Key, Array))
		{
			Ctx.Fail(KeyPath, TEXT("required array of 3 numbers is missing or not an array"));
			return false;
		}
		if (Array->Num() != 3)
		{
			Ctx.Fail(KeyPath, FString::Printf(TEXT("expected 3 numbers, got %d"), Array->Num()));
			return false;
		}
		bool bOk = true;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const TSharedPtr<FJsonValue>& Item = (*Array)[Axis];
			if (!Item.IsValid() || Item->Type != EJson::Number || !FMath::IsFinite(Item->AsNumber()))
			{
				Ctx.Fail(Index(KeyPath, Axis), TEXT("expected a finite number"));
				bOk = false;
				continue;
			}
			Out[Axis] = Item->AsNumber();
			if (Limit > 0.0 && FMath::Abs(Out[Axis]) > Limit)
			{
				RangeCheck(Ctx, Out[Axis], -Limit, Limit, Index(KeyPath, Axis));
				bOk = false;
			}
		}
		return bOk;
	}

	/**
	 * A StaticMesh asset's sockets: at most FMantlePlaceLimits::MaxMeshSockets, names unique within the
	 * asset, each one's failures reported at its own key, as validate.py check_mesh_sockets and the backend do.
	 */
	void ReadMeshSockets(FParseContext& Ctx, const TSharedPtr<FJsonObject>& AssetObj, const FString& Path, TArray<FMantlePlaceSocket>& Out)
	{
		const FString SocketsPath = Join(Path, TEXT("sockets"));
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!AssetObj->TryGetArrayField(TEXT("sockets"), List))
		{
			Ctx.Fail(SocketsPath, TEXT("must be an array"));
			return;
		}
		if (List->Num() > FMantlePlaceLimits::MaxMeshSockets)
		{
			Ctx.Fail(SocketsPath, FString::Printf(TEXT("has %d sockets; an asset may have at most %d"), List->Num(), FMantlePlaceLimits::MaxMeshSockets));
		}
		TSet<FString> Names;
		for (int32 I = 0; I < List->Num(); ++I)
		{
			const FString SocketPath = Index(SocketsPath, I);
			const TSharedPtr<FJsonObject>* SocketObj = nullptr;
			if (!(*List)[I].IsValid() || !(*List)[I]->TryGetObject(SocketObj))
			{
				Ctx.Fail(SocketPath, TEXT("expected an object"));
				continue;
			}
			RequireNoUnknownKeys(Ctx, *SocketObj, { TEXT("name"), TEXT("kind"), TEXT("position"), TEXT("rotation"), TEXT("accepts") }, SocketPath);

			FMantlePlaceSocket Socket;
			if (ReadSocketIdentifier(Ctx, *SocketObj, TEXT("name"), SocketPath, Socket.Name))
			{
				bool bAlready = false;
				Names.Add(Socket.Name, &bAlready);
				if (bAlready)
				{
					Ctx.Fail(Join(SocketPath, TEXT("name")), FString::Printf(TEXT("'%s' names an earlier socket of this asset too"), *Socket.Name));
				}
			}
			ReadSocketIdentifier(Ctx, *SocketObj, TEXT("kind"), SocketPath, Socket.Kind);

			double Position[3] = { 0.0, 0.0, 0.0 };
			if (ReadSocketTriple(Ctx, *SocketObj, TEXT("position"), SocketPath, FMantlePlaceLimits::MaxMeshSocketPosition, Position))
			{
				Socket.Position = FVector(Position[0], Position[1], Position[2]);
			}
			// [pitch, yaw, roll] in degrees, as a transform's rotation is.
			if ((*SocketObj)->HasField(TEXT("rotation")))
			{
				double Rotation[3] = { 0.0, 0.0, 0.0 };
				if (ReadSocketTriple(Ctx, *SocketObj, TEXT("rotation"), SocketPath, 0.0, Rotation))
				{
					Socket.Rotation = FRotator(Rotation[0], Rotation[1], Rotation[2]);
				}
			}
			if ((*SocketObj)->HasField(TEXT("accepts")))
			{
				const FString AcceptsPath = Join(SocketPath, TEXT("accepts"));
				const TArray<TSharedPtr<FJsonValue>>* Accepts = nullptr;
				if (!(*SocketObj)->TryGetArrayField(TEXT("accepts"), Accepts))
				{
					Ctx.Fail(AcceptsPath, TEXT("must be an array"));
				}
				else
				{
					if (Accepts->Num() > FMantlePlaceLimits::MaxMeshSocketAccepts)
					{
						Ctx.Fail(AcceptsPath, FString::Printf(TEXT("has %d kinds; a socket accepts at most %d"), Accepts->Num(), FMantlePlaceLimits::MaxMeshSocketAccepts));
					}
					for (int32 K = 0; K < Accepts->Num(); ++K)
					{
						FString Accepted;
						if (!(*Accepts)[K].IsValid() || (*Accepts)[K]->Type != EJson::String || !(*Accepts)[K]->TryGetString(Accepted) || !IsSocketIdentifier(Accepted))
						{
							Ctx.Fail(Index(AcceptsPath, K), FString::Printf(TEXT("must be a socket kind: 1 to %d letters, digits or underscores"), FMantlePlaceLimits::MaxMeshSocketNameLength));
							continue;
						}
						Socket.Accepts.Add(MoveTemp(Accepted));
					}
				}
			}
			Out.Add(MoveTemp(Socket));
		}
	}

	// An entity's interactable block (the schema's interactable). Colors are linear RGB arrays like every other
	// color of the place; entity references are checked for existence once every entity is read (ParseFromString).

	bool IsInteractionPartId(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 32 || !FChar::IsAlpha(Value[0]) || Value[0] > 127)
		{
			return false;
		}
		for (const TCHAR Char : Value)
		{
			if (Char > 127 || !(FChar::IsAlnum(Char) || Char == TEXT('_')))
			{
				return false;
			}
		}
		return true;
	}

	void ReadInteractableDisplay(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantleInteractableDisplaySpec& Out)
	{
		RequireNoUnknownKeys(Ctx, Obj, { TEXT("style"), TEXT("title"), TEXT("description"), TEXT("accentColor") }, Path);
		if (const TSharedPtr<FJsonValue> Style = Obj->TryGetField(TEXT("style")))
		{
			const FString Name = Style->Type == EJson::String ? Style->AsString() : FString();
			if (Name == TEXT("default"))          { Out.Style = EMantleInteractablePromptStyle::Default; }
			else if (Name == TEXT("balanced"))    { Out.Style = EMantleInteractablePromptStyle::Balanced; }
			else if (Name == TEXT("informative")) { Out.Style = EMantleInteractablePromptStyle::Informative; }
			else
			{
				Ctx.Fail(Join(Path, TEXT("style")), TEXT("must be one of default, balanced, informative"));
			}
		}
		OptionalString(Obj, TEXT("title"), Out.Title);
		OptionalString(Obj, TEXT("description"), Out.Description);
		if (FMantlePlaceParser::CodePointLength(Out.Title) > 80)
		{
			Ctx.Fail(Join(Path, TEXT("title")), TEXT("is longer than 80 characters"));
		}
		if (FMantlePlaceParser::CodePointLength(Out.Description) > 200)
		{
			Ctx.Fail(Join(Path, TEXT("description")), TEXT("is longer than 200 characters"));
		}
		if (Obj->HasField(TEXT("accentColor")))
		{
			ReadColor(Ctx, Obj, TEXT("accentColor"), Path, Out.AccentColor);
		}
	}

	void ReadInteractableOptions(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const FString& Path,
		TArray<FMantleInteractableOptionSpec>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!Obj->HasField(Key))
		{
			return;
		}
		const FString ListPath = Join(Path, Key);
		if (!Obj->TryGetArrayField(Key, List))
		{
			Ctx.Fail(ListPath, TEXT("must be an array"));
			return;
		}
		if (List->Num() > FMantlePlaceLimits::MaxInteractableOptions)
		{
			Ctx.Fail(ListPath, FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxInteractableOptions));
			return;
		}
		bool bUsedPrimary = false;
		bool bUsedSecondary = false;
		for (int32 Number = 0; Number < List->Num(); ++Number)
		{
			const FString OptionPath = Index(ListPath, Number);
			const TSharedPtr<FJsonObject>* Option = nullptr;
			if (!(*List)[Number]->TryGetObject(Option))
			{
				Ctx.Fail(OptionPath, TEXT("must be an object"));
				continue;
			}
			RequireNoUnknownKeys(
				Ctx, *Option,
				{ TEXT("key"), TEXT("text"), TEXT("holdSeconds"), TEXT("pressCount"), TEXT("pressDrainPerSecond"),
				  TEXT("afterUse"), TEXT("cooldownSeconds") },
				OptionPath);

			FMantleInteractableOptionSpec Spec;
			if (const TSharedPtr<FJsonValue> KeyValue = (*Option)->TryGetField(TEXT("key")))
			{
				const FString Name = KeyValue->Type == EJson::String ? KeyValue->AsString() : FString();
				if (Name == TEXT("primary"))        { Spec.bSecondaryKey = false; }
				else if (Name == TEXT("secondary")) { Spec.bSecondaryKey = true; }
				else
				{
					Ctx.Fail(Join(OptionPath, TEXT("key")), TEXT("must be one of primary, secondary"));
				}
			}
			bool& bUsed = Spec.bSecondaryKey ? bUsedSecondary : bUsedPrimary;
			if (bUsed)
			{
				Ctx.Fail(Join(OptionPath, TEXT("key")), TEXT("is used by another option of this list; each option needs its own key"));
			}
			bUsed = true;

			OptionalString(*Option, TEXT("text"), Spec.Text);
			if (FMantlePlaceParser::CodePointLength(Spec.Text) > 80)
			{
				Ctx.Fail(Join(OptionPath, TEXT("text")), TEXT("is longer than 80 characters"));
			}
			if ((*Option)->HasField(TEXT("holdSeconds")) && RequireNumber(Ctx, *Option, TEXT("holdSeconds"), OptionPath, Spec.HoldSeconds))
			{
				RangeCheck(Ctx, Spec.HoldSeconds, 0.0, 30.0, Join(OptionPath, TEXT("holdSeconds")));
			}
			double Presses = 0.0;
			if ((*Option)->HasField(TEXT("pressCount")) && RequireNumber(Ctx, *Option, TEXT("pressCount"), OptionPath, Presses))
			{
				ReadBoundedInt(Ctx, Presses, 0, 100, Join(OptionPath, TEXT("pressCount")), Spec.PressCount);
			}
			if ((*Option)->HasField(TEXT("pressDrainPerSecond"))
				&& RequireNumber(Ctx, *Option, TEXT("pressDrainPerSecond"), OptionPath, Spec.PressDrainPerSecond))
			{
				RangeCheck(Ctx, Spec.PressDrainPerSecond, 0.0, 10.0, Join(OptionPath, TEXT("pressDrainPerSecond")));
			}
			if (const TSharedPtr<FJsonValue> AfterUse = (*Option)->TryGetField(TEXT("afterUse")))
			{
				const FString Name = AfterUse->Type == EJson::String ? AfterUse->AsString() : FString();
				if (Name == TEXT("none"))                     { Spec.AfterUse = EMantleInteractableAfterUse::None; }
				else if (Name == TEXT("disableUntilEnabled")) { Spec.AfterUse = EMantleInteractableAfterUse::DisableUntilEnabled; }
				else if (Name == TEXT("cooldown"))            { Spec.AfterUse = EMantleInteractableAfterUse::Cooldown; }
				else if (Name == TEXT("oneShot"))             { Spec.AfterUse = EMantleInteractableAfterUse::OneShot; }
				else
				{
					Ctx.Fail(Join(OptionPath, TEXT("afterUse")), TEXT("must be one of none, disableUntilEnabled, cooldown, oneShot"));
				}
			}
			if ((*Option)->HasField(TEXT("cooldownSeconds"))
				&& RequireNumber(Ctx, *Option, TEXT("cooldownSeconds"), OptionPath, Spec.CooldownSeconds))
			{
				RangeCheck(Ctx, Spec.CooldownSeconds, 0.0, 3600.0, Join(OptionPath, TEXT("cooldownSeconds")));
			}
			if (Spec.AfterUse == EMantleInteractableAfterUse::Cooldown && Spec.CooldownSeconds <= 0.0)
			{
				Ctx.Fail(Join(OptionPath, TEXT("cooldownSeconds")), TEXT("must be above 0 when afterUse is cooldown"));
			}
			Out.Add(MoveTemp(Spec));
		}
	}

	void ReadInteractableEntityId(FParseContext& Ctx, const FString& Value, const FString& Path)
	{
		// Same pattern as the schema's entityId.
		bool bOk = Value.StartsWith(TEXT("ent_")) && Value.Len() >= 5 && Value.Len() <= 44;
		for (int32 Position = 4; bOk && Position < Value.Len(); ++Position)
		{
			const TCHAR Char = Value[Position];
			bOk = (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('_');
		}
		if (!bOk)
		{
			Ctx.Fail(Path, FString::Printf(TEXT("'%s' is not a valid entity id"), *Value));
		}
	}

	void ReadInteractable(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Entity, const FString& Path, TOptional<FMantleInteractableSpec>& Out)
	{
		if (!Entity->HasField(TEXT("interactable")))
		{
			return;
		}
		const FString BlockPath = Join(Path, TEXT("interactable"));
		const TSharedPtr<FJsonObject>* Block = nullptr;
		if (!Entity->TryGetObjectField(TEXT("interactable"), Block))
		{
			Ctx.Fail(BlockPath, TEXT("must be an object"));
			return;
		}
		RequireNoUnknownKeys(Ctx, *Block, { TEXT("range"), TEXT("options"), TEXT("display"), TEXT("parts") }, BlockPath);

		FMantleInteractableSpec Spec;
		if ((*Block)->HasField(TEXT("range")) && RequireNumber(Ctx, *Block, TEXT("range"), BlockPath, Spec.Range))
		{
			RangeCheck(Ctx, Spec.Range, FMantlePlaceLimits::MinInteractableRange, FMantlePlaceLimits::MaxInteractableRange,
				Join(BlockPath, TEXT("range")));
		}
		ReadInteractableOptions(Ctx, *Block, TEXT("options"), BlockPath, Spec.Options);
		if ((*Block)->HasField(TEXT("display")))
		{
			const TSharedPtr<FJsonObject>* Display = nullptr;
			if ((*Block)->TryGetObjectField(TEXT("display"), Display))
			{
				ReadInteractableDisplay(Ctx, *Display, Join(BlockPath, TEXT("display")), Spec.Display);
			}
			else
			{
				Ctx.Fail(Join(BlockPath, TEXT("display")), TEXT("must be an object"));
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
		if ((*Block)->HasField(TEXT("parts")))
		{
			const FString PartsPath = Join(BlockPath, TEXT("parts"));
			if (!(*Block)->TryGetArrayField(TEXT("parts"), Parts))
			{
				Ctx.Fail(PartsPath, TEXT("must be an array"));
			}
			else if (Parts->Num() > FMantlePlaceLimits::MaxInteractableParts)
			{
				Ctx.Fail(PartsPath, FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxInteractableParts));
			}
			else
			{
				TSet<FString> PartIds;
				for (int32 Number = 0; Number < Parts->Num(); ++Number)
				{
					const FString PartPath = Index(PartsPath, Number);
					const TSharedPtr<FJsonObject>* Part = nullptr;
					if (!(*Parts)[Number]->TryGetObject(Part))
					{
						Ctx.Fail(PartPath, TEXT("must be an object"));
						continue;
					}
					RequireNoUnknownKeys(
						Ctx, *Part,
						{ TEXT("id"), TEXT("anchor"), TEXT("highlight"), TEXT("promptOffset"), TEXT("outline"), TEXT("outlineColor"),
						  TEXT("options"), TEXT("display"), TEXT("ignoreObstacles") },
						PartPath);

					FMantleInteractablePartSpec PartSpec;
					if (RequireString(Ctx, *Part, TEXT("id"), PartPath, PartSpec.Id))
					{
						if (!IsInteractionPartId(PartSpec.Id))
						{
							Ctx.Fail(Join(PartPath, TEXT("id")), FString::Printf(TEXT("'%s' is not a valid part id"), *PartSpec.Id));
						}
						else if (PartIds.Contains(PartSpec.Id))
						{
							Ctx.Fail(Join(PartPath, TEXT("id")), FString::Printf(TEXT("'%s' is another part's id; part ids are unique"), *PartSpec.Id));
						}
						PartIds.Add(PartSpec.Id);
					}
					if ((*Part)->HasField(TEXT("anchor")) && RequireString(Ctx, *Part, TEXT("anchor"), PartPath, PartSpec.AnchorEntity))
					{
						ReadInteractableEntityId(Ctx, PartSpec.AnchorEntity, Join(PartPath, TEXT("anchor")));
					}
					const TArray<TSharedPtr<FJsonValue>>* Highlight = nullptr;
					if ((*Part)->HasField(TEXT("highlight")))
					{
						const FString HighlightPath = Join(PartPath, TEXT("highlight"));
						if (!(*Part)->TryGetArrayField(TEXT("highlight"), Highlight))
						{
							Ctx.Fail(HighlightPath, TEXT("must be an array"));
						}
						else if (Highlight->Num() > FMantlePlaceLimits::MaxInteractableHighlights)
						{
							Ctx.Fail(HighlightPath, FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxInteractableHighlights));
						}
						else
						{
							for (int32 H = 0; H < Highlight->Num(); ++H)
							{
								FString Target;
								if ((*Highlight)[H]->Type == EJson::String && (*Highlight)[H]->TryGetString(Target))
								{
									ReadInteractableEntityId(Ctx, Target, Index(HighlightPath, H));
									PartSpec.HighlightEntities.Add(Target);
								}
								else
								{
									Ctx.Fail(Index(HighlightPath, H), TEXT("must be an entity id"));
								}
							}
						}
					}
					if ((*Part)->HasField(TEXT("promptOffset")))
					{
						TArray<double> Offset;
						if (ReadNumberArray(Ctx, *Part, TEXT("promptOffset"), 3, PartPath, Offset))
						{
							PartSpec.PromptOffset = FVector(Offset[0], Offset[1], Offset[2]);
						}
					}
					ReadStrictOptionalBool(Ctx, *Part, TEXT("outline"), PartPath, PartSpec.bOutline);
					ReadStrictOptionalBool(Ctx, *Part, TEXT("ignoreObstacles"), PartPath, PartSpec.bIgnoreObstacles);
					if ((*Part)->HasField(TEXT("outlineColor")))
					{
						PartSpec.bHasOutlineColor = ReadColor(Ctx, *Part, TEXT("outlineColor"), PartPath, PartSpec.OutlineColor);
					}
					ReadInteractableOptions(Ctx, *Part, TEXT("options"), PartPath, PartSpec.Options);
					if ((*Part)->HasField(TEXT("display")))
					{
						const TSharedPtr<FJsonObject>* Display = nullptr;
						if ((*Part)->TryGetObjectField(TEXT("display"), Display))
						{
							PartSpec.bHasDisplay = true;
							ReadInteractableDisplay(Ctx, *Display, Join(PartPath, TEXT("display")), PartSpec.Display);
						}
						else
						{
							Ctx.Fail(Join(PartPath, TEXT("display")), TEXT("must be an object"));
						}
					}
					Spec.Parts.Add(MoveTemp(PartSpec));
				}
			}
		}
		Out = MoveTemp(Spec);
	}

	void ParseEntityProps(
		FParseContext& Ctx,
		const TSharedPtr<FJsonObject>& Props,
		EMantleEntityType Type,
		const FString& Path,
		FMantleEntity& Entity)
	{
		switch (Type)
		{
		case EMantleEntityType::StaticMesh:
		{
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("mesh"), TEXT("materials"), TEXT("collision"), TEXT("castShadow"), TEXT("physics"), TEXT("surface"), TEXT("drawDistance"), TEXT("visible"), TEXT("blocksVisibility") },
				Path);
			FMantleStaticMeshProps P;
			ReadMeshProps(Ctx, Props, Path, P);
			ReadPhysicsProps(Ctx, Props, Path, P.Physics);
			// A physics prop is always drawn (validate.py and the backend report it at the same path).
			if (!P.bVisible && Props->HasField(TEXT("physics")) && P.Collision != EMantleCollision::None)
			{
				Ctx.Fail(Join(Path, TEXT("visible")), TEXT("false is not allowed beside a physics block; a physics prop is always drawn"));
			}
			// A physics body's surface is its physics.material, so the two together are refused
			// (validate.py and the backend report it at the same path).
			if (Props->HasField(TEXT("physics")) && Props->HasField(TEXT("surface")))
			{
				Ctx.Fail(Join(Path, TEXT("surface")),
					TEXT("is not allowed beside a physics block; a physics entity takes its surface from physics.material"));
			}
			else
			{
				ReadSurface(Ctx, Props, Path, P.Surface);
			}
			Entity.Props.Set<FMantleStaticMeshProps>(P);
			break;
		}

		case EMantleEntityType::InstancedMesh:
		{
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("mesh"), TEXT("materials"), TEXT("collision"), TEXT("castShadow"), TEXT("surface"), TEXT("drawDistance"), TEXT("visible"), TEXT("blocksVisibility"), TEXT("instances") },
				Path);
			FMantleInstancedMeshProps P;
			ReadMeshProps(Ctx, Props, Path, P.Mesh);
			ReadSurface(Ctx, Props, Path, P.Mesh.Surface);
			ReadInstances(Ctx, Props, Path, P.Instances);
			Entity.Props.Set<FMantleInstancedMeshProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::Group:
		case EMantleEntityType::PlayerStart:
		{
			RequireNoUnknownKeys(Ctx, Props, {}, Path);
			Entity.Props.Set<FMantleEmptyProps>(FMantleEmptyProps{});
			break;
		}

		case EMantleEntityType::PointLight:
		{
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("intensity"), TEXT("intensityUnits"), TEXT("color"), TEXT("radius"), TEXT("castShadow"),
				  TEXT("useTemperature"), TEXT("temperature"), TEXT("sourceRadius"), TEXT("softSourceRadius"), TEXT("sourceLength") },
				Path);
			FMantlePointLightProps P;
			if (RequireNumber(Ctx, Props, TEXT("intensity"), Path, P.Intensity))
			{
				RangeCheck(Ctx, P.Intensity, 0.0, FMantlePlaceLimits::MaxLocalLightIntensity, Join(Path, TEXT("intensity")));
			}
			ReadLightUnits(Ctx, Props, Path, P.IntensityUnits);
			ReadColor(Ctx, Props, TEXT("color"), Path, P.Color);
			if (RequireNumber(Ctx, Props, TEXT("radius"), Path, P.Radius))
			{
				RequirePositive(Ctx, P.Radius, Join(Path, TEXT("radius")));
			}
			OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);
			ReadLightTemperature(Ctx, Props, Path, P.bUseTemperature, P.Temperature);
			ReadLightSourceShape(Ctx, Props, Path, P.Source);
			Entity.Props.Set<FMantlePointLightProps>(P);
			break;
		}

		case EMantleEntityType::SpotLight:
		{
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("intensity"), TEXT("intensityUnits"), TEXT("color"), TEXT("radius"), TEXT("innerCone"),
				  TEXT("outerCone"), TEXT("castShadow"), TEXT("useTemperature"), TEXT("temperature"), TEXT("sourceRadius"),
				  TEXT("softSourceRadius"), TEXT("sourceLength") },
				Path);
			FMantleSpotLightProps P;
			if (RequireNumber(Ctx, Props, TEXT("intensity"), Path, P.Intensity))
			{
				RangeCheck(Ctx, P.Intensity, 0.0, FMantlePlaceLimits::MaxLocalLightIntensity, Join(Path, TEXT("intensity")));
			}
			ReadLightUnits(Ctx, Props, Path, P.IntensityUnits);
			ReadColor(Ctx, Props, TEXT("color"), Path, P.Color);
			if (RequireNumber(Ctx, Props, TEXT("radius"), Path, P.Radius))
			{
				RequirePositive(Ctx, P.Radius, Join(Path, TEXT("radius")));
			}
			if (RequireNumber(Ctx, Props, TEXT("innerCone"), Path, P.InnerCone))
			{
				RangeCheck(Ctx, P.InnerCone, 0.0, FMantlePlaceLimits::MaxSpotConeDegrees, Join(Path, TEXT("innerCone")));
			}
			if (RequireNumber(Ctx, Props, TEXT("outerCone"), Path, P.OuterCone))
			{
				RangeCheck(Ctx, P.OuterCone, 0.0, FMantlePlaceLimits::MaxSpotConeDegrees, Join(Path, TEXT("outerCone")));
			}
			OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);
			ReadLightTemperature(Ctx, Props, Path, P.bUseTemperature, P.Temperature);
			ReadLightSourceShape(Ctx, Props, Path, P.Source);
			Entity.Props.Set<FMantleSpotLightProps>(P);
			break;
		}

		case EMantleEntityType::RectLight:
		{
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("intensity"), TEXT("intensityUnits"), TEXT("color"), TEXT("radius"), TEXT("sourceWidth"),
				  TEXT("sourceHeight"), TEXT("barnDoorAngle"), TEXT("barnDoorLength"), TEXT("useTemperature"),
				  TEXT("temperature"), TEXT("castShadow") },
				Path);
			FMantleRectLightProps P;
			if (RequireNumber(Ctx, Props, TEXT("intensity"), Path, P.Intensity))
			{
				RangeCheck(Ctx, P.Intensity, 0.0, FMantlePlaceLimits::MaxLocalLightIntensity, Join(Path, TEXT("intensity")));
			}
			ReadLightUnits(Ctx, Props, Path, P.IntensityUnits);
			ReadColor(Ctx, Props, TEXT("color"), Path, P.Color);
			if (RequireNumber(Ctx, Props, TEXT("radius"), Path, P.Radius))
			{
				RequirePositive(Ctx, P.Radius, Join(Path, TEXT("radius")));
			}
			ReadOptionalRange(Ctx, Props, TEXT("sourceWidth"), Path, 0.0, FMantlePlaceLimits::MaxRectLightSourceSize, P.SourceWidth);
			ReadOptionalRange(Ctx, Props, TEXT("sourceHeight"), Path, 0.0, FMantlePlaceLimits::MaxRectLightSourceSize, P.SourceHeight);
			ReadOptionalRange(Ctx, Props, TEXT("barnDoorAngle"), Path, 0.0, FMantlePlaceLimits::MaxRectLightBarnDoorAngle, P.BarnDoorAngle);
			ReadOptionalRange(Ctx, Props, TEXT("barnDoorLength"), Path, 0.0, FMantlePlaceLimits::MaxRectLightBarnDoorLength, P.BarnDoorLength);
			ReadLightTemperature(Ctx, Props, Path, P.bUseTemperature, P.Temperature);
			OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);
			Entity.Props.Set<FMantleRectLightProps>(P);
			break;
		}

		case EMantleEntityType::Decal:
		{
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("baseColor"), TEXT("normal"), TEXT("size"), TEXT("opacity"), TEXT("sortOrder"), TEXT("fadeScreenSize") },
				Path);
			FMantleDecalProps P;
			// An empty id could only fail later, at build, on every player's machine.
			if (RequireString(Ctx, Props, TEXT("baseColor"), Path, P.BaseColor) && P.BaseColor.IsEmpty())
			{
				Ctx.Fail(Join(Path, TEXT("baseColor")), TEXT("names no texture"));
			}
			if (Props->HasField(TEXT("normal")) && (!Props->TryGetStringField(TEXT("normal"), P.Normal) || P.Normal.IsEmpty()))
			{
				Ctx.Fail(Join(Path, TEXT("normal")), TEXT("must name a texture"));
			}
			TArray<double> Size;
			if (ReadNumberArray(Ctx, Props, TEXT("size"), 3, Path, Size))
			{
				for (int32 i = 0; i < 3; ++i)
				{
					if (Size[i] <= 0.0)
					{
						Ctx.Fail(Index(Join(Path, TEXT("size")), i), FString::Printf(TEXT("%g must be greater than zero"), Size[i]));
					}
					else if (!(Size[i] <= FMantlePlaceLimits::MaxVolumeExtent))
					{
						Ctx.Fail(Index(Join(Path, TEXT("size")), i), FString::Printf(TEXT("%g is larger than %g"), Size[i], FMantlePlaceLimits::MaxVolumeExtent));
					}
				}
				P.Size = FVector(Size[0], Size[1], Size[2]);
			}
			ReadOptionalRange(Ctx, Props, TEXT("opacity"), Path, 0.0, 1.0, P.Opacity);
			double SortOrder = 0.0;
			if (Props->HasField(TEXT("sortOrder")) && RequireNumber(Ctx, Props, TEXT("sortOrder"), Path, SortOrder))
			{
				ReadBoundedInt(Ctx, SortOrder, -FMantlePlaceLimits::MaxDecalSortOrder, FMantlePlaceLimits::MaxDecalSortOrder,
					Join(Path, TEXT("sortOrder")), P.SortOrder);
			}
			ReadOptionalRange(Ctx, Props, TEXT("fadeScreenSize"), Path, 0.0, 1.0, P.FadeScreenSize);
			Entity.Props.Set<FMantleDecalProps>(P);
			break;
		}

		case EMantleEntityType::DirectionalLight:
		{
			RequireNoUnknownKeys(Ctx, Props, { TEXT("intensity"), TEXT("color"), TEXT("castShadow") }, Path);
			FMantleDirectionalLightProps P;
			if (RequireNumber(Ctx, Props, TEXT("intensity"), Path, P.Intensity))
			{
				RangeCheck(Ctx, P.Intensity, 0.0, FMantlePlaceLimits::MaxDirectionalLightIntensity, Join(Path, TEXT("intensity")));
			}
			ReadColor(Ctx, Props, TEXT("color"), Path, P.Color);
			OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);
			Entity.Props.Set<FMantleDirectionalLightProps>(P);
			break;
		}

		case EMantleEntityType::TriggerVolume:
		{
			RequireNoUnknownKeys(Ctx, Props, { TEXT("shape"), TEXT("extent") }, Path);
			FMantleTriggerVolumeProps P;
			FString Shape;
			if (RequireString(Ctx, Props, TEXT("shape"), Path, Shape) && !MantleParseTriggerShape(Shape, P.Shape))
			{
				Ctx.Fail(Join(Path, TEXT("shape")), FString::Printf(TEXT("'%s' is not a valid trigger shape"), *Shape));
			}
			TArray<double> Extent;
			if (ReadNumberArray(Ctx, Props, TEXT("extent"), 3, Path, Extent))
			{
				for (int32 i = 0; i < 3; ++i)
				{
					if (Extent[i] <= 0.0)
					{
						Ctx.Fail(
							Index(Join(Path, TEXT("extent")), i),
							FString::Printf(TEXT("%g must be greater than zero"), Extent[i]));
					}
					else if (!(Extent[i] <= FMantlePlaceLimits::MaxVolumeExtent))
					{
						Ctx.Fail(
							Index(Join(Path, TEXT("extent")), i),
							FString::Printf(TEXT("%g is larger than %g"), Extent[i], FMantlePlaceLimits::MaxVolumeExtent));
					}
				}
				P.Extent = FVector(Extent[0], Extent[1], Extent[2]);
				// A sphere has one radius and the builder reads X alone, so unequal extents would
				// silently become a different sphere.
				if (P.Shape == EMantleTriggerShape::Sphere && (Extent[0] != Extent[1] || Extent[0] != Extent[2]))
				{
					Ctx.Fail(
						Join(Path, TEXT("extent")),
						FString::Printf(TEXT("a sphere trigger has one radius; its extents (%g, %g, %g) must all be equal"),
							Extent[0], Extent[1], Extent[2]));
				}
			}
			Entity.Props.Set<FMantleTriggerVolumeProps>(P);
			break;
		}

		case EMantleEntityType::SoundEmitter:
		{
			RequireNoUnknownKeys(Ctx, Props, { TEXT("sound"), TEXT("volume"), TEXT("radius"), TEXT("looping"), TEXT("autoplay") }, Path);
			FMantleSoundEmitterProps P;
			// An empty id could only fail later, at build, on every player's machine.
			if (RequireString(Ctx, Props, TEXT("sound"), Path, P.Sound) && P.Sound.IsEmpty())
			{
				Ctx.Fail(Join(Path, TEXT("sound")), TEXT("names no sound"));
			}
			OptionalNumber(Props, TEXT("volume"), P.Volume);
			RangeCheck(Ctx, P.Volume, 0.0, 1.0, Join(Path, TEXT("volume")));
			// Optional; absent means MANTLE_DEFAULT_SOUND_RADIUS, present must be positive.
			if (Props->HasField(TEXT("radius")) && RequireNumber(Ctx, Props, TEXT("radius"), Path, P.Radius))
			{
				RequirePositive(Ctx, P.Radius, Join(Path, TEXT("radius")));
			}
			OptionalBool(Props, TEXT("looping"), P.bLooping);
			// Absent is true, so every place written before the key builds as it always did.
			OptionalBool(Props, TEXT("autoplay"), P.bAutoplay);
			Entity.Props.Set<FMantleSoundEmitterProps>(P);
			break;
		}

		case EMantleEntityType::CrowdSpawner:
		{
			FMantleCrowdSpawnerProps P;
			ParseCrowdSpawner(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleCrowdSpawnerProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::SkeletalMesh:
		{
			// An uploaded skeletal mesh, its material slots and an optional clip on its skeleton.
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("mesh"), TEXT("materials"), TEXT("castShadow"), TEXT("clip"), TEXT("loop"), TEXT("playRate"), TEXT("startOffset") },
				Path);
			FMantleSkeletalMeshProps P;
			if (RequireString(Ctx, Props, TEXT("mesh"), Path, P.Mesh) && P.Mesh.IsEmpty())
			{
				Ctx.Fail(Join(Path, TEXT("mesh")), TEXT("names no mesh"));
			}
			ReadMaterialSlots(Ctx, Props, Path, P.Materials);
			if (P.Materials.Num() > FMantlePlaceLimits::MaxMaterialSlots)
			{
				Ctx.Fail(Join(Path, TEXT("materials")), FString::Printf(TEXT("has more than %d entries"), FMantlePlaceLimits::MaxMaterialSlots));
			}
			OptionalBool(Props, TEXT("castShadow"), P.bCastShadow);
			if (Props->HasField(TEXT("clip")) && RequireString(Ctx, Props, TEXT("clip"), Path, P.Clip) && P.Clip.IsEmpty())
			{
				Ctx.Fail(Join(Path, TEXT("clip")), TEXT("names no clip; leave clip out for none"));
			}
			OptionalBool(Props, TEXT("loop"), P.bLoop);
			if (Props->HasField(TEXT("playRate")) && RequireNumber(Ctx, Props, TEXT("playRate"), Path, P.PlayRate))
			{
				RangeCheck(Ctx, P.PlayRate, 0.0, FMantlePlaceLimits::MaxClipPlayRate, Join(Path, TEXT("playRate")));
			}
			if (Props->HasField(TEXT("startOffset")) && RequireNumber(Ctx, Props, TEXT("startOffset"), Path, P.StartOffset))
			{
				RangeCheck(Ctx, P.StartOffset, 0.0, FMantlePlaceLimits::MaxClipStartOffsetSeconds, Join(Path, TEXT("startOffset")));
			}
			Entity.Props.Set<FMantleSkeletalMeshProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::Terrain:
		{
			FMantleTerrainProps P;
			ParseTerrain(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleTerrainProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::VoxelWorld:
		{
			FMantleVoxelWorldProps P;
			ParseVoxelWorld(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleVoxelWorldProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::VehicleSpawn:
		{
			// A creator vehicle parked here: the name of a vehicle in the place's storage.
			// Never a raw uploaded asset id: that would skip the library's and storage's authorization,
			// so "vehicle" stays a known key only to refuse it in plain words.
			RequireNoUnknownKeys(Ctx, Props, { TEXT("vehicle"), TEXT("storageItem"), TEXT("respawnSeconds"), TEXT("abandonedSeconds"),
				TEXT("abandonedDistance"), TEXT("enabled"), TEXT("livery") }, Path);
			FMantleVehicleSpawnProps P;
			const bool bHasStorageItem = Props->HasField(TEXT("storageItem"));
			if (Props->HasField(TEXT("vehicle")) && Ctx.bAcceptDraftVehicleIds)
			{
				// An offline preview (Test Locally) runs the level's own converted vehicle from its bundle; publishing stores it and
				// rewrites the spawn to a storageItem. Every other load is strict (the branch below).
				if (bHasStorageItem)
				{
					Ctx.Fail(Path, TEXT("has both vehicle and storageItem; name an uploaded vehicle or a stored one, not both"));
				}
				if (RequireString(Ctx, Props, TEXT("vehicle"), Path, P.Vehicle) && !FMantlePlaceAssets::IsUploadedId(P.Vehicle))
				{
					Ctx.Fail(Join(Path, TEXT("vehicle")), TEXT("must be an uploaded vehicle's id (ast_u and 32 lowercase hex digits)"));
				}
			}
			else if (Props->HasField(TEXT("vehicle")))
			{
				Ctx.Fail(Join(Path, TEXT("vehicle")), TEXT("is not allowed: a vehicle spawn parks a vehicle from the place's storage. Publish the vehicle to the library, add it to the place's storage, and set the spawn's storageItem to its name"));
			}
			else if (!bHasStorageItem)
			{
				Ctx.Fail(Join(Path, TEXT("storageItem")), TEXT("is required: a vehicle spawn parks a vehicle from the place's storage. Publish the vehicle to the library, add it to the place's storage, and set storageItem to its name"));
			}
			if (bHasStorageItem && RequireString(Ctx, Props, TEXT("storageItem"), Path, P.StorageItem)
				&& !FMantlePlaceLimits::IsStorageName(P.StorageItem))
			{
				Ctx.Fail(Join(Path, TEXT("storageItem")), TEXT("must be the name of one of the place's storage entries (a letter followed by up to 63 letters, digits or '_')"));
			}
			if (Props->HasField(TEXT("respawnSeconds")) && RequireNumber(Ctx, Props, TEXT("respawnSeconds"), Path, P.RespawnSeconds))
			{
				RangeCheck(Ctx, P.RespawnSeconds, 0.0, FMantlePlaceLimits::MaxVehicleRespawnSeconds, Join(Path, TEXT("respawnSeconds")));
			}
			if (Props->HasField(TEXT("abandonedSeconds")) && RequireNumber(Ctx, Props, TEXT("abandonedSeconds"), Path, P.AbandonedSeconds))
			{
				RangeCheck(Ctx, P.AbandonedSeconds, 0.0, FMantlePlaceLimits::MaxVehicleAbandonedSeconds, Join(Path, TEXT("abandonedSeconds")));
			}
			if (Props->HasField(TEXT("abandonedDistance")) && RequireNumber(Ctx, Props, TEXT("abandonedDistance"), Path, P.AbandonedDistance))
			{
				RangeCheck(Ctx, P.AbandonedDistance, 0.0, FMantlePlaceLimits::MaxVehicleAbandonedDistance, Join(Path, TEXT("abandonedDistance")));
			}
			OptionalBool(Props, TEXT("enabled"), P.bEnabled);
			// An index into the vehicle's liveries, -1 its default.
			double Livery = -1.0;
			if (Props->HasField(TEXT("livery")) && RequireNumber(Ctx, Props, TEXT("livery"), Path, Livery))
			{
				ReadBoundedInt(Ctx, Livery, -1, FMantlePlaceLimits::MaxVehicleLiveryIndex, Join(Path, TEXT("livery")), P.Livery);
			}
			Entity.Props.Set<FMantleVehicleSpawnProps>(P);
			break;
		}

		case EMantleEntityType::WeaponSpawn:
		{
			// A creator weapon waiting here: an uploaded Weapon asset or the name of a stored weapon. Exactly one.
			RequireNoUnknownKeys(Ctx, Props, { TEXT("weapon"), TEXT("storageItem"), TEXT("respawnSeconds"), TEXT("enabled") }, Path);
			FMantleWeaponSpawnProps P;
			const bool bHasWeapon = Props->HasField(TEXT("weapon"));
			const bool bHasStorageItem = Props->HasField(TEXT("storageItem"));
			if (bHasWeapon && bHasStorageItem)
			{
				Ctx.Fail(Path, TEXT("has both weapon and storageItem; name an uploaded weapon or a stored one, not both"));
			}
			else if (!bHasWeapon && !bHasStorageItem)
			{
				Ctx.Fail(Join(Path, TEXT("weapon")), TEXT("needs exactly one of weapon and storageItem; it has neither"));
			}
			if (bHasWeapon && RequireString(Ctx, Props, TEXT("weapon"), Path, P.Weapon) && !FMantlePlaceAssets::IsUploadedId(P.Weapon))
			{
				Ctx.Fail(Join(Path, TEXT("weapon")), TEXT("must be an uploaded weapon's id (ast_u and 32 lowercase hex digits)"));
			}
			if (bHasStorageItem && RequireString(Ctx, Props, TEXT("storageItem"), Path, P.StorageItem)
				&& !FMantlePlaceLimits::IsStorageName(P.StorageItem))
			{
				Ctx.Fail(Join(Path, TEXT("storageItem")), TEXT("must be the name of one of the place's storage entries (a letter followed by up to 63 letters, digits or '_')"));
			}
			if (Props->HasField(TEXT("respawnSeconds")) && RequireNumber(Ctx, Props, TEXT("respawnSeconds"), Path, P.RespawnSeconds))
			{
				RangeCheck(Ctx, P.RespawnSeconds, 0.0, FMantlePlaceLimits::MaxWeaponRespawnSeconds, Join(Path, TEXT("respawnSeconds")));
			}
			OptionalBool(Props, TEXT("enabled"), P.bEnabled);
			Entity.Props.Set<FMantleWeaponSpawnProps>(P);
			break;
		}

		case EMantleEntityType::ItemSpawn:
		{
			// An item waiting here: its id, how many, how soon it comes back, an optional model, and whether it is on.
			RequireNoUnknownKeys(Ctx, Props, { TEXT("item"), TEXT("count"), TEXT("respawnSeconds"), TEXT("model"), TEXT("enabled") }, Path);
			FMantleItemSpawnProps P;
			if (RequireString(Ctx, Props, TEXT("item"), Path, P.Item) && !FMantlePlaceLimits::IsWorldItemId(P.Item))
			{
				Ctx.Fail(Join(Path, TEXT("item")), TEXT("must be an item id: lowercase letters, digits and '_' (not first), 1 to 48 characters"));
			}
			double Count = 1.0;
			if (Props->HasField(TEXT("count")) && RequireNumber(Ctx, Props, TEXT("count"), Path, Count))
			{
				ReadBoundedInt(Ctx, Count, 1, FMantlePlaceLimits::MaxItemSpawnCount, Join(Path, TEXT("count")), P.Count);
			}
			if (Props->HasField(TEXT("respawnSeconds")) && RequireNumber(Ctx, Props, TEXT("respawnSeconds"), Path, P.RespawnSeconds))
			{
				RangeCheck(Ctx, P.RespawnSeconds, FMantlePlaceLimits::MinItemSpawnRespawnSeconds, FMantlePlaceLimits::MaxItemSpawnRespawnSeconds, Join(Path, TEXT("respawnSeconds")));
			}
			if (Props->HasField(TEXT("model")) && RequireString(Ctx, Props, TEXT("model"), Path, P.Model))
			{
				if (!IsAssetIdShape(P.Model))
				{
					Ctx.Fail(Join(Path, TEXT("model")), TEXT("must be an asset id (ast_ and 4 to 40 lowercase letters, digits or '_')"));
				}
			}
			OptionalBool(Props, TEXT("enabled"), P.bEnabled);
			Entity.Props.Set<FMantleItemSpawnProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::ScriptPoint:
		{
			// An anchor for a stored script package: the storage name it belongs to, up to 16 text parameters
			// the package's scripts read as attributes, and whether it is on.
			RequireNoUnknownKeys(Ctx, Props, { TEXT("storageItem"), TEXT("parameters"), TEXT("enabled") }, Path);
			FMantleScriptPointProps P;
			if (RequireString(Ctx, Props, TEXT("storageItem"), Path, P.StorageItem) && !FMantlePlaceLimits::IsStorageName(P.StorageItem))
			{
				Ctx.Fail(Join(Path, TEXT("storageItem")), TEXT("must be the name of one of the place's storage entries (a letter followed by up to 63 letters, digits or '_')"));
			}
			if (Props->HasField(TEXT("parameters")))
			{
				const FString ParametersPath = Join(Path, TEXT("parameters"));
				const TSharedPtr<FJsonObject>* Parameters = nullptr;
				if (!Props->TryGetObjectField(TEXT("parameters"), Parameters) || !Parameters || !Parameters->IsValid())
				{
					Ctx.Fail(ParametersPath, TEXT("must be an object of text values"));
				}
				else
				{
					if ((*Parameters)->Values.Num() > FMantlePlaceLimits::MaxScriptPointParameters)
					{
						Ctx.Fail(ParametersPath, FString::Printf(TEXT("has %d parameters; a Script Point holds at most %d"),
							(*Parameters)->Values.Num(), FMantlePlaceLimits::MaxScriptPointParameters));
					}
					for (const auto& Pair : (*Parameters)->Values)
					{
						// UE 5.8 keys FJsonObject::Values by TSharedString, not FString.
						const FString Key(Pair.Key.ToView());
						const FString KeyPath = Join(ParametersPath, Key);
						if (!FMantlePlaceLimits::IsScriptPointParameterName(Key))
						{
							Ctx.Fail(KeyPath, TEXT("must be a letter followed by up to 31 letters, digits or '_'"));
							continue;
						}
						FString Value;
						if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::String || !Pair.Value->TryGetString(Value))
						{
							Ctx.Fail(KeyPath, TEXT("must be a string"));
							continue;
						}
						if (FMantlePlaceParser::CodePointLength(Value) > FMantlePlaceLimits::MaxScriptPointParameterValueLength)
						{
							Ctx.Fail(KeyPath, FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxScriptPointParameterValueLength));
							continue;
						}
						FMantleScriptPointParameter& Parameter = P.Parameters.AddDefaulted_GetRef();
						Parameter.Name = Key;
						Parameter.Value = MoveTemp(Value);
					}
					P.Parameters.Sort([](const FMantleScriptPointParameter& A, const FMantleScriptPointParameter& B)
					{
						return A.Name.Compare(B.Name, ESearchCase::CaseSensitive) < 0;
					});
				}
			}
			OptionalBool(Props, TEXT("enabled"), P.bEnabled);
			Entity.Props.Set<FMantleScriptPointProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::Effect:
		{
			// A built-in particle effect. Every key but the archetype is optional: one left out
			// takes the archetype's own look, so the look is filled once the archetype is known.
			RequireNoUnknownKeys(
				Ctx, Props,
				{ TEXT("archetype"), TEXT("color"), TEXT("size"), TEXT("rate"), TEXT("speed"), TEXT("lifetime"), TEXT("autoplay"), TEXT("loop"),
				  TEXT("texture"), TEXT("blend"), TEXT("colorEnd"), TEXT("alpha"), TEXT("alphaEnd"), TEXT("fadeIn"), TEXT("sizeMin"),
				  TEXT("sizeMax"), TEXT("sizeEndScale"), TEXT("lifetimeMin"), TEXT("lifetimeMax"), TEXT("velocityMin"), TEXT("velocityMax"),
				  TEXT("acceleration"), TEXT("shape"), TEXT("maxParticles"), TEXT("subImages"), TEXT("subImageMode") },
				Path);
			FMantleEffectProps P;
			FString Archetype;
			bool bKnownArchetype = false;
			if (RequireString(Ctx, Props, TEXT("archetype"), Path, Archetype))
			{
				bKnownArchetype = FMantleEffects::ParseArchetype(Archetype, P.Archetype);
				if (!bKnownArchetype)
				{
					Ctx.Fail(Join(Path, TEXT("archetype")),
						FString::Printf(TEXT("'%s' is not a built-in effect (%s)"), *Archetype, *FMantleEffects::ArchetypeList()));
				}
			}
			P.Look = FMantleEffects::DefaultLook(P.Archetype);
			if (Props->HasField(TEXT("color")))
			{
				ReadColor(Ctx, Props, TEXT("color"), Path, P.Look.Color);
			}
			ReadOptionalRange(Ctx, Props, TEXT("size"), Path, FMantlePlaceLimits::MinEffectSize, FMantlePlaceLimits::MaxEffectSize, P.Look.Size);
			ReadOptionalRange(Ctx, Props, TEXT("rate"), Path, 0.0, FMantlePlaceLimits::MaxEffectRate, P.Look.Rate);
			ReadOptionalRange(Ctx, Props, TEXT("speed"), Path, 0.0, FMantlePlaceLimits::MaxEffectSpeed, P.Look.Speed);
			ReadOptionalRange(Ctx, Props, TEXT("lifetime"), Path, FMantlePlaceLimits::MinEffectLifetime, FMantlePlaceLimits::MaxEffectLifetime,
				P.Look.Lifetime);
			ReadStrictOptionalBool(Ctx, Props, TEXT("autoplay"), Path, P.bAutoplay);
			ReadStrictOptionalBool(Ctx, Props, TEXT("loop"), Path, P.bLoop);
			if (bKnownArchetype)
			{
				ParseEffectSprites(Ctx, Props, Path, P.Archetype == EMantleEffectArchetype::Sprites, P);
			}
			Entity.Props.Set<FMantleEffectProps>(P);
			break;
		}

		case EMantleEntityType::Constraint:
		{
			FMantleConstraintProps P;
			ParseConstraint(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleConstraintProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::Scatter:
		{
			// A seeded field of instanced meshes, generated on each client from these numbers.
			FMantleScatterParams P;
			ParseScatter(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleScatterParams>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::ReflectionProbe:
		{
			// A runtime-captured box or sphere, built on each client once the place stands.
			FMantleReflectionProbeProps P;
			ParseReflectionProbe(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleReflectionProbeProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::Text:
		{
			// World text, drawn on each client in Mantle's built-in font.
			FMantleTextProps P;
			ParseText(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleTextProps>(MoveTemp(P));
			break;
		}

		case EMantleEntityType::WaterBody:
		{
			// A Water plugin body, built on each client once the place stands.
			FMantleWaterBodyProps P;
			ParseWaterBody(Ctx, Props, Path, P);
			Entity.Props.Set<FMantleWaterBodyProps>(MoveTemp(P));
			break;
		}
		}
	}

	void ParseEntity(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Obj, const FString& Path, FMantlePlace& Place)
	{
		RequireNoUnknownKeys(
			Ctx, Obj,
			{ TEXT("id"), TEXT("type"), TEXT("name"), TEXT("parent"), TEXT("transform"),
			  TEXT("properties"), TEXT("tags"), TEXT("dynamic"), TEXT("interactable") },
			Path);

		FMantleEntity Entity;
		RequireString(Ctx, Obj, TEXT("id"), Path, Entity.Id);

		FString TypeStr;
		if (!RequireString(Ctx, Obj, TEXT("type"), Path, TypeStr))
		{
			return;
		}
		if (!MantleParseEntityType(TypeStr, Entity.Type))
		{
			Ctx.Fail(
				Join(Path, TEXT("type")),
				FString::Printf(TEXT("'%s' is not a supported entity type"), *TypeStr));
			return;
		}

		OptionalString(Obj, TEXT("name"), Entity.Name);

		// parent is entityId or null.
		const TSharedPtr<FJsonValue> ParentValue = Obj->TryGetField(TEXT("parent"));
		if (ParentValue.IsValid() && ParentValue->Type == EJson::String)
		{
			Entity.Parent = ParentValue->AsString();
		}

		ReadTransform(Ctx, Obj, Path, Entity.Transform);

		const TSharedPtr<FJsonObject>* Props = nullptr;
		if (!Obj->TryGetObjectField(TEXT("properties"), Props))
		{
			Ctx.Fail(Join(Path, TEXT("properties")), TEXT("required object is missing"));
			return;
		}
		ParseEntityProps(Ctx, *Props, Entity.Type, Join(Path, TEXT("properties")), Entity);

		ReadStringArray(Obj, TEXT("tags"), Entity.Tags);
		// The schema's length limits, which nothing else enforced.
		if (FMantlePlaceParser::CodePointLength(Entity.Name) > FMantlePlaceLimits::MaxEntityNameLength)
		{
			Ctx.Fail(Join(Path, TEXT("name")), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxEntityNameLength));
		}
		for (int32 TagIndex = 0; TagIndex < Entity.Tags.Num(); ++TagIndex)
		{
			if (FMantlePlaceParser::CodePointLength(Entity.Tags[TagIndex]) > FMantlePlaceLimits::MaxTagLength)
			{
				Ctx.Fail(Index(Join(Path, TEXT("tags")), TagIndex), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxTagLength));
			}
		}
		OptionalBool(Obj, TEXT("dynamic"), Entity.bDynamic);
		ReadInteractable(Ctx, Obj, Path, Entity.Interactable);
		// A physics body moves, so it is exempt from the builder's static freeze whatever
		// "dynamic" says.
		if (MantlePhysicsOf(Entity))
		{
			Entity.bDynamic = true;
		}

		Place.Entities.Add(MoveTemp(Entity));
	}
}

bool FMantlePlaceParser::IsPrefabEntityType(const EMantleEntityType Type)
{
	switch (Type)
	{
	case EMantleEntityType::StaticMesh:
	case EMantleEntityType::InstancedMesh:
	case EMantleEntityType::SkeletalMesh:
	case EMantleEntityType::Group:
	case EMantleEntityType::PointLight:
	case EMantleEntityType::SpotLight:
	case EMantleEntityType::RectLight:
	case EMantleEntityType::TriggerVolume:
	case EMantleEntityType::SoundEmitter:
	case EMantleEntityType::Decal:
	case EMantleEntityType::Text:
	case EMantleEntityType::Effect:
	case EMantleEntityType::ReflectionProbe:
		return true;
	default:
		return false;
	}
}

// A place the server accepted must not fail to load because an emoji counted as two.
int32 FMantlePlaceParser::CodePointLength(const FString& Value)
{
	int32 Length = 0;
	for (const TCHAR Char : Value)
	{
		if (!StringConv::IsLowSurrogate(Char))
		{
			++Length;
		}
	}
	return Length;
}

bool FMantlePlaceParser::ParseScatterProperties(const TSharedPtr<FJsonObject>& Properties, FMantleScatterParams& Out, TArray<FMantleParseError>& OutErrors)
{
	Out = FMantleScatterParams();
	if (!Properties.IsValid())
	{
		OutErrors.Add(FMantleParseError{ TEXT("/properties"), TEXT("expected an object") });
		return false;
	}
	FParseContext Ctx;
	ParseScatter(Ctx, Properties, TEXT("/properties"), Out);
	OutErrors.Append(Ctx.Errors);
	return Ctx.Errors.Num() == 0;
}

FMantleParseResult FMantlePlaceParser::ParseFromString(const FString& Json)
{
	return ParseFromString(Json, TArray<FString>());
}

FMantleParseResult FMantlePlaceParser::ParseFromString(const FString& Json, const TArray<FString>& DiskScriptPackages)
{
	return ParseFromString(Json, DiskScriptPackages, /*bAcceptDraftVehicleIds*/ false);
}

FMantleParseResult FMantlePlaceParser::ParseFromString(const FString& Json, const TArray<FString>& DiskScriptPackages, const bool bAcceptDraftVehicleIds)
{
	LLM_SCOPE_BYTAG(Mantle_PlaceParse);
	FMantleParseResult Result;
	FParseContext Ctx;
	Ctx.bAcceptDraftVehicleIds = bAcceptDraftVehicleIds;

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		Result.Errors.Add(FMantleParseError{ TEXT(""), TEXT("not valid JSON") });
		return Result;
	}

	FMantlePlace& Place = Result.Place;

	// Schema version is checked before anything else — a newer place must be refused
	// outright rather than partially understood.
	double Version = 0.0;
	if (!Root->TryGetNumberField(TEXT("schemaVersion"), Version))
	{
		Ctx.Fail(TEXT("/schemaVersion"), TEXT("required integer is missing"));
		Result.Errors = MoveTemp(Ctx.Errors);
		return Result;
	}

	Place.SchemaVersion = static_cast<int32>(Version);
	if (Place.SchemaVersion > MANTLE_PLACE_SCHEMA_VERSION)
	{
		Ctx.Fail(
			TEXT("/schemaVersion"),
			FString::Printf(
				TEXT("this place needs schema version %d; this client supports up to %d. Update Mantle to open it."),
				Place.SchemaVersion,
				MANTLE_PLACE_SCHEMA_VERSION));
		Result.Errors = MoveTemp(Ctx.Errors);
		return Result;
	}
	if (Place.SchemaVersion < 1)
	{
		Ctx.Fail(TEXT("/schemaVersion"), TEXT("must be at least 1"));
	}

	RequireNoUnknownKeys(
		Ctx, Root,
		{ TEXT("schemaVersion"), TEXT("placeId"), TEXT("revision"), TEXT("metadata"),
		  TEXT("settings"), TEXT("assets"), TEXT("entities"), TEXT("scripts"), TEXT("scriptApi"),
		  TEXT("uiDocuments"), TEXT("storage"), TEXT("avatarStorage"), TEXT("seats"), TEXT("localization"), TEXT("audience"), TEXT("cells"), TEXT("prefabs") },
		TEXT(""));

	RequireString(Ctx, Root, TEXT("placeId"), TEXT(""), Place.PlaceId);

	// revision
	const TSharedPtr<FJsonObject>* RevisionObj = nullptr;
	if (Root->TryGetObjectField(TEXT("revision"), RevisionObj))
	{
		RequireNoUnknownKeys(
			Ctx, *RevisionObj,
			{ TEXT("number"), TEXT("notes"), TEXT("publishedAt"), TEXT("state") },
			TEXT("/revision"));

		double Number = 0.0;
		if (RequireNumber(Ctx, *RevisionObj, TEXT("number"), TEXT("/revision"), Number))
		{
			Place.Revision.Number = static_cast<int32>(Number);
			if (Place.Revision.Number < 1)
			{
				Ctx.Fail(TEXT("/revision/number"), TEXT("must be at least 1"));
			}
		}
		OptionalString(*RevisionObj, TEXT("notes"), Place.Revision.Notes);
		if (FMantlePlaceParser::CodePointLength(Place.Revision.Notes) > FMantlePlaceLimits::MaxRevisionNotesLength)
		{
			Ctx.Fail(TEXT("/revision/notes"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxRevisionNotesLength));
		}
		OptionalString(*RevisionObj, TEXT("publishedAt"), Place.Revision.PublishedAt);

		FString State;
		if (RequireString(Ctx, *RevisionObj, TEXT("state"), TEXT("/revision"), State)
			&& !MantleParseRevisionState(State, Place.Revision.State))
		{
			Ctx.Fail(TEXT("/revision/state"), FString::Printf(TEXT("'%s' is not a valid revision state"), *State));
		}
	}
	else
	{
		Ctx.Fail(TEXT("/revision"), TEXT("required object is missing"));
	}

	// metadata
	const TSharedPtr<FJsonObject>* MetadataObj = nullptr;
	if (Root->TryGetObjectField(TEXT("metadata"), MetadataObj))
	{
		RequireNoUnknownKeys(
			Ctx, *MetadataObj,
			{ TEXT("name"), TEXT("description"), TEXT("authorId"), TEXT("createdAt"),
			  TEXT("updatedAt"), TEXT("thumbnail") },
			TEXT("/metadata"));

		if (RequireString(Ctx, *MetadataObj, TEXT("name"), TEXT("/metadata"), Place.Metadata.Name)
			&& FMantlePlaceParser::CodePointLength(Place.Metadata.Name) > FMantlePlaceLimits::MaxPlaceNameLength)
		{
			Ctx.Fail(TEXT("/metadata/name"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxPlaceNameLength));
		}
		RequireString(Ctx, *MetadataObj, TEXT("authorId"), TEXT("/metadata"), Place.Metadata.AuthorId);
		OptionalString(*MetadataObj, TEXT("description"), Place.Metadata.Description);
		OptionalString(*MetadataObj, TEXT("createdAt"), Place.Metadata.CreatedAt);
		OptionalString(*MetadataObj, TEXT("updatedAt"), Place.Metadata.UpdatedAt);
		OptionalString(*MetadataObj, TEXT("thumbnail"), Place.Metadata.Thumbnail);

		if (Place.Metadata.Name.IsEmpty())
		{
			Ctx.Fail(TEXT("/metadata/name"), TEXT("must not be empty"));
		}
	}
	else
	{
		Ctx.Fail(TEXT("/metadata"), TEXT("required object is missing"));
	}

	// settings — every field optional, defaults already set
	const TSharedPtr<FJsonObject>* SettingsObj = nullptr;
	if (Root->TryGetObjectField(TEXT("settings"), SettingsObj))
	{
		RequireNoUnknownKeys(
			Ctx, *SettingsObj,
			{ TEXT("maxPlayers"), TEXT("gravity"), TEXT("skybox"), TEXT("ambientLight"),
			  TEXT("respawnMode"), TEXT("streamingDistance"), TEXT("allowCommunityServers"),
			  TEXT("allowPrivateServers"), TEXT("avatarHeight"), TEXT("environment"), TEXT("carjacking"), TEXT("water"),
			  TEXT("maxCarriedTools"), TEXT("allowToolSwap"), TEXT("killZ"), TEXT("boundary"), TEXT("placing"), TEXT("playStyle"), TEXT("worldItems"), TEXT("health"), TEXT("combat"), TEXT("minimap") },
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

	// localization — optional, inert string tables consumed only by Mantle's UI host.
	const TSharedPtr<FJsonObject>* LocalizationObj = nullptr;
	if (Root->TryGetObjectField(TEXT("localization"), LocalizationObj))
	{
		RequireNoUnknownKeys(Ctx, *LocalizationObj, {TEXT("defaultLocale"), TEXT("translations")}, TEXT("/localization"));
		OptionalString(*LocalizationObj, TEXT("defaultLocale"), Place.Localization.DefaultLocale);
		if (!IsLocale(Place.Localization.DefaultLocale)) Ctx.Fail(TEXT("/localization/defaultLocale"), TEXT("expected a language tag such as en or fr-CA"));
		const TSharedPtr<FJsonObject>* Translations = nullptr;
		if ((*LocalizationObj)->TryGetObjectField(TEXT("translations"), Translations))
		{
			if ((*Translations)->Values.Num() > FMantlePlaceLimits::MaxLocales) Ctx.Fail(TEXT("/localization/translations"), FString::Printf(TEXT("must contain at most %d locales"), FMantlePlaceLimits::MaxLocales));
			for (const auto& LocalePair : (*Translations)->Values)
			{
				const FString Locale(LocalePair.Key.ToView());
				const FString LocalePath = TEXT("/localization/translations/") + Locale;
				if (!IsLocale(Locale)) Ctx.Fail(LocalePath, TEXT("invalid locale"));
				const TSharedPtr<FJsonObject>* Table = nullptr;
				if (!LocalePair.Value.IsValid() || !LocalePair.Value->TryGetObject(Table)) { Ctx.Fail(LocalePath, TEXT("expected an object")); continue; }
				if ((*Table)->Values.Num() > FMantlePlaceLimits::MaxLocaleStrings) Ctx.Fail(LocalePath, FString::Printf(TEXT("must contain at most %d strings"), FMantlePlaceLimits::MaxLocaleStrings));
				for (const auto& TextPair : (*Table)->Values)
				{
					const FString Key(TextPair.Key.ToView()); FString Text;
					if (!IsLocalizationKey(Key)) Ctx.Fail(LocalePath + TEXT("/") + Key, TEXT("invalid localization key"));
					if (!TextPair.Value.IsValid() || !TextPair.Value->TryGetString(Text) || FMantlePlaceParser::CodePointLength(Text) > FMantlePlaceLimits::MaxLocaleStringLength) Ctx.Fail(LocalePath + TEXT("/") + Key, FString::Printf(TEXT("expected a string no longer than %d characters"), FMantlePlaceLimits::MaxLocaleStringLength));
					else Place.Localization.Translations.FindOrAdd(Locale).Add(Key, MoveTemp(Text));
				}
			}
		}
	}

	// audience — optional. Catalog metadata the world never reads, but a place is
	// refused for a malformed one all the same, as the backend and validate.py refuse it.
	const TSharedPtr<FJsonValue> AudienceValue = Root->TryGetField(TEXT("audience"));
	if (AudienceValue.IsValid())
	{
		const TSharedPtr<FJsonObject>* AudienceObj = nullptr;
		if (!AudienceValue->TryGetObject(AudienceObj))
		{
			Ctx.Fail(TEXT("/audience"), TEXT("expected an object"));
		}
		else
		{
			RequireNoUnknownKeys(Ctx, *AudienceObj, { TEXT("maturity"), TEXT("platforms") }, TEXT("/audience"));

			if ((*AudienceObj)->HasField(TEXT("maturity")))
			{
				FString Maturity;
				if (RequireString(Ctx, *AudienceObj, TEXT("maturity"), TEXT("/audience"), Maturity)
					&& !MantleParseMaturity(Maturity, Place.Audience.Maturity))
				{
					Ctx.Fail(TEXT("/audience/maturity"), FString::Printf(TEXT("'%s' is not a valid maturity rating"), *Maturity));
				}
			}

			if ((*AudienceObj)->HasField(TEXT("platforms")))
			{
				const TArray<TSharedPtr<FJsonValue>>* PlatformsArray = nullptr;
				if (!(*AudienceObj)->TryGetArrayField(TEXT("platforms"), PlatformsArray))
				{
					Ctx.Fail(TEXT("/audience/platforms"), TEXT("expected an array"));
				}
				else if (PlatformsArray->Num() == 0)
				{
					// Absent means every platform; an empty list would mean none.
					Ctx.Fail(TEXT("/audience/platforms"), TEXT("must list at least one platform, or be left out for every platform"));
				}
				else
				{
					for (int32 i = 0; i < PlatformsArray->Num(); ++i)
					{
						const FString PlatformPath = Index(TEXT("/audience/platforms"), i);
						FString Name;
						EMantlePlatform Platform = EMantlePlatform::PC;
						if (!(*PlatformsArray)[i].IsValid() || (*PlatformsArray)[i]->Type != EJson::String
							|| !(*PlatformsArray)[i]->TryGetString(Name))
						{
							Ctx.Fail(PlatformPath, TEXT("expected a string"));
						}
						else if (!MantleParsePlatform(Name, Platform))
						{
							Ctx.Fail(PlatformPath, FString::Printf(TEXT("'%s' is not a valid platform"), *Name));
						}
						else if (Place.Audience.Platforms.Contains(Platform))
						{
							Ctx.Fail(PlatformPath, FString::Printf(TEXT("'%s' is listed more than once"), *Name));
						}
						else
						{
							Place.Audience.Platforms.Add(Platform);
						}
					}
				}
			}
		}
	}

	// scriptApi — the API version a place with any scripts was exported against. Optional
	// when there are no scripts; required below once Place.Scripts is known.
	const TSharedPtr<FJsonObject>* ScriptApiObj = nullptr;
	const bool bHasScriptApi = Root->TryGetObjectField(TEXT("scriptApi"), ScriptApiObj);
	if (bHasScriptApi)
	{
		RequireNoUnknownKeys(Ctx, *ScriptApiObj, { TEXT("major"), TEXT("minor") }, TEXT("/scriptApi"));

		double Major = 0.0;
		if (RequireNumber(Ctx, *ScriptApiObj, TEXT("major"), TEXT("/scriptApi"), Major))
		{
			Place.ScriptApi.Major = static_cast<int32>(Major);
			if (Place.ScriptApi.Major < 0)
			{
				Ctx.Fail(TEXT("/scriptApi/major"), TEXT("must not be negative"));
			}
		}
		double Minor = 0.0;
		if (RequireNumber(Ctx, *ScriptApiObj, TEXT("minor"), TEXT("/scriptApi"), Minor))
		{
			Place.ScriptApi.Minor = static_cast<int32>(Minor);
			if (Place.ScriptApi.Minor < 0)
			{
				Ctx.Fail(TEXT("/scriptApi/minor"), TEXT("must not be negative"));
			}
		}
	}

	// assets
	const TArray<TSharedPtr<FJsonValue>>* AssetsArray = nullptr;
	if (Root->TryGetArrayField(TEXT("assets"), AssetsArray))
	{
		for (int32 i = 0; i < AssetsArray->Num(); ++i)
		{
			const FString Path = Index(TEXT("/assets"), i);
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*AssetsArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Path, TEXT("expected an object"));
				continue;
			}

			RequireNoUnknownKeys(Ctx, *Obj, { TEXT("id"), TEXT("kind"), TEXT("hash"), TEXT("bytes"), TEXT("lumen"), TEXT("nanite"), TEXT("engine"), TEXT("sockets") }, Path);

			FMantleAssetRef Asset;
			RequireString(Ctx, *Obj, TEXT("id"), Path, Asset.Id);
			RequireString(Ctx, *Obj, TEXT("hash"), Path, Asset.Hash);

			FString Kind;
			if (RequireString(Ctx, *Obj, TEXT("kind"), Path, Kind) && !MantleParseAssetKind(Kind, Asset.Kind))
			{
				Ctx.Fail(Join(Path, TEXT("kind")), FString::Printf(TEXT("'%s' is not a valid asset kind"), *Kind));
			}

			double Bytes = 0.0;
			if (RequireNumber(Ctx, *Obj, TEXT("bytes"), Path, Bytes))
			{
				Asset.Bytes = static_cast<int64>(Bytes);
				if (Asset.Bytes < 0)
				{
					Ctx.Fail(Join(Path, TEXT("bytes")), TEXT("must not be negative"));
				}
			}

			// #149: a StaticMesh may name its Lumen side file (another entry, checked below); a Lumen entry says its engine.
			if ((*Obj)->HasField(TEXT("lumen")))
			{
				if (Asset.Kind != EMantleAssetKind::StaticMesh)
				{
					Ctx.Fail(Join(Path, TEXT("lumen")), TEXT("only a StaticMesh may name a Lumen file"));
				}
				else if (RequireString(Ctx, *Obj, TEXT("lumen"), Path, Asset.Lumen) && !FMantlePlaceAssets::IsUploadedId(Asset.Lumen))
				{
					Ctx.Fail(Join(Path, TEXT("lumen")), TEXT("must be an uploaded asset id"));
				}
			}
			// A StaticMesh may likewise name its Nanite file; a Nanite entry says its engine like a Lumen one. The id is held to the same rule as
			// lumen's: an uploaded asset id (the backend's naniteLinks, validate.py check_nanite_links).
			if ((*Obj)->HasField(TEXT("nanite")))
			{
				if (Asset.Kind != EMantleAssetKind::StaticMesh)
				{
					Ctx.Fail(Join(Path, TEXT("nanite")), TEXT("only a StaticMesh may name a Nanite file"));
				}
				else if (RequireString(Ctx, *Obj, TEXT("nanite"), Path, Asset.Nanite) && !FMantlePlaceAssets::IsUploadedId(Asset.Nanite))
				{
					Ctx.Fail(Join(Path, TEXT("nanite")), TEXT("must be an uploaded asset id"));
				}
			}
			const bool bSaysEngine = Asset.Kind == EMantleAssetKind::Lumen || Asset.Kind == EMantleAssetKind::Nanite;
			if ((*Obj)->HasField(TEXT("engine")))
			{
				if (!bSaysEngine)
				{
					Ctx.Fail(Join(Path, TEXT("engine")), TEXT("only a Lumen or Nanite entry says its engine"));
				}
				else if (RequireString(Ctx, *Obj, TEXT("engine"), Path, Asset.Engine) && (Asset.Engine.IsEmpty() || Asset.Engine.Len() > 128))
				{
					Ctx.Fail(Join(Path, TEXT("engine")), TEXT("must be 1 to 128 characters"));
				}
			}
			else if (bSaysEngine)
			{
				Ctx.Fail(Join(Path, TEXT("engine")),
					FString::Printf(TEXT("a %s entry must say the engine it was baked by"), Asset.Kind == EMantleAssetKind::Lumen ? TEXT("Lumen") : TEXT("Nanite")));
			}

			// A StaticMesh may carry snap sockets for placing mode.
			if ((*Obj)->HasField(TEXT("sockets")))
			{
				if (Asset.Kind != EMantleAssetKind::StaticMesh)
				{
					Ctx.Fail(Join(Path, TEXT("sockets")), TEXT("only a StaticMesh may have sockets"));
				}
				else
				{
					ReadMeshSockets(Ctx, *Obj, Path, Asset.Sockets);
				}
			}

			Place.Assets.Add(MoveTemp(Asset));
		}
	}
	else
	{
		Ctx.Fail(TEXT("/assets"), TEXT("required array is missing"));
	}
	// Each asset's place in the manifest by id (the first of a repeated one), for the two link checks below.
	TMap<FString, int32> AssetIndexById;
	AssetIndexById.Reserve(Place.Assets.Num());
	for (int32 i = 0; i < Place.Assets.Num(); ++i)
	{
		AssetIndexById.FindOrAdd(Place.Assets[i].Id, i);
	}
	// #149: a mesh's lumen names a Lumen entry of this manifest (validate.py check_lumen_links, the backend's alike).
	for (int32 i = 0; i < Place.Assets.Num(); ++i)
	{
		const FString& LumenId = Place.Assets[i].Lumen;
		if (LumenId.IsEmpty())
		{
			continue;
		}
		const int32* LumenIndex = AssetIndexById.Find(LumenId);
		const FMantleAssetRef* Lumen = LumenIndex ? &Place.Assets[*LumenIndex] : nullptr;
		if (!Lumen || Lumen->Kind != EMantleAssetKind::Lumen)
		{
			Ctx.Fail(Join(Index(TEXT("/assets"), i), TEXT("lumen")), FString::Printf(TEXT("'%s' is not a Lumen entry of this place's assets"), *LumenId));
		}
	}
	// A mesh's nanite names a Nanite entry of this manifest.
	for (int32 i = 0; i < Place.Assets.Num(); ++i)
	{
		const FString& NaniteId = Place.Assets[i].Nanite;
		if (NaniteId.IsEmpty())
		{
			continue;
		}
		const int32* NaniteIndex = AssetIndexById.Find(NaniteId);
		const FMantleAssetRef* Nanite = NaniteIndex ? &Place.Assets[*NaniteIndex] : nullptr;
		if (!Nanite || Nanite->Kind != EMantleAssetKind::Nanite)
		{
			Ctx.Fail(Join(Index(TEXT("/assets"), i), TEXT("nanite")), FString::Printf(TEXT("'%s' is not a Nanite entry of this place's assets"), *NaniteId));
		}
	}

	// cells — optional (cells-format.md section 2): the place's scenery lives in cell files, listed by one cell index asset. The key and the
	// manifest's one PlaceCellIndex entry hold each other: no key without the entry, no entry without the key, and the key names the entry.
	// The cell files themselves are read by FMantleCellLoader (stage 1 of large places), not here.
	{
		const bool bHasCellsKey = Root->HasField(TEXT("cells"));
		if (bHasCellsKey)
		{
			const TSharedPtr<FJsonObject>* CellsObj = nullptr;
			if (!Root->TryGetObjectField(TEXT("cells"), CellsObj))
			{
				Ctx.Fail(TEXT("/cells"), TEXT("expected an object"));
			}
			else
			{
				RequireNoUnknownKeys(Ctx, *CellsObj, { TEXT("index") }, TEXT("/cells"));
				if (RequireString(Ctx, *CellsObj, TEXT("index"), TEXT("/cells"), Place.CellIndexId) && !FMantlePlaceAssets::IsUploadedId(Place.CellIndexId))
				{
					Ctx.Fail(TEXT("/cells/index"), TEXT("must be an uploaded asset id"));
				}
			}
		}
		int32 CellIndexEntries = 0;
		bool bNamesEntry = false;
		for (const FMantleAssetRef& Asset : Place.Assets)
		{
			if (Asset.Kind == EMantleAssetKind::PlaceCellIndex)
			{
				++CellIndexEntries;
				bNamesEntry = bNamesEntry || (!Place.CellIndexId.IsEmpty() && Asset.Id.Equals(Place.CellIndexId, ESearchCase::CaseSensitive));
			}
		}
		if (CellIndexEntries > 1)
		{
			Ctx.Fail(TEXT("/assets"), FString::Printf(TEXT("lists %d PlaceCellIndex entries; a place has at most one"), CellIndexEntries));
		}
		else if (CellIndexEntries == 1 && !bHasCellsKey)
		{
			Ctx.Fail(TEXT("/assets"), TEXT("lists a PlaceCellIndex entry but the place has no cells key"));
		}
		else if (bHasCellsKey && !bNamesEntry && !Place.CellIndexId.IsEmpty())
		{
			Ctx.Fail(TEXT("/cells/index"), TEXT("must name the PlaceCellIndex entry of the place's assets"));
		}
	}

	// entities
	const TArray<TSharedPtr<FJsonValue>>* EntitiesArray = nullptr;
	if (Root->TryGetArrayField(TEXT("entities"), EntitiesArray))
	{
		for (int32 i = 0; i < EntitiesArray->Num(); ++i)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*EntitiesArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Index(TEXT("/entities"), i), TEXT("expected an object"));
				continue;
			}
			ParseEntity(Ctx, *Obj, Index(TEXT("/entities"), i), Place);
		}
	}
	else
	{
		Ctx.Fail(TEXT("/entities"), TEXT("required array is missing"));
	}

	// The place-wide InstancedMesh total, which the schema cannot express: validate.py's
	// check_instance_total and the backend's instanceTotal, reported at the entity that crosses it.
	{
		int32 InstanceTotal = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleInstancedMeshProps* Instanced = Place.Entities[i].Props.TryGet<FMantleInstancedMeshProps>();
			if (!Instanced)
			{
				continue;
			}
			InstanceTotal += Instanced->Instances.Num();
			if (InstanceTotal > FMantlePlaceLimits::MaxInstancesPerPlace)
			{
				Ctx.Fail(
					Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("instances")),
					FString::Printf(TEXT("brings the place file to %d instances; the place file holds at most %d (scenery in cell files does not count toward it)"),
						InstanceTotal, FMantlePlaceLimits::MaxInstancesPerPlace));
				break;
			}
		}
	}

	// At most two VoxelWorlds, one of each look, neither rotated nor scaled (their voxels are a fixed grid): validate.py
	// and the backend state both.
	{
		int32 VoxelWorlds = 0;
		bool bLooks[2] = {};
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleEntity& Entity = Place.Entities[i];
			if (Entity.Type != EMantleEntityType::VoxelWorld)
			{
				continue;
			}
			const bool bSmooth = Entity.Props.IsType<FMantleVoxelWorldProps>() && Entity.Props.Get<FMantleVoxelWorldProps>().bSmooth;
			if (++VoxelWorlds == FMantlePlaceLimits::MaxVoxelWorldsPerPlace + 1)
			{
				Ctx.Fail(Join(Index(TEXT("/entities"), i), TEXT("type")),
					FString::Printf(TEXT("is VoxelWorld number %d; a place may have at most %d"), VoxelWorlds, FMantlePlaceLimits::MaxVoxelWorldsPerPlace));
			}
			else if (bLooks[bSmooth ? 1 : 0])
			{
				Ctx.Fail(Join(Index(TEXT("/entities"), i), TEXT("type")),
					FString::Printf(TEXT("is a second %s VoxelWorld; a place may have one of each look"), bSmooth ? TEXT("smooth") : TEXT("blocky")));
			}
			bLooks[bSmooth ? 1 : 0] = true;
			if (!Entity.Transform.GetRotation().IsIdentity(KINDA_SMALL_NUMBER) || !Entity.Transform.GetScale3D().Equals(FVector::OneVector))
			{
				Ctx.Fail(Join(Index(TEXT("/entities"), i), TEXT("transform")), TEXT("a VoxelWorld is not rotated or scaled (rotation [0, 0, 0], scale [1, 1, 1])"));
			}
		}
	}

	// At most MaxTerrainsPerPlace Terrains: validate.py's check_terrain_rules and the backend's terrainTotal,
	// reported at the type of the first Terrain past it.
	{
		int32 Terrains = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			if (Place.Entities[i].Type != EMantleEntityType::Terrain)
			{
				continue;
			}
			if (++Terrains == FMantlePlaceLimits::MaxTerrainsPerPlace + 1)
			{
				Ctx.Fail(
					Join(Index(TEXT("/entities"), i), TEXT("type")),
					FString::Printf(TEXT("is Terrain number %d; a place may have at most %d"), Terrains, FMantlePlaceLimits::MaxTerrainsPerPlace));
			}
		}
	}

	// The heightfield samples of every Terrain together, read from the manifest's bytes (an MHF1 is a
	// 36-byte header and 16-bit samples), reported at the heightfield of the Terrain that takes the place
	// past the budget: validate.py's check_terrain_samples and the backend's terrainSampleTotal.
	{
		int64 Samples = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleTerrainProps* Terrain = Place.Entities[i].Props.TryGet<FMantleTerrainProps>();
			if (!Terrain)
			{
				continue;
			}
			const FMantleAssetRef* Listed = Place.Assets.FindByPredicate([Terrain](const FMantleAssetRef& Asset)
			{
				return Asset.Kind == EMantleAssetKind::Heightfield && Asset.Id.Equals(Terrain->Heightfield, ESearchCase::CaseSensitive);
			});
			if (!Listed || Listed->Bytes <= 36)
			{
				continue;
			}
			const int64 Before = Samples;
			Samples += (Listed->Bytes - 36) / 2;
			if (Before <= FMantlePlaceLimits::MaxTerrainSamplesPerPlace && Samples > FMantlePlaceLimits::MaxTerrainSamplesPerPlace)
			{
				Ctx.Fail(
					Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("heightfield")),
					FString::Printf(TEXT("brings the place to %lld heightfield samples; a place holds at most %lld (16 full 2049 x 2049 terrain tiles)"),
						Samples, FMantlePlaceLimits::MaxTerrainSamplesPerPlace));
			}
		}
	}

	// A Terrain's hole mask is a Texture too, by the kind the manifest gives it.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleTerrainProps* Terrain = Place.Entities[i].Props.TryGet<FMantleTerrainProps>();
		if (!Terrain || Terrain->Holes.IsEmpty())
		{
			continue;
		}
		const FMantleAssetRef* Listed = Place.Assets.FindByPredicate([Terrain](const FMantleAssetRef& Asset)
		{
			return Asset.Id.Equals(Terrain->Holes, ESearchCase::CaseSensitive);
		});
		if (Listed && Listed->Kind != EMantleAssetKind::Texture)
		{
			Ctx.Fail(Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("holes")),
				FString::Printf(TEXT("'%s' is listed in the manifest as something other than a texture"), *Terrain->Holes));
		}
	}

	// A Terrain's grass maps are Textures: the kind the manifest gives an id it lists, which the schema
	// cannot say. validate.py and the backend check the same, at the same path.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleTerrainProps* Terrain = Place.Entities[i].Props.TryGet<FMantleTerrainProps>();
		for (int32 GrassIndex = 0; Terrain && GrassIndex < Terrain->Grass.Num(); ++GrassIndex)
		{
			const FString& MapId = Terrain->Grass[GrassIndex].Map;
			const FMantleAssetRef* Listed = Place.Assets.FindByPredicate([&MapId](const FMantleAssetRef& Asset)
			{
				return Asset.Id.Equals(MapId, ESearchCase::CaseSensitive);
			});
			if (Listed && Listed->Kind != EMantleAssetKind::Texture)
			{
				const FString GrassPath = Index(Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("grass")), GrassIndex);
				Ctx.Fail(Join(GrassPath, TEXT("map")), FString::Printf(TEXT("'%s' is listed in the manifest as something other than a texture"), *MapId));
			}
		}
	}

	// scripts — optional
	const TArray<TSharedPtr<FJsonValue>>* ScriptsArray = nullptr;
	if (Root->TryGetArrayField(TEXT("scripts"), ScriptsArray))
	{
		for (int32 i = 0; i < ScriptsArray->Num(); ++i)
		{
			const FString Path = Index(TEXT("/scripts"), i);
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*ScriptsArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Path, TEXT("expected an object"));
				continue;
			}

			RequireNoUnknownKeys(
				Ctx, *Obj,
				{ TEXT("id"), TEXT("name"), TEXT("path"), TEXT("side"), TEXT("language"), TEXT("source"), TEXT("authorSource"), TEXT("authoredAs") },
				Path);

			FMantleScript Script;
			RequireString(Ctx, *Obj, TEXT("id"), Path, Script.Id);
			if (RequireString(Ctx, *Obj, TEXT("name"), Path, Script.Name))
			{
				const int32 NameLength = FMantlePlaceParser::CodePointLength(Script.Name);
				if (NameLength == 0 || NameLength > FMantlePlaceLimits::MaxScriptNameLength)
				{
					Ctx.Fail(Path + TEXT("/name"), FString::Printf(TEXT("must be 1 to %d characters long"), FMantlePlaceLimits::MaxScriptNameLength));
				}
			}

			FString TopFolder;
			bool bPathOk = RequireString(Ctx, *Obj, TEXT("path"), Path, Script.Path);
			if (bPathOk && FMantlePlaceParser::CodePointLength(Script.Path) > FMantlePlaceLimits::MaxScriptPathLength)
			{
				Ctx.Fail(Path + TEXT("/path"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxScriptPathLength));
				bPathOk = false;
			}
			if (bPathOk && !IsScriptPath(Script.Path, TopFolder))
			{
				Ctx.Fail(
					Path + TEXT("/path"),
					TEXT("must start with exactly Server/, Client/ or Shared/ followed by a path of letters, digits, '_', '.' and '-' in non-empty folders"));
				bPathOk = false;
			}

			FString Side;
			bool bSideOk = false;
			if (RequireString(Ctx, *Obj, TEXT("side"), Path, Side))
			{
				if (MantleParseScriptSide(Side, Script.Side))
				{
					bSideOk = true;
				}
				else
				{
					Ctx.Fail(Path + TEXT("/side"), FString::Printf(TEXT("'%s' is not a valid script side"), *Side));
				}
			}
			if (bPathOk && bSideOk && !Side.Equals(ExpectedSideForTopFolder(TopFolder), ESearchCase::CaseSensitive))
			{
				Ctx.Fail(
					Path + TEXT("/side"),
					FString::Printf(TEXT("'%s' does not match the '%s/' path"), *Side, *TopFolder));
			}
			FString Language;
			if (RequireString(Ctx, *Obj, TEXT("language"), Path, Language)
				&& !MantleParseScriptLanguage(Language, Script.Language))
			{
				Ctx.Fail(
					Path + TEXT("/language"),
					FString::Printf(TEXT("'%s' is not a valid script language"), *Language));
			}
			if (RequireString(Ctx, *Obj, TEXT("source"), Path, Script.Source)
				&& !FMantlePlaceLimits::IsScriptSourceId(Script.Source))
			{
				Ctx.Fail(
					Path + TEXT("/source"),
					TEXT("expected src_ followed by 32 lowercase hexadecimal characters"));
			}
			if ((*Obj)->HasField(TEXT("authorSource")))
			{
				if (RequireString(Ctx, *Obj, TEXT("authorSource"), Path, Script.AuthorSource)
					&& !FMantlePlaceLimits::IsScriptSourceId(Script.AuthorSource))
				{
					Ctx.Fail(
						Path + TEXT("/authorSource"),
						TEXT("expected src_ followed by 32 lowercase hexadecimal characters"));
				}
			}
			FString AuthoredAs;
			if ((*Obj)->HasField(TEXT("authoredAs")))
			{
				if (RequireString(Ctx, *Obj, TEXT("authoredAs"), Path, AuthoredAs))
				{
					if (AuthoredAs == TEXT("graph"))
					{
						Script.bAuthoredAsGraph = true;
					}
					else
					{
						Ctx.Fail(Path + TEXT("/authoredAs"), TEXT("must be 'graph'"));
					}
				}
			}

			const bool bGraphPath = Script.Path.EndsWith(TEXT(".graph"), ESearchCase::CaseSensitive);
			if (bGraphPath && !Script.bAuthoredAsGraph)
			{
				Ctx.Fail(Path + TEXT("/authoredAs"), TEXT("required when path ends in .graph"));
			}
			if (Script.bAuthoredAsGraph)
			{
				if (!bGraphPath)
				{
					Ctx.Fail(Path + TEXT("/path"), TEXT("a graph-authored script must end in .graph"));
				}
				if (Script.Language != EMantleScriptLanguage::Luau)
				{
					Ctx.Fail(Path + TEXT("/language"), TEXT("a graph-authored script executes as luau"));
				}
				if (Script.AuthorSource.IsEmpty())
				{
					Ctx.Fail(Path + TEXT("/authorSource"), TEXT("a graph-authored script requires its graph source"));
				}
			}
			if (Script.Language == EMantleScriptLanguage::TypeScript && Script.AuthorSource.IsEmpty())
			{
				Ctx.Fail(Path + TEXT("/authorSource"), TEXT("TypeScript requires its original author source"));
			}
			else if (Script.Language != EMantleScriptLanguage::TypeScript && !Script.bAuthoredAsGraph && !Script.AuthorSource.IsEmpty())
			{
				Ctx.Fail(Path + TEXT("/authorSource"), TEXT("only TypeScript or graph-authored scripts may carry separate author source"));
			}
			Place.Scripts.Add(MoveTemp(Script));
		}
	}

	// scriptApi is meaningless, and not required, for a place with no scripts -- but is
	// mandatory once any script is present, since it records what the exporter targeted.
	if (Place.Scripts.Num() > 0 && !bHasScriptApi)
	{
		Ctx.Fail(TEXT("/scriptApi"), TEXT("required when scripts is non-empty"));
	}

	// Case-insensitive path collisions -- not expressible as a per-item schema rule, the same
	// reason the checks below (dangling parent, unknown script id) are done by hand rather
	// than declaratively. Two paths that differ only by case are ambiguous on a
	// case-insensitive filesystem, so the second occurrence is rejected outright.
	{
		TMap<FString, int32> FirstIndexByLowercasePath;
		for (int32 i = 0; i < Place.Scripts.Num(); ++i)
		{
			const FString& ScriptPath = Place.Scripts[i].Path;
			if (ScriptPath.IsEmpty())
			{
				continue;
			}
			const FString Lowercase = ScriptPath.ToLower();
			if (const int32* FirstIndex = FirstIndexByLowercasePath.Find(Lowercase))
			{
				Ctx.Fail(
					Index(TEXT("/scripts"), i) + TEXT("/path"),
					FString::Printf(
						TEXT("'%s' differs only in case from scripts/%d's path; script paths must be case-insensitively unique"),
						*ScriptPath,
						*FirstIndex));
			}
			else
			{
				FirstIndexByLowercasePath.Add(Lowercase, i);
			}
		}
	}

	// uiDocuments — optional. RmlUi documents and styles, carried by reference exactly like
	// scripts: an id, a path under UI/ and a src_ id. Ids are unique, paths unique ignoring case.
	// An image (.png, .jpg) carries its Texture asset's id instead of a src_ id.
	if (Root->HasField(TEXT("uiDocuments")))
	{
		const TArray<TSharedPtr<FJsonValue>>* UIDocumentsArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("uiDocuments"), UIDocumentsArray))
		{
			Ctx.Fail(TEXT("/uiDocuments"), TEXT("expected an array"));
		}
		else
		{
			if (UIDocumentsArray->Num() > FMantlePlaceLimits::MaxUIEntries)
			{
				Ctx.Fail(
					TEXT("/uiDocuments"),
					FString::Printf(TEXT("has %d entries; at most %d are allowed"), UIDocumentsArray->Num(), FMantlePlaceLimits::MaxUIEntries));
			}
			// An image names one of the place's Texture assets (parsed above).
			// Matched case-sensitively, like every id (FString's own comparison ignores case).
			const auto IsTextureAsset = [&Place](const FString& Id)
			{
				return Place.Assets.ContainsByPredicate([&Id](const FMantleAssetRef& Asset)
				{
					return Asset.Kind == EMantleAssetKind::Texture && Asset.Id.Equals(Id, ESearchCase::CaseSensitive);
				});
			};
			int32 TextCount = 0;
			int32 ImageCount = 0;
			TMap<FString, int32> FirstIndexByUIDocumentId;
			TMap<FString, int32> FirstIndexByLowercaseUIPath;
			for (int32 i = 0; i < UIDocumentsArray->Num(); ++i)
			{
				const FString Path = Index(TEXT("/uiDocuments"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (!(*UIDocumentsArray)[i].IsValid() || !(*UIDocumentsArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("id"), TEXT("path"), TEXT("source"), TEXT("asset") }, Path);
				// Exactly one of source (a document or stylesheet) and asset (an image).
				const bool bHasAsset = (*Obj)->HasField(TEXT("asset"));
				const bool bHasSource = (*Obj)->HasField(TEXT("source"));
				if (bHasAsset && bHasSource)
				{
					Ctx.Fail(Path, TEXT("has both a source and an asset; a document or stylesheet has a source, an image an asset"));
				}

				FMantleUIDocument Document;
				if (RequireString(Ctx, *Obj, TEXT("id"), Path, Document.Id))
				{
					if (!FMantlePlaceLimits::IsUIDocumentId(Document.Id))
					{
						Ctx.Fail(Path + TEXT("/id"), TEXT("expected uid_ followed by 1 to 40 of a-z, 0-9 and '_'"));
					}
					else if (const int32* FirstId = FirstIndexByUIDocumentId.Find(Document.Id))
					{
						Ctx.Fail(Path + TEXT("/id"), FString::Printf(TEXT("'%s' repeats uiDocuments/%d's id"), *Document.Id, *FirstId));
					}
					else
					{
						FirstIndexByUIDocumentId.Add(Document.Id, i);
					}
				}
				if (RequireString(Ctx, *Obj, TEXT("path"), Path, Document.Path))
				{
					if (FMantlePlaceParser::CodePointLength(Document.Path) > FMantlePlaceLimits::MaxUIDocumentPathLength)
					{
						Ctx.Fail(Path + TEXT("/path"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxUIDocumentPathLength));
					}
					else if (bHasAsset ? !FMantlePlaceLimits::IsUIImagePath(Document.Path) : !FMantlePlaceLimits::IsUIDocumentPath(Document.Path))
					{
						Ctx.Fail(
							Path + TEXT("/path"),
							bHasAsset
								? TEXT("an image's path must start with exactly UI/ followed by non-empty folders of letters, digits, '_', '.' and '-', no '..', and end in .png or .jpg")
								: TEXT("must start with exactly UI/ followed by non-empty folders of letters, digits, '_', '.' and '-', no '..', and end in .rml or .rcss"));
					}
					else
					{
						// TMap<FString> keys ignore case already; lowering keeps the intent plain.
						const FString Lowercase = Document.Path.ToLower();
						if (const int32* FirstPath = FirstIndexByLowercaseUIPath.Find(Lowercase))
						{
							Ctx.Fail(
								Path + TEXT("/path"),
								FString::Printf(
									TEXT("'%s' differs only in case from uiDocuments/%d's path; UI document paths must be case-insensitively unique"),
									*Document.Path,
									*FirstPath));
						}
						else
						{
							FirstIndexByLowercaseUIPath.Add(Lowercase, i);
						}
					}
				}
				if (bHasAsset)
				{
					if (RequireString(Ctx, *Obj, TEXT("asset"), Path, Document.Asset) && !IsTextureAsset(Document.Asset))
					{
						Ctx.Fail(Path + TEXT("/asset"), FString::Printf(TEXT("'%s' is not one of the place's Texture assets"), *Document.Asset));
					}
					if (++ImageCount == FMantlePlaceLimits::MaxUIImages + 1)
					{
						Ctx.Fail(TEXT("/uiDocuments"), FString::Printf(TEXT("has more than %d images; at most %d are allowed"),
							FMantlePlaceLimits::MaxUIImages, FMantlePlaceLimits::MaxUIImages));
					}
				}
				else
				{
					if (RequireString(Ctx, *Obj, TEXT("source"), Path, Document.Source)
						&& !FMantlePlaceLimits::IsScriptSourceId(Document.Source))
					{
						Ctx.Fail(Path + TEXT("/source"), TEXT("expected src_ followed by 32 lowercase hexadecimal characters"));
					}
					if (++TextCount == FMantlePlaceLimits::MaxUIDocuments + 1)
					{
						Ctx.Fail(TEXT("/uiDocuments"), FString::Printf(TEXT("has more than %d documents and stylesheets; at most %d are allowed"),
							FMantlePlaceLimits::MaxUIDocuments, FMantlePlaceLimits::MaxUIDocuments));
					}
				}
				Place.UIDocuments.Add(MoveTemp(Document));
			}
		}
	}

	// storage — optional. The library items the place pins, by name: {name, item, version}.
	// The rules the schema states (the count, the name and item patterns, unique names, a version of at least 1)
	// are FMantleStorage::CheckEntries', shared with the exporter and the editor validator.
	if (Root->HasField(TEXT("storage")))
	{
		const TArray<TSharedPtr<FJsonValue>>* StorageArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("storage"), StorageArray))
		{
			Ctx.Fail(TEXT("/storage"), TEXT("expected an array"));
		}
		else
		{
			for (int32 i = 0; i < StorageArray->Num(); ++i)
			{
				const FString Path = Index(TEXT("/storage"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				// An entry that is not an object still takes its index, so every later path matches the file.
				FMantleStorageEntry Entry;
				if (!(*StorageArray)[i].IsValid() || !(*StorageArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					Place.Storage.Add(MoveTemp(Entry));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("name"), TEXT("item"), TEXT("version"), TEXT("settings") }, Path);
				RequireString(Ctx, *Obj, TEXT("name"), Path, Entry.Name);
				RequireString(Ctx, *Obj, TEXT("item"), Path, Entry.Item);
				double EntryVersion = 0.0;
				if (RequireNumber(Ctx, *Obj, TEXT("version"), Path, EntryVersion))
				{
					ReadBoundedInt(Ctx, EntryVersion, 1, MAX_int32, Join(Path, TEXT("version")), Entry.Version);
				}
				// A script package's settings, {key: text}. Only the shape is the parser's (the key rules and the
				// value length are CheckEntries' below); whether the item is a script is unknown here.
				if ((*Obj)->HasField(TEXT("settings")))
				{
					const FString SettingsPath = Join(Path, TEXT("settings"));
					const TSharedPtr<FJsonObject>* SettingsObject = nullptr;
					if (!(*Obj)->TryGetObjectField(TEXT("settings"), SettingsObject) || !SettingsObject || !SettingsObject->IsValid())
					{
						Ctx.Fail(SettingsPath, TEXT("must be an object of text values"));
					}
					else
					{
						for (const auto& Pair : (*SettingsObject)->Values)
						{
							// UE 5.8 keys FJsonObject::Values by TSharedString, not FString.
							const FString Key(Pair.Key.ToView());
							FString Value;
							if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::String || !Pair.Value->TryGetString(Value))
							{
								Ctx.Fail(Join(SettingsPath, Key), TEXT("must be a string"));
								continue;
							}
							if (Entry.Settings.Contains(Key))
							{
								// The map's keys ignore case; two spellings of one name are never two settings.
								Ctx.Fail(Join(SettingsPath, Key), TEXT("repeats another setting's name in another letter case"));
								continue;
							}
							Entry.Settings.Add(Key, MoveTemp(Value));
						}
					}
				}
				Place.Storage.Add(MoveTemp(Entry));
			}
			for (const FMantleStorageProblem& Problem : FMantleStorage::CheckEntries(Place.Storage))
			{
				Ctx.Fail(Problem.Path, Problem.Message);
			}
		}
	}

	// avatarStorage — optional (#296). The avatar items and custom avatars the place stores, by name: {name, kind, item, version}.
	// The rules the schema states are FMantleStorage::CheckAvatarEntries', shared with the editor validator.
	if (Root->HasField(TEXT("avatarStorage")))
	{
		const TArray<TSharedPtr<FJsonValue>>* AvatarArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("avatarStorage"), AvatarArray))
		{
			Ctx.Fail(TEXT("/avatarStorage"), TEXT("expected an array"));
		}
		else
		{
			for (int32 i = 0; i < AvatarArray->Num(); ++i)
			{
				const FString Path = Index(TEXT("/avatarStorage"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				FMantleAvatarStorageEntry Entry;
				if (!(*AvatarArray)[i].IsValid() || !(*AvatarArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					Place.AvatarStorage.Add(MoveTemp(Entry));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("name"), TEXT("kind"), TEXT("item"), TEXT("version"), TEXT("preload") }, Path);
				RequireString(Ctx, *Obj, TEXT("name"), Path, Entry.Name);
				RequireString(Ctx, *Obj, TEXT("kind"), Path, Entry.Kind);
				RequireString(Ctx, *Obj, TEXT("item"), Path, Entry.Item);
				if ((*Obj)->HasField(TEXT("preload")))
				{
					if ((*Obj)->Values.FindChecked(TEXT("preload"))->Type != EJson::Boolean)
					{
						Ctx.Fail(Join(Path, TEXT("preload")), TEXT("expected a boolean"));
					}
					else
					{
						Entry.bPreload = (*Obj)->GetBoolField(TEXT("preload"));
					}
				}
				double EntryVersion = 0.0;
				if (RequireNumber(Ctx, *Obj, TEXT("version"), Path, EntryVersion))
				{
					ReadBoundedInt(Ctx, EntryVersion, 1, MAX_int32, Join(Path, TEXT("version")), Entry.Version);
				}
				Place.AvatarStorage.Add(MoveTemp(Entry));
			}
			for (const FMantleStorageProblem& Problem : FMantleStorage::CheckAvatarEntries(Place.AvatarStorage))
			{
				Ctx.Fail(Problem.Path, Problem.Message);
			}
		}
	}

	// A VehicleSpawn's storageItem names one of the entries just read (matched case-sensitively, like every name).
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleVehicleSpawnProps* Spawn = Place.Entities[i].Props.TryGet<FMantleVehicleSpawnProps>();
		if (!Spawn || Spawn->StorageItem.IsEmpty() || !FMantlePlaceLimits::IsStorageName(Spawn->StorageItem))
		{
			continue; // not set, or refused already where it was read
		}
		const bool bDeclared = Place.Storage.ContainsByPredicate([Spawn](const FMantleStorageEntry& Entry)
		{
			return Entry.Name.Equals(Spawn->StorageItem, ESearchCase::CaseSensitive);
		});
		if (!bDeclared)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("storageItem")),
				FString::Printf(TEXT("'%s' is not one of the place's storage names"), *Spawn->StorageItem));
		}
	}

	// A WeaponSpawn's storageItem likewise.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleWeaponSpawnProps* Spawn = Place.Entities[i].Props.TryGet<FMantleWeaponSpawnProps>();
		if (!Spawn || Spawn->StorageItem.IsEmpty() || !FMantlePlaceLimits::IsStorageName(Spawn->StorageItem))
		{
			continue;
		}
		const bool bDeclared = Place.Storage.ContainsByPredicate([Spawn](const FMantleStorageEntry& Entry)
		{
			return Entry.Name.Equals(Spawn->StorageItem, ESearchCase::CaseSensitive);
		});
		if (!bDeclared)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("storageItem")),
				FString::Printf(TEXT("'%s' is not one of the place's storage names"), *Spawn->StorageItem));
		}
	}

	// A ScriptPoint's storageItem likewise. Whether that entry is a script is the backend's to say at publish,
	// and FMantleStorage::Apply turns a point off when the resolve says otherwise.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleScriptPointProps* Point = Place.Entities[i].Props.TryGet<FMantleScriptPointProps>();
		if (!Point || Point->StorageItem.IsEmpty() || !FMantlePlaceLimits::IsStorageName(Point->StorageItem))
		{
			continue;
		}
		const bool bDeclared = Place.Storage.ContainsByPredicate([Point](const FMantleStorageEntry& Entry)
		{
			return Entry.Name.Equals(Point->StorageItem, ESearchCase::CaseSensitive);
		});
		// A local -MantlePlace file may name a package that exists only beside it on disk (ParseFromFile's DiskScriptPackages).
		const bool bOnDisk = DiskScriptPackages.ContainsByPredicate([Point](const FString& DiskPackage)
		{
			return DiskPackage.Equals(Point->StorageItem, ESearchCase::CaseSensitive);
		});
		if (!bDeclared && !bOnDisk)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("storageItem")),
				FString::Printf(TEXT("'%s' is not one of the place's storage names"), *Point->StorageItem));
		}
	}

	// Referential integrity — a parent that does not exist is a broken place.
	// A duplicate id would make the builder silently keep only one of them.
	TSet<FString> EntityIds;
	TMap<FString, const FMantleEntity*> EntityById;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity& Entity = Place.Entities[i];
		bool bAlreadyUsed = false;
		EntityIds.Add(Entity.Id, &bAlreadyUsed);
		if (bAlreadyUsed)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("id")),
				FString::Printf(TEXT("'%s' is used by more than one entity; entity ids must be unique"), *Entity.Id));
		}
		else
		{
			EntityById.Add(Entity.Id, &Entity);
		}
	}

	// seats — optional. Sit spots: {entity, position, yaw, style}, each on an entity of this place.
	if (Root->HasField(TEXT("seats")))
	{
		const TArray<TSharedPtr<FJsonValue>>* SeatsArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("seats"), SeatsArray))
		{
			Ctx.Fail(TEXT("/seats"), TEXT("expected an array"));
		}
		else
		{
			if (SeatsArray->Num() > FMantlePlaceLimits::MaxSeatsPerPlace)
			{
				Ctx.Fail(TEXT("/seats"), FString::Printf(TEXT("has %d seats; a place may have at most %d"),
					SeatsArray->Num(), FMantlePlaceLimits::MaxSeatsPerPlace));
			}
			for (int32 i = 0; i < SeatsArray->Num() && i < FMantlePlaceLimits::MaxSeatsPerPlace; ++i)
			{
				const FString Path = Index(TEXT("/seats"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				FMantleSeat Seat;
				if (!(*SeatsArray)[i].IsValid() || !(*SeatsArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					Place.Seats.Add(MoveTemp(Seat));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("entity"), TEXT("position"), TEXT("yaw"), TEXT("style") }, Path);
				if (RequireString(Ctx, *Obj, TEXT("entity"), Path, Seat.Entity) && !EntityIds.Contains(Seat.Entity))
				{
					Ctx.Fail(Join(Path, TEXT("entity")), FString::Printf(TEXT("'%s' does not name any entity in this place"), *Seat.Entity));
				}
				TArray<double> Position;
				if (ReadNumberArray(Ctx, *Obj, TEXT("position"), 3, Path, Position))
				{
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						RangeCheck(Ctx, Position[Axis], -FMantlePlaceLimits::MaxSeatOffset, FMantlePlaceLimits::MaxSeatOffset,
							Index(Join(Path, TEXT("position")), Axis));
					}
					Seat.Position = FVector(Position[0], Position[1], Position[2]);
				}
				double Yaw = 0.0;
				if (RequireNumber(Ctx, *Obj, TEXT("yaw"), Path, Yaw))
				{
					RangeCheck(Ctx, Yaw, -360.0, 360.0, Join(Path, TEXT("yaw")));
					Seat.Yaw = Yaw;
				}
				FString Style;
				if (RequireString(Ctx, *Obj, TEXT("style"), Path, Style) && !MantleParseSeatStyle(Style, Seat.Style))
				{
					Ctx.Fail(Join(Path, TEXT("style")), FString::Printf(TEXT("'%s' is not a seat style; the only one is 'bench'"), *Style));
				}
				Place.Seats.Add(MoveTemp(Seat));
			}
		}
	}

	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity& Entity = Place.Entities[i];
		if (!Entity.Parent.IsEmpty() && !EntityIds.Contains(Entity.Parent))
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("parent")),
				FString::Printf(TEXT("'%s' does not name any entity in this place"), *Entity.Parent));
		}
	}

	// A part's anchor and highlight are entities of this place, as validate.py's check_interactable_rules and the
	// backend's interactableReferences hold.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity& Entity = Place.Entities[i];
		if (!Entity.Interactable)
		{
			continue;
		}
		const FString PartsPath = Join(Join(Index(TEXT("/entities"), i), TEXT("interactable")), TEXT("parts"));
		for (int32 PartIndex = 0; PartIndex < Entity.Interactable->Parts.Num(); ++PartIndex)
		{
			const FMantleInteractablePartSpec& Part = Entity.Interactable->Parts[PartIndex];
			const FString PartPath = Index(PartsPath, PartIndex);
			if (!Part.AnchorEntity.IsEmpty() && !EntityIds.Contains(Part.AnchorEntity))
			{
				Ctx.Fail(Join(PartPath, TEXT("anchor")),
					FString::Printf(TEXT("'%s' does not name any entity in this place"), *Part.AnchorEntity));
			}
			for (int32 H = 0; H < Part.HighlightEntities.Num(); ++H)
			{
				if (!EntityIds.Contains(Part.HighlightEntities[H]))
				{
					Ctx.Fail(Index(Join(PartPath, TEXT("highlight")), H),
						FString::Printf(TEXT("'%s' does not name any entity in this place"), *Part.HighlightEntities[H]));
				}
			}
		}
	}

	// A parent chain that comes back to itself has no root to attach to. Each entity is
	// walked once, as in the backend's entityIntegrity: a walk per entity is quadratic, and one
	// long chain in a large place would stall every server and client that loads it.
	enum class EWalk : uint8 { OnWalk, Finished };
	TMap<const FMantleEntity*, EWalk> WalkState;
	WalkState.Reserve(EntityById.Num());
	TSet<const FMantleEntity*> OnLoop;
	TArray<const FMantleEntity*> Walk;
	// How many parents each entity has above it.
	TMap<const FMantleEntity*, int32> ParentDepth;
	ParentDepth.Reserve(EntityById.Num());
	for (const TPair<FString, const FMantleEntity*>& Start : EntityById)
	{
		Walk.Reset();
		const FMantleEntity* Current = Start.Value;
		bool bLooped = false;
		while (Current)
		{
			if (const EWalk* State = WalkState.Find(Current))
			{
				bLooped = *State == EWalk::OnWalk;
				break;
			}
			WalkState.Add(Current, EWalk::OnWalk);
			Walk.Add(Current);
			const FMantleEntity* const* Parent =
				Current->Parent.IsEmpty() ? nullptr : EntityById.Find(Current->Parent);
			Current = Parent ? *Parent : nullptr;
		}
		if (bLooped)
		{
			// The walk came back to itself: everything from Current onwards is the loop.
			for (int32 WalkIndex = Walk.IndexOfByKey(Current); WalkIndex < Walk.Num(); ++WalkIndex)
			{
				OnLoop.Add(Walk[WalkIndex]);
			}
		}
		for (const FMantleEntity* Walked : Walk)
		{
			WalkState[Walked] = EWalk::Finished;
		}
		// Outermost first: a parent's depth is known before its child's (a loop's is not, and it is refused as a loop).
		for (int32 WalkIndex = Walk.Num() - 1; WalkIndex >= 0; --WalkIndex)
		{
			const FMantleEntity* Walked = Walk[WalkIndex];
			const FMantleEntity* const* Parent = Walked->Parent.IsEmpty() ? nullptr : EntityById.Find(Walked->Parent);
			ParentDepth.Add(Walked, Parent ? ParentDepth.FindRef(*Parent) + 1 : 0);
		}
	}
	// Reported once a chain, at the first entity past the limit, not at each of the thousands under it.
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleEntity* const* Owner = EntityById.Find(Place.Entities[i].Id);
		if (Owner && ParentDepth.FindRef(*Owner) == FMantlePlaceLimits::MaxParentDepth + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("parent")),
				FString::Printf(TEXT("'%s' has more than %d parents above it; put it under fewer Groups"),
					*Place.Entities[i].Id, FMantlePlaceLimits::MaxParentDepth));
		}
	}
	if (OnLoop.Num() > 0)
	{
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			const FMantleEntity* const* Owner = EntityById.Find(Place.Entities[i].Id);
			if (Owner && OnLoop.Contains(*Owner))
			{
				Ctx.Fail(
					Join(Index(TEXT("/entities"), i), TEXT("parent")),
					FString::Printf(
						TEXT("'%s' is its own ancestor; parents must not form a loop"), *Place.Entities[i].Id));
			}
		}
	}

	// prefabs, optional (#357 gaps 30 and 31): levels from the Prefabs/ folder, each a small list of ordinary entities a server script spawns
	// copies of (Assets:SpawnLevel). Read with the place's own entity reader, one prefab at a time into a scratch place, so every property
	// is checked as the root's are; then the prefab rules, as validate.py's check_prefab_rules and the backend's prefabs hold them: unique
	// names, the piece caps, one root Group, parents within the prefab and without loops, the allowed types, no physics block, interactable
	// parts naming only the prefab's own pieces, and entity ids unique across the place and every prefab. Not ParseCellEntities: a cell's entities have no parent, a prefab's do.
	if (Root->HasField(TEXT("prefabs")))
	{
		const TArray<TSharedPtr<FJsonValue>>* PrefabsArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("prefabs"), PrefabsArray))
		{
			Ctx.Fail(TEXT("/prefabs"), TEXT("expected an array"));
		}
		else
		{
			if (PrefabsArray->Num() > FMantlePlaceLimits::MaxPrefabsPerPlace)
			{
				Ctx.Fail(TEXT("/prefabs"), FString::Printf(TEXT("has %d prefabs; a place may have at most %d"), PrefabsArray->Num(), FMantlePlaceLimits::MaxPrefabsPerPlace));
			}
			// The place's InstancedMesh total goes on through the prefabs: each prefab's instances count once.
			int32 InstanceTotal = 0;
			for (const FMantleEntity& Entity : Place.Entities)
			{
				if (const FMantleInstancedMeshProps* Instanced = Entity.Props.TryGet<FMantleInstancedMeshProps>())
				{
					InstanceTotal += Instanced->Instances.Num();
				}
			}
			bool bInstancesReported = InstanceTotal > FMantlePlaceLimits::MaxInstancesPerPlace;
			TSet<FString> UsedIds = EntityIds;
			TMap<FString, int32> FirstIndexByName;
			int32 Pieces = 0;
			for (int32 PrefabIndex = 0; PrefabIndex < PrefabsArray->Num(); ++PrefabIndex)
			{
				const FString PrefabPath = Index(TEXT("/prefabs"), PrefabIndex);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (!(*PrefabsArray)[PrefabIndex].IsValid() || !(*PrefabsArray)[PrefabIndex]->TryGetObject(Obj))
				{
					Ctx.Fail(PrefabPath, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("id"), TEXT("name"), TEXT("entities") }, PrefabPath);
				FMantlePrefab Prefab;
				if (RequireString(Ctx, *Obj, TEXT("id"), PrefabPath, Prefab.Id))
				{
					bool bIdOk = Prefab.Id.StartsWith(TEXT("pfb_"), ESearchCase::CaseSensitive) && Prefab.Id.Len() > 4 && Prefab.Id.Len() <= 44;
					for (int32 Char = 4; bIdOk && Char < Prefab.Id.Len(); ++Char)
					{
						const TCHAR C = Prefab.Id[Char];
						bIdOk = (C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('0') && C <= TEXT('9')) || C == TEXT('_');
					}
					if (!bIdOk)
					{
						Ctx.Fail(Join(PrefabPath, TEXT("id")), FString::Printf(TEXT("'%s' is not a prefab id (pfb_ and 1 to 40 of a-z, 0-9 and _)"), *Prefab.Id));
					}
				}
				if (RequireString(Ctx, *Obj, TEXT("name"), PrefabPath, Prefab.Name))
				{
					const int32 NameLength = FMantlePlaceParser::CodePointLength(Prefab.Name);
					if (NameLength < 1 || NameLength > FMantlePlaceLimits::MaxEntityNameLength)
					{
						Ctx.Fail(Join(PrefabPath, TEXT("name")), FString::Printf(TEXT("must be 1 to %d characters"), FMantlePlaceLimits::MaxEntityNameLength));
					}
					else if (const int32* First = FirstIndexByName.Find(Prefab.Name))
					{
						Ctx.Fail(Join(PrefabPath, TEXT("name")), FString::Printf(TEXT("'%s' is the name of prefabs/%d too; prefab names must be unique"), *Prefab.Name, *First));
					}
					else
					{
						FirstIndexByName.Add(Prefab.Name, PrefabIndex);
					}
				}
				const FString EntitiesPath = Join(PrefabPath, TEXT("entities"));
				const TArray<TSharedPtr<FJsonValue>>* PieceArray = nullptr;
				if (!(*Obj)->TryGetArrayField(TEXT("entities"), PieceArray))
				{
					Ctx.Fail(EntitiesPath, TEXT("required array is missing"));
					Place.Prefabs.Add(MoveTemp(Prefab));
					continue;
				}
				if (PieceArray->IsEmpty())
				{
					Ctx.Fail(EntitiesPath, TEXT("a prefab holds at least one entity"));
				}
				else if (PieceArray->Num() > FMantlePlaceLimits::MaxPiecesPerPrefab)
				{
					Ctx.Fail(EntitiesPath, FString::Printf(TEXT("has %d pieces; a prefab holds at most %d"), PieceArray->Num(), FMantlePlaceLimits::MaxPiecesPerPrefab));
				}
				// Each piece through the place's own reader. A piece that fails to parse is left out, so its source index is kept beside it.
				FMantlePlace Scratch;
				TArray<int32> SourceIndex;
				for (int32 i = 0; i < PieceArray->Num(); ++i)
				{
					const FString Path = Index(EntitiesPath, i);
					if (++Pieces == FMantlePlaceLimits::MaxPrefabPiecesPerPlace + 1)
					{
						Ctx.Fail(Path, FString::Printf(TEXT("brings the place's prefabs to %d pieces; a place's prefabs hold at most %d together"), Pieces, FMantlePlaceLimits::MaxPrefabPiecesPerPlace));
					}
					const TSharedPtr<FJsonObject>* PieceObj = nullptr;
					if (!(*PieceArray)[i].IsValid() || !(*PieceArray)[i]->TryGetObject(PieceObj))
					{
						Ctx.Fail(Path, TEXT("expected an object"));
						continue;
					}
					const int32 Before = Scratch.Entities.Num();
					ParseEntity(Ctx, *PieceObj, Path, Scratch);
					if (Scratch.Entities.Num() != Before + 1)
					{
						continue;
					}
					SourceIndex.Add(i);
					const FMantleEntity& Piece = Scratch.Entities.Last();
					if (!FMantlePlaceParser::IsPrefabEntityType(Piece.Type))
					{
						Ctx.Fail(Join(Path, TEXT("type")), FString::Printf(TEXT("a prefab can't hold a %s"), MantleEntityTypeToString(Piece.Type)));
					}
					if (MantlePhysicsOf(Piece))
					{
						Ctx.Fail(Join(Join(Path, TEXT("properties")), TEXT("physics")), TEXT("a prefab's pieces have no physics block"));
					}
					if (const FMantleInstancedMeshProps* Instanced = Piece.Props.TryGet<FMantleInstancedMeshProps>())
					{
						InstanceTotal += Instanced->Instances.Num();
						if (!bInstancesReported && InstanceTotal > FMantlePlaceLimits::MaxInstancesPerPlace)
						{
							bInstancesReported = true;
							Ctx.Fail(Join(Join(Path, TEXT("properties")), TEXT("instances")),
								FString::Printf(TEXT("brings the place file to %d instances; the place file holds at most %d (scenery in cell files does not count toward it)"),
									InstanceTotal, FMantlePlaceLimits::MaxInstancesPerPlace));
						}
					}
					bool bAlreadyUsed = false;
					UsedIds.Add(Piece.Id, &bAlreadyUsed);
					if (bAlreadyUsed)
					{
						Ctx.Fail(Join(Path, TEXT("id")), FString::Printf(TEXT("'%s' is used by more than one entity; entity ids must be unique across the place and its prefabs"), *Piece.Id));
					}
				}
				// One root Group; parents within the prefab; no loops (a prefab is at most MaxPiecesPerPrefab, so a walk per piece is bounded).
				TMap<FString, const FMantleEntity*> ById;
				TArray<int32> Roots;
				for (int32 i = 0; i < Scratch.Entities.Num(); ++i)
				{
					ById.FindOrAdd(Scratch.Entities[i].Id, &Scratch.Entities[i]);
					if (Scratch.Entities[i].Parent.IsEmpty())
					{
						Roots.Add(i);
					}
				}
				if (Roots.Num() != 1)
				{
					Ctx.Fail(EntitiesPath, FString::Printf(TEXT("has %d entities without a parent; a prefab has exactly one root, a Group, with every other entity under it"), Roots.Num()));
				}
				else if (Scratch.Entities[Roots[0]].Type != EMantleEntityType::Group)
				{
					Ctx.Fail(Join(Index(EntitiesPath, SourceIndex[Roots[0]]), TEXT("type")), TEXT("a prefab's root (the entity without a parent) is a Group"));
				}
				for (int32 i = 0; i < Scratch.Entities.Num(); ++i)
				{
					const FMantleEntity& Piece = Scratch.Entities[i];
					if (Piece.Parent.IsEmpty())
					{
						continue;
					}
					const FString ParentPath = Join(Index(EntitiesPath, SourceIndex[i]), TEXT("parent"));
					if (!ById.Contains(Piece.Parent))
					{
						Ctx.Fail(ParentPath, FString::Printf(TEXT("'%s' does not name an entity of this prefab"), *Piece.Parent));
						continue;
					}
					const FMantleEntity* Current = ById.FindRef(Piece.Parent);
					for (int32 Step = 0; Current && Step <= Scratch.Entities.Num(); ++Step)
					{
						if (Current->Id == Piece.Id)
						{
							Ctx.Fail(ParentPath, FString::Printf(TEXT("'%s' is its own ancestor; parents must not form a loop"), *Piece.Id));
							break;
						}
						Current = Current->Parent.IsEmpty() ? nullptr : ById.FindRef(Current->Parent);
					}
				}
				// An interactable piece's parts name pieces of the same prefab (the copy's ids are rewritten together).
				for (int32 i = 0; i < Scratch.Entities.Num(); ++i)
				{
					const FMantleEntity& Piece = Scratch.Entities[i];
					if (!Piece.Interactable)
					{
						continue;
					}
					const FString PartsPath = Join(Join(Index(EntitiesPath, SourceIndex[i]), TEXT("interactable")), TEXT("parts"));
					for (int32 PartIndex = 0; PartIndex < Piece.Interactable->Parts.Num(); ++PartIndex)
					{
						const FMantleInteractablePartSpec& Part = Piece.Interactable->Parts[PartIndex];
						const FString PartPath = Index(PartsPath, PartIndex);
						if (!Part.AnchorEntity.IsEmpty() && !ById.Contains(Part.AnchorEntity))
						{
							Ctx.Fail(Join(PartPath, TEXT("anchor")), FString::Printf(TEXT("'%s' does not name an entity of this prefab"), *Part.AnchorEntity));
						}
						for (int32 H = 0; H < Part.HighlightEntities.Num(); ++H)
						{
							if (!ById.Contains(Part.HighlightEntities[H]))
							{
								Ctx.Fail(Index(Join(PartPath, TEXT("highlight")), H),
									FString::Printf(TEXT("'%s' does not name an entity of this prefab"), *Part.HighlightEntities[H]));
							}
						}
					}
				}
				Prefab.Entities = MoveTemp(Scratch.Entities);
				Place.Prefabs.Add(MoveTemp(Prefab));
			}
		}
	}

	// Crowd budgets span entities, so the schema can't hold them: the backend and
	// validate.py apply the same two totals. The error sits on the spawner that goes over.
	int32 CrowdSpawners = 0;
	int32 CrowdNpcs = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleCrowdSpawnerProps* Crowd = Place.Entities[i].Props.TryGet<FMantleCrowdSpawnerProps>();
		if (!Crowd)
		{
			continue;
		}
		if (++CrowdSpawners == FMantlePlaceLimits::MaxCrowdSpawnersPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is CrowdSpawner number %d; a place may have at most %d"),
					CrowdSpawners, FMantlePlaceLimits::MaxCrowdSpawnersPerPlace));
		}
		const int32 Before = CrowdNpcs;
		CrowdNpcs += Crowd->Count;
		if (Before <= FMantlePlaceLimits::MaxCrowdNpcsPerPlace && CrowdNpcs > FMantlePlaceLimits::MaxCrowdNpcsPerPlace)
		{
			Ctx.Fail(
				Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("count")),
				FString::Printf(TEXT("brings the place to %d crowd NPCs; a place may have at most %d"),
					CrowdNpcs, FMantlePlaceLimits::MaxCrowdNpcsPerPlace));
		}
		// A point of interest is another entity of this place, as validate.py and the backend's crowdPoints hold.
		for (int32 PointIndex = 0; PointIndex < Crowd->PointsOfInterest.Num(); ++PointIndex)
		{
			const FString& Target = Crowd->PointsOfInterest[PointIndex].EntityId;
			if (Target.IsEmpty())
			{
				continue; // missing: already reported where it was read
			}
			const FString PointPath = Join(Index(Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("pointsOfInterest")), PointIndex),
				TEXT("entity"));
			const FMantleEntity* const* Found = EntityById.Find(Target);
			if (Target.Equals(Place.Entities[i].Id, ESearchCase::CaseSensitive))
			{
				Ctx.Fail(PointPath, FString::Printf(TEXT("'%s' is this spawner; a point of interest names another entity"), *Target));
			}
			else if (!Found || !(*Found)->Id.Equals(Target, ESearchCase::CaseSensitive))
			{
				Ctx.Fail(PointPath, FString::Printf(TEXT("'%s' does not name any entity in this place"), *Target));
			}
		}
	}

	// Physics bodies span entities too: validate.py's check_physics_total and the backend's
	// physicsTotal apply the same cap, reported at the physics block that crosses it.
	{
		int32 PhysicsObjects = 0;
		for (int32 i = 0; i < Place.Entities.Num(); ++i)
		{
			if (MantlePhysicsOf(Place.Entities[i]) && ++PhysicsObjects == FMantlePlaceLimits::MaxPhysicsObjectsPerPlace + 1)
			{
				Ctx.Fail(
					Join(Join(Index(TEXT("/entities"), i), TEXT("properties")), TEXT("physics")),
					FString::Printf(TEXT("brings the place to %d physics objects; a place holds at most %d"),
						PhysicsObjects, FMantlePlaceLimits::MaxPhysicsObjectsPerPlace));
			}
		}
	}

	// The VehicleSpawn budget, which the schema states in prose: the backend and validate.py
	// report the same spawn, at its type.
	int32 VehicleSpawns = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::VehicleSpawn
			&& ++VehicleSpawns == FMantlePlaceLimits::MaxVehicleSpawnsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is VehicleSpawn number %d; a place may have at most %d"),
					VehicleSpawns, FMantlePlaceLimits::MaxVehicleSpawnsPerPlace));
		}
	}

	// The WeaponSpawn budget, reported like VehicleSpawn's.
	int32 WeaponSpawns = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::WeaponSpawn
			&& ++WeaponSpawns == FMantlePlaceLimits::MaxWeaponSpawnsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is WeaponSpawn number %d; a place may have at most %d"),
					WeaponSpawns, FMantlePlaceLimits::MaxWeaponSpawnsPerPlace));
		}
	}

	// The ScriptPoint budget, reported like WeaponSpawn's.
	int32 ScriptPoints = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::ScriptPoint
			&& ++ScriptPoints == FMantlePlaceLimits::MaxScriptPoints + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is ScriptPoint number %d; a place may have at most %d"),
					ScriptPoints, FMantlePlaceLimits::MaxScriptPoints));
		}
	}

	// The Effect budget, stated in the schema's prose like VehicleSpawn's and reported the same way.
	int32 Effects = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::Effect && ++Effects == FMantlePlaceLimits::MaxEffectsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is Effect number %d; a place may have at most %d"), Effects, FMantlePlaceLimits::MaxEffectsPerPlace));
		}
	}

	// The ReflectionProbe budget, stated in the schema's prose and reported the same way as the Effect's.
	int32 ReflectionProbes = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::ReflectionProbe && ++ReflectionProbes == FMantlePlaceLimits::MaxReflectionProbesPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is ReflectionProbe number %d; a place may have at most %d"),
					ReflectionProbes, FMantlePlaceLimits::MaxReflectionProbesPerPlace));
		}
	}

	// The Text budget, stated in the schema's prose and reported the same way as the Effect's.
	int32 Texts = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		if (Place.Entities[i].Type == EMantleEntityType::Text && ++Texts == FMantlePlaceLimits::MaxTextsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is Text number %d; a place may have at most %d"), Texts, FMantlePlaceLimits::MaxTextsPerPlace));
		}
	}

	// The WaterBody budgets, stated in the schema's prose and reported the same way as the Effect's: the
	// body that crosses the count, and the body that takes the spline points past their total, each at its type.
	int32 WaterBodies = 0;
	int32 WaterSplinePoints = 0;
	bool bWaterPointsReported = false;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleWaterBodyProps* Water = Place.Entities[i].Props.TryGet<FMantleWaterBodyProps>();
		if (!Water)
		{
			continue;
		}
		if (++WaterBodies == FMantlePlaceLimits::MaxWaterBodiesPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is WaterBody number %d; a place may have at most %d"), WaterBodies, FMantlePlaceLimits::MaxWaterBodiesPerPlace));
		}
		WaterSplinePoints += Water->SplinePoints.Num();
		if (WaterSplinePoints > FMantlePlaceLimits::MaxWaterSplinePointsPerPlace && !bWaterPointsReported)
		{
			bWaterPointsReported = true;
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("takes the place's water spline points to %d; a place may have at most %d"),
					WaterSplinePoints, FMantlePlaceLimits::MaxWaterSplinePointsPerPlace));
		}
	}

	// The place-wide Scatter caps, which the schema cannot express: validate.py's check_scatter_rules and the backend's
	// scatterCounts (FMantleScatter::CheckPlaceTotals, the rule a script's change of a Scatter also goes through), reported at
	// the density of the Scatter that crosses a cap. A Scatter already refused on its own is not counted.
	{
		TArray<const FMantleScatterParams*> Scatters;
		for (const FMantleEntity& Entity : Place.Entities)
		{
			Scatters.Add(Entity.Props.TryGet<FMantleScatterParams>());
		}
		int32 BadIndex = INDEX_NONE;
		FString CapError;
		if (!FMantleScatter::CheckPlaceTotals(Scatters, BadIndex, CapError))
		{
			Ctx.Fail(Join(Join(Index(TEXT("/entities"), BadIndex), TEXT("properties")), TEXT("density")), CapError);
		}
	}

	// Constraints span entities: entityA and entityB each name a StaticMesh of this place with
	// a physics block, never the same one, and a place holds at most MaxConstraintsPerPlace, as
	// validate.py's check_constraint_rules and the backend's constraintRules hold them.
	int32 Constraints = 0;
	for (int32 i = 0; i < Place.Entities.Num(); ++i)
	{
		const FMantleConstraintProps* Joint = Place.Entities[i].Props.TryGet<FMantleConstraintProps>();
		if (!Joint)
		{
			continue;
		}
		const FString PropsPath = Join(Index(TEXT("/entities"), i), TEXT("properties"));
		if (++Constraints == FMantlePlaceLimits::MaxConstraintsPerPlace + 1)
		{
			Ctx.Fail(
				Join(Index(TEXT("/entities"), i), TEXT("type")),
				FString::Printf(TEXT("is Constraint number %d; a place may have at most %d"), Constraints, FMantlePlaceLimits::MaxConstraintsPerPlace));
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FString& Id = Side == 0 ? Joint->EntityA : Joint->EntityB;
			if (Id.IsEmpty())
			{
				continue; // entityA missing is reported where it was read; entityB absent is the world
			}
			const FString KeyPath = Join(PropsPath, Side == 0 ? TEXT("entityA") : TEXT("entityB"));
			const FMantleEntity* const* Found = EntityById.Find(Id);
			const bool bSelf = Side == 1 && Id.Equals(Joint->EntityA, ESearchCase::CaseSensitive);
			if (bSelf)
			{
				Ctx.Fail(KeyPath, FString::Printf(
					TEXT("'%s' is entityA too; join two different entities, or leave entityB out to join entityA to the world"), *Id));
			}
			else if (!Found || !(*Found)->Id.Equals(Id, ESearchCase::CaseSensitive))
			{
				Ctx.Fail(KeyPath, FString::Printf(TEXT("'%s' does not name any entity in this place"), *Id));
			}
			else if (!MantlePhysicsOf(**Found))
			{
				Ctx.Fail(KeyPath, FString::Printf(
					TEXT("'%s' is not a StaticMesh with a physics block; a Constraint joins physics entities"), *Id));
			}
		}
	}

	Result.Errors = MoveTemp(Ctx.Errors);
	Result.bSuccess = Result.Errors.Num() == 0;
	return Result;
}


// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantlePlaceParserCellsPrivate
{
	/**
	 * The rules a cell file adds to a root entity (cells-format.md 6.2): the entity types a cell may hold, what it must not have, a drawDistance, an
	 * InstancedMesh anchored at a whole-cm location, and every uploaded id it names listed in the root's manifest with the right kind.
	 */
	void CheckCellEntity(FParseContext& Ctx, const FMantleEntity& Entity, const FString& Path, const TMap<FString, EMantleAssetKind>& RootAssets)
	{
		const FMantleStaticMeshProps* Mesh = MantleMeshPropsOf(Entity);
		if (!Mesh)
		{
			Ctx.Fail(Join(Path, TEXT("type")), TEXT("a cell file holds StaticMesh and InstancedMesh entities only"));
			return;
		}
		if (!Entity.Parent.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("parent")), TEXT("a cell entity has no parent (it is written with its world transform)"));
		}
		if (!Entity.Tags.IsEmpty())
		{
			Ctx.Fail(Join(Path, TEXT("tags")), TEXT("a cell entity has no tags"));
		}
		if (Entity.bDynamic)
		{
			Ctx.Fail(Join(Path, TEXT("dynamic")), TEXT("a cell entity is not dynamic and has no physics block"));
		}
		if (Entity.Interactable.IsSet())
		{
			Ctx.Fail(Join(Path, TEXT("interactable")), TEXT("a cell entity is not interactable"));
		}
		const FString PropsPath = Join(Path, TEXT("properties"));
		if (!(Mesh->DrawDistance > 0.0))
		{
			Ctx.Fail(Join(PropsPath, TEXT("drawDistance")), TEXT("a cell entity gives a drawDistance"));
		}
		if (Entity.Props.IsType<FMantleInstancedMeshProps>())
		{
			// The anchor keeps every instance close to its own cell: a whole-cm location, no rotation, unit scale.
			const FVector Location = Entity.Transform.GetLocation();
			if (!Entity.Transform.GetRotation().IsIdentity(KINDA_SMALL_NUMBER) || !Entity.Transform.GetScale3D().Equals(FVector::OneVector))
			{
				Ctx.Fail(Join(Path, TEXT("transform")), TEXT("an InstancedMesh in a cell is anchored at a location only (rotation [0, 0, 0], scale [1, 1, 1])"));
			}
			else if (Location.X != FMath::RoundToDouble(Location.X) || Location.Y != FMath::RoundToDouble(Location.Y) || Location.Z != FMath::RoundToDouble(Location.Z))
			{
				Ctx.Fail(Join(Join(Path, TEXT("transform")), TEXT("location")), TEXT("an InstancedMesh's anchor in a cell is a whole number of cm on each axis"));
			}
		}

		const auto CheckListed = [&Ctx, &RootAssets](const FString& Id, const EMantleAssetKind Want, const FString& IdPath)
		{
			if (!FMantlePlaceAssets::IsUploadedId(Id))
			{
				return;
			}
			const EMantleAssetKind* Listed = RootAssets.Find(Id);
			if (!Listed)
			{
				Ctx.Fail(IdPath, FString::Printf(TEXT("'%s' is not in the place's assets; a cell names only assets the place lists"), *Id));
			}
			else if (*Listed != Want)
			{
				Ctx.Fail(IdPath, FString::Printf(TEXT("'%s' is listed as another kind of asset"), *Id));
			}
		};
		CheckListed(Mesh->Mesh, EMantleAssetKind::StaticMesh, Join(PropsPath, TEXT("mesh")));
		for (int32 Slot = 0; Slot < Mesh->Materials.Num(); ++Slot)
		{
			CheckListed(Mesh->Materials[Slot], EMantleAssetKind::Material, Index(Join(PropsPath, TEXT("materials")), Slot));
		}
	}
}

bool FMantlePlaceParser::ParseCellEntities(const FString& Json, const TMap<FString, EMantleAssetKind>& RootAssets, TArray<FMantleEntity>& OutEntities, TArray<FMantleParseError>& OutErrors)
{
	FParseContext Ctx;

	TSharedPtr<FJsonObject> Doc;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Doc) || !Doc.IsValid())
	{
		OutErrors.Add(FMantleParseError{ TEXT(""), TEXT("not valid JSON") });
		return false;
	}
	RequireNoUnknownKeys(Ctx, Doc, { TEXT("version"), TEXT("entities") }, TEXT(""));

	double Version = 0.0;
	if (!Doc->TryGetNumberField(TEXT("version"), Version))
	{
		Ctx.Fail(TEXT("/version"), TEXT("required integer is missing"));
	}
	else if (Version != 1.0)
	{
		Ctx.Fail(TEXT("/version"), FString::Printf(TEXT("is cell file version %g; this game reads version 1. Update Mantle to open this place."), Version));
	}

	const TArray<TSharedPtr<FJsonValue>>* EntitiesArray = nullptr;
	if (!Doc->TryGetArrayField(TEXT("entities"), EntitiesArray))
	{
		Ctx.Fail(TEXT("/entities"), TEXT("required array is missing"));
	}
	else if (EntitiesArray->IsEmpty())
	{
		Ctx.Fail(TEXT("/entities"), TEXT("a cell file holds at least one entity"));
	}
	else
	{
		// The place's own entity reader, one entity at a time into a place of its own, so every property is checked as it is in the root.
		FMantlePlace Scratch;
		Scratch.Entities.Reserve(EntitiesArray->Num());
		for (int32 i = 0; i < EntitiesArray->Num(); ++i)
		{
			const FString Path = Index(TEXT("/entities"), i);
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*EntitiesArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Path, TEXT("expected an object"));
				continue;
			}
			const int32 Before = Scratch.Entities.Num();
			ParseEntity(Ctx, *Obj, Path, Scratch);
			if (Scratch.Entities.Num() == Before + 1)
			{
				MantlePlaceParserCellsPrivate::CheckCellEntity(Ctx, Scratch.Entities.Last(), Path, RootAssets);
			}
		}
		if (Ctx.Errors.IsEmpty())
		{
			OutEntities.Append(MoveTemp(Scratch.Entities));
		}
	}

	OutErrors.Append(MoveTemp(Ctx.Errors));
	return OutErrors.IsEmpty();
}

FMantleParseResult FMantlePlaceParser::ParseFromFile(const FString& FilePath)
{
	return ParseFromFile(FilePath, TArray<FString>(), /*bAcceptDraftVehicleIds*/ false);
}

FMantleParseResult FMantlePlaceParser::ParseFromFile(const FString& FilePath, const TArray<FString>& DiskScriptPackages, const bool bAcceptDraftVehicleIds)
{
	LLM_SCOPE_BYTAG(Mantle_PlaceParse);
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FilePath))
	{
		FMantleParseResult Result;
		Result.Errors.Add(FMantleParseError{ TEXT(""), FString::Printf(TEXT("could not read '%s'"), *FilePath) });
		return Result;
	}
	return ParseFromString(Json, DiskScriptPackages, bAcceptDraftVehicleIds);
}
