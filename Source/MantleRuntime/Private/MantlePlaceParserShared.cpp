// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParserShared.h"

#include "MantlePlaceLimits.h"

namespace MantlePlaceParserPrivate
{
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

	/** An optional number in [Min, Max]; absent leaves Out alone. */
	void ReadOptionalRange(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Props, const TCHAR* Key, const FString& Path,
		double Min, double Max, double& Out)
	{
		if (Props->HasField(Key) && RequireNumber(Ctx, Props, Key, Path, Out))
		{
			RangeCheck(Ctx, Out, Min, Max, Join(Path, Key));
		}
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
}
