// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParserShared.h"

#include "MantleCrowdWornSlots.h"
#include "MantlePlaceLimits.h"

namespace MantlePlaceParserPrivate
{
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
}
