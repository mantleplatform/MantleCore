// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceValidator.h"
#include "MantleMinimap.h"
#include "MantleActorDecompose.h"
#include "MantleAssetLibrary.h"
#include "MantleBrushBake.h"
#include "MantleCableBake.h"
#include "MantleClientFeatures.h"
#include "Particles/ParticleSystemComponent.h"
#include "MantleCrowdSpawner.h"
#include "MantleEffect.h"
#include "MantleEnvironmentExport.h"
#include "MantleMeshBounds.h"
#include "MantlePhysicsProp.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceExporter.h"
#include "MantlePlaceLimits.h"
#include "MantlePlaceParser.h"
#include "MantleLibraryPanel.h"
#include "MantlePlaceSettingsActor.h"
#include "MantlePlaceStorage.h"
#include "MantlePlaceWorldPartition.h"
#include "MantleReflectionProbeExport.h"
#include "MantleSeatExport.h"
#include "MantleRuntime.h"
#include "MantleSkyMesh.h"
#include "MantleScatterVolume.h"
#include "MantleScriptApiUsage.h"
#include "MantleScriptCatalogFiles.h"
#include "MantleScriptPackages.h"
#include "MantleItemSpawnModel.h"
#include "MantleItemSpawnPoint.h"
#include "MantleScriptPoint.h"
#include "MantleSlotSplit.h"
#include "MantleSplineMeshBake.h"
#include "MantleTargetFeatures.h"
#include "MantleTextExport.h"
#include "MantleTriggerShapeExport.h"
#include "MantleTerrainExport.h"
#include "MantleVehicleConverter.h"
#include "MantleVehicleSource.h"
#include "MantleVehicleSpawnPoint.h"
#include "MantleVoxelWorldActor.h"
#include "MantleWaterBodyExport.h"
#include "MantleWeaponSpawnPoint.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/DecalActor.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureLightProfile.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Internationalization/Regex.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/BodySetup.h"
#include "RHIGlobals.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundCue.h"
#include "UObject/SoftObjectPath.h"

namespace
{
	FString LabelOf(const AActor* Actor)
	{
#if WITH_EDITOR
		return Actor->GetActorLabel();
#else
		return Actor->GetName();
#endif
	}

	/**
	 * #456: a static mesh actor with Simulate Physics on publishes as a physics entity. Counted for
	 * the per-place budget, and warned about when it would not behave as it does in the editor: no
	 * physics collision at all (it will not move), or a mesh without simple collision (it simulates
	 * as a box the size of its bounds), or a physical material that matches none of the presets
	 * (#528: it publishes as default). True when the actor is a physics entity.
	 */
	bool CheckPhysicsForCheck(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		const AStaticMeshActor* MeshActor = Type == EMantleEntityType::StaticMesh ? Cast<AStaticMeshActor>(Actor) : nullptr;
		const UStaticMeshComponent* Component = MeshActor ? MeshActor->GetStaticMeshComponent() : nullptr;
		FMantlePhysicsProps Physics;
		FString MaterialNote;
		if (!FMantlePlaceExporter::ReadPhysics(Component, Physics, &MaterialNote))
		{
			if (Actor && Actor->ActorHasTag(MantlePhysicsAnchoredTag()))
			{
				// The tag only says how a physics entity starts; Simulate Physics makes one.
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Warning,
					LabelOf(Actor),
					TEXT("has the MantleAnchored tag but does not simulate physics, so the tag does nothing."),
					TEXT("Tick Simulate Physics to make it a physics object that starts anchored, or remove the tag.") });
			}
			return false;
		}
		if (Component->GetCollisionEnabled() == ECollisionEnabled::NoCollision
			|| Component->GetCollisionEnabled() == ECollisionEnabled::QueryOnly)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				TEXT("simulates physics but has no physics collision, so it will not move in the published place."),
				TEXT("Set its collision to block (Collision Enabled: Query and Physics), or turn Simulate Physics off.") });
		}
		const UStaticMesh* Mesh = Component->GetStaticMesh();
		const UBodySetup* Body = Mesh ? Mesh->GetBodySetup() : nullptr;
		if (Mesh && (!Body || Body->AggGeom.GetElementCount() == 0))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				TEXT("simulates physics on a mesh with no simple collision, so it simulates as a box the size of its bounds."),
				TEXT("Add simple collision to the mesh (Static Mesh Editor, Collision menu) for a closer shape.") });
		}
		if (!MaterialNote.IsEmpty())
		{
			// #528: a place carries one of six surface presets, never a creator's own physical material.
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				MaterialNote,
				TEXT("Name its physical material after a preset: a word of the name picks it (\"PM_Rubber\", \"IceFloor\", \"Steel\" is metal, \"Concrete\" is stone; presets are rubber, ice, metal, wood and stone). To mark a surface for effects, name it after the surface (\"Concrete\" or \"PM_Concrete\").") });
		}
		return true;
	}

	/**
	 * Components of a kind that carries content — geometry or light — whether or not a player could see or touch this one.
	 */
	/**
	 * Spline meshes (#628) and cables (FMantleCableBake): baked into static meshes on their own and checked with the level's
	 * bakes, so neither is an extra component of its actor, and neither is dropped with it.
	 */
	bool IsBakedOnItsOwn(const UActorComponent* Component)
	{
		return Component->IsA(USplineMeshComponent::StaticClass()) || FMantleCableBake::IsCableComponent(Component);
	}

	bool IsContentKind(const UActorComponent* Component)
	{
		if (FMantleActorDecompose::IsVisualization(Component))
		{
			return false;
		}
		if (IsBakedOnItsOwn(Component))
		{
			return false;
		}
		for (const UClass* Class = Component->GetClass(); Class; Class = Class->GetSuperClass())
		{
			if (Class->GetFName() == TEXT("DynamicMeshComponent"))
			{
				return false;
			}
		}
		// Exported on its own as InstancedMesh entities (#467), never lost with the actor.
		if (const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Component);
			Instanced && FMantlePlaceExporter::IsExportedInstanceSource(Instanced))
		{
			return false;
		}
		return Component->IsA(UPrimitiveComponent::StaticClass())
			|| Component->IsA(ULightComponentBase::StaticClass());
	}

	/**
	 * Components that carry content a player could see or touch. These are what a place can lose if
	 * an actor is published with more of them than its entity type can express. The exporter's own
	 * question (FMantlePlaceExporter::IsGameContent, which CollectPrefabParts asks too): a spline, a
	 * hidden component that doesn't collide, and a transient one are nothing to lose, and neither is
	 * a mesh component with no mesh or an instanced mesh (exported on its own, or with no instances to export).
	 */
	bool IsContentComponent(const UActorComponent* Component)
	{
		if (!IsContentKind(Component) || FMantlePlaceExporter::IsTemporary(Component) || Component->IsA(UInstancedStaticMeshComponent::StaticClass()))
		{
			return false;
		}
		if (const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Component); Mesh && !Mesh->GetStaticMesh())
		{
			return false;
		}
		return FMantlePlaceExporter::IsGameContent(Component);
	}

	/** How many content components an entity type can represent. */
	int32 ExpectedContentComponents(EMantleEntityType Type)
	{
		switch (Type)
		{
		case EMantleEntityType::Group:
		case EMantleEntityType::SoundEmitter:
		case EMantleEntityType::CrowdSpawner: // its lanes are skipped in CheckComponents
		case EMantleEntityType::VehicleSpawn: // its arrow and icon are editor-only
		case EMantleEntityType::WeaponSpawn: // its arrow, icon and gun preview are editor-only
		case EMantleEntityType::ItemSpawn: // its arrow and icon are editor-only (#235)
		case EMantleEntityType::ScriptPoint: // its arrow, icon and name labels are editor-only (#838)
		case EMantleEntityType::Effect: // its icon and preview are editor-only, and skipped in CheckComponents
		case EMantleEntityType::Constraint: // its root is the constraint itself, and its icon is editor-only
		case EMantleEntityType::Scatter: // its box is editor-only, and its instanced meshes are skipped in CheckComponents
			return 0;
		default:
			return 1;
		}
	}

	const TCHAR* SupportedTypeList()
	{
		return TEXT("Supported types are static meshes, instanced meshes and foliage, skeletal meshes playing one animation, groups, "
					"player starts, point/spot/rect/directional lights, decals, trigger volumes, ambient sounds, Mantle crowd spawners, Mantle vehicle spawns, "
					"Mantle weapon spawns, Mantle script points, Mantle effects, Mantle scatter volumes, box and sphere reflection captures, text render actors (world text) and physics constraints (a weld, hinge, slider, ball-and-socket joint or rope between physics objects).");
	}

	void ValidatorCheckPrefabParts(const AActor* Actor, const TArray<FMantlePrefabPart>& Parts, FMantleValidationResult& Result);

	void CheckComponents(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		// A reflection capture (#628) publishes as its one capture component; its preview boxes are the editor's.
		// A block world (#168 step 6) publishes its blocks; its outline box is the editor's.
		if (Type == EMantleEntityType::ReflectionProbe || Type == EMantleEntityType::Text || Type == EMantleEntityType::WaterBody
			|| Type == EMantleEntityType::VoxelWorld)
		{
			return;
		}

		// A Blueprint prefab (#468): its parts publish as the Group's children, and what can't
		// publish is a note, since the rest of the actor still reaches players. A group with no
		// parts is checked below as it always was.
		if (Type == EMantleEntityType::Group)
		{
			TArray<FMantlePrefabPart> Parts;
			TArray<FMantleUnpublishedPart> Unsupported;
			FMantlePlaceExporter::CollectPrefabParts(Actor, Parts, &Unsupported);
			// #628: a prefab whose only mesh was left out (a mirrored copy that could not be made) is still a prefab, not an extra-component error.
			if (Parts.Num() > 0 || Unsupported.Num() > 0)
			{
				for (const FMantleUnpublishedPart& Part : Unsupported)
				{
					Result.Issues.Add(FMantleValidationIssue{
						Part.bBlocksPublish ? EMantleIssueSeverity::Error : EMantleIssueSeverity::Warning,
						LabelOf(Actor),
						Part.What,
						Part.Remedy });
				}
				ValidatorCheckPrefabParts(Actor, Parts, Result);
				return;
			}
		}

		TArray<UActorComponent*> Components;
		Actor->GetComponents(Components);

		const int32 Allowed = ExpectedContentComponents(Type);
		int32 Seen = 0;

		for (const UActorComponent* Component : Components)
		{
			if (!IsContentComponent(Component))
			{
				continue;
			}
			// A crowd spawner's lanes are its content (#477), however many it has.
			if (Type == EMantleEntityType::CrowdSpawner && Component->IsA(UMantleCrowdLaneComponent::StaticClass()))
			{
				continue;
			}
			// An effect's own particle component (#460) is what it publishes as, not an extra.
			if (Type == EMantleEntityType::Effect && Component == CastChecked<AMantleEffect>(Actor)->GetEffectComponent())
			{
				continue;
			}
			// A scatter's instanced meshes (#530) are what it generates, not extras.
			if (Type == EMantleEntityType::Scatter && CastChecked<AMantleScatterVolume>(Actor)->IsScatterComponent(Component))
			{
				continue;
			}

			// A capsule is a collision shape Mantle has no entity for (box and sphere are triggers): left out and said so, as a prefab's is.
			if (Component->IsA(UCapsuleComponent::StaticClass()))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Warning,
					LabelOf(Actor),
					FString::Printf(
						TEXT("has a %s component ('%s') that Mantle can't publish, so it is left out; the rest of the actor publishes."),
						*Component->GetClass()->GetName(),
						*Component->GetName()),
					TEXT("Fine if players won't miss it. Otherwise remove it, or build it from parts Mantle publishes: static meshes, point and spot lights, and box or sphere collision.") });
				continue;
			}

			++Seen;
			if (Seen <= Allowed)
			{
				continue;
			}

			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(
					TEXT("has an extra %s component ('%s') that Mantle cannot publish."),
					*Component->GetClass()->GetName(),
					*Component->GetName()),
				TEXT("Remove the component, or move it onto its own actor.") });
		}
	}

	/**
	 * What Export drops from an actor it does publish, without a word (#449). Export writes an
	 * entity from the actor's class and root component only, so a Blueprint's event graph and
	 * construction script never run in the place, and a component that is neither content (a
	 * primitive or a light, which CheckComponents counts) nor a bare transform (a plain scene
	 * component) is lost: audio, camera, spring arm, movement and the like. Warnings, not
	 * errors: the rest of the actor still publishes. One per actor for the logic, and one per
	 * actor listing every dropped component.
	 */
	void CheckDroppedBehaviorForCheck(const AActor* Actor, FMantleValidationResult& Result)
	{
		// The actor's own Blueprint and every Blueprint parent: a parent's graphs run too.
		TArray<FString> LogicWhere;
		if (FMantlePlaceExporter::DescribeBlueprintLogic(Actor, LogicWhere))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				FString::Printf(
					TEXT("has Blueprint logic (%s). Blueprint logic isn't published: the place gets this actor's components, not its behavior."),
					*FString::Join(LogicWhere, TEXT(", "))),
				TEXT("Do this through a place script (a .luau, .js, .ts or .py file under the level's Scripts/Server or Scripts/Client folder).") });
		}

		const USceneComponent* Root = Actor->GetRootComponent();
		TArray<UActorComponent*> Components;
		Actor->GetComponents(Components);

		// A prefab's parts publish as entities of their own (#468), an audio component among them.
		// Its root is only the Group's transform, so a root that is something more is named too.
		TArray<FMantlePrefabPart> Parts;
		FMantlePlaceExporter::CollectPrefabParts(Actor, Parts);
		const bool bPrefab = Parts.Num() > 0;

		TArray<FString> Dropped;
		for (const UActorComponent* Component : Components)
		{
			// The root is what ClassifyActor published the actor as (an AmbientSound's audio
			// component included); content is CheckComponents' business; a plain scene
			// component carries only a transform; transient ones are the engine's own. And what
			// Export writes as entities of their own is not dropped: instance sources (#467), a
			// prefab's parts (#468), and spline meshes and cables, which are baked into meshes.
			// A prefab's audio component with a sound that can't publish has its own note, with the
			// reason (FMantlePlaceExporter::CollectPrefabParts).
			const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Component);
			const UAudioComponent* Audio = Cast<UAudioComponent>(Component);
			if (!Component
				|| (bPrefab && Audio && Audio->Sound.Get())
				|| (Component == Root && !bPrefab)
				|| FMantleActorDecompose::IsVisualization(Component)
				|| IsContentKind(Component)
				|| IsBakedOnItsOwn(Component)
				|| Component->GetClass() == USceneComponent::StaticClass()
				|| FMantlePlaceExporter::IsTemporary(Component)
				|| (Instanced && FMantlePlaceExporter::IsExportedInstanceSource(Instanced))
				|| Parts.ContainsByPredicate([Component](const FMantlePrefabPart& Part) { return Part.Component == Component; }))
			{
				continue;
			}
			Dropped.Add(FString::Printf(TEXT("'%s' (%s)"), *Component->GetName(), *Component->GetClass()->GetName()));
		}
		if (Dropped.Num() > 0)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				FString::Printf(
					TEXT("has components Mantle drops when publishing: %s. The rest of the actor publishes."),
					*FString::Join(Dropped, TEXT(", "))),
				TEXT("Remove them, or do what they did through a place script.") });
		}
	}

	/**
	 * The persistent level's Level Blueprint (#502). Its actor is engine infrastructure, so the
	 * per-actor check above never sees it, and Export publishes nothing of it. One place-wide
	 * warning naming the wired graphs; an untouched Level Blueprint says nothing.
	 */
	void CheckLevelBlueprintForCheck(UWorld* World, FMantleValidationResult& Result)
	{
#if WITH_EDITOR
		ULevel* Level = World->PersistentLevel;
		// bDontCreate: looking must not give the level a Level Blueprint it didn't have.
		const ULevelScriptBlueprint* Blueprint = Level ? Level->GetLevelScriptBlueprint(/*bDontCreate*/ true) : nullptr;
		if (!Blueprint)
		{
			return;
		}
		TArray<FString> LogicWhere;
		for (const UEdGraph* Graph : Blueprint->UbergraphPages)
		{
			if (FMantlePlaceExporter::GraphHasWiredNode(Graph))
			{
				LogicWhere.AddUnique(Graph->GetName());
			}
		}
		for (const UEdGraph* Graph : Blueprint->FunctionGraphs)
		{
			if (FMantlePlaceExporter::GraphHasWiredNode(Graph))
			{
				LogicWhere.AddUnique(FString::Printf(TEXT("function %s"), *Graph->GetName()));
			}
		}
		if (LogicWhere.Num() > 0)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				FString(),
				FString::Printf(
					TEXT("The level's Level Blueprint has logic (%s). Level Blueprint logic isn't published: the place gets the level's actors, not what its Level Blueprint does."),
					*FString::Join(LogicWhere, TEXT(", "))),
				TEXT("Use a place script under the level's Scripts/Server or Scripts/Client folder (a .luau, .js, .ts or .py file).") });
		}
#endif
	}

	/**
	 * What an actor's audio components set that Mantle doesn't publish, in plain words, or empty (support list row 126). The place
	 * file carries a sound's wave, volume, looping, autoplay and the distance it reaches (FMantlePlaceExporter::ReadSoundEmitter);
	 * a sound class that changes volume or pitch (its own and its parents'), a concurrency limit and a reverb send are never read.
	 */
	FString DescribeUnpublishedSoundMixing(const AActor* Actor)
	{
		TArray<UAudioComponent*> Audios;
		Actor->GetComponents(Audios);
		TArray<FString> Parts;
		for (const UAudioComponent* Audio : Audios)
		{
			const USoundBase* Sound = Audio ? Audio->Sound.Get() : nullptr;
			if (!Sound)
			{
				continue;
			}

			// The class the sound plays in: the component's choice, else the sound's own. Volume and pitch multiply down the parent chain.
			const USoundClass* Class = Audio->SoundClassOverride ? Audio->SoundClassOverride.Get() : Sound->GetSoundClass();
			const USoundClass* Named = Class;
			float Volume = 1.0f;
			float Pitch = 1.0f;
			for (int32 Depth = 0; Class && Depth < 32; ++Depth, Class = Class->ParentClass.Get())
			{
				Volume *= Class->Properties.Volume;
				Pitch *= Class->Properties.Pitch;
			}
			if (Named && (!FMath::IsNearlyEqual(Volume, 1.0f, 0.005f) || !FMath::IsNearlyEqual(Pitch, 1.0f, 0.005f)))
			{
				Parts.AddUnique(FString::Printf(TEXT("sound class '%s' (volume x%g, pitch x%g)"), *Named->GetName(), Volume, Pitch));
			}

			if (Audio->ConcurrencySet.Num() > 0 || Sound->ConcurrencySet.Num() > 0 || Sound->bOverrideConcurrency)
			{
				Parts.AddUnique(TEXT("a concurrency limit"));
			}

			const FSoundAttenuationSettings* Attenuation = Audio->GetAttenuationSettingsToApply();
			if (Attenuation && Attenuation->bAttenuate && Attenuation->bEnableReverbSend)
			{
				Parts.AddUnique(TEXT("a reverb send"));
			}
		}
		return FString::Join(Parts, TEXT(", "));
	}

	/**
	 * One place-wide warning for the level's sounds that set a sound class volume or pitch, a concurrency limit or a reverb send
	 * (support list row 126): Mantle reads none of them, and no other line says so. Sound mixes, which a script or Blueprint pushes
	 * at run time, are not in the level to find; the remedy names them. Up to five sounds are named, then a count.
	 */
	void CheckSoundMixingForCheck(const TArray<FString>& MixedSounds, FMantleValidationResult& Result)
	{
		if (MixedSounds.Num() == 0)
		{
			return;
		}
		constexpr int32 MaxNamed = 5;
		TArray<FString> Named;
		for (int32 Index = 0; Index < MixedSounds.Num() && Index < MaxNamed; ++Index)
		{
			Named.Add(MixedSounds[Index]);
		}
		const int32 More = MixedSounds.Num() - Named.Num();
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Warning,
			FString(),
			FString::Printf(TEXT("%d sound%s in this level set a sound class volume or pitch, a concurrency limit or a reverb send, which Mantle doesn't publish: %s%s. They play at their own volume and distance, without those settings."),
				MixedSounds.Num(), MixedSounds.Num() == 1 ? TEXT("") : TEXT("s"), *FString::Join(Named, TEXT("; ")),
				More > 0 ? *FString::Printf(TEXT("; and %d more"), More) : TEXT("")),
			TEXT("Set the Volume Multiplier on each sound to the loudness you want. Sound mixes that a Blueprint or script pushes aren't published either.") });
	}

	void CheckAssetsAndTextures(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		if (Type != EMantleEntityType::StaticMesh)
		{
			return;
		}

		const AStaticMeshActor* MeshActor = CastChecked<AStaticMeshActor>(Actor);
		const UStaticMeshComponent* Component = MeshActor->GetStaticMeshComponent();

		const UStaticMesh* Mesh = Component->GetStaticMesh();
		if (!Mesh)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				TEXT("has no mesh assigned."),
				TEXT("Pick a mesh, or delete the actor.") });
		}

		// A mesh or material that is not in the library is converted and uploaded with the place
		// (F5 #339); FMantlePlaceAssets::CheckLevel checks each of those once, after this loop,
		// textures over the size cap included (FMantlePlaceAssets::TextureDownscaleIssue).
		// Library materials have no texture check (#452): a place publishes only their id, and
		// every client loads Mantle's own cooked copy, so a creator's local textures never ship.
	}

	/** The same rule Export applies, through the same function, so Check cannot pass what Publish refuses (#263). */
	void CheckSound(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		if (Type != EMantleEntityType::SoundEmitter)
		{
			return;
		}

		FMantleSoundEmitterProps Props;
		FString Problem;
		if (!FMantlePlaceExporter::ReadSoundEmitter(Actor, Props, Problem))
		{
			// The problem names the sound, what is wrong with it and how to fix it (#324).
			const FMantlePlaceAssetLimits Limits = FMantlePlaceAssetLimits::FromContract();
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				Problem,
				FString::Printf(TEXT("Your own sounds publish with your place: assign a sound wave imported from a WAV file (mono or stereo, %d to %d Hz, at most %g seconds), or delete this AmbientSound."),
					Limits.MinSoundSampleRate, Limits.MaxSoundSampleRate, Limits.MaxSoundSeconds) });
		}
		else if (const AAmbientSound* Ambient = Cast<AAmbientSound>(Actor);
			Ambient && Ambient->GetAudioComponent() && Ambient->GetAudioComponent()->Sound.Get() && Ambient->GetAudioComponent()->Sound->IsA<USoundCue>())
		{
			// #818: a Sound Cue publishes as the sound wave it plays first.
			const USoundBase* Wave = FMantlePlaceAssets::PublishedSound(Ambient->GetAudioComponent()->Sound.Get());
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				FString::Printf(TEXT("uses Sound Cue '%s'. Mantle publishes sound waves, so it publishes as the one wave the cue plays first%s; the cue's mixing and randomness are not kept."),
					*Ambient->GetAudioComponent()->Sound->GetName(), Wave ? *FString::Printf(TEXT(", '%s'"), *Wave->GetName()) : TEXT("")),
				TEXT("Fine if that wave is the sound you want. Otherwise assign the sound wave you want to the Ambient Sound.") });
		}
	}

	FString DescribeVector(const FVector& Value)
	{
		return FString::Printf(TEXT("(%g, %g, %g)"), Value.X, Value.Y, Value.Z);
	}

	bool HasNonPositiveComponent(const FVector& Value)
	{
		return Value.X <= 0.0 || Value.Y <= 0.0 || Value.Z <= 0.0;
	}

	/**
	 * A decal (#472), through the exporter's reader, so Check cannot pass a decal Publish refuses:
	 * a decal material with a BaseColor texture set, and the schema's ranges on what Export writes.
	 * A decal material other than Mantle's publishes as its textures alone, which is a warning.
	 */
	void CheckDecal(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		if (Type != EMantleEntityType::Decal)
		{
			return;
		}

		const FString Label = LabelOf(Actor);
		FMantleDecalProps Props;
		UTexture* BaseColor = nullptr;
		UTexture* Normal = nullptr;
		FString Problem;
		if (!FMantlePlaceExporter::ReadDecal(Actor, Props, BaseColor, Normal, Problem))
		{
			// The problem says what to do.
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, Label, Problem, FString() });
			return;
		}

		const ADecalActor* DecalActor = Cast<ADecalActor>(Actor);
		const UMaterialInterface* Material = DecalActor && DecalActor->GetDecal() ? DecalActor->GetDecal()->GetDecalMaterial() : nullptr;
		if (Material && !FMantlePlaceExporter::IsMantleDecalMaterial(Material))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				Label,
				FString::Printf(
					TEXT("uses its own decal material '%s'. Mantle publishes a decal as its BaseColor%s texture drawn by Mantle's decal material, so anything else this material does is dropped."),
					*Material->GetName(), Normal ? TEXT(" and Normal") : TEXT("")),
				TEXT("Fine if the material only shows that texture. Otherwise, only the BaseColor and Normal textures and the Opacity value are kept: move anything else into them.") });
		}

		if (HasNonPositiveComponent(Props.Size))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				FString::Printf(TEXT("has a decal size of %s; Mantle publishes decals above zero in size on every axis."), *DescribeVector(Props.Size)),
				TEXT("Give the decal's Decal Size a value above zero on every axis.") });
		}
		else if (!(Props.Size.GetMax() <= FMantlePlaceLimits::MaxVolumeExtent))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				FString::Printf(TEXT("has a decal size of %s; Mantle publishes decals up to 100,000,000 cm in size."), *DescribeVector(Props.Size)),
				TEXT("Lower the decal's Decal Size.") });
		}
		if (Props.SortOrder < -FMantlePlaceLimits::MaxDecalSortOrder || Props.SortOrder > FMantlePlaceLimits::MaxDecalSortOrder)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				FString::Printf(TEXT("has a sort order of %d; Mantle publishes sort orders from -%d to %d."),
					Props.SortOrder, FMantlePlaceLimits::MaxDecalSortOrder, FMantlePlaceLimits::MaxDecalSortOrder),
				FString::Printf(TEXT("Set the decal's Sort Order between -%d and %d."), FMantlePlaceLimits::MaxDecalSortOrder, FMantlePlaceLimits::MaxDecalSortOrder) });
		}
		if (Props.FadeScreenSize < 0.0 || Props.FadeScreenSize > 1.0)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				FString::Printf(TEXT("has a fade screen size of %g; Mantle publishes fade screen sizes from 0 to 1."), Props.FadeScreenSize),
				TEXT("Set the decal's Fade Screen Size between 0 (never fades) and 1.") });
		}
	}

	/**
	 * A skeletal mesh actor (#469) through the one rule Export applies (FMantlePlaceAssets::ReadSkeletalComponent), so
	 * Check cannot pass what Publish refuses: an Animation Blueprint, a custom mode, a montage or blend space, a sequence
	 * for another skeleton. The mesh and the clip's own limits are FMantlePlaceAssets::CheckLevel's, once each.
	 */
	void ValidatorCheckSkeletalMesh(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		if (Type != EMantleEntityType::SkeletalMesh)
		{
			return;
		}
		const ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor);
		FMantleSkeletalPlayback Playback;
		FString Why;
		FString Fix;
		if (!FMantlePlaceAssets::ReadSkeletalComponent(SkeletalActor ? SkeletalActor->GetSkeletalMeshComponent() : nullptr, Playback, Why, Fix))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), Why, Fix });
		}
	}

	/**
	 * A crowd spawner's own limits (#477), through the exporter's reader, so Check cannot pass a
	 * spawner Publish refuses. The place-wide totals are counted in Validate.
	 */
	void CheckCrowdSpawner(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		if (Type != EMantleEntityType::CrowdSpawner)
		{
			return;
		}

		FMantleCrowdSpawnerProps Props;
		FString Problem;
		if (!FMantlePlaceExporter::ReadCrowdSpawner(Actor, Props, Problem))
		{
			// The problem says what to fix; the remedy says where.
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				Problem,
				TEXT("Change it in the spawner's Details panel, or on the lane component it names.") });
		}
	}

	/** Whether the place's settings list a storage entry called Name. */
	bool StorageDeclared(UWorld* World, const FString& Name)
	{
		const AMantlePlaceSettingsActor* PlaceSettings = AMantlePlaceSettingsActor::Find(World);
		return PlaceSettings && PlaceSettings->Storage.ContainsByPredicate([&Name](const FMantleStorageSetting& Entry)
		{
			return Entry.Name.Equals(Name, ESearchCase::CaseSensitive);
		});
	}

	/** The error for a spawn that names a storage entry the place does not list. */
	void AddUnlistedStorageIssue(const AActor* Actor, const FString& Name, FMantleValidationResult& Result)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			LabelOf(Actor),
			FString::Printf(TEXT("names storage '%s', which Mantle Place Settings > Storage does not list."), *Name),
			TEXT("Add an entry with that name to the place's Storage, or set the spawn's Storage Item to one of its names.") });
	}

	/**
	 * A Mantle Vehicle Spawn (#435): a vehicle to park, a respawn time within the schema's limit. The vehicle's own
	 * rules (its body, wheels and tuning) are FMantlePlaceAssets::CheckLevel's, once per vehicle.
	 */
	void CheckVehicleSpawn(const AActor* Actor, EMantleEntityType Type, int32& VehicleSpawns, FMantleValidationResult& Result)
	{
		const AMantleVehicleSpawnPoint* Spawn = Type == EMantleEntityType::VehicleSpawn ? Cast<AMantleVehicleSpawnPoint>(Actor) : nullptr;
		if (!Spawn)
		{
			return;
		}
		if (++VehicleSpawns == FMantlePlaceLimits::MaxVehicleSpawnsPerPlace + 1)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("is vehicle spawn %d; a place has at most %d."), VehicleSpawns, FMantlePlaceLimits::MaxVehicleSpawnsPerPlace),
				TEXT("Remove some vehicle spawns (a script can spawn more vehicles while the place runs).") });
		}
		FMantleVehicleSpawnProps Props;
		FString Problem;
		if (!Spawn->ReadProps(Props, Problem))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), Problem, TEXT("Change it in the spawn's Details panel.") });
		}
		if (!Props.StorageItem.IsEmpty())
		{
			// #614 stage 4: a stored vehicle. The item's own rules (kind, ownership, existence) are the backend's at
			// publish; here only what the place itself can know.
			const bool bDeclared = StorageDeclared(Actor->GetWorld(), Props.StorageItem);
			if (!Spawn->Vehicle.IsNull() || !Props.Vehicle.IsEmpty())
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(Actor),
					TEXT("sets both a Vehicle and a Storage Item."),
					TEXT("Clear one of them: a spawn parks either a vehicle you built (publishing adds it to your library and the place's storage) or a vehicle already in the place's storage.") });
			}
			else if (!bDeclared)
			{
				AddUnlistedStorageIssue(Actor, Props.StorageItem, Result);
			}
		}
		else if (Spawn->Vehicle.IsNull() && !FMantleVehicleConverter::IsUploadedId(Props.Vehicle))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				TEXT("has no vehicle to park."),
				TEXT("Put a vehicle in your level with Tools > Mantle > Build a vehicle, or add one from your library (Tools > Mantle > Library) to the place's Storage and set this spawn's Storage Item to its name.") });
		}
		else if (!Spawn->Vehicle.IsNull() && !Spawn->Vehicle.LoadSynchronous())
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("names a vehicle that cannot be loaded (%s)."), *Spawn->Vehicle.ToString()),
				TEXT("Set its Vehicle again, or clear it and pick another.") });
		}
		// #488: a picked livery is one of the vehicle's own (publish refuses one past its cooked list too).
		else if (const UMantleVehicleSource* Source = Spawn->Vehicle.LoadSynchronous(); Source && Props.Livery >= Source->Paint.Liveries.Num())
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("wears livery %d, but its vehicle '%s' has %d liveries."), Props.Livery, *Source->GetName(), Source->Paint.Liveries.Num()),
				TEXT("Set Livery to -1 (the vehicle's default) or to one of the vehicle's Liveries' index (the first is 0).") });
		}
	}

	/**
	 * A Mantle Weapon Spawn (#789): a weapon to leave lying (a built one, a stored one or, from a place file, an uploaded one) and a
	 * respawn time within the schema's limit. The weapon's own files are checked once per weapon by FMantlePlaceAssets::CheckLevel.
	 */
	void CheckWeaponSpawn(const AActor* Actor, EMantleEntityType Type, int32& WeaponSpawns, FMantleValidationResult& Result)
	{
		const AMantleWeaponSpawnPoint* Spawn = Type == EMantleEntityType::WeaponSpawn ? Cast<AMantleWeaponSpawnPoint>(Actor) : nullptr;
		if (!Spawn)
		{
			return;
		}
		if (++WeaponSpawns == FMantlePlaceLimits::MaxWeaponSpawnsPerPlace + 1)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("is weapon spawn %d; a place has at most %d."), WeaponSpawns, FMantlePlaceLimits::MaxWeaponSpawnsPerPlace),
				TEXT("Remove some weapon spawns.") });
		}
		FMantleWeaponSpawnProps Props;
		FString Problem;
		if (!Spawn->ReadProps(Props, Problem))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), Problem, TEXT("Change it in the spawn's Details panel.") });
		}
		if (!Props.StorageItem.IsEmpty())
		{
			const bool bDeclared = StorageDeclared(Actor->GetWorld(), Props.StorageItem);
			if (!Spawn->Weapon.IsEmpty() || !Props.Weapon.IsEmpty())
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(Actor),
					TEXT("sets both a Weapon and a Storage Item."),
					TEXT("Clear one of them: a spawn leaves either a weapon you built or a weapon from the place's storage.") });
			}
			else if (!bDeclared)
			{
				AddUnlistedStorageIssue(Actor, Props.StorageItem, Result);
			}
		}
		else if (!Spawn->Weapon.IsEmpty())
		{
			const bool bBuilt = AMantleWeaponSpawnPoint::IsBuilderName(Spawn->Weapon)
				&& IFileManager::Get().FileExists(*AMantleWeaponSpawnPoint::BuiltDocumentFile(Spawn->Weapon))
				&& FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(AMantleWeaponSpawnPoint::BuiltMeshObjectPath(Spawn->Weapon)));
			if (!bBuilt)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(Actor),
					FString::Printf(TEXT("uses the weapon '%s', whose files are not in your project's MantleWeapons folder."), *Spawn->Weapon),
					TEXT("Pick a weapon from its Weapon list, or make the weapon again with Tools > Mantle > Build an item.") });
			}
		}
		else if (!FMantleVehicleConverter::IsUploadedId(Props.Weapon))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				TEXT("has no weapon to leave."),
				TEXT("Pick one in its Weapon list in the Details panel. Make a weapon first with Tools > Mantle > Build an item.") });
		}
	}

	/**
	 * A Mantle Item Spawn (#235): its item, count and respawn time within the schema's limits (the runtime actor's ReadProps, which Export
	 * holds it to as well), and a model that is a Static Mesh of the project or a place file's asset id. The mesh's own limits are checked
	 * once per mesh by FMantlePlaceAssets::CheckLevel.
	 */
	void CheckItemSpawn(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		const AMantleItemSpawnPoint* Spawn = Type == EMantleEntityType::ItemSpawn ? Cast<AMantleItemSpawnPoint>(Actor) : nullptr;
		if (!Spawn)
		{
			return;
		}
		FMantleItemSpawnProps Props;
		FString Problem;
		if (!Spawn->ReadProps(Props, Problem))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), Problem, TEXT("Change it in the spawn's Details panel.") });
		}
		const FString ModelProblem = FMantleItemSpawnModel::Problem(Spawn->ModelId);
		if (!ModelProblem.IsEmpty())
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				ModelProblem + TEXT("."),
				TEXT("Pick a Static Mesh in the spawn's Model list in the Details panel, or clear it to use the model the item's script gave it.") });
		}
	}

	/**
	 * A Mantle Effect (#460): its look within the schema's limits, at most MaxEffectsPerPlace of them, and a
	 * warning when this Mantle Core has no system for its archetype (the effect then shows nowhere).
	 */
	void CheckEffect(const AActor* Actor, EMantleEntityType Type, int32& Effects, FMantleValidationResult& Result)
	{
		const AMantleEffect* Effect = Type == EMantleEntityType::Effect ? Cast<AMantleEffect>(Actor) : nullptr;
		if (!Effect)
		{
			return;
		}
		if (++Effects == FMantlePlaceLimits::MaxEffectsPerPlace + 1)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("is effect %d; a place has at most %d."), Effects, FMantlePlaceLimits::MaxEffectsPerPlace),
				TEXT("Remove some effects (a script's Effects:Play can add short ones while the place runs).") });
		}
		FMantleEffectProps Props;
		FString Problem;
		if (!Effect->ReadProps(Props, Problem))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), Problem, TEXT("Change it in the effect's Details panel.") });
		}
		// The effect systems are cooked into the game client (mantle client/Content/Mantle/Effects); the plugin ships no assets, so a
		// creator's project normally lacks them. Players see the effect; only this editor's preview draws nothing.
		const FSoftObjectPath System(FMantleEffects::SystemPath(Props.Archetype));
		if (!FPackageName::DoesPackageExist(System.GetLongPackageName()))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				FString::Printf(TEXT("is a %s effect. It shows nothing in this editor, because the effect itself (%s) is part of the Mantle game, not this project."),
					FMantleEffects::ArchetypeDisplayName(Props.Archetype), *System.ToString()),
				TEXT("Nothing to do: the place publishes and players see the effect in game.") });
		}
	}

	/**
	 * A Mantle Scatter Volume (#530): its settings within the schema's limits and its instance count under the
	 * per-scatter cap (AMantleScatterVolume::ReadProps), each mesh set and publishable (a library mesh, a project
	 * mesh, whose upload limits CheckLevel holds it to, or an id it was imported with that Mantle knows), and the
	 * place's scatter instances under MaxScatterInstancesPerPlace, named at the volume that crosses it. A volume placed on
	 * terrain (#169) is warned when the level has no landscape that publishes (every instance would be left out) or when
	 * it leans, since terrain placement drops each instance straight down and the volume only turns about Z.
	 * PublishedLandscapes is -1 until the first terrain volume asks for it. Colliding scatters' instances (#169 step 6) are held
	 * to MaxScatterCollidingInstancesPerPlace together, as the parser holds them, named at the volume that crosses it.
	 */
	void ValidatorCheckScatter(const AActor* Actor, EMantleEntityType Type, int64& ScatterInstances, int64& CollidingInstances,
		int32& PublishedLandscapes, FMantleValidationResult& Result)
	{
		const AMantleScatterVolume* Volume = Type == EMantleEntityType::Scatter ? Cast<AMantleScatterVolume>(Actor) : nullptr;
		if (!Volume)
		{
			return;
		}
		// The paint-layer filter (#187) only travels on terrain placement; the Details panel hides it under Box, so a filter left
		// ticked there is dropped without a word unless Check says so.
		if (Volume->bFilterPaintLayer)
		{
			if (Volume->Placement != EMantleScatterPlacement::Terrain)
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, LabelOf(Actor),
					FString::Printf(TEXT("filters by paint layer %d, but its Placement is Box, so the filter is left out and instances fill the whole box."), Volume->PaintLayer),
					TEXT("Set Placement to Terrain to keep the filter, or untick Filter Paint Layer.") });
			}
			else if (Volume->MaxLayerWeight < Volume->MinLayerWeight)
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
					FString::Printf(TEXT("keeps paint layer %d between weights %.2f and %.2f: the Max Layer Weight is below the Min, so no instance could be kept."),
						Volume->PaintLayer, Volume->MinLayerWeight, Volume->MaxLayerWeight),
					TEXT("Set Max Layer Weight to at least Min Layer Weight in the scatter volume's Details panel.") });
				return;
			}
		}
		// Ground alignment and a minimum slope (#188) need terrain placement and a min slope at most the max, as the parser holds them.
		if (Volume->Alignment == EMantleScatterAlignment::Ground && Volume->Placement != EMantleScatterPlacement::Terrain)
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
				TEXT("is aligned to the ground, but its Placement is Box: only a scatter placed on terrain has ground to stand its instances on."),
				TEXT("Set Placement to Terrain, or set Alignment to Upright, Tilted or Tumbled.") });
			return;
		}
		if (Volume->Placement == EMantleScatterPlacement::Terrain && Volume->MinSlopeDegrees > Volume->MaxSlopeDegrees)
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
				FString::Printf(TEXT("keeps ground between slopes of %.1f and %.1f degrees: the Max Slope is below the Min, so no instance could be kept."),
					Volume->MinSlopeDegrees, Volume->MaxSlopeDegrees),
				TEXT("Set Max Slope Degrees to at least Min Slope Degrees in the scatter volume's Details panel.") });
			return;
		}
		// A fixed path step and path exclusion strips (#190), as the parser holds them, each with a plain fix.
		if (Volume->PathStep > 0.0 && Volume->Shape != EMantleScatterShape::Path)
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, LabelOf(Actor),
				FString::Printf(TEXT("has a Path Step of %.0f cm, but its Shape is not Path, so the step is left out and instances spread at random."), Volume->PathStep),
				TEXT("Set Shape to Path to keep the step, or set Path Step to 0.") });
		}
		if (Volume->Shape == EMantleScatterShape::Path && Volume->PathStep > 0.0)
		{
			if (Volume->ClusterCount > 0)
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
					TEXT("puts instances at a fixed Path Step and also gathers them into clusters, which cannot go together."),
					TEXT("Set Cluster Count to 0, or set Path Step to 0 to scatter at random along the path.") });
				return;
			}
			double Length = 0.0;
			for (int32 Index = 1; Index < Volume->Path.Num(); ++Index)
			{
				Length += FVector2D::Distance(Volume->Path[Index - 1], Volume->Path[Index]);
			}
			const int64 Steps = static_cast<int64>(Length / Volume->PathStep) + 1;
			if (Steps > FMantlePlaceLimits::ScatterWholeInstances)
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
					FString::Printf(TEXT("puts an instance every %.1f cm along a %.0f m path: about %lld instances, over the %d one scatter makes."),
						Volume->PathStep, Length / 100.0, static_cast<long long>(Steps), FMantlePlaceLimits::ScatterWholeInstances),
					FString::Printf(TEXT("Raise Path Step to at least %.1f cm, or shorten the path."), Length / (FMantlePlaceLimits::ScatterWholeInstances - 1)) });
				return;
			}
		}
		for (int32 Index = 0; Index < Volume->PathExclusions.Num(); ++Index)
		{
			const FMantleScatterPathExclusionSettings& Strip = Volume->PathExclusions[Index];
			if (Strip.Path.Num() < 2 || Strip.Width <= 0.0)
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
					FString::Printf(TEXT("has a path exclusion (number %d) with %d points and a width of %.1f cm; a strip needs at least 2 points and a width above 0."),
						Index + 1, Strip.Path.Num(), Strip.Width),
					TEXT("Give the strip 2 or more points and a width under Path Exclusions, or remove it.") });
				return;
			}
		}
		FMantleScatterParams Props;
		FString Problem;
		if (!Volume->ReadProps(Props, Problem))
		{
			// #189: a Scatter over ScatterWholeInstances is built in cells around each player, which needs a draw distance. Name the
			// count and the fix plainly (ReadProps has filled Props before counting them).
			FString Ignored;
			FMantleScatterParams WithDistance = Props;
			WithDistance.DrawDistance = 1.0;
			const int64 Count = Volume->DrawDistance > 0.0 ? -1 : FMantleScatter::CountFor(WithDistance, Ignored);
			if (Count > FMantlePlaceLimits::ScatterWholeInstances)
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
					FString::Printf(TEXT("makes %lld instances but has no Draw Distance; a scatter of more than %d is only built around each player, out to its draw distance."),
						static_cast<long long>(Count), FMantlePlaceLimits::ScatterWholeInstances),
					TEXT("Set Draw Distance in the scatter volume's Details panel (how far away players see its instances), or lower its density.") });
				return;
			}
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), Problem,
				TEXT("Change it in the scatter volume's Details panel.") });
			return;
		}
		if (Props.Placement == EMantleScatterPlacement::Terrain)
		{
			if (PublishedLandscapes < 0)
			{
				PublishedLandscapes = FMantleTerrainExport::TerrainLandscapes(Actor->GetWorld()).Num();
			}
			if (PublishedLandscapes == 0)
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, LabelOf(Actor),
					TEXT("is placed on terrain, but the level has no landscape that publishes, so players see none of its instances."),
					TEXT("Add a landscape under the volume, or set Placement to Box.") });
			}
			const FRotator Rotation = Actor->GetActorRotation();
			if (!FMath::IsNearlyZero(Rotation.Pitch, 0.01) || !FMath::IsNearlyZero(Rotation.Roll, 0.01))
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, LabelOf(Actor),
					FString::Printf(TEXT("is placed on terrain but leans (pitch %.2f, roll %.2f degrees); instances drop straight down from where the leaning volume puts them."),
						Rotation.Pitch, Rotation.Roll),
					TEXT("Set the volume's pitch and roll to 0 and turn it about Z only.") });
			}
		}
		for (int32 Index = 0; Index < Volume->Meshes.Num(); ++Index)
		{
			const FMantleScatterMeshSettings& Entry = Volume->Meshes[Index];
			if (Entry.Mesh || FMantleAssetLibrary::Get().IsKnown(Entry.MeshId) || FMantleVehicleConverter::IsUploadedId(Entry.MeshId))
			{
				continue;
			}
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("names mesh %d as '%s', which is neither a Mantle library mesh nor an uploaded one."), Index + 1, *Entry.MeshId),
				TEXT("Pick a Static Mesh for that entry under Meshes.") });
		}
		FString Why;
		const int64 Count = FMantleScatter::CountFor(Props, Why);
		const int64 Before = ScatterInstances;
		ScatterInstances += FMath::Max<int64>(Count, 0);
		if (Before <= FMantlePlaceLimits::MaxScatterInstancesPerPlace && ScatterInstances > FMantlePlaceLimits::MaxScatterInstancesPerPlace)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("brings the place to %lld scatter instances; a place holds at most %d."),
					static_cast<long long>(ScatterInstances), FMantlePlaceLimits::MaxScatterInstancesPerPlace),
				TEXT("Lower the Density or shrink the footprint (box, disc or path) of this or another scatter volume.") });
		}
		if (Props.bCollision)
		{
			const int64 CollidingBefore = CollidingInstances;
			CollidingInstances += FMath::Max<int64>(Count, 0);
			if (CollidingBefore <= FMantlePlaceLimits::MaxScatterCollidingInstancesPerPlace
				&& CollidingInstances > FMantlePlaceLimits::MaxScatterCollidingInstancesPerPlace)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(Actor),
					FString::Printf(TEXT("brings the place to %lld colliding scatter instances; a place holds at most %d."),
						static_cast<long long>(CollidingInstances), FMantlePlaceLimits::MaxScatterCollidingInstancesPerPlace),
					TEXT("Turn Collision off on scatters players need not bump into, or lower their Density.") });
			}
		}
	}

	/**
	 * A Physics Constraint Actor that publishes (#528): counted for the per-place cap, which the parser
	 * and backend refuse past MaxConstraintsPerPlace. One that can't publish never gets here: it is
	 * named, with what to change, by DescribeUnpublishedContent. The warning past
	 * WarnConstraintsPerPlace is Validate's, once for the level.
	 */
	void CheckConstraint(const AActor* Actor, EMantleEntityType Type, int32& Constraints, FMantleValidationResult& Result)
	{
		if (Type != EMantleEntityType::Constraint)
		{
			return;
		}
		if (++Constraints == FMantlePlaceLimits::MaxConstraintsPerPlace + 1)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(TEXT("is physics constraint %d; a place has at most %d."), Constraints, FMantlePlaceLimits::MaxConstraintsPerPlace),
				TEXT("Remove some constraints (a server script's Constraints:Create can join objects while the place runs, within the same cap).") });
		}
	}

	/**
	 * A mesh component's material overrides, which Export writes by slot with null padding for the
	 * unset slots before the last one set (#262): the count is the last overridden slot plus one,
	 * not how many are set. Subject is put before the problem, after the actor's label: empty for
	 * the actor itself, "(component 'Name') " for a prefab's part (#468).
	 */
	void ValidatorCheckMaterialSlots(const FString& Label, const FString& Subject, const UStaticMeshComponent* Component, FMantleValidationResult& Result)
	{
		// A mesh not shown in game (collision only) publishes no materials, so no override of it is written.
		if (!FMantlePlaceExporter::IsShownInGame(Component))
		{
			return;
		}
		// A mesh with more material slots than a place mesh may have publishes as parts of at most 8 (FMantleSlotSplit), and a slot's override
		// goes to the part that slot is in, so no slot number is too high for it.
		TArray<UStaticMesh*> SplitParts;
		if (FMantleSlotSplit::PartsFor(Component, Component->GetStaticMesh(), SplitParts))
		{
			return;
		}
		int32 WrittenSlots = 0;
		for (int32 i = Component->OverrideMaterials.Num() - 1; i >= 0; --i)
		{
			if (Component->OverrideMaterials[i])
			{
				WrittenSlots = i + 1;
				break;
			}
		}
		if (WrittenSlots > FMantlePlaceLimits::MaxMaterialSlots)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				Subject + FString::Printf(
					TEXT("overrides material slot %d; Mantle publishes overrides on slots 0 to %d only."),
					WrittenSlots - 1, FMantlePlaceLimits::MaxMaterialSlots - 1),
				FString::Printf(TEXT("Clear the material overrides on slot %d and above, or use a mesh with %d material slots or fewer."),
					FMantlePlaceLimits::MaxMaterialSlots, FMantlePlaceLimits::MaxMaterialSlots) });
		}
	}

	/**
	 * The schema's size limits on what the exporter writes for an actor, counted as the parser
	 * and the backend count them, so "Check this place" fails where the upload would.
	 */
	void CheckPublishedSizeLimits(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		// The exporter writes the actor label as the entity name, untrimmed.
		const FString Label = LabelOf(Actor);
		const int32 LabelLength = FMantlePlaceParser::CodePointLength(Label);
		if (LabelLength > FMantlePlaceLimits::MaxEntityNameLength)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				FString::Printf(TEXT("has a name %d characters long; Mantle publishes names of at most 80."), LabelLength),
				TEXT("Rename the actor to 80 characters or fewer.") });
		}

		for (const FName& Tag : Actor->Tags)
		{
			const FString TagText = Tag.ToString();
			const int32 TagLength = FMantlePlaceParser::CodePointLength(TagText);
			if (TagLength > FMantlePlaceLimits::MaxTagLength)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					FString::Printf(
						TEXT("has tag '%s', %d characters long; Mantle publishes tags of at most 40."),
						*TagText,
						TagLength),
					TEXT("Shorten the tag to 40 characters or fewer.") });
			}
		}

		if (Type != EMantleEntityType::StaticMesh)
		{
			return;
		}

		ValidatorCheckMaterialSlots(Label, FString(), CastChecked<AStaticMeshActor>(Actor)->GetStaticMeshComponent(), Result);
	}

	/** The scale, above zero and within the largest, and the position the schema takes in a published transform; Subject as for ValidatorCheckMaterialSlots. */
	void ValidatorCheckTransform(const FString& Label, const FString& Subject, const FVector& Location, const FVector& Scale, FMantleValidationResult& Result)
	{
		if (!(Location.GetAbsMax() <= FMantlePlaceLimits::MaxWorldCoordinate))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				Subject + FString::Printf(TEXT("is at %s, too far out; Mantle publishes positions up to 1,000 km (100,000,000 cm) from the origin."), *DescribeVector(Location)),
				TEXT("Move it closer to the middle of the level, or delete it if it was left there by mistake.") });
		}
		if (!(Scale.GetAbsMax() <= FMantlePlaceLimits::MaxTransformScale))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				Subject + FString::Printf(TEXT("has a scale of %s; Mantle publishes scales up to %.0f."), *DescribeVector(Scale), FMantlePlaceLimits::MaxTransformScale),
				TEXT("Lower the scale, or use a larger mesh.") });
		}
		if (HasNonPositiveComponent(Scale))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Label,
				Subject + FString::Printf(TEXT("has a scale of %s; Mantle publishes scales above zero on every axis."), *DescribeVector(Scale)),
				TEXT("Set every scale axis above zero. To mirror a mesh, use a mirrored copy of the mesh rather than a negative scale.") });
		}
	}

	/**
	 * The schema's ranges on the light and trigger values Export writes (#393), read by the exporter's
	 * own readers into Values. Subject as for ValidatorCheckMaterialSlots.
	 */
	void ValidatorCheckValueRanges(const FString& Label, const FString& Subject, const FMantleEntity& Values, FMantleValidationResult& Result,
		const bool bCheckDirectionalIntensity = true)
	{
		auto IntensityIssue = [&Result, &Label, &Subject](double Intensity, double Max, const TCHAR* What)
		{
			if (Intensity < 0.0 || Intensity > Max)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					Subject + FString::Printf(TEXT("has an intensity of %g; Mantle publishes %s intensities from 0 to %g."), Intensity, What, Max),
					FString::Printf(TEXT("Set the light's intensity between 0 and %g."), Max) });
			}
		};
		auto RadiusIssue = [&Result, &Label, &Subject](double Radius)
		{
			if (Radius <= 0.0)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					Subject + FString::Printf(TEXT("has an attenuation radius of %g; Mantle publishes radii above zero."), Radius),
					TEXT("Set the light's attenuation radius above zero.") });
			}
		};
		auto ConeIssue = [&Result, &Label, &Subject](double Degrees, const TCHAR* Which)
		{
			if (Degrees < 0.0 || Degrees > FMantlePlaceLimits::MaxSpotConeDegrees)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					Subject + FString::Printf(TEXT("has an %s cone angle of %g; Mantle publishes cone angles from 0 to %g degrees."), Which, Degrees, FMantlePlaceLimits::MaxSpotConeDegrees),
					FString::Printf(TEXT("Set the %s cone angle between 0 and %g."), Which, FMantlePlaceLimits::MaxSpotConeDegrees) });
			}
		};

		// #472: a temperature is published only when used, so only then is it held to the range.
		auto TemperatureIssue = [&Result, &Label, &Subject](bool bUseTemperature, double Temperature)
		{
			if (bUseTemperature && (Temperature < FMantlePlaceLimits::MinLightTemperature || Temperature > FMantlePlaceLimits::MaxLightTemperature))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					Subject + FString::Printf(TEXT("has a temperature of %g K; Mantle publishes temperatures from %g to %g K."),
						Temperature, FMantlePlaceLimits::MinLightTemperature, FMantlePlaceLimits::MaxLightTemperature),
					FString::Printf(TEXT("Set the light's Temperature between %g and %g, or turn Use Temperature off."),
						FMantlePlaceLimits::MinLightTemperature, FMantlePlaceLimits::MaxLightTemperature) });
			}
		};
		// A size from 0 up to Max, in cm: a Point or Spot light's source, a RectLight's rectangle and barn doors.
		auto SizeIssue = [&Result, &Label, &Subject](double Value, double Max, const TCHAR* What, const TCHAR* Setting)
		{
			if (Value < 0.0 || Value > Max)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					Subject + FString::Printf(TEXT("has a %s of %g; Mantle publishes a %s from 0 to %g."), What, Value, What, Max),
					FString::Printf(TEXT("Set the light's %s between 0 and %g."), Setting, Max) });
			}
		};
		auto SourceIssues = [&SizeIssue](const FMantleLightSourceShape& Source)
		{
			SizeIssue(Source.SourceRadius, FMantlePlaceLimits::MaxLightSourceSize, TEXT("source radius"), TEXT("Source Radius"));
			SizeIssue(Source.SoftSourceRadius, FMantlePlaceLimits::MaxLightSourceSize, TEXT("soft source radius"), TEXT("Soft Source Radius"));
			SizeIssue(Source.SourceLength, FMantlePlaceLimits::MaxLightSourceSize, TEXT("source length"), TEXT("Source Length"));
		};

		if (const FMantlePointLightProps* Point = Values.Props.TryGet<FMantlePointLightProps>())
		{
			IntensityIssue(Point->Intensity, FMantlePlaceLimits::MaxLocalLightIntensity, TEXT("point light"));
			RadiusIssue(Point->Radius);
			TemperatureIssue(Point->bUseTemperature, Point->Temperature);
			SourceIssues(Point->Source);
		}
		else if (const FMantleSpotLightProps* Spot = Values.Props.TryGet<FMantleSpotLightProps>())
		{
			IntensityIssue(Spot->Intensity, FMantlePlaceLimits::MaxLocalLightIntensity, TEXT("spot light"));
			RadiusIssue(Spot->Radius);
			ConeIssue(Spot->InnerCone, TEXT("inner"));
			ConeIssue(Spot->OuterCone, TEXT("outer"));
			TemperatureIssue(Spot->bUseTemperature, Spot->Temperature);
			SourceIssues(Spot->Source);
		}
		else if (const FMantleRectLightProps* Rect = Values.Props.TryGet<FMantleRectLightProps>())
		{
			IntensityIssue(Rect->Intensity, FMantlePlaceLimits::MaxLocalLightIntensity, TEXT("rect light"));
			RadiusIssue(Rect->Radius);
			TemperatureIssue(Rect->bUseTemperature, Rect->Temperature);
			SizeIssue(Rect->SourceWidth, FMantlePlaceLimits::MaxRectLightSourceSize, TEXT("source width"), TEXT("Source Width"));
			SizeIssue(Rect->SourceHeight, FMantlePlaceLimits::MaxRectLightSourceSize, TEXT("source height"), TEXT("Source Height"));
			SizeIssue(Rect->BarnDoorAngle, FMantlePlaceLimits::MaxRectLightBarnDoorAngle, TEXT("barn door angle"), TEXT("Barn Door Angle"));
			SizeIssue(Rect->BarnDoorLength, FMantlePlaceLimits::MaxRectLightBarnDoorLength, TEXT("barn door length"), TEXT("Barn Door Length"));
		}
		else if (const FMantleDirectionalLightProps* Directional = Values.Props.TryGet<FMantleDirectionalLightProps>())
		{
			if (bCheckDirectionalIntensity)
			{
				IntensityIssue(Directional->Intensity, FMantlePlaceLimits::MaxDirectionalLightIntensity, TEXT("directional light"));
			}
		}
		else if (const FMantleTriggerVolumeProps* Trigger = Values.Props.TryGet<FMantleTriggerVolumeProps>())
		{
			if (HasNonPositiveComponent(Trigger->Extent))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					Subject + FString::Printf(TEXT("has a trigger extent of %s; Mantle publishes trigger volumes above zero in size on every axis."), *DescribeVector(Trigger->Extent)),
					TEXT("Give the trigger's box extent (or sphere radius) a size above zero.") });
			}
			else if (!(Trigger->Extent.GetMax() <= FMantlePlaceLimits::MaxVolumeExtent))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					Label,
					Subject + FString::Printf(TEXT("has a trigger extent of %s; Mantle publishes trigger volumes up to 100,000,000 cm in extent."), *DescribeVector(Trigger->Extent)),
					TEXT("Lower the trigger's box extent (or sphere radius).") });
			}
		}
	}

	/**
	 * The schema's numeric ranges on what Export writes for an actor: a positive scale, light
	 * intensities, radii and cones, and positive trigger extents (#393). The values come from the
	 * exporter's own readers and the limits from FMantlePlaceLimits, which the parser uses too, so
	 * Check fails here instead of the draft save failing after every upload has run.
	 */
	void CheckPublishedRanges(const AActor* Actor, EMantleEntityType Type, FMantleValidationResult& Result)
	{
		const FString Label = LabelOf(Actor);
		FVector PublishedScale = FMantlePlaceExporter::PublishedTransform(Actor).GetScale3D();
		if (Type == EMantleEntityType::StaticMesh)
		{
			// #628: a negative scale publishes as a mirrored copy of the mesh at the positive scale; no error. One that can't be
			// copied is left out of the place, which is a warning with the reason.
			const FMantleMirrorResult Mirror = FMantleActorDecompose::MirrorForActor(Actor);
			if (Mirror.bNeeded && !Mirror.bOk)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Warning,
					Label,
					FString::Printf(TEXT("has a scale of %s and a mirrored copy of its mesh could not be made (%s), so it is left out of the place."),
						*DescribeVector(PublishedScale), *Mirror.Why),
					TEXT("Use a mesh mirrored in your modeling tool, or a positive scale.") });
				return;
			}
			if (Mirror.bNeeded)
			{
				PublishedScale = Mirror.PositiveScale;
			}
		}
		// #818: a decal with a negative scale publishes at the positive scale, unmirrored; a warning, not an error.
		if (Type == EMantleEntityType::Text && FMantleActorDecompose::HasNegativeAxis(PublishedScale))
		{
			// Mantle draws text unmirrored at the positive scale; the export's coverage report says so too.
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				Label,
				FString::Printf(TEXT("has a scale of %s; its negative scale mirrors the text, and Mantle draws it unmirrored."), *DescribeVector(PublishedScale)),
				TEXT("Fine if the mirroring does not matter. Otherwise use a positive scale.") });
			PublishedScale = PublishedScale.GetAbs();
		}
		if (Type == EMantleEntityType::Decal && FMantleActorDecompose::HasNegativeAxis(PublishedScale))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				Label,
				FString::Printf(TEXT("has a scale of %s; Mantle places a decal at the positive scale, so its picture is not mirrored."), *DescribeVector(PublishedScale)),
				TEXT("Fine if the mirroring does not matter. Otherwise mirror the decal's texture and use a positive scale.") });
			PublishedScale = PublishedScale.GetAbs();
		}
		// A player start has no shape to mirror: it publishes at the positive scale, which the export's coverage report says too.
		if (Type == EMantleEntityType::PlayerStart || (Type == EMantleEntityType::Group && (FMantleActorDecompose::GroupMirrorSigns(Actor) != FVector::OneVector || FMantleActorDecompose::IsRotatedGroup(Actor))))
		{
			PublishedScale = PublishedScale.GetAbs();
		}
		// These publish at a scale of one whatever the actor's: a capture's scale is its size, which is clamped with a warning.
		if (Type == EMantleEntityType::ReflectionProbe || Type == EMantleEntityType::VoxelWorld)
		{
			PublishedScale = FVector::OneVector;
		}
		ValidatorCheckTransform(Label, FString(), FMantlePlaceExporter::PublishedTransform(Actor).GetLocation(), PublishedScale, Result);

		FMantleEntity Values;
		if (FMantlePlaceExporter::ReadValueProperties(Actor, Type, Values))
		{
			// A directional light's brightness is held to its cap only where it is published: CheckDirectionalLightRanges, after the loop.
			ValidatorCheckValueRanges(Label, FString(), Values, Result, /*bCheckDirectionalIntensity*/ false);
		}
	}

	/**
	 * A light's light function material and IES profile: the exporter reads a light's color, brightness, reach, cones, shadow and
	 * source shape (FMantlePlaceExporter::ReadComponentValueProperties), never these, so the light publishes without them. Said for
	 * every light the actor shows (a light actor's own, and a prefab's light parts).
	 */
	void CheckLightExtrasForCheck(const AActor* Actor, FMantleValidationResult& Result)
	{
		TArray<ULightComponent*> Lights;
		Actor->GetComponents(Lights);
		for (const ULightComponent* Light : Lights)
		{
			if (!Light || !Light->IsVisible() || Light->bHiddenInGame)
			{
				continue;
			}
			TArray<FString> Dropped;
			if (const UMaterialInterface* Function = Light->LightFunctionMaterial.Get())
			{
				Dropped.Add(FString::Printf(TEXT("its light function material '%s' (the pattern the light casts)"), *Function->GetName()));
			}
			if (const UTextureLightProfile* Profile = Light->IESTexture.Get())
			{
				Dropped.Add(FString::Printf(TEXT("its IES profile '%s' (the shape of its beam)"), *Profile->GetName()));
			}
			if (Dropped.Num() == 0)
			{
				continue;
			}
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				FString::Printf(TEXT("light '%s' has %s, which Mantle doesn't publish: the light shines plain, with its color, brightness and cone only."),
					*Light->GetName(), *FString::Join(Dropped, TEXT(" and "))),
				TEXT("Nothing to do unless the effect matters to how your place looks.") });
		}
	}

	/**
	 * The cap on a directional light's intensity, for the lights that publish at the level's own brightness. Of the level's directional
	 * lights Mantle publishes the first as the sun, at the game's own brightness (or Place Settings' Sun Brightness), so the level's is
	 * kept only for a sealed level (no direct sun: Place Settings' Direct Sun Never, or Automatic with the sun reaching no spawn point,
	 * as the export's own probe finds) with no Sun Brightness set. The others are left out. In an interior, which has no sun, every
	 * directional light is a lamp of the creator's and keeps its brightness. Lights are the level's directional lights in the
	 * exporter's order and SpawnPoints where its players start.
	 */
	void CheckDirectionalLightRanges(UWorld* World, const TArray<const AActor*>& Lights, const TArray<FVector>& SpawnPoints, FMantleValidationResult& Result)
	{
		if (Lights.Num() == 0)
		{
			return;
		}
		const AMantlePlaceSettingsActor* Settings = World ? AMantlePlaceSettingsActor::Find(World) : nullptr;
		const bool bReadsLighting = FMantleTargetFeatures::Current().Reads(MantleClientFeatures::EnvironmentLighting);
		const bool bInterior = bReadsLighting && Settings && Settings->IndoorOutdoor == EMantlePlaceIndoorOutdoor::Indoor;
		const bool bSunBrightnessSet = Settings && Settings->bSetSunBrightness;
		const EMantlePlaceDirectSun DirectSun = Settings ? Settings->DirectSun : EMantlePlaceDirectSun::Automatic;

		// The sun probe traces the level, so it runs only for a first light whose brightness is over the cap.
		bool bSunSealed = false;
		bool bSealedKnown = false;
		auto IsSealed = [&]()
		{
			if (!bSealedKnown)
			{
				bSealedKnown = true;
				bSunSealed = bReadsLighting && (DirectSun == EMantlePlaceDirectSun::Never
					|| (DirectSun == EMantlePlaceDirectSun::Automatic && FMantleEnvironmentExport::IsSunShadedAtSpawns(World, Lights[0], SpawnPoints)));
			}
			return bSunSealed;
		};

		for (int32 Index = 0; Index < Lights.Num(); ++Index)
		{
			if (!bInterior && Index > 0)
			{
				break;
			}
			const AActor* Actor = Lights[Index];
			FMantleEntity Values;
			const FMantleDirectionalLightProps* Props = FMantlePlaceExporter::ReadValueProperties(Actor, EMantleEntityType::DirectionalLight, Values)
				? Values.Props.TryGet<FMantleDirectionalLightProps>() : nullptr;
			if (!Props)
			{
				continue;
			}
			const bool bOverCap = Props->Intensity < 0.0 || Props->Intensity > FMantlePlaceLimits::MaxDirectionalLightIntensity;
			if (bOverCap && (bInterior || (!bSunBrightnessSet && IsSealed())))
			{
				ValidatorCheckValueRanges(LabelOf(Actor), FString(), Values, Result);
			}
		}
	}

	/**
	 * A prefab's parts (#468), held to the same limits as an actor of the part's type, through the
	 * exporter's readers: the scale of the transform Export writes for each, a mesh's material
	 * overrides, and light and trigger values. Each issue names the component after the actor.
	 */
	void ValidatorCheckPrefabParts(const AActor* Actor, const TArray<FMantlePrefabPart>& Parts, FMantleValidationResult& Result)
	{
		const FString Label = LabelOf(Actor);
		for (const FMantlePrefabPart& Part : Parts)
		{
			const FString Subject = FString::Printf(TEXT("(component '%s') "), *Part.Component->GetName());
			ValidatorCheckTransform(Label, Subject, Part.Transform.GetLocation(), Part.Transform.GetScale3D(), Result);
			if (const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part.Component))
			{
				ValidatorCheckMaterialSlots(Label, Subject, Mesh, Result);
			}
			FMantleEntity Values;
			if (FMantlePlaceExporter::ReadComponentValueProperties(Part.Component, Part.Type, Values))
			{
				ValidatorCheckValueRanges(Label, Subject, Values, Result);
			}
		}
	}

	/**
	 * The backend's rules for a script's path and name (#393): the schema's path pattern, at most
	 * FMantlePlaceLimits::MaxScriptPathLength characters, and a name (the file name without its
	 * extension) of 1 to MaxScriptNameLength. RelativePath is relative to Scripts/.
	 */
	void CheckScriptNaming(const FString& RelativePath, const FString& Name, FMantleValidationResult& Result)
	{
		const int32 PathLength = FMantlePlaceParser::CodePointLength(RelativePath);
		if (PathLength > FMantlePlaceLimits::MaxScriptPathLength)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				FString(),
				FString::Printf(TEXT("Scripts/%s has a path %d characters long; Mantle publishes script paths of at most %d."),
					*RelativePath, PathLength, FMantlePlaceLimits::MaxScriptPathLength),
				TEXT("Shorten the file name or its folders.") });
		}
		else if (!FMantlePlaceLimits::IsScriptPath(RelativePath))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				FString(),
				FString::Printf(TEXT("Scripts/%s has a character Mantle does not publish in a script path."), *RelativePath),
				TEXT("Use only letters, digits, '_', '.' and '-' in script file and folder names (no spaces or brackets), for example Door_1.luau rather than 'Door (1).luau'.") });
		}

		const int32 NameLength = FMantlePlaceParser::CodePointLength(Name);
		if (NameLength == 0 || NameLength > FMantlePlaceLimits::MaxScriptNameLength)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				FString(),
				FString::Printf(TEXT("Scripts/%s has a name %d characters long; Mantle publishes script names of 1 to %d."),
					*RelativePath, NameLength, FMantlePlaceLimits::MaxScriptNameLength),
				FString::Printf(TEXT("Rename the file so its name, without the extension, is 1 to %d characters."), FMantlePlaceLimits::MaxScriptNameLength) });
		}
	}

	/**
	 * Every require()/import path this scan can read without executing the source. Luau calls
	 * require("..."); the JS/TS module loader (MantleQuickJS.cpp) is a real ES module graph, so
	 * it is either `import ... from "..."` or a bare `import "...";`. This is intentionally a
	 * scan, not a parser -- good enough for "read statically" (#129); anything dynamically
	 * computed is, by construction, not statically readable.
	 */
	TArray<FString> CollectStaticRequires(const FString& Source, EMantleScriptCatalogLanguage Language)
	{
		TArray<FString> Out;

		if (Language == EMantleScriptCatalogLanguage::Luau || Language == EMantleScriptCatalogLanguage::Python)
		{
			static const FRegexPattern Pattern(TEXT("require\\s*\\(\\s*[\"']([^\"']*)[\"']\\s*\\)"));
			FRegexMatcher Matcher(Pattern, Source);
			while (Matcher.FindNext())
			{
				Out.Add(Matcher.GetCaptureGroup(1));
			}
		}
		else if (Language == EMantleScriptCatalogLanguage::JavaScript || Language == EMantleScriptCatalogLanguage::TypeScript)
		{
			static const FRegexPattern FromPattern(TEXT("\\bfrom\\s*[\"']([^\"']*)[\"']"));
			FRegexMatcher FromMatcher(FromPattern, Source);
			while (FromMatcher.FindNext())
			{
				Out.Add(FromMatcher.GetCaptureGroup(1));
			}

			static const FRegexPattern BarePattern(TEXT("\\bimport\\s*[\"']([^\"']*)[\"']"));
			FRegexMatcher BareMatcher(BarePattern, Source);
			while (BareMatcher.FindNext())
			{
				Out.Add(BareMatcher.GetCaptureGroup(1));
			}
		}

		return Out;
	}

	/**
	 * #549: UI/, beside Scripts/: every .rml and .rcss file Publish uploads, checked against the
	 * place format's rules (count, path, size, case-only duplicates) so Check refuses what Publish
	 * refuses. #556 item 5: the images there too (count, path, size, PNG or JPEG content), and
	 * image references in the documents that name no image there (a warning).
	 *
	 * #549 P6a: then each file's text, through the game's own scans (CheckUIDocumentContent, which
	 * Export applies too): what players' games refuse is an error, what only shows differently a warning.
	 */
	void CheckPlaceUIDocuments(UWorld* World, FMantleValidationResult& Result)
	{
		const FString UIFolder = FMantlePlaceExporter::GetUIFolder(World);
		if (UIFolder.IsEmpty())
		{
			return;
		}
		TArray<FMantleUIDocumentFile> Files;
		TArray<FMantleUIImageFile> Images;
		FMantlePlaceExporter::CollectUIDocumentFiles(UIFolder, Files, Images);
		for (const FMantleUIDocumentProblem& Problem : FMantlePlaceExporter::CheckUIDocumentFiles(Files))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(), Problem.Problem, Problem.Remedy });
		}
		for (const FMantleUIDocumentProblem& Problem : FMantlePlaceExporter::CheckUIImageFiles(Images, Files))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(), Problem.Problem, Problem.Remedy });
		}
		for (const FMantleUIDocumentProblem& Reference : FMantlePlaceExporter::CheckUIImageReferences(Files, Images))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(), Reference.Problem, Reference.Remedy });
		}
		TArray<FMantleUIDocumentProblem> ContentWarnings;
		for (const FMantleUIDocumentProblem& Problem : FMantlePlaceExporter::CheckUIDocumentContent(Files, &ContentWarnings))
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, FString(), Problem.Problem, Problem.Remedy });
		}
		for (const FMantleUIDocumentProblem& Warning : ContentWarnings)
		{
			Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, FString(), Warning.Problem, Warning.Remedy });
		}
	}

	/**
	 * Scripts/, collected once per level rather than per actor -- unlike every other check in
	 * this file, a script definition is not tied to any specific entity.
	 */
	void CheckScripts(UWorld* World, const TArray<FMantleLocalScriptPackage>& Packages, const TArray<FString>& StoredPackages, FMantleValidationResult& Result)
	{
		const FString ScriptsFolder = FMantlePlaceExporter::GetScriptsFolder(World);
		if (ScriptsFolder.IsEmpty())
		{
			return;
		}

		TArray<FMantleScriptCatalogEntry> Entries;
		TArray<FMantleScriptCollectionIssue> Issues;
		FMantlePlaceExporter::CollectScriptFiles(ScriptsFolder, Entries, Issues);
		TArray<FMantleGraphScriptEntry> GraphEntries;
		TArray<FMantleParseError> GraphErrors;
		TArray<FString> GraphPaths;
		FMantlePlaceExporter::CollectGraphScripts(ScriptsFolder, GraphEntries, GraphErrors, GraphPaths);
		// A graph asset's .uasset and any generated .luau sibling are implementation details. The
		// freshly compiled graph definition is the only script the validator should reason about.
		FMantlePlaceExporter::FilterGraphGeneratedFiles(Entries, Issues, GraphPaths);

		for (const FMantleParseError& Error : GraphErrors)
		{
			FString DisplayPath = Error.Path;
			DisplayPath.RemoveFromStart(TEXT("/scripts/"));
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				FString(),
				FString::Printf(TEXT("Graph script %s: %s"), *DisplayPath, *Error.Message),
				TEXT("Open the graph and fix the highlighted node before publishing.") });
		}

		for (const FMantleScriptCollectionIssue& Issue : Issues)
		{
			// #549: a UI file under Scripts/ is still refused, with where it belongs.
			const FString Extension = FPaths::GetExtension(Issue.RelativePath);
			const bool bUIFile = Extension.Equals(TEXT("rml"), ESearchCase::IgnoreCase) || Extension.Equals(TEXT("rcss"), ESearchCase::IgnoreCase);
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				FString(),
				Issue.bLanguageUnknown
					? FString::Printf(TEXT("Scripts/%s has an extension Mantle cannot map to a script language."), *Issue.RelativePath)
					: FString::Printf(TEXT("Scripts/%s is not inside Server/, Client/ or Shared/ (case-exact)."), *Issue.RelativePath),
				Issue.bLanguageUnknown
					? (bUIFile
						? FString(TEXT("It is a UI file: move it to the UI/ folder beside Scripts/."))
						: FString(TEXT("Use .luau, .js, .ts or .py, or remove the file.")))
					: FString(TEXT("Rename the folder to match Server, Client or Shared exactly.")) });
		}

		// The backend's path and name rules, for each script Export writes (#393).
		for (const FMantleScriptCatalogEntry& Entry : Entries)
		{
			CheckScriptNaming(Entry.Path, Entry.Name, Result);
		}
		for (const FMantleGraphScriptEntry& Entry : GraphEntries)
		{
			CheckScriptNaming(Entry.Path, Entry.Name, Result);
		}

		// #394: a place records the lowest script API version its scripts use. A script the scan
		// can't follow makes Export record this editor's newest instead; say which one, and why.
		for (const FMantleScriptCatalogEntry& Entry : Entries)
		{
			const FMantleScriptApiNeed Need = FMantleScriptApiUsage::ForSource(Entry.Source, Entry.Language);
			if (!Need.bAnalyzed)
			{
				FMantleValidationIssue& Note = Result.Issues.AddDefaulted_GetRef();
				Note.Severity = EMantleIssueSeverity::Warning;
				FMantleScriptApiUsage::DescribeUnanalyzable(Entry.Path, Need, Note.Problem, Note.Remedy);
			}
		}

		// Resolve every require()/import this ticket can read statically (#129): a wrong-case
		// target is rejected naming the real spelling, and one that crosses sides (a client
		// script reaching into Server/, or vice versa) is rejected outright, because a
		// published place never sends a client the server's sources or the reverse.
		// #838: the level's script packages are mounted beside the place's scripts, as the runtime mounts them, so a place script's
		// require("@Name/Thing") finds a local package's Shared/Thing; one naming a stored package is accepted unseen.
		TArray<FMantleScriptCatalogEntry> ResolveEntries = Entries;
		for (const FMantleLocalScriptPackage& Package : Packages)
		{
			ResolveEntries.Append(Package.Entries);
		}
		TSet<FString> ReferencedPaths;
		for (const FMantleScriptCatalogEntry& Entry : Entries)
		{
			for (const FString& Request : CollectStaticRequires(Entry.Source, Entry.Language))
			{
				FString RequireError;
				const FMantleScriptCatalogEntry* Target = nullptr;
				if (FMantleScriptPackages::ResolveStaticRequire(ResolveEntries, Entry, Request, StoredPackages, Target, RequireError))
				{
					if (Target)
					{
						ReferencedPaths.Add(Target->Path);
					}
					continue;
				}
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					FString(),
					FString::Printf(TEXT("Scripts/%s: %s"), *Entry.Path, *RequireError),
					FString() });
			}
		}

		// A Shared/ file nothing requires is very likely dead or half-wired, but it costs
		// nothing to publish, so this is a warning rather than an error.
		for (const FMantleScriptCatalogEntry& Entry : Entries)
		{
			if (Entry.Side == EMantleSide::Both && !ReferencedPaths.Contains(Entry.Path))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Warning,
					FString(),
					FString::Printf(TEXT("Scripts/%s is a Shared module nothing requires."), *Entry.Path),
					TEXT("Delete it, or require it from a Server or Client script.") });
			}
		}
	}

	/** #838: the storage names a place script's require("@Name/...") may reach with no local package: entries that are, or may be, script packages. */
	TArray<FString> ValidatorStoredPackageNames(const AMantlePlaceSettingsActor* Settings)
	{
		TArray<FString> Names;
		if (Settings)
		{
			for (const FMantleStorageSetting& Entry : Settings->Storage)
			{
				if (Entry.Kind.IsEmpty() || Entry.Kind.Equals(FMantleStorage::KindScript, ESearchCase::CaseSensitive))
				{
					Names.Add(Entry.Name);
				}
			}
		}
		return Names;
	}

	/**
	 * #838: the level's script packages (Packages/, beside Scripts/) and its Script Points. A malformed package, a package whose name a
	 * storage entry of another kind holds, more storage than a place may have once the packages are stored, a point naming nothing it
	 * can run, a point past the cap, a parameter the package does not declare (a warning), and a require() inside a package that the
	 * runtime would refuse.
	 */
	void ValidatorCheckScriptPackages(UWorld* World, const TArray<FMantleLocalScriptPackage>& Packages, const TArray<FMantleScriptPackageProblem>& Problems,
		const TArray<const AMantleScriptPoint*>& Points, const TArray<FString>& StoredPackages, FMantleValidationResult& Result)
	{
		for (const FMantleScriptPackageProblem& Problem : Problems)
		{
			Result.Issues.Add(FMantleValidationIssue{
				Problem.bError ? EMantleIssueSeverity::Error : EMantleIssueSeverity::Warning, FString(), Problem.Problem, Problem.Remedy });
		}

		const AMantlePlaceSettingsActor* Settings = AMantlePlaceSettingsActor::Find(World);
		int32 NewEntries = 0;
		for (const FMantleLocalScriptPackage& Package : Packages)
		{
			const FMantleStorageSetting* Stored = Settings ? Settings->FindStorageEntry(Package.Name) : nullptr;
			if (!Stored)
			{
				++NewEntries;
			}
			else if (!Stored->Kind.IsEmpty() && !Stored->Kind.Equals(FMantleStorage::KindScript, ESearchCase::CaseSensitive))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					FString(),
					FString::Printf(TEXT("Packages/%s has the same name as the %s '%s' in Mantle Place Settings > Storage."), *Package.Name, *Stored->Kind, *Stored->Name),
					TEXT("Rename the package folder or the storage entry: publishing stores the package under its folder's name.") });
			}
		}
		const int32 StoredCount = Settings ? Settings->Storage.Num() : 0;
		if (NewEntries > 0 && StoredCount + NewEntries > FMantlePlaceLimits::MaxStorageEntries)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				FString(),
				FString::Printf(TEXT("This place would store %d library items once its %d new package(s) are stored; a place stores at most %d."),
					StoredCount + NewEntries, NewEntries, FMantlePlaceLimits::MaxStorageEntries),
				TEXT("Remove entries from Mantle Place Settings > Storage, or combine packages.") });
		}

		int32 Count = 0;
		for (const AMantleScriptPoint* Point : Points)
		{
			if (++Count == FMantlePlaceLimits::MaxScriptPoints + 1)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(Point),
					FString::Printf(TEXT("is Script Point %d; a place has at most %d."), Count, FMantlePlaceLimits::MaxScriptPoints),
					TEXT("Remove some Script Points: a package's scripts can loop over fewer anchors.") });
			}
			FMantleScriptPointProps Props;
			FString Problem;
			if (!Point->ReadProps(Props, Problem))
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Point), Problem, TEXT("Change it in the point's Details panel.") });
				continue;
			}
			const FString& Name = Props.StorageItem;
			const FMantleLocalScriptPackage* Local = Packages.FindByPredicate([&Name](const FMantleLocalScriptPackage& Package)
			{
				return Package.Name.Equals(Name, ESearchCase::CaseSensitive);
			});
			const FMantleStorageSetting* Stored = Settings ? Settings->FindStorageEntry(Name) : nullptr;
			if (!Local && !Stored)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(Point),
					FString::Printf(TEXT("names the script package '%s', which neither Mantle Place Settings > Storage nor the level's Packages/ folder has."), *Name),
					TEXT("Add the package with Tools > Mantle > Library (Add to storage), or pick one in the point's Storage Item.") });
				continue;
			}
			if (!Local && !Stored->Kind.IsEmpty() && !Stored->Kind.Equals(FMantleStorage::KindScript, ESearchCase::CaseSensitive))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(Point),
					FString::Printf(TEXT("names storage '%s', which is a %s, not a script package."), *Name, *Stored->Kind),
					TEXT("Pick a script package in the point's Storage Item.") });
				continue;
			}
			if (!Local && Stored->Kind.IsEmpty())
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Warning,
					LabelOf(Point),
					FString::Printf(TEXT("names storage '%s', which was typed in by hand, so this editor does not know it is a script package. Mantle checks that when you publish."), *Name),
					TEXT("Add the package again from Tools > Mantle > Library to record what it is, or leave it.") });
			}
			// #838 stage 6: the point's parameters against the package's declarations (an unknown one, a value that does not fit its
			// type, range or options, a required one left out), when they are known: the export refuses the same.
			FMantleScriptPackageManifest Manifest;
			if (FMantleScriptPackages::KnownManifest(Name, Packages, Stored ? Stored->Manifest : FString(), Manifest))
			{
				TMap<FString, FString> Values;
				for (const FMantleScriptPointParameter& Parameter : Props.Parameters)
				{
					Values.Add(Parameter.Name, Parameter.Value);
				}
				for (const FMantleScriptOptionIssue& Issue : FMantleScriptPackages::CheckOptionValues(Name, Manifest.Parameters, Values, TEXT("parameter")))
				{
					Result.Issues.Add(FMantleValidationIssue{
						EMantleIssueSeverity::Error,
						LabelOf(Point),
						Issue.Message,
						Issue.Problem == EMantleScriptOptionProblem::Unknown
							? FString(TEXT("Check the spelling against the parameters the point's Details panel lists, or remove it."))
							: FString(TEXT("Set it in the point's Details panel.")) });
				}
			}
		}

		// #838 stage 6: each storage entry's settings against its package's declarations, as the export and the backend check them.
		if (Settings)
		{
			for (const FMantleStorageSetting& Entry : Settings->Storage)
			{
				const FString& EntryName = Entry.Name;
				const bool bLocal = Packages.ContainsByPredicate([&EntryName](const FMantleLocalScriptPackage& Package)
				{
					return Package.Name.Equals(EntryName, ESearchCase::CaseSensitive);
				});
				if (!bLocal && !Entry.Kind.IsEmpty() && !Entry.Kind.Equals(FMantleStorage::KindScript, ESearchCase::CaseSensitive))
				{
					if (Entry.Settings.Num() > 0)
					{
						Result.Issues.Add(FMantleValidationIssue{
							EMantleIssueSeverity::Error,
							LabelOf(Settings),
							FString::Printf(TEXT("%s is a %s, and only a script package takes settings."), *Entry.Name, *Entry.Kind),
							TEXT("Remove its settings in Mantle Place Settings > Storage.") });
					}
					continue;
				}
				FMantleScriptPackageManifest Manifest;
				if (!FMantleScriptPackages::KnownManifest(Entry.Name, Packages, Entry.Manifest, Manifest))
				{
					continue;
				}
				for (const FMantleScriptOptionIssue& Issue : FMantleScriptPackages::CheckOptionValues(Entry.Name, Manifest.Settings, Entry.Settings, TEXT("setting")))
				{
					Result.Issues.Add(FMantleValidationIssue{
						EMantleIssueSeverity::Error,
						LabelOf(Settings),
						Issue.Message,
						Issue.Problem == EMantleScriptOptionProblem::Unknown
							? FString::Printf(TEXT("Remove it from %s's settings in Mantle Place Settings > Storage."), *Entry.Name)
							: FString::Printf(TEXT("Set it on %s's row in Mantle Place Settings > Storage."), *Entry.Name) });
				}
			}
		}
		// A package folder not stored yet is stored with no settings on its first publish.
		for (const FMantleLocalScriptPackage& Package : Packages)
		{
			if (!Package.bHasManifest || (Settings && Settings->FindStorageEntry(Package.Name)))
			{
				continue;
			}
			for (const FMantleScriptOptionIssue& Issue : FMantleScriptPackages::CheckOptionValues(Package.Name, Package.Manifest.Settings, TMap<FString, FString>(), TEXT("setting")))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					FString(),
					Issue.Message,
					FString::Printf(TEXT("Packages/%s is stored with no settings when the place first publishes it: give that setting a default in its package.json."), *Package.Name) });
			}
		}

		// #134: what each package depends on must be in the place (a cycle is only a warning: requires are lazy).
		for (const FMantleScriptDependencyIssue& Issue : FMantleScriptPackages::CheckPlaceDependencies(Packages, Settings ? Settings->Storage : TArray<FMantleStorageSetting>()))
		{
			Result.Issues.Add(FMantleValidationIssue{
				Issue.Problem == EMantleScriptDependencyProblem::Cycle ? EMantleIssueSeverity::Warning : EMantleIssueSeverity::Error,
				FString(), Issue.Message, Issue.Remedy });
		}

		// require() inside each package, by the runtime's rules (a package reaches only its own files and its dependencies' Shared modules).
		TArray<FMantleScriptCatalogEntry> Entries;
		{
			TArray<FMantleScriptCollectionIssue> Ignored;
			FMantlePlaceExporter::CollectScriptFiles(FMantlePlaceExporter::GetScriptsFolder(World), Entries, Ignored);
		}
		for (const FMantleLocalScriptPackage& Package : Packages)
		{
			Entries.Append(Package.Entries);
		}
		for (const FMantleLocalScriptPackage& Package : Packages)
		{
			const FString OwnAlias = FString::Printf(TEXT("@%s/"), *Package.Name);
			for (const FMantleScriptCatalogEntry& Entry : Package.Entries)
			{
				for (const FString& Request : CollectStaticRequires(Entry.Source, Entry.Language))
				{
					if (Request.StartsWith(OwnAlias, ESearchCase::CaseSensitive))
					{
						Result.Issues.Add(FMantleValidationIssue{
							EMantleIssueSeverity::Warning,
							FString(),
							FString::Printf(TEXT("%s requires \"%s\": that works only in a place that stores the package under the name %s."), *Entry.Path, *Request, *Package.Name),
							FString::Printf(TEXT("Use a bare name for the package's own modules, like require(\"%s\")."), *Request.RightChop(OwnAlias.Len())) });
					}
					const FMantleScriptCatalogEntry* Target = nullptr;
					FString RequireError;
					if (!FMantleScriptPackages::ResolveStaticRequire(Entries, Entry, Request, StoredPackages, Target, RequireError))
					{
						Result.Issues.Add(FMantleValidationIssue{
							EMantleIssueSeverity::Error,
							FString(),
							FString::Printf(TEXT("%s: %s"), *Entry.Path, *RequireError),
							FString() });
					}
				}
			}
		}
	}
}

bool FMantlePlaceValidator::DescribeNoRenderer(int32 UploadedMaterials, FMantleValidationIssue& OutIssue)
{
	if (UploadedMaterials <= 0)
	{
		return false;
	}
	OutIssue.Severity = EMantleIssueSeverity::Warning;
	OutIssue.Actor.Reset();
	OutIssue.Problem = FString::Printf(
		TEXT("This editor has no renderer (it is running without a window or graphics), so publishing from it can't bake the textures of the %d material%s this level uploads: %s publish%s with plain colors and values only, without %s textures."),
		UploadedMaterials, UploadedMaterials == 1 ? TEXT("") : TEXT("s"), UploadedMaterials == 1 ? TEXT("it") : TEXT("they"),
		UploadedMaterials == 1 ? TEXT("es") : TEXT(""), UploadedMaterials == 1 ? TEXT("its") : TEXT("their"));
	OutIssue.Remedy = TEXT("Publish from the editor with a window open to get the textures.");
	return true;
}

void FMantlePlaceValidator::CheckRevisionNotes(const FString& Notes, FMantleValidationResult& Result)
{
	const int32 Length = FMantlePlaceParser::CodePointLength(Notes);
	if (Length > FMantlePlaceLimits::MaxRevisionNotesLength)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			FString(),
			FString::Printf(TEXT("The revision notes are %d characters long; Mantle keeps notes of at most %d."),
				Length, FMantlePlaceLimits::MaxRevisionNotesLength),
			FString::Printf(TEXT("Shorten the notes to %d characters or fewer and publish again."), FMantlePlaceLimits::MaxRevisionNotesLength) });
	}
}

void FMantlePlaceValidator::CheckPlaceName(const FString& Name, FMantleValidationResult& Result)
{
	const int32 Length = FMantlePlaceParser::CodePointLength(Name);
	if (Length > FMantlePlaceLimits::MaxPlaceNameLength)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			FString(),
			FString::Printf(TEXT("The level's name is %d characters long; Mantle names a place after its level, and place names are at most %d."),
				Length, FMantlePlaceLimits::MaxPlaceNameLength),
			FString::Printf(TEXT("Rename the level to %d characters or fewer."), FMantlePlaceLimits::MaxPlaceNameLength) });
	}
}

FMantleValidationResult FMantlePlaceValidator::Validate(UWorld* World)
{
	FMantleValidationResult Result;

	if (!World)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			FString(),
			TEXT("There is no level to publish."),
			TEXT("Open a level first.") });
		return Result;
	}

	// #450: the loop below only sees loaded actors; a World Partition level with unloaded cells is refused.
	FMantlePlaceWorldPartition::CheckLevel(World, Result.Issues);
	// #167: the creator's own map picture, when they chose one: readable, and its shape against the map's.
	FMantleMinimap::Check(World, Result.Issues);

	int32 PlayerStarts = 0;
	int32 Publishable = 0;
	int32 PhysicsObjects = 0;
	FMantleCrowdBudget CrowdBudget;
	int32 VehicleSpawns = 0;
	int32 WeaponSpawns = 0;
	int32 Effects = 0;
	int64 ScatterInstances = 0;
	int64 CollidingScatterInstances = 0;
	int32 PublishedLandscapes = -1;
	int32 Constraints = 0;
	int32 ReflectionProbes = 0;
	int32 Texts = 0;
	int32 VoxelWorlds = 0;
	int32 VoxelWorldsOfLook[2] = { 0, 0 };
	bool bWarnedSun = false;
	// Sounds that set what the place file can't carry (support list row 126), one line each, said once after the loop.
	TArray<FString> MixedSounds;
	TArray<const AActor*> DirectionalLights;
	TArray<FVector> SpawnPoints;
	// #838: checked after the loop, once the level's packages and storage are known.
	TArray<const AMantleScriptPoint*> ScriptPoints;

	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}

		if (FMantlePlaceExporter::IsProvidedByMantle(Actor))
		{
			// Named explicitly rather than falling silently into the IsEngineInfrastructure
			// skip below — a level built from UE's Default template carries these, and a
			// creator running "Check this place" should see why their settings on them will
			// not be published, not nothing at all.
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				FMantleSkyMesh::IsSkyMeshActor(Actor) ? FMantleSkyMesh::StandaloneDetail()
					: FString(TEXT("Mantle provides the sky; this actor's settings are not published.")),
				FString() });
			continue;
		}

		// Parts that can't publish as they are (#486): PCG left ungenerated or set to generate at
		// runtime, PCG-spawned actors Mantle can't express, unsaved dynamic meshes.
		// Errors, with the fix, for every actor, infrastructure included (a PCG volume is a brush).
		TArray<FMantleUnpublishedPart> Parts;
		FMantlePlaceExporter::DescribeUnpublishedParts(Actor, Parts);
		for (const FMantleUnpublishedPart& Part : Parts)
		{
			Result.Issues.Add(FMantleValidationIssue{
				Part.bBlocksPublish ? EMantleIssueSeverity::Error : EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				Part.What,
				Part.Remedy });
		}

		// Placed on purpose but not publishable: named with a remedy rather than falling into
		// the silent infrastructure skip below (#264). A warning, not an error: the rest of the
		// place still publishes, without these.
		FString UnpublishedWhat;
		FString UnpublishedRemedy;
		if (FMantlePlaceExporter::DescribeUnpublishedContent(Actor, UnpublishedWhat, UnpublishedRemedy))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				UnpublishedWhat,
				UnpublishedRemedy });
			continue;
		}

		if (FMantlePlaceExporter::IsEngineInfrastructure(Actor))
		{
			continue;
		}

		EMantleEntityType Type;
		if (!FMantlePlaceExporter::ClassifyActor(Actor, Type))
		{
			// Only instanced meshes, which publish on their own (#467), checked after this loop; or
			// already named above with its specific reason (#486).
			if (FMantlePlaceExporter::IsInstanceHost(Actor) || Parts.Num() > 0)
			{
				continue;
			}
			// (A Post Process Volume never gets here: DescribeUnpublishedContent warns about it above, #628.)
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(Actor),
				FString::Printf(
					TEXT("is a %s, which Mantle cannot publish."),
					*Actor->GetClass()->GetName()),
				FString::Printf(TEXT("Remove it or replace it. %s"), SupportedTypeList()) });
			continue;
		}

		++Publishable;
		// F18: a capsule trigger publishes as a box (or a sphere) around it; say so, since it fires a little earlier at the corners.
		if (Type == EMantleEntityType::TriggerVolume && FMantleTriggerShapeExport::IsCapsule(Actor->GetRootComponent()))
		{
			const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Actor->GetRootComponent());
			EMantleTriggerShape Shape = EMantleTriggerShape::Box;
			FVector Extent = FVector::OneVector;
			FMantleTriggerShapeExport::ReadCapsule(Capsule, Shape, Extent);
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Warning,
				LabelOf(Actor),
				Shape == EMantleTriggerShape::Sphere
					? TEXT("is a capsule trigger, which publishes as a sphere around it, so it fires a little earlier at the edges.")
					: TEXT("is a capsule trigger, which publishes as a box around it, so it fires a little earlier at the corners."),
				TEXT("Nothing to change. To choose the shape yourself, use a Trigger Box or a Trigger Sphere.") });
		}
		// F18: a Trigger Volume that is not a box publishes as the box around its bounds.
		if (Type == EMantleEntityType::TriggerVolume && FMantleTriggerShapeExport::IsTriggerBrush(Actor))
		{
			FVector BrushCenter;
			FVector BrushExtent;
			bool bApproximated = false;
			if (FMantleTriggerShapeExport::ReadBoxBrush(Actor, BrushCenter, BrushExtent, &bApproximated) && bApproximated)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Warning,
					LabelOf(Actor),
					TEXT("is a Trigger Volume that is not a box, which publishes as a box trigger around its bounds, so it fires a little earlier at the corners."),
					TEXT("Nothing to change. To choose the shape yourself, use a Trigger Box or a Trigger Sphere.") });
			}
		}
		PlayerStarts += (Type == EMantleEntityType::PlayerStart) ? 1 : 0;
		if (Type == EMantleEntityType::PlayerStart)
		{
			SpawnPoints.Add(Actor->GetActorLocation());
		}
		else if (Type == EMantleEntityType::DirectionalLight)
		{
			DirectionalLights.Add(Actor);
		}

		// #445: the place's first directional light (in the exporter's actor order) becomes the
		// sun of the day/night cycle, which sets its angle, and is published at the game's own brightness and color. Other directional lights are left out.
		if (Type == EMantleEntityType::DirectionalLight && !bWarnedSun)
		{
			bWarnedSun = true;
			// The exporter keeps the pitch as a stopped clock only when (FMantleEnvironmentExport MapSun) the light is not attached to
			// another exported actor, the settings set no Clock Time or Time Scale, the sun is at least 1 degree up
			// (FMantleEnvironmentExport::SolveSunClock) and the target client reads the environment settings.
			const AMantlePlaceSettingsActor* SunSettings = AMantlePlaceSettingsActor::Find(World);
			const FMantleEnvironmentSettings SunEnvironment = SunSettings ? SunSettings->MakeEnvironmentSettings() : FMantleEnvironmentSettings();
			FMantleSunClock SunClock;
			const bool bClockSet = SunEnvironment.ClockTime.IsSet() || SunEnvironment.TimeScale.IsSet();
			// The exporter only counts a parent it exports itself; this approximates that with ClassifyActor and IsEngineInfrastructure.
			const AActor* SunParent = Actor->GetAttachParentActor();
			EMantleEntityType ParentType;
			const bool bAttached = SunParent && !FMantlePlaceExporter::IsEngineInfrastructure(SunParent)
				&& FMantlePlaceExporter::ClassifyActor(SunParent, ParentType);
			const bool bSolved = FMantleEnvironmentExport::SolveSunClock(-Actor->GetActorForwardVector(), Actor->GetActorRotation().Yaw, SunClock);
			const bool bClientReads = FMantleTargetFeatures::Current().Reads(MantleClientFeatures::EnvironmentDefaults);
			const bool bPitchKept = !bClockSet && !bAttached && bSolved && bClientReads;
			if (!bPitchKept)
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Warning,
					LabelOf(Actor),
					bClockSet ? FString(TEXT("Mantle Place Settings sets the clock, so this light's pitch is not kept."))
						: bAttached ? TEXT("This light is attached to another actor, so its pitch is not kept.")
						: !bSolved ? TEXT("This sun is at or below the horizon, so its pitch is not kept.")
						: FString::Printf(TEXT("This light's pitch is not kept: %s."), FMantleTargetFeatures::NeedsNewerClient),
					TEXT("Its heading (yaw) is kept; Mantle's sky clock sets its angle, and its brightness and color are the game's own (set Sun Brightness in Mantle Place Settings to change it). "
						"To keep the pitch, leave Clock Time and Time Scale unset, keep the light unattached and at least 1 degree above the horizon, "
						"and target a Mantle client that reads environment settings.") });
			}
		}

		CheckComponents(Actor, Type, Result);
		CheckAssetsAndTextures(Actor, Type, Result);
		CheckSound(Actor, Type, Result);
		if (Type == EMantleEntityType::SoundEmitter)
		{
			const FString Mixing = DescribeUnpublishedSoundMixing(Actor);
			if (!Mixing.IsEmpty())
			{
				MixedSounds.Add(FString::Printf(TEXT("'%s' (%s)"), *LabelOf(Actor), *Mixing));
			}
		}
		ValidatorCheckSkeletalMesh(Actor, Type, Result);
		CheckDecal(Actor, Type, Result);
		CheckCrowdSpawner(Actor, Type, Result);
		CheckVehicleSpawn(Actor, Type, VehicleSpawns, Result);
		CheckWeaponSpawn(Actor, Type, WeaponSpawns, Result);
		CheckItemSpawn(Actor, Type, Result);
		if (const AMantleScriptPoint* ScriptPoint = Type == EMantleEntityType::ScriptPoint ? Cast<AMantleScriptPoint>(Actor) : nullptr)
		{
			ScriptPoints.Add(ScriptPoint);
		}
		CheckEffect(Actor, Type, Effects, Result);
		ValidatorCheckScatter(Actor, Type, ScatterInstances, CollidingScatterInstances, PublishedLandscapes, Result);
		CheckConstraint(Actor, Type, Constraints, Result);
		// #168: a block world, held to what the place format takes, and at most one world of each look in the place.
		if (const AMantleVoxelWorldActor* Voxel = Type == EMantleEntityType::VoxelWorld ? Cast<AMantleVoxelWorldActor>(Actor) : nullptr)
		{
			for (const FMantleVoxelWorldProblem& Problem : Voxel->DescribeProblems())
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), Problem.What, Problem.Remedy });
			}
			const FString LargestSource = Voxel->DescribeLargestSource();
			if (!LargestSource.IsEmpty())
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Warning, LabelOf(Actor), LargestSource,
					FString::Printf(TEXT("Undo the Voxelize, leave '%s' out of the selection, then Voxelize again."), *Voxel->LargestSource) });
			}
			const bool bSmoothWorld = Voxel->Look == EMantleVoxelWorldLook::Smooth;
			const FString CountProblem = FMantlePlaceExporter::DescribeVoxelWorldCount(++VoxelWorlds, ++VoxelWorldsOfLook[bSmoothWorld ? 1 : 0], bSmoothWorld);
			if (!CountProblem.IsEmpty())
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor), CountProblem, FString() });
			}
			if (!FMantleTargetFeatures::Current().Reads(MantleClientFeatures::VoxelWorld))
			{
				Result.Issues.Add(FMantleValidationIssue{ EMantleIssueSeverity::Error, LabelOf(Actor),
					FString::Printf(TEXT("is a block world, which this Mantle client can't load: %s."), FMantleTargetFeatures::NeedsNewerClient), FString() });
			}
		}
		FMantleReflectionProbeExport::Check(Actor, Type, ReflectionProbes, Result);
		FMantleTextExport::Check(Actor, Type, Texts, Result);
		FMantleWaterBodyExport::Check(Actor, Type, Result);
		if (const AMantleCrowdSpawner* Spawner = Type == EMantleEntityType::CrowdSpawner ? Cast<AMantleCrowdSpawner>(Actor) : nullptr)
		{
			// The per-place totals, counted in the exporter's order so the same spawner is named.
			FString SpawnerProblem;
			FString NpcProblem;
			CrowdBudget.Add(Spawner->Count, SpawnerProblem, NpcProblem);
			for (const FString* Problem : { &SpawnerProblem, &NpcProblem })
			{
				if (!Problem->IsEmpty())
				{
					Result.Issues.Add(FMantleValidationIssue{
						EMantleIssueSeverity::Error,
						LabelOf(Actor),
						*Problem,
						FString() });
				}
			}
		}
		CheckPublishedSizeLimits(Actor, Type, Result);
		CheckPublishedRanges(Actor, Type, Result);
		CheckDroppedBehaviorForCheck(Actor, Result);
		CheckLightExtrasForCheck(Actor, Result);
		PhysicsObjects += CheckPhysicsForCheck(Actor, Type, Result) ? 1 : 0;
	}

	CheckSoundMixingForCheck(MixedSounds, Result);

	CheckDirectionalLightRanges(World, DirectionalLights, SpawnPoints, Result);

	// GhzGarage/MantleCore#142: Mantle Seats, on any prop (an unpublished prop included, which the loop above may have skipped).
	FMantleSeatExport::Check(World, Result);

	// #456: every physics entity is simulated on the server and replicated to the players near it. Past
	// the hard cap the place is refused (the parser and backend refuse it too); past the soft one,
	// the creator hears about the cost before players feel it.
	if (PhysicsObjects > FMantlePlaceLimits::MaxPhysicsObjectsPerPlace)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			FString(),
			FString::Printf(TEXT("This level has %d actors that simulate physics; a place holds at most %d."),
				PhysicsObjects, FMantlePlaceLimits::MaxPhysicsObjectsPerPlace),
			TEXT("Turn Simulate Physics off on the ones that don't need to move.") });
	}
	else if (PhysicsObjects > FMantlePlaceLimits::WarnPhysicsObjectsPerPlace)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Warning,
			FString(),
			FString::Printf(TEXT("This level has %d actors that simulate physics. Past %d, the server's physics and the network traffic of players near them grow noticeably."),
				PhysicsObjects, FMantlePlaceLimits::WarnPhysicsObjectsPerPlace),
			TEXT("Keep Simulate Physics for the objects players actually push around.") });
	}

	// #528: every joint is simulated on the server. Past the hard cap CheckConstraint refuses the place;
	// past the soft one, the creator hears about it first.
	if (Constraints > FMantlePlaceLimits::WarnConstraintsPerPlace && Constraints <= FMantlePlaceLimits::MaxConstraintsPerPlace)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Warning,
			FString(),
			FString::Printf(TEXT("This level has %d physics constraints. Past %d, the server's physics grows noticeably; a place holds at most %d."),
				Constraints, FMantlePlaceLimits::WarnConstraintsPerPlace, FMantlePlaceLimits::MaxConstraintsPerPlace),
			TEXT("Keep constraints for the objects players actually move: weld a heap of parts into fewer objects instead.") });
	}

	CheckLevelBlueprintForCheck(World, Result);

	// Instanced meshes (#467): every instance source Export writes, wherever it sits (foliage, PCG
	// output, instanced components on any actor), through the exporter's own checks. The per-place instance cap is not checked
	// here: it applies to the root place file after cell planning, which the exporter checks.
	{
		for (const UInstancedStaticMeshComponent* Component : FMantlePlaceExporter::CollectInstanceSources(World))
		{
			++Publishable;
			TArray<FMantleUnpublishedPart> Parts;
			FMantlePlaceExporter::CheckInstanceSource(Component, Parts);
			for (const FMantleUnpublishedPart& Part : Parts)
			{
				Result.Issues.Add(FMantleValidationIssue{
					Part.bBlocksPublish ? EMantleIssueSeverity::Error : EMantleIssueSeverity::Warning,
					LabelOf(Component->GetOwner()),
					Part.What,
					Part.Remedy });
			}
		}

		// The ones Export leaves out whole, in one warning with the count.
		FMantleValidationIssue LeftOut;
		if (FMantlePlaceExporter::DescribeInstanceLosses(FMantlePlaceExporter::CollectInstanceLosses(World), LeftOut.Problem, LeftOut.Remedy))
		{
			LeftOut.Severity = EMantleIssueSeverity::Warning;
			Result.Issues.Add(MoveTemp(LeftOut));
		}
	}

	// Spline meshes (#628), which Export bakes into static meshes: whatever can't be baked is an error with
	// its fix. The baked meshes themselves are held to the mesh limits with the level's other uploads, below.
	{
		const FMantleSplineBakeResult Bake = FMantleSplineMeshBake::Bake(World, FMantlePlaceAssetLimits::FromContract());
		Publishable += Bake.Meshes.Num();
		for (const FMantleSplineBakeProblem& Problem : Bake.Problems)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Problem.OwnerLabel,
				Problem.What,
				Problem.Remedy });
		}
	}

	// Cables (FMantleCableBake), which Export bakes into static meshes the same way: whatever can't be baked is an error with its fix.
	{
		const FMantleSplineBakeResult Bake = FMantleCableBake::Bake(World, FMantlePlaceAssetLimits::FromContract());
		Publishable += Bake.Meshes.Num();
		for (const FMantleSplineBakeProblem& Problem : Bake.Problems)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Problem.OwnerLabel,
				Problem.What,
				Problem.Remedy });
		}
	}

	// BSP geometry (FMantleBrushBake), baked into static meshes the same way: whatever can't be baked is an error with its fix.
	{
		FMantleSplineBakeResult Bake = FMantleBrushBake::Bake(World, FMantlePlaceAssetLimits::FromContract());
		// And the Blocking Volumes that are not boxes (F17b), baked into hidden collision.
		const FMantleSplineBakeResult Volumes = FMantleBrushBake::BakeVolumes(World, FMantlePlaceAssetLimits::FromContract());
		Bake.Meshes.Append(Volumes.Meshes);
		Bake.Problems.Append(Volumes.Problems);
		Publishable += Bake.Meshes.Num();
		for (const FMantleSplineBakeProblem& Problem : Bake.Problems)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				Problem.OwnerLabel,
				Problem.What,
				Problem.Remedy });
		}
	}

	// The landscapes (#466), which Export writes as Terrains, held to the same rules: as many as the place's
	// limits hold, each one readable, its painted layers given looks.
	{
		Publishable += FMantleTerrainExport::TerrainLandscapes(World).Num();
		FMantleTerrainExport::CheckLevel(World, Result.Issues);
	}

	// Publish names the place after the level (FMantleLevelPublishSource), and the API refuses a
	// name past the schema's limit when it creates the place (#393).
	CheckPlaceName(World->GetName(), Result);

	// Meshes and materials from the creator's project (a Fab pack): limits as errors, and every
	// loss flattening a material brings as a warning, each asset once however many actors use it.
	FMantlePlaceAssets::CheckLevel(World, Result.Issues);

	// Meshes with a wrong size saved in them, which publish with their points' size instead.
	FMantleMeshBounds::CheckLevel(World, Result.Issues);

	// Support list row W4: a process without a renderer (a headless editor) can't bake a material's textures, so every material this
	// level uploads would publish without them. Said once, first in the list, rather than once per material while publishing.
	// (The converter's own test is FMantleGltfMaterialFlattener::CanBakeTextures; gathering is only worth doing where it says no.)
	if (!(FApp::CanEverRender() && !GUsingNullRHI))
	{
		FMantleValidationIssue NoRenderer;
		if (FMantlePlaceValidator::DescribeNoRenderer(FMantlePlaceDependencies::Gather(World).Materials.Num(), NoRenderer))
		{
			Result.Issues.Insert(MoveTemp(NoRenderer), 0);
		}
	}

	// The Script Assets (Mantle Place Settings): CheckLevel above gathered them with the level's own
	// uploads, so their mesh limits, material losses and share of the sound budget are checked there.
	// What else can refuse one, Export refuses with the same words.
	if (const AMantlePlaceSettingsActor* PlaceSettings = AMantlePlaceSettingsActor::Find(World))
	{
		const FMantlePlaceAssetLimits Limits = FMantlePlaceAssetLimits::FromContract();
		for (const FMantleScriptAsset& Asset : FMantlePlaceAssets::ScriptAssets(World))
		{
			FString Problem;
			FString Remedy;
			if (!FMantlePlaceAssets::CheckScriptAsset(Asset, Limits, Problem, Remedy))
			{
				Result.Issues.Add(FMantleValidationIssue{
					EMantleIssueSeverity::Error,
					LabelOf(PlaceSettings),
					FString::Printf(TEXT("has Script asset '%s', which %s."), *Asset.Path.ToString(), *Problem),
					Remedy });
			}
		}
	}

	// #838: the level's script packages, read once for the place scripts' requires and their own checks.
	TArray<FMantleLocalScriptPackage> LocalPackages;
	TArray<FMantleScriptPackageProblem> PackageProblems;
	FMantleScriptPackages::Collect(FMantleScriptPackages::GetPackagesFolder(World), LocalPackages, PackageProblems);
	const TArray<FString> StoredPackages = ValidatorStoredPackageNames(AMantlePlaceSettingsActor::Find(World));
	CheckScripts(World, LocalPackages, StoredPackages, Result);
	ValidatorCheckScriptPackages(World, LocalPackages, PackageProblems, ScriptPoints, StoredPackages, Result);
	CheckPlaceUIDocuments(World, Result);

	// #614 stage 4: the storage entries in Mantle Place Settings, by the schema's rules (the parser's and the
	// exporter's): the most entries, unique letter-first names, itm_u item ids, versions from 1; and at most
	// MaxStoredItems of them vehicles, weapons and wheels, where the kind is known.
	if (const AMantlePlaceSettingsActor* PlaceSettings = AMantlePlaceSettingsActor::Find(World))
	{
		TArray<FMantleStorageEntry> StorageEntries;
		AMantlePlaceSettingsActor::ApplyStorageTo(World, StorageEntries);
		for (const FMantleStorageProblem& Problem : FMantleStorage::CheckEntries(StorageEntries))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(PlaceSettings),
				FString::Printf(TEXT("has a storage problem at %s: %s."), *Problem.Path, *Problem.Message),
				TEXT("Fix it under Storage in Mantle Place Settings.") });
		}
		const int32 Counted = FMantleLibraryStorage::CountStoredItems(PlaceSettings->Storage);
		if (Counted > FMantlePlaceLimits::MaxStoredItems)
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(PlaceSettings),
				FString::Printf(TEXT("stores %d vehicles, weapons and wheels; a place stores at most %d."), Counted, FMantlePlaceLimits::MaxStoredItems),
				TEXT("Remove some under Storage in Mantle Place Settings. Script packages do not count.") });
		}
		// mantle#296: the avatar items, at most 1,000; a place over that cannot publish, so it is named here first.
		TArray<FMantleAvatarStorageEntry> AvatarEntries;
		AMantlePlaceSettingsActor::ApplyAvatarStorageTo(World, AvatarEntries);
		for (const FMantleStorageProblem& Problem : FMantleStorage::CheckAvatarEntries(AvatarEntries))
		{
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(PlaceSettings),
				FString::Printf(TEXT("has an avatar storage problem at %s: %s."), *Problem.Path, *Problem.Message),
				AvatarEntries.Num() > FMantlePlaceLimits::MaxAvatarStorageEntries
					? FString::Printf(TEXT("A place stores at most %d avatar items. Remove some under Avatar Storage in Mantle Place Settings."), FMantlePlaceLimits::MaxAvatarStorageEntries)
					: FString(TEXT("Fix it under Avatar Storage in Mantle Place Settings.")) });
		}
	}

	// #320: restricting a place to some platforms but selecting none. The exporter refuses it
	// too; here it is named with the remedy before a publish is attempted.
	if (const AMantlePlaceSettingsActor* PlaceSettings = AMantlePlaceSettingsActor::Find(World);
		PlaceSettings && PlaceSettings->HasNoPlatformSelected())
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			LabelOf(PlaceSettings),
			TEXT("limits the place to some platforms but selects none."),
			TEXT("Select at least one platform, or turn All Platforms back on.") });
	}

	// A gravity the place file does not take.
	if (const AMantlePlaceSettingsActor* PlaceSettings = AMantlePlaceSettingsActor::Find(World);
		PlaceSettings && !(FMath::Abs(PlaceSettings->Gravity) <= FMantlePlaceLimits::MaxSettingsGravity))
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			LabelOf(PlaceSettings),
			FString::Printf(TEXT("has a Gravity of %g; Mantle publishes a gravity from -%g to %g cm/s^2."),
				PlaceSettings->Gravity, FMantlePlaceLimits::MaxSettingsGravity, FMantlePlaceLimits::MaxSettingsGravity),
			TEXT("Set Gravity within that range. Earth's is 980.") });
	}

	// #232, #229: play style options every reader would refuse. The exporter refuses them too; here they are named before a publish.
	if (const AMantlePlaceSettingsActor* PlaceSettings = AMantlePlaceSettingsActor::Find(World))
	{
		const FString PlayStyleError = PlaceSettings->PlayStyleError();
		if (!PlayStyleError.IsEmpty())
		{
			const bool bSideScroll = PlaceSettings->PlayStyle == EMantlePlacePlayStyle::SideScroll;
			Result.Issues.Add(FMantleValidationIssue{
				EMantleIssueSeverity::Error,
				LabelOf(PlaceSettings),
				FString::Printf(TEXT("has %s that cannot be published: %s."), bSideScroll ? TEXT("Side-Scroll Options") : TEXT("Top-Down Options"), *PlayStyleError),
				bSideScroll
					? TEXT("Give the Path 2 to 64 points with every line at least 50 cm long, and keep Bounds within the Path's length (Bounds needs a Path).")
					: TEXT("Keep Distance between Min Distance and Max Distance in Play Style's Top-Down Options.") });
		}
	}

	if (Publishable == 0)
	{
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Error,
			FString(),
			TEXT("This level is empty."),
			TEXT("Add something before publishing.") });
	}
	else if (PlayerStarts == 0)
	{
		// Not fatal, but almost never intended. Every place is built into /Engine/Maps/Entry,
		// whose own PlayerStart sits about 2 m above the origin. With none in the place,
		// AMantleGameMode::PlaceStarts falls back to that one, for joining and respawning
		// alike (#265).
		Result.Issues.Add(FMantleValidationIssue{
			EMantleIssueSeverity::Warning,
			FString(),
			TEXT("This place has no player start, so everyone will arrive, and respawn, at Mantle's default spawn point about 2 m above the world origin."),
			TEXT("Add a Player Start where you want people to arrive.") });
	}

	UE_LOG(LogMantle, Log,
		TEXT("Validated level: %d publishable actor(s), %d issue(s), %d error(s)"),
		Publishable,
		Result.Issues.Num(),
		Result.NumErrors());

	return Result;
}
