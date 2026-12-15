// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"
#include "MantleCreatorClips.h"
#include "MantlePlacePrefabs.h"
#include "MantleWaterBodyExport.h"
#include "MantleActorDecompose.h"
#include "MantleAssetLibrary.h"
#include "MantleAvatarContract.h"
#include "MantleBrushBake.h"
#include "MantleCableBake.h"
#include "MantleCosmeticExport.h"
#include "MantleEffect.h"
#include "MantleEffectExport.h"
#include "MantleGlbWriter.h"
#include "MantleMeshReduce.h"
#include "MantlePlaceExporter.h"
#include "MantlePlaceSettingsActor.h"
#include "MantleRuntime.h"
#include "MantlePlaceLimits.h"
#include "MantleScatterVolume.h"
#include "MantleSlotSplit.h"
#include "MantleSplineMeshBake.h"
#include "MantleTerrainExport.h"
#include "MantleTerrainGrassExport.h"
#include "MantleVehicleBuiltInMaterials.h"
#include "MantleItemSpawnModel.h"
#include "MantleItemSpawnPoint.h"
#include "MantleVehicleConverter.h"
#include "MantleVehicleLightFinder.h"
#include "MantleVehicleSource.h"
#include "MantleVehicleSpawnPoint.h"
#include "MantleVoxelWorldActor.h"
#include "MantleWeaponSpawnPoint.h"

#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/Skeleton.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureCubeArray.h"
#include "Engine/TextureRenderTarget.h"
#include "Engine/VolumeTexture.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionBumpOffset.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionBreakMaterialAttributes.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMax.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionNormalize.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionPanner.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPerInstanceFadeAmount.h"
#include "Materials/MaterialExpressionPerInstanceRandom.h"
#include "Materials/MaterialExpressionReroute.h"
#include "Materials/MaterialExpressionRotator.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSetMaterialAttributes.h"
#include "Materials/MaterialExpressionStaticBool.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialExpressionStaticSwitch.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "RHIGlobals.h"
#include "RHIShaderPlatform.h"
#include "RHIStrings.h"
#include "ShaderCompiler.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "LayoutUV.h"
#include "MantleGlbWriter.h"
#include "MeshUtilitiesCommon.h"
#include "OverlappingCorners.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNodeWavePlayer.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "StaticMeshResources.h"
#include "StaticMeshComponentLODInfo.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantlePlaceAssetsPrivate
{
	/** Which output of the material a node feeds: it decides which losses a node counts as. */
	enum class ERoot : uint8
	{
		Surface,
		Normal,
		WorldPositionOffset
	};

	bool ClassNamed(const UObject* Object, const TCHAR* Name)
	{
		return Object && Object->GetClass()->GetFName() == FName(Name);
	}

	bool NameHasAny(const FString& Name, std::initializer_list<const TCHAR*> Words)
	{
		for (const TCHAR* Word : Words)
		{
			if (Name.Contains(Word, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	FString Quoted(const UObject* Object)
	{
		return Object ? FString::Printf(TEXT("'%s'"), *Object->GetName()) : FString(TEXT("(none)"));
	}

	FString WithUsers(const FString& Subject, const FString& UsedBy)
	{
		return UsedBy.IsEmpty() ? Subject : FString::Printf(TEXT("%s (%s)"), *Subject, *UsedBy);
	}

	/** 500000 as "500,000". */
	FString Thousands(int64 Value)
	{
		FString Digits = FString::Printf(TEXT("%lld"), FMath::Abs(Value));
		for (int32 Index = Digits.Len() - 3; Index > 0; Index -= 3)
		{
			Digits.InsertAt(Index, TEXT(','));
		}
		return Value < 0 ? TEXT("-") + Digits : Digits;
	}

	FString SizeText(int32 Width, int32 Height)
	{
		// A superscript two for a square, as the plan's messages read ("downscaled to 2048 squared").
		return Width == Height ? FString::Printf(TEXT("%d\u00B2"), Width) : FString::Printf(TEXT("%dx%d"), Width, Height);
	}

	/** #628: a node whose value belongs to one instance of a mesh, which a bake has none of. */
	bool IsPerInstanceNode(const UMaterialExpression* Expression)
	{
		return Expression
			&& (Expression->IsA<UMaterialExpressionPerInstanceRandom>() || Expression->IsA<UMaterialExpressionPerInstanceCustomData>()
				|| Expression->IsA<UMaterialExpressionPerInstanceCustomData3Vector>() || Expression->IsA<UMaterialExpressionPerInstanceFadeAmount>());
	}

	/**
	 * A node that has a value only inside a decal: Decal Lifetime Opacity reads 0 anywhere else (MaterialTemplate.ush, so a decal
	 * that fades by it bakes see-through), and Decal Mipmap Level and Decal Derivative don't compile outside the decal domain
	 * (HLSLMaterialTranslator.cpp, TextureDecalMipmapLevel and TextureDecalDerivative). Decal Color reads white outside a decal, its default.
	 * By class name: the engine doesn't export these classes, so their StaticClass can't be linked from here.
	 */
	enum class EDecalOnlyNode : uint8 { None, LifetimeOpacity, MipmapLevel, Derivative };

	EDecalOnlyNode DecalOnlyNodeOf(const UMaterialExpression* Expression)
	{
		const FName Class = Expression ? Expression->GetClass()->GetFName() : NAME_None;
		if (Class == TEXT("MaterialExpressionDecalLifetimeOpacity"))
		{
			return EDecalOnlyNode::LifetimeOpacity;
		}
		if (Class == TEXT("MaterialExpressionDecalMipmapLevel"))
		{
			return EDecalOnlyNode::MipmapLevel;
		}
		if (Class == TEXT("MaterialExpressionDecalDerivative"))
		{
			return EDecalOnlyNode::Derivative;
		}
		return EDecalOnlyNode::None;
	}

	/**
	 * A node that reads a second UV set (UV1 or higher): a Texture Coordinate with that index, or a node whose UV input is
	 * unwired and set to that index. The bake card has UV0 only (MakeBakeCard), and the engine's bake fills a missing set
	 * with the last one it has (MaterialRenderItem.cpp), so what UV1 places is baked by UV0 instead.
	 */
	bool ReadsSecondUv(const UMaterialExpression* Expression)
	{
		if (const UMaterialExpressionTextureCoordinate* Coordinate = Cast<UMaterialExpressionTextureCoordinate>(Expression))
		{
			return Coordinate->CoordinateIndex > 0;
		}
		if (const UMaterialExpressionTextureSample* Sample = Cast<UMaterialExpressionTextureSample>(Expression))
		{
			return !Sample->Coordinates.Expression && Sample->ConstCoordinate > 0;
		}
		if (const UMaterialExpressionPanner* Panner = Cast<UMaterialExpressionPanner>(Expression))
		{
			return !Panner->Coordinate.Expression && Panner->ConstCoordinate > 0;
		}
		if (const UMaterialExpressionRotator* Rotator = Cast<UMaterialExpressionRotator>(Expression))
		{
			return !Rotator->Coordinate.Expression && Rotator->ConstCoordinate > 0;
		}
		if (const UMaterialExpressionBumpOffset* Bump = Cast<UMaterialExpressionBumpOffset>(Expression))
		{
			return !Bump->Coordinate.Expression && Bump->ConstCoordinate > 0;
		}
		return false;
	}

	/** The material walk's step budget: a graph with more nodes than this is not read to the end (LargeGraph). */
	constexpr int32 WalkBudget = 50000;

	/**
	 * A function whose World Position only works out a fade by camera distance (CameraDepthFade, which the engine's WorldGridMaterial
	 * uses to pick its grid scale): that position maps no texture by the world, so it is no world-aligned mapping.
	 */
	bool IsDistanceFadeFunction(const UMaterialFunctionInterface* Function)
	{
		return Function && Function->GetOutermost()->GetName().EndsWith(TEXT("/CameraDepthFade"), ESearchCase::IgnoreCase);
	}

	/**
	 * A texture the bake sees as one image though it holds several: a UDIM (more than one block), a cube, an array or a volume
	 * texture. The converter refuses these as plain textures for the same reason (SourceTexturePng).
	 */
	bool IsMultiTileTexture(const UTexture* Texture)
	{
		return Texture
			&& (Texture->IsA<UTexture2DArray>() || Texture->IsA<UTextureCube>() || Texture->IsA<UTextureCubeArray>() || Texture->IsA<UVolumeTexture>()
				|| (Texture->Source.IsValid() && (Texture->Source.GetNumBlocks() > 1 || Texture->Source.GetNumSlices() > 1)));
	}

	struct FWalk
	{
		const UMaterialInterface* Context = nullptr;
		FMantleMaterialAnalysis* Out = nullptr;
		bool bTranslucent = false;
		TSet<TPair<const UMaterialExpression*, uint8>> Visited;
		TSet<const UObject*> Dependencies;
		TSet<const UTexture*> Textures;
		TSet<const UTexture*> NormalTextures;
		int32 Budget = WalkBudget;

		/** How many distance-fade functions the walk is inside (IsDistanceFadeFunction): a World Position there is not a world mapping. */
		int32 FadeDepth = 0;

		/** Vertex Color's RGB reached from the base color through Multiply and reroute nodes only (#471). */
		bool bBaseColorTint = false;

		void AddDependency(const UObject* Object)
		{
			if (Object && !Dependencies.Contains(Object))
			{
				Dependencies.Add(Object);
				Out->Dependencies.Add(const_cast<UObject*>(Object));
			}
		}

		void Flag(EMantleMaterialLoss Loss)
		{
			Out->Losses |= Loss;
		}

		/** A texture an output uses that is not walked (one #533 carries): a dependency and one of the material's textures. */
		void AddTexture(UTexture* Texture)
		{
			if (!Texture)
			{
				return;
			}
			AddDependency(Texture);
			if (!Textures.Contains(Texture))
			{
				Textures.Add(Texture);
				Out->Textures.Add(Texture);
			}
		}

		/** Every asset an expression's own properties point at (textures, functions, parameter collections, fonts). */
		void CollectReferences(const UMaterialExpression* Expression)
		{
			for (TFieldIterator<FObjectPropertyBase> It(Expression->GetClass()); It; ++It)
			{
				const UObject* Value = It->GetObjectPropertyValue_InContainer(Expression);
				if (Value && Value->IsAsset())
				{
					AddDependency(Value);
				}
			}
		}

		UTexture* ResolveTexture(const UMaterialExpressionTextureBase* Sample) const
		{
			if (const UMaterialExpressionTextureSampleParameter* Parameter = Cast<UMaterialExpressionTextureSampleParameter>(Sample))
			{
				UTexture* Value = nullptr;
				if (Context->GetTextureParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), Value) && Value)
				{
					return Value;
				}
			}
			return Sample->Texture;
		}

		void WalkInput(const FExpressionInput* Input, ERoot Root)
		{
			if (Input && Input->Expression)
			{
				Walk(Input->Expression, Root);
			}
		}

		/**
		 * The base color (#471): Vertex Color's RGB reached through Multiply and reroute nodes only is a
		 * tint the material document carries (vertexColor multiplyBaseColor), so it is noted, not walked
		 * as a loss. Everything else on the way is walked as usual; a Multiply the chain passes through is
		 * not marked visited, so reaching it from another output still walks (and counts) its vertex color.
		 */
		void WalkBaseColor(const FExpressionInput* Input)
		{
			if (!Input || !Input->Expression || --Budget < 0)
			{
				return;
			}
			const UMaterialExpression* Expression = Input->Expression;
			if (Expression->IsA<UMaterialExpressionVertexColor>() && Input->OutputIndex == 0)
			{
				bBaseColorTint = true;
				return;
			}
			if (const UMaterialExpressionMultiply* Multiply = Cast<UMaterialExpressionMultiply>(Expression))
			{
				WalkBaseColor(&Multiply->A);
				WalkBaseColor(&Multiply->B);
				return;
			}
			if (const UMaterialExpressionReroute* Reroute = Cast<UMaterialExpressionReroute>(Expression))
			{
				WalkBaseColor(&Reroute->Input);
				return;
			}
			Walk(Expression, ERoot::Surface);
		}

		/** A function's outputs: what a call can reach inside it. */
		void WalkFunction(const UMaterialFunctionInterface* Function, ERoot Root)
		{
			if (!Function)
			{
				return;
			}
			AddDependency(Function);
			for (const TObjectPtr<UMaterialExpression>& Inner : Function->GetExpressions())
			{
				if (ClassNamed(Inner, TEXT("MaterialExpressionFunctionOutput")))
				{
					Walk(Inner, Root);
				}
			}
		}

		void Walk(const UMaterialExpression* Expression, ERoot Root)
		{
			if (!Expression || --Budget < 0)
			{
				return;
			}
			const TPair<const UMaterialExpression*, uint8> Key(Expression, static_cast<uint8>(Root));
			if (Visited.Contains(Key))
			{
				return;
			}
			Visited.Add(Key);
			CollectReferences(Expression);

			const bool bFlattened = Root != ERoot::WorldPositionOffset;
			if (bFlattened)
			{
				// Not part of the chain below: a panner or texture sample reading UV1 is flagged there too (animation, a texture).
				if (ReadsSecondUv(Expression))
				{
					Flag(EMantleMaterialLoss::SecondUv);
				}
				// A Material Parameter Collection value: the bake reads the collection's saved value, not what a Blueprint sets at runtime.
				if (Expression->IsA<UMaterialExpressionCollectionParameter>())
				{
					Flag(EMantleMaterialLoss::ParameterCollection);
				}
				if (Expression->IsA<UMaterialExpressionTime>() || Expression->IsA<UMaterialExpressionPanner>() || Expression->IsA<UMaterialExpressionRotator>())
				{
					Flag(EMantleMaterialLoss::Animation);
				}
				else if (Expression->IsA<UMaterialExpressionVertexColor>())
				{
					Flag(EMantleMaterialLoss::VertexColor);
				}
				else if (Expression->IsA<UMaterialExpressionWorldPosition>())
				{
					if (FadeDepth == 0)
					{
						Flag(EMantleMaterialLoss::WorldAligned);
					}
				}
				else if (Expression->IsA<UMaterialExpressionBumpOffset>())
				{
					Flag(EMantleMaterialLoss::Parallax);
				}
				else if (IsPerInstanceNode(Expression))
				{
					// #628: no loss to flag; the bake is made at a representative value (NeutralizePerInstanceValues).
					Out->bPerInstanceVariation = true;
				}
				else if (const UMaterialExpressionTextureBase* Sample = Cast<UMaterialExpressionTextureBase>(Expression))
				{
					if (UTexture* Texture = ResolveTexture(Sample))
					{
						AddTexture(Texture);
						if (Texture->IsA<UTextureRenderTarget>())
						{
							Flag(EMantleMaterialLoss::RenderTarget);
						}
						else if (IsMultiTileTexture(Texture))
						{
							Flag(EMantleMaterialLoss::MultiTileTexture);
						}
						if (Root == ERoot::Normal && Texture->IsNormalMap())
						{
							NormalTextures.Add(Texture);
						}
					}
				}
			}

			if (const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
			{
				if (bFlattened && Call->MaterialFunction)
				{
					const FString Name = Call->MaterialFunction->GetName();
					if (NameHasAny(Name, { TEXT("Flipbook"), TEXT("SubUV") }))
					{
						Flag(EMantleMaterialLoss::Animation);
					}
					if (NameHasAny(Name, { TEXT("WorldAligned"), TEXT("Triplanar"), TEXT("WorldCoordinate3Way"), TEXT("TriPlanar") }))
					{
						Flag(EMantleMaterialLoss::WorldAligned);
					}
					if (NameHasAny(Name, { TEXT("Parallax"), TEXT("POM") }))
					{
						Flag(EMantleMaterialLoss::Parallax);
					}
				}
				const int32 FadeStep = IsDistanceFadeFunction(Call->MaterialFunction) ? 1 : 0;
				FadeDepth += FadeStep;
				WalkFunction(Call->MaterialFunction, Root);
				FadeDepth -= FadeStep;
			}

			// A static switch keeps only the branch the material (instance) selects.
			if (const UMaterialExpressionStaticSwitchParameter* SwitchParameter = Cast<UMaterialExpressionStaticSwitchParameter>(Expression))
			{
				bool bValue = SwitchParameter->DefaultValue != 0;
				bool bFound = false;
				FGuid Guid;
				if (Context->GetStaticSwitchParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(SwitchParameter->ParameterName)), bFound, Guid))
				{
					bValue = bFound;
				}
				WalkInput(bValue ? &SwitchParameter->A : &SwitchParameter->B, Root);
				return;
			}
			if (const UMaterialExpressionStaticSwitch* Switch = Cast<UMaterialExpressionStaticSwitch>(Expression))
			{
				if (Switch->Value.Expression)
				{
					Walk(Switch->Value.Expression, Root);
					WalkInput(&Switch->A, Root);
					WalkInput(&Switch->B, Root);
				}
				else
				{
					WalkInput(Switch->DefaultValue ? &Switch->A : &Switch->B, Root);
				}
				return;
			}

			// A named reroute's usage continues at its declaration.
			if (ClassNamed(Expression, TEXT("MaterialExpressionNamedRerouteUsage")))
			{
				if (const FObjectPropertyBase* Declaration = FindFProperty<FObjectPropertyBase>(Expression->GetClass(), TEXT("Declaration")))
				{
					Walk(Cast<UMaterialExpression>(Declaration->GetObjectPropertyValue_InContainer(Expression)), Root);
				}
			}

			// Make/Set Material Attributes carry every output as a named input.
			const bool bAttributes = ClassNamed(Expression, TEXT("MaterialExpressionMakeMaterialAttributes"))
				|| ClassNamed(Expression, TEXT("MaterialExpressionSetMaterialAttributes"));
			UMaterialExpression* Mutable = const_cast<UMaterialExpression*>(Expression);
			for (FExpressionInputIterator It{ Mutable }; It; ++It)
			{
				const FExpressionInput* Input = It.Input;
				const int32 Index = It.Index;
				if (!Input->Expression)
				{
					continue;
				}
				ERoot InputRoot = Root;
				if (bAttributes)
				{
					const FString Name = Mutable->GetInputName(Index).ToString();
					if (NameHasAny(Name, { TEXT("World Position Offset"), TEXT("WorldPositionOffset") }))
					{
						Flag(EMantleMaterialLoss::WorldPositionOffset);
						InputRoot = ERoot::WorldPositionOffset;
					}
					else if (NameHasAny(Name, { TEXT("Pixel Depth Offset"), TEXT("PixelDepthOffset") }))
					{
						Flag(EMantleMaterialLoss::PixelDepthOffset);
					}
					else if (NameHasAny(Name, { TEXT("Refraction") }))
					{
						if (bTranslucent)
						{
							Flag(EMantleMaterialLoss::Refraction);
						}
					}
					else if (NameHasAny(Name, { TEXT("Displacement") }))
					{
						Flag(EMantleMaterialLoss::Displacement);
					}
					else if (NameHasAny(Name, { TEXT("Normal") }))
					{
						InputRoot = ERoot::Normal;
					}
					else if (Root == ERoot::Surface && NameHasAny(Name, { TEXT("BaseColor"), TEXT("Base Color") }))
					{
						WalkBaseColor(Input);
						continue;
					}
				}
				Walk(Input->Expression, InputRoot);
			}
		}
	};

	// ---- #533: the patterns the material document carries beyond the bake ----------------------------------

	const TCHAR* const SimpleGrassWindPath = TEXT("/Engine/Functions/Engine_MaterialFunctions01/WorldPositionOffset/SimpleGrassWind");
	const TCHAR* const WorldAlignedTexturePath = TEXT("/Engine/Functions/Engine_MaterialFunctions01/Texturing/WorldAlignedTexture");
	const TCHAR* const WorldAlignedNormalPath = TEXT("/Engine/Functions/Engine_MaterialFunctions01/Texturing/WorldAlignedNormal");

	/** The schema's #533 bounds (schema/material.schema.json). */
	constexpr double MaxPanSpeed = 10.0;
	constexpr double MaxWindValue = 4.0;
	constexpr double MinTileSize = 1.0;
	constexpr double MaxTileSize = 100000.0;
	constexpr double MinContrast = 1.0;
	constexpr double MaxContrast = 16.0;

	/** The node an input reads through reroutes, and which of its outputs; null when nothing is connected. */
	const UMaterialExpression* Follow(const FExpressionInput* Input, int32& OutOutput)
	{
		for (int32 Depth = 0; Input && Input->Expression && Depth < 32; ++Depth)
		{
			if (const UMaterialExpressionReroute* Reroute = Cast<UMaterialExpressionReroute>(Input->Expression))
			{
				Input = &Reroute->Input;
				continue;
			}
			OutOutput = Input->OutputIndex;
			return Input->Expression;
		}
		OutOutput = 0;
		return nullptr;
	}

	/** 'r', 'g', 'b' or 'a' for a one-channel output, 'c' for RGB, 'x' for all four (or an unmasked output), 0 otherwise. */
	TCHAR OutputChannel(const UMaterialExpression* Expression, const int32 Output)
	{
		if (!Expression || !Expression->Outputs.IsValidIndex(Output))
		{
			return 0;
		}
		const FExpressionOutput& Out = Expression->Outputs[Output];
		if (!Out.Mask)
		{
			return TEXT('x');
		}
		const int32 Count = (Out.MaskR ? 1 : 0) + (Out.MaskG ? 1 : 0) + (Out.MaskB ? 1 : 0) + (Out.MaskA ? 1 : 0);
		if (Count == 1)
		{
			return Out.MaskR ? TEXT('r') : Out.MaskG ? TEXT('g') : Out.MaskB ? TEXT('b') : TEXT('a');
		}
		if (Count == 3 && Out.MaskR && Out.MaskG && Out.MaskB)
		{
			return TEXT('c');
		}
		return Count == 4 ? TEXT('x') : 0;
	}

	/** The one channel a Component Mask keeps ('r', 'g', 'b', 'a'), or 0 when it keeps another number. */
	TCHAR MaskChannel(const UMaterialExpressionComponentMask* Mask)
	{
		const int32 Count = (Mask->R ? 1 : 0) + (Mask->G ? 1 : 0) + (Mask->B ? 1 : 0) + (Mask->A ? 1 : 0);
		return Count != 1 ? 0 : Mask->R ? TEXT('r') : Mask->G ? TEXT('g') : Mask->B ? TEXT('b') : TEXT('a');
	}

	/** A constant, or a scalar parameter as Context sets it. */
	bool ConstantScalar(const FExpressionInput* Input, const UMaterialInterface* Context, double& Out)
	{
		int32 Output = 0;
		const UMaterialExpression* Expression = Follow(Input, Output);
		if (const UMaterialExpressionConstant* Constant = Cast<UMaterialExpressionConstant>(Expression))
		{
			Out = Constant->R;
			return true;
		}
		if (const UMaterialExpressionScalarParameter* Parameter = Cast<UMaterialExpressionScalarParameter>(Expression))
		{
			float Value = Parameter->DefaultValue;
			float Set = 0.0f;
			if (Context && Context->GetScalarParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), Set))
			{
				Value = Set;
			}
			Out = Value;
			return true;
		}
		return false;
	}

	/**
	 * The color Input is, when it is one constant color all over the surface: a constant, a scalar or vector parameter as Context sets it,
	 * or a product of those (a color times an intensity). False for anything that can vary or that it cannot read.
	 */
	bool ConstantColor(const FExpressionInput* Input, const UMaterialInterface* Context, double (&Out)[3], const int32 Depth = 0)
	{
		if (Depth > 8)
		{
			return false;
		}
		int32 Output = 0;
		const UMaterialExpression* Expression = Follow(Input, Output);
		if (!Expression)
		{
			return false;
		}
		double Scalar = 0.0;
		if (ConstantScalar(Input, Context, Scalar))
		{
			Out[0] = Out[1] = Out[2] = Scalar;
			return true;
		}
		if (const UMaterialExpressionConstant3Vector* Vector = Cast<UMaterialExpressionConstant3Vector>(Expression))
		{
			Out[0] = Vector->Constant.R;
			Out[1] = Vector->Constant.G;
			Out[2] = Vector->Constant.B;
			return true;
		}
		if (const UMaterialExpressionVectorParameter* Parameter = Cast<UMaterialExpressionVectorParameter>(Expression))
		{
			FLinearColor Value = Parameter->DefaultValue;
			FLinearColor Set;
			if (Context && Context->GetVectorParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), Set))
			{
				Value = Set;
			}
			Out[0] = Value.R;
			Out[1] = Value.G;
			Out[2] = Value.B;
			return true;
		}
		if (const UMaterialExpressionMultiply* Multiply = Cast<UMaterialExpressionMultiply>(Expression))
		{
			double A[3];
			double B[3];
			const bool bA = Multiply->A.Expression ? ConstantColor(&Multiply->A, Context, A, Depth + 1) : (A[0] = A[1] = A[2] = Multiply->ConstA, true);
			const bool bB = Multiply->B.Expression ? ConstantColor(&Multiply->B, Context, B, Depth + 1) : (B[0] = B[1] = B[2] = Multiply->ConstB, true);
			if (!bA || !bB)
			{
				return false;
			}
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				Out[Channel] = A[Channel] * B[Channel];
			}
			return true;
		}
		return false;
	}

	/**
	 * The most Input multiplies what it carries by: the product of the constant colors and intensities on its Multiply chain (a texture
	 * times 4 is 4), looking through reroutes. 1 for anything it cannot read, so it only ever reports what it sees.
	 */
	double MultiplyGain(const FExpressionInput* Input, const UMaterialInterface* Context, const int32 Depth = 0)
	{
		int32 Output = 0;
		const UMaterialExpression* Expression = Depth > 8 ? nullptr : Follow(Input, Output);
		const UMaterialExpressionMultiply* Multiply = Cast<UMaterialExpressionMultiply>(Expression);
		if (!Multiply)
		{
			double Color[3];
			return ConstantColor(Input, Context, Color) ? FMath::Max(1.0, FMath::Max3(Color[0], Color[1], Color[2])) : 1.0;
		}
		const double A = Multiply->A.Expression ? MultiplyGain(&Multiply->A, Context, Depth + 1) : FMath::Max(1.0, static_cast<double>(Multiply->ConstA));
		const double B = Multiply->B.Expression ? MultiplyGain(&Multiply->B, Context, Depth + 1) : FMath::Max(1.0, static_cast<double>(Multiply->ConstB));
		return A * B;
	}

	/** Nothing connected, or a constant or parameter value: no texture, nothing that varies over the surface. */
	bool IsFlat(const FExpressionInput* Input)
	{
		int32 Output = 0;
		const UMaterialExpression* Expression = Follow(Input, Output);
		return !Expression || Expression->IsA<UMaterialExpressionConstant>() || Expression->IsA<UMaterialExpressionConstant3Vector>()
			|| ClassNamed(Expression, TEXT("MaterialExpressionConstant2Vector")) || ClassNamed(Expression, TEXT("MaterialExpressionConstant4Vector"))
			|| Expression->IsA<UMaterialExpressionScalarParameter>() || Expression->IsA<UMaterialExpressionVectorParameter>();
	}

	/**
	 * Whether every pixel of Texture's alpha is (nearly) opaque: a format with no alpha channel is, and an 8-bit color texture is read from its source (every pixel of a
	 * small one, a stride of the big ones, at least 1 in 7). False when it cannot tell (another format, no source): a texture it cannot read is never taken for solid.
	 */
	bool TextureAlphaIsOpaque(UTexture2D* Texture)
	{
		if (!Texture)
		{
			return false;
		}
		if (!Texture->HasAlphaChannel())
		{
			return true;
		}
		static TMap<FGuid, bool> Known;
		const FGuid Id = Texture->Source.GetId();
		if (const bool* Found = Known.Find(Id))
		{
			return *Found;
		}
		bool bOpaque = false;
		const ETextureSourceFormat Format = Texture->Source.GetFormat();
		TArray64<uint8> Pixels;
		if (Format == TSF_BGRA8 && Texture->Source.GetMipData(Pixels, 0))
		{
			bOpaque = true;
			const int64 Count = Pixels.Num() / 4;
			const int64 Stride = Count > 4 * 1024 * 1024 ? 7 : 1;
			for (int64 Pixel = 0; Pixel < Count && bOpaque; Pixel += Stride)
			{
				bOpaque = Pixels[Pixel * 4 + 3] >= 250;
			}
		}
		Known.Add(Id, bOpaque);
		return bOpaque;
	}

	/**
	 * Whether Input is 1 over the whole surface, as far as a plain reading can tell: nothing connected (opacity's default), a constant or scalar parameter of 1
	 * (as Context sets it), the alpha of a texture that has no alpha channel, or a product of such. False for anything that can vary or that it cannot read, so
	 * a material whose opacity is a gradient, a fade, a mask or a node this does not know is never taken for solid.
	 */
	bool IsAlwaysOne(const FExpressionInput* Input, const UMaterialInterface* Context, const int32 Depth = 0)
	{
		constexpr double AlmostOne = 0.999;
		int32 Output = 0;
		const UMaterialExpression* Expression = Follow(Input, Output);
		if (!Expression)
		{
			return true;
		}
		if (Depth > 8)
		{
			return false;
		}
		double Value = 0.0;
		if (ConstantScalar(Input, Context, Value))
		{
			return Value >= AlmostOne;
		}
		if (const UMaterialExpressionMultiply* Multiply = Cast<UMaterialExpressionMultiply>(Expression))
		{
			const auto SideIsOne = [&](const FExpressionInput& Side, const float Const)
			{
				return Side.Expression ? IsAlwaysOne(&Side, Context, Depth + 1) : Const >= AlmostOne;
			};
			return SideIsOne(Multiply->A, Multiply->ConstA) && SideIsOne(Multiply->B, Multiply->ConstB);
		}
		if (const UMaterialExpressionTextureBase* Sample = Cast<UMaterialExpressionTextureBase>(Expression))
		{
			if (OutputChannel(Expression, Output) != TEXT('a'))
			{
				return false;
			}
			UTexture* Texture = Sample->Texture;
			if (const UMaterialExpressionTextureSampleParameter* Parameter = Cast<UMaterialExpressionTextureSampleParameter>(Sample))
			{
				UTexture* Set = nullptr;
				if (Context && Context->GetTextureParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), Set) && Set)
				{
					Texture = Set;
				}
			}
			return TextureAlphaIsOpaque(Cast<UTexture2D>(Texture));
		}
		// Unreal's glTF import (Interchange) makes every material an instance of one master whose Opacity is the glTF body function's: the base color texture's alpha times
		// the base color factor's alpha. A model whose glTF said BLEND for materials that need no blending (common in downloaded cars) comes in as the Blend variant, so a
		// carpet or a seat is translucent in Unreal. It is solid when the factor is 1 and the texture's alpha is.
		if (const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
		{
			if (Context && Call->MaterialFunction && Call->MaterialFunction->GetOutermost()->GetName().StartsWith(TEXT("/InterchangeAssets/gltf/MaterialBodies/"))
				&& Call->FunctionOutputs.IsValidIndex(Output) && Call->FunctionOutputs[Output].Output.OutputName.ToString().Contains(TEXT("Opacity")))
			{
				FLinearColor Factor = FLinearColor::White;
				Context->GetVectorParameterValue(FHashedMaterialParameterInfo(FName(TEXT("BaseColorFactor"))), Factor);
				UTexture* BaseColor = nullptr;
				Context->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(TEXT("BaseColorTexture"))), BaseColor);
				return Factor.A >= AlmostOne && (!BaseColor || TextureAlphaIsOpaque(Cast<UTexture2D>(BaseColor)));
			}
		}
		return false;
	}

	/** A call to the engine function at Path (a package path), and not to an instance of it. */
	const UMaterialExpressionMaterialFunctionCall* CallTo(const UMaterialExpression* Expression, const TCHAR* Path)
	{
		const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression);
		return Call && Call->MaterialFunction && Call->MaterialFunction->GetOutermost()->GetName() == Path ? Call : nullptr;
	}

	const FFunctionExpressionInput* CallInput(const UMaterialExpressionMaterialFunctionCall* Call, const TCHAR* Name)
	{
		for (const FFunctionExpressionInput& Input : Call->FunctionInputs)
		{
			if (Input.Input.InputName == FName(Name))
			{
				return &Input;
			}
		}
		return nullptr;
	}

	bool IsCallOutput(const UMaterialExpressionMaterialFunctionCall* Call, const int32 Output, const TCHAR* Name)
	{
		return Call->FunctionOutputs.IsValidIndex(Output) && Call->FunctionOutputs[Output].Output.OutputName == FName(Name);
	}

	/**
	 * A function call's input as one number: a constant or parameter connected to it (a Constant3Vector or
	 * vector parameter only with equal components), or, unconnected, the function's own default when it has one.
	 */
	bool CallInputValue(const UMaterialExpressionMaterialFunctionCall* Call, const TCHAR* Name, const UMaterialInterface* Context, double& Out)
	{
		const FFunctionExpressionInput* Input = CallInput(Call, Name);
		if (!Input)
		{
			return false;
		}
		if (!Input->Input.Expression)
		{
			const UMaterialExpressionFunctionInput* Declared = Input->ExpressionInput.Get();
			if (!Declared || !Declared->bUsePreviewValueAsDefault || Declared->Preview.Expression)
			{
				return false;
			}
			const FVector4f& Value = Declared->PreviewValue;
			const bool bVector = Declared->InputType == FunctionInput_Vector3 || Declared->InputType == FunctionInput_Vector4;
			if (bVector && !(Value.X == Value.Y && Value.Y == Value.Z))
			{
				return false;
			}
			Out = Value.X;
			return true;
		}
		if (ConstantScalar(&Input->Input, Context, Out))
		{
			return true;
		}
		int32 Output = 0;
		const UMaterialExpression* Expression = Follow(&Input->Input, Output);
		FLinearColor Color = FLinearColor::Black;
		if (const UMaterialExpressionConstant3Vector* Constant = Cast<UMaterialExpressionConstant3Vector>(Expression))
		{
			Color = Constant->Constant;
		}
		else if (const UMaterialExpressionVectorParameter* Parameter = Cast<UMaterialExpressionVectorParameter>(Expression))
		{
			Color = Parameter->DefaultValue;
			if (Context)
			{
				Context->GetVectorParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), Color);
			}
		}
		else
		{
			return false;
		}
		if (!(Color.R == Color.G && Color.G == Color.B))
		{
			return false;
		}
		Out = Color.R;
		return true;
	}

	/** A Texture Sample or Texture Sample Parameter 2D (not a cube, volume or virtual texture sample). */
	const UMaterialExpressionTextureSample* PlainSampleClass(const UMaterialExpression* Expression)
	{
		return Expression && (Expression->GetClass() == UMaterialExpressionTextureSample::StaticClass()
			|| Expression->GetClass() == UMaterialExpressionTextureSampleParameter2D::StaticClass())
			? static_cast<const UMaterialExpressionTextureSample*>(Expression) : nullptr;
	}

	/** A sample's UVs as the first UV set scaled by a Texture Coordinate's tiling (or unconnected, UV 0), no mirroring. */
	bool FirstUVTiling(const FExpressionInput& Coordinates, const uint32 ConstCoordinate, double (&OutTiling)[2])
	{
		if (!Coordinates.Expression)
		{
			OutTiling[0] = OutTiling[1] = 1.0;
			return ConstCoordinate == 0;
		}
		int32 Output = 0;
		const UMaterialExpressionTextureCoordinate* TexCoord = Cast<UMaterialExpressionTextureCoordinate>(Follow(&Coordinates, Output));
		if (!TexCoord || TexCoord->CoordinateIndex != 0 || TexCoord->UnMirrorU || TexCoord->UnMirrorV)
		{
			return false;
		}
		OutTiling[0] = TexCoord->UTiling;
		OutTiling[1] = TexCoord->VTiling;
		return true;
	}

	/** One recognized texture sample: the sample, which of its outputs is read, its texture, its tiling and (panned) speed. */
	struct FRecognizedSample
	{
		const UMaterialExpressionTextureSample* Sample = nullptr;
		TCHAR Channel = 0;
		UTexture* Texture = nullptr;
		double Tiling[2] = { 1.0, 1.0 };
		double Speed[2] = { 0.0, 0.0 };

		/** A constant added to the UVs (read only where the sample is one of several blended; it is not carried). */
		double Offset[2] = { 0.0, 0.0 };

		/** The functions the read went through to reach the sample: dependencies of the material, as its own graph's are. */
		TArray<const UObject*> Functions;
	};

	// ---- A panned sample's UVs, seen through function calls ------------------------------------------------

	/** The calls whose functions a read is inside, outermost first; empty in the material's own graph. */
	using FCallStack = TArray<const UMaterialExpressionMaterialFunctionCall*>;

	/** How many functions deep a read goes (a flow function that calls a helper that calls another is three). */
	constexpr int32 MaxCallDepth = 6;

	/** One number of a UV: Uv times the first UV set's U or V (Axis 0 or 1; -1 when it has none), plus T times Time, plus C. */
	struct FUvLane
	{
		double Uv = 0.0;
		int32 Axis = -1;
		double T = 0.0;
		double C = 0.0;

		bool IsConstant() const
		{
			return Uv == 0.0 && T == 0.0;
		}

		FUvLane Scaled(const double Factor) const
		{
			FUvLane Out = *this;
			Out.Uv *= Factor;
			Out.T *= Factor;
			Out.C *= Factor;
			return Out;
		}
	};

	/** One to four lanes; a scalar (one lane) broadcasts against a wider value, and a lane past the end of a wider one is 0. */
	struct FUvValue
	{
		FUvLane V[4];
		int32 N = 1;

		FUvLane Lane(const int32 Index) const
		{
			if (N == 1)
			{
				return V[0];
			}
			return Index < N ? V[Index] : FUvLane();
		}
	};

	/** A node the read has arrived at, and the calls (functions) it is inside. */
	struct FGraphNode
	{
		const UMaterialExpression* Expression = nullptr;
		int32 Output = 0;
		FCallStack Calls;
	};

	/**
	 * Reads UVs as numbers that are linear in the first UV set and Time (UVs times a tiling, plus Time times a speed), and follows an
	 * output through the nodes that only pass a value on: reroutes, static switches (by the instance's setting, or by a static bool a
	 * function call gives) and function calls (into the function's output, and from a function input out to the call's input, or to
	 * the input's own default). Numbers come from constants, scalar and vector parameters (as the context sets them), Add, Subtract,
	 * Multiply, Divide, Component Mask, Append, Texture Coordinate, Time and a Panner. Anything else ends the read.
	 */
	struct FGraphReader
	{
		const UMaterialInterface* Context = nullptr;
		int32 Budget = 2048;

		/** A Panner was read (a pan with no speed is still a pan, as it always was), and the functions entered. */
		bool bPanner = false;
		TArray<const UObject*> Functions;

		static void ApplyMask(FUvValue& Value, const bool bR, const bool bG, const bool bB, const bool bA)
		{
			FUvValue Masked;
			Masked.N = 0;
			const bool Keep[4] = { bR, bG, bB, bA };
			for (int32 Lane = 0; Lane < 4; ++Lane)
			{
				if (Keep[Lane])
				{
					Masked.V[Masked.N++] = Value.Lane(Lane);
				}
			}
			if (Masked.N > 0)
			{
				Value = Masked;
			}
		}

		bool StaticSwitchSetting(const UMaterialExpressionStaticSwitchParameter* Parameter) const
		{
			bool bValue = Parameter->DefaultValue != 0;
			bool bSet = false;
			FGuid Guid;
			if (Context && Context->GetStaticSwitchParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), bSet, Guid))
			{
				bValue = bSet;
			}
			return bValue;
		}

		/**
		 * The node Input really reads, in the calls it is inside: through reroutes, static switches and function calls. A function
		 * input that nothing is connected to ends the read there (its default is Value's to read). False when nothing is connected,
		 * the function is missing, it is called from itself, or it is deeper than MaxCallDepth.
		 */
		bool Resolve(const FExpressionInput* Input, FCallStack Calls, FGraphNode& Out)
		{
			for (int32 Step = 0; Step < 64; ++Step)
			{
				if (--Budget < 0 || !Input || !Input->Expression)
				{
					return false;
				}
				const UMaterialExpression* Expression = Input->Expression;
				const int32 Output = Input->OutputIndex;
				if (const UMaterialExpressionReroute* Reroute = Cast<UMaterialExpressionReroute>(Expression))
				{
					Input = &Reroute->Input;
					continue;
				}
				if (const UMaterialExpressionFunctionInput* Declared = Cast<UMaterialExpressionFunctionInput>(Expression))
				{
					if (Calls.Num() == 0)
					{
						return false;
					}
					const FFunctionExpressionInput* Given = nullptr;
					for (const FFunctionExpressionInput& Candidate : Calls.Last()->FunctionInputs)
					{
						if (Candidate.ExpressionInput.Get() == Declared || Candidate.Input.InputName == Declared->InputName)
						{
							Given = &Candidate;
							break;
						}
					}
					if (Given && Given->Input.Expression)
					{
						// Out of the function, to what the call connects to the input.
						Calls.RemoveAt(Calls.Num() - 1);
						Input = &Given->Input;
						continue;
					}
					if (Declared->bUsePreviewValueAsDefault && Declared->Preview.Expression)
					{
						Input = &Declared->Preview;
						continue;
					}
					Out.Expression = Declared;
					Out.Output = Output;
					Out.Calls = Calls;
					return true;
				}
				if (const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
				{
					if (!Call->MaterialFunction || !Call->FunctionOutputs.IsValidIndex(Output) || !Call->FunctionOutputs[Output].ExpressionOutput
						|| Calls.Num() >= MaxCallDepth)
					{
						return false;
					}
					for (const UMaterialExpressionMaterialFunctionCall* Open : Calls)
					{
						if (Open->MaterialFunction == Call->MaterialFunction)
						{
							return false;
						}
					}
					const UObject* Entered = Call->MaterialFunction.Get();
					Functions.AddUnique(Entered);
					Calls.Add(Call);
					Input = &Call->FunctionOutputs[Output].ExpressionOutput->A;
					continue;
				}
				if (const UMaterialExpressionStaticSwitchParameter* SwitchParameter = Cast<UMaterialExpressionStaticSwitchParameter>(Expression))
				{
					Input = StaticSwitchSetting(SwitchParameter) ? &SwitchParameter->A : &SwitchParameter->B;
					continue;
				}
				if (const UMaterialExpressionStaticSwitch* Switch = Cast<UMaterialExpressionStaticSwitch>(Expression))
				{
					bool bValue = Switch->DefaultValue != 0;
					if (Switch->Value.Expression && !Bool(&Switch->Value, Calls, bValue))
					{
						return false;
					}
					Input = bValue ? &Switch->A : &Switch->B;
					continue;
				}
				Out.Expression = Expression;
				Out.Output = Output;
				Out.Calls = Calls;
				return true;
			}
			return false;
		}

		/** A static bool: a Static Bool, a Static Bool Parameter as the context sets it, or a function input's own default. */
		bool Bool(const FExpressionInput* Input, const FCallStack& Calls, bool& Out)
		{
			FGraphNode Node;
			if (!Resolve(Input, Calls, Node))
			{
				return false;
			}
			if (const UMaterialExpressionStaticBool* Constant = Cast<UMaterialExpressionStaticBool>(Node.Expression))
			{
				Out = Constant->Value != 0;
				return true;
			}
			if (const UMaterialExpressionStaticBoolParameter* Parameter = Cast<UMaterialExpressionStaticBoolParameter>(Node.Expression))
			{
				bool bValue = Parameter->DefaultValue != 0;
				bool bSet = false;
				FGuid Guid;
				if (Context && Context->GetStaticSwitchParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), bSet, Guid))
				{
					bValue = bSet;
				}
				Out = bValue;
				return true;
			}
			if (const UMaterialExpressionFunctionInput* Declared = Cast<UMaterialExpressionFunctionInput>(Node.Expression))
			{
				if (!Declared->bUsePreviewValueAsDefault)
				{
					return false;
				}
				Out = Declared->PreviewValue.X != 0.0f;
				return true;
			}
			return false;
		}

		/** Input as lanes; unconnected, the constant when there is one (a Multiply's ConstB). */
		bool Number(const FExpressionInput* Input, const bool bHasConstant, const double Constant, const FCallStack& Calls, FUvValue& Out)
		{
			if (!Input || !Input->Expression)
			{
				if (!bHasConstant)
				{
					return false;
				}
				Out = FUvValue();
				Out.V[0].C = Constant;
				return true;
			}
			FGraphNode Node;
			if (!Resolve(Input, Calls, Node) || !Evaluate(Node, Out))
			{
				return false;
			}
			if (Node.Expression->Outputs.IsValidIndex(Node.Output))
			{
				const FExpressionOutput& Pin = Node.Expression->Outputs[Node.Output];
				if (Pin.Mask)
				{
					ApplyMask(Out, Pin.MaskR != 0, Pin.MaskG != 0, Pin.MaskB != 0, Pin.MaskA != 0);
				}
			}
			return true;
		}

		/** Two numbers combined lane by lane: Kind 0 adds, 1 subtracts, 2 multiplies (one side per lane must be a constant), 3 divides (by a constant). */
		bool Combine(const FExpressionInput* A, const double ConstA, const FExpressionInput* B, const double ConstB, const FCallStack& Calls, const int32 Kind,
			FUvValue& Out)
		{
			FUvValue Left, Right;
			if (!Number(A, true, ConstA, Calls, Left) || !Number(B, true, ConstB, Calls, Right))
			{
				return false;
			}
			Out = FUvValue();
			Out.N = FMath::Max(Left.N, Right.N);
			for (int32 Index = 0; Index < Out.N; ++Index)
			{
				const FUvLane L = Left.Lane(Index);
				const FUvLane R = Right.Lane(Index);
				if (Kind <= 1)
				{
					const double Sign = Kind == 0 ? 1.0 : -1.0;
					if (L.Uv != 0.0 && R.Uv != 0.0 && L.Axis != R.Axis)
					{
						return false;
					}
					FUvLane Sum;
					Sum.Uv = L.Uv + Sign * R.Uv;
					Sum.Axis = L.Uv != 0.0 ? L.Axis : R.Axis;
					Sum.T = L.T + Sign * R.T;
					Sum.C = L.C + Sign * R.C;
					Out.V[Index] = Sum;
				}
				else if (Kind == 3)
				{
					if (!R.IsConstant() || FMath::Abs(R.C) <= UE_DOUBLE_SMALL_NUMBER)
					{
						return false;
					}
					Out.V[Index] = L.Scaled(1.0 / R.C);
				}
				else if (R.IsConstant())
				{
					Out.V[Index] = L.Scaled(R.C);
				}
				else if (L.IsConstant())
				{
					Out.V[Index] = R.Scaled(L.C);
				}
				else
				{
					return false;
				}
			}
			return true;
		}

		/** The node's own value (its output pin's mask is applied by Number). */
		bool Evaluate(const FGraphNode& Node, FUvValue& Out)
		{
			if (--Budget < 0)
			{
				return false;
			}
			const UMaterialExpression* Expression = Node.Expression;
			const FCallStack& Calls = Node.Calls;
			Out = FUvValue();
			if (const UMaterialExpressionConstant* Constant = Cast<UMaterialExpressionConstant>(Expression))
			{
				Out.V[0].C = Constant->R;
				return true;
			}
			if (const UMaterialExpressionConstant2Vector* Constant2 = Cast<UMaterialExpressionConstant2Vector>(Expression))
			{
				Out.N = 2;
				Out.V[0].C = Constant2->R;
				Out.V[1].C = Constant2->G;
				return true;
			}
			if (const UMaterialExpressionConstant3Vector* Constant3 = Cast<UMaterialExpressionConstant3Vector>(Expression))
			{
				Out.N = 3;
				Out.V[0].C = Constant3->Constant.R;
				Out.V[1].C = Constant3->Constant.G;
				Out.V[2].C = Constant3->Constant.B;
				return true;
			}
			if (const UMaterialExpressionScalarParameter* Scalar = Cast<UMaterialExpressionScalarParameter>(Expression))
			{
				float Value = Scalar->DefaultValue;
				float Set = 0.0f;
				if (Context && Context->GetScalarParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Scalar->ParameterName)), Set))
				{
					Value = Set;
				}
				Out.V[0].C = Value;
				return true;
			}
			if (const UMaterialExpressionVectorParameter* VectorParameter = Cast<UMaterialExpressionVectorParameter>(Expression))
			{
				FLinearColor Color = VectorParameter->DefaultValue;
				if (Context)
				{
					Context->GetVectorParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(VectorParameter->ParameterName)), Color);
				}
				Out.N = 4;
				Out.V[0].C = Color.R;
				Out.V[1].C = Color.G;
				Out.V[2].C = Color.B;
				Out.V[3].C = Color.A;
				return true;
			}
			if (const UMaterialExpressionFunctionInput* Declared = Cast<UMaterialExpressionFunctionInput>(Expression))
			{
				// Nothing is connected to it (Resolve went on otherwise): its own default.
				if (!Declared->bUsePreviewValueAsDefault)
				{
					return false;
				}
				const FVector4f& Value = Declared->PreviewValue;
				switch (Declared->InputType)
				{
				case FunctionInput_Scalar:
					Out.N = 1;
					break;
				case FunctionInput_Vector2:
					Out.N = 2;
					break;
				case FunctionInput_Vector3:
					Out.N = 3;
					break;
				case FunctionInput_Vector4:
					Out.N = 4;
					break;
				default:
					return false;
				}
				const double Components[4] = { Value.X, Value.Y, Value.Z, Value.W };
				for (int32 Lane = 0; Lane < Out.N; ++Lane)
				{
					Out.V[Lane].C = Components[Lane];
				}
				return true;
			}
			if (const UMaterialExpressionTextureCoordinate* TexCoord = Cast<UMaterialExpressionTextureCoordinate>(Expression))
			{
				if (TexCoord->CoordinateIndex != 0 || TexCoord->UnMirrorU || TexCoord->UnMirrorV)
				{
					return false;
				}
				Out.N = 2;
				Out.V[0].Uv = TexCoord->UTiling;
				Out.V[0].Axis = 0;
				Out.V[1].Uv = TexCoord->VTiling;
				Out.V[1].Axis = 1;
				return true;
			}
			if (const UMaterialExpressionTime* Time = Cast<UMaterialExpressionTime>(Expression))
			{
				if (Time->bOverride_Period && Time->Period > 0.0f)
				{
					return false;
				}
				Out.V[0].T = 1.0;
				return true;
			}
			if (const UMaterialExpressionAdd* Add = Cast<UMaterialExpressionAdd>(Expression))
			{
				return Combine(&Add->A, Add->ConstA, &Add->B, Add->ConstB, Calls, 0, Out);
			}
			if (const UMaterialExpressionSubtract* Subtract = Cast<UMaterialExpressionSubtract>(Expression))
			{
				return Combine(&Subtract->A, Subtract->ConstA, &Subtract->B, Subtract->ConstB, Calls, 1, Out);
			}
			if (const UMaterialExpressionMultiply* Multiply = Cast<UMaterialExpressionMultiply>(Expression))
			{
				return Combine(&Multiply->A, Multiply->ConstA, &Multiply->B, Multiply->ConstB, Calls, 2, Out);
			}
			if (const UMaterialExpressionDivide* Divide = Cast<UMaterialExpressionDivide>(Expression))
			{
				return Combine(&Divide->A, Divide->ConstA, &Divide->B, Divide->ConstB, Calls, 3, Out);
			}
			if (const UMaterialExpressionComponentMask* Mask = Cast<UMaterialExpressionComponentMask>(Expression))
			{
				if (!Number(&Mask->Input, false, 0.0, Calls, Out))
				{
					return false;
				}
				ApplyMask(Out, Mask->R != 0, Mask->G != 0, Mask->B != 0, Mask->A != 0);
				return true;
			}
			if (const UMaterialExpressionAppendVector* Append = Cast<UMaterialExpressionAppendVector>(Expression))
			{
				FUvValue Left, Right;
				if (!Number(&Append->A, false, 0.0, Calls, Left) || !Number(&Append->B, false, 0.0, Calls, Right) || Left.N + Right.N > 4)
				{
					return false;
				}
				Out.N = Left.N + Right.N;
				for (int32 Lane = 0; Lane < Left.N; ++Lane)
				{
					Out.V[Lane] = Left.V[Lane];
				}
				for (int32 Lane = 0; Lane < Right.N; ++Lane)
				{
					Out.V[Left.N + Lane] = Right.V[Lane];
				}
				return true;
			}
			if (const UMaterialExpressionPanner* Panner = Cast<UMaterialExpressionPanner>(Expression))
			{
				// Coordinate + Time x Speed. Unconnected: the first UV set, the game's Time, and the node's own speed.
				FUvValue Coordinate, Speed, Clock;
				if (Panner->Coordinate.Expression)
				{
					if (!Number(&Panner->Coordinate, false, 0.0, Calls, Coordinate))
					{
						return false;
					}
				}
				else if (Panner->ConstCoordinate == 0)
				{
					Coordinate.N = 2;
					Coordinate.V[0].Uv = 1.0;
					Coordinate.V[0].Axis = 0;
					Coordinate.V[1].Uv = 1.0;
					Coordinate.V[1].Axis = 1;
				}
				else
				{
					return false;
				}
				if (Panner->Speed.Expression)
				{
					if (!Number(&Panner->Speed, false, 0.0, Calls, Speed))
					{
						return false;
					}
				}
				else
				{
					Speed.N = 2;
					Speed.V[0].C = Panner->SpeedX;
					Speed.V[1].C = Panner->SpeedY;
				}
				if (Panner->Time.Expression)
				{
					// A Time node here is the game's time, the same as leaving it unconnected.
					if (!Number(&Panner->Time, false, 0.0, Calls, Clock) || Clock.Lane(0).Uv != 0.0)
					{
						return false;
					}
				}
				else
				{
					Clock.V[0].T = 1.0;
				}
				const FUvLane Time0 = Clock.Lane(0);
				Out.N = 2;
				for (int32 Lane = 0; Lane < 2; ++Lane)
				{
					const FUvLane Rate = Speed.Lane(Lane);
					if (!Rate.IsConstant())
					{
						return false;
					}
					Out.V[Lane] = Coordinate.Lane(Lane);
					Out.V[Lane].T += Time0.T * Rate.C;
					Out.V[Lane].C += Time0.C * Rate.C;
				}
				bPanner = true;
				return true;
			}
			return false;
		}
	};

	/**
	 * A sample's UVs as the first UV set times a tiling plus Time times a speed (a Panner, or Time times a constant added on), with no
	 * offset (unless bAllowOffset, which reads it into OutOffset): the tiling and the speed, each per axis. Speeds past the schema's
	 * bound are refused.
	 */
	bool ReadUvs(FGraphReader& Reader, const FExpressionInput& Coordinates, const uint32 ConstCoordinate, const FCallStack& Calls, const bool bAllowOffset,
		double (&OutTiling)[2], double (&OutSpeed)[2], double (&OutOffset)[2])
	{
		FUvValue Value;
		if (Coordinates.Expression)
		{
			if (!Reader.Number(&Coordinates, false, 0.0, Calls, Value) || Value.N < 2)
			{
				return false;
			}
		}
		else if (ConstCoordinate == 0)
		{
			Value.N = 2;
			Value.V[0].Uv = 1.0;
			Value.V[0].Axis = 0;
			Value.V[1].Uv = 1.0;
			Value.V[1].Axis = 1;
		}
		else
		{
			return false;
		}
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			const FUvLane Lane = Value.Lane(Axis);
			if (Lane.Uv == 0.0 || Lane.Axis != Axis || (Lane.C != 0.0 && !bAllowOffset) || FMath::Abs(Lane.T) > MaxPanSpeed)
			{
				return false;
			}
			OutTiling[Axis] = Lane.Uv;
			OutSpeed[Axis] = Lane.T;
			OutOffset[Axis] = Lane.C;
		}
		return true;
	}

	/**
	 * The sample Node is, when it is a Texture Sample of a 2D texture (its own, or a Texture Object a function input or a parameter gives)
	 * whose UVs move: through a Panner, or by Time. A sample whose UVs do not move is not one. A constant added to its UVs is refused
	 * (it would not be carried), unless bAllowOffset (the sample is one of several blended; the caller decides).
	 */
	bool RecognizeMovingSample(const FWalk& Walk, FGraphReader& Reader, const FGraphNode& Node, FRecognizedSample& Out, const bool bAllowOffset = false)
	{
		const UMaterialExpressionTextureSample* Sample = PlainSampleClass(Node.Expression);
		if (!Sample)
		{
			return false;
		}
		UTexture2D* Texture = nullptr;
		if (Sample->TextureObject.Expression)
		{
			FGraphNode Object;
			const UMaterialExpressionTextureBase* Source = Reader.Resolve(&Sample->TextureObject, Node.Calls, Object) ? Cast<UMaterialExpressionTextureBase>(Object.Expression) : nullptr;
			Texture = Source ? Cast<UTexture2D>(Walk.ResolveTexture(Source)) : nullptr;
		}
		else
		{
			Texture = Cast<UTexture2D>(Walk.ResolveTexture(Sample));
		}
		if (!Texture)
		{
			return false;
		}
		FRecognizedSample Found;
		Found.Sample = Sample;
		Found.Channel = OutputChannel(Sample, Node.Output);
		Found.Texture = Texture;
		Reader.bPanner = false;
		if (!ReadUvs(Reader, Sample->Coordinates, Sample->ConstCoordinate, Node.Calls, bAllowOffset, Found.Tiling, Found.Speed, Found.Offset))
		{
			return false;
		}
		if (!Reader.bPanner && Found.Speed[0] == 0.0 && Found.Speed[1] == 0.0)
		{
			return false;
		}
		Found.Functions = Reader.Functions;
		Out = Found;
		return true;
	}

	/**
	 * Input reads a Texture Sample of a 2D texture (its own, not a Texture Object input): on plain UVs (bPanned false), or (bPanned true)
	 * with UVs that move: a Panner, or Time times a constant speed, with a tiling and, through function calls, scalar parameters and
	 * constants for the speed and the tiling.
	 */
	bool RecognizeSample(const FWalk& Walk, const FExpressionInput* Input, const bool bPanned, FRecognizedSample& Out)
	{
		if (bPanned)
		{
			FGraphReader Reader;
			Reader.Context = Walk.Context;
			FGraphNode Node;
			return Reader.Resolve(Input, FCallStack(), Node) && RecognizeMovingSample(Walk, Reader, Node, Out);
		}
		int32 Output = 0;
		const UMaterialExpressionTextureSample* Sample = PlainSampleClass(Follow(Input, Output));
		if (!Sample || Sample->TextureObject.Expression)
		{
			return false;
		}
		UTexture2D* Texture = Cast<UTexture2D>(Walk.ResolveTexture(Sample));
		if (!Texture)
		{
			return false;
		}
		Out = FRecognizedSample();
		Out.Sample = Sample;
		Out.Channel = OutputChannel(Sample, Output);
		Out.Texture = Texture;
		return FirstUVTiling(Sample->Coordinates, Sample->ConstCoordinate, Out.Tiling);
	}

	/** The one vertex-color channel Input reads ('r', 'g', 'b', 'a'): an output of Vertex Color, or a one-channel Component Mask of it. */
	TCHAR VertexColorChannel(const FExpressionInput* Input)
	{
		int32 Output = 0;
		const UMaterialExpression* Expression = Follow(Input, Output);
		if (Expression && Expression->IsA<UMaterialExpressionVertexColor>())
		{
			const TCHAR Channel = OutputChannel(Expression, Output);
			return Channel == TEXT('r') || Channel == TEXT('g') || Channel == TEXT('b') || Channel == TEXT('a') ? Channel : 0;
		}
		if (const UMaterialExpressionComponentMask* Mask = Cast<UMaterialExpressionComponentMask>(Expression))
		{
			int32 InnerOutput = 0;
			const UMaterialExpression* Inner = Follow(&Mask->Input, InnerOutput);
			const TCHAR Kept = MaskChannel(Mask);
			const TCHAR Read = Inner && Inner->IsA<UMaterialExpressionVertexColor>() ? OutputChannel(Inner, InnerOutput) : 0;
			if (Kept && (Read == TEXT('x') || (Read == TEXT('c') && Kept != TEXT('a'))))
			{
				return Kept;
			}
		}
		return 0;
	}

	/** The Material's own inputs this recognizes by, as the walk reads them. */
	struct FMaterialRoots
	{
		const FExpressionInput* BaseColor = nullptr;
		const FExpressionInput* Normal = nullptr;
		const FExpressionInput* Emissive = nullptr;
		const FExpressionInput* Roughness = nullptr;
		const FExpressionInput* Metallic = nullptr;
		const FExpressionInput* Occlusion = nullptr;
		const FExpressionInput* Opacity = nullptr;
		const FExpressionInput* WorldPositionOffset = nullptr;
	};

	bool IsConnected(const FExpressionInput* Input)
	{
		return Input && Input->Expression;
	}

	bool ReadsColor(const FRecognizedSample& Sample)
	{
		return Sample.Channel == TEXT('c') || Sample.Channel == TEXT('x');
	}

	/**
	 * The ORM group read one way: Roughness from Read('g'), Metallic from Read('b') or the constant 0, Ambient
	 * Occlusion from Read('r') or unconnected. Read returns false for anything it does not recognize. False when
	 * Roughness is not connected.
	 */
	bool RecognizeOrmGroup(const FMaterialRoots& Roots, const UMaterialInterface* Context, TFunctionRef<bool(const FExpressionInput*, TCHAR)> Read,
		double& OutMetallicFactor, double& OutOcclusionStrength)
	{
		if (!IsConnected(Roots.Roughness) || !Read(Roots.Roughness, TEXT('g')))
		{
			return false;
		}
		// Unconnected, Metallic is 0 in Unreal; the constant 0 is the same.
		double Metallic = 1.0;
		if (IsConnected(Roots.Metallic) && !Read(Roots.Metallic, TEXT('b')))
		{
			if (!ConstantScalar(Roots.Metallic, Context, Metallic) || Metallic != 0.0)
			{
				return false;
			}
		}
		OutMetallicFactor = IsConnected(Roots.Metallic) && Metallic != 0.0 ? 1.0 : 0.0;
		// Unconnected, occlusion is 1: an occlusion strength of 0 whatever the texture's R.
		if (IsConnected(Roots.Occlusion) && !Read(Roots.Occlusion, TEXT('r')))
		{
			return false;
		}
		OutOcclusionStrength = IsConnected(Roots.Occlusion) ? 1.0 : 0.0;
		return true;
	}

	/** The panned sample one root reads, as RGB (or RGBA). */
	bool RecognizePanned(const FWalk& Walk, const FExpressionInput* Input, FRecognizedSample& Out)
	{
		return IsConnected(Input) && RecognizeSample(Walk, Input, true, Out) && ReadsColor(Out);
	}

	/**
	 * Input as a panned sample, or a panned sample multiplied by a constant tint or strength (a constant, a parameter, or a product of
	 * those, through Multiply nodes and function calls): the sample, and the tint per channel (1 when there is none). The tint is
	 * not part of the sample's texture, so the converter publishes it beside the source texture (the base color's factor, the
	 * emissive's color and strength). A tint that is not a constant (a node that changes with time, a texture) is refused.
	 */
	bool RecognizePannedTinted(const FWalk& Walk, const FExpressionInput* Input, FRecognizedSample& Out, double (&OutTint)[3])
	{
		OutTint[0] = OutTint[1] = OutTint[2] = 1.0;
		if (!IsConnected(Input))
		{
			return false;
		}
		if (RecognizePanned(Walk, Input, Out))
		{
			return true;
		}
		FGraphReader Reader;
		Reader.Context = Walk.Context;
		FGraphNode Node;
		if (!Reader.Resolve(Input, FCallStack(), Node))
		{
			return false;
		}
		bool bMultiplied = false;
		for (int32 Depth = 0; Depth < 6; ++Depth)
		{
			const UMaterialExpressionMultiply* Multiply = Cast<UMaterialExpressionMultiply>(Node.Expression);
			if (!Multiply)
			{
				break;
			}
			const FExpressionInput* Operands[2] = { &Multiply->A, &Multiply->B };
			const double Constants[2] = { Multiply->ConstA, Multiply->ConstB };
			bool bFound = false;
			for (int32 Side = 0; Side < 2 && !bFound; ++Side)
			{
				FUvValue Value;
				if (!Reader.Number(Operands[Side], true, Constants[Side], Node.Calls, Value))
				{
					continue;
				}
				double Tint[3];
				bool bConstant = true;
				for (int32 Channel = 0; Channel < 3; ++Channel)
				{
					const FUvLane Lane = Value.Lane(Channel);
					Tint[Channel] = Lane.C;
					bConstant = bConstant && Lane.IsConstant() && Lane.C >= 0.0 && Lane.C <= 1000.0;
				}
				FGraphNode Other;
				if (!bConstant || !Reader.Resolve(Operands[1 - Side], Node.Calls, Other))
				{
					continue;
				}
				for (int32 Channel = 0; Channel < 3; ++Channel)
				{
					OutTint[Channel] *= Tint[Channel];
				}
				Node = Other;
				bFound = true;
				bMultiplied = true;
			}
			if (!bFound)
			{
				return false;
			}
		}
		return bMultiplied && PlainSampleClass(Node.Expression) && RecognizeMovingSample(Walk, Reader, Node, Out) && ReadsColor(Out);
	}

	/** A flat tangent-space normal: the constant (0, 0, 1), or a Transform of one. */
	bool IsFlatNormal(FGraphReader& Reader, const FExpressionInput* Input, const FCallStack& Calls)
	{
		FGraphNode Node;
		if (!Reader.Resolve(Input, Calls, Node))
		{
			return false;
		}
		if (const UMaterialExpressionTransform* Transform = Cast<UMaterialExpressionTransform>(Node.Expression))
		{
			return IsFlatNormal(Reader, &Transform->Input, Node.Calls);
		}
		const UMaterialExpressionConstant3Vector* Constant = Cast<UMaterialExpressionConstant3Vector>(Node.Expression);
		return Constant && Constant->Constant.R == 0.0f && Constant->Constant.G == 0.0f && Constant->Constant.B == 1.0f;
	}

	/**
	 * Every moving sample Node reaches through the nodes that only combine them (Add, Subtract, Multiply, Append, Component Mask,
	 * Normalize; function calls are followed by Resolve). An operand that is a constant is skipped. False when any operand is
	 * neither, or a sample that is not a moving one (a still sample among moving ones is refused).
	 */
	bool CollectMovingSamples(const FWalk& Walk, FGraphReader& Reader, const FGraphNode& Node, TArray<FRecognizedSample>& Found, const int32 Depth)
	{
		if (Depth > 8)
		{
			return false;
		}
		if (PlainSampleClass(Node.Expression))
		{
			FRecognizedSample Sample;
			if (!RecognizeMovingSample(Walk, Reader, Node, Sample, true))
			{
				return false;
			}
			for (const FRecognizedSample& Seen : Found)
			{
				if (Seen.Sample == Sample.Sample)
				{
					return true;
				}
			}
			Found.Add(Sample);
			return true;
		}
		const FExpressionInput* Operands[2] = { nullptr, nullptr };
		if (const UMaterialExpressionAdd* Add = Cast<UMaterialExpressionAdd>(Node.Expression))
		{
			Operands[0] = &Add->A;
			Operands[1] = &Add->B;
		}
		else if (const UMaterialExpressionSubtract* Subtract = Cast<UMaterialExpressionSubtract>(Node.Expression))
		{
			Operands[0] = &Subtract->A;
			Operands[1] = &Subtract->B;
		}
		else if (const UMaterialExpressionMultiply* Multiply = Cast<UMaterialExpressionMultiply>(Node.Expression))
		{
			Operands[0] = &Multiply->A;
			Operands[1] = &Multiply->B;
		}
		else if (const UMaterialExpressionAppendVector* Append = Cast<UMaterialExpressionAppendVector>(Node.Expression))
		{
			Operands[0] = &Append->A;
			Operands[1] = &Append->B;
		}
		else if (const UMaterialExpressionComponentMask* Mask = Cast<UMaterialExpressionComponentMask>(Node.Expression))
		{
			Operands[0] = &Mask->Input;
		}
		else if (const UMaterialExpressionNormalize* Normalize = Cast<UMaterialExpressionNormalize>(Node.Expression))
		{
			Operands[0] = &Normalize->VectorInput;
		}
		else
		{
			return false;
		}
		for (const FExpressionInput* Operand : Operands)
		{
			if (!Operand || !Operand->Expression)
			{
				continue;
			}
			FUvValue Constant;
			if (Reader.Number(Operand, false, 0.0, Node.Calls, Constant) && Constant.Lane(0).IsConstant())
			{
				continue;
			}
			FGraphNode Child;
			if (!Reader.Resolve(Operand, Node.Calls, Child) || !CollectMovingSamples(Walk, Reader, Child, Found, Depth + 1))
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * The normal output read as one moving sample of a normal map, through what only changes how strong it is or where it comes from:
	 * Normalize, function calls (the sample may be inside a function, its texture, tiling and speed given by the call's inputs), and a
	 * Lerp against a flat normal.
	 *  - Lerp(flat, X, constant) is X at that strength, and Lerp(X, flat, constant) is X at one minus it: OutScale, the document's normalScale.
	 *  - Lerp(X, flat, mask) by anything that is not a constant (a foam mask over the water) is followed on its X side, and says so
	 *    (bOutFoamDropped): the foam is not carried, and the water under it moves as it did.
	 * Moving samples of one texture combined by Add, Subtract, Multiply, Append, Component Mask or Normalize (what a blend function
	 * does, seen through its calls, not by its name) are carried as the one that moves fastest, its UV offset dropped, and say so
	 * (bOutMerged). Samples of different textures, a still sample among moving ones, a Lerp of two normals (a flow map's two phases
	 * crossfaded by a clock), or anything else, are refused.
	 */
	bool RecognizeNormal(const FWalk& Walk, const FExpressionInput* Input, FRecognizedSample& Out, double& OutScale, bool& bOutFoamDropped, bool& bOutMerged)
	{
		FGraphReader Reader;
		Reader.Context = Walk.Context;
		FCallStack Calls;
		double Scale = 1.0;
		bool bFoamDropped = false;
		for (int32 Step = 0; Step < 8; ++Step)
		{
			FGraphNode Node;
			if (!Reader.Resolve(Input, Calls, Node))
			{
				return false;
			}
			Calls = Node.Calls;
			if (const UMaterialExpressionNormalize* Normalize = Cast<UMaterialExpressionNormalize>(Node.Expression))
			{
				Input = &Normalize->VectorInput;
				continue;
			}
			if (const UMaterialExpressionLinearInterpolate* Lerp = Cast<UMaterialExpressionLinearInterpolate>(Node.Expression))
			{
				const bool bFlatA = IsFlatNormal(Reader, &Lerp->A, Calls);
				const bool bFlatB = IsFlatNormal(Reader, &Lerp->B, Calls);
				if (bFlatA == bFlatB)
				{
					return false;
				}
				FUvValue Alpha;
				const bool bConstant = Reader.Number(&Lerp->Alpha, true, Lerp->ConstAlpha, Calls, Alpha) && Alpha.Lane(0).IsConstant();
				if (bFlatA)
				{
					if (!bConstant)
					{
						return false;
					}
					Scale *= Alpha.Lane(0).C;
					Input = &Lerp->B;
				}
				else
				{
					if (bConstant)
					{
						Scale *= 1.0 - Alpha.Lane(0).C;
					}
					else
					{
						bFoamDropped = true;
					}
					Input = &Lerp->A;
				}
				continue;
			}
			// One moving sample, or several of one texture blended (a flow function's two layers): the fastest stands for them.
			TArray<FRecognizedSample> Found;
			if (!CollectMovingSamples(Walk, Reader, Node, Found, 0) || Found.Num() == 0)
			{
				return false;
			}
			const FRecognizedSample* Fastest = &Found[0];
			for (const FRecognizedSample& Candidate : Found)
			{
				if (!ReadsColor(Candidate) || Candidate.Texture != Found[0].Texture)
				{
					return false;
				}
				if (FMath::Square(Candidate.Speed[0]) + FMath::Square(Candidate.Speed[1]) > FMath::Square(Fastest->Speed[0]) + FMath::Square(Fastest->Speed[1]))
				{
					Fastest = &Candidate;
				}
			}
			// A constant added to the UVs is not carried: it is only let go where another layer is blended in, which is said.
			if (Found.Num() == 1 && (Fastest->Offset[0] != 0.0 || Fastest->Offset[1] != 0.0))
			{
				return false;
			}
			Out = *Fastest;
			Out.Functions = Reader.Functions;
			OutScale = Scale;
			bOutFoamDropped = bFoamDropped;
			bOutMerged = Found.Num() > 1;
			return true;
		}
		return false;
	}

	/** wind: World Position Offset = SimpleGrassWind(constant intensity and speed, a recognized weight), nothing added. */
	bool RecognizeWind(const FMaterialRoots& Roots, const UMaterialInterface* Context, FMantleMaterialFidelity2& Out)
	{
		int32 Output = 0;
		const UMaterialExpressionMaterialFunctionCall* Call = CallTo(Follow(Roots.WorldPositionOffset, Output), SimpleGrassWindPath);
		double Intensity = 0.0;
		double Speed = 0.0;
		if (!Call || !CallInputValue(Call, TEXT("WindIntensity"), Context, Intensity) || !CallInputValue(Call, TEXT("WindSpeed"), Context, Speed)
			|| Intensity < 0.0 || Intensity > MaxWindValue || Speed < 0.0 || Speed > MaxWindValue)
		{
			return false;
		}
		const FFunctionExpressionInput* Added = CallInput(Call, TEXT("AdditionalWPO"));
		if (!Added)
		{
			return false;
		}
		if (Added->Input.Expression)
		{
			int32 AddedOutput = 0;
			const UMaterialExpressionConstant3Vector* Zero = Cast<UMaterialExpressionConstant3Vector>(Follow(&Added->Input, AddedOutput));
			double Scalar = 1.0;
			const bool bZeroVector = Zero && Zero->Constant.R == 0.0f && Zero->Constant.G == 0.0f && Zero->Constant.B == 0.0f;
			if (!bZeroVector && !(ConstantScalar(&Added->Input, Context, Scalar) && Scalar == 0.0))
			{
				return false;
			}
		}

		// The weight: Vertex Color's R, 1 - TexCoord[0].G (V untiled), or the constant 1.
		const FFunctionExpressionInput* WeightInput = CallInput(Call, TEXT("WindWeight"));
		if (!WeightInput)
		{
			return false;
		}
		FString Weight;
		double Uniform = 0.0;
		int32 WeightOutput = 0;
		const UMaterialExpression* WeightNode = Follow(&WeightInput->Input, WeightOutput);
		if (VertexColorChannel(&WeightInput->Input) == TEXT('r'))
		{
			Weight = TEXT("vertexColorR");
		}
		else if (const UMaterialExpressionOneMinus* OneMinus = Cast<UMaterialExpressionOneMinus>(WeightNode))
		{
			int32 MaskOutput = 0;
			const UMaterialExpressionComponentMask* Mask = Cast<UMaterialExpressionComponentMask>(Follow(&OneMinus->Input, MaskOutput));
			int32 CoordinateOutput = 0;
			const UMaterialExpressionTextureCoordinate* TexCoord = Mask && MaskChannel(Mask) == TEXT('g')
				? Cast<UMaterialExpressionTextureCoordinate>(Follow(&Mask->Input, CoordinateOutput)) : nullptr;
			if (TexCoord && TexCoord->CoordinateIndex == 0 && TexCoord->VTiling == 1.0f && !TexCoord->UnMirrorV)
			{
				Weight = TEXT("uvV");
			}
		}
		else if (CallInputValue(Call, TEXT("WindWeight"), Context, Uniform) && Uniform == 1.0)
		{
			Weight = TEXT("uniform");
		}
		if (Weight.IsEmpty())
		{
			return false;
		}
		Out.bWind = true;
		Out.WindIntensity = Intensity;
		Out.WindSpeed = Speed;
		Out.WindWeight = Weight;
		return true;
	}

	/** One world-aligned call's texture and its size and contrast (constant, in the schema's bounds), with no WorldPosition input. */
	bool WorldAlignedCall(const FWalk& Walk, const UMaterialExpressionMaterialFunctionCall* Call, const UMaterialInterface* Context, UTexture*& OutTexture,
		double& OutSize, double& OutContrast)
	{
		// The function's own world position (the client's is the same); a creator's would move the pattern.
		for (const FFunctionExpressionInput& Input : Call->FunctionInputs)
		{
			if (Input.Input.Expression && Input.Input.InputName.ToString().Replace(TEXT(" "), TEXT("")).Equals(TEXT("WorldPosition"), ESearchCase::IgnoreCase))
			{
				return false;
			}
		}
		const FFunctionExpressionInput* Object = CallInput(Call, TEXT("TextureObject"));
		if (!Object || !CallInputValue(Call, TEXT("TextureSize"), Context, OutSize)
			|| !CallInputValue(Call, TEXT("ProjectionTransitionContrast"), Context, OutContrast)
			|| OutSize < MinTileSize || OutSize > MaxTileSize || OutContrast < MinContrast || OutContrast > MaxContrast)
		{
			return false;
		}
		int32 Output = 0;
		const UMaterialExpressionTextureBase* TextureNode = Cast<UMaterialExpressionTextureBase>(Follow(&Object->Input, Output));
		OutTexture = TextureNode && (ClassNamed(TextureNode, TEXT("MaterialExpressionTextureObject")) || ClassNamed(TextureNode, TEXT("MaterialExpressionTextureObjectParameter")))
			? Cast<UTexture2D>(Walk.ResolveTexture(TextureNode)) : nullptr;
		return OutTexture != nullptr;
	}

	/** Input reads Path's XYZ Texture output directly or through a Component Mask of R, G and B; its call. */
	const UMaterialExpressionMaterialFunctionCall* WorldAlignedXYZ(const FExpressionInput* Input, const TCHAR* Path)
	{
		int32 Output = 0;
		const UMaterialExpression* Expression = Follow(Input, Output);
		if (const UMaterialExpressionComponentMask* Mask = Cast<UMaterialExpressionComponentMask>(Expression))
		{
			if (!(Mask->R && Mask->G && Mask->B && !Mask->A))
			{
				return nullptr;
			}
			Expression = Follow(&Mask->Input, Output);
		}
		const UMaterialExpressionMaterialFunctionCall* Call = CallTo(Expression, Path);
		return Call && IsCallOutput(Call, Output, TEXT("XYZ Texture")) ? Call : nullptr;
	}

	/**
	 * worldAligned (opaque only): Base Color, Normal and the ORM group each world-aligned with one size and
	 * contrast, or flat; Base Color or Normal world-aligned.
	 */
	bool RecognizeWorldAligned(const FWalk& Walk, const FMaterialRoots& Roots, const UMaterialInterface* Context, FMantleMaterialFidelity2& Out)
	{
		bool bFirst = true;
		double Size = 0.0;
		double Contrast = 0.0;
		auto Same = [&](const UMaterialExpressionMaterialFunctionCall* Call, UTexture*& OutTexture)
		{
			double CallSize = 0.0;
			double CallContrast = 0.0;
			if (!Call || !WorldAlignedCall(Walk, Call, Context, OutTexture, CallSize, CallContrast))
			{
				return false;
			}
			if (bFirst)
			{
				bFirst = false;
				Size = CallSize;
				Contrast = CallContrast;
				return true;
			}
			return CallSize == Size && CallContrast == Contrast;
		};

		UTexture* Sources[3] = {};
		if (!IsFlat(Roots.BaseColor) && !Same(WorldAlignedXYZ(Roots.BaseColor, WorldAlignedTexturePath), Sources[0]))
		{
			return false;
		}
		if (!IsFlat(Roots.Normal) && !Same(WorldAlignedXYZ(Roots.Normal, WorldAlignedNormalPath), Sources[1]))
		{
			return false;
		}
		if (!Sources[0] && !Sources[1])
		{
			return false; // nothing world-aligned where it shows
		}
		// The ORM group: channels of one WorldAlignedTexture call, or every one of them flat.
		const UMaterialExpressionMaterialFunctionCall* OrmCall = nullptr;
		double MetallicFactor = 1.0;
		double OcclusionStrength = 1.0;
		auto ReadAligned = [&](const FExpressionInput* Input, const TCHAR Channel)
		{
			int32 Output = 0;
			const UMaterialExpressionComponentMask* Mask = Cast<UMaterialExpressionComponentMask>(Follow(Input, Output));
			if (!Mask || MaskChannel(Mask) != Channel)
			{
				return false;
			}
			int32 CallOutput = 0;
			const UMaterialExpressionMaterialFunctionCall* Call = CallTo(Follow(&Mask->Input, CallOutput), WorldAlignedTexturePath);
			if (!Call || !IsCallOutput(Call, CallOutput, TEXT("XYZ Texture")) || (OrmCall && Call != OrmCall))
			{
				return false;
			}
			OrmCall = Call;
			return true;
		};
		const bool bOrmFlat = IsFlat(Roots.Roughness) && IsFlat(Roots.Metallic) && IsFlat(Roots.Occlusion);
		if (!bOrmFlat)
		{
			if (!RecognizeOrmGroup(Roots, Context, ReadAligned, MetallicFactor, OcclusionStrength) || !Same(OrmCall, Sources[2]))
			{
				return false;
			}
		}
		Out.bWorldAligned = true;
		Out.TileSizeCm = Size;
		Out.Sharpness = Contrast;
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			Out.SourceTextures[Slot] = Sources[Slot];
		}
		Out.OrmMetallicFactor = MetallicFactor;
		Out.OrmOcclusionStrength = OcclusionStrength;
		return true;
	}

	/** One Lerp by a vertex-color channel between two plain samples, and what each reads. */
	struct FRecognizedLerp
	{
		FRecognizedSample A;
		FRecognizedSample B;
		TCHAR Channel = 0;
	};

	bool RecognizeLerp(const FWalk& Walk, const FExpressionInput* Input, FRecognizedLerp& Out)
	{
		int32 Output = 0;
		const UMaterialExpressionLinearInterpolate* Lerp = Cast<UMaterialExpressionLinearInterpolate>(Follow(Input, Output));
		return Lerp && RecognizeSample(Walk, &Lerp->A, false, Out.A) && RecognizeSample(Walk, &Lerp->B, false, Out.B)
			&& (Out.Channel = VertexColorChannel(&Lerp->Alpha)) != 0;
	}

	/**
	 * layerBlend (opaque only): Base Color a Lerp by one vertex-color channel between two plain samples; Normal and
	 * the ORM group the same Lerp by the same channel, or one plain sample (the layer keeps it), or nothing.
	 */
	bool RecognizeLayerBlend(const FWalk& Walk, const FMaterialRoots& Roots, const UMaterialInterface* Context, FMantleMaterialFidelity2& Out)
	{
		FRecognizedLerp Base;
		if (!RecognizeLerp(Walk, Roots.BaseColor, Base) || !ReadsColor(Base.A) || !ReadsColor(Base.B))
		{
			return false;
		}
		// The layer samples on the base color's UVs, so every layer texture must tile as the base color does.
		auto OnBaseUV = [&Base](const FRecognizedSample& Layer)
		{
			return Layer.Tiling[0] == Base.A.Tiling[0] && Layer.Tiling[1] == Base.A.Tiling[1];
		};
		if (!OnBaseUV(Base.B))
		{
			return false;
		}
		UTexture* Sources[3] = { Base.A.Texture, nullptr, nullptr };
		UTexture* Layers[3] = { Base.B.Texture, nullptr, nullptr };
		double Tiling[3][2] = { { Base.A.Tiling[0], Base.A.Tiling[1] }, { 1.0, 1.0 }, { 1.0, 1.0 } };

		if (IsConnected(Roots.Normal))
		{
			FRecognizedLerp Normal;
			FRecognizedSample Plain;
			if (RecognizeLerp(Walk, Roots.Normal, Normal))
			{
				if (Normal.Channel != Base.Channel || !ReadsColor(Normal.A) || !ReadsColor(Normal.B) || !OnBaseUV(Normal.B))
				{
					return false;
				}
				Sources[1] = Normal.A.Texture;
				Layers[1] = Normal.B.Texture;
				Tiling[1][0] = Normal.A.Tiling[0];
				Tiling[1][1] = Normal.A.Tiling[1];
			}
			else if (RecognizeSample(Walk, Roots.Normal, false, Plain) && ReadsColor(Plain))
			{
				Sources[1] = Layers[1] = Plain.Texture;
				Tiling[1][0] = Plain.Tiling[0];
				Tiling[1][1] = Plain.Tiling[1];
			}
			else
			{
				return false;
			}
		}

		// The ORM group: every channel the same Lerp shape between one A sample and one B sample, or every channel one plain sample.
		const UMaterialExpressionTextureSample* OrmA = nullptr;
		const UMaterialExpressionTextureSample* OrmB = nullptr;
		FRecognizedLerp OrmLerp;
		bool bLayered = false;
		bool bPlain = false;
		auto ReadLayered = [&](const FExpressionInput* Input, const TCHAR Channel)
		{
			FRecognizedLerp Lerp;
			if (bPlain || !RecognizeLerp(Walk, Input, Lerp) || Lerp.Channel != Base.Channel || Lerp.A.Channel != Channel || Lerp.B.Channel != Channel
				|| (OrmA && (Lerp.A.Sample != OrmA || Lerp.B.Sample != OrmB)))
			{
				return false;
			}
			bLayered = true;
			OrmA = Lerp.A.Sample;
			OrmB = Lerp.B.Sample;
			OrmLerp = Lerp;
			return true;
		};
		FRecognizedSample OrmPlain;
		auto ReadPlain = [&](const FExpressionInput* Input, const TCHAR Channel)
		{
			FRecognizedSample Sample;
			if (bLayered || !RecognizeSample(Walk, Input, false, Sample) || Sample.Channel != Channel || (OrmA && Sample.Sample != OrmA))
			{
				return false;
			}
			bPlain = true;
			OrmA = Sample.Sample;
			OrmPlain = Sample;
			return true;
		};
		double MetallicFactor = 1.0;
		double OcclusionStrength = 1.0;
		if (IsConnected(Roots.Roughness) || IsConnected(Roots.Metallic) || IsConnected(Roots.Occlusion))
		{
			bool bRead = RecognizeOrmGroup(Roots, Context, ReadLayered, MetallicFactor, OcclusionStrength);
			if (!bRead)
			{
				OrmA = nullptr;
				OrmB = nullptr;
				bLayered = false;
				bRead = RecognizeOrmGroup(Roots, Context, ReadPlain, MetallicFactor, OcclusionStrength);
			}
			if (!bRead || (bLayered && !OnBaseUV(OrmLerp.B)))
			{
				// Flat roughness, metallic and occlusion need no orm texture at all.
				if (!(IsFlat(Roots.Roughness) && IsFlat(Roots.Metallic) && IsFlat(Roots.Occlusion)))
				{
					return false;
				}
				bLayered = bPlain = false;
			}
			if (bLayered)
			{
				Sources[2] = OrmLerp.A.Texture;
				Layers[2] = OrmLerp.B.Texture;
				Tiling[2][0] = OrmLerp.A.Tiling[0];
				Tiling[2][1] = OrmLerp.A.Tiling[1];
			}
			else if (bPlain)
			{
				Sources[2] = Layers[2] = OrmPlain.Texture;
				Tiling[2][0] = OrmPlain.Tiling[0];
				Tiling[2][1] = OrmPlain.Tiling[1];
			}
		}

		Out.bLayerBlend = true;
		Out.LayerChannel = FString::Chr(Base.Channel);
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			Out.SourceTextures[Slot] = Sources[Slot];
			Out.LayerTextures[Slot] = Layers[Slot];
			Out.SourceTiling[Slot][0] = Tiling[Slot][0];
			Out.SourceTiling[Slot][1] = Tiling[Slot][1];
		}
		Out.OrmMetallicFactor = MetallicFactor;
		Out.OrmOcclusionStrength = OcclusionStrength;
		return true;
	}

	const TCHAR* ShadingModelName(EMaterialShadingModel Model)
	{
		switch (Model)
		{
		case MSM_ClearCoat: return TEXT("clear coat");
		case MSM_Hair: return TEXT("hair");
		case MSM_Cloth: return TEXT("cloth");
		case MSM_Eye: return TEXT("eye");
		case MSM_SingleLayerWater: return TEXT("single layer water");
		case MSM_ThinTranslucent: return TEXT("thin translucent");
		default: return TEXT("special");
		}
	}

	const TCHAR* BlendModeName(EBlendMode Mode)
	{
		switch (Mode)
		{
		case BLEND_Additive: return TEXT("additive");
		case BLEND_Modulate: return TEXT("modulate");
		case BLEND_AlphaComposite: return TEXT("alpha composite");
		case BLEND_AlphaHoldout: return TEXT("alpha holdout");
		default: return TEXT("colored transmittance");
		}
	}

	const TCHAR* const LossRemedy = TEXT("It still publishes. Nothing to do unless the effect matters to how your place looks; if it does, bake the effect into the material's textures or pick another material.");

	const TCHAR* const CarPaintRemedy = TEXT("Nothing to do. Its Clear Coat and Clear Coat Roughness carry over. Without flake parameters it is a plain clear coat with no flakes; for metallic flakes, give it FlakeDensity, FlakeSize or FlakeTint parameters (Mantle's defaults fill in any it lacks).");

	/** The first of Names that Material (its instance chain, then the base material) has as a scalar parameter. */
	bool CarPaintNamedScalar(const UMaterialInterface* Material, std::initializer_list<const TCHAR*> Names, double& Out)
	{
		for (const TCHAR* Name : Names)
		{
			float Value = 0.0f;
			if (Material->GetScalarParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(FName(Name))), Value))
			{
				Out = Value;
				return true;
			}
		}
		return false;
	}

	bool CarPaintNamedVector(const UMaterialInterface* Material, std::initializer_list<const TCHAR*> Names, FLinearColor& Out)
	{
		for (const TCHAR* Name : Names)
		{
			FLinearColor Value = FLinearColor::White;
			if (Material->GetVectorParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(FName(Name))), Value))
			{
				Out = Value;
				return true;
			}
		}
		return false;
	}

	/**
	 * What one of the base material's own inputs renders with when that is a single value: a
	 * Constant, a scalar parameter (as Material, an instance, sets it) or the input's own constant.
	 * False when a graph feeds it or it is unset.
	 */
	bool CarPaintInputScalar(const UMaterialInterface* Material, const FScalarMaterialInput& Input, double& Out)
	{
		if (const UMaterialExpressionConstant* Constant = Cast<UMaterialExpressionConstant>(Input.Expression))
		{
			Out = Constant->R;
			return true;
		}
		if (const UMaterialExpressionScalarParameter* Parameter = Cast<UMaterialExpressionScalarParameter>(Input.Expression))
		{
			float Value = Parameter->DefaultValue;
			float Set = 0.0f;
			if (Material->GetScalarParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), Set))
			{
				Value = Set;
			}
			Out = Value;
			return true;
		}
		if (!Input.Expression && Input.UseConstant)
		{
			Out = Input.Constant;
			return true;
		}
		return false;
	}
}

FMantlePlaceAssetLimits FMantlePlaceAssetLimits::FromContract()
{
	FMantlePlaceAssetLimits Limits;
	if (const FMantleAvatarContract* Contract = FMantleAvatarContract::Get())
	{
		Limits.MaxTriangles = Contract->PlaceMeshMaxTriangles;
		Limits.MaxVertices = Contract->PlaceMeshMaxVertices;
		Limits.MaxSections = Contract->PlaceMeshMaxSections;
		Limits.MaxLODs = Contract->PlaceMeshMaxLODs;
		Limits.LODMaxTriangles = Contract->PlaceMeshLODMaxTriangles;
		Limits.MaxCollisionPrimitives = Contract->PlaceMeshMaxCollisionPrimitives;
		Limits.MaxConvexHulls = Contract->PlaceMeshMaxConvexHulls;
		Limits.MaxHullVertices = Contract->PlaceMeshMaxHullVertices;
		Limits.MaxTotalHullVertices = Contract->PlaceMeshMaxTotalHullVertices;
		Limits.MaxTextureSize = Contract->MaxTextureSize;
		Limits.MaxUploadBytes = Contract->MaxUploadBytes;
		Limits.MaxTextureBytes = FMath::Min<int64>(Limits.MaxTextureBytes, Contract->MaxUploadBytes);
		Limits.MinSoundSampleRate = Contract->PlaceSoundMinSampleRate;
		Limits.MaxSoundSampleRate = Contract->PlaceSoundMaxSampleRate;
		Limits.MaxSoundSeconds = Contract->PlaceSoundMaxSeconds;
		Limits.MaxSoundSourceBytes = Contract->PlaceSoundMaxSourceBytes;
		Limits.MaxPlaceSoundDecodedBytes = Contract->PlaceSoundMaxDecodedBytes;
		Limits.MaxSkeletalTriangles = Contract->PlaceSkeletalMaxTriangles;
		Limits.MaxSkeletalSections = Contract->PlaceSkeletalMaxSections;
		Limits.MaxSkeletalBones = Contract->PlaceSkeletalMaxBones;
		Limits.MaxClipSeconds = Contract->PlaceClipMaxSeconds;
		Limits.MaxClipFrameRate = Contract->PlaceClipMaxFrameRate;
		Limits.MaxClipCookedBytes = Contract->PlaceClipMaxCookedBytes;
	}
	return Limits;
}

void FMantlePlaceDependencies::AddScatter(const AActor* Actor)
{
	const AMantleScatterVolume* Volume = Cast<AMantleScatterVolume>(Actor);
	if (!Volume)
	{
		return;
	}
	const FString Label = Actor->GetActorLabel();
	for (const FMantleScatterMeshSettings& Entry : Volume->Meshes)
	{
		const UStaticMesh* Mesh = Entry.Mesh;
		if (!Mesh)
		{
			continue; // Check names an entry without a mesh
		}
		auto Override = [&Entry](int32 Slot) -> UMaterialInterface*
		{
			return Entry.Materials.IsValidIndex(Slot) ? Entry.Materials[Slot].Get() : nullptr;
		};
		if (FMantlePlaceAssets::IsLibraryAsset(Mesh))
		{
			// A library mesh brings its own materials; only overrides are published (and uploaded when not library).
			for (int32 Slot = 0; Slot < Entry.Materials.Num(); ++Slot)
			{
				AddMaterial(Override(Slot), Label);
			}
			continue;
		}

		// A project mesh uploads like a Static Mesh Actor's, with each slot's effective material.
		const FString Key = FMantlePlaceAssets::MeshKey(Mesh);
		FMantleGatheredMesh* Existing = Meshes.FindByPredicate([&Key](const FMantleGatheredMesh& Gathered) { return Gathered.Key == Key; });
		if (!Existing)
		{
			Existing = &Meshes.AddDefaulted_GetRef();
			Existing->Mesh = const_cast<UStaticMesh*>(Mesh);
			Existing->Key = Key;
			Existing->Name = Mesh->GetName();
		}
		Existing->UsedBy.AddUnique(Label);
		Existing->bCollisionOnly = false; // drawn here
		for (const int32 Slot : FMantlePlaceAssets::UploadSlots(Mesh))
		{
			UMaterialInterface* Material = Override(Slot);
			AddSlotVertexColors(AddMaterial(Material ? Material : FMantlePlaceAssets::MeshSlotMaterial(Mesh, Slot), Label), Mesh, nullptr, Slot);
		}
	}
}

void FMantlePlaceDependencies::AddDecal(const AActor* Actor)
{
	FMantleDecalProps Props;
	UTexture* BaseColor = nullptr;
	UTexture* Normal = nullptr;
	FString Problem;
	if (!Actor || !FMantlePlaceExporter::ReadDecal(Actor, Props, BaseColor, Normal, Problem))
	{
		return; // Check names it and Export refuses it; there is nothing to convert
	}
	const FString Label = Actor->GetActorLabel();
	for (const bool bNormal : { false, true })
	{
		UTexture* Texture = bNormal ? Normal : BaseColor;
		if (!Texture)
		{
			continue;
		}
		const FString Key = FMantlePlaceAssets::DecalTextureKey(Texture, bNormal);
		FMantleGatheredTexture* Existing = Textures.FindByPredicate([&Key](const FMantleGatheredTexture& Entry) { return Entry.Key == Key; });
		if (!Existing)
		{
			Existing = &Textures.AddDefaulted_GetRef();
			Existing->Texture = Texture;
			Existing->Key = Key;
			Existing->Name = Texture->GetName();
			Existing->bNormal = bNormal;
		}
		Existing->UsedBy.AddUnique(Label);
	}
}

void FMantlePlaceDependencies::AddEffectTexture(UTexture* Texture, const FString& Label)
{
	if (!Texture)
	{
		return;
	}
	const FString Key = FMantlePlaceAssets::DecalTextureKey(Texture, /*bNormal*/ false);
	FMantleGatheredTexture* Existing = Textures.FindByPredicate([&Key](const FMantleGatheredTexture& Entry) { return Entry.Key == Key; });
	if (!Existing)
	{
		Existing = &Textures.AddDefaulted_GetRef();
		Existing->Texture = Texture;
		Existing->Key = Key;
		Existing->Name = Texture->GetName();
	}
	Existing->UsedBy.AddUnique(Label);
}

void FMantlePlaceDependencies::AddVoxelWorld(const AActor* Actor)
{
	const AMantleVoxelWorldActor* World = Cast<AMantleVoxelWorldActor>(Actor);
	if (!World)
	{
		return;
	}
	const FString Label = World->GetActorLabel();
	const FString Key = World->WorldKey();
	if (World->WorldData.Num() > 0 && !VoxelWorlds.ContainsByPredicate([&Key](const FMantleGatheredVoxelWorld& Entry) { return Entry.Key == Key; }))
	{
		FMantleGatheredVoxelWorld& Entry = VoxelWorlds.AddDefaulted_GetRef();
		Entry.Actor = const_cast<AMantleVoxelWorldActor*>(World);
		Entry.Key = Key;
		Entry.Name = Label;
	}
	// Each tile once, under the key the exporter names it by (FMantlePlaceAssets::DecalTextureKey, a base color).
	for (const FMantleVoxelBlockTypeSettings& Type : World->BlockTypes)
	{
		for (UTexture2D* Tile : { Type.Top.Get(), Type.Side.Get(), Type.Bottom.Get() })
		{
			if (!Tile)
			{
				continue;
			}
			const FString TileKey = FMantlePlaceAssets::DecalTextureKey(Tile, /*bNormal*/ false);
			FMantleGatheredTexture* Existing = Textures.FindByPredicate([&TileKey](const FMantleGatheredTexture& Entry) { return Entry.Key == TileKey; });
			if (!Existing)
			{
				Existing = &Textures.AddDefaulted_GetRef();
				Existing->Texture = Tile;
				Existing->Key = TileKey;
				Existing->Name = Tile->GetName();
				Existing->bVoxelTile = true;
			}
			Existing->UsedBy.AddUnique(Label);
		}
	}
}

void FMantlePlaceDependencies::AddActor(const AStaticMeshActor* Actor)
{
	if (!Actor)
	{
		return;
	}
	AddComponent(Actor->GetStaticMeshComponent(), Actor->GetActorLabel());
}

void FMantlePlaceDependencies::AddComponent(const UStaticMeshComponent* Component, const FString& Label, const UStaticMesh* MeshOverride)
{
	// A mirrored copy of the component's mesh (#628, FMantleMirrorBake) when it publishes with a negative scale.
	const UStaticMesh* Mesh = MeshOverride ? MeshOverride : (Component ? Component->GetStaticMesh() : nullptr);
	if (!Mesh)
	{
		return;
	}

	// A mesh with more material slots than a place mesh may have publishes as its parts (FMantleSlotSplit), which upload in its place.
	TArray<UStaticMesh*> SplitParts;
	if (FMantleSlotSplit::PartsFor(Component, Mesh, SplitParts))
	{
		for (const UStaticMesh* Part : SplitParts)
		{
			AddComponent(Component, Label, Part);
		}
		return;
	}

	if (FMantlePlaceAssets::IsLibraryAsset(Mesh))
	{
		// A library mesh brings its own materials; only overrides are published (and uploaded when not library). An override is still
		// drawn with the colors painted on the component (DowntownWestModularPack's roads: the engine's plane, painted for its puddles).
		// A collision-only use publishes none.
		for (int32 Slot = 0; !FMantlePlaceExporter::IsCollisionOnly(Component) && Slot < Component->OverrideMaterials.Num(); ++Slot)
		{
			AddSlotVertexColors(AddMaterial(Component->OverrideMaterials[Slot], Label), Mesh, Component, Slot);
		}
		return;
	}

	// A collision-only use (hidden in game, colliding) is never drawn: no material of it uploads, and the mesh needs no Lumen or
	// Nanite data unless another use draws it.
	const bool bCollisionOnly = Component && FMantlePlaceExporter::IsCollisionOnly(Component);
	const FString Key = FMantlePlaceAssets::MeshKey(Mesh);
	FMantleGatheredMesh* Existing = Meshes.FindByPredicate([&Key](const FMantleGatheredMesh& Entry) { return Entry.Key == Key; });
	if (!Existing)
	{
		Existing = &Meshes.AddDefaulted_GetRef();
		Existing->Mesh = const_cast<UStaticMesh*>(Mesh);
		Existing->Key = Key;
		Existing->Name = Mesh->GetName();
		Existing->bCollisionOnly = bCollisionOnly;
	}
	else
	{
		Existing->bCollisionOnly = Existing->bCollisionOnly && bCollisionOnly;
	}
	Existing->UsedBy.AddUnique(Label);

	if (bCollisionOnly)
	{
		return;
	}
	for (const int32 Slot : FMantlePlaceAssets::UploadSlots(Mesh))
	{
		AddSlotVertexColors(AddMaterial(FMantlePlaceAssets::EffectiveMaterial(Component, Mesh, Slot), Label), Mesh, Component, Slot);
	}
}

void FMantlePlaceDependencies::AddSlotVertexColors(FMantleGatheredMaterial* Entry, const UStaticMesh* Mesh, const UStaticMeshComponent* Component, const int32 Slot)
{
	if (!Entry || !Mesh)
	{
		return;
	}
	// Painted colors are the component's own; unpainted, every component drawing the mesh has the mesh's, so those are read once.
	const bool bPainted = Component && Component->LODData.Num() > 0 && Component->LODData[0].OverrideVertexColors != nullptr;
	FVector4d Sum(0.0, 0.0, 0.0, 0.0);
	double Vertices = 0.0;
	if (bPainted)
	{
		FMantlePlaceAssets::SlotVertexColors(Mesh, Component, Slot, Sum, Vertices);
	}
	else
	{
		const TPair<const UStaticMesh*, int32> CacheKey(Mesh, Slot);
		if (const TPair<FVector4d, double>* Cached = MeshSlotColors.Find(CacheKey))
		{
			Sum = Cached->Key;
			Vertices = Cached->Value;
		}
		else
		{
			FMantlePlaceAssets::SlotVertexColors(Mesh, nullptr, Slot, Sum, Vertices);
			MeshSlotColors.Add(CacheKey, TPair<FVector4d, double>(Sum, Vertices));
		}
	}
	Entry->VertexColorSum += Sum;
	Entry->VertexColorWeight += Vertices;
}

FMantleGatheredMaterial* FMantlePlaceDependencies::AddMaterial(UMaterialInterface* Material, const FString& Label, const bool bTintMask,
	const TSharedPtr<const FMantleBakeMesh>& BakeMesh)
{
	if (!Material || FMantlePlaceAssets::IsLibraryAsset(Material))
	{
		return nullptr;
	}
	const FString Key = FMantlePlaceAssets::SurfaceMaterialKey(Material, bTintMask, BakeMesh.Get());
	FMantleGatheredMaterial* Existing = Materials.FindByPredicate([&Key](const FMantleGatheredMaterial& Entry) { return Entry.Key == Key; });
	// A tint-mask variant or a section's own bake is never a variant stand-in: it is its own entry, and nothing else is flagged through it.
	if (!Existing && !bTintMask && !BakeMesh.IsValid() && FMantlePlaceAssets::IsTransientMaterialInstance(Material))
	{
		const UMaterialInterface* Varied = FMantlePlaceAssets::VariedMaterial(Material);
		const FString VariedName = Varied ? Varied->GetName() : FString(TEXT("none"));
		TArray<FString>& Looks = VariantKeys.FindOrAdd(Varied ? Varied->GetPathName() : FString());
		if (Looks.Num() >= FMantlePlaceAssets::MaxVariantsPerMaterial)
		{
			// The key ends in its content's MD5, so its last 8 hex digits pick the same look for the same content every time.
			const uint32 Pick = static_cast<uint32>(FCString::Strtoui64(*Key.Right(8), nullptr, 16));
			const FString& StandInKey = Looks[Pick % Looks.Num()];
			FMantleGatheredMaterial* StandIn = Materials.FindByPredicate([&StandInKey](const FMantleGatheredMaterial& Entry) { return Entry.Key == StandInKey; });
			if (StandIn && StandIn->Material.IsValid())
			{
				FMantlePlaceAssets::SetVariantStandIn(Material, StandIn->Material.Get());
				CappedInstances.FindOrAdd(VariedName).Add(Material);
				StandIn->UsedBy.AddUnique(Label);
				return StandIn;
			}
		}
		Looks.Add(Key);
	}
	if (!Existing)
	{
		Existing = &Materials.AddDefaulted_GetRef();
		Existing->Material = Material;
		Existing->Key = Key;
		Existing->Name = Material->GetName();
		Existing->bTintMask = bTintMask;
		Existing->BakeMesh = BakeMesh;
	}
	else if (Existing->Material.Get() != Material && FMantlePlaceAssets::IsTransientMaterialInstance(Material))
	{
		MergedInstances.Add(Material);
	}
	Existing->UsedBy.AddUnique(Label);
	return Existing;
}

void FMantlePlaceDependencies::AddTerrainLayerMaterials(const TArray<FMantleTerrainLayerChoice>& Choices, const FString& Label)
{
	for (const FMantleTerrainLayerChoice& Choice : Choices)
	{
		// A layer baked from the landscape's own material (one Mantle cannot read layer by layer) names that material, which is on disk:
		// it uploads baked over as many landscape quads as its tiling needs to repeat.
		if (Choice.bLandscapeMaterialBake && Choice.Material)
		{
			if (FMantleGatheredMaterial* Entry = AddMaterial(Choice.Material, Label))
			{
				// One bake a material: the coarsest layer's, its range and its tiling together (a card of one size and a range of another match neither).
				if (Choice.TilingCm > Entry->BakeTilingCm)
				{
					Entry->BakeUvRange = Choice.BakeUvRange;
					Entry->BakeTilingCm = Choice.TilingCm;
				}
			}
			continue;
		}
		// Transient, not bDerived, is the test: a landscape with nothing painted and no Place Settings entry is drawn with a plain gray
		// layer made the same way (MakeLayerMaterial) that is not derived from its material; Export names it too.
		if (Choice.Material && Choice.Material->HasAnyFlags(RF_Transient))
		{
			AddMaterial(Choice.Material, Label);
		}
	}
}

void FMantlePlaceDependencies::AddMesh(const UStaticMesh* Mesh, const FString& Label, const bool bCollisionOnly)
{
	if (!Mesh || FMantlePlaceAssets::IsLibraryAsset(Mesh))
	{
		return;
	}
	const FString Key = FMantlePlaceAssets::MeshKey(Mesh);
	FMantleGatheredMesh* Existing = Meshes.FindByPredicate([&Key](const FMantleGatheredMesh& Entry) { return Entry.Key == Key; });
	if (!Existing)
	{
		Existing = &Meshes.AddDefaulted_GetRef();
		Existing->Mesh = const_cast<UStaticMesh*>(Mesh);
		Existing->Key = Key;
		Existing->Name = Mesh->GetName();
		Existing->bCollisionOnly = bCollisionOnly;
	}
	else
	{
		// A drawn use, wherever it comes from, keeps the mesh's render data.
		Existing->bCollisionOnly = Existing->bCollisionOnly && bCollisionOnly;
	}
	Existing->UsedBy.AddUnique(Label);
	if (bCollisionOnly)
	{
		return; // never drawn: no material of it uploads
	}

	// No component overrides anything, so each slot uploads the mesh's own material, which a script
	// can then put back on what it spawns. With no component, it is drawn with the mesh's own vertex colors.
	for (const int32 Slot : FMantlePlaceAssets::UploadSlots(Mesh))
	{
		AddSlotVertexColors(AddMaterial(FMantlePlaceAssets::MeshSlotMaterial(Mesh, Slot), Label), Mesh, nullptr, Slot);
	}
}

void FMantlePlaceDependencies::AddScriptAssets(UWorld* World)
{
	const FString Label = FMantlePlaceAssets::ScriptAssetsLabel;
	for (const FMantleScriptAsset& Asset : FMantlePlaceAssets::ScriptAssets(World))
	{
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.Object))
		{
			AddMesh(Mesh, Label);
		}
		else if (UMaterialInterface* Material = Cast<UMaterialInterface>(Asset.Object))
		{
			AddMaterial(Material, Label);
		}
		else if (const USoundBase* Sound = Cast<USoundBase>(Asset.Object))
		{
			AddSound(Sound, Label);
		}
	}
}

FMantlePlaceDependencies FMantlePlaceDependencies::Gather(UWorld* World)
{
	FMantlePlaceDependencies Out;
	FMantlePlaceAssets::ClearVariantStandIns();
	if (!World)
	{
		return Out;
	}
	Out.AddLevel(World);
	// The levels of the Prefabs/ folder (FMantlePlacePrefabs), after the place's own, as Export writes them: what their pieces use
	// is uploaded with the place. The same loaded copies Export reads; what is wrong with one is Export's to say.
	TArray<FMantleParseError> PrefabErrors;
	for (const FMantlePlacePrefabs::FLoaded& Prefab : FMantlePlacePrefabs::Load(World, PrefabErrors))
	{
		if (UWorld* PrefabWorld = Prefab.World.Get())
		{
			Out.AddLevel(PrefabWorld);
		}
	}
	// The Script Assets last, as Export lists them: each only once, however often it is also placed.
	Out.AddScriptAssets(World);
	return Out;
}

void FMantlePlaceDependencies::AddLevel(UWorld* World)
{
	FMantlePlaceDependencies& Out = *this;
	// The exporter's own filter (FMantlePlaceExporter::Export pass 1), so what is converted is what is published.
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const AActor* Actor = *It;
		if (!IsValid(Actor) || FMantlePlaceExporter::IsEngineInfrastructure(Actor) || FMantlePlaceExporter::IsProvidedByMantle(Actor))
		{
			continue;
		}
		EMantleEntityType Type;
		if (!FMantlePlaceExporter::ClassifyActor(Actor, Type))
		{
			continue;
		}
		if (Type == EMantleEntityType::StaticMesh)
		{
			// A negative scale publishes as the mirrored copy of the mesh (#628): the one Export writes, or nothing when it can't be made.
			const FMantleMirrorResult Mirror = FMantleActorDecompose::MirrorForActor(Actor);
			if (!Mirror.bNeeded)
			{
				Out.AddActor(Cast<AStaticMeshActor>(Actor));
			}
			else if (Mirror.bOk)
			{
				Out.AddComponent(Cast<AStaticMeshActor>(Actor)->GetStaticMeshComponent(), Actor->GetActorLabel(), Mirror.Mesh);
			}
		}
		else if (Type == EMantleEntityType::WaterBody)
		{
			// GhzGarage/mantle#997: a custom body's mesh is uploaded.
			FMantleWaterBodyData Body;
			if (FMantleWaterBodyExport::ReadBody(Actor, Body) && Body.Mesh.IsValid())
			{
				Out.AddMesh(Body.Mesh.Get(), Actor->GetActorLabel());
			}
		}
		else if (Type == EMantleEntityType::SoundEmitter)
		{
			Out.AddSoundActor(Actor);
		}
		else if (Type == EMantleEntityType::SkeletalMesh)
		{
			Out.AddSkeletalActor(Actor);
		}
		else if (Type == EMantleEntityType::Group)
		{
			// A Blueprint prefab's mesh and sound parts (#468), which Export writes as StaticMesh
			// and SoundEmitter entities.
			const FString Label = Actor->GetActorLabel();
			TArray<FMantlePrefabPart> Parts;
			FMantlePlaceExporter::CollectPrefabParts(Actor, Parts);
			for (const FMantlePrefabPart& Part : Parts)
			{
				if (Part.Type == EMantleEntityType::StaticMesh)
				{
					Out.AddComponent(Cast<UStaticMeshComponent>(Part.Component), Label, Part.MirroredMesh);
				}
				else if (Part.Type == EMantleEntityType::SkeletalMesh)
				{
					Out.AddSkeletalComponent(Cast<USkeletalMeshComponent>(Part.Component), Label);
				}
				else if (Part.Type == EMantleEntityType::SoundEmitter)
				{
					Out.AddSoundComponent(Cast<UAudioComponent>(Part.Component), Label);
				}
				else if (Part.Type == EMantleEntityType::Effect && Part.EffectProperties.IsValid())
				{
					// #628: a translated particle emitter's texture, named by object path (FMantleEffectExport::Translate).
					FString TexturePath;
					if (Part.EffectProperties->TryGetStringField(TEXT("texture"), TexturePath))
					{
						Out.AddEffectTexture(FMantleEffectExport::TextureForPath(TexturePath), Label);
					}
				}
			}
		}
		else if (Type == EMantleEntityType::Effect)
		{
			// #628: a Mantle Effect actor's sprite texture.
			if (const AMantleEffect* Effect = Cast<AMantleEffect>(Actor); Effect && Effect->Archetype == EMantleEffectArchetype::Sprites)
			{
				Out.AddEffectTexture(Effect->SpritesTexture.Get(), Actor->GetActorLabel());
			}
		}
		else if (Type == EMantleEntityType::Decal)
		{
			Out.AddDecal(Actor);
		}
		else if (Type == EMantleEntityType::VehicleSpawn)
		{
			Out.AddVehicleSpawn(Actor);
		}
		else if (Type == EMantleEntityType::WeaponSpawn)
		{
			Out.AddWeaponSpawn(Actor);
		}
		else if (Type == EMantleEntityType::ItemSpawn)
		{
			Out.AddItemSpawn(Actor);
		}
		else if (Type == EMantleEntityType::Scatter)
		{
			Out.AddScatter(Actor);
		}
		else if (Type == EMantleEntityType::VoxelWorld)
		{
			// #168 step 6: a block world's blocks and tiles.
			Out.AddVoxelWorld(Actor);
		}
	}
	// Instanced meshes after the actors, as Export writes them (#467): the same sources, on any actor.
	for (const UInstancedStaticMeshComponent* Component : FMantlePlaceExporter::CollectInstanceSources(World))
	{
		const AActor* Owner = Component->GetOwner();
		Out.AddComponent(Component, Owner->GetActorLabel());
		// The mirrored copies Export places negative-scale instances with (GhzGarage/mantle#818), the same ones, so they upload too.
		TArray<UStaticMesh*> Mirrors;
		FMantlePlaceExporter::CollectInstanceMirrors(Component, Mirrors);
		for (UStaticMesh* Mirrored : Mirrors)
		{
			Out.AddComponent(Component, Owner->GetActorLabel(), Mirrored);
		}
	}
	// Spline meshes baked into static meshes, where Export writes them (#628): they upload like any project mesh.
	Out.AddSplineMeshes(World);
	// Cables baked the same way (FMantleCableBake).
	Out.AddCableMeshes(World);
	// BSP baked the same way (FMantleBrushBake).
	Out.AddBrushMeshes(World);
	// The landscapes, where Export writes them (#466): each one a Terrain, as many as the place's limits hold (Check names the rest).
	for (const AActor* Landscape : FMantleTerrainExport::TerrainLandscapes(World))
	{
		Out.AddTerrain(Landscape);
	}
}

void FMantlePlaceDependencies::AddSplineMeshes(UWorld* World)
{
	// The bake is cached while its sources are unchanged, so Export finds these same meshes (and keys).
	const FMantleSplineBakeResult Bake = FMantleSplineMeshBake::Bake(World, FMantlePlaceAssetLimits::FromContract());
	for (const FMantleBakedSplineMesh& Baked : Bake.Meshes)
	{
		AddMesh(Baked.Mesh, Baked.OwnerLabel, /*bCollisionOnly*/ !Baked.bVisible);
	}
}

void FMantlePlaceDependencies::AddCableMeshes(UWorld* World)
{
	// Cached while the cables are unchanged, as the spline bake is, so Export finds these same meshes (and keys).
	const FMantleSplineBakeResult Bake = FMantleCableBake::Bake(World, FMantlePlaceAssetLimits::FromContract());
	for (const FMantleBakedSplineMesh& Baked : Bake.Meshes)
	{
		AddMesh(Baked.Mesh, Baked.OwnerLabel);
	}
}

void FMantlePlaceDependencies::AddBrushMeshes(UWorld* World)
{
	// Cached while the brushes are unchanged, so Export finds these same meshes (and keys).
	const FMantleSplineBakeResult Bake = FMantleBrushBake::Bake(World, FMantlePlaceAssetLimits::FromContract());
	for (const FMantleBakedSplineMesh& Baked : Bake.Meshes)
	{
		AddMesh(Baked.Mesh, Baked.OwnerLabel);
	}
	// The Blocking Volumes baked into hidden collision (F17b): never drawn, so no render data or materials.
	const FMantleSplineBakeResult Volumes = FMantleBrushBake::BakeVolumes(World, FMantlePlaceAssetLimits::FromContract());
	for (const FMantleBakedSplineMesh& Baked : Volumes.Meshes)
	{
		AddMesh(Baked.Mesh, Baked.OwnerLabel, /*bCollisionOnly*/ !Baked.bVisible);
	}
}

void FMantlePlaceDependencies::AddTerrain(const AActor* Landscape)
{
	if (!Landscape)
	{
		return;
	}
	const FString Key = FMantleTerrainExport::HeightfieldKey(Landscape);
	if (Terrains.ContainsByPredicate([&Key](const FMantleGatheredTerrain& Terrain) { return Terrain.Key == Key; }))
	{
		return;
	}
	const FString Label = Landscape->GetActorLabel();
	FMantleGatheredTerrain& Terrain = Terrains.AddDefaulted_GetRef();
	Terrain.Landscape = const_cast<AActor*>(Landscape);
	Terrain.Key = Key;
	Terrain.Name = Label;

	// Its grass (#628): the meshes and material overrides Export names, uploaded like a Static Mesh Actor's.
	FMantleTerrainGrassExport::AddAssets(Landscape, *this, Label);

	// The layers drawn from the landscape's own material (#628): the transient material each one is made into, which Export
	// and the converter find again by the same name. Only the layers that are kept, so a folded one uploads nothing.
	{
		FMantleTerrainSource Source;
		FString Problem;
		TArray<FMantleTerrainLayerChoice> Chosen;
		TArray<FMantleValidationIssue> Ignored;
		if (FMantleTerrainExport::ReadLandscape(Landscape, Source, Problem)
			&& FMantleTerrainExport::ChooseLayers(Landscape->GetWorld(), Source, Label, Chosen, Ignored))
		{
			AddTerrainLayerMaterials(Chosen, Label);
		}
	}

	// Every entry's material, whether or not its layer turns out to be painted: which layers carry
	// paint is only known from the landscape's weights, which the converter reads.
	const AMantlePlaceSettingsActor* Settings = AMantlePlaceSettingsActor::Find(Landscape->GetWorld());
	if (!Settings)
	{
		return;
	}
	for (const FMantleTerrainLayerSetting& Layer : Settings->TerrainLayers)
	{
		AddMaterial(Layer.Material.Get(), Label);
	}
}

void FMantlePlaceDependencies::AddWeaponSpawn(const AActor* Actor)
{
	const AMantleWeaponSpawnPoint* Spawn = Cast<AMantleWeaponSpawnPoint>(Actor);
	if (!Spawn || !Spawn->StorageItem.IsEmpty() || !AMantleWeaponSpawnPoint::IsBuilderName(Spawn->Weapon))
	{
		return; // a spawn with an uploaded WeaponId or a stored weapon uploads nothing
	}
	const FString Label = Actor->GetActorLabel();
	AddBuiltWeapon(Spawn->Weapon, Label); // when it cannot be added, Check (FMantlePlaceValidator) names it
}

void FMantlePlaceDependencies::AddItemSpawn(const AActor* Actor)
{
	const AMantleItemSpawnPoint* Spawn = Cast<AMantleItemSpawnPoint>(Actor);
	if (!Spawn)
	{
		return;
	}
	// A model that is not a project Static Mesh is Check's to name (FMantleItemSpawnModel::Problem).
	AddMesh(FMantleItemSpawnModel::LoadMesh(Spawn->ModelId), Actor->GetActorLabel());
}

bool FMantlePlaceDependencies::AddBuiltWeapon(const FString& WeaponName, const FString& Label)
{
	if (!AMantleWeaponSpawnPoint::IsBuilderName(WeaponName))
	{
		return false;
	}
	const FString Key = FMantlePlaceAssets::WeaponKey(WeaponName);
	if (FMantleGatheredWeapon* Existing = Weapons.FindByPredicate([&Key](const FMantleGatheredWeapon& Entry) { return Entry.Key == Key; }))
	{
		Existing->UsedBy.AddUnique(Label);
		return true;
	}
	// Every weapon has its 3D model (#897: a fist weapon's too) beside its settings file.
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *AMantleWeaponSpawnPoint::BuiltMeshObjectPath(WeaponName), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Mesh || !FPaths::FileExists(AMantleWeaponSpawnPoint::BuiltDocumentFile(WeaponName)))
	{
		return false;
	}
	// #898: its extra parts' models and its attack sounds, from its folder. A file that names one that is not there gathers what
	// it can; Check and the converter (WeaponDocumentProblem) name the problem.
	FString Text;
	FMantleBuiltWeaponParts Parts;
	if (FFileHelper::LoadFileToString(Text, *AMantleWeaponSpawnPoint::BuiltDocumentFile(WeaponName)))
	{
		FMantlePlaceAssets::WeaponDocumentProblem(WeaponName, Text, &Parts);
	}
	FMantleGatheredWeapon& Entry = Weapons.AddDefaulted_GetRef();
	Entry.Key = Key;
	Entry.Name = WeaponName;
	Entry.Mesh = Mesh;
	Entry.UsedBy.Add(Label);
	// #892: a weapon names its slots' materials by uploaded id only (the weapon cook refuses a library id such as ast_mat_basic),
	// so a slot on a library material, or on none (Unreal's default surface), uploads that material as a project material does.
	// The extra parts' slots too (#898).
	auto AddWeaponMaterial = [this, &Label](UMaterialInterface* Material)
	{
		Material = Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface);
		const FString MaterialKey = FMantlePlaceAssets::MaterialKey(Material);
		FMantleGatheredMaterial* Existing = Materials.FindByPredicate([&MaterialKey](const FMantleGatheredMaterial& Gathered) { return Gathered.Key == MaterialKey; });
		if (!Existing)
		{
			Existing = &Materials.AddDefaulted_GetRef();
			Existing->Material = Material;
			Existing->Key = MaterialKey;
			Existing->Name = Material->GetName();
		}
		Existing->UsedBy.AddUnique(Label);
	};
	// Each model uploads as any skeletal mesh (or mesh) does, with the material of each of its slots, before the weapon.
	auto AddSkeletalModel = [this, &Label, &AddWeaponMaterial](USkeletalMesh* Model)
	{
		AddSkeletalMesh(Model, Label);
		const TArray<FSkeletalMaterial>& ModelMaterials = Model->GetMaterials();
		for (const int32 Slot : FMantlePlaceAssets::SkeletalUploadSlots(Model))
		{
			AddWeaponMaterial(ModelMaterials.IsValidIndex(Slot) ? ModelMaterials[Slot].MaterialInterface.Get() : nullptr);
		}
	};
	AddSkeletalModel(Mesh);
	// An extra part's model, or (#905) the round's: a skeletal mesh or a mesh, with every slot's material.
	auto AddPartModel = [this, &Label, &AddWeaponMaterial, &AddSkeletalModel](UObject* Model)
	{
		if (USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Model))
		{
			AddSkeletalModel(Skeletal);
		}
		else if (UStaticMesh* Static = Cast<UStaticMesh>(Model))
		{
			AddMesh(Static, Label);
			for (const int32 Slot : FMantlePlaceAssets::UploadSlots(Static))
			{
				AddWeaponMaterial(FMantlePlaceAssets::MeshSlotMaterial(Static, Slot));
			}
		}
	};
	for (UObject* Model : Parts.Attachments)
	{
		AddPartModel(Model);
	}
	AddPartModel(Parts.Projectile);
	AddSound(Parts.Fire, Label);
	AddSound(Parts.FireSuppressed, Label);
	return true;
}

void FMantlePlaceDependencies::AddVehicleSpawn(const AActor* Actor)
{
	const AMantleVehicleSpawnPoint* Spawn = Cast<AMantleVehicleSpawnPoint>(Actor);
	UMantleVehicleSource* Source = Spawn ? Spawn->Vehicle.LoadSynchronous() : nullptr;
	if (!Source)
	{
		return; // Check names it; a spawn with an uploaded VehicleId uploads nothing
	}
	const FString Label = Actor->GetActorLabel();
	const FString Key = FMantleVehicleConverter::VehicleKey(Source);
	FMantleGatheredVehicle* Existing = Vehicles.FindByPredicate([&Key](const FMantleGatheredVehicle& Entry) { return Entry.Key == Key; });
	if (Existing)
	{
		Existing->UsedBy.AddUnique(Label);
		return;
	}
	Existing = &Vehicles.AddDefaulted_GetRef();
	Existing->Vehicle = Source;
	Existing->Key = Key;
	Existing->Name = Source->GetName();
	Existing->UsedBy.Add(Label);

	// Its liveries (#488): uploaded as they are, as a decal's base color is (alpha kept), before the vehicle. A livery
	// that does not load gathers nothing: Check says so.
	for (const TSoftObjectPtr<UTexture2D>& Livery : Source->Paint.Liveries)
	{
		UTexture2D* Texture = Livery.LoadSynchronous();
		if (!Texture)
		{
			continue;
		}
		const FString TextureKey = FMantlePlaceAssets::DecalTextureKey(Texture, /*bNormal*/ false);
		FMantleGatheredTexture* Gathered = Textures.FindByPredicate([&TextureKey](const FMantleGatheredTexture& Entry) { return Entry.Key == TextureKey; });
		if (!Gathered)
		{
			Gathered = &Textures.AddDefaulted_GetRef();
			Gathered->Texture = Texture;
			Gathered->Key = TextureKey;
			Gathered->Name = Texture->GetName();
			Gathered->bLivery = true;
		}
		Gathered->UsedBy.AddUnique(Label);
	}

	// Its attached parts (#435 item 2): each mesh uploads as a mesh does, before the vehicle, with the material each of its upload
	// slots publishes with (library ones skipped: the part draws Mantle's default surface there). A part that does not load, or
	// names a library mesh, gathers nothing: Check says so.
	for (const FMantleVehicleSourcePart& Part : Source->Parts)
	{
		const UStaticMesh* PartMesh = Part.Mesh.LoadSynchronous();
		if (!PartMesh || FMantlePlaceAssets::IsLibraryAsset(PartMesh))
		{
			continue;
		}
		const FString MeshKey = FMantlePlaceAssets::MeshKey(PartMesh);
		FMantleGatheredMesh* GatheredMesh = Meshes.FindByPredicate([&MeshKey](const FMantleGatheredMesh& Entry) { return Entry.Key == MeshKey; });
		if (!GatheredMesh)
		{
			GatheredMesh = &Meshes.AddDefaulted_GetRef();
			GatheredMesh->Mesh = const_cast<UStaticMesh*>(PartMesh);
			GatheredMesh->Key = MeshKey;
			GatheredMesh->Name = PartMesh->GetName();
		}
		GatheredMesh->UsedBy.AddUnique(Label);
		GatheredMesh->bCollisionOnly = false; // drawn here
		for (const int32 Slot : FMantlePlaceAssets::UploadSlots(PartMesh))
		{
			// Glass, tires, chrome, carbon fiber and lamps are Mantle's own materials: nothing to convert or upload for them.
			if (!FMantleVehicleBuiltInMaterials::ForPartSlot(Part, PartMesh, Slot).IsEmpty())
			{
				continue;
			}
			AddMaterial(FMantleVehicleConverter::PartSlotMaterial(Part, PartMesh, Slot), Label, FMantleVehicleConverter::PartSlotIsTintMask(Part, PartMesh, Slot));
		}
	}

	// Its horn's sound (#546): uploaded as a SoundEmitter's is, before the vehicle, and counted in the place's sound budget. A
	// library sound, a cue or a MetaSound gathers nothing: Check says why (FMantleVehicleConverter::CheckSource).
	AddSound(Source->Tuning.HornSound.LoadSynchronous(), Label);

	// The materials its body (and any tire mesh) draws with, as the upload reads them. A body that cannot be
	// read gathers none: Check says why (FMantleVehicleConverter::CheckSource).
	// Read at its Size and with its UV1, as the converter reads it: a section baked over its own triangles (FMantleBakeMesh) is keyed on them.
	FMantleGlbMesh Body;
	TArray<UMaterialInterface*> BodyMaterials;
	FString Error;
	if (!FMantleVehicleConverter::ReadBody(*Source, Body, BodyMaterials, Error, /*bApplyFitScale*/ true, /*bSecondUv*/ true))
	{
		return;
	}
	const TArray<FString> BodySections = FMantleVehicleConverter::UniqueSectionNames(Body.MaterialNames);
	for (int32 Index = 0; Index < BodyMaterials.Num(); ++Index)
	{
		if (BodySections.IsValidIndex(Index) && !FMantleVehicleBuiltInMaterials::ForSection(*Source, BodySections[Index], BodyMaterials[Index]).IsEmpty())
		{
			continue;
		}
		AddMaterial(BodyMaterials[Index], Label, BodySections.IsValidIndex(Index) && FMantleVehicleConverter::BodySectionIsTintMask(*Source, BodySections[Index], BodyMaterials[Index]),
			FMantlePlaceAssets::SectionBakeMesh(Body, Index, BodyMaterials[Index], !BodySections.IsValidIndex(Index) ? false
				: !FMantlePlaceAssets::VehicleSectionKeepsUv0(*Source, BodySections[Index])));
	}
}

void FMantlePlaceDependencies::AddSoundActor(const AActor* Actor)
{
	const AAmbientSound* Ambient = Cast<AAmbientSound>(Actor);
	if (!Ambient)
	{
		return;
	}
	AddSoundComponent(Ambient->GetAudioComponent(), Actor->GetActorLabel());
}

void FMantlePlaceDependencies::AddSoundComponent(const UAudioComponent* Audio, const FString& Label)
{
	AddSound(Audio ? Audio->Sound.Get() : nullptr, Label);
}

void FMantlePlaceDependencies::AddSound(const USoundBase* Sound, const FString& Label)
{
	// A Sound Cue uploads as the sound wave it publishes as (#818).
	USoundWave* Wave = const_cast<USoundWave*>(Cast<USoundWave>(FMantlePlaceAssets::PublishedSound(Sound)));
	// MetaSounds (a procedural wave) and generated waves are not uploads: Check says why.
	if (!Wave || Wave->IsA<USoundWaveProcedural>() || FMantlePlaceAssets::IsLibraryAsset(Wave))
	{
		return;
	}
	const FString Key = FMantlePlaceAssets::SoundKey(Wave);
	FMantleGatheredSound* Existing = Sounds.FindByPredicate([&Key](const FMantleGatheredSound& Entry) { return Entry.Key == Key; });
	if (!Existing)
	{
		Existing = &Sounds.AddDefaulted_GetRef();
		Existing->Sound = Wave;
		Existing->Key = Key;
		Existing->Name = Wave->GetName();
	}
	Existing->UsedBy.AddUnique(Label);
}

void FMantlePlaceDependencies::AddSkeletalActor(const AActor* Actor)
{
	const ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor);
	AddSkeletalComponent(SkeletalActor ? SkeletalActor->GetSkeletalMeshComponent() : nullptr, Actor->GetActorLabel());
}

void FMantlePlaceDependencies::AddSkeletalComponent(const USkeletalMeshComponent* Component, const FString& Label)
{
	FMantleSkeletalPlayback Playback;
	FString Why;
	FString Fix;
	if (!FMantlePlaceAssets::ReadSkeletalComponent(Component, Playback, Why, Fix))
	{
		return; // Check and Export say why.
	}

	const FString MeshKey = FMantlePlaceAssets::SkeletalMeshKey(Playback.Mesh);
	FMantleGatheredSkeletalMesh* Mesh = SkeletalMeshes.FindByPredicate([&MeshKey](const FMantleGatheredSkeletalMesh& Entry) { return Entry.Key == MeshKey; });
	if (!Mesh)
	{
		Mesh = &SkeletalMeshes.AddDefaulted_GetRef();
		Mesh->Mesh = const_cast<USkeletalMesh*>(Playback.Mesh);
		Mesh->Key = MeshKey;
		Mesh->Name = Playback.Mesh->GetName();
	}
	Mesh->UsedBy.AddUnique(Label);

	// Every slot's effective material: an uploaded skeletal mesh carries only its slots' names.
	for (const int32 Slot : FMantlePlaceAssets::SkeletalUploadSlots(Playback.Mesh))
	{
		AddMaterial(FMantlePlaceAssets::EffectiveSkeletalMaterial(Component, Slot), Label);
	}

	if (Playback.Sequence)
	{
		const FString ClipKey = FMantlePlaceAssets::ClipKey(Playback.Sequence, Playback.Mesh);
		FMantleGatheredClip* Clip = Clips.FindByPredicate([&ClipKey](const FMantleGatheredClip& Entry) { return Entry.Key == ClipKey; });
		if (!Clip)
		{
			Clip = &Clips.AddDefaulted_GetRef();
			Clip->Sequence = const_cast<UAnimSequence*>(Playback.Sequence);
			Clip->Mesh = const_cast<USkeletalMesh*>(Playback.Mesh);
			Clip->Key = ClipKey;
			Clip->Name = Playback.Sequence->GetName();
		}
		Clip->UsedBy.AddUnique(Label);
	}
}

void FMantlePlaceDependencies::AddSkeletalMesh(const USkeletalMesh* Mesh, const FString& Label)
{
	if (!Mesh)
	{
		return;
	}
	const FString MeshKey = FMantlePlaceAssets::SkeletalMeshKey(Mesh);
	FMantleGatheredSkeletalMesh* Entry = SkeletalMeshes.FindByPredicate([&MeshKey](const FMantleGatheredSkeletalMesh& Existing) { return Existing.Key == MeshKey; });
	if (!Entry)
	{
		Entry = &SkeletalMeshes.AddDefaulted_GetRef();
		Entry->Mesh = const_cast<USkeletalMesh*>(Mesh);
		Entry->Key = MeshKey;
		Entry->Name = Mesh->GetName();
	}
	Entry->UsedBy.AddUnique(Label);

	// No component overrides anything, so each slot uploads the mesh's own material.
	const TArray<FSkeletalMaterial>& MeshMaterials = Mesh->GetMaterials();
	for (const int32 Slot : FMantlePlaceAssets::SkeletalUploadSlots(Mesh))
	{
		UMaterialInterface* Material = MeshMaterials.IsValidIndex(Slot) ? MeshMaterials[Slot].MaterialInterface.Get() : nullptr;
		AddMaterial(Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface), Label);
	}
}

FString FMantlePlaceAssets::MeshKey(const UStaticMesh* Mesh)
{
	return Mesh ? TEXT("mesh:") + Mesh->GetPathName() : FString();
}

FName FMantlePlaceAssets::UniqueBakedMeshName(UObject* Outer, const FString& IntendedName)
{
	FString Base = IntendedName;
	if (Base.Len() > 0 && FChar::IsDigit(Base[Base.Len() - 1]))
	{
		Base += TEXT("_");
	}
	return MakeUniqueObjectName(Outer, UStaticMesh::StaticClass(), FName(*Base));
}

FString FMantlePlaceAssets::PublishedMeshName(const UStaticMesh& Mesh)
{
	if (Mesh.GetOutermost() != GetTransientPackage())
	{
		return Mesh.GetName();
	}
	// Without the engine's number; the underscore UniqueBakedMeshName added after a trailing digit goes too (no intended name ends in one).
	FString Name = Mesh.GetFName().GetPlainNameString();
	Name.RemoveFromEnd(TEXT("_"));
	return Name;
}

FString FMantlePlaceAssets::SkeletalMeshKey(const USkeletalMesh* Mesh)
{
	return Mesh ? TEXT("skeletalmesh:") + Mesh->GetPathName() : FString();
}

FString FMantlePlaceAssets::WeaponKey(const FString& WeaponName)
{
	return TEXT("weapon:/Game/MantleWeapons/") + WeaponName;
}

FString FMantlePlaceAssets::WeaponDocumentProblem(const FString& WeaponName, const FString& DocumentText, FMantleBuiltWeaponParts* OutParts)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(DocumentText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return TEXT("has a settings file that cannot be read");
	}
	// #898: the builder copies each extra part's model and each attack sound into the weapon's folder, under the local name it writes.
	auto Load = [&WeaponName](const FString& LocalName) -> UObject*
	{
		bool bPlainName = !LocalName.IsEmpty();
		for (const TCHAR Char : LocalName)
		{
			bPlainName = bPlainName && (FChar::IsAlnum(Char) || Char == TEXT('_'));
		}
		return bPlainName ? LoadObject<UObject>(nullptr, *FString::Printf(TEXT("/Game/MantleWeapons/%s/%s.%s"), *WeaponName, *LocalName, *LocalName),
			nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
	};
	FMantleBuiltWeaponParts Parts;
	const TArray<TSharedPtr<FJsonValue>>* Attachments = nullptr;
	if (Root->TryGetArrayField(TEXT("attachments"), Attachments) && Attachments)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Attachments)
		{
			const TSharedPtr<FJsonObject>* Attachment = nullptr;
			FString LocalName;
			FString Effect;
			if (Value.IsValid() && Value->TryGetObject(Attachment) && Attachment)
			{
				(*Attachment)->TryGetStringField(TEXT("mesh"), LocalName);
				(*Attachment)->TryGetStringField(TEXT("effect"), Effect);
			}
			// #904: an effect-only attachment is a built-in effect: no model to upload (null keeps the parts in the document's order).
			if (LocalName.IsEmpty() && !Effect.IsEmpty())
			{
				Parts.Attachments.Add(nullptr);
				continue;
			}
			UObject* Model = Load(LocalName);
			if (!Cast<UStaticMesh>(Model) && !Cast<USkeletalMesh>(Model))
			{
				return FString::Printf(TEXT("has an extra part whose model '%s' is missing from its folder"), *LocalName);
			}
			Parts.Attachments.Add(Model);
		}
	}
	// #905: the model a launcher's round or an arrow flies as, copied beside the weapon as an extra part's is.
	const TSharedPtr<FJsonObject>* Projectile = nullptr;
	FString ProjectileName;
	if (Root->TryGetObjectField(TEXT("projectile"), Projectile) && Projectile && (*Projectile)->TryGetStringField(TEXT("mesh"), ProjectileName))
	{
		UObject* Model = Load(ProjectileName);
		if (!Cast<UStaticMesh>(Model) && !Cast<USkeletalMesh>(Model))
		{
			return FString::Printf(TEXT("has a round or arrow whose model '%s' is missing from its folder"), *ProjectileName);
		}
		Parts.Projectile = Model;
	}
	const TSharedPtr<FJsonObject>* Sounds = nullptr;
	if (Root->TryGetObjectField(TEXT("sounds"), Sounds) && Sounds)
	{
		for (USoundWave** Into : { &Parts.Fire, &Parts.FireSuppressed })
		{
			FString LocalName;
			if (!(*Sounds)->TryGetStringField(Into == &Parts.Fire ? TEXT("fire") : TEXT("fireSuppressed"), LocalName))
			{
				continue;
			}
			USoundWave* Wave = Cast<USoundWave>(Load(LocalName));
			if (!Wave)
			{
				return FString::Printf(TEXT("has an attack sound '%s' that is missing from its folder"), *LocalName);
			}
			FString Why;
			FString Fix;
			if (!CheckSoundRule(Wave, FMantlePlaceAssetLimits::FromContract(), Why, Fix))
			{
				return FString::Printf(TEXT("has an attack sound '%s', which %s"), *Wave->GetName(), *Why);
			}
			*Into = Wave;
		}
	}
	// mantle #333: an item's own clips, each copied beside the weapon under the local name the file writes; a slot that already names an
	// uploaded id (a clip from a pack the creator owns) has nothing to load.
	const TSharedPtr<FJsonObject>* ClipsBlock = nullptr;
	if (Root->TryGetObjectField(TEXT("clips"), ClipsBlock) && ClipsBlock)
	{
		for (const TCHAR* SlotName : FMantleCreatorClips::ItemSlotNames())
		{
			FString LocalName;
			if (!(*ClipsBlock)->TryGetStringField(SlotName, LocalName) || LocalName.StartsWith(TEXT("ast_")))
			{
				continue;
			}
			UAnimSequence* Sequence = Cast<UAnimSequence>(Load(LocalName));
			if (!Sequence)
			{
				return FString::Printf(TEXT("has a %s clip '%s' that is missing from its folder"), SlotName, *LocalName);
			}
			Parts.Clips.Add(FName(SlotName), Sequence);
		}
	}
	if (OutParts)
	{
		*OutParts = MoveTemp(Parts);
	}
	return FString();
}

FString FMantlePlaceAssets::ClipKey(const UAnimSequence* Sequence, const USkeletalMesh* Mesh)
{
	return Sequence && Mesh ? FString::Printf(TEXT("animclip:%s@%s"), *Sequence->GetPathName(), *Mesh->GetPathName()) : FString();
}

bool FMantlePlaceAssets::ReadSkeletalComponent(const USkeletalMeshComponent* Component, FMantleSkeletalPlayback& Out, FString& OutWhy, FString& OutFix)
{
	Out = FMantleSkeletalPlayback();
	const USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh)
	{
		OutWhy = TEXT("has no skeletal mesh.");
		OutFix = TEXT("Set its Skeletal Mesh Asset, or delete it.");
		return false;
	}
	Out.Mesh = Mesh;

	switch (Component->GetAnimationMode())
	{
	case EAnimationMode::AnimationBlueprint:
		// Without an Anim Class it plays nothing: the reference pose, which publishes as such.
		if (Component->AnimClass)
		{
			OutWhy = FString::Printf(TEXT("plays the Animation Blueprint '%s', which Mantle cannot publish: a place's skeletal mesh plays one animation clip."),
				*Component->AnimClass->GetName());
			OutFix = TEXT("Set its Animation Mode to Use Animation Asset and pick one Animation Sequence as Anim to Play, or clear its Anim Class to publish it holding its reference pose.");
			return false;
		}
		return true;

	case EAnimationMode::AnimationSingleNode:
		break;

	default:
		OutWhy = TEXT("uses a custom animation mode, which Mantle cannot publish.");
		OutFix = TEXT("Set its Animation Mode to Use Animation Asset and pick one Animation Sequence as Anim to Play.");
		return false;
	}

	const FSingleAnimationPlayData& Data = Component->AnimationData;
	const UAnimationAsset* Asset = Data.AnimToPlay;
	if (!Asset)
	{
		return true;
	}
	const UAnimSequence* Sequence = Cast<UAnimSequence>(Asset);
	if (!Sequence)
	{
		OutWhy = FString::Printf(TEXT("plays '%s', a %s; Mantle publishes Animation Sequences only."), *Asset->GetName(), *Asset->GetClass()->GetName());
		OutFix = TEXT("Pick an Animation Sequence as its Anim to Play (a montage or blend space can be baked to one with Create Asset > Create Animation).");
		return false;
	}
	const USkeleton* MeshSkeleton = Mesh->GetSkeleton();
	const USkeleton* SequenceSkeleton = Sequence->GetSkeleton();
	if (SequenceSkeleton != MeshSkeleton && !(MeshSkeleton && SequenceSkeleton && MeshSkeleton->IsCompatibleForEditor(SequenceSkeleton)))
	{
		OutWhy = FString::Printf(TEXT("plays '%s', which was made for the skeleton '%s', not its mesh's ('%s')."), *Sequence->GetName(),
			SequenceSkeleton ? *SequenceSkeleton->GetName() : TEXT("none"), MeshSkeleton ? *MeshSkeleton->GetName() : TEXT("none"));
		OutFix = TEXT("Pick a sequence made for the mesh's skeleton, or retarget this one onto it.");
		return false;
	}
	// Not playing holds the pose at its initial position: a play rate of 0.
	const double Rate = Data.bSavedPlaying ? static_cast<double>(Data.SavedPlayRate) : 0.0;
	if (!(Rate >= 0.0) || Rate > FMantlePlaceLimits::MaxClipPlayRate)
	{
		OutWhy = FString::Printf(TEXT("plays '%s' at a rate of %g; a place plays clips forwards, at 0 to %g times their speed."),
			*Sequence->GetName(), Rate, FMantlePlaceLimits::MaxClipPlayRate);
		OutFix = FString::Printf(TEXT("Set its PlayRate (under Animation, advanced) between 0 and %g."), FMantlePlaceLimits::MaxClipPlayRate);
		return false;
	}
	const double Position = static_cast<double>(Data.SavedPosition);
	if (!(Position >= 0.0) || Position > FMantlePlaceLimits::MaxClipStartOffsetSeconds)
	{
		OutWhy = FString::Printf(TEXT("starts '%s' at %g s; a place starts clips 0 to %g s in."), *Sequence->GetName(), Position,
			FMantlePlaceLimits::MaxClipStartOffsetSeconds);
		OutFix = TEXT("Set its Initial Position within the clip.");
		return false;
	}
	Out.Sequence = Sequence;
	Out.bLoop = Data.bSavedLooping;
	Out.PlayRate = Rate;
	Out.StartOffset = Position;
	return true;
}

TArray<int32> FMantlePlaceAssets::SkeletalUploadSlots(const USkeletalMesh* Mesh)
{
	return FMantleCosmeticExport::UploadMaterialSlots(Mesh, 0);
}

UMaterialInterface* FMantlePlaceAssets::EffectiveSkeletalMaterial(const USkeletalMeshComponent* Component, int32 Slot)
{
	UMaterialInterface* Material = Component ? Component->GetMaterial(Slot) : nullptr;
	return Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface);
}

void FMantlePlaceAssets::CheckSkeletalMesh(const USkeletalMesh* Mesh, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits,
	TArray<FMantleValidationIssue>& OutIssues)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Mesh)
	{
		return;
	}
	const FString Subject = WithUsers(TEXT("Skeletal mesh ") + Quoted(Mesh), UsedBy);
	if (!Mesh->GetResourceForRendering() || !Mesh->GetResourceForRendering()->LODRenderData.IsValidIndex(0))
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			Subject + TEXT(" has no render data, so it cannot be converted."),
			TEXT("Open the mesh in the editor once (or re-import it), then try again.") });
		return;
	}
	const int32 Bones = Mesh->GetRefSkeleton().GetRawBoneNum();
	if (Bones > Limits.MaxSkeletalBones)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s has %d bones; a place skeletal mesh may have at most %d."), *Subject, Bones, Limits.MaxSkeletalBones),
			TEXT("Use a simpler rig, or remove the bones it does not need (Skeleton Tree > Remove Bone from LOD is not enough: the bones must leave the mesh).") });
	}
	const int32 Triangles = FMantleCosmeticExport::CountTriangles(Mesh, 0);
	if (Triangles > Limits.MaxSkeletalTriangles)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s has %s triangles in LOD 0; a place skeletal mesh may have at most %s."),
				*Subject, *Thousands(Triangles), *Thousands(Limits.MaxSkeletalTriangles)),
			TEXT("Use a lower-detail version of it (the skeletal mesh editor's LOD reduction can make one).") });
	}
	const int32 Slots = SkeletalUploadSlots(Mesh).Num();
	if (Slots > Limits.MaxSkeletalSections)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s has %d material slots; a place skeletal mesh may have at most %d."), *Subject, Slots, Limits.MaxSkeletalSections),
			FString::Printf(TEXT("Give it %d materials or fewer."), Limits.MaxSkeletalSections) });
	}
	else if (Slots > FMantlePlaceAssetLimits::MaterialsComfort)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s draws %d materials."), *Subject, Slots),
			TEXT("It publishes as it is. Each material is a separate draw, so fewer materials keep the place lighter.") });
	}
}

void FMantlePlaceAssets::CheckClip(const UAnimSequence* Sequence, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits,
	TArray<FMantleValidationIssue>& OutIssues)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Sequence)
	{
		return;
	}
	const double Length = Sequence->GetPlayLength();
	if (Length > Limits.MaxClipSeconds + 1.0e-6)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s is %.2f s long; a place animation clip may be at most %g s."),
				*WithUsers(TEXT("Animation ") + Quoted(Sequence), UsedBy), Length, Limits.MaxClipSeconds),
			TEXT("Trim the animation (Animation editor > Remove frames), or split it.") });
	}
}

FString FMantlePlaceAssets::SoundKey(const USoundBase* Sound)
{
	return Sound ? TEXT("sound:") + Sound->GetPathName() : FString();
}

bool FMantlePlaceAssets::CheckSoundRule(const USoundBase* Sound, const FMantlePlaceAssetLimits& Limits, FString& OutWhy, FString& OutFix)
{
	OutWhy.Reset();
	OutFix.Reset();
	if (!Sound)
	{
		OutWhy = TEXT("is missing");
		OutFix = TEXT("Assign a sound wave imported from a WAV file.");
		return false;
	}
	// A MetaSound Source is a procedural wave, so it is named before the generated-wave rule. Named
	// by class, since MantleCore links no MetaSound module.
	const FString ClassName = Sound->GetClass()->GetName();
	if (ClassName.Contains(TEXT("MetaSound")))
	{
		OutWhy = TEXT("is a MetaSound, and Mantle publishes sound waves only (a MetaSound is a graph players' clients don't run)");
		OutFix = TEXT("Render it to a WAV file, import that, and assign it instead.");
		return false;
	}
	if (Sound->IsA<USoundCue>())
	{
		OutWhy = TEXT("is a Sound Cue, and Mantle publishes sound waves only (a cue is a graph players' clients don't run)");
		OutFix = TEXT("Assign the sound wave it plays instead.");
		return false;
	}
	const USoundWave* Wave = Cast<USoundWave>(Sound);
	if (!Wave)
	{
		OutWhy = FString::Printf(TEXT("is a %s, and Mantle publishes sound waves only"), *ClassName);
		OutFix = TEXT("Assign a sound wave imported from a WAV file instead.");
		return false;
	}
	if (Wave->IsA<USoundWaveProcedural>() || Wave->bProcedural)
	{
		OutWhy = TEXT("is generated while the game runs, and Mantle publishes imported sound waves only");
		OutFix = TEXT("Record it to a WAV file, import that, and assign it instead.");
		return false;
	}
	const int32 Channels = Wave->NumChannels;
	const int32 Rate = static_cast<int32>(Wave->GetImportedSampleRate());
	const double Seconds = static_cast<double>(Wave->Duration);
	if (Channels <= 0 || Rate <= 0 || Seconds <= 0.0)
	{
		OutWhy = TEXT("has no imported audio in this project to publish");
		OutFix = TEXT("Re-import it from its WAV file (Reimport in the Content Browser), then try again.");
		return false;
	}
	if (Channels > 2)
	{
		OutWhy = FString::Printf(TEXT("has %d channels, and Mantle plays mono or stereo sounds"), Channels);
		OutFix = TEXT("Export it from your audio editor as mono or stereo, re-import it, then try again.");
		return false;
	}
	if (Rate < Limits.MinSoundSampleRate || Rate > Limits.MaxSoundSampleRate)
	{
		OutWhy = FString::Printf(TEXT("is recorded at %s Hz, and Mantle plays sounds at %s to %s Hz"), *MantlePlaceAssetsPrivate::Thousands(Rate),
			*MantlePlaceAssetsPrivate::Thousands(Limits.MinSoundSampleRate), *MantlePlaceAssetsPrivate::Thousands(Limits.MaxSoundSampleRate));
		OutFix = TEXT("Export it at 44,100 or 48,000 Hz, re-import it, then try again.");
		return false;
	}
	if (Seconds > Limits.MaxSoundSeconds)
	{
		OutWhy = FString::Printf(TEXT("is %.1f seconds long, and a sound may be at most %g seconds"), Seconds, Limits.MaxSoundSeconds);
		OutFix = FString::Printf(TEXT("Trim it to %g seconds or less (a loop needs only one pass), re-import it, then try again."), Limits.MaxSoundSeconds);
		return false;
	}
	return true;
}

const USoundBase* FMantlePlaceAssets::PublishedSound(const USoundBase* Sound)
{
	const USoundCue* Cue = Cast<USoundCue>(Sound);
	if (!Cue)
	{
		return Sound;
	}
	TArray<const USoundNodeWavePlayer*> Players;
	Cue->RecursiveFindNode<USoundNodeWavePlayer>(Cue->FirstNode.Get(), Players);
	const FMantlePlaceAssetLimits Limits = FMantlePlaceAssetLimits::FromContract();
	const USoundWave* Fallback = nullptr;
	for (const USoundNodeWavePlayer* Player : Players)
	{
		const USoundWave* Wave = Player ? Player->GetSoundWave() : nullptr;
		if (!Wave)
		{
			continue;
		}
		FString Why, Fix;
		if (IsLibraryAsset(Wave) || CheckSoundRule(Wave, Limits, Why, Fix))
		{
			return Wave;
		}
		Fallback = Fallback ? Fallback : Wave;
	}
	return Fallback;
}

int64 FMantlePlaceAssets::SoundDecodedBytes(const USoundWave* Sound)
{
	if (!Sound)
	{
		return 0;
	}
	const int64 Frames = FMath::CeilToInt64(static_cast<double>(Sound->Duration) * static_cast<double>(Sound->GetImportedSampleRate()));
	return FMath::Max<int64>(Frames, 0) * FMath::Max(Sound->NumChannels, 0) * 2;
}

void FMantlePlaceAssets::CheckSounds(const FMantlePlaceDependencies& Dependencies, const FMantlePlaceAssetLimits& Limits, TArray<FMantleValidationIssue>& OutIssues)
{
	using namespace MantlePlaceAssetsPrivate;
	int64 Decoded = 0;
	for (const FMantleGatheredSound& Gathered : Dependencies.Sounds)
	{
		const USoundWave* Wave = Gathered.Sound.Get();
		if (!Wave)
		{
			continue;
		}
		Decoded += SoundDecodedBytes(Wave);
#if WITH_EDITORONLY_DATA
		if (Wave->Transformations.Num() > 0)
		{
			OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
				FString::Printf(TEXT("%s has waveform edits made in Unreal (trims, fades or other processing), which aren't published: players hear it as it was imported."),
					*WithUsers(TEXT("Sound ") + Quoted(Wave), DescribeUsers(Gathered.UsedBy))),
				TEXT("It still publishes. If the edits matter, make them in the WAV file itself and re-import it.") });
		}
#endif
	}
	if (Decoded > Limits.MaxPlaceSoundDecodedBytes)
	{
		const double OneMegabyte = 1024.0 * 1024.0;
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("This place's %d sound(s) come to %.1f MB of audio once decoded; a place may use at most %.0f MB, which every player's client holds in memory."),
				Dependencies.Sounds.Num(), Decoded / OneMegabyte, Limits.MaxPlaceSoundDecodedBytes / OneMegabyte),
			TEXT("Use fewer or shorter sounds, or mono instead of stereo, or a lower sample rate (22,050 Hz halves a 44,100 Hz sound).") });
	}
}

namespace MantlePlaceAssetsPrivate
{
	/**
	 * A material's identity as text: a material or an on-disk instance by path; a transient instance by its parent and everything it overrides
	 * (scalar, vector and texture parameters, base properties), which is all a bake reads. A parent that is itself transient is described the same way.
	 */
	FString DescribeMaterialContent(const UMaterialInterface* Material, const int32 Depth = 0)
	{
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material);
		if (!Instance || Depth > 16 || !FMantlePlaceAssets::IsTransientMaterialInstance(Instance))
		{
			return Material ? Material->GetPathName() : FString(TEXT("none"));
		}
		auto Name = [](const FMaterialParameterInfo& Info)
		{
			return FString::Printf(TEXT("%s|%d|%d"), *Info.Name.ToString(), static_cast<int32>(Info.Association), Info.Index);
		};
		TArray<FString> Lines;
		for (const FScalarParameterValue& Value : Instance->ScalarParameterValues)
		{
			Lines.Add(FString::Printf(TEXT("s %s=%.9g"), *Name(Value.ParameterInfo), Value.ParameterValue));
		}
		for (const FVectorParameterValue& Value : Instance->VectorParameterValues)
		{
			Lines.Add(FString::Printf(TEXT("v %s=%.9g,%.9g,%.9g,%.9g"), *Name(Value.ParameterInfo), Value.ParameterValue.R, Value.ParameterValue.G,
				Value.ParameterValue.B, Value.ParameterValue.A));
		}
		for (const FDoubleVectorParameterValue& Value : Instance->DoubleVectorParameterValues)
		{
			Lines.Add(FString::Printf(TEXT("d %s=%.17g,%.17g,%.17g,%.17g"), *Name(Value.ParameterInfo), Value.ParameterValue.X, Value.ParameterValue.Y,
				Value.ParameterValue.Z, Value.ParameterValue.W));
		}
		for (const FTextureParameterValue& Value : Instance->TextureParameterValues)
		{
			Lines.Add(FString::Printf(TEXT("t %s=%s"), *Name(Value.ParameterInfo), Value.ParameterValue ? *Value.ParameterValue->GetPathName() : TEXT("none")));
		}
		Lines.Add(FString::Printf(TEXT("base %llu"), Instance->GetBasePropertyOverridesHash()));
		Lines.Sort();
		return FString::Printf(TEXT("parent %s\n%s"), *DescribeMaterialContent(Instance->Parent, Depth + 1), *FString::Join(Lines, TEXT("\n")));
	}
}

bool FMantlePlaceAssets::IsTransientMaterialInstance(const UMaterialInterface* Material)
{
	return Cast<UMaterialInstance>(Material)
		&& (Material->IsA<UMaterialInstanceDynamic>() || Material->HasAnyFlags(RF_Transient) || Material->GetOutermost() == GetTransientPackage());
}

const UMaterialInterface* FMantlePlaceAssets::VariedMaterial(const UMaterialInterface* Material)
{
	for (int32 Depth = 0; Material && IsTransientMaterialInstance(Material) && Depth <= 16; ++Depth)
	{
		Material = Cast<UMaterialInstance>(Material)->Parent;
	}
	return Material;
}

namespace MantlePlaceAssetsPrivate
{
	TMap<TObjectKey<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>>& VariantStandIns()
	{
		static TMap<TObjectKey<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>> StandIns;
		return StandIns;
	}
}

void FMantlePlaceAssets::SetVariantStandIn(const UMaterialInterface* Instance, UMaterialInterface* StandIn)
{
	MantlePlaceAssetsPrivate::VariantStandIns().Add(TObjectKey<UMaterialInterface>(Instance), StandIn);
}

void FMantlePlaceAssets::ClearVariantStandIns()
{
	MantlePlaceAssetsPrivate::VariantStandIns().Reset();
}

FString FMantlePlaceAssets::TintMaskKey(const FString& MaterialKey)
{
	return MaterialKey + TEXT("#tintmask");
}

FString FMantlePlaceAssets::UvBakeKey(const FString& MaterialKey, const FMantleBakeMesh& Mesh)
{
	return MaterialKey + TEXT("#uvbake-") + Mesh.Hash;
}

FString FMantlePlaceAssets::SurfaceMaterialKey(const UMaterialInterface* Material, const bool bTintMask, const FMantleBakeMesh* Mesh)
{
	const FString Key = bTintMask ? TintMaskKey(MaterialKey(Material)) : MaterialKey(Material);
	return Mesh ? UvBakeKey(Key, *Mesh) : Key;
}

bool FMantlePlaceAssets::SamplesSecondUv(const UMaterialInterface* Material)
{
	return Material && AnalyzeMaterial(Material).Has(EMantleMaterialLoss::SecondUv);
}

TSharedPtr<const FMantleBakeMesh> FMantlePlaceAssets::SectionBakeMesh(const FMantleGlbMesh& Mesh, const int32 MaterialIndex, const UMaterialInterface* Material,
	const bool bMayRelayout)
{
	if (!Material || IsLibraryAsset(Material) || !SamplesSecondUv(Material))
	{
		return nullptr;
	}
	return FMantleBakeMesh::FromSection(Mesh, MaterialIndex, bMayRelayout);
}

bool FMantlePlaceAssets::VehicleSectionKeepsUv0(const UMantleVehicleSource& Source, const FString& Section)
{
	return Source.Paint.Sections.Contains(Section)
		|| Source.Paint.Layers.ContainsByPredicate([&Section](const FMantleVehicleSourcePaintLayer& Layer) { return Layer.Sections.Contains(Section); });
}

FString FMantlePlaceAssets::MaterialKey(const UMaterialInterface* Material)
{
	if (!Material)
	{
		return FString();
	}
	if (const TWeakObjectPtr<UMaterialInterface>* StandIn = MantlePlaceAssetsPrivate::VariantStandIns().Find(TObjectKey<UMaterialInterface>(Material)))
	{
		if (StandIn->IsValid() && StandIn->Get() != Material)
		{
			return MaterialKey(StandIn->Get());
		}
	}
	if (!IsTransientMaterialInstance(Material))
	{
		return TEXT("material:") + Material->GetPathName();
	}
	// A Blueprint makes one dynamic instance per actor, many with the same parent and values: those are one material.
	FMD5 Md5;
	const FTCHARToUTF8 Utf8(*MantlePlaceAssetsPrivate::DescribeMaterialContent(Material));
	Md5.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	uint8 Digest[16];
	Md5.Final(Digest);
	FString Key = TEXT("material:dynamic:");
	for (const uint8 Byte : Digest)
	{
		Key += FString::Printf(TEXT("%02x"), Byte);
	}
	return Key;
}

FString FMantlePlaceAssets::DecalTextureKey(const UTexture* Texture, const bool bNormal)
{
	return Texture ? FString::Printf(TEXT("decaltexture:%s:%s"), bNormal ? TEXT("normal") : TEXT("color"), *Texture->GetPathName()) : FString();
}

FString FMantlePlaceAssets::ProvisionalId(const FString& Key)
{
	FMD5 Md5;
	const FTCHARToUTF8 Utf8(*Key);
	Md5.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	uint8 Digest[16];
	Md5.Final(Digest);
	FString Id = TEXT("ast_u");
	for (const uint8 Byte : Digest)
	{
		Id += FString::Printf(TEXT("%02x"), Byte);
	}
	return Id;
}

bool FMantlePlaceAssets::IsLibraryAsset(const UObject* Object)
{
	return Object && !FMantleAssetLibrary::Get().FindIdByPath(FSoftObjectPath(Object)).IsEmpty();
}

namespace MantlePlaceAssetsPrivate
{
	/** The indices of the sections with triangles, by first vertex. */
	TArray<int32> SectionsInVertexOrder(const FStaticMeshLODResources& LOD)
	{
		TArray<int32> Order;
		for (int32 Section = 0; Section < LOD.Sections.Num(); ++Section)
		{
			if (LOD.Sections[Section].NumTriangles > 0)
			{
				Order.Add(Section);
			}
		}
		Order.Sort([&LOD](int32 A, int32 B) { return LOD.Sections[A].MinVertexIndex < LOD.Sections[B].MinVertexIndex; });
		return Order;
	}

	/** FMantleCosmeticExport::ReadStaticMesh's order for one LOD: the distinct slots of the sections with triangles, by first vertex. */
	TArray<int32> UploadSlotsOfLOD(const FStaticMeshLODResources& LOD)
	{
		TArray<int32> Slots;
		const TArray<int32> Order = SectionsInVertexOrder(LOD);
		for (const int32 Section : Order)
		{
			Slots.AddUnique(LOD.Sections[Section].MaterialIndex);
		}
		return Slots;
	}
}

TArray<int32> FMantlePlaceAssets::UploadSlots(const UStaticMesh* Mesh)
{
	const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
	if (!RenderData || !RenderData->LODResources.IsValidIndex(0))
	{
		return TArray<int32>();
	}
	return MantlePlaceAssetsPrivate::UploadSlotsOfLOD(RenderData->LODResources[0]);
}

UMaterialInterface* FMantlePlaceAssets::EffectiveMaterial(const UStaticMeshComponent* Component, int32 Slot)
{
	UMaterialInterface* Material = Component ? Component->GetMaterial(Slot) : nullptr;
	return Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface);
}

UMaterialInterface* FMantlePlaceAssets::EffectiveMaterial(const UStaticMeshComponent* Component, const UStaticMesh* Mesh, int32 Slot)
{
	return EffectiveMaterial(Component, FMantleSlotSplit::SourceSlot(Mesh, Slot));
}

UMaterialInterface* FMantlePlaceAssets::MeshSlotMaterial(const UStaticMesh* Mesh, int32 Slot)
{
	UMaterialInterface* Material = Mesh ? Mesh->GetMaterial(Slot) : nullptr;
	return Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface);
}

bool FMantlePlaceAssets::SlotVertexColors(const UStaticMesh* Mesh, const UStaticMeshComponent* Component, const int32 Slot, FVector4d& OutSum, double& OutVertices)
{
	const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
	if (!RenderData || RenderData->LODResources.Num() == 0)
	{
		return false;
	}
	const FStaticMeshLODResources& LOD = RenderData->LODResources[0];
	const uint32 VertexCount = LOD.GetNumVertices();
	// The painted colors replace the mesh's only when there is one for every vertex, as Unreal draws them.
	const FColorVertexBuffer* Painted = Component && Component->LODData.Num() > 0 ? Component->LODData[0].OverrideVertexColors : nullptr;
	const FColorVertexBuffer* Colors = Painted && Painted->GetNumVertices() == VertexCount && Painted->GetVertexData() ? Painted : nullptr;
	if (!Colors && LOD.VertexBuffers.ColorVertexBuffer.GetNumVertices() == VertexCount && LOD.VertexBuffers.ColorVertexBuffer.GetVertexData())
	{
		Colors = &LOD.VertexBuffers.ColorVertexBuffer;
	}
	bool bFound = false;
	for (const FStaticMeshSection& Section : LOD.Sections)
	{
		if (Section.MaterialIndex != Slot || Section.MaxVertexIndex < Section.MinVertexIndex || Section.MaxVertexIndex >= VertexCount)
		{
			continue;
		}
		bFound = true;
		const uint32 Count = Section.MaxVertexIndex - Section.MinVertexIndex + 1;
		if (!Colors)
		{
			// No colors at all: Unreal draws the mesh white.
			OutSum += FVector4d(1.0, 1.0, 1.0, 1.0) * static_cast<double>(Count);
			OutVertices += Count;
			continue;
		}
		const uint32 Step = FMath::Max<uint32>(1, Count / 65536);
		FVector4d SectionSum(0.0, 0.0, 0.0, 0.0);
		uint32 Sampled = 0;
		for (uint32 Index = Section.MinVertexIndex; Index <= Section.MaxVertexIndex; Index += Step)
		{
			const FColor Color = Colors->VertexColor(Index);
			SectionSum += FVector4d(Color.R, Color.G, Color.B, Color.A) / 255.0;
			++Sampled;
		}
		OutSum += SectionSum * (static_cast<double>(Count) / FMath::Max<uint32>(Sampled, 1));
		OutVertices += Count;
	}
	return bFound;
}

FString FMantleBakeSurface::CacheTag() const
{
	if (IsPlain() && !bTintMask)
	{
		return FString();
	}
	// "meshdata": a bake over a UV range is made on a copy that reads the card (FMantlePlaceAssets::ReadsVertexColorCopy); one made before
	// that baked UVs 0 to 1 for a material reading only texture coordinates, one landscape quad stretched over the tile, and must not stand in.
	// "terrain": a landscape layer's bake has a card as many cm a side as the layer tiles (a bake made before saw 1 m of the world), over the
	// finest texture's repeat; an older one must not stand in either.
	// "uvbake": a bake over one section's own triangles, laid out by its Layout (FMantleBakeMesh), keyed on that section. 4: a car body's
	// UV1 is read from its skeletal mesh (before, the bake read UV0 in its place).
	return FString::Printf(TEXT(" bakesurface color=%s uvrange=%g%s%s%s%s%s"), *VertexColor.ToHex(), FMath::Max(UvRange, 1.0), CoversTerrain() ? TEXT(" meshdata") : TEXT(""),
		bTerrainLayer ? TEXT(" terrain=2") : TEXT(""), WorldTileCm > 0.0 ? *FString::Printf(TEXT(" worldtile=%g"), WorldTileCm) : TEXT(""), bTintMask ? TEXT(" tintmask=1") : TEXT(""),
		Mesh.IsValid() ? *FString::Printf(TEXT(" uvbake=4:%s"), *Mesh->Hash) : TEXT(""));
	// The shift is not in the tag: the shifted bake is only compared with, never stored.
}

namespace MantlePlaceAssetsPrivate
{
	/** A FMantleBakeMesh's triangles as FLayoutUV reads them: one entry per corner, its UV0 the charts, the layout written per corner. */
	struct FBakeMeshLayoutView : FLayoutUV::IMeshView
	{
		const FMantleBakeMesh& Mesh;
		TArray<FVector2f> Output;

		explicit FBakeMeshLayoutView(const FMantleBakeMesh& InMesh) : Mesh(InMesh) {}

		virtual uint32 GetNumIndices() const override { return static_cast<uint32>(Mesh.Indices.Num()); }
		virtual FVector3f GetPosition(uint32 Index) const override { return Mesh.Positions[Mesh.Indices[Index]]; }
		virtual FVector3f GetNormal(uint32 Index) const override { return Mesh.Normals[Mesh.Indices[Index]]; }
		virtual FVector2f GetInputTexcoord(uint32 Index) const override { return Mesh.UV0s[Mesh.Indices[Index]]; }
		virtual void InitOutputTexcoords(uint32 Num) override { Output.Init(FVector2f::ZeroVector, Num); }
		virtual void SetOutputTexcoord(uint32 Index, const FVector2f& Value) override { Output[Index] = Value; }
	};

	/**
	 * Whether a vertex of Mesh's section MaterialIndex can be copied (FMantleBakeMesh::SplitFrom): the section is one primitive, and the mesh has
	 * no per-vertex data ApplyLayout does not copy (hair cards, body-shape weights and offsets; a vehicle body has none of them).
	 */
	bool CanSplitSection(const FMantleGlbMesh& Mesh, const int32 MaterialIndex)
	{
		int32 Primitives = 0;
		for (const FMantleGlbPrimitive& Primitive : Mesh.Primitives)
		{
			Primitives += Primitive.MaterialIndex == MaterialIndex ? 1 : 0;
		}
		return Primitives == 1 && Mesh.HairRootUV.IsEmpty() && Mesh.HairCoordU.IsEmpty() && Mesh.WarpSampleIndices.IsEmpty() && Mesh.BodyOffsets.IsEmpty()
			&& !Mesh.HasNeck() && (Mesh.NumInfluences == 0 || (Mesh.InfluenceJoints.Num() == Mesh.Positions.Num() * Mesh.NumInfluences
				&& Mesh.InfluenceWeights.Num() == Mesh.Positions.Num() * Mesh.NumInfluences));
	}

	/** The vertices of Mesh's section MaterialIndex, in the order FMantleBakeMesh holds them: each primitive's in turn, each vertex once. */
	TArray<int32> SectionVertices(const FMantleGlbMesh& Mesh, const int32 MaterialIndex)
	{
		TArray<int32> Vertices;
		for (const FMantleGlbPrimitive& Primitive : Mesh.Primitives)
		{
			if (Primitive.MaterialIndex == MaterialIndex)
			{
				for (int32 Vertex = 0; Vertex < Primitive.NumVertices; ++Vertex)
				{
					Vertices.Add(Primitive.FirstVertex + Vertex);
				}
			}
		}
		return Vertices;
	}
}

TSharedPtr<const FMantleBakeMesh> FMantleBakeMesh::FromSection(const FMantleGlbMesh& Mesh, const int32 MaterialIndex, const bool bMayRelayout)
{
	using namespace MantlePlaceAssetsPrivate;
	const TSharedRef<FMantleBakeMesh> Out = MakeShared<FMantleBakeMesh>();
	const TArray<int32> Vertices = SectionVertices(Mesh, MaterialIndex);
	const int32 NumVertices = Mesh.Positions.Num();
	if (Vertices.Num() == 0 || Mesh.UVs.Num() != NumVertices || Mesh.Normals.Num() != NumVertices)
	{
		return nullptr;
	}
	const bool bTangents = Mesh.Tangents.Num() == NumVertices;
	// A mesh with no second UV set: the material reads UV0 there, as the engine does, which is what a bake on a card draws. Nothing to bake
	// over its triangles (a FiveM car's glTF materials name a UV1 they never get, and its prints are mostly triangles with no UV area,
	// which the packer turned into non-finite places the cook refused). A second set that does not cover the vertices is a reader that lost
	// it on the way (a merged tire did): refused out loud, not baked by UV0 (SUV04's lamps came out dark).
	if (Mesh.UV1s.IsEmpty())
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_UV_BAKE section %d of %s: the mesh has no second UV set, so its material reads UV0 there; it bakes on a card"),
			MaterialIndex, *Mesh.Name);
		return nullptr;
	}
	if (Mesh.UV1s.Num() != NumVertices)
	{
		UE_LOG(LogMantle, Error, TEXT("MANTLE_UV_BAKE section %d of %s: its second UV set has %d entries for %d vertices; it is not baked over its triangles"),
			MaterialIndex, *Mesh.Name, Mesh.UV1s.Num(), NumVertices);
		return nullptr;
	}
	const bool bColors = Mesh.Colors.Num() == NumVertices;
	// A non-finite value in what the bake reads or the layout is made from would reach the published mesh (the cook refuses it).
	{
		int32 NonFinite = 0;
		for (const int32 Vertex : Vertices)
		{
			NonFinite += Mesh.Positions[Vertex].ContainsNaN() || Mesh.Normals[Vertex].ContainsNaN() || Mesh.UVs[Vertex].ContainsNaN()
				|| Mesh.UV1s[Vertex].ContainsNaN() ? 1 : 0;
		}
		if (NonFinite > 0)
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_UV_BAKE section %d of %s: %d of its %d vertices hold a non-finite position, normal or UV; it bakes on a card"),
				MaterialIndex, *Mesh.Name, NonFinite, Vertices.Num());
			return nullptr;
		}
	}
	for (const int32 Vertex : Vertices)
	{
		Out->Positions.Add(Mesh.Positions[Vertex]);
		Out->Normals.Add(Mesh.Normals[Vertex]);
		if (bTangents)
		{
			Out->Tangents.Add(Mesh.Tangents[Vertex]);
		}
		Out->UV0s.Add(Mesh.UVs[Vertex]);
		Out->UV1s.Add(Mesh.UV1s[Vertex]);
		if (bColors)
		{
			Out->Colors.Add(Mesh.Colors[Vertex]);
		}
	}
	// The section's vertices are its primitives' ranges laid end to end, so each primitive's indices move by what came before it.
	int32 Base = 0;
	for (const FMantleGlbPrimitive& Primitive : Mesh.Primitives)
	{
		if (Primitive.MaterialIndex != MaterialIndex)
		{
			continue;
		}
		for (int32 Corner = 0; Corner + 2 < Primitive.Indices.Num(); Corner += 3)
		{
			const uint32 A = Primitive.Indices[Corner];
			const uint32 B = Primitive.Indices[Corner + 1];
			const uint32 C = Primitive.Indices[Corner + 2];
			if (FMath::Max3(A, B, C) >= static_cast<uint32>(Primitive.NumVertices))
			{
				return nullptr;
			}
			Out->Indices.Append({ Base + A, Base + B, Base + C });
		}
		Base += Primitive.NumVertices;
	}
	if (Out->Indices.Num() == 0)
	{
		return nullptr;
	}

	// Unreal's lightmap packer: every island of the section's UV0 (triangles joined by a shared edge with matching UVs) packed apart, scaled
	// by its size in the world, within 0 to 1. Mirrored and tiled islands are separate islands, so nothing ends up on the same texels.
	// Only where UV0 overlaps itself and nothing else reads it (bMayRelayout); everywhere else the bake is laid out by UV0 and the mesh is kept.
	const double Uv0Overlap = Overlap(Out->UV0s, Out->Indices);
	FBakeMeshLayoutView View(*Out);
	bool bPacked = false;
	if (bMayRelayout && Uv0Overlap > OverlapsItself)
	{
		const FOverlappingCorners Corners(View, UE_THRESH_POINTS_ARE_SAME);
		FLayoutUV Packer(View);
		Packer.SetVersion(ELightmapUVVersion::Latest);
		Packer.FindCharts(Corners);
		if (Packer.FindBestPacking(LayoutResolution))
		{
			Packer.CommitPackedUVs();
			bPacked = View.Output.Num() == Out->Indices.Num();
			// Unreal's packer can place a corner at a non-finite UV (LayoutUV.cpp scales charts by their UV area, and a chart with none
			// divides by zero); the published mesh would carry it and the cook refuses the vehicle. Such a layout is not used.
			int32 NonFinite = 0;
			for (const FVector2f& Place : View.Output)
			{
				NonFinite += Place.ContainsNaN() ? 1 : 0;
			}
			if (bPacked && NonFinite > 0)
			{
				int32 NoUvArea = 0;
				for (int32 Corner = 0; Corner + 2 < Out->Indices.Num(); Corner += 3)
				{
					const FVector2f A = Out->UV0s[Out->Indices[Corner]];
					const FVector2f B = Out->UV0s[Out->Indices[Corner + 1]];
					const FVector2f C = Out->UV0s[Out->Indices[Corner + 2]];
					NoUvArea += FMath::Abs(FVector2f::CrossProduct(B - A, C - A)) < UE_SMALL_NUMBER ? 1 : 0;
				}
				UE_LOG(LogMantle, Warning, TEXT("MANTLE_UV_BAKE section %d of %s: the packer placed %d of %d corners at a non-finite UV (%d of its %d triangles have no UV area)"),
					MaterialIndex, *Mesh.Name, NonFinite, View.Output.Num(), NoUvArea, Out->Indices.Num() / 3);
				bPacked = false;
			}
		}
		if (!bPacked)
		{
			UE_LOG(LogMantle, Warning, TEXT("MANTLE_UV_BAKE section %d of %s: the packer could not lay out its %d triangles; it bakes by its UV0"), MaterialIndex,
				*Mesh.Name, Out->Indices.Num() / 3);
		}
	}
	int32 Unsplit = 0;
	if (!bPacked)
	{
		Out->Layout = Out->UV0s;
	}
	else
	{
		// Per vertex: every corner of a vertex inside one island gets the same place. A vertex only a corner joins to two islands (a bow tie)
		// is placed in each: the corners of the second island get a copy of it (SplitFrom), so no triangle is stretched across the layout.
		// The copy goes at the end of the section's vertices, which ApplyLayout can do on a section of one primitive; on more, the vertex
		// keeps its first place (counted for the log).
		const int32 Original = Out->Positions.Num();
		const bool bCanSplit = CanSplitSection(Mesh, MaterialIndex);
		Out->Layout.Init(FVector2f::ZeroVector, Original); // a vertex no triangle draws stays at 0
		TBitArray<> Placed(false, Original);
		TMap<TPair<uint32, int32>, uint32> Copies; // (vertex, the first corner placed where this one is) -> its copy
		for (int32 Corner = 0; Corner < Out->Indices.Num(); ++Corner)
		{
			const uint32 Vertex = Out->Indices[Corner];
			const FVector2f Place = View.Output[Corner];
			if (!Placed[Vertex])
			{
				Placed[Vertex] = true;
				Out->Layout[Vertex] = Place;
				continue;
			}
			if (Out->Layout[Vertex].Equals(Place, 1.0e-5f))
			{
				continue;
			}
			if (!bCanSplit)
			{
				++Unsplit;
				continue;
			}
			// One copy per (vertex, place): every corner of the vertex in the same other island shares it.
			uint32* Existing = nullptr;
			for (TPair<TPair<uint32, int32>, uint32>& Pair : Copies)
			{
				if (Pair.Key.Key == Vertex && Out->Layout[Pair.Value].Equals(Place, 1.0e-5f))
				{
					Existing = &Pair.Value;
					break;
				}
			}
			if (!Existing)
			{
				const uint32 Copy = static_cast<uint32>(Out->Positions.Num());
				Out->SplitFrom.Add(static_cast<int32>(Vertex));
				// Each element copied out before it is added: TArray refuses (and asserts on) adding one of its own elements, which a
				// reallocation would leave dangling.
				auto AddCopyOf = [Vertex](auto& Stream)
				{
					if (Stream.Num() > 0)
					{
						const auto Element = Stream[Vertex];
						Stream.Add(Element);
					}
				};
				AddCopyOf(Out->Positions);
				AddCopyOf(Out->Normals);
				AddCopyOf(Out->Tangents);
				AddCopyOf(Out->UV0s);
				AddCopyOf(Out->UV1s);
				AddCopyOf(Out->Colors);
				Out->Layout.Add(Place);
				Existing = &Copies.Add(TPair<uint32, int32>(Vertex, Corner), Copy);
			}
			Out->Indices[Corner] = *Existing;
		}
	}
	Out->bOwnLayout = bPacked;
	const int32 Split = Out->SplitFrom.Num();

	FSHA1 Sha;
	auto Hash = [&Sha](const auto& Array) { Sha.Update(reinterpret_cast<const uint8*>(Array.GetData()), Array.Num() * Array.GetTypeSize()); };
	Hash(Out->Positions);
	Hash(Out->Normals);
	Hash(Out->Tangents);
	Hash(Out->UV0s);
	Hash(Out->UV1s);
	Hash(Out->Colors);
	Hash(Out->Layout);
	Hash(Out->Indices);
	Hash(Out->SplitFrom);
	const uint8 Own = Out->bOwnLayout ? 1 : 0;
	Sha.Update(&Own, 1);
	Sha.Final();
	uint8 Digest[FSHA1::DigestSize];
	Sha.GetHash(Digest);
	Out->Hash = BytesToHex(Digest, 8).ToLower();
	UE_LOG(LogMantle, Log, TEXT("MANTLE_UV_BAKE section %d of %s: %d triangles, UV1 from the mesh; its UV0 draws %.1f%% of its texels twice; baked by %s, %.1f%% of that layout drawn twice, %d vertex copies for bow-tie corners%s; hash %s"),
		MaterialIndex, *Mesh.Name, Out->Indices.Num() / 3, 100.0 * Uv0Overlap, Out->bOwnLayout ? TEXT("a layout of its own") : (bMayRelayout ? TEXT("its UV0") : TEXT("its UV0 (other things read it)")),
		100.0 * Out->LayoutOverlap(), Split,
		Unsplit > 0 ? *FString::Printf(TEXT(", %d corner(s) left unsplit (a section of several primitives)"), Unsplit) : TEXT(""), *Out->Hash);
	return Out;
}

void FMantleBakeMesh::ApplyLayout(FMantleGlbMesh& Mesh, const int32 MaterialIndex) const
{
	using namespace MantlePlaceAssetsPrivate;
	if (!bOwnLayout)
	{
		return; // laid out by the section's own UV0: the mesh stays as it is
	}
	const int32 Original = Layout.Num() - SplitFrom.Num();
	TArray<int32> Vertices = SectionVertices(Mesh, MaterialIndex);
	if (Vertices.Num() != Original || Mesh.UVs.Num() != Mesh.Positions.Num())
	{
		return;
	}
	if (SplitFrom.Num() > 0)
	{
		if (!CanSplitSection(Mesh, MaterialIndex))
		{
			return;
		}
		// The copies go at the end of the section's one primitive, every per-vertex stream with them; the primitives after it move along.
		const int32 PrimitiveIndex = Mesh.Primitives.IndexOfByPredicate([MaterialIndex](const FMantleGlbPrimitive& Entry) { return Entry.MaterialIndex == MaterialIndex; });
		FMantleGlbPrimitive& Primitive = Mesh.Primitives[PrimitiveIndex];
		const int32 At = Primitive.FirstVertex + Primitive.NumVertices;
		const int32 Count = SplitFrom.Num();
		auto Grow = [&](auto& Stream, const int32 Stride)
		{
			if (Stream.Num() != Mesh.Positions.Num() * Stride)
			{
				return; // not a per-vertex stream of this mesh (empty)
			}
			using FElement = typename TRemoveReference<decltype(Stream)>::Type::ElementType;
			TArray<FElement> Added;
			Added.Reserve(Count * Stride);
			for (const int32 From : SplitFrom)
			{
				for (int32 Part = 0; Part < Stride; ++Part)
				{
					Added.Add(Stream[Vertices[From] * Stride + Part]);
				}
			}
			Stream.Insert(Added, At * Stride);
		};
		// Positions last: Grow reads each stream's size against it.
		Grow(Mesh.Normals, 1);
		Grow(Mesh.Tangents, 1);
		Grow(Mesh.UVs, 1);
		Grow(Mesh.UV1s, 1);
		Grow(Mesh.Colors, 1);
		if (Mesh.NumInfluences > 0)
		{
			Grow(Mesh.InfluenceJoints, Mesh.NumInfluences);
			Grow(Mesh.InfluenceWeights, Mesh.NumInfluences);
		}
		Grow(Mesh.Positions, 1);
		for (FMantleGlbPrimitive& Later : Mesh.Primitives)
		{
			if (Later.FirstVertex >= At && &Later != &Primitive)
			{
				Later.FirstVertex += Count;
			}
		}
		Primitive.NumVertices += Count;
		Primitive.Indices = Indices; // the section's own triangles, its corners on the copies (one primitive: its indices are the section's)
		Vertices = SectionVertices(Mesh, MaterialIndex);
	}
	if (Vertices.Num() != Layout.Num())
	{
		return;
	}
	for (int32 Index = 0; Index < Vertices.Num(); ++Index)
	{
		Mesh.UVs[Vertices[Index]] = Layout[Index];
	}
}

double FMantleBakeMesh::LayoutOverlap() const
{
	return Overlap(Layout, Indices);
}

double FMantleBakeMesh::Overlap(const TConstArrayView<FVector2f> Uvs, const TConstArrayView<uint32> Indices)
{
	// Each triangle drawn on a grid over the UVs' bounds by the texel centers strictly inside it (a center on the edge two triangles share
	// is neither's, so a quad's own diagonal does not count); a texel two triangles reach is drawn twice.
	constexpr int32 Size = LayoutResolution;
	FBox2f Bounds(ForceInit);
	for (const uint32 Index : Indices)
	{
		if (Uvs.IsValidIndex(static_cast<int32>(Index)))
		{
			Bounds += Uvs[Index];
		}
	}
	const FVector2f Extent = Bounds.GetSize();
	if (!Bounds.bIsValid || Extent.X <= 0.0f || Extent.Y <= 0.0f)
	{
		return 0.0;
	}
	const FVector2f Scale(Size / Extent.X, Size / Extent.Y);
	TArray<uint8> Hits;
	Hits.Init(0, Size * Size);
	for (int32 Corner = 0; Corner + 2 < Indices.Num(); Corner += 3)
	{
		if (!Uvs.IsValidIndex(static_cast<int32>(FMath::Max3(Indices[Corner], Indices[Corner + 1], Indices[Corner + 2]))))
		{
			continue;
		}
		const FVector2f A = (Uvs[Indices[Corner]] - Bounds.Min) * Scale;
		const FVector2f B = (Uvs[Indices[Corner + 1]] - Bounds.Min) * Scale;
		const FVector2f C = (Uvs[Indices[Corner + 2]] - Bounds.Min) * Scale;
		const float Area = (B.X - A.X) * (C.Y - A.Y) - (C.X - A.X) * (B.Y - A.Y);
		if (FMath::Abs(Area) < 1.0e-8f)
		{
			continue;
		}
		const int32 X0 = FMath::Clamp(FMath::FloorToInt(FMath::Min3(A.X, B.X, C.X)), 0, Size - 1);
		const int32 X1 = FMath::Clamp(FMath::CeilToInt(FMath::Max3(A.X, B.X, C.X)), 0, Size - 1);
		const int32 Y0 = FMath::Clamp(FMath::FloorToInt(FMath::Min3(A.Y, B.Y, C.Y)), 0, Size - 1);
		const int32 Y1 = FMath::Clamp(FMath::CeilToInt(FMath::Max3(A.Y, B.Y, C.Y)), 0, Size - 1);
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			for (int32 X = X0; X <= X1; ++X)
			{
				const FVector2f P(X + 0.5f, Y + 0.5f);
				const float W0 = ((B.X - P.X) * (C.Y - P.Y) - (C.X - P.X) * (B.Y - P.Y)) / Area;
				const float W1 = ((C.X - P.X) * (A.Y - P.Y) - (A.X - P.X) * (C.Y - P.Y)) / Area;
				constexpr float Inside = 1.0e-4f;
				if (W0 > Inside && W1 > Inside && W0 + W1 < 1.0f - Inside)
				{
					uint8& Hit = Hits[Y * Size + X];
					Hit = static_cast<uint8>(FMath::Min(Hit + 1, 2));
				}
			}
		}
	}
	int32 Drawn = 0;
	int32 Twice = 0;
	for (const uint8 Hit : Hits)
	{
		Drawn += Hit > 0 ? 1 : 0;
		Twice += Hit > 1 ? 1 : 0;
	}
	return Drawn > 0 ? static_cast<double>(Twice) / Drawn : 0.0;
}

FColor FMantleGatheredMaterial::AverageVertexColor() const
{
	if (VertexColorWeight <= 0.0)
	{
		return FColor::White;
	}
	const FVector4d Average = VertexColorSum / VertexColorWeight;
	auto Byte = [](const double Channel) { return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Channel * 255.0), 0, 255)); };
	return FColor(Byte(Average.X), Byte(Average.Y), Byte(Average.Z), Byte(Average.W));
}

FMantleBakeSurface FMantleGatheredMaterial::BakeSurface() const
{
	FMantleBakeSurface Surface;
	Surface.VertexColor = AverageVertexColor();
	Surface.UvRange = FMath::Max(BakeUvRange, 1.0);
	// A landscape layer's bake: its card is as many cm a side as the layer is tiled, so a texture mapped by world position repeats as the source's did.
	Surface.bTerrainLayer = BakeTilingCm > 0.0;
	Surface.WorldTileCm = BakeTilingCm;
	Surface.bTintMask = bTintMask;
	Surface.Mesh = BakeMesh;
	return Surface;
}

const TCHAR* FMantlePlaceAssets::ScriptAssetsLabel = TEXT("Script Assets");

TArray<FMantleScriptAsset> FMantlePlaceAssets::ScriptAssets(UWorld* World)
{
	TArray<FMantleScriptAsset> Out;
	const AMantlePlaceSettingsActor* Settings = AMantlePlaceSettingsActor::Find(World);
	if (!Settings)
	{
		return Out;
	}
	TSet<FSoftObjectPath> Seen;
	for (int32 Index = 0; Index < Settings->ScriptAssets.Num(); ++Index)
	{
		const TSoftObjectPtr<UObject>& Entry = Settings->ScriptAssets[Index];
		const FSoftObjectPath Path = Entry.ToSoftObjectPath();
		// An entry added with + and never picked is not a problem; it just holds nothing.
		if (Path.IsNull() || Seen.Contains(Path))
		{
			continue;
		}
		Seen.Add(Path);
		FMantleScriptAsset& Asset = Out.AddDefaulted_GetRef();
		Asset.Index = Index;
		Asset.Path = Path;
		Asset.Object = Entry.Get();
		if (!Asset.Object)
		{
			Asset.Object = Entry.LoadSynchronous();
		}
	}
	return Out;
}

bool FMantlePlaceAssets::CheckScriptAsset(const FMantleScriptAsset& Asset, const FMantlePlaceAssetLimits& Limits, FString& OutProblem, FString& OutRemedy)
{
	OutProblem.Reset();
	OutRemedy.Reset();
	const UObject* Object = Asset.Object;
	if (!Object)
	{
		OutProblem = TEXT("could not be loaded: nothing is at that path any more");
		OutRemedy = TEXT("Pick the asset again in Mantle Place Settings > Script Assets, or remove the entry.");
		return false;
	}
	if (Object->IsA<UStaticMesh>() || Object->IsA<UMaterialInterface>())
	{
		return true;
	}
	if (const USoundBase* Sound = Cast<USoundBase>(Object))
	{
		// A library sound is Mantle's own and published by its id; a creator's own is held to the #324 rule.
		return IsLibraryAsset(Sound) || CheckSoundRule(Sound, Limits, OutProblem, OutRemedy);
	}
	OutProblem = FString::Printf(TEXT("is a %s, and Script Assets publishes static meshes, materials and sound waves only"),
		*Object->GetClass()->GetName());
	OutRemedy = TEXT("Remove it from Mantle Place Settings > Script Assets. A texture reaches players through a material that uses it.");
	return false;
}

FMantleMaterialAnalysis FMantlePlaceAssets::AnalyzeMaterial(const UMaterialInterface* Material)
{
	using namespace MantlePlaceAssetsPrivate;

	FMantleMaterialAnalysis Out;
	if (!Material)
	{
		return Out;
	}
	FWalk Walk;
	Walk.Context = Material;
	Walk.Out = &Out;
	Out.bCarPaint = PublishesAsCarPaint(Material);

	// The instance chain: each parent, and every texture an instance overrides.
	for (const UMaterialInterface* Link = Material; Link; )
	{
		Walk.AddDependency(Link);
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Link);
		if (!Instance)
		{
			break;
		}
		for (const FTextureParameterValue& Value : Instance->TextureParameterValues)
		{
			if (Value.ParameterValue)
			{
				Walk.AddDependency(Value.ParameterValue);
			}
		}
		Link = Instance->Parent;
	}

	const UMaterial* Base = Material->GetMaterial();
	if (!Base || !Base->GetEditorOnlyData())
	{
		// No graph to read (a cooked material): nothing can be said about its losses, and Check says so.
		if (Base)
		{
			Out.Losses |= EMantleMaterialLoss::CookedMaterial;
		}
		return Out;
	}
	Walk.AddDependency(Base);

	const EBlendMode Blend = Material->GetBlendMode();
	Walk.bTranslucent = IsTranslucentBlendMode(Blend);
	if (Base->MaterialDomain == MD_Volume)
	{
		Out.UnpublishableWhy = TEXT("is a volume material (volume fog) with no surface Mantle can draw; its bake is a flat white card");
	}
	// #628: Additive is carried (alphaMode additive), so it is not a BlendMode loss.
	Out.Fidelity2.bModulate = Blend == BLEND_Modulate;
	if (Blend == BLEND_Modulate || Blend == BLEND_AlphaComposite || Blend == BLEND_AlphaHoldout
		|| Blend == BLEND_TranslucentColoredTransmittance)
	{
		Out.Losses |= EMantleMaterialLoss::BlendMode;
		Out.BlendModeName = BlendModeName(Blend);
	}
	// A1: a decal material is baked as its surface copy (DecalSurfaceCopy), which keeps it as it is: not this loss.
	if (Base->MaterialDomain != MD_Surface && Base->MaterialDomain != MD_DeferredDecal)
	{
		Out.Losses |= EMantleMaterialLoss::NotSurface;
	}

	const FMaterialShadingModelField Models = Material->GetShadingModels();
	// #628: additive blending is drawn unlit, so an unlit additive material is exact, and a lit one loses only its lighting.
	const bool bAdditive = Blend == BLEND_Additive;
	Out.Fidelity2.bAdditive = bAdditive;
	Out.Fidelity2.bAdditiveLit = bAdditive && !Models.HasOnlyShadingModel(MSM_Unlit);
	// A modulate card is unlit too, but it publishes as a darkening sheet, not a glow: its own blend-mode text says so.
	if (Models.HasShadingModel(MSM_Unlit) && !bAdditive && Blend != BLEND_Modulate)
	{
		Out.Losses |= EMantleMaterialLoss::Unlit;
	}
	// #628: Two Sided Foliage on a masked, two-sided material is carried by the foliage permutations (exact, from the
	// shading model); every other subsurface model, and foliage on anything else, is the loss.
	const bool bFoliage = !Out.bCarPaint && Models.HasOnlyShadingModel(MSM_TwoSidedFoliage) && Blend == BLEND_Masked && Material->IsTwoSided();
	if (!bFoliage && Models.HasAnyShadingModel({ MSM_Subsurface, MSM_PreintegratedSkin, MSM_SubsurfaceProfile, MSM_TwoSidedFoliage }))
	{
		Out.Losses |= EMantleMaterialLoss::Subsurface;
	}
	Out.Fidelity2.bFoliage = bFoliage;
	for (const EMaterialShadingModel Special : { MSM_ClearCoat, MSM_Hair, MSM_Cloth, MSM_Eye, MSM_SingleLayerWater, MSM_ThinTranslucent })
	{
		// Car paint keeps the clear coat (#487); Check says so in a note of its own.
		if (Special == MSM_ClearCoat && Out.bCarPaint)
		{
			continue;
		}
		if (Models.HasShadingModel(Special))
		{
			Out.Losses |= EMantleMaterialLoss::SpecialShading;
			Out.ShadingModelName = ShadingModelName(Special);
			break;
		}
	}

	UMaterial* MutableBase = const_cast<UMaterial*>(Base);
	auto Root = [MutableBase](EMaterialProperty Property) -> const FExpressionInput*
	{
		return MutableBase->GetExpressionInputForProperty(Property);
	};
	auto Connected = [&Root](EMaterialProperty Property)
	{
		const FExpressionInput* Input = Root(Property);
		return Input && Input->Expression;
	};

	// GhzGarage/mantle#818: a Single Layer Water surface material (a Water plugin body's) is water already, whatever its graph: it
	// always publishes with the water key (FMantleWaterMaterial::RecognizeSingleLayer), and its shading is then no loss. The Water
	// plugin's Water_Material is masked (a depth mask, which Mantle's opaque water does without) and builds its outputs with Set
	// Material Attributes, so it has no output roots to read and never reached the branch below; its coefficients and color come
	// from its named parameters, else from a clear lake's defaults. Its waves are world position offset, which the water key has none
	// of: the offset is dropped and said (bWavesDropped).
	const bool bSingleLayerWater = !Out.bCarPaint && Base->MaterialDomain == MD_Surface && Models.HasShadingModel(MSM_SingleLayerWater);
	auto DropWaves = [&Out]()
	{
		Out.Fidelity2.bWind = false;
		Out.Fidelity2.Water.bWavesDropped = true;
		Out.Losses &= ~EMantleMaterialLoss::WorldPositionOffset;
	};

	if (Base->bUseMaterialAttributes)
	{
		Walk.WalkInput(Root(MP_MaterialAttributes), ERoot::Surface);
		if (bSingleLayerWater && FMantleWaterMaterial::RecognizeSingleLayer(Material, nullptr, nullptr, Out.Fidelity2.Water))
		{
			// Published as Mantle's water, which is Single Layer Water: no longer a loss of special shading. The walk flagged a
			// world position offset pin of the Set Material Attributes node as the loss; it is the water's waves, dropped and said.
			Out.Losses &= ~EMantleMaterialLoss::SpecialShading;
			if (Out.Has(EMantleMaterialLoss::WorldPositionOffset) || Out.Fidelity2.Water.bWavesDropped)
			{
				DropWaves();
			}
		}
	}
	else
	{
		// #533: the patterns the material document carries (see the pattern struct documented in MantlePlaceAssets.h near line 121). An
		// output one of them explains is not walked, so it is no loss; its textures still count (the cache key,
		// the size checks). Everything else is walked as before.
		FMaterialRoots Roots;
		Roots.BaseColor = Root(MP_BaseColor);
		Roots.Normal = Root(MP_Normal);
		Roots.Emissive = Root(MP_EmissiveColor);
		Roots.Roughness = Root(MP_Roughness);
		Roots.Metallic = Root(MP_Metallic);
		Roots.Occlusion = Root(MP_AmbientOcclusion);
		Roots.Opacity = Root(Blend == BLEND_Masked ? MP_OpacityMask : MP_Opacity);
		Roots.WorldPositionOffset = Root(MP_WorldPositionOffset);
		FMantleMaterialFidelity2& Fidelity = Out.Fidelity2;
		TSet<int32> Carried;
		auto Carry = [&Carried](std::initializer_list<EMaterialProperty> Properties)
		{
			for (const EMaterialProperty Property : Properties)
			{
				Carried.Add(static_cast<int32>(Property));
			}
		};
		auto IsCarried = [&Carried](const EMaterialProperty Property) { return Carried.Contains(static_cast<int32>(Property)); };
		const bool bOpaque = Blend == BLEND_Opaque;
		// Car paint's master has none of these (its document refuses them), so nothing is carried on it. An unlit
		// material publishes its emissive as glow and nothing else it shades with, so only wind and a panned
		// emissive carry over.
		const bool bCarries = !Out.bCarPaint;
		const bool bLit = bCarries && !Models.HasShadingModel(MSM_Unlit);

		if (bCarries && Connected(MP_WorldPositionOffset) && !Walk.bTranslucent && RecognizeWind(Roots, Material, Fidelity))
		{
			Carry({ MP_WorldPositionOffset });
		}
		// F4: an additive material's Fresnel (a rim glow, in its emissive or opacity) publishes as the rim key: the bake sees the
		// surface face-on, where a Fresnel is its base reflect fraction, and the rim is the rest of it (FMantleRimGlow). A rim the
		// key cannot carry is dropped, and says why.
		if (Fidelity.bAdditive)
		{
			FMantleGlowMaterial::ReadRim(Material, Roots.Emissive, Roots.Opacity, Fidelity.Rim);
			Fidelity.bAdditiveRim = !Fidelity.Rim.bFound && !Fidelity.Rim.Why.IsEmpty();
		}

		// #628: an unlit translucent material whose emissive is the scene behind it (fake refraction) publishes as tinted see-through
		// glass: the bake sees black there, an opaque solid. The whole emissive graph is replaced by the tint, so it is walked no more.
		if (bCarries && Blend == BLEND_Translucent && Models.HasOnlyShadingModel(MSM_Unlit)
			&& FMantleGlowMaterial::RecognizeSceneColorGlass(Material, Roots.Emissive, Fidelity.Glass))
		{
			Carry({ MP_EmissiveColor });
			Out.Losses &= ~EMantleMaterialLoss::Unlit;
		}

		// An unlit glow of one constant color with a channel over 1: the bake clips it to 1, so the whole color is read here.
		if (bCarries && Models.HasShadingModel(MSM_Unlit) && Blend != BLEND_Modulate && !Fidelity.Glass.bFound && Connected(MP_EmissiveColor))
		{
			double Glow[3];
			if (ConstantColor(Roots.Emissive, Material, Glow) && FMath::Max3(Glow[0], Glow[1], Glow[2]) > 1.0 && Glow[0] >= 0.0 && Glow[1] >= 0.0 && Glow[2] >= 0.0)
			{
				Fidelity.bGlowOverOne = true;
				for (int32 Channel = 0; Channel < 3; ++Channel)
				{
					Fidelity.GlowColor[Channel] = Glow[Channel];
				}
			}
			else if (const double Gain = MultiplyGain(Roots.Emissive, Material); Gain > 1.0 && !IsFlat(Roots.Emissive))
			{
				// A texture (or anything that varies) times an intensity over 1: the bake clipped each pixel, which cannot be undone.
				Fidelity.bGlowTexturedOverOne = true;
				Fidelity.TexturedGlowGain = Gain;
			}
		}

		// A vehicle light (FMantleVehicleLights::MakeLightMaterial): glows in its kind's color whatever the model set. One that keeps its own look (a printed
		// livery glowing with the light) keeps the model's own glow, its picture.
		if (const TOptional<EMantleLightKind> LightKind = FMantleVehicleLights::KindOf(Material); LightKind && !FMantleVehicleLights::KeepsOwnLook(Material))
		{
			Fidelity.bVehicleLight = true;
			Fidelity.VehicleLightColor = FMantleVehicleLights::Color(*LightKind);
		}

		// A material set to Translucent (often only by an instance's blend override, or a master that is translucent for its glass slots) whose opacity
		// is always 1 shows nothing through it: it is a solid surface that draws in the see-through pass, which sorts badly and looks white and ghostly.
		// It publishes as opaque (ConvertMaterial) and says so. A light, a depth-faded card and water keep their blend, as does any opacity that varies.
		if (bCarries && bLit && Blend == BLEND_Translucent && !Fidelity.bVehicleLight && IsAlwaysOne(Roots.Opacity, Material))
		{
			Out.bOpaqueInDisguise = true;
		}
		if (bCarries && bLit && Blend == BLEND_Translucent && !Fidelity.bVehicleLight && IsFlat(Roots.Opacity))
		{
			double Flat = 1.0;
			if (!Connected(MP_Opacity) || ConstantScalar(Roots.Opacity, Material, Flat))
			{
				Out.bOpacityFlat = true;
				Out.FlatOpacity = Connected(MP_Opacity) ? Flat : 1.0;
			}
		}

		if (!Fidelity.bWind && bOpaque && bLit
			&& (RecognizeWorldAligned(Walk, Roots, Material, Fidelity) || RecognizeLayerBlend(Walk, Roots, Material, Fidelity)))
		{
			Carry({ MP_BaseColor, MP_Normal, MP_Roughness, MP_Metallic, MP_AmbientOcclusion });
			for (int32 Slot = 0; Slot < 3; ++Slot)
			{
				Walk.AddTexture(Fidelity.SourceTextures[Slot].Get());
				Walk.AddTexture(Fidelity.LayerTextures[Slot].Get());
			}
		}

		// A fog or light-shaft card: unlit, see-through (translucent, additive or modulate) and faded by scene depth. The bake sees the
		// fade's near end, so it would publish as one hard see-through sheet; the mesh is left out. The fade reaches Opacity (which additive
		// and modulate use too) or, for those two, Emissive Color. A lit one is water or a cloud card, below.
		if (bCarries && Out.UnpublishableWhy.IsEmpty() && Models.HasOnlyShadingModel(MSM_Unlit)
			&& (Blend == BLEND_Translucent || Blend == BLEND_Additive || Blend == BLEND_Modulate)
			&& (FMantleWaterMaterial::FadesByDepth(Roots.Opacity) || (Blend != BLEND_Translucent && FMantleWaterMaterial::FadesByDepth(Roots.Emissive))))
		{
			Out.UnpublishableWhy = TEXT("is a soft fog or light card (unlit, see-through, faded by scene depth), which would publish as a hard see-through sheet");
		}

		// #628: a depth-faded translucent material (water): the bake sees the fade's near end and writes opacity 0, so its
		// opacity (and deep color, when the graph gives one) is carried as constants read at the far end.
		// GhzGarage/mantle#818: a Single Layer Water material (a Water plugin body's) is water already, before any fade is looked for.
		// Its waves are world position offset, which reads as wind: the water key has no waves, so the offset is dropped and said (bWavesDropped).
		if ((bSingleLayerWater && FMantleWaterMaterial::RecognizeSingleLayer(Material, Roots.BaseColor, Roots.Normal, Fidelity.Water))
			|| (bCarries && bLit && Walk.bTranslucent && !Fidelity.bWind && FMantleWaterMaterial::Recognize(Material, Roots.Opacity, Roots.BaseColor, Roots.Normal, Fidelity.Water)))
		{
			if (Fidelity.Water.bSingleLayer)
			{
				// Published as Mantle's water, which is Single Layer Water: no longer a loss of special shading.
				Out.Losses &= ~EMantleMaterialLoss::SpecialShading;
				if (Connected(MP_WorldPositionOffset) || Fidelity.bWind || Fidelity.Water.bWavesDropped)
				{
					DropWaves();
					Carry({ MP_WorldPositionOffset });
				}
			}
			// A depth fade whose opacity is a shape the evaluator cannot read (a gradient function, noise) and with no normal map, no
			// single-layer water: a cloud card, not water. The guessed opacity would draw one even sheet, so the mesh is left out.
			if (!Fidelity.Water.bSingleLayer && !Fidelity.Water.bOpacitiread && Fidelity.Water.Normals.Num() == 0 && !Fidelity.Water.bNormalPanned)
			{
				Out.UnpublishableWhy = FString::Printf(TEXT("is translucent with a shape the export cannot read (%s), which would publish as one even see-through sheet"),
					Fidelity.Water.Why.IsEmpty() ? TEXT("a depth fade over a gradient or noise") : *Fidelity.Water.Why);
			}
			Carry({ MP_Opacity });
			if (Fidelity.Water.bColor)
			{
				Carry({ MP_BaseColor });
			}
			const FMantleWaterBake& Water = Fidelity.Water;
			if (Water.PublishesOpaque())
			{
				// Near-opaque water publishes with the water key, which carries the normal samples (the first two) as layers with
				// their own layout and pan: their source textures are the document's (the converter reads them), in place of the bake.
				bool bLayers = false;
				for (int32 Layer = 0; Layer < Water.Normals.Num() && Layer < 2; ++Layer)
				{
					if (Water.Normals[Layer].Texture.IsValid())
					{
						Walk.AddTexture(Water.Normals[Layer].Texture.Get());
						bLayers = true;
					}
				}
				if (bLayers)
				{
					Carry({ MP_Normal });
				}
			}
			else if (Water.bNormalPanned && Water.NormalTexture.IsValid())
			{
				// Its panned normal publishes as the source texture with the pan, in place of the time-0 bake.
				Fidelity.SourceTextures[1] = Water.NormalTexture;
				Fidelity.SourceTiling[1][0] = Water.NormalTiling[0];
				Fidelity.SourceTiling[1][1] = Water.NormalTiling[1];
				Fidelity.bPanning[1] = true;
				Fidelity.Panning[1][0] = Water.NormalSpeed[0];
				Fidelity.Panning[1][1] = Water.NormalSpeed[1];
				Walk.AddTexture(Water.NormalTexture.Get());
				Carry({ MP_Normal });
			}
		}

		// Panning, on each output nothing above carried.
		auto CarryPanned = [&](const int32 Slot, const FRecognizedSample& Sample, const double* Tint = nullptr)
		{
			if (Tint && (Tint[0] != 1.0 || Tint[1] != 1.0 || Tint[2] != 1.0))
			{
				Fidelity.bSourceTint[Slot] = true;
				for (int32 Channel = 0; Channel < 3; ++Channel)
				{
					Fidelity.SourceTint[Slot][Channel] = Tint[Channel];
				}
			}
			Fidelity.SourceTextures[Slot] = Sample.Texture;
			Fidelity.SourceTiling[Slot][0] = Sample.Tiling[0];
			Fidelity.SourceTiling[Slot][1] = Sample.Tiling[1];
			Fidelity.bPanning[Slot] = true;
			Fidelity.Panning[Slot][0] = Sample.Speed[0];
			Fidelity.Panning[Slot][1] = Sample.Speed[1];
			Walk.AddTexture(Sample.Texture);
			// A sample read inside a function: the function is a dependency too (editing it changes the bake).
			for (const UObject* Function : Sample.Functions)
			{
				Walk.AddDependency(Function);
			}
		};
		FRecognizedSample Panned;
		double PannedTint[3] = { 1.0, 1.0, 1.0 };
		if (bLit && !IsCarried(MP_BaseColor) && RecognizePannedTinted(Walk, Roots.BaseColor, Panned, PannedTint))
		{
			// On a masked or translucent material the opacity must be the same sample's alpha (it moves with it).
			FRecognizedSample Alpha;
			const bool bAlphaMoves = !bOpaque && RecognizeSample(Walk, Roots.Opacity, true, Alpha) && Alpha.Sample == Panned.Sample && Alpha.Channel == TEXT('a');
			if (bOpaque || bAlphaMoves)
			{
				CarryPanned(0, Panned, PannedTint);
				Fidelity.bSourceAlpha = bAlphaMoves;
				Carry({ MP_BaseColor });
				if (bAlphaMoves)
				{
					Carry({ Blend == BLEND_Masked ? MP_OpacityMask : MP_Opacity });
				}
			}
		}
		// The normal may be one moving sample of a normal map seen through function calls, Normalize and Lerps against a flat normal
		// (the Stylized Village waterfall's MF_RiverMotionNormal): the strength those give is the document's normalScale, and a foam mask
		// lerped over it is dropped and said (bNormalFoamDropped).
		double NormalScale = 1.0;
		bool bNormalFoamDropped = false;
		bool bNormalMerged = false;
		if (bLit && !IsCarried(MP_Normal) && IsConnected(Roots.Normal) && RecognizeNormal(Walk, Roots.Normal, Panned, NormalScale, bNormalFoamDropped, bNormalMerged))
		{
			CarryPanned(1, Panned);
			Fidelity.NormalScale = NormalScale;
			Fidelity.bNormalFoamDropped = bNormalFoamDropped;
			Fidelity.bNormalLayersMerged = bNormalMerged;
			Carry({ MP_Normal });
		}
		if (bCarries && !IsCarried(MP_EmissiveColor) && RecognizePannedTinted(Walk, Roots.Emissive, Panned, PannedTint))
		{
			CarryPanned(3, Panned, PannedTint);
			Carry({ MP_EmissiveColor });
		}
		if (bLit && !IsCarried(MP_Roughness))
		{
			FRecognizedSample Orm;
			auto ReadPanned = [&](const FExpressionInput* Input, const TCHAR Channel)
			{
				FRecognizedSample Sample;
				if (!RecognizeSample(Walk, Input, true, Sample) || Sample.Channel != Channel || (Orm.Sample && Sample.Sample != Orm.Sample))
				{
					return false;
				}
				Orm = Sample;
				return true;
			};
			double MetallicFactor = 1.0;
			double OcclusionStrength = 1.0;
			if (RecognizeOrmGroup(Roots, Material, ReadPanned, MetallicFactor, OcclusionStrength))
			{
				CarryPanned(2, Orm);
				Fidelity.OrmMetallicFactor = MetallicFactor;
				Fidelity.OrmOcclusionStrength = OcclusionStrength;
				Carry({ MP_Roughness, MP_Metallic, MP_AmbientOcclusion });
			}
		}

		for (const EMaterialProperty Property : { MP_EmissiveColor, MP_Opacity, MP_OpacityMask, MP_Metallic, MP_Specular,
				 MP_Roughness, MP_Anisotropy, MP_AmbientOcclusion, MP_CustomData0, MP_CustomData1, MP_ShadingModel, MP_SurfaceThickness })
		{
			if (!IsCarried(Property))
			{
				Walk.WalkInput(Root(Property), ERoot::Surface);
			}
		}
		if (!IsCarried(MP_BaseColor))
		{
			Walk.WalkBaseColor(Root(MP_BaseColor));
		}
		if (!IsCarried(MP_Normal))
		{
			Walk.WalkInput(Root(MP_Normal), ERoot::Normal);
		}
		Walk.WalkInput(Root(MP_Tangent), ERoot::Normal);
		if (Connected(MP_WorldPositionOffset) && !IsCarried(MP_WorldPositionOffset))
		{
			Out.Losses |= EMantleMaterialLoss::WorldPositionOffset;
			Walk.WalkInput(Root(MP_WorldPositionOffset), ERoot::WorldPositionOffset);
		}
		if (Connected(MP_Refraction) && Walk.bTranslucent)
		{
			Out.Losses |= EMantleMaterialLoss::Refraction;
		}
		if (Connected(MP_PixelDepthOffset))
		{
			Out.Losses |= EMantleMaterialLoss::PixelDepthOffset;
		}
		if (Connected(MP_Displacement))
		{
			Out.Losses |= EMantleMaterialLoss::Displacement;
		}
		Walk.WalkInput(Root(MP_SubsurfaceColor), ERoot::Surface);
	}
	for (int32 Uv = MP_CustomizedUVs0; Uv <= MP_CustomizedUVs7; ++Uv)
	{
		Walk.WalkInput(Root(static_cast<EMaterialProperty>(Uv)), ERoot::Surface);
	}
	Walk.WalkInput(Root(MP_FrontMaterial), ERoot::Surface);

	if (Walk.NormalTextures.Num() >= 2)
	{
		Out.Losses |= EMantleMaterialLoss::DetailNormal;
	}
	// The walk counts one step per node it reaches and stops at WalkBudget: past it nothing was read, so no loss there is reported.
	if (Walk.Budget < 0)
	{
		Out.Losses |= EMantleMaterialLoss::LargeGraph;
	}
	// #471: a pure base-color tint is carried; any other vertex color use is the loss, and then the tint is not carried either.
	Out.bVertexColorTintsBaseColor = Walk.bBaseColorTint && !Out.Has(EMantleMaterialLoss::VertexColor);
	return Out;
}

bool FMantlePlaceAssets::UnpublishableMaterialWhy(const UMaterialInterface* Material, FString& OutWhy)
{
	const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
	if (!Base || !(Base->MaterialDomain == MD_Volume || IsTranslucentBlendMode(Material->GetBlendMode())))
	{
		return false;
	}
	OutWhy = AnalyzeMaterial(Material).UnpublishableWhy;
	return !OutWhy.IsEmpty();
}

void FMantlePlaceAssets::BaseColorParts(const UMaterialInterface* Material, FLinearColor& OutFactor, bool& bOutHasFactor, UTexture*& OutPicture)
{
	OutFactor = FLinearColor::White;
	bOutHasFactor = false;
	OutPicture = nullptr;
	if (!Material)
	{
		return;
	}
	for (const TCHAR* Name : { TEXT("BaseColorFactor"), TEXT("Base Color"), TEXT("BaseColor"), TEXT("Color"), TEXT("Diffuse Color"), TEXT("Albedo Tint") })
	{
		FLinearColor Found;
		if (Material->GetVectorParameterValue(FHashedMaterialParameterInfo(FName(Name)), Found))
		{
			OutFactor = Found;
			bOutHasFactor = true;
			break;
		}
	}
	for (const TCHAR* Name : { TEXT("BaseColorTexture"), TEXT("BaseColor"), TEXT("Base Color"), TEXT("BaseColorMap"), TEXT("Albedo"), TEXT("Diffuse"), TEXT("Color") })
	{
		UTexture* Found = nullptr;
		if (Material->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(Name)), Found) && Found)
		{
			OutPicture = Found;
			break;
		}
	}
}

bool FMantlePlaceAssets::BaseColorValue(const UMaterialInterface* Material, FLinearColor& OutColor)
{
	using namespace MantlePlaceAssetsPrivate;
	bool bFactor = false;
	UTexture* Picture = nullptr;
	BaseColorParts(Material, OutColor, bFactor, Picture);
	if (bFactor)
	{
		return true;
	}
	// No parameter: a single color the base material's Base Color input carries.
	const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
	const UMaterialEditorOnlyData* Graph = Base ? Base->GetEditorOnlyData() : nullptr;
	if (!Graph || Base->bUseMaterialAttributes)
	{
		return false;
	}
	if (const UMaterialExpressionConstant3Vector* Constant = Cast<UMaterialExpressionConstant3Vector>(Graph->BaseColor.Expression))
	{
		OutColor = Constant->Constant;
		return true;
	}
	if (const UMaterialExpressionVectorParameter* Parameter = Cast<UMaterialExpressionVectorParameter>(Graph->BaseColor.Expression))
	{
		OutColor = Parameter->DefaultValue;
		FLinearColor Set;
		if (Material->GetVectorParameterValue(FHashedMaterialParameterInfo(FMaterialParameterInfo(Parameter->ParameterName)), Set))
		{
			OutColor = Set;
		}
		return true;
	}
	if (!Graph->BaseColor.Expression && Graph->BaseColor.UseConstant)
	{
		OutColor = FLinearColor(Graph->BaseColor.Constant);
		return true;
	}
	return false;
}

bool FMantlePlaceAssets::SurfaceMetallicRoughness(const UMaterialInterface* Material, float& OutMetallic, float& OutRoughness)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Material)
	{
		return false;
	}
	const UMaterial* Base = Material->GetMaterial();
	const UMaterialEditorOnlyData* Graph = Base ? Base->GetEditorOnlyData() : nullptr;
	const bool bInputs = Graph && !Base->bUseMaterialAttributes;
	double Metallic = 0.0;
	double Roughness = 0.0;
	// What the inputs render with when a single value feeds them, else a parameter by its usual name; a picture-driven value is not known.
	const bool bMetallic = (bInputs && CarPaintInputScalar(Material, Graph->Metallic, Metallic)) || CarPaintNamedScalar(Material, { TEXT("Metallic"), TEXT("MetallicFactor") }, Metallic);
	const bool bRoughness = (bInputs && CarPaintInputScalar(Material, Graph->Roughness, Roughness)) || CarPaintNamedScalar(Material, { TEXT("Roughness"), TEXT("RoughnessFactor") }, Roughness);
	OutMetallic = static_cast<float>(Metallic);
	OutRoughness = static_cast<float>(Roughness);
	return bMetallic && bRoughness;
}

bool FMantlePlaceAssets::BaseColorAverage(const UMaterialInterface* Material, FColor& OutColor, bool& bOutPicture)
{
	bOutPicture = false;
	OutColor = FColor::White;
	if (!Material)
	{
		return false;
	}
	FLinearColor Factor = FLinearColor::White;
	bool bHasFactor = false;
	UTexture* Picture = nullptr;
	BaseColorParts(Material, Factor, bHasFactor, Picture);
	FLinearColor Average = FLinearColor::White;
	if (Picture)
	{
		bOutPicture = true;
		UTexture2D* Texture = Cast<UTexture2D>(Picture);
		if (!Texture)
		{
			return false;
		}
		// Read once per picture (a redraw of the paint step asks for every section again): by the source's id, so an edited picture is read again.
		struct FRead
		{
			bool bReadable = false;
			FLinearColor Average = FLinearColor::White;
		};
		static TMap<FGuid, FRead> Known;
		const FGuid Id = Texture->Source.GetId();
		if (const FRead* Found = Known.Find(Id))
		{
			if (!Found->bReadable)
			{
				return false;
			}
			Average = Found->Average;
		}
		else
		{
			FRead Read;
			const ETextureSourceFormat Format = Texture->Source.GetFormat();
			TArray64<uint8> Pixels;
			if (Format == TSF_BGRA8 && Texture->Source.GetMipData(Pixels, Texture->Source.GetNumMips() - 1) && Pixels.Num() >= 4)
			{
				// The smallest mip the source has: its average is the picture's, and it is read in no time.
				const int64 Count = Pixels.Num() / 4;
				const int64 Stride = Count > 1024 * 1024 ? Count / (1024 * 1024) : 1;
				double Sum[3] = { 0.0, 0.0, 0.0 };
				int64 Taken = 0;
				for (int64 Pixel = 0; Pixel < Count; Pixel += Stride)
				{
					const uint8* Bytes = Pixels.GetData() + Pixel * 4;
					// BGRA8 stores blue first.
					const FColor Color(Bytes[2], Bytes[1], Bytes[0], 255);
					const FLinearColor Linear = Texture->SRGB ? FLinearColor::FromSRGBColor(Color) : FLinearColor(Color);
					Sum[0] += Linear.R;
					Sum[1] += Linear.G;
					Sum[2] += Linear.B;
					++Taken;
				}
				if (Taken > 0)
				{
					Read.bReadable = true;
					Read.Average = FLinearColor(static_cast<float>(Sum[0] / Taken), static_cast<float>(Sum[1] / Taken), static_cast<float>(Sum[2] / Taken), 1.f);
				}
			}
			Known.Add(Id, Read);
			if (!Read.bReadable)
			{
				return false;
			}
			Average = Read.Average;
		}
	}
	OutColor = FLinearColor(Average.R * Factor.R, Average.G * Factor.G, Average.B * Factor.B, 1.f).ToFColorSRGB();
	return true;
}

bool FMantlePlaceAssets::PublishesAsCarPaint(const UMaterialInterface* Material)
{
	const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
	if (!Base || Base->MaterialDomain != MD_Surface)
	{
		return false;
	}
	return Material->GetShadingModels().HasOnlyShadingModel(MSM_ClearCoat) && Material->GetBlendMode() == BLEND_Opaque && !Material->IsTwoSided();
}

FMantleCarPaintFinish FMantlePlaceAssets::CarPaintFinish(const UMaterialInterface* Material)
{
	using namespace MantlePlaceAssetsPrivate;
	FMantleCarPaintFinish Out;
	if (!Material)
	{
		return Out;
	}

	// The Clear Coat inputs themselves first: what they render with is what the creator saw.
	const UMaterial* Base = Material->GetMaterial();
	const UMaterialEditorOnlyData* Graph = Base ? Base->GetEditorOnlyData() : nullptr;
	const bool bInputs = Graph && !Base->bUseMaterialAttributes;
	if (!(bInputs && CarPaintInputScalar(Material, Graph->ClearCoat, Out.ClearCoat)))
	{
		CarPaintNamedScalar(Material, { TEXT("ClearCoat"), TEXT("Clear Coat") }, Out.ClearCoat);
	}
	if (!(bInputs && CarPaintInputScalar(Material, Graph->ClearCoatRoughness, Out.ClearCoatRoughness)))
	{
		CarPaintNamedScalar(Material, { TEXT("ClearCoatRoughness"), TEXT("Clear Coat Roughness") }, Out.ClearCoatRoughness);
	}

	// Flakes have no Unreal input: M_MantlePlace_CarPaint's own parameter names.
	const bool bDensity = CarPaintNamedScalar(Material, { TEXT("FlakeDensity"), TEXT("Flake Density") }, Out.FlakeDensity);
	const bool bSize = CarPaintNamedScalar(Material, { TEXT("FlakeSize"), TEXT("Flake Size") }, Out.FlakeSize);
	FLinearColor Tint = FLinearColor::White;
	const bool bTint = CarPaintNamedVector(Material, { TEXT("FlakeTint"), TEXT("Flake Tint") }, Tint);
	if (bTint)
	{
		Out.FlakeTint[0] = Tint.R;
		Out.FlakeTint[1] = Tint.G;
		Out.FlakeTint[2] = Tint.B;
	}
	// No flake parameter at all: a plain clear coat (a glossy floor should not sparkle).
	if (!bDensity && !bSize && !bTint)
	{
		Out.FlakeDensity = 0.0;
	}
	return Out;
}

// ---- #628: per-instance values at bake time -------------------------------------------------------------

namespace MantlePlaceAssetsPrivate
{
	/** What Per Instance Random reads as in a bake of one material for every instance: the middle of its 0..1. */
	constexpr float RepresentativeInstanceRandom = 0.5f;

	/**
	 * Copies the base material and the functions it calls that hold a per-instance node, replacing each such node by a constant
	 * and re-pointing everything that read it. Per Instance Custom Data keeps what feeds its Default Value input, else its
	 * constant default; Per Instance Fade Amount is 1 (the instance fully faded in).
	 * With bDecalNodes, the nodes replaced are the decal-only ones instead (DecalOnlyNodeOf, for a decal material baked as a surface,
	 * A1): Decal Lifetime Opacity is 1 (a decal that never fades), Decal Mipmap Level 0 and Decal Derivative 0 (the full-size mip).
	 */
	struct FPerInstanceNeutralizer
	{
		TMap<const UMaterialFunction*, bool> Contains;
		TMap<const UMaterialFunction*, UMaterialFunction*> Copies;
		bool bDecalNodes = false;

		bool IsTarget(const UMaterialExpression* Expression) const
		{
			return bDecalNodes ? DecalOnlyNodeOf(Expression) != EDecalOnlyNode::None : IsPerInstanceNode(Expression);
		}

		bool GraphHasPerInstance(TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions)
		{
			for (const TObjectPtr<UMaterialExpression>& Expression : Expressions)
			{
				if (IsTarget(Expression))
				{
					return true;
				}
				const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression.Get());
				if (Call && FunctionHasPerInstance(Cast<UMaterialFunction>(Call->MaterialFunction)))
				{
					return true;
				}
			}
			return false;
		}

		bool FunctionHasPerInstance(const UMaterialFunction* Function)
		{
			if (!Function)
			{
				return false;
			}
			if (const bool* Known = Contains.Find(Function))
			{
				return *Known;
			}
			Contains.Add(Function, false);
			const bool bHas = GraphHasPerInstance(Function->GetExpressions());
			Contains.Add(Function, bHas);
			return bHas;
		}

		UMaterialFunction* CopyOf(UMaterialFunction* Function)
		{
			if (!FunctionHasPerInstance(Function))
			{
				return nullptr;
			}
			if (UMaterialFunction** Known = Copies.Find(Function))
			{
				return *Known;
			}
			const FName Name = MakeUniqueObjectName(GetTransientPackage(), UMaterialFunction::StaticClass(), *FString::Printf(TEXT("%s_MantleBake"), *Function->GetName()));
			UMaterialFunction* Copy = DuplicateObject<UMaterialFunction>(Function, GetTransientPackage(), Name);
			Copy->ClearFlags(RF_Public | RF_Standalone);
			Copy->SetFlags(RF_Transient);
			Copies.Add(Function, Copy);
			Rewrite(nullptr, Copy);
			return Copy;
		}

		/** Rewrites one graph (a material's or a function's) in place. */
		void Rewrite(UMaterial* Material, UMaterialFunction* Function)
		{
			UObject* Outer = Material ? static_cast<UObject*>(Material) : static_cast<UObject*>(Function);
			TArray<UMaterialExpression*> Expressions;
			for (const TObjectPtr<UMaterialExpression>& Expression : (Material ? Material->GetExpressions() : Function->GetExpressions()))
			{
				Expressions.Add(Expression);
			}
			// The functions this graph calls first, so their copies are the ones it calls.
			for (UMaterialExpression* Expression : Expressions)
			{
				if (UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
				{
					if (UMaterialFunction* Inner = CopyOf(Cast<UMaterialFunction>(Call->MaterialFunction)))
					{
						Call->SetMaterialFunction(Inner);
					}
				}
			}

			struct FReplacement
			{
				UMaterialExpression* Node = nullptr;
				const FExpressionInput* Forward = nullptr;
			};
			TMap<const UMaterialExpression*, FReplacement> Replacements;
			auto Add = [&](UMaterialExpression* Node)
			{
				Node->Material = Material;
				Node->Function = Function;
				if (Material)
				{
					Material->GetExpressionCollection().AddExpression(Node);
				}
				else
				{
					Function->GetExpressionCollection().AddExpression(Node);
				}
				return Node;
			};
			for (UMaterialExpression* Expression : Expressions)
			{
				if (!IsTarget(Expression))
				{
					continue;
				}
				FReplacement Replacement;
				if (const EDecalOnlyNode Decal = DecalOnlyNodeOf(Expression); bDecalNodes && Decal != EDecalOnlyNode::None)
				{
					if (Decal == EDecalOnlyNode::Derivative)
					{
						// Both outputs (DDX, DDY) are float2: zero, so the sample reads its full-size mip.
						UMaterialExpressionConstant2Vector* Zero = NewObject<UMaterialExpressionConstant2Vector>(Outer);
						Zero->R = 0.0f;
						Zero->G = 0.0f;
						Replacement.Node = Add(Zero);
					}
					else
					{
						UMaterialExpressionConstant* Constant = NewObject<UMaterialExpressionConstant>(Outer);
						Constant->R = Decal == EDecalOnlyNode::LifetimeOpacity ? 1.0f : 0.0f;
						Replacement.Node = Add(Constant);
					}
				}
				else if (const UMaterialExpressionPerInstanceCustomData* Data = Cast<UMaterialExpressionPerInstanceCustomData>(Expression))
				{
					if (Data->DefaultValue.Expression)
					{
						Replacement.Forward = &Data->DefaultValue;
					}
					else
					{
						UMaterialExpressionConstant* Constant = NewObject<UMaterialExpressionConstant>(Outer);
						Constant->R = Data->ConstDefaultValue;
						Replacement.Node = Add(Constant);
					}
				}
				else if (const UMaterialExpressionPerInstanceCustomData3Vector* Data3 = Cast<UMaterialExpressionPerInstanceCustomData3Vector>(Expression))
				{
					if (Data3->DefaultValue.Expression)
					{
						Replacement.Forward = &Data3->DefaultValue;
					}
					else
					{
						UMaterialExpressionConstant3Vector* Constant = NewObject<UMaterialExpressionConstant3Vector>(Outer);
						Constant->Constant = Data3->ConstDefaultValue;
						Replacement.Node = Add(Constant);
					}
				}
				else
				{
					UMaterialExpressionConstant* Constant = NewObject<UMaterialExpressionConstant>(Outer);
					Constant->R = Expression->IsA<UMaterialExpressionPerInstanceRandom>() ? RepresentativeInstanceRandom : 1.0f;
					Replacement.Node = Add(Constant);
				}
				Replacements.Add(Expression, Replacement);
			}
			if (Replacements.Num() == 0)
			{
				return;
			}

			auto Apply = [&Replacements](FExpressionInput& Input)
			{
				const FReplacement* Replacement = Input.Expression ? Replacements.Find(Input.Expression) : nullptr;
				if (!Replacement)
				{
					return;
				}
				if (Replacement->Forward)
				{
					const FExpressionInput& From = *Replacement->Forward;
					Input.Expression = From.Expression;
					Input.OutputIndex = From.OutputIndex;
					Input.Mask = From.Mask;
					Input.MaskR = From.MaskR;
					Input.MaskG = From.MaskG;
					Input.MaskB = From.MaskB;
					Input.MaskA = From.MaskA;
				}
				else
				{
					Input.Connect(0, Replacement->Node);
				}
			};
			for (UMaterialExpression* Expression : Expressions)
			{
				for (FExpressionInputIterator It{ Expression }; It; ++It)
				{
					Apply(*It.Input);
				}
			}
			if (Material)
			{
				for (int32 Property = 0; Property < MP_MAX; ++Property)
				{
					if (FExpressionInput* Input = Material->GetExpressionInputForProperty(static_cast<EMaterialProperty>(Property)))
					{
						Apply(*Input);
					}
				}
			}
		}
	};
}

namespace MantlePlaceAssetsPrivate
{
	/**
	 * A transient copy, for a bake, of a material whose instance chain is Chain (the material first) and whose base is Base: the base is
	 * copied, EditBase rewrites the copy's graph, then each instance is copied onto it, so the parameters it sets still apply.
	 */
	TStrongObjectPtr<UMaterialInterface> CopyForBake(TConstArrayView<const UMaterialInstanceConstant*> Chain, const UMaterial& Base,
		TFunctionRef<void(UMaterial&)> EditBase)
	{
		UMaterial* BaseCopy = DuplicateObject<UMaterial>(&Base, GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), *FString::Printf(TEXT("%s_MantleBake"), *Base.GetName())));
		BaseCopy->ClearFlags(RF_Public | RF_Standalone);
		BaseCopy->SetFlags(RF_Transient);
		EditBase(*BaseCopy);
		// The editor's own finishing step: it builds what GLTFExporter reads the graph through.
		BaseCopy->PostEditChange();

		UMaterialInterface* Result = BaseCopy;
		for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
		{
			UMaterialInstanceConstant* Copy = DuplicateObject<UMaterialInstanceConstant>(Chain[Index], GetTransientPackage(),
				MakeUniqueObjectName(GetTransientPackage(), UMaterialInstanceConstant::StaticClass(), *FString::Printf(TEXT("%s_MantleBake"), *Chain[Index]->GetName())));
			Copy->ClearFlags(RF_Public | RF_Standalone);
			Copy->SetFlags(RF_Transient);
			Copy->SetParentEditorOnly(Result, /*RecacheShader*/ false);
			Copy->PostEditChange();
			Result = Copy;
		}
		return TStrongObjectPtr<UMaterialInterface>(Result);
	}
}

TStrongObjectPtr<UMaterialInterface> FMantlePlaceAssets::NeutralizePerInstanceValues(const UMaterialInterface* Material)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Material)
	{
		return nullptr;
	}
	// The chain from the material up to its base; a dynamic instance (or anything else) has no copy to make.
	TArray<const UMaterialInstanceConstant*> Chain;
	const UMaterialInterface* Link = Material;
	while (const UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Link))
	{
		Chain.Add(Instance);
		Link = Instance->Parent;
	}
	const UMaterial* Base = Cast<UMaterial>(Link);
	if (!Base || !Base->GetEditorOnlyData())
	{
		return nullptr;
	}
	FPerInstanceNeutralizer Neutralizer;
	if (!Neutralizer.GraphHasPerInstance(Base->GetExpressions()))
	{
		return nullptr;
	}

	return MantlePlaceAssetsPrivate::CopyForBake(Chain, *Base, [&Neutralizer](UMaterial& BaseCopy) { Neutralizer.Rewrite(&BaseCopy, nullptr); });
}

TStrongObjectPtr<UMaterialInterface> FMantlePlaceAssets::DecalSurfaceCopy(const UMaterialInterface* Material)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Material)
	{
		return nullptr;
	}
	TArray<const UMaterialInstanceConstant*> Chain;
	const UMaterialInterface* Link = Material;
	while (const UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Link))
	{
		Chain.Add(Instance);
		Link = Instance->Parent;
	}
	const UMaterial* Base = Cast<UMaterial>(Link);
	if (!Base || !Base->GetEditorOnlyData() || Base->MaterialDomain != MD_DeferredDecal)
	{
		return nullptr;
	}
	FPerInstanceNeutralizer DecalNodes;
	DecalNodes.bDecalNodes = true;
	const bool bRewrite = DecalNodes.GraphHasPerInstance(Base->GetExpressions());
	return CopyForBake(Chain, *Base, [&DecalNodes, bRewrite](UMaterial& BaseCopy)
	{
		// The surface domain, blend mode and every input as the creator set them: the engine bakes Base Color, Opacity and Normal of a
		// surface material, where for a decal (with Substrate on) only its Front Material is an active input (Material.cpp,
		// IsPropertyActive_Internal), so the decal itself bakes blank.
		BaseCopy.MaterialDomain = MD_Surface;
		if (bRewrite)
		{
			DecalNodes.Rewrite(&BaseCopy, nullptr);
		}
	});
}

bool FMantlePlaceAssets::BakesOpacityAsMask(const UMaterialInterface* Material, const FMantleMaterialAnalysis& Analysis, const bool bAdaptiveGBuffer)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!bAdaptiveGBuffer || !Material || Material->GetBlendMode() != BLEND_Translucent)
	{
		return false;
	}
	// Water and glass publish their own constants, a flat opacity publishes as one (bOpacityFlat), and a material that does not publish
	// is not baked at all.
	if (Analysis.bOpacityFlat || Analysis.bOpaqueInDisguise || Analysis.Fidelity2.Water.bFound || Analysis.Fidelity2.Glass.bFound
		|| !Analysis.UnpublishableWhy.IsEmpty())
	{
		return false;
	}
	const UMaterial* Base = Material->GetMaterial();
	const UMaterialEditorOnlyData* Data = Base ? Base->GetEditorOnlyData() : nullptr;
	if (!Data || Base->bUseMaterialAttributes)
	{
		return false;
	}
	// The same test the analysis makes for a lit one (bOpacityFlat), for an unlit one too: nothing connected is 1, a constant is constant.
	double Flat = 1.0;
	return Data->Opacity.Expression && !IsFlat(&Data->Opacity) && !ConstantScalar(&Data->Opacity, Material, Flat);
}

TStrongObjectPtr<UMaterialInterface> FMantlePlaceAssets::OpacityAsMaskCopy(const UMaterialInterface* Material)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Material)
	{
		return nullptr;
	}
	TArray<const UMaterialInstanceConstant*> Chain;
	const UMaterialInterface* Link = Material;
	while (const UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Link))
	{
		if (Instance->BasePropertyOverrides.bOverride_BlendMode)
		{
			return nullptr; // its copy would keep the override, and the base's Masked would not apply
		}
		Chain.Add(Instance);
		Link = Instance->Parent;
	}
	const UMaterial* Base = Cast<UMaterial>(Link);
	if (!Base || !Base->GetEditorOnlyData() || Base->bUseMaterialAttributes)
	{
		return nullptr;
	}
	return CopyForBake(Chain, *Base, [](UMaterial& BaseCopy)
	{
		UMaterialEditorOnlyData* Data = BaseCopy.GetEditorOnlyData();
		BaseCopy.BlendMode = BLEND_Masked;
		// A material can carry "masked can be assumed opaque" from an earlier blend mode (City Sample's decal master does); with it set,
		// GetBlendMode reports a Masked material as Opaque (Material.cpp, UMaterial::GetBlendMode) and the bake drops its alpha.
		BaseCopy.bCanMaskedBeAssumedOpaque = false;
		Data->OpacityMask = Data->Opacity;
	});
}

TStrongObjectPtr<UMaterialInterface> FMantlePlaceAssets::ReadsVertexColorCopy(const UMaterialInterface* Material, const bool bEveryInput)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Material)
	{
		return nullptr;
	}
	TArray<const UMaterialInstanceConstant*> Chain;
	const UMaterialInterface* Link = Material;
	while (const UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Link))
	{
		Chain.Add(Instance);
		Link = Instance->Parent;
	}
	const UMaterial* Base = Cast<UMaterial>(Link);
	if (!Base || !Base->GetEditorOnlyData())
	{
		return nullptr;
	}
	// The inputs a bake reads that GLTFExporter could pass through as a texture (TryGetSourceTexture). With material attributes nothing passes
	// through: the material's own pins are unwired (UMaterial::GetExpressionInputForProperty), so every attribute is baked.
	auto PassThroughInputs = [](UMaterialEditorOnlyData& Data)
	{
		return TArray<FExpressionInput*>{ &Data.Metallic, &Data.Specular, &Data.Roughness, &Data.EmissiveColor, &Data.Opacity, &Data.OpacityMask,
			&Data.Normal, &Data.AmbientOcclusion };
	};
	// The base color (or, for a material using material attributes, the attributes) must be connected: that is where the read goes; with
	// bEveryInput, any input the bake reads will do.
	const UMaterialEditorOnlyData* Data = Base->GetEditorOnlyData();
	bool bConnected = Base->bUseMaterialAttributes ? Data->MaterialAttributes.Expression != nullptr : Data->BaseColor.Expression != nullptr;
	if (bEveryInput && !Base->bUseMaterialAttributes)
	{
		for (const FExpressionInput* Input : PassThroughInputs(const_cast<UMaterialEditorOnlyData&>(*Data)))
		{
			bConnected = bConnected || Input->Expression != nullptr;
		}
	}
	if (!bConnected)
	{
		return nullptr;
	}
	return CopyForBake(Chain, *Base, [bEveryInput, &PassThroughInputs](UMaterial& BaseCopy)
	{
		auto Add = [&BaseCopy](auto* Node)
		{
			Node->Material = &BaseCopy;
			BaseCopy.GetExpressionCollection().AddExpression(Node);
			return Node;
		};
		UMaterialEditorOnlyData* CopyData = BaseCopy.GetEditorOnlyData();
		// max(Vertex Color's red, 1) is 1 whatever the color: multiplying the base color by it changes nothing but what the material reads.
		// The red (output 1) is a scalar: the HLSL translator mixes widths only when one side is a scalar, so it multiplies a base color of
		// any width (a float2 texture coordinate or a float4 constant wired straight in), where the RGB output (0) would not compile.
		UMaterialExpressionVertexColor* Color = Add(NewObject<UMaterialExpressionVertexColor>(&BaseCopy));
		UMaterialExpressionMax* One = Add(NewObject<UMaterialExpressionMax>(&BaseCopy));
		One->A.Connect(1, Color);
		One->ConstB = 1.0f;
		if (!BaseCopy.bUseMaterialAttributes)
		{
			// Each wired input multiplied by that 1 (a normal too: the same normal); an unwired one stays unwired.
			TArray<FExpressionInput*> Inputs{ &CopyData->BaseColor };
			if (bEveryInput)
			{
				Inputs.Append(PassThroughInputs(*CopyData));
			}
			for (FExpressionInput* Input : Inputs)
			{
				if (!Input->Expression)
				{
					continue;
				}
				UMaterialExpressionMultiply* Each = Add(NewObject<UMaterialExpressionMultiply>(&BaseCopy));
				Each->B.Connect(0, One);
				static_cast<FExpressionInput&>(Each->A) = *Input;
				Input->Connect(0, Each);
			}
			return;
		}
		UMaterialExpressionMultiply* Times = Add(NewObject<UMaterialExpressionMultiply>(&BaseCopy));
		Times->B.Connect(0, One);
		// Material attributes: the same attributes with their base color (Break's first output) multiplied, set back in.
		const FExpressionInput Attributes = CopyData->MaterialAttributes;
		UMaterialExpressionBreakMaterialAttributes* Break = Add(NewObject<UMaterialExpressionBreakMaterialAttributes>(&BaseCopy));
		static_cast<FExpressionInput&>(Break->MaterialAttributes) = Attributes;
		Times->A.Connect(0, Break);
		UMaterialExpressionSetMaterialAttributes* Set = Add(NewObject<UMaterialExpressionSetMaterialAttributes>(&BaseCopy));
		Set->Inputs[0] = Attributes;
		Set->AttributeSetTypes.Add(FMaterialAttributeDefinitionMap::GetID(MP_BaseColor));
		Set->Inputs.AddDefaulted_GetRef().Connect(0, Times);
		CopyData->MaterialAttributes.Connect(0, Set);
	});
}

FString FMantlePlaceAssets::DescribePerInstanceVariation()
{
	return TEXT("it varies its look per instance (Per Instance Random, Custom Data or Fade Amount), which a published material cannot, so it publishes at the average: Per Instance Random as 0.5, Custom Data as its default value.");
}

FString FMantlePlaceAssets::DescribeLoss(EMantleMaterialLoss Loss, const FMantleMaterialAnalysis& Analysis)
{
	switch (Loss)
	{
	case EMantleMaterialLoss::Animation:
		return TEXT("time-based animation will be frozen (panners, flipbooks and Time nodes stop moving; a texture that simply scrolls at a constant speed keeps moving, also inside a material function; several scrolling layers of one normal map are kept as the fastest one).");
	case EMantleMaterialLoss::WorldPositionOffset:
		return TEXT("world position offset (wind or vertex animation) is dropped, so the mesh will not sway or move (only the engine's SimpleGrassWind with constant intensity and speed is kept).");
	case EMantleMaterialLoss::WorldAligned:
		return TEXT("world-aligned or triplanar mapping is baked as one 4 m tile that repeats by world position, so patterns larger than 4 m repeat and may show faint seams (the engine's WorldAlignedTexture and WorldAlignedNormal are kept exactly when their XYZ Texture output goes straight into an opaque material's outputs with constant sizes; their XY Texture and Z Texture outputs are baked like this; a see-through material is baked onto the mesh's own UVs).");
	case EMantleMaterialLoss::Refraction:
		return TEXT("refraction is approximated: it publishes as smooth, tinted glass that is a little more reflective and opaque (by its index of refraction), but the scene behind it is not bent.");
	case EMantleMaterialLoss::Subsurface:
		return TEXT("subsurface scattering is dropped, so skin, wax and leaves look flatter.");
	case EMantleMaterialLoss::Parallax:
		return TEXT("parallax depth is flattened, so the surface looks flat up close.");
	case EMantleMaterialLoss::VertexColor:
		return TEXT("vertex-color blending is dropped, so layers painted per vertex will not show (only Vertex Color's RGB multiplying the base color, and on an opaque material a Lerp between two textures by one Vertex Color channel, are kept).");
	case EMantleMaterialLoss::DetailNormal:
		return TEXT("its detail normals are baked at the material's texture size, so fine surface detail may soften.");
	case EMantleMaterialLoss::PixelDepthOffset:
		return TEXT("pixel depth offset is dropped.");
	case EMantleMaterialLoss::Displacement:
		return TEXT("displacement is dropped, so the surface keeps the mesh's own shape.");
	case EMantleMaterialLoss::SpecialShading:
		// Only a clear coat that cannot be car paint (#487) gets here: say what would keep it.
		return Analysis.ShadingModelName == MantlePlaceAssetsPrivate::ShadingModelName(MSM_ClearCoat)
			? FString(TEXT("its clear coat shading becomes standard shading; Mantle keeps a clear coat as car paint only on an opaque, one-sided material."))
			: FString::Printf(TEXT("its %s shading becomes standard shading."), *Analysis.ShadingModelName);
	case EMantleMaterialLoss::Unlit:
		return TEXT("it is unlit; Mantle shows it as a glowing material that lighting still touches.");
	case EMantleMaterialLoss::BlendMode:
		if (Analysis.Fidelity2.bModulate)
		{
			return TEXT("its Modulate blending (it multiplies what is behind it) publishes as a darkening sheet: black, with the opacity that darkens the scene by the same amount as the color's brightness. A colored modulate keeps how much it darkens, not its hue.");
		}
		return FString::Printf(TEXT("its %s blending becomes ordinary translucency."), *Analysis.BlendModeName);
	case EMantleMaterialLoss::NotSurface:
		return TEXT("it is not a surface material (a light function, post-process or user interface material), so it is flattened as a plain surface.");
	case EMantleMaterialLoss::SecondUv:
		return TEXT("it reads a second UV set (UV1 or higher), which the bake does not have, so what that set places is drawn by the first UV set instead: masks such as wet lanes, dirt or stripes can repeat with the first set's tiling or land in the wrong place. On a vehicle's body it is kept: that section is baked over its own triangles.");
	case EMantleMaterialLoss::ParameterCollection:
		return TEXT("it reads a Material Parameter Collection, which the bake reads at its saved values, so anything a Blueprint or script changes at runtime (time of day, wetness, a tint) is lost and the published material keeps the saved look.");
	case EMantleMaterialLoss::CookedMaterial:
		return TEXT("it is a cooked material with no graph in this project, so Check cannot read what the bake loses (animation, wind, vertex colors, special shading, parameter collections); look at it in the published place.");
	case EMantleMaterialLoss::LargeGraph:
		return FString::Printf(TEXT("its graph has more than %d nodes, so Check stopped reading it: any animation, wind, vertex color or other loss past that point is not listed here."), MantlePlaceAssetsPrivate::WalkBudget);
	case EMantleMaterialLoss::MultiTileTexture:
		return TEXT("it samples a UDIM, cube or array texture, which the bake sees as one flat image, so its tiles, slices or cube faces may not land where they do in the editor (in the publish test a UDIM's two tiles came out as thin stripes at the wrong scale, and a cube map read by direction came out a different color).");
	case EMantleMaterialLoss::RenderTarget:
		return TEXT("it samples a render target, which has no saved pixels, so the bake shows it blank or frozen and what the target draws at runtime never appears.");
	default:
		return FString();
	}
}

FIntPoint FMantlePlaceAssets::TextureSize(const UTexture* Texture)
{
	if (!Texture)
	{
		return FIntPoint::ZeroValue;
	}
#if WITH_EDITORONLY_DATA
	if (Texture->Source.IsValid())
	{
		return FIntPoint(static_cast<int32>(Texture->Source.GetSizeX()), static_cast<int32>(Texture->Source.GetSizeY()));
	}
#endif
	return FIntPoint(static_cast<int32>(Texture->GetSurfaceWidth()), static_cast<int32>(Texture->GetSurfaceHeight()));
}

FIntPoint FMantlePlaceAssets::PublishedTextureSize(FIntPoint Size, int32 MaxTextureSize)
{
	const int32 Longest = FMath::Max(Size.X, Size.Y);
	if (MaxTextureSize <= 0 || Longest <= MaxTextureSize)
	{
		return Size;
	}
	const double Scale = static_cast<double>(MaxTextureSize) / Longest;
	return FIntPoint(FMath::Max(1, FMath::RoundToInt(Size.X * Scale)), FMath::Max(1, FMath::RoundToInt(Size.Y * Scale)));
}

bool FMantlePlaceAssets::TextureDownscaleIssue(const FString& What, FIntPoint Size, int32 MaxTextureSize, FMantleValidationIssue& OutIssue)
{
	using namespace MantlePlaceAssetsPrivate;
	const FIntPoint Published = PublishedTextureSize(Size, MaxTextureSize);
	if (Published == Size)
	{
		return false;
	}
	OutIssue = FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
		FString::Printf(TEXT("%s is %dx%d; it is downscaled to %s when published."), *What, Size.X, Size.Y, *SizeText(Published.X, Published.Y)),
		FString::Printf(TEXT("Nothing to do: Mantle textures are at most %d on a side. Detail finer than that is lost."), MaxTextureSize) };
	return true;
}

FString FMantlePlaceAssets::DescribeUsers(const TArray<FString>& UsedBy)
{
	if (UsedBy.Num() == 0)
	{
		return FString();
	}
	if (UsedBy.Num() == 1)
	{
		return FString::Printf(TEXT("used by '%s'"), *UsedBy[0]);
	}
	return FString::Printf(TEXT("used by '%s' and %d more"), *UsedBy[0], UsedBy.Num() - 1);
}

bool FMantlePlaceAssets::CountMeshLOD(const UStaticMesh* Mesh, int32 LODIndex, FMantleMeshLODCount& Out)
{
	using namespace MantlePlaceAssetsPrivate;
	Out = FMantleMeshLODCount();
	const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
	if (!RenderData || !RenderData->LODResources.IsValidIndex(LODIndex))
	{
		return false;
	}
	const FStaticMeshLODResources& LOD = RenderData->LODResources[LODIndex];
	Out.Triangles = LOD.GetNumTriangles();
	Out.Slots = UploadSlotsOfLOD(LOD);
	Out.Vertices = LOD.GetNumVertices();

	// Sections that share vertices across materials are split at export, one copy of the shared vertices per section
	// (#628, FMantleCosmeticExport::SplitSharedVertexSections), so what the limit counts is the vertices after the split.
	if (Out.Slots.Num() > 1)
	{
		const TArray<int32> Order = SectionsInVertexOrder(LOD);
		int32 Covered = 0;
		bool bTiles = true;
		for (const int32 Section : Order)
		{
			bTiles = bTiles && static_cast<int32>(LOD.Sections[Section].MinVertexIndex) == Covered;
			Covered = static_cast<int32>(LOD.Sections[Section].MaxVertexIndex) + 1;
		}
		if (!bTiles || Covered != Out.Vertices)
		{
			TArray<uint32> Indices;
			LOD.IndexBuffer.GetCopy(Indices);
			TArray<FMantleSharedVertexSection> Split;
			for (const int32 Section : Order)
			{
				FMantleSharedVertexSection& Entry = Split.AddDefaulted_GetRef();
				Entry.FirstIndex = static_cast<int32>(LOD.Sections[Section].FirstIndex);
				Entry.NumTriangles = static_cast<int32>(LOD.Sections[Section].NumTriangles);
			}
			Out.Vertices = FMantleCosmeticExport::CountSplitVertices(Indices, Split);
		}
	}
	return true;
}

int32 FMantlePlaceAssets::PublishedLODIndex(const UStaticMesh* Mesh, const FMantlePlaceAssetLimits& Limits)
{
	FMantleMeshLODCount First;
	if (!CountMeshLOD(Mesh, 0, First))
	{
		return INDEX_NONE;
	}
	if (First.Triangles <= Limits.MaxTriangles && First.Vertices <= Limits.MaxVertices)
	{
		return 0;
	}
	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	const int32 NumLODs = FMath::Min(RenderData->LODResources.Num(), static_cast<int32>(MAX_STATIC_MESH_LODS));
	for (int32 LODIndex = 1; LODIndex < NumLODs; ++LODIndex)
	{
		// A LOD an export cannot read is not one to publish from.
		FMantleMeshLODCount Lower;
		if (!FMantleMeshReduce::HasCpuCopy(RenderData->LODResources[LODIndex]) || !CountMeshLOD(Mesh, LODIndex, Lower))
		{
			continue;
		}
		// It has to draw with every slot LOD 0 does and no other: the materials are chosen per LOD 0 slot.
		bool bSameSlots = Lower.Triangles > 0 && Lower.Slots.Num() == First.Slots.Num();
		for (const int32 Slot : Lower.Slots)
		{
			bSameSlots = bSameSlots && First.Slots.Contains(Slot);
		}
		if (bSameSlots && Lower.Triangles <= Limits.MaxTriangles && Lower.Vertices <= Limits.MaxVertices)
		{
			return LODIndex;
		}
	}
	return INDEX_NONE;
}

int64 FMantlePlaceAssets::EstimateStaticMeshGlbBytes(TConstArrayView<FMantleGlbLODSize> LODs)
{
	// FMantleGlbWriter::AppendGlbMeshPrimitives: float POSITION and NORMAL (12 each), TEXCOORD_0 (8) and TANGENT (16) per vertex, TEXCOORD_1 (8)
	// and COLOR_0 (4 bytes) when present; indices are 4-byte unsigned ints. The GLB is a 12-byte header, two 8-byte chunk headers, the JSON
	// (about 1 KB for the file, 0.9 KB of buffer views per LOD, 0.8 KB of accessors and primitive per material) and the binary chunk.
	int64 Bytes = 12 + 8 + 8 + 1000;
	for (const FMantleGlbLODSize& LOD : LODs)
	{
		const int64 PerVertex = 48 + (LOD.bUV1 ? 8 : 0) + (LOD.bColors ? 4 : 0);
		Bytes += LOD.Vertices * PerVertex + LOD.Triangles * 12 + 900 + 800ll * FMath::Max(LOD.Primitives, 1);
	}
	return Bytes;
}

void FMantlePlaceAssets::EstimateServerMeshShape(const UStaticMesh* Mesh, const FMantlePlaceAssetLimits& Limits, int64& OutVertices, int64& OutCollisionTriangles)
{
	OutVertices = 0;
	OutCollisionTriangles = 0;
	FMantleMeshLODCount LOD;
	const int32 PublishedLOD = Mesh ? PublishedLODIndex(Mesh, Limits) : INDEX_NONE;
	if (!CountMeshLOD(Mesh, PublishedLOD == INDEX_NONE ? 0 : PublishedLOD, LOD))
	{
		return;
	}
	// Over a limit with no smaller LOD that fits: the converter publishes a reduced copy that fits.
	OutVertices = FMath::Min<int64>(LOD.Vertices, Limits.MaxVertices);
	// As the converter's ReadSimpleCollision: simple shapes are published unless the mesh collides with its triangles as simple.
	const UBodySetup* Body = Mesh->GetBodySetup();
	const bool bSimple = Body && Body->GetCollisionTraceFlag() != CTF_UseComplexAsSimple && Body->AggGeom.GetElementCount() > 0;
	OutCollisionTriangles = bSimple ? 0 : FMath::Min<int64>(LOD.Triangles, Limits.MaxTriangles);
}

int64 FMantlePlaceAssets::EstimateUploadedMeshBytes(const UStaticMesh* Mesh, const FMantlePlaceAssetLimits& Limits)
{
	FMantleMeshLODCount First;
	if (!CountMeshLOD(Mesh, 0, First))
	{
		return 0;
	}
	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	const auto SizeOf = [RenderData](const int32 LODIndex, const FMantleMeshLODCount& Count)
	{
		const FStaticMeshLODResources& LOD = RenderData->LODResources[LODIndex];
		FMantleGlbLODSize Size;
		Size.Vertices = Count.Vertices;
		Size.Triangles = Count.Triangles;
		Size.Primitives = FMath::Max(Count.Slots.Num(), 1);
		Size.bUV1 = LOD.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords() >= 2;
		Size.bColors = LOD.bHasColorVertexData;
		return Size;
	};

	TArray<FMantleGlbLODSize> Sizes;
	const int32 PublishedLOD = PublishedLODIndex(Mesh, Limits);
	if (PublishedLOD == INDEX_NONE)
	{
		// Over a limit with no smaller LOD that fits: the converter publishes a reduced copy that fits (one LOD).
		FMantleGlbLODSize Size = SizeOf(0, First);
		Size.Vertices = FMath::Min<int64>(Size.Vertices, Limits.MaxVertices);
		Size.Triangles = FMath::Min<int64>(Size.Triangles, Limits.MaxTriangles);
		Sizes.Add(Size);
		return EstimateStaticMeshGlbBytes(Sizes);
	}

	// The converter's loop: the published LOD, then the mesh's own lower LODs while each one fits its cap and is no bigger than the one before.
	FMantleMeshLODCount Published;
	CountMeshLOD(Mesh, PublishedLOD, Published);
	Sizes.Add(SizeOf(PublishedLOD, Published));
	const int32 LODsWanted = FMath::Min(RenderData->LODResources.Num() - PublishedLOD, FMath::Clamp(Limits.MaxLODs, 1, FMantleGlbWriter::MaxLODs));
	int32 PreviousTriangles = Published.Triangles;
	for (int32 LODIndex = 1; LODIndex < LODsWanted; ++LODIndex)
	{
		FMantleMeshLODCount Lower;
		if (!CountMeshLOD(Mesh, PublishedLOD + LODIndex, Lower) || Lower.Triangles > Limits.LODTriangleCap(LODIndex)
			|| Lower.Triangles > PreviousTriangles || Lower.Vertices > Limits.MaxVertices)
		{
			break;
		}
		PreviousTriangles = Lower.Triangles;
		Sizes.Add(SizeOf(PublishedLOD + LODIndex, Lower));
	}
	return EstimateStaticMeshGlbBytes(Sizes);
}

void FMantlePlaceAssets::CheckMesh(const UStaticMesh* Mesh, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits, TArray<FMantleValidationIssue>& OutIssues)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Mesh)
	{
		return;
	}
	const FString Subject = WithUsers(TEXT("Mesh ") + Quoted(Mesh), UsedBy);
	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	FMantleMeshLODCount Counted;
	if (!RenderData || !CountMeshLOD(Mesh, 0, Counted))
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			Subject + TEXT(" has no render data, so it cannot be converted."),
			TEXT("Open the mesh in the editor once (or re-import it), then try again.") });
		return;
	}
	int32 Triangles = Counted.Triangles;
	int32 Vertices = Counted.Vertices;
	const TArray<int32>& Slots = Counted.Slots;
	const UStaticMesh* Published = Mesh;
	int32 PublishedFrom = 0;

	// #804: over a limit, the mesh publishes from a smaller version of itself where it can (the creator's mesh is untouched).
	// When it cannot be reduced, the plain reason (needing Allow CPU Access, say) goes on the error below.
	FString ReduceFailure;
	if (Triangles > Limits.MaxTriangles || Vertices > Limits.MaxVertices)
	{
		FString Over;
		if (Triangles > Limits.MaxTriangles && Vertices > Limits.MaxVertices)
		{
			Over = FString::Printf(TEXT("%s triangles and %s vertices, more than the %s and %s a place mesh may have"),
				*Thousands(Triangles), *Thousands(Vertices), *Thousands(Limits.MaxTriangles), *Thousands(Limits.MaxVertices));
		}
		else if (Triangles > Limits.MaxTriangles)
		{
			Over = FString::Printf(TEXT("%s triangles, more than the %s a place mesh may have"), *Thousands(Triangles), *Thousands(Limits.MaxTriangles));
		}
		else
		{
			Over = FString::Printf(TEXT("%s vertices, more than the %s a place mesh may have"), *Thousands(Vertices), *Thousands(Limits.MaxVertices));
		}

		FMantleMeshLODCount Smaller;
		const int32 PublishedLOD = PublishedLODIndex(Mesh, Limits);
		if (PublishedLOD > 0 && CountMeshLOD(Mesh, PublishedLOD, Smaller))
		{
			OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
				FString::Printf(TEXT("%s has %s, so its LOD %d (%s triangles) is published instead."), *Subject, *Over, PublishedLOD, *Thousands(Smaller.Triangles)),
				TEXT("Nothing to do: your mesh is unchanged. To publish a more detailed version, make a LOD 0 that fits the limit in the mesh editor.") });
			Triangles = Smaller.Triangles;
			Vertices = Smaller.Vertices;
			PublishedFrom = PublishedLOD;
		}
		else
		{
			FString Why;
			const UStaticMesh* Reduced = FMantleMeshReduce::ReducedCopy(Mesh, Limits, Why);
			if (Reduced && CountMeshLOD(Reduced, 0, Smaller))
			{
				OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
					FString::Printf(TEXT("%s had %s, so Mantle reduced a copy to %s triangles for publishing. Your mesh is unchanged."),
						*Subject, *Over, *Thousands(Smaller.Triangles)),
					TEXT("Nothing to do. If the reduced mesh looks too rough, make a LOD that fits the limit in the mesh editor and Mantle publishes that instead.") });
				Triangles = Smaller.Triangles;
				Vertices = Smaller.Vertices;
				Published = Reduced;
				PublishedFrom = 0;
			}
			else
			{
				ReduceFailure = Why.IsEmpty() ? FString(TEXT("it could not be reduced")) : Why;
				ReduceFailure.TrimStartAndEndInline();
				ReduceFailure.RemoveFromEnd(TEXT("."));
			}
		}
	}
	// What the creator can try when Mantle could not shrink the mesh itself.
	const FString ReduceNote = ReduceFailure.IsEmpty() ? FString() : FString::Printf(TEXT(" Mantle couldn't reduce it automatically: %s."), *ReduceFailure);

	// What the export sets or refuses rather than writes: the server rejects a value that is not a number.
	const FMantleGlbNonFinite NonFinite = FMantleCosmeticExport::CountNonFiniteStaticMesh(Published, PublishedFrom);
	if (NonFinite.Positions > 0)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s has %d vertex positions that are not numbers, so it cannot be published."), *Subject, NonFinite.Positions),
			TEXT("Fix or delete those vertices in a modeling tool and re-import the mesh.") });
	}
	if (NonFinite.TexCoords > 0)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s had %d texture coordinates that were not numbers; they were set to 0."), *Subject, NonFinite.TexCoords),
			TEXT("Nothing to do: your mesh is unchanged. Textures near those vertices may look stretched; fix the UVs in a modeling tool to correct that.") });
	}

	// A Nanite mesh publishes its Nanite data beside the plain model (the converter bakes it, FMantleMeshNaniteBake::BakeToFit), so players
	// see the Nanite mesh and need no notice here. The converter says so when it cannot: no Nanite data, or data baked coarser to fit.
	if (Triangles > Limits.MaxTriangles)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s has %s triangles; a place mesh may have at most %s."),
				*Subject, *Thousands(Triangles), *Thousands(Limits.MaxTriangles)),
			FString(TEXT("Use a lower-detail version of it, or reduce it with the mesh editor's LOD tools (for Nanite meshes, lower Fallback Triangle Percent).")) + ReduceNote });
	}
	if (Vertices > Limits.MaxVertices)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s has %s vertices; a place mesh may have at most %s."),
				*Subject, *Thousands(Vertices), *Thousands(Limits.MaxVertices)),
			FString(TEXT("Use a lower-detail version of it.")) + ReduceNote });
	}
	if (Slots.Num() > Limits.MaxSections)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
			FString::Printf(TEXT("%s has %d material slots; a place mesh may have at most %d."), *Subject, Slots.Num(), Limits.MaxSections),
			FString::Printf(TEXT("Give it %d materials or fewer (Merge Actors can bake several into one)."), Limits.MaxSections) });
	}
	else if (Slots.Num() > FMantlePlaceAssetLimits::MaterialsComfort)
	{
		// Every material is a draw; a note to look, never a refusal.
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s draws %d materials."), *Subject, Slots.Num()),
			TEXT("It publishes as it is. Each material is a separate draw, so fewer materials (Merge Actors can bake several into one) keep the place lighter.") });
	}
}

void FMantlePlaceAssets::CheckMaterial(const UMaterialInterface* Material, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits,
	TArray<FMantleValidationIssue>& OutIssues, TSet<const UTexture*>* ReportedTextures)
{
	using namespace MantlePlaceAssetsPrivate;
	if (!Material)
	{
		return;
	}
	const FMantleMaterialAnalysis Analysis = AnalyzeMaterial(Material);
	const FString Subject = WithUsers(TEXT("Material ") + Quoted(Material), UsedBy);
	for (uint32 Bit = 1; Bit != 0 && Bit <= static_cast<uint32>(EMantleMaterialLoss::Last); Bit <<= 1)
	{
		const EMantleMaterialLoss Loss = static_cast<EMantleMaterialLoss>(Bit);
		if (Analysis.Has(Loss))
		{
			OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
				FString::Printf(TEXT("%s: %s"), *Subject, *DescribeLoss(Loss, Analysis)), LossRemedy });
		}
	}
	if (Analysis.bCarPaint)
	{
		// A note, not a loss: the validator has no severity below a warning, and this never blocks.
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: it is a Clear Coat material, so it publishes as Mantle's car-paint shading (a clear coat over its base color)."), *Subject),
			CarPaintRemedy });
	}
	if (Analysis.bPerInstanceVariation)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: %s"), *Subject, *DescribePerInstanceVariation()), LossRemedy });
	}
	// #628: notes, not losses of a feature: what an additive or see-through surface gives up in becoming Mantle's.
	if (Analysis.Fidelity2.bGlowTexturedOverOne)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: its unlit glow is a texture times an intensity of about %.1f, brighter than 1; Mantle publishes it at no more than 1, so it looks dimmer than in the editor, and its light spill is weaker."),
				*Subject, Analysis.Fidelity2.TexturedGlowGain),
			LossRemedy });
	}
	if (Analysis.Fidelity2.bAdditiveLit)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: it is a lit additive material; Mantle draws additive blending unlit (the glow, with no lighting on the surface), so its lighting is lost."), *Subject),
			LossRemedy });
	}
	// F4: a rim glow the rim key cannot carry is dropped, with its reason; a carried one says what it does not carry.
	const FMantleRimGlow& Rim = Analysis.Fidelity2.Rim;
	if (Analysis.Fidelity2.bAdditiveRim)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: its Fresnel rim glow is dropped because %s, so its edges no longer glow brighter than its face (the face-on glow is kept)."),
				*Subject, *Rim.Why),
			LossRemedy });
	}
	if (Rim.bFound && Rim.bNormalPin)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: its Fresnel's Normal input is not carried, so the rim glow follows the mesh's own normals."), *Subject),
			LossRemedy });
	}
	if (Rim.bFound && (Rim.Power < 0.0 || Rim.Power > FMantleRimGlow::MaxPower))
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: its Fresnel exponent of %.2f is held to 0..%.0f, the most the rim glow takes."), *Subject, Rim.Power,
				FMantleRimGlow::MaxPower),
			LossRemedy });
	}
	if (Analysis.Fidelity2.bNormalFoamDropped)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: a foam mask on its normal is dropped, so the normal map keeps moving but the foam's flattening does not show."), *Subject),
			LossRemedy });
	}
	if (Analysis.Fidelity2.bNormalLayersMerged)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: two flowing layers kept as one: its normal blends several moving samples of one texture, and Mantle keeps the fastest."), *Subject),
			LossRemedy });
	}
	if (Analysis.Fidelity2.Glass.bFound)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: it draws the scene behind it (Scene Color), which Mantle cannot, so it publishes as tinted see-through glass."), *Subject),
			LossRemedy });
	}
	// A1 (Joshua): a decal material on a mesh publishes as a cut-out (FMantlePlaceAssetConverter::CoverageCutoff), lit like the decal. Check
	// runs before any bake, so it can't name the cut-off: that is read from the bake (the MANTLE_DECAL_MASK log line gives it).
	// CheckLevel gathers each material once, so this is said once per material. A Decal Actor's material is not gathered here.
	if (const UMaterial* Base = Material->GetMaterial(); Base && Base->MaterialDomain == MD_DeferredDecal)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("%s: it is a decal on a mesh. It publishes as a cut-out, so its soft edges become hard, its faintest parts are cut away, and a decal that is faint all over shows at full strength."), *Subject),
			TEXT("Nothing to do if the hard edges look right. For soft edges or a faint overlay, place it as a Decal Actor instead: those publish see-through.") });
	}

	for (const TWeakObjectPtr<UTexture>& Weak : Analysis.Textures)
	{
		const UTexture* Texture = Weak.Get();
		if (!Texture || (ReportedTextures && ReportedTextures->Contains(Texture)))
		{
			continue;
		}
		FMantleValidationIssue Issue;
		if (!TextureDownscaleIssue(FString::Printf(TEXT("Texture %s (in material %s)"), *Quoted(Texture), *Quoted(Material)),
			TextureSize(Texture), Limits.MaxTextureSize, Issue))
		{
			continue;
		}
		if (ReportedTextures)
		{
			ReportedTextures->Add(Texture);
		}
		OutIssues.Add(MoveTemp(Issue));
	}
}

void FMantlePlaceAssets::CheckMaterialsCompile(const TArray<FMantleGatheredMaterial>& Materials, TArray<FMantleValidationIssue>& OutIssues)
{
	using namespace MantlePlaceAssetsPrivate;

	// What compiles for one material: itself when it is a base material or an instance with its own static switches,
	// else its base material (an instance without its own switches shares the base material's shaders).
	struct FCompileJob
	{
		TWeakObjectPtr<UMaterialInterface> Owner;
		TArray<FMaterialResourceForCooking> Resources;
		TArray<int32> Users;
	};
	TArray<FCompileJob> Jobs;
	TMap<const UMaterialInterface*, int32> JobOf;
	for (int32 Index = 0; Index < Materials.Num(); ++Index)
	{
		UMaterialInterface* Material = Materials[Index].Material.Get();
		if (!Material)
		{
			continue;
		}
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material);
		UMaterialInterface* Owner = (Instance && !Instance->bHasStaticPermutationResource) ? Material->GetMaterial() : Material;
		if (!Owner)
		{
			continue;
		}
		int32* Existing = JobOf.Find(Owner);
		if (!Existing)
		{
			Existing = &JobOf.Add(Owner, Jobs.Num());
			Jobs.AddDefaulted_GetRef().Owner = Owner;
		}
		Jobs[*Existing].Users.Add(Index);
	}
	if (Jobs.IsEmpty() || !GShaderCompilingManager)
	{
		return;
	}

	// This is the compile the editor itself would run to draw the material, which a headless (-nullrhi) editor never starts. The publish
	// bake draws each material in the creator's editor, so it is compiled for that editor's shader platform; with no rendering RHI
	// (-nullrhi) it is compiled for SM6, the first shader format the PC client targets (DefaultEngine.ini D3D12TargetedShaderFormats).
	// Every material is translated here and its shaders queued together; the shader worker then compiles them side by side, and a
	// shader map already in memory or in the shared derived data cache is found instead of compiled again.
	const EShaderPlatform Platform = FApp::CanEverRender() ? GMaxRHIShaderPlatform : SP_PCD3D_SM6;
	const FString PlatformName = LegacyShaderPlatformToShaderFormat(Platform).ToString();
	UE_LOG(LogMantle, Display, TEXT("Compiling %d material(s) for %s, to check each one compiles..."), Jobs.Num(), *PlatformName);
	for (FCompileJob& Job : Jobs)
	{
		// The same resource the engine makes when it caches a material's shaders (UMaterial::GetNewResources, UMaterialInstance::CacheResourceShadersForCooking).
		FMaterialResource* Resource = nullptr;
		if (UMaterial* Base = Cast<UMaterial>(Job.Owner.Get()))
		{
			Resource = Base->AllocateResource();
			Resource->SetMaterial(Base, nullptr, Platform);
		}
		else if (UMaterialInstance* Instance = Cast<UMaterialInstance>(Job.Owner.Get()))
		{
			Resource = Instance->AllocatePermutationResource();
			Resource->SetMaterial(Instance->GetMaterial(), Instance, Platform);
		}
		if (Resource)
		{
			Job.Resources.Add(FMaterialResourceForCooking{ Resource, Platform });
			Resource->BeginCacheShaders(EMaterialShaderPrecompileMode::Default, nullptr);
		}
	}
	for (FCompileJob& Job : Jobs)
	{
		for (const FMaterialResourceForCooking& Cooking : Job.Resources)
		{
			Cooking.Resource->FinishCacheShaders();
		}
	}
	GShaderCompilingManager->FinishAllCompilation();

	for (const FCompileJob& Job : Jobs)
	{
		const UMaterialInterface* Owner = Job.Owner.Get();
		TArray<FString> Errors;
		bool bNoShaderMap = false;
		for (const FMaterialResourceForCooking& Cooking : Job.Resources)
		{
			const FMaterialResource* Resource = Cooking.Resource.GetReference();
			if (!Resource)
			{
				continue;
			}
			for (const FString& Error : Resource->GetCompileErrors())
			{
				// One line each, without the engine's repeated blank lines.
				FString Line = Error.TrimStartAndEnd().Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" "));
				if (Line.Len() > 300)
				{
					Line = Line.Left(300) + TEXT("...");
				}
				Errors.AddUnique(Line);
			}
			bNoShaderMap = bNoShaderMap || !Resource->GetGameThreadShaderMap();
		}
		// Unreal's own compile errors are a broken material (an error). No shader map and no errors is only "could not confirm"
		// (a compile that did not finish, a material the engine skips on this platform), which must not block a publish.
		const bool bFailed = Errors.Num() > 0;
		if (!Owner || (!bFailed && !bNoShaderMap))
		{
			continue;
		}

		TArray<FString> UsedBy;
		TArray<FString> Through;
		for (const int32 User : Job.Users)
		{
			for (const FString& Label : Materials[User].UsedBy)
			{
				UsedBy.AddUnique(Label);
			}
			if (Materials[User].Material.Get() != Owner)
			{
				Through.AddUnique(Quoted(Materials[User].Material.Get()));
			}
		}
		FString Instances;
		if (Through.Num() > 0)
		{
			Instances = FString::Printf(TEXT("%s%s%s"), Through.Num() == 1 ? TEXT("its material instance ") : TEXT("its material instances "),
				*FString::Join(TArray<FString>(Through.GetData(), FMath::Min(Through.Num(), 4)), TEXT(", ")),
				Through.Num() > 4 ? *FString::Printf(TEXT(" and %d more"), Through.Num() - 4) : TEXT(""));
		}

		FString What = bFailed
			? FString::Printf(TEXT("Unreal cannot compile material %s, so it would publish as a grey checkerboard"), *Quoted(Owner))
			: FString::Printf(TEXT("Mantle could not confirm that material %s compiles"), *Quoted(Owner));
		if (!Instances.IsEmpty() || UsedBy.Num() > 0)
		{
			What += TEXT(" (");
			What += Instances;
			if (!Instances.IsEmpty() && UsedBy.Num() > 0)
			{
				What += TEXT("; ");
			}
			What += DescribeUsers(UsedBy);
			What += TEXT(")");
		}
		What += TEXT(".");
		if (Errors.Num() > 0)
		{
			What += FString::Printf(TEXT(" Unreal says (%s): "), *PlatformName);
			What += FString::Join(TArray<FString>(Errors.GetData(), FMath::Min(Errors.Num(), 3)), TEXT(" | "));
			if (Errors.Num() > 3)
			{
				What += FString::Printf(TEXT(" | and %d more messages"), Errors.Num() - 3);
			}
		}
		else
		{
			What += TEXT(" If it shows Unreal's grey checkerboard in the editor, it would publish that way.");
		}

		if (!bFailed)
		{
			OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(), What,
				FString::Printf(TEXT("Open %s in Unreal's Material Editor and check it draws normally, with no errors in the Output Log. If it does, there is nothing to fix."), *Quoted(Owner)) });
			continue;
		}

		FString Remedy = FString::Printf(TEXT("Open %s in Unreal's Material Editor, fix the node the message names (for a missing input, connect it, or remove the node), and save it."), *Quoted(Owner));
		const bool bSamplers = Errors.ContainsByPredicate([](const FString& Error) { return Error.Contains(TEXT("sampler")); });
		if (bSamplers)
		{
			Remedy += TEXT(" A material can read at most 16 textures this way: use fewer Texture Sample nodes, or set Sampler Source to \"Shared: Wrap\" or \"Shared: Clamp\" on some of them so they share.");
		}
		Remedy += Through.Num() > 0 ? TEXT(" Its material instances are fixed with it.") : TEXT("");
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(), What, Remedy });
	}
}

void FMantlePlaceAssets::CheckLevel(UWorld* World, TArray<FMantleValidationIssue>& OutIssues)
{
	const FMantlePlaceDependencies Dependencies = FMantlePlaceDependencies::Gather(World);
	if (!Dependencies.NeedsUploads())
	{
		return;
	}
	const FMantlePlaceAssetLimits Limits = FMantlePlaceAssetLimits::FromContract();
	for (const FMantleGatheredMesh& Mesh : Dependencies.Meshes)
	{
		CheckMesh(Mesh.Mesh.Get(), DescribeUsers(Mesh.UsedBy), Limits, OutIssues);
	}
	for (const TPair<FString, TArray<const UMaterialInterface*>>& Capped : Dependencies.CappedInstances)
	{
		OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(),
			FString::Printf(TEXT("Material '%s' is given more than %d different looks at runtime (a Blueprint setting its parameters); %d more of them are drawn as one of the first %d."),
				*Capped.Key, MaxVariantsPerMaterial, Capped.Value.Num(), MaxVariantsPerMaterial),
			TEXT("It still publishes. Each look is baked and uploaded on its own, so fewer looks publish faster; if a look matters, make it a material instance on disk.") });
	}
	TSet<const UTexture*> ReportedTextures;
	for (const FMantleGatheredMaterial& Material : Dependencies.Materials)
	{
		CheckMaterial(Material.Material.Get(), DescribeUsers(Material.UsedBy), Limits, OutIssues, &ReportedTextures);
	}
	// Every material above is baked at publish; one that does not compile bakes as Unreal's grey grid.
	CheckMaterialsCompile(Dependencies.Materials, OutIssues);
	// A decal's textures (#472) upload as they are, held to the same size rule, each once.
	for (const FMantleGatheredTexture& Gathered : Dependencies.Textures)
	{
		const UTexture* Texture = Gathered.Texture.Get();
		// A livery (#488) is its vehicle's to report (FMantleVehicleConverter::CheckSource), with the vehicle named.
		if (!Texture || Gathered.bLivery || ReportedTextures.Contains(Texture))
		{
			continue;
		}
		FMantleValidationIssue Issue;
		if (TextureDownscaleIssue(
				MantlePlaceAssetsPrivate::WithUsers(FString::Printf(TEXT("Decal texture %s"), *MantlePlaceAssetsPrivate::Quoted(Texture)), DescribeUsers(Gathered.UsedBy)),
				TextureSize(Texture), Limits.MaxTextureSize, Issue))
		{
			ReportedTextures.Add(Texture);
			OutIssues.Add(MoveTemp(Issue));
		}
	}
	// Each sound's own rule is checked per AmbientSound (FMantlePlaceExporter::ReadSoundEmitter); the place's budget here.
	CheckSounds(Dependencies, Limits, OutIssues);
	// #469: each skeletal mesh and clip once, however many actors use it (the per-actor playback rule is Check's).
	for (const FMantleGatheredSkeletalMesh& Mesh : Dependencies.SkeletalMeshes)
	{
		CheckSkeletalMesh(Mesh.Mesh.Get(), DescribeUsers(Mesh.UsedBy), Limits, OutIssues);
	}
	for (const FMantleGatheredClip& Clip : Dependencies.Clips)
	{
		CheckClip(Clip.Sequence.Get(), DescribeUsers(Clip.UsedBy), Limits, OutIssues);
	}
	// Creator vehicles (#435): each once, however many spawns park it.
	for (const FMantleGatheredVehicle& Vehicle : Dependencies.Vehicles)
	{
		FMantleVehicleConverter::CheckSource(Vehicle.Vehicle.Get(), DescribeUsers(Vehicle.UsedBy), OutIssues);
	}
	// Built weapons (#789): each once. Its 3D model is checked above, as any skeletal mesh is.
	for (const FMantleGatheredWeapon& Weapon : Dependencies.Weapons)
	{
		FString Text;
		const FString Problem = FFileHelper::LoadFileToString(Text, *AMantleWeaponSpawnPoint::BuiltDocumentFile(Weapon.Name))
			? WeaponDocumentProblem(Weapon.Name, Text) : FString(TEXT("has a settings file that cannot be read"));
		if (!Problem.IsEmpty())
		{
			OutIssues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(),
				FString::Printf(TEXT("The weapon '%s' %s (%s)."), *Weapon.Name, *Problem, *DescribeUsers(Weapon.UsedBy)),
				TEXT("Open Tools > Mantle > Build an item, press Create item again to remake it, then check the place again.") });
		}
	}
}
