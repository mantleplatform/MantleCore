// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParserShared.h"

#include "MantleConstraint.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceLimits.h"

namespace MantlePlaceParserPrivate
{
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
