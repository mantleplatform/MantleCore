// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MantlePlaceTypes.h"
#include "MantleScatter.h"
#include "Tasks/Task.h"

#include "MantleScatterVolume.generated.h"

struct FMantleHeightfield;
struct FMantleTerrainHoleGrid;
struct FMantleTerrainWeights;
namespace Scalability { struct FQualityLevels; }
class UBoxComponent;
class UInstancedStaticMeshComponent;
class UMantleScatterCellsComponent;
class UMaterialInterface;
class UStaticMesh;
struct FPropertyChangedEvent;

/** One mesh a Mantle Scatter Volume draws from. */
USTRUCT()
struct MANTLERUNTIME_API FMantleScatterMeshSettings
{
	GENERATED_BODY()

	/** A mesh from the Mantle library, or one of this project's own, which publishes as an upload like a Static Mesh Actor's. */
	UPROPERTY(EditAnywhere, Category = "Scatter")
	TObjectPtr<UStaticMesh> Mesh;

	/** How often this mesh is picked, relative to the others: 0 to 1000. 0 never picks it. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0", ClampMax = "1000", UIMin = "0", UIMax = "100"))
	int32 Weight = 1;

	/** Material overrides by slot, as on a Static Mesh Actor. An empty slot keeps the mesh's own material. */
	UPROPERTY(EditAnywhere, Category = "Scatter")
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	/**
	 * The mesh id it names in a place file, kept when the volume was made from one (the place builder,
	 * the importer). Export names Mesh's id instead whenever Mesh is set.
	 */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Scatter")
	FString MeshId;

	/** The material ids by slot it names in a place file, kept like MeshId. */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Scatter")
	TArray<FString> MaterialIds;
};

/** An X-Y box no instance of a Mantle Scatter Volume stands in (#169), in the volume's own space. */
USTRUCT()
struct MANTLERUNTIME_API FMantleScatterExclusionSettings
{
	GENERATED_BODY()

	/** The box's center, cm. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (Units = "cm"))
	FVector2D Center = FVector2D::ZeroVector;

	/** Half the box in X and Y, cm. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0.1", ClampMax = "1000000", UIMin = "10", Units = "cm"))
	FVector2D HalfExtent = FVector2D(100.0, 100.0);
};

/** A strip of a Mantle Scatter Volume no instance stands in (#190): X-Y points in the volume's own space, and the strip's full width. */
USTRUCT()
struct MANTLERUNTIME_API FMantleScatterPathExclusionSettings
{
	GENERATED_BODY()

	/** 2 to 64 points, cm. */
	UPROPERTY(EditAnywhere, Category = "Scatter")
	TArray<FVector2D> Path;

	/** The strip's full width, cm. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0.1", ClampMax = "100000", Units = "cm"))
	double Width = 200.0;
};

/** A Terrain a Scatter drops its instances onto (#169): its surface and where it stands in the world. */
struct FMantleScatterTerrainSurface
{
	TSharedPtr<const FMantleHeightfield> Field;
	TSharedPtr<const FMantleTerrainHoleGrid> Holes;
	/** The paint-layer weightmaps with their pixels (#187): layers 0 to 3 and 4 to 7; null where the Terrain has none. */
	TSharedPtr<const FMantleTerrainWeights> Weights;
	TSharedPtr<const FMantleTerrainWeights> Weights2;
	/** How many layers the Terrain has; a layer past it weighs 0. */
	int32 LayerCount = 0;
	/** The Terrain names a weightmap. Without one layer 0 weighs 255 everywhere; with one that did not load every layer weighs 0. */
	bool bWeightmap = false;
	FTransform TerrainToWorld = FTransform::Identity;
};

/**
 * A seeded field of instanced meshes: the Scatter place entity. A creator places one, sizes its
 * box and picks its meshes, and the level shows the scatter as it is edited; the place builder spawns one
 * per Scatter entity. Both generate the instances with FMantleScatter from the same parameters, so the
 * editor preview is exactly what every player sees.
 *
 * Never replicated. Visual only by default: no collision, nothing for navigation, and only a machine that draws builds the
 * instances (a dedicated server keeps the actor, a transform node for the entity). With bCollision every machine builds them, the
 * server included, each blocking and part of the NPC navigation mesh.
 *
 * The instances are in the actor's own space: the box is HalfExtent about the actor, and the actor's
 * transform moves, turns and scales the whole field.
 */
UCLASS(ClassGroup = Mantle, meta = (DisplayName = "Mantle Scatter Volume"),
	hidecategories = (Advanced, Cooking, HLOD, Input, LOD, Networking, Physics, Replication, Collision, Rendering))
class MANTLERUNTIME_API AMantleScatterVolume : public AActor
{
	GENERATED_BODY()

public:
	AMantleScatterVolume();

	/** Picks every instance. The same seed and settings give the same scatter everywhere. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0", UIMin = "0"))
	int32 Seed = 0;

	/** Half the box instances are placed in, cm, about the volume. Z 0 is a flat layer. At most 10 km each way. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0", ClampMax = "1000000", UIMin = "0", Units = "cm"))
	FVector HalfExtent = FVector(1000.0, 1000.0, 0.0);

	/**
	 * Instances per square meter of the box's footprint. A scatter makes at most 2,000,000, and a place holds 2,000,000 in all. One of more than
	 * 200,000 needs a Draw Distance: a game builds it in cells around the player, not all at once.
	 */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0", UIMin = "0", UIMax = "10"))
	double Density = 0.5;

	/** The smallest uniform scale an instance gets, 0.001 to 65.535. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0.001", ClampMax = "65.535", UIMin = "0.1", UIMax = "4"))
	double MinScale = 0.8;

	/** The largest uniform scale an instance gets, 0.001 to 65.535, and at least Min Scale. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0.001", ClampMax = "65.535", UIMin = "0.1", UIMax = "4"))
	double MaxScale = 1.2;

	/**
	 * Upright turns instances about Z only; Tilted also leans them up to Max Tilt; Tumbled turns them any way. Ground (Terrain placement
	 * only) stands each instance on the slope, its up following the ground, with a random turn about it and a lean of up to Max Tilt.
	 */
	UPROPERTY(EditAnywhere, Category = "Scatter")
	EMantleScatterAlignment Alignment = EMantleScatterAlignment::Upright;

	/** Tilted and Ground only: the largest lean either way (off the ground for Ground), 0 to 90 degrees. */
	UPROPERTY(EditAnywhere, Category = "Scatter",
		meta = (ClampMin = "0", ClampMax = "90", UIMin = "0", UIMax = "90", Units = "deg",
			EditCondition = "Alignment == EMantleScatterAlignment::Tilted || Alignment == EMantleScatterAlignment::Ground", EditConditionHides))
	double MaxTiltDegrees = 10.0;

	/** The meshes instances are drawn from, 1 to 16, each picked by its weight. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (TitleProperty = "Mesh"))
	TArray<FMantleScatterMeshSettings> Meshes;

	/** How far from the camera instances are drawn, cm (they fade over the last fifth); 0 never culls. At most 1,000,000. Required above 200,000 instances. */
	UPROPERTY(EditAnywhere, Category = "Scatter", meta = (ClampMin = "0", ClampMax = "1000000", UIMin = "0", UIMax = "50000", Units = "cm"))
	double DrawDistance = 0.0;

	/** Box scatters inside the footprint; Terrain drops each instance onto the Terrain below it and leaves out those with none (holes, off the edge). */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain")
	EMantleScatterPlacement Placement = EMantleScatterPlacement::Box;

	/** Terrain only: instances on ground steeper than this many degrees from flat are left out. 90 leaves out none. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (ClampMin = "0", ClampMax = "90", Units = "deg",
			EditCondition = "Placement == EMantleScatterPlacement::Terrain", EditConditionHides))
	double MaxSlopeDegrees = 90.0;

	/** Terrain only: instances on ground flatter than this many degrees from flat are left out (cliffs and steep slopes only). 0 leaves out none, at most Max Slope. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (ClampMin = "0", ClampMax = "90", Units = "deg",
			EditCondition = "Placement == EMantleScatterPlacement::Terrain", EditConditionHides))
	double MinSlopeDegrees = 0.0;

	/** Terrain only: leave out instances whose ground is lower than Min Height (world cm). */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (EditCondition = "Placement == EMantleScatterPlacement::Terrain", EditConditionHides))
	bool bLimitMinHeight = false;

	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (ClampMin = "-1000000", ClampMax = "1000000", Units = "cm",
			EditCondition = "Placement == EMantleScatterPlacement::Terrain && bLimitMinHeight", EditConditionHides))
	double MinHeight = 0.0;

	/** Terrain only: leave out instances whose ground is higher than Max Height (world cm). */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (EditCondition = "Placement == EMantleScatterPlacement::Terrain", EditConditionHides))
	bool bLimitMaxHeight = false;

	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (ClampMin = "-1000000", ClampMax = "1000000", Units = "cm",
			EditCondition = "Placement == EMantleScatterPlacement::Terrain && bLimitMaxHeight", EditConditionHides))
	double MaxHeight = 10000.0;

	/**
	 * Terrain only: keep instances only where a Terrain paint layer's weight is within Min and Max Layer Weight. The layer is the Terrain's
	 * layers[] index (0 to 7: the weightmap's R, G, B, A, then the second weightmap's). A layer the Terrain does not have weighs 0.
	 */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (EditCondition = "Placement == EMantleScatterPlacement::Terrain", EditConditionHides))
	bool bFilterPaintLayer = false;

	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (ClampMin = "0", ClampMax = "7", UIMin = "0", UIMax = "7",
			EditCondition = "Placement == EMantleScatterPlacement::Terrain && bFilterPaintLayer", EditConditionHides))
	int32 PaintLayer = 0;

	/** Keep instances where the layer weighs at least this (0 to 1). */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1",
			EditCondition = "Placement == EMantleScatterPlacement::Terrain && bFilterPaintLayer", EditConditionHides))
	double MinLayerWeight = 0.5;

	/** Keep instances where the layer weighs at most this (0 to 1), and at least Min Layer Weight. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Terrain",
		meta = (ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1",
			EditCondition = "Placement == EMantleScatterPlacement::Terrain && bFilterPaintLayer", EditConditionHides))
	double MaxLayerWeight = 1.0;

	/** The footprint: the Half Extent box, a Disc of Radius, or a Path strip of Width along its points. Half Extent's Z sets the layer's depth in every shape. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape")
	EMantleScatterShape Shape = EMantleScatterShape::Box;

	/** Disc: the radius, cm. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape",
		meta = (ClampMin = "0.1", ClampMax = "1000000", Units = "cm",
			EditCondition = "Shape == EMantleScatterShape::Disc", EditConditionHides))
	double Radius = 1000.0;

	/** Path: 2 to 64 points, cm in the volume's own space, instances scatter along the line between them. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape",
		meta = (EditCondition = "Shape == EMantleScatterShape::Path", EditConditionHides))
	TArray<FVector2D> Path;

	/** Path: the strip's full width, cm. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape",
		meta = (ClampMin = "0.1", ClampMax = "100000", Units = "cm",
			EditCondition = "Shape == EMantleScatterShape::Path", EditConditionHides))
	double Width = 500.0;

	/** Path: 0 scatters at random along the strip. Above 0 (at least 1 cm) puts an instance every Path Step cm along the line, turned to face along it; Width then only spreads them across, and Density and clusters are not used. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape",
		meta = (ClampMin = "0", ClampMax = "1000000", Units = "cm",
			EditCondition = "Shape == EMantleScatterShape::Path", EditConditionHides))
	double PathStep = 0.0;

	/** Up to 16 boxes (X-Y) no instance stands in. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape")
	TArray<FMantleScatterExclusionSettings> Exclusions;

	/** Up to 16 strips along a line (X-Y) no instance stands in. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape")
	TArray<FMantleScatterPathExclusionSettings> PathExclusions;

	/** 0 allows any distance between instances. Above 0, an instance is left out when an earlier kept one is closer than this many cm in X-Y (the lower numbered one wins, so the same ones survive on every machine). */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape", meta = (ClampMin = "0", ClampMax = "100000", Units = "cm"))
	double MinSpacing = 0.0;

	/** 0 spreads instances evenly; 1 to 1000 gathers them into that many clusters, each of Cluster Radius, centered inside the footprint. */
	UPROPERTY(EditAnywhere, Category = "Scatter|Shape", meta = (ClampMin = "0", ClampMax = "1000", UIMin = "0", UIMax = "50"))
	int32 ClusterCount = 0;

	UPROPERTY(EditAnywhere, Category = "Scatter|Shape",
		meta = (ClampMin = "0.1", ClampMax = "100000", Units = "cm", EditCondition = "ClusterCount > 0", EditConditionHides))
	double ClusterRadius = 500.0;

	/**
	 * Off (the default): the instances are visual only. On: each blocks movement and shapes NPC navigation, on the server and every
	 * client, from the same instances (a place holds at most 2000 colliding instances in all). Not thinned by the Foliage setting.
	 */
	UPROPERTY(EditAnywhere, Category = "Scatter|Collision")
	bool bCollision = false;

	/**
	 * The Terrains Terrain placement drops onto: set by the place builder from the Terrains it built, and by an editor that finds
	 * the Terrains in its level. Instances are left out where none lies below them.
	 */
	void SetTerrainSurfaces(TArray<FMantleScatterTerrainSurface> InSurfaces);

	/**
	 * Sets the actor from Scatter properties (the place builder's and the importer's): the numbers, and
	 * each mesh's weight and ids. Loads nothing; LoadAssetsFromIds does, where something draws.
	 */
	void ApplyProps(const FMantleScatterParams& In);

	/**
	 * Resolves each mesh's MeshId and MaterialIds through FMantleAssetLibrary into Mesh and Materials. One
	 * error per id that cannot load, its Path relative to the entity's properties ("/meshes/0/mesh"); that
	 * mesh's instances are then left out.
	 */
	void LoadAssetsFromIds(TArray<FMantleParseError>& OutErrors);

	/**
	 * Reads the actor into Scatter properties. Each mesh's id is its library id when Mesh is a library
	 * mesh, else MeshId, else Mesh's path (the exporter replaces the last with the upload's id); materials
	 * are left to the exporter. False, with OutProblem phrased to follow the actor's name and saying what
	 * to fix, when a mesh is missing or a value is outside the place schema's limits (the per-scatter
	 * instance cap included). Out is filled either way.
	 */
	bool ReadProps(FMantleScatterParams& Out, FString& OutProblem) const;

	/**
	 * Generates the instances and builds them: one instanced static mesh component per mesh that has
	 * instances, collision-free, under the volume's root. Replaces what was built before. Builds nothing,
	 * and succeeds, where nothing draws (a dedicated server). False with OutError when the settings cannot
	 * generate. In a level being edited the components are the preview: editor-only and never saved, and the
	 * whole Scatter whatever its size. A game builds a Scatter of more than 200,000 instances in cells around
	 * the player instead (UMantleScatterCellsComponent): nothing stands at first, and GetInstanceCount is what stands now.
	 */
	bool RefreshScatter(FString& OutError);

	/**
	 * Every instance of the current settings at the full stream (no Foliage tier), generated without building anything:
	 * what Scatter reads for scripts (Entity:InstancesIn, GetScatterHash). Works on a dedicated server, which draws nothing.
	 * The instances are in the volume's own space. False with OutError when the settings cannot generate.
	 */
	/**
	 * The cached instances, valid until the settings, the terrains or the volume's transform change (or the next call). Null, with
	 * OutError, when the settings cannot generate.
	 */
	const TArray<FMantleScatterInstance>* GenerateFullCached(FString& OutError) const;

	/**
	 * The instances of the full stream whose X-Y lie in the box MinXCm..MaxXCm by MinYCm..MaxYCm (the volume's own space, cm, edges included), in
	 * index order. A box far larger than any place (or unbounded: pass +- DBL_MAX) means every instance. For a Scatter built in cells this reads only
	 * the cells the box covers, so a dedicated server (which builds nothing visual) answers a query in the area's own time, whatever the Scatter's size.
	 * False with OutError when the settings cannot generate. StopAfter, when given, ends a cell read at the first instance it says true for (FMantleScatterGenerateOptions).
	 */
	bool GenerateInArea(double MinXCm, double MinYCm, double MaxXCm, double MaxYCm, TArray<FMantleScatterInstance>& OutInstances, FString& OutError,
		TFunction<bool(const FMantleScatterInstance&)> StopAfter = nullptr) const;

	/** Whether the current settings make a Scatter of more than 200,000 instances, which a game builds in cells. False where they cannot generate. */
	bool UsesCells() const;

	/**
	 * Starts the background build of the cell index when this Scatter is built in cells (and does nothing otherwise, or in an editor world).
	 * RefreshScatter does it; the place builder calls it for a dedicated server, which builds nothing else but answers script queries.
	 */
	void StartCellIndex();

	/** FMantleScatter::Hash of the last GenerateFullCached's instances. */
	uint64 GetFullHash() const { return FullHash; }

	/** Removes the built instances. */
	void ClearScatter();

	/** The instances the last RefreshScatter generated (0 where nothing draws); for a Scatter built in cells, the ones standing now. */
	int32 GetInstanceCount() const;

	/** The cells component of a Scatter built in cells; null for any other. */
	UMantleScatterCellsComponent* GetCellsComponent() const { return CellsComponent; }

	/** FMantleScatter::Hash of the last RefreshScatter's instances (0 where nothing draws). */
	uint64 GetInstanceHash() const { return BuiltHash; }

	/** The Foliage tier (0 Low to 3 Epic) the last RefreshScatter built at (3 in an editor preview); -1 before any. */
	int32 GetBuiltFoliageQuality() const { return BuiltFoliageQuality; }

	/** Whether Component is one RefreshScatter built: the scatter's own, not an extra component. */
	bool IsScatterComponent(const UActorComponent* Component) const;

protected:
	virtual void OnConstruction(const FTransform& Transform) override;
	/** A level opened in the editor registers its actors without running their construction: the preview starts here then. */
	virtual void PostRegisterAllComponents() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void BeginDestroy() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	bool IsEditorWorld() const;
	/** The editor preview: rebuilt when the settings change, not when the volume moves. */
	void RefreshEditorPreview();
	/** Everything the instances depend on, as text: the preview rebuilds only when it changes. */
	FString SettingsKey() const;
	void SyncEditorBounds();

	UPROPERTY(VisibleAnywhere, Category = "Scatter")
	TObjectPtr<USceneComponent> ScatterRoot;

	/** Built at runtime (and for the editor preview), never saved. */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> ScatterComponents;

	/** The ground under a point in the volume's space, from TerrainSurfaces and the volume's transform now. */
	FMantleScatterGroundFn MakeGround() const;

	/** The Scatter built in cells (#189) in a game that draws: set by RefreshScatter, destroyed by ClearScatter. */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient)
	TObjectPtr<UMantleScatterCellsComponent> CellsComponent;

public:
	/** The position index of a Scatter built in cells, made once off the game thread (RefreshScatter starts it, whatever machine this is). */
	using FIndexTask = UE::Tasks::TTask<TSharedPtr<const FMantleScatterCellIndex>>;

private:
	mutable FIndexTask IndexTask;
	mutable FString IndexTaskKey;
	mutable TSharedPtr<FString, ESPMode::ThreadSafe> IndexTaskError;

	/** Starts the index build for Params unless one is already running (or done) for these settings. */
	void StartIndexTask(const FMantleScatterParams& Params) const;

	/** The index, waiting for the build if it is still running; null with OutError when there is none. */
	const FMantleScatterCellIndex* GetQueryIndex(const FMantleScatterParams& Params, FString& OutError) const;

	/** GenerateFullCached's cache. */
	mutable TArray<FMantleScatterInstance> FullInstances;
	mutable FString FullKey;
	mutable uint64 FullHash = 0;

	/** The ground Terrain placement drops onto, and the volume's transform it was set for. */
	TArray<FMantleScatterTerrainSurface> TerrainSurfaces;

	/** A game that draws re-reads the Foliage tier when Settings change: the instances stand again at the new density and distance. */
	void BindScalability();
	void UnbindScalability();
	void OnScalabilityChanged(const Scalability::FQualityLevels& Levels);
	FDelegateHandle ScalabilityHandle;

	/** Bumped by SetTerrainSurfaces; part of SettingsKey. */
	int32 TerrainVersion = 0;
	int32 BuiltFoliageQuality = -1;

	int32 BuiltInstances = 0;
	uint64 BuiltHash = 0;
	/** SettingsKey of the preview on show; empty when none is. */
	FString PreviewKey;

#if WITH_EDITORONLY_DATA
	/** The box, in the editor only. */
	UPROPERTY()
	TObjectPtr<UBoxComponent> EditorBounds;
#endif
};
