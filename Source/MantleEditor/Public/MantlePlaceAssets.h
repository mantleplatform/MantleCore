// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleGlowMaterial.h"
#include "MantlePlaceValidator.h"
#include "MantleWaterMaterial.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class AStaticMeshActor;
class UAnimSequence;
class UAudioComponent;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UMantleVehicleSource;
class UObject;
struct FMantleTerrainLayerChoice;
class USkeletalMesh;
class USkeletalMeshComponent;
class USoundBase;
class USoundWave;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture;
class UWorld;

/**
 * The numbers Check this place and the converter hold an uploaded place asset to: limits.json
 * placeAssets (F1 #335) and contentLimits.any_upload, read from the plugin's copy, plus the
 * moderation classifier's image cap (backend assets.MaxScreenedImageBytes, 8 MiB), which is not in
 * limits.json. The cook worker refuses with the same numbers.
 */
struct MANTLEEDITOR_API FMantlePlaceAssetLimits
{
	int32 MaxTriangles = 500000;
	int32 MaxVertices = 1500000;
	int32 MaxSections = 64;

	/**
	 * Above this many materials a mesh gets a Check warning (it draws that many materials), never a refusal: every material is a draw, so
	 * a mesh of dozens of them is worth a look, but the limit above is the only thing that refuses. Not in limits.json.
	 */
	static constexpr int32 MaterialsComfort = 32;
	int32 MaxTextureSize = 2048;
	int64 MaxTextureBytes = 8 << 20;
	int64 MaxUploadBytes = 64 << 20;

	/**
	 * One uploaded Nanite file (stage N), measured on the compressed container: the backend's assets.MaxNaniteBytes, 64 MiB, which is
	 * not in limits.json. A mesh whose file is over it is baked coarser (FMantleMeshNaniteBake::BakeToFit), never refused.
	 */
	int64 MaxNaniteBytes = 64ll << 20;

	/**
	 * limits.json placeAssets.sound (#324): one uploaded sound, a canonical PCM16 WAV the cook
	 * worker turns into MAU1. The per-place budget is the decoded samples of every distinct sound.
	 */
	int32 MinSoundSampleRate = 22050;
	int32 MaxSoundSampleRate = 48000;
	double MaxSoundSeconds = 60.0;
	int64 MaxSoundSourceBytes = 12 << 20;
	int64 MaxPlaceSoundDecodedBytes = 64 << 20;

	/** placeAssets.staticMesh.lods (#470): LODs with LOD0, and each LOD's triangle cap, LOD0 first. */
	int32 MaxLODs = 3;
	TArray<int32> LODMaxTriangles = { 500000, 250000, 125000 };

	/** placeAssets.staticMesh.collision (#470). */
	int32 MaxCollisionPrimitives = 64;
	int32 MaxConvexHulls = 64;
	int32 MaxHullVertices = 255;
	int32 MaxTotalHullVertices = 8192;

	/** LOD LODIndex's triangle cap: its lods.maxTriangles entry, else MaxTriangles. */
	int32 LODTriangleCap(const int32 LODIndex) const
	{
		return LODMaxTriangles.IsValidIndex(LODIndex) ? LODMaxTriangles[LODIndex] : MaxTriangles;
	}

	/**
	 * limits.json placeAssets.skeletalMesh and animClip (#469): a skeletal mesh on its own skeleton (MSK1 role 3, one
	 * LOD) and a clip sampled over its bones (MAN1 with its skeleton).
	 */
	int32 MaxSkeletalTriangles = 100000;
	int32 MaxSkeletalSections = 64;
	int32 MaxSkeletalBones = 256;
	double MaxClipSeconds = 60.0;
	double MaxClipFrameRate = 60.0;
	int64 MaxClipCookedBytes = 8 << 20;

	/** The rate the plugin samples a place clip at (within MaxClipFrameRate). */
	static constexpr float ClipFrameRate = 30.0f;

	/** The plugin's limits.json, or these defaults when it cannot be read. */
	static FMantlePlaceAssetLimits FromContract();
};

/**
 * What one render LOD of a static mesh counts as for the place mesh limits (#804): its triangles, its vertices as the
 * export writes them (a LOD whose material sections share vertices is split at export, one copy of the shared vertices
 * per section), and its material slots in upload order (FMantlePlaceAssets::UploadSlots' rule, for that LOD).
 */
struct MANTLEEDITOR_API FMantleMeshLODCount
{
	int32 Triangles = 0;
	int32 Vertices = 0;
	TArray<int32> Slots;
};

/**
 * One LOD of a static mesh upload as FMantleGlbWriter lays it out, for FMantlePlaceAssets::EstimateStaticMeshGlbBytes: the vertices
 * (after the shared-vertex split), triangles and material primitives, and whether it carries the optional second UV set and vertex colors.
 */
struct MANTLEEDITOR_API FMantleGlbLODSize
{
	int64 Vertices = 0;
	int64 Triangles = 0;
	int32 Primitives = 1;
	bool bUV1 = false;
	bool bColors = false;
};

/** Everything flattening a material to baked PBR loses, found from its graph and properties (FAB_ASSETS_252.md section 3). */
enum class EMantleMaterialLoss : uint32
{
	None = 0,
	Animation = 1 << 0,
	WorldPositionOffset = 1 << 1,
	WorldAligned = 1 << 2,
	Refraction = 1 << 3,
	Subsurface = 1 << 4,
	Parallax = 1 << 5,
	VertexColor = 1 << 6,
	DetailNormal = 1 << 7,
	PixelDepthOffset = 1 << 8,
	Displacement = 1 << 9,
	SpecialShading = 1 << 10,
	Unlit = 1 << 11,
	BlendMode = 1 << 12,
	NotSurface = 1 << 13,
	/** A second UV set (UV1 or higher) feeds a baked output; the bake has UV0 only. */
	SecondUv = 1 << 14,
	/** A Material Parameter Collection node feeds a baked output: the bake reads the collection's saved values, so a runtime change is lost. */
	ParameterCollection = 1 << 15,
	/** A cooked material (no editor graph in this project): nothing in it can be read, so none of the losses above is known. */
	CookedMaterial = 1 << 16,
	/** The graph is bigger than the walk's step budget: it stopped reading, so losses past that point are not reported. */
	LargeGraph = 1 << 17,
	/** A UDIM, cube or array texture is sampled: the bake sees one image, not every tile or slice. */
	MultiTileTexture = 1 << 18,
	/** A render target is sampled: it has no saved pixels, so the bake shows it blank or frozen. */
	RenderTarget = 1 << 19,
	/** The highest loss, for loops over every one. */
	Last = RenderTarget,
};
ENUM_CLASS_FLAGS(EMantleMaterialLoss);

/**
 * #533: what AnalyzeMaterial recognized in a graph that the material document carries beyond GLTFExporter's
 * bake. Each clears its loss only for the exact pattern it names (see AnalyzeMaterial); anything else is still
 * a loss and warns.
 */
struct MANTLEEDITOR_API FMantleMaterialFidelity2
{
	/**
	 * Per slot (base color, normal, ORM, emissive): the source texture the slot publishes instead of the bake,
	 * for a panned, world-aligned or layer-blended slot. GLTFExporter bakes those wrongly: it exports a source
	 * texture only when a sample reads plain Texture Coordinates, and bakes anything else over one UV tile at
	 * game time 0 (MaterialBaking's FSceneViewFamily time), so a panned sample comes out as one tile of its
	 * tiled texture at the bake size, a world-aligned one as whatever world position the bake quad has, and a
	 * layer blend as the layer alone (the bake's vertex color is white).
	 */
	TWeakObjectPtr<UTexture> SourceTextures[4];

	/** A source slot's tiling on the first UV (Texture Coordinate's UTiling and VTiling), for its uvTransforms. */
	double SourceTiling[4][2] = { { 1.0, 1.0 }, { 1.0, 1.0 }, { 1.0, 1.0 }, { 1.0, 1.0 } };

	/** The base color's source keeps its alpha: the material's opacity (mask) reads the same sample's A. */
	bool bSourceAlpha = false;

	/**
	 * An ORM source, packed as glTF's (R occlusion, G roughness, B metallic): the metallic factor it publishes
	 * with (0 when Metallic is the constant 0, else 1) and the occlusion strength (0 when Ambient Occlusion is
	 * not connected, else 1).
	 */
	double OrmMetallicFactor = 1.0;
	double OrmOcclusionStrength = 1.0;

	/**
	 * A source slot whose sample is multiplied by a constant tint or strength (a constant, a parameter, or a product of those): the
	 * tint per channel. The base color publishes it as its factor, the emissive as its color and strength. Only a slot with a source
	 * texture (SourceTextures) has one.
	 */
	bool bSourceTint[4] = { false, false, false, false };
	double SourceTint[4][3] = { { 1.0, 1.0, 1.0 }, { 1.0, 1.0, 1.0 }, { 1.0, 1.0, 1.0 }, { 1.0, 1.0, 1.0 } };

	/** uvPanning: per slot, a Panner's SpeedX and SpeedY (UV units a second). */
	bool bPanning[4] = { false, false, false, false };
	double Panning[4][2] = { { 0.0, 0.0 }, { 0.0, 0.0 }, { 0.0, 0.0 }, { 0.0, 0.0 } };

	/**
	 * The normal slot's panned source, seen through function calls, Normalize and Lerps against a flat normal: the strength those
	 * give (the document's normalScale), and bNormalFoamDropped when a Lerp toward a flat normal by a mask that is not a constant
	 * (a foam mask) was followed on its water side, so the foam is not carried.
	 */
	double NormalScale = 1.0;
	bool bNormalFoamDropped = false;

	/** Several moving samples of one texture blended into the normal (a flow function's layers): the fastest is carried, the others and their UV offsets are not. */
	bool bNormalLayersMerged = false;

	/** wind: SimpleGrassWind on World Position Offset, its constant intensity and speed, and its weight (vertexColorR, uvV, uniform). */
	bool bWind = false;
	double WindIntensity = 0.0;
	double WindSpeed = 0.0;
	FString WindWeight;

	/** worldAligned: base color, normal and ORM from WorldAlignedTexture / WorldAlignedNormal with one constant size and contrast. */
	bool bWorldAligned = false;
	double TileSizeCm = 0.0;
	double Sharpness = 1.0;

	/** layerBlend: a Lerp by one vertex-color channel (r, g, b, a) whose B is the layer's texture per slot (base color, normal, ORM). */
	bool bLayerBlend = false;
	FString LayerChannel;
	TWeakObjectPtr<UTexture> LayerTextures[3];

	/**
	 * foliage (#628): the Two Sided Foliage shading model on a masked, two-sided material (exact, from the shading model).
	 * The values the document carries; the graph's own subsurface color is not read (the base color stands in for it).
	 */
	bool bFoliage = false;
	double FoliageTint[3] = { 1.0, 1.0, 1.0 };
	double FoliageStrength = 1.0;
	double FoliageVertexColorWeight = 0.0;

	/**
	 * water (#628): a translucent material whose opacity is a depth fade. Opacity (and the deep color, when the graph
	 * gives one) is baked to a constant, because the bake sees the fade's near end and writes opacity 0.
	 */
	FMantleWaterBake Water;

	/**
	 * additive (#628): Unreal's Additive blending, published as alphaMode additive (emissive-driven, unlit; exact from the blend
	 * mode). bAdditiveLit: the source was lit, so lighting on the surface is dropped. Rim (F4): a Fresnel rim glow in its emissive
	 * or opacity, read by FMantleGlowMaterial::ReadRim; Rim.bFound publishes it as the rim key. bAdditiveRim: a rim glow is there
	 * but dropped, for the reason in Rim.Why.
	 */
	bool bAdditive = false;
	bool bAdditiveLit = false;
	bool bAdditiveRim = false;
	FMantleRimGlow Rim;

	/**
	 * Modulate blending: published as a darkening sheet (black, opacity = 1 minus the color's brightness; MaterialFromGltf), which
	 * darkens what is behind it as much as the modulate color does but keeps no hue.
	 */
	bool bModulate = false;

	/**
	 * An unlit glow whose color is a constant with a channel over 1 (an emissive of 3.0, 0.4, 0.1): GLTFExporter clips the base color it
	 * bakes an unlit material to into 0..1, so the part over 1 is read from the graph here and published as the emissive strength, as a
	 * lit emissive's is. GlowColor is the whole color, unclipped.
	 */
	bool bGlowOverOne = false;
	double GlowColor[3] = { 0.0, 0.0, 0.0 };

	/**
	 * An unlit glow brighter than 1 that a texture drives (a texture times an intensity of 4): the bake clipped each pixel to 1 and nothing
	 * recovers them, so it publishes dimmer than in the editor. TexturedGlowGain is the intensity the graph multiplies it by.
	 */
	bool bGlowTexturedOverOne = false;
	double TexturedGlowGain = 1.0;

	/** see-through glass (#628): an unlit translucent material whose emissive is the scene behind it, published as tinted glass. */
	FMantleSeeThroughGlass Glass;

	/**
	 * A vehicle light's glowing copy (FMantleVehicleLights::MakeLightMaterial): it publishes glowing in its kind's one color (white, red or amber), the model's glow
	 * texture kept as the lens's shape, so the game has a glow to turn up and down.
	 */
	bool bVehicleLight = false;
	FLinearColor VehicleLightColor = FLinearColor::White;

	bool HasSource(int32 Slot) const { return Slot >= 0 && Slot < 4 && SourceTextures[Slot].IsValid(); }
};

/** What FMantlePlaceAssets::AnalyzeMaterial found in one material (and its parents and functions). */
struct MANTLEEDITOR_API FMantleMaterialAnalysis
{
	EMantleMaterialLoss Losses = EMantleMaterialLoss::None;

	/** SpecialShading: the shading model's name ("Clear Coat"); BlendMode: the blend mode's ("Additive"). */
	FString ShadingModelName;
	FString BlendModeName;

	/** Textures the flattened inputs sample (world position offset excluded: it is dropped anyway). */
	TArray<TWeakObjectPtr<UTexture>> Textures;

	/** Every asset the bake depends on: the material, its parents, functions, textures, parameter collections. The conversion cache keys on their packages. */
	TArray<TWeakObjectPtr<UObject>> Dependencies;

	/** FMantlePlaceAssets::PublishesAsCarPaint: its clear coat is kept as shading carPaint, so it is not a SpecialShading loss. */
	bool bCarPaint = false;

	/**
	 * #471: the only vertex color the flattened outputs read is Vertex Color's RGB multiplying the base
	 * color (directly, or through Multiply and reroute nodes). The material publishes with vertexColor
	 * multiplyBaseColor, so it is not a VertexColor loss. Any other use (a single channel, a blend, emissive,
	 * inside a function) is the loss, and this is false.
	 */
	bool bVertexColorTintsBaseColor = false;

	/** #533: panning, wind, world-aligned mapping and layer blends the document carries, so they are not losses. */
	FMantleMaterialFidelity2 Fidelity2;

	/**
	 * #628: a flattened output reads a per-instance value (Per Instance Random, Per Instance Custom Data, Per Instance Fade Amount).
	 * It has no value at bake time, so the bake is made at a representative one (FMantlePlaceAssets::NeutralizePerInstanceValues)
	 * and the per-instance variation is averaged out.
	 */
	bool bPerInstanceVariation = false;

	/**
	 * The material is set to Translucent but its opacity is always 1 (nothing connected, a constant or parameter of 1, a texture's alpha where the texture has no
	 * alpha channel, or a product of those): it shows nothing through it, so it publishes as opaque (FMantlePlaceAssetConverter::ConvertMaterial) and says so.
	 * Never set for glass, a light, water or any opacity that can vary.
	 */
	bool bOpaqueInDisguise = false;

	/**
	 * A lit Translucent material whose opacity is one flat number (a constant or a scalar parameter as the material sets it, nothing connected counting as 1): FlatOpacity.
	 * Clear glass is this (an opacity under 1); a cutout or a decal, whose opacity comes from a texture, is not.
	 */
	bool bOpacityFlat = false;
	double FlatOpacity = 1.0;

	/**
	 * The bake of this material is a flat white card, so a mesh drawn with only such materials is left out of the place (and said):
	 * a Volume domain material (volume fog has no surface to bake), or a translucent material whose shape is a depth fade over a
	 * gradient or noise the graph evaluator cannot read and that has no water in it (a cloud card): the guessed constant opacity
	 * would draw one even sheet. Empty when it publishes. See FMantlePlaceAssets::UnpublishableMaterialWhy.
	 */
	FString UnpublishableWhy;

	bool Has(EMantleMaterialLoss Loss) const { return EnumHasAnyFlags(Losses, Loss); }
};

/**
 * The car-paint finish of a Clear Coat source material (#487): the material document's carPaint
 * object. Defaults are the schema's (schema/material.schema.json), used where the material has no
 * value of its own.
 */
struct MANTLEEDITOR_API FMantleCarPaintFinish
{
	double FlakeDensity = 0.5;
	double FlakeSize = 0.06;
	double FlakeTint[3] = { 1.0, 1.0, 1.0 };
	double ClearCoat = 1.0;
	double ClearCoatRoughness = 0.05;
};

/** One mesh the level uses that is not in the Mantle library: it is converted and uploaded. */
struct MANTLEEDITOR_API FMantleGatheredMesh
{
	TWeakObjectPtr<UStaticMesh> Mesh;
	FString Key;
	FString Name;

	/** Labels of the actors using it, in level order. */
	TArray<FString> UsedBy;

	/** Every use of it is collision only (FMantlePlaceExporter::IsCollisionOnly): never drawn, so it needs no Lumen or Nanite data. */
	bool bCollisionOnly = false;
};

struct FMantleGlbMesh;

/**
 * The triangles of one mesh section a material is baked over when its graph reads a second UV set (EMantleMaterialLoss::SecondUv: SUV04's
 * lamp lenses pick each zone's color from a mask at UV1). A card's UV1 is its UV0 (the engine's bake fills a missing set with the last one,
 * MaterialRenderItem.cpp PopulateWithQuadData), so such a mask was read at the wrong places; and a section's own UV0 may cover the same
 * texels many times (tiled, mirrored left and right). The bake therefore draws these triangles with their own UV sets, laid out by Layout:
 * - the section's own UV0 (bOwnLayout false), and the mesh keeps every UV: exact where UV0 covers each texel once, and always so for a section
 *   other things lay out by its UV0 (a vehicle's painted sections carry its liveries on UV0);
 * - else, where UV0 overlaps itself (OverlapsItself) and nothing else reads it, a layout of its own (bOwnLayout): Unreal's lightmap packer
 *   (FLayoutUV) over the section, each UV0 island packed apart, published as the section's UV0 (ApplyLayout). Safe there: UV0 then only
 *   places this material's textures, and the bake replaces every one of them.
 * The material is published under UvBakeKey for that section.
 */
struct MANTLEEDITOR_API FMantleBakeMesh
{
	/** One per vertex, in the section's vertex order (Unreal space, cm). */
	TArray<FVector3f> Positions;
	TArray<FVector3f> Normals;
	/** Empty, or one per vertex (xyz tangent, w the binormal sign). */
	TArray<FVector4f> Tangents;
	/** The section's own UV sets: what the material reads as Texture Coordinate 0 and 1. UV1s is UV0 again when the section has no second set. */
	TArray<FVector2f> UV0s;
	TArray<FVector2f> UV1s;
	/** Empty, or one per vertex: the color the material's Vertex Color node reads. */
	TArray<FColor> Colors;
	/** The bake's layout, one per vertex: UV0 itself, or (bOwnLayout) the packer's, within 0 to 1, the section's UV0 once published. */
	TArray<FVector2f> Layout;
	/** Layout is the packer's own, which ApplyLayout writes into the mesh; false: it is UV0, and the mesh is left as it is. */
	bool bOwnLayout = false;
	/** Triangles, three per triangle, into the arrays above. */
	TArray<uint32> Indices;
	/**
	 * The vertices after the section's own: copies of these (section vertex index), for a corner the packer placed in another island than
	 * the rest of its vertex (a bow tie). ApplyLayout adds the same copies to the mesh.
	 */
	TArray<int32> SplitFrom;
	/** A hash of all of the above (hex): part of the material's key and of its cache key. */
	FString Hash;

	/** The grid FLayoutUV packs on: 1 texel of space around each island at this size. */
	static constexpr int32 LayoutResolution = 1024;

	/**
	 * UV0 overlaps itself when more than this share of the texels it draws (over its own bounds, on a LayoutResolution grid, counting texel
	 * centers inside triangles) is drawn more than once. A choice of layout, not a refusal: below it the bake keeps UV0. SUV04's lenses: 99.8%.
	 */
	static constexpr double OverlapsItself = 0.01;

	/**
	 * The section of Mesh drawn with material MaterialIndex (every primitive of it), set up for a bake: laid out by its UV0, or by a layout of
	 * its own when bMayRelayout and its UV0 overlaps itself. Null (it then bakes on a card, as before) when it has no triangles, when the mesh
	 * has no second UV set (the material reads UV0 there, which the card draws), or when a position, normal or UV it reads is not finite; a
	 * layout the packer cannot make, or makes with a non-finite place, keeps UV0. The same mesh gives the same layout and Hash every time.
	 */
	static TSharedPtr<const FMantleBakeMesh> FromSection(const FMantleGlbMesh& Mesh, int32 MaterialIndex, bool bMayRelayout = true);

	/**
	 * Writes Layout into the UVs of Mesh's section MaterialIndex (the vertices FromSection read), adding the vertex copies SplitFrom names at the
	 * end of the section and its triangles on them: what the bake was laid out by.
	 */
	void ApplyLayout(FMantleGlbMesh& Mesh, int32 MaterialIndex) const;

	/** How much of the layout's area more than one triangle covers, 0 to 1, on a LayoutResolution grid over its bounds (a measure for the log and tests). */
	double LayoutOverlap() const;

	/** The same measure for any UVs of these triangles (Uvs per vertex, Indices three per triangle), over the UVs' own bounds. */
	static double Overlap(TConstArrayView<FVector2f> Uvs, TConstArrayView<uint32> Indices);
};

/**
 * What a material is baked on beyond the material itself: GLTFExporter draws it on a card, and Unreal's own card has white vertex colors
 * and UVs 0 to 1. A material whose graph reads vertex color (a puddle layer by Vertex Color's blue) is baked with the color its meshes
 * really have, and a landscape's own material over many landscape quads, so its tiling repeats in the bake. The plain surface is
 * Unreal's card, so it bakes as every material always has.
 */
struct MANTLEEDITOR_API FMantleBakeSurface
{
	/** The vertex color every corner of the card has, as the material's Vertex Color node reads it (the bytes over 255). */
	FColor VertexColor = FColor::White;

	/** The card's UVs run 0 to this on both axes (landscape quads for a landscape layer: a whole number of its textures' repeats, so not always a whole number). */
	double UvRange = 1.0;

	/**
	 * The bake is a landscape layer's: its own material, baked whole over UvRange quads and WorldTileCm cm, so a texture mapped by UV and a texture
	 * mapped by world position both see the same stretch of ground, and the layer is published tiled every WorldTileCm (the Terrain's own tiling,
	 * not the material's worldAligned mapping).
	 */
	bool bTerrainLayer = false;

	/**
	 * When above 0, the card is this many cm a side (a landscape layer's bake: the layer's tiling, so a world-mapped texture sees the ground the
	 * layer repeats over), for a material mapped by world position (EMantleMaterialLoss::WorldAligned): the bake
	 * is then one tile of its world pattern, published to repeat every this many cm in the world (worldAligned) instead of stretched once
	 * over each mesh's UVs. 0: the card is 1 m a side and the bake maps by UV.
	 */
	double WorldTileCm = 0.0;

	/** The tile WorldTileCm is for a world-mapped material whose own repeat is not read. */
	static constexpr double DefaultWorldTileCm = 400.0;

	/**
	 * How far the card is moved across the world, in cm on both axes: a second bake moved off the first is how the converter tells a
	 * material really mapped by world position (the bake changes) from one whose world position only feeds a small part (it barely does).
	 */
	double WorldShiftCm = 0.0;

	/**
	 * The material is a GTA model's tint layer (PRIMARY, SECONDARY or WHEEL in its name) on a vehicle's painted section: its base color picture is a mask for the game
	 * to tint, so it is published as a light gray version of itself (FMantlePlaceAssetConverter::NormalizeTintMask), the variation kept. It is part of the cache tag only:
	 * the bake itself is the plain one.
	 */
	bool bTintMask = false;

	/**
	 * Set for a material that reads a second UV set, on the one mesh section it is published for (FMantleBakeMesh): the bake draws those triangles,
	 * laid out by the mesh's Layout, instead of a card. Its key is UvBakeKey, and its cache key holds the mesh's Hash.
	 */
	TSharedPtr<const FMantleBakeMesh> Mesh;

	bool IsPlain() const { return VertexColor == FColor::White && UvRange <= 1.0 && WorldTileCm <= 0.0 && !bTerrainLayer && !Mesh.IsValid(); }

	/** Whether the bake covers several landscape quads or is a landscape layer's: its material must then read the card (FMantlePlaceAssets::ReadsVertexColorCopy). */
	bool CoversTerrain() const { return bTerrainLayer || UvRange > 1.0; }

	/** What the conversion cache keys on: empty for the plain surface, so those bakes keep their keys. */
	FString CacheTag() const;
};

/** One material the level uses (a slot of an uploaded mesh, or an override) that is not in the Mantle library. */
struct MANTLEEDITOR_API FMantleGatheredMaterial
{
	TWeakObjectPtr<UMaterialInterface> Material;
	FString Key;
	FString Name;
	TArray<FString> UsedBy;

	/**
	 * The vertex colors of the meshes drawing it, summed (RGBA, 0 to 1) over their vertices, and how many vertices: a component's painted
	 * colors where it has them, else its mesh's, else white (a mesh with none is drawn white). Only the vertices of the sections it draws.
	 */
	FVector4d VertexColorSum = FVector4d(0.0, 0.0, 0.0, 0.0);
	double VertexColorWeight = 0.0;

	/** The UV range a landscape layer bakes it over (FMantleTerrainLayerChoice::BakeUvRange), in landscape quads; 1 for everything else. */
	double BakeUvRange = 1.0;

	/** The cm that range is, for a landscape layer's bake (FMantleTerrainLayerChoice::TilingCm); 0 for everything else. */
	double BakeTilingCm = 0.0;

	/** Set by a vehicle's gather for the tint-mask variant of a material (AddMaterial with bTintMask, key TintMaskKey): FMantleBakeSurface::bTintMask. */
	bool bTintMask = false;

	/** Set by a vehicle's gather for a body section whose material reads a second UV set (AddMaterial with BakeMesh, key UvBakeKey): FMantleBakeSurface::Mesh. */
	TSharedPtr<const FMantleBakeMesh> BakeMesh;

	/** The average of VertexColorSum, white when nothing was counted. */
	FColor AverageVertexColor() const;

	/** What this material is baked on: its average vertex color and its UV range. The converter keeps the color only for a material that reads it. */
	FMantleBakeSurface BakeSurface() const;
};

/** One sound wave an AmbientSound plays that is not in the Mantle library (#324): it is converted to a WAV and uploaded. */
struct MANTLEEDITOR_API FMantleGatheredSound
{
	TWeakObjectPtr<USoundWave> Sound;
	FString Key;
	FString Name;

	/** Labels of the AmbientSounds playing it, in level order. */
	TArray<FString> UsedBy;
};

/** One skeletal mesh a SkeletalMesh actor shows (#469): converted to a skinned GLB on its own skeleton and uploaded. */
struct MANTLEEDITOR_API FMantleGatheredSkeletalMesh
{
	TWeakObjectPtr<USkeletalMesh> Mesh;
	FString Key;
	FString Name;
	TArray<FString> UsedBy;
};

/**
 * One animation sequence a SkeletalMesh actor plays (#469), sampled over the bones of the mesh it plays on: one upload
 * per (sequence, mesh), since the clip carries that mesh's skeleton.
 */
struct MANTLEEDITOR_API FMantleGatheredClip
{
	TWeakObjectPtr<UAnimSequence> Sequence;
	TWeakObjectPtr<USkeletalMesh> Mesh;
	FString Key;
	FString Name;
	TArray<FString> UsedBy;
};

/** What a SkeletalMesh actor publishes (#469), read by FMantlePlaceAssets::ReadSkeletalComponent. */
struct MANTLEEDITOR_API FMantleSkeletalPlayback
{
	const USkeletalMesh* Mesh = nullptr;

	/** Null: the mesh holds its reference pose. */
	const UAnimSequence* Sequence = nullptr;

	bool bLoop = true;
	double PlayRate = 1.0;
	double StartOffset = 0.0;
};

/**
 * One texture a decal publishes (#472): uploaded as it is, never through a material. The same
 * texture as a decal's base color and as another's normal map is two entries (two roles).
 */
struct MANTLEEDITOR_API FMantleGatheredTexture
{
	TWeakObjectPtr<UTexture> Texture;

	/** FMantlePlaceAssets::DecalTextureKey. */
	FString Key;
	FString Name;

	/** A normal map rather than a base color. */
	bool bNormal = false;

	/** #488: first gathered as a vehicle's livery (a base color with alpha as coverage), not a decal's: for messages. */
	bool bLivery = false;

	/** #168 step 6: first gathered as a block world's tile, uploaded as it is, at its own size: for messages. */
	bool bVoxelTile = false;

	TArray<FString> UsedBy;
};

/** A Mantle Voxel World (#168 step 6): its blocks, uploaded as one VoxelWorldData (MBW1). Its tiles are in Textures. */
struct MANTLEEDITOR_API FMantleGatheredVoxelWorld
{
	TWeakObjectPtr<AActor> Actor;

	/** AMantleVoxelWorldActor::WorldKey. */
	FString Key;

	/** The actor's label. */
	FString Name;
};

/**
 * One entry of the level's Script Assets (Mantle Place Settings): a mesh, material or sound
 * published with the place, listed in assets[] with no entity using it, so its scripts can spawn
 * or play it by id (#462, #459).
 */
struct MANTLEEDITOR_API FMantleScriptAsset
{
	/** Its position in the Script Assets list, for messages. */
	int32 Index = INDEX_NONE;

	/** The reference as the list holds it. */
	FSoftObjectPath Path;

	/** The asset, loaded; null when nothing loads from Path. */
	UObject* Object = nullptr;
};

/** The level's landscape (#466): converted to a heightfield (and a weightmap) and uploaded. */
struct MANTLEEDITOR_API FMantleGatheredTerrain
{
	TWeakObjectPtr<AActor> Landscape;

	/** FMantleTerrainExport::HeightfieldKey. */
	FString Key;

	/** The landscape's label. */
	FString Name;
};

/**
 * One creator vehicle a Mantle Vehicle Spawn names (#435): uploaded as one Vehicle asset (its body with the vehicle
 * document), after the materials of its body and tires, which are gathered like a mesh's.
 */
struct MANTLEEDITOR_API FMantleGatheredVehicle
{
	TWeakObjectPtr<UMantleVehicleSource> Vehicle;

	/** FMantleVehicleConverter::VehicleKey. */
	FString Key;
	FString Name;

	/** Labels of the spawns naming it, in level order. */
	TArray<FString> UsedBy;
};

/**
 * #898: what a built weapon's settings file names besides its 3D model, loaded from the weapon's folder (the builder copies each
 * there under the local name it writes): each extra part's model, (#905) the round's model and the attack sounds.
 */
struct MANTLEEDITOR_API FMantleBuiltWeaponParts
{
	/** One per attachments[] entry, in order: a static or skeletal mesh. */
	TArray<UObject*> Attachments;

	/** #905: projectile.mesh, the static or skeletal mesh a launcher's round or an arrow flies as; null when the file names none. */
	UObject* Projectile = nullptr;

	/** sounds.fire and sounds.fireSuppressed; null when the file names none. */
	USoundWave* Fire = nullptr;
	USoundWave* FireSuppressed = nullptr;

	/**
	 * mantle #333: clips.hold, clips.use, clips.equip and clips.putAway (FMantleCreatorClips::ItemSlotNames) that name an animation
	 * in the weapon's folder, by slot name. A slot that names an uploaded id (ast_...) or none is not here.
	 */
	TMap<FName, UAnimSequence*> Clips;
};

/**
 * One weapon a Mantle Weapon Spawn names (#789): a weapon the weapon builder made (a folder of Content/MantleWeapons). It uploads
 * as one Weapon asset, its settings file with the uploaded ids of its 3D model, its extra parts' models (#898), its attack sounds
 * and their materials, after them all; each model is gathered like any mesh or skeletal mesh, each sound like a SoundEmitter's.
 */
struct MANTLEEDITOR_API FMantleGatheredWeapon
{
	/** FMantlePlaceAssets::WeaponKey. */
	FString Key;

	/** The weapon's folder name under /Game/MantleWeapons. */
	FString Name;

	/** Its 3D model (SKM_<Name>); every weapon has one (#897: a fist weapon's too). */
	TWeakObjectPtr<USkeletalMesh> Mesh;

	/** Labels of the spawns naming it, in level order. */
	TArray<FString> UsedBy;
};

/**
 * Step 1 of publishing a Fab-built level (F5 #339, FAB_ASSETS_252.md section 6): every static
 * mesh and material the level uses that is not in the Mantle library. For a StaticMesh actor whose
 * mesh is not a library asset: the mesh and each slot's effective material (the override, else
 * the mesh's own slot material, else Unreal's default material). For a library mesh: only its
 * overrides, as before. Library ids short-circuit. And every Decal's textures (#472).
 */
struct MANTLEEDITOR_API FMantlePlaceDependencies
{
	TArray<FMantleGatheredMesh> Meshes;
	TArray<FMantleGatheredMaterial> Materials;

	/** Transient material instances that matched the content of one already in Materials, so were not gathered again. */
	TSet<const UMaterialInterface*> MergedInstances;

	/**
	 * Transient material instances past FMantlePlaceAssets::MaxVariantsPerMaterial looks of their material, so drawn as one of those
	 * looks (FMantlePlaceAssets::MaterialKey follows the stand-in), by the name of the material they vary.
	 */
	TMap<FString, TArray<const UMaterialInterface*>> CappedInstances;

	/** The distinct transient-instance keys gathered per material they vary (its first on-disk ancestor's path), in gather order. */
	TMap<FString, TArray<FString>> VariantKeys;
	TArray<FMantleGatheredTexture> Textures;

	/** AmbientSounds' own sound waves (#324), in level order. */
	TArray<FMantleGatheredSound> Sounds;

	/** SkeletalMesh actors' meshes and the sequences they play (#469), in level order. */
	TArray<FMantleGatheredSkeletalMesh> SkeletalMeshes;
	TArray<FMantleGatheredClip> Clips;

	/** The level's landscape (#466), whose layer materials are in Materials. */
	TArray<FMantleGatheredTerrain> Terrains;

	/** Mantle Vehicle Spawns' vehicles (#435), in level order. */
	TArray<FMantleGatheredVehicle> Vehicles;

	/** Mantle Weapon Spawns' built weapons (#789), in level order. */
	TArray<FMantleGatheredWeapon> Weapons;

	/** Mantle Voxel Worlds' blocks (#168 step 6), in level order; their tiles are in Textures. */
	TArray<FMantleGatheredVoxelWorld> VoxelWorlds;

	bool NeedsUploads() const
	{
		return Meshes.Num() > 0 || Materials.Num() > 0 || Textures.Num() > 0 || Sounds.Num() > 0 || SkeletalMeshes.Num() > 0 || Clips.Num() > 0
			|| Terrains.Num() > 0 || Vehicles.Num() > 0 || Weapons.Num() > 0 || VoxelWorlds.Num() > 0;
	}

	/**
	 * Adds one Mantle Voxel World (#168 step 6): its blocks, when it has any, and each block type's tiles, as a decal's base
	 * color is added (uploaded as they are, alpha kept). Check names a missing or wrongly sized tile.
	 */
	void AddVoxelWorld(const AActor* Actor);

	/**
	 * Adds one SkeletalMesh actor's mesh, the effective material of each of its slots (library ones skipped) and the
	 * sequence it plays (#469), when FMantlePlaceAssets::ReadSkeletalComponent accepts it; Check reports it otherwise.
	 */
	void AddSkeletalActor(const AActor* Actor);

	/**
	 * Adds one Mantle Vehicle Spawn's vehicle (#435) and the materials its body and tires draw with (library ones
	 * skipped: a vehicle cannot name them). Nothing for a spawn without a vehicle; Check says so.
	 */
	void AddVehicleSpawn(const AActor* Actor);

	/**
	 * Adds one Mantle Weapon Spawn's built weapon (#789): its 3D model as a skeletal mesh (with the materials of its slots), and the
	 * weapon itself, read from Content/MantleWeapons/<Weapon>. Nothing for a spawn without a weapon, one whose files are missing
	 * (the validator names it), or one that names a stored item.
	 */
	void AddWeaponSpawn(const AActor* Actor);

	/**
	 * Adds one Mantle Item Spawn's model (#235): the Static Mesh its Details panel picked (FMantleItemSpawnModel), with the material of
	 * each slot, as a mesh no component uses (AddMesh). Nothing for a spawn with no model, a library mesh, or an asset id from a place file.
	 */
	void AddItemSpawn(const AActor* Actor);

	/**
	 * #840: adds the weapon builder's weapon in Content/MantleWeapons/<WeaponName>, as AddWeaponSpawn does for a spawn, with Label as
	 * its user. False, adding nothing, when its settings file or its 3D model is missing (every weapon has one, #897: a fist
	 * weapon's too).
	 */
	bool AddBuiltWeapon(const FString& WeaponName, const FString& Label);

	/** Adds one Decal actor's textures (#472), as FMantlePlaceExporter::ReadDecal reads them; nothing for a decal it refuses. */
	void AddDecal(const AActor* Actor);

	/**
	 * Adds a sprites Effect's texture (#628) as a decal's base color is added: uploaded as it is, alpha kept. Used for a
	 * Mantle Effect actor's SpritesTexture and for the texture FMantleEffectExport::Translate names on a translated
	 * particle emitter; nothing for a null texture.
	 */
	void AddEffectTexture(UTexture* Texture, const FString& Label);

	/**
	 * Adds one Mantle Scatter Volume's meshes (#530) as a Static Mesh Actor's are added: a project mesh with each
	 * slot's effective material (its override, else the mesh's own), a library mesh with only its overrides.
	 */
	void AddScatter(const AActor* Actor);

	/**
	 * The actors the exporter publishes, the same ones in the same order, then those of the levels in the Prefabs/ folder beside it
	 * (FMantlePlacePrefabs), then the level's Script Assets.
	 */
	static FMantlePlaceDependencies Gather(UWorld* World);

	/** Adds what World's actors, instanced meshes, baked meshes and landscapes use, as Export writes them (not its Script Assets). */
	void AddLevel(UWorld* World);

	/** Adds one StaticMesh actor's mesh and materials (library ones skipped). */
	void AddActor(const AStaticMeshActor* Actor);

	/**
	 * Adds the level's Script Assets (Mantle Place Settings) under FMantlePlaceAssets::ScriptAssetsLabel:
	 * a mesh with its own slot materials (AddMesh), a material, a sound wave (AddSound). Library
	 * assets, and entries that are missing or of a type the list does not take, are skipped: Check
	 * names the latter (FMantlePlaceAssets::CheckScriptAsset).
	 */
	void AddScriptAssets(UWorld* World);

	/**
	 * Adds the static meshes the level's spline meshes are baked into (#628, FMantleSplineMeshBake), each with its
	 * slots' materials, under its owning actor's label: Export writes them as StaticMesh entities.
	 */
	void AddSplineMeshes(UWorld* World);

	/**
	 * Adds the static meshes the level's cables are baked into (FMantleCableBake), each with its material, under the label
	 * "Cables": Export writes them as StaticMesh entities.
	 */
	void AddCableMeshes(UWorld* World);

	/** The level's BSP baked into static meshes (FMantleBrushBake, F23), where Export writes them: they upload like any project mesh. */
	void AddBrushMeshes(UWorld* World);

	/** Adds a mesh no component uses, with each slot's own material (FMantlePlaceAssets::MeshSlotMaterial). Library meshes are skipped. */
	/**
	 * bCollisionOnly: this use is never drawn (a hidden spline mesh baked as collision only), so none of the mesh's materials is
	 * gathered. Any drawn use (a Script Asset, an item or weapon mesh, a water body's surface, a drawn bake) clears the mesh's
	 * bCollisionOnly, so it keeps its Lumen and Nanite data, whichever use came first.
	 */
	void AddMesh(const UStaticMesh* Mesh, const FString& Label, bool bCollisionOnly = false);

	/**
	 * Adds one material under Label unless it is a library material. A transient instance past MaxVariantsPerMaterial looks of its
	 * material is not added: it stands in as one of those (by its content hash, so the same level picks the same one every time).
	 * Returns the entry that now draws it (the stand-in's for a capped instance), null for a library material or none. The pointer is
	 * only good until the next material is added.
	 */
	/**
	 * Gathers Material. With bTintMask it is the tint-mask variant of the material (a GTA tint layer on a painted vehicle section): its own entry under TintMaskKey, so the same
	 * material on an unticked section or a map prop keeps its plain upload.
	 */
	FMantleGatheredMaterial* AddMaterial(UMaterialInterface* Material, const FString& Label, bool bTintMask = false,
		const TSharedPtr<const FMantleBakeMesh>& BakeMesh = nullptr);

	/**
	 * Adds the materials a landscape's layers draw with that Mantle makes itself (transient: read from the landscape's material, or the plain gray of an
	 * unpainted one), which Export names and so Gather must upload. A Place Settings entry's own material is a project asset, gathered with the settings.
	 */
	void AddTerrainLayerMaterials(const TArray<FMantleTerrainLayerChoice>& Choices, const FString& Label);

	/** Adds one sound under Label when it is a sound wave that is neither a library sound nor generated while the game runs (#324). */
	void AddSound(const USoundBase* Sound, const FString& Label);

	/**
	 * Adds one AmbientSound's sound when it is a sound wave that is neither a library sound nor
	 * generated while the game runs (#324). Anything else is Check's to report, through
	 * FMantlePlaceExporter::ReadSoundEmitter.
	 */
	void AddSoundActor(const AActor* Actor);

	/**
	 * AddSoundActor for one audio component under Label: an AmbientSound's, or a Blueprint prefab's
	 * audio part (#468), which Export writes as a SoundEmitter entity.
	 */
	void AddSoundComponent(const UAudioComponent* Audio, const FString& Label);

	/**
	 * Adds one mesh component's mesh and materials under Label: a StaticMesh actor's, or an
	 * exported instance source's (#467), whose meshes upload exactly like a StaticMesh's.
	 */
	void AddComponent(const UStaticMeshComponent* Component, const FString& Label, const UStaticMesh* MeshOverride = nullptr);

	/**
	 * AddSkeletalActor for one skeletal mesh component under Label: a SkeletalMesh actor's, or a Blueprint prefab's
	 * skeletal part (#628), which Export writes as a SkeletalMesh entity.
	 */
	void AddSkeletalComponent(const USkeletalMeshComponent* Component, const FString& Label);

	/**
	 * Adds a skeletal mesh no level actor uses (#729: a weapon's model for Test Locally), with the material of each of its
	 * slots (the mesh's own; library ones skipped). Nothing for a null mesh; the converter checks the mesh against the limits.
	 */
	void AddSkeletalMesh(const USkeletalMesh* Mesh, const FString& Label);

	/**
	 * Adds a landscape (#466): its heightfield and weightmap to convert, and the material of every
	 * Terrain Layers entry in Mantle Place Settings (library ones skipped), which Export uses for the
	 * painted layers.
	 */
	void AddTerrain(const AActor* Landscape);

private:
	/** Counts the vertex colors slot Slot of Mesh is drawn with on Component (null: the mesh's own) into Entry (FMantlePlaceAssets::SlotVertexColors). */
	void AddSlotVertexColors(FMantleGatheredMaterial* Entry, const UStaticMesh* Mesh, const UStaticMeshComponent* Component, int32 Slot);

	/** A mesh slot's own colors, counted once per mesh however many components draw it unpainted. */
	TMap<TPair<const UStaticMesh*, int32>, TPair<FVector4d, double>> MeshSlotColors;
};

/**
 * The shared rules for creator-uploaded place assets, one definition for the exporter, Check this
 * place and the converter, so the three never disagree (F5 #339).
 */
class MANTLEEDITOR_API FMantlePlaceAssets
{
public:
	/** "mesh:" + the object path: the local key the converter, the upload queue and the exporter share. */
	static FString MeshKey(const UStaticMesh* Mesh);

	/**
	 * #804: the object name for a transient mesh the plugin bakes (the mirror bake's, the spline bake's): IntendedName, made unique in
	 * Outer. The engine numbers it, and that number only grows in an editor session, so it must not reach a published file: a name
	 * that ends in a digit (a chunk index, an all-digit hash tail) would be read by FName as such a number and lost. A name ending in a
	 * digit therefore gets an underscore after it, which PublishedBakedMeshName takes off again.
	 */
	static FName UniqueBakedMeshName(UObject* Outer, const FString& IntendedName);

	/** #804: the name a mesh is written under in its GLB: a baked mesh's IntendedName (no counter), any other mesh's own name. */
	static FString PublishedMeshName(const UStaticMesh& Mesh);

	/**
	 * "material:" + the object path; for a transient material instance (a Material Instance Dynamic a Blueprint makes), "material:dynamic:" + a hash
	 * of its content (IsTransientMaterialInstance), so identical ones share one upload and one bake.
	 */
	static FString MaterialKey(const UMaterialInterface* Material);

	/** The key of Material's tint-mask variant (FMantleBakeSurface::bTintMask): the material's own key and a suffix. */
	static FString TintMaskKey(const FString& MaterialKey);

	/** The key of a material baked over one mesh section's own triangles (FMantleBakeSurface::Mesh): its key and a suffix with the section's hash. */
	static FString UvBakeKey(const FString& MaterialKey, const FMantleBakeMesh& Mesh);

	/**
	 * The key a material uploads under on a surface: UvBakeKey for a section's own bake, TintMaskKey for a tint mask (or both), else MaterialKey. The
	 * converter's key and the gather's agree through it.
	 */
	static FString SurfaceMaterialKey(const UMaterialInterface* Material, bool bTintMask, const FMantleBakeMesh* Mesh);

	/** Whether Material's graph reads a second UV set (EMantleMaterialLoss::SecondUv), so it bakes over its section's own triangles where it can. */
	static bool SamplesSecondUv(const UMaterialInterface* Material);

	/**
	 * What section MaterialIndex of Mesh (a vehicle body as the converter reads it) is baked over when it draws Material: its own triangles
	 * (FMantleBakeMesh::FromSection) for a material that reads a second UV set, else null (a card, as every other material). bMayRelayout:
	 * nothing else reads the section's UV0 (VehicleSectionKeepsUv0 is false), so it may get a layout of its own. Gather and the converter both
	 * ask this, so their keys agree.
	 */
	static TSharedPtr<const FMantleBakeMesh> SectionBakeMesh(const FMantleGlbMesh& Mesh, int32 MaterialIndex, const UMaterialInterface* Material, bool bMayRelayout);

	/**
	 * Whether something besides the section's own material reads body section Section's UV0, so its UV0 must never change: a painted section
	 * (Paint.Sections or a paint layer's sections, as FMantleVehicleConverter::BodySectionIsTintMask reads them), which carries the car's paint
	 * and, on the primary layer, its liveries on UV0 (the client paints liveries on the paint slots only: mantle client MantleVehicle.cpp,
	 * ApplyPaint and ApplyCarPaintParameters); a tint-mask section is a painted one.
	 */
	static bool VehicleSectionKeepsUv0(const UMantleVehicleSource& Source, const FString& Section);

	/** A material instance that is not on disk: a Material Instance Dynamic, or an instance that is transient or in the transient package. */
	static bool IsTransientMaterialInstance(const UMaterialInterface* Material);

	/**
	 * At most this many distinct looks of one material come from transient instances (a Blueprint that gives each book a random cover
	 * makes hundreds, each its own bake): the rest are drawn as one of these. Each look is a bake and an upload.
	 */
	static constexpr int32 MaxVariantsPerMaterial = 16;

	/** The on-disk material a transient instance varies: its first ancestor that is not transient (itself when it is not transient). */
	static const UMaterialInterface* VariedMaterial(const UMaterialInterface* Material);

	/**
	 * Gather's stand-ins for capped instances (FMantlePlaceDependencies::CappedInstances), which MaterialKey follows; Gather clears them
	 * first, so they are the last gathered level's.
	 */
	static void SetVariantStandIn(const UMaterialInterface* Instance, UMaterialInterface* StandIn);
	static void ClearVariantStandIns();

	/** "sound:" + the object path (#324). */
	static FString SoundKey(const USoundBase* Sound);

	/** "skeletalmesh:" + the object path (#469). */
	static FString SkeletalMeshKey(const USkeletalMesh* Mesh);

	/** "weapon:/Game/MantleWeapons/" + the weapon builder's folder name (#789). */
	static FString WeaponKey(const FString& WeaponName);

	/**
	 * What keeps the built weapon WeaponName's settings file from publishing, as a clause following "The weapon 'X'": empty when it
	 * can. Unreadable text, and (#898) an extra part's model, (#905) the round's model (projectile.mesh) or an attack sound missing
	 * from the weapon's folder, or a sound that breaks the sound rule (CheckSoundRule). OutParts, when given, gets what the file names.
	 */
	static FString WeaponDocumentProblem(const FString& WeaponName, const FString& DocumentText, FMantleBuiltWeaponParts* OutParts = nullptr);

	/** "animclip:" + the sequence's object path + "@" + the mesh's (#469): a clip is sampled over one mesh's bones. */
	static FString ClipKey(const UAnimSequence* Sequence, const USkeletalMesh* Mesh);

	/**
	 * The one rule for a SkeletalMesh actor's component (#469), so Export, Check this place and the converter never
	 * disagree. Its skeletal mesh, and what it plays: in Use Animation Asset mode, its Animation Sequence (or none: the
	 * reference pose) with the component's Looping, Play Rate and Initial Position (not Playing holds the pose there,
	 * play rate 0); in Use Animation Blueprint mode with no Anim Class, the reference pose. False with OutWhy, a clause
	 * following the actor's name, and OutFix, the sentence saying what to do, when it has no mesh, plays an Animation
	 * Blueprint or a custom mode, plays an asset that is not an Animation Sequence (a montage, a blend space) or one made
	 * for another skeleton, or plays at a rate or from a position the place file cannot hold.
	 */
	static bool ReadSkeletalComponent(const USkeletalMeshComponent* Component, FMantleSkeletalPlayback& Out, FString& OutWhy, FString& OutFix);

	/** A skeletal mesh's material slots in the order its uploaded GLB lists its glTF materials (LOD 0's sections, first use). */
	static TArray<int32> SkeletalUploadSlots(const USkeletalMesh* Mesh);

	/** The material a skeletal mesh component's slot renders with: its override, else the mesh's, else Unreal's default surface material. */
	static UMaterialInterface* EffectiveSkeletalMaterial(const USkeletalMeshComponent* Component, int32 Slot);

	/**
	 * A skeletal mesh against placeAssets.skeletalMesh (#469): no render data, more bones, triangles (LOD 0) or material
	 * slots than it allows are errors (the cook refuses them). UsedBy is appended to the message.
	 */
	static void CheckSkeletalMesh(const USkeletalMesh* Mesh, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits, TArray<FMantleValidationIssue>& OutIssues);

	/** A sequence against placeAssets.animClip (#469): longer than it allows is an error. UsedBy is appended to the message. */
	static void CheckClip(const UAnimSequence* Sequence, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits, TArray<FMantleValidationIssue>& OutIssues);

	/**
	 * The one rule for a creator's own sound (#324), from what the editor knows about it without
	 * reading its samples, so Export, Check this place and the converter never disagree: a sound
	 * wave (not a Sound Cue, MetaSound or other graph, and not generated while the game runs) with
	 * imported audio, mono or stereo, recorded at a rate and no longer than limits.json
	 * placeAssets.sound allows. False with OutWhy, a clause that follows the sound's name ("is a
	 * Sound Cue, ..."), and OutFix, the sentence saying what to do. Library sounds never come here.
	 */
	static bool CheckSoundRule(const USoundBase* Sound, const FMantlePlaceAssetLimits& Limits, FString& OutWhy, FString& OutFix);

	/**
	 * The sound a placed sound publishes as (#818): a Sound Cue is a graph players' clients don't run, so it publishes as the
	 * first sound wave it plays that passes CheckSoundRule (else its first wave of any kind); any other sound is itself. Null
	 * for a Sound Cue that plays no sound wave at all.
	 */
	static const USoundBase* PublishedSound(const USoundBase* Sound);

	/** A sound wave's decoded size, what the place audio budget counts: frames x channels x 2 bytes, from its import metadata. */
	static int64 SoundDecodedBytes(const USoundWave* Sound);

	/**
	 * Check this place's place-wide sound rules (#324): the decoded audio of every distinct sound the
	 * level uploads within placeAssets.sound.maxPlaceDecodedBytes (an error), and a warning per sound
	 * with waveform edits made in Unreal, which are not published.
	 */
	static void CheckSounds(const FMantlePlaceDependencies& Dependencies, const FMantlePlaceAssetLimits& Limits, TArray<FMantleValidationIssue>& OutIssues);

	/**
	 * "decaltexture:" + color or normal + ":" + the object path (#472): the local key a decal's
	 * texture is gathered under. The converter maps it to its converted texture's content key
	 * (FMantlePlaceAssetSet::DecalTextures), which is what is uploaded and recorded.
	 */
	static FString DecalTextureKey(const UTexture* Texture, bool bNormal);

	/**
	 * The id written when no upload is known for Key (offline export, preview, Check): ast_u + the
	 * MD5 of the key. Schema-valid and stable, but not an asset the server holds, so a publish
	 * without F6's upload is refused as assets_missing rather than pointing at someone else's.
	 */
	static FString ProvisionalId(const FString& Key);

	/** True when Object is a Mantle library asset (it is published by its permanent id and never uploaded). */
	static bool IsLibraryAsset(const UObject* Object);

	/**
	 * The mesh's material slots in the order its uploaded GLB lists its glTF materials, which is
	 * the MRM2 slot order the cook gives them (F1/F2): distinct LOD 0 section slots, sections
	 * ordered by first vertex. materials[i] of an uploaded mesh is the effective material of slot
	 * UploadSlots(Mesh)[i]. Empty when the mesh has no render data.
	 */
	static TArray<int32> UploadSlots(const UStaticMesh* Mesh);

	/**
	 * Render LOD LODIndex of Mesh counted for the limits (the same counting Check this place and the publish use). False,
	 * with Out empty, when the mesh has no such LOD.
	 */
	static bool CountMeshLOD(const UStaticMesh* Mesh, int32 LODIndex, FMantleMeshLODCount& Out);

	/**
	 * The render LOD a place mesh is published from (#804): 0 when LOD 0 is within the triangle and vertex limits;
	 * otherwise the first lower LOD that is within both and draws with the same material slots as LOD 0 (it is then
	 * published as the mesh's LOD 0, the LODs after it as its lower LODs); INDEX_NONE when there is none, or the mesh has
	 * no render data. The creator's mesh is only read.
	 */
	static int32 PublishedLODIndex(const UStaticMesh* Mesh, const FMantlePlaceAssetLimits& Limits);

	/**
	 * The bytes of the GLB FMantleGlbWriter::WriteStatic writes for these LODs (LOD0 first), from counts alone: per vertex
	 * position, normal and tangent, UV0 (48 bytes), UV1 (8) and color (4) when present; 12 bytes a triangle; and the file's headers and
	 * JSON. Simple collision and screen sizes (a few hundred bytes) are not counted.
	 */
	static int64 EstimateStaticMeshGlbBytes(TConstArrayView<FMantleGlbLODSize> LODs);

	/**
	 * What Mesh will weigh once converted and uploaded, estimated from its render LODs the way the converter reads them (PublishedLODIndex,
	 * the lower LODs it keeps) rather than from its package file: a Nanite mesh's file holds its full-detail source and Nanite data, but
	 * the upload is its plain render LOD (its Nanite fallback). 0 when the mesh has no render data.
	 */
	static int64 EstimateUploadedMeshBytes(const UStaticMesh* Mesh, const FMantlePlaceAssetLimits& Limits);

	/**
	 * What a dedicated server will build of Mesh, for the server memory estimate before it is converted: its published LOD's vertices, and that
	 * LOD's triangles when the mesh has no simple collision (the converter's own rule). Both 0 when the mesh has no render data.
	 */
	static void EstimateServerMeshShape(const UStaticMesh* Mesh, const FMantlePlaceAssetLimits& Limits, int64& OutVertices, int64& OutCollisionTriangles);

	/** The material a slot renders with: the component's override, else the mesh's slot material, else Unreal's default surface material. */
	static UMaterialInterface* EffectiveMaterial(const UStaticMeshComponent* Component, int32 Slot);

	/**
	 * EffectiveMaterial for slot Slot of Mesh, the mesh the component publishes as: a part of a split mesh (FMantleSlotSplit) numbers its
	 * slots from 0, and the component's overrides are the whole mesh's, so the slot is looked up in the whole first. Any other mesh: as the overload above.
	 */
	static UMaterialInterface* EffectiveMaterial(const UStaticMeshComponent* Component, const UStaticMesh* Mesh, int32 Slot);

	/** The material a slot of Mesh renders with where no component overrides it: the mesh's slot material, else Unreal's default surface material. */
	static UMaterialInterface* MeshSlotMaterial(const UStaticMesh* Mesh, int32 Slot);

	/**
	 * The vertex colors of the LOD 0 sections of Mesh that draw slot Slot, as the material's Vertex Color node reads them (0 to 1), summed
	 * into OutSum with their vertex count in OutVertices: Component's painted colors (Override Vertex Colors) where it has them for every
	 * vertex, else the mesh's own, else white for each vertex. A section's vertices are sampled (at most 65,536) and the average counted for all.
	 * False, adding nothing, when the mesh has no render data or no such section.
	 */
	static bool SlotVertexColors(const UStaticMesh* Mesh, const UStaticMeshComponent* Component, int32 Slot, FVector4d& OutSum, double& OutVertices);

	/** What a gathered Script Asset's UsedBy names: "Script Assets". */
	static const TCHAR* ScriptAssetsLabel;

	/**
	 * The level's Script Assets (its Mantle Place Settings actor's list), loaded, in list order:
	 * unset entries skipped, and each asset once however often it is listed. Empty when the level
	 * has no settings actor.
	 */
	static TArray<FMantleScriptAsset> ScriptAssets(UWorld* World);

	/**
	 * The rules for one Script Asset beyond the ones placed content shares through Gather (mesh
	 * limits, material losses, the place's sound budget): it must load, be a static mesh, material or
	 * sound wave, and a sound must pass CheckSoundRule (library sounds excepted). False with
	 * OutProblem, a clause that follows "Script asset '<path>'", and OutRemedy. Export and Check both
	 * call this, so Check cannot pass an entry Publish refuses.
	 */
	static bool CheckScriptAsset(const FMantleScriptAsset& Asset, const FMantlePlaceAssetLimits& Limits, FString& OutProblem, FString& OutRemedy);

	/**
	 * What flattening Material loses, and what its bake depends on. Reads the graph; compiles nothing.
	 *
	 * #533 recognizes four patterns and carries them in the document instead of reporting their loss (each
	 * through reroutes only; any other shape is walked as before and warns):
	 * - uvPanning: Base Color, Normal or Emissive Color is a Texture Sample (or Texture Sample Parameter 2D)
	 *   whose UVs are a Panner with no Time or Speed input, over nothing or a Texture Coordinate on UV 0; the ORM
	 *   group (Roughness from G, Metallic from B or the constant 0, Ambient Occlusion from R or unconnected) is
	 *   one such sample. A panned base color on a masked or translucent material also needs its opacity to be
	 *   that sample's A.
	 * - wind: World Position Offset is a SimpleGrassWind call with constant WindIntensity and WindSpeed (0..4),
	 *   no AdditionalWPO, and a WindWeight of Vertex Color's R, 1 - TexCoord[0].G, or the constant 1.
	 * - worldAligned (opaque only): Base Color is WorldAlignedTexture's XYZ Texture, Normal WorldAlignedNormal's,
	 *   the ORM group channels of one WorldAlignedTexture's, all with one constant TextureSize (the same on every
	 *   axis, 1..100000) and ProjectionTransitionContrast (1..16), and no WorldPosition input; each other of those
	 *   outputs unconnected or a constant.
	 * - layerBlend (opaque only, not with the vertex-color tint): Base Color is a Lerp whose A and B are plain
	 *   samples on one UV and whose Alpha is one Vertex Color channel; Normal and the ORM group the same Lerp by
	 *   the same channel, or a plain sample (the layer then keeps the base's texture).
	 * At most one of wind, worldAligned and layerBlend is recognized (in that order).
	 */
	static FMantleMaterialAnalysis AnalyzeMaterial(const UMaterialInterface* Material);

	/**
	 * Whether Material would publish as a flat white card (FMantleMaterialAnalysis::UnpublishableWhy); OutWhy says why, phrased to
	 * follow "uses material 'X', which". Opaque, masked and surface-only materials return false without a graph walk.
	 */
	static bool UnpublishableMaterialWhy(const UMaterialInterface* Material, FString& OutWhy);

	/**
	 * True when Material publishes as Mantle's car paint (shading carPaint, #487): a surface
	 * material whose only shading model is Clear Coat, opaque and one-sided (the schema allows car
	 * paint on nothing else). Any other Clear Coat material keeps the SpecialShading loss.
	 */
	static bool PublishesAsCarPaint(const UMaterialInterface* Material);

	/**
	 * The base color a material shows, averaged over its base color picture (every pixel of a small one, a stride of a big one) times its base color factor,
	 * as sRGB. bOutPicture: it has a picture. False when the picture cannot be read (a format other than 8-bit color, no source data): its color is then unknown
	 * and a material is never taken for light on it. A material with no picture and no color is a plain white surface. Used to tell whether a paint color
	 * would tint a part (FMantleVehicleConverter::TakesTint).
	 */
	static bool BaseColorAverage(const UMaterialInterface* Material, FColor& OutColor, bool& bOutPicture);

	/**
	 * The two parts BaseColorAverage multiplies: the base color factor a material sets (a vector parameter, bOutHasFactor; white without) and its base color picture
	 * (nullptr without), found under the usual parameter names.
	 */
	static void BaseColorParts(const UMaterialInterface* Material, FLinearColor& OutFactor, bool& bOutHasFactor, UTexture*& OutPicture);

	/** The single base color a material shows without a picture: its factor, else the color its base material's Base Color input carries. False when neither is a single color. */
	static bool BaseColorValue(const UMaterialInterface* Material, FLinearColor& OutColor);

	/** The metallic and roughness a material renders with when single values give them (a constant or a scalar parameter). False when a picture or a graph drives either. */
	static bool SurfaceMetallicRoughness(const UMaterialInterface* Material, float& OutMetallic, float& OutRoughness);

	/**
	 * Material's car-paint finish. Clear coat and its roughness come from what feeds the material's
	 * Clear Coat inputs (a Constant, or a scalar parameter as the instance sets it), else from a
	 * parameter named ClearCoat / ClearCoatRoughness; the flakes from parameters named
	 * FlakeDensity, FlakeSize (cm) and FlakeTint. Spaced names ("Clear Coat") count too. Anything
	 * not found keeps the schema's default, except that a material with none of the three flake
	 * parameters gets flake density 0: a plain clear coat. Values are not clamped here; the
	 * document clamps.
	 */
	static FMantleCarPaintFinish CarPaintFinish(const UMaterialInterface* Material);

	/**
	 * #628: a transient copy of Material (its instance chain, base graph and the functions it calls) in which each per-instance
	 * node is replaced by a constant at a representative value, for the bake: Per Instance Random 0.5, Per Instance Custom Data
	 * its default value, Per Instance Fade Amount 1. The bake has no instance, so the nodes read 0 there, which blacks out a
	 * base color multiplied by Per Instance Random. Null when the material has none (or a chain this cannot copy: a dynamic
	 * instance); the copy lives as long as the pointer does, and the source is never touched.
	 */
	static TStrongObjectPtr<UMaterialInterface> NeutralizePerInstanceValues(const UMaterialInterface* Material);

	/**
	 * A transient copy of Material (its instance chain and base graph) whose base color is multiplied by max(Vertex Color, 1), which is
	 * 1: the look is unchanged, but the material now reads mesh data. GLTFExporter bakes a material on the card's own UVs only when it
	 * reads mesh data (vertex color, world position); one that reads only texture coordinates, such as a landscape material, bakes over
	 * UVs 0 to 1 whatever the card's, so a bake over a UV range (FMantleBakeSurface::UvRange) held one landscape quad stretched over the
	 * whole tile. Null when no copy can be made (a dynamic instance, or nothing connected to the base color or attributes).
	 * bEveryInput multiplies every connected input the bake reads (not only the base color): GLTFExporter passes an input wired straight
	 * from a texture through as that texture, on that texture's own UV set (TryGetSourceTexture), which a bake laid out by its own UVs
	 * (FMantleBakeSurface::Mesh) must not have: every input is then drawn into the layout.
	 */
	static TStrongObjectPtr<UMaterialInterface> ReadsVertexColorCopy(const UMaterialInterface* Material, bool bEveryInput = false);

	/**
	 * A1: a transient copy of a decal material (Material Domain: Deferred Decal; its instance chain, with every parameter it sets) with the
	 * surface domain and the same blend mode, for the bake: the engine's bake of a decal material comes out blank (with Substrate on, only
	 * a decal's Front Material is an active input), where its surface copy bakes its Base Color with Opacity in alpha, and its Normal. The
	 * nodes that have a value only inside a decal are made constants: Decal Lifetime Opacity 1, Decal Mipmap Level and Decal Derivative 0.
	 * Null for any other material, or a chain this cannot copy (a dynamic instance); the source is never touched.
	 */
	static TStrongObjectPtr<UMaterialInterface> DecalSurfaceCopy(const UMaterialInterface* Material);

	/**
	 * A1: whether Material's bake must read its opacity through a Masked copy (OpacityAsMaskCopy). Under Substrate's adaptive GBuffer (the
	 * engine's default, r.Substrate.ProjectGBufferFormat 1; bAdaptiveGBuffer: Substrate on and its blendable GBuffer off), the engine's bake
	 * exports a translucent material's Opacity flat (ExportMaterialProxy, SME_Opacity), so a decal's or a cutout card's shape is lost, where a
	 * Masked material's Opacity Mask keeps its values. True for a Translucent material whose Opacity varies over the surface (connected, and
	 * not a constant or a scalar parameter), and not water, glass, a material on material attributes or one that does not publish.
	 */
	static bool BakesOpacityAsMask(const UMaterialInterface* Material, const FMantleMaterialAnalysis& Analysis, bool bAdaptiveGBuffer);

	/**
	 * A1: a transient copy of Material (its instance chain and base graph) set to Masked, its Opacity Mask fed what feeds its Opacity, for
	 * the bake only: the bake then holds the opacity in its base color's alpha, and the material publishes see-through as it is. Null for a
	 * material on material attributes, or when an instance in its chain overrides the blend mode (the copy could not change it).
	 */
	static TStrongObjectPtr<UMaterialInterface> OpacityAsMaskCopy(const UMaterialInterface* Material);

	/** The sentence Check and the converter give a material whose bake averaged its per-instance variation, following "Material 'M_X': ". */
	static FString DescribePerInstanceVariation();

	/** The plain sentence Check this place shows for one loss, following "Material 'M_X': ". */
	static FString DescribeLoss(EMantleMaterialLoss Loss, const FMantleMaterialAnalysis& Analysis);

	/**
	 * A mesh against placeAssets.staticMesh: over the triangle, vertex or section limit, or without
	 * render data, is an error (the cook refuses it); Nanite is a warning (it exports as its
	 * fallback mesh). UsedBy is appended to the message.
	 *
	 * #804: over the triangle or vertex limit is not an error when a smaller version can be published instead, which
	 * is a warning saying so: the mesh's first lower LOD that fits (PublishedLODIndex), else a transient copy reduced
	 * with the editor's mesh reduction (FMantleMeshReduce::ReducedCopy). The creator's mesh is never changed. It is an
	 * error only when neither is possible.
	 */
	static void CheckMesh(const UStaticMesh* Mesh, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits, TArray<FMantleValidationIssue>& OutIssues);

	/**
	 * A material's flattening losses, one warning each, and a warning per texture over the size cap
	 * ("downscaled to 2048" plus a superscript two). Never an error. Textures already in
	 * ReportedTextures are not repeated; the ones reported are added.
	 */
	static void CheckMaterial(const UMaterialInterface* Material, const FString& UsedBy, const FMantlePlaceAssetLimits& Limits,
		TArray<FMantleValidationIssue>& OutIssues, TSet<const UTexture*>* ReportedTextures = nullptr);

	/**
	 * Every material that does not compile for the shader platform the publish bake draws on is an error, with Unreal's own messages: Unreal draws its grey
	 * checkerboard in place of such a material, so publish would bake the checkerboard. Works headless (-nullrhi), where the engine
	 * never compiles on its own: the materials are translated and their shaders compiled here, once per base material however many
	 * instances use it. A failing base material is one issue, naming the instances and actors that reach it.
	 */
	static void CheckMaterialsCompile(const TArray<FMantleGatheredMaterial>& Materials, TArray<FMantleValidationIssue>& OutIssues);

	/** Check this place's part for uploaded assets: every gathered mesh and material checked once, however many actors use it. */
	static void CheckLevel(UWorld* World, TArray<FMantleValidationIssue>& OutIssues);

	/** "used by 'Crate' and 3 more", or empty. */
	static FString DescribeUsers(const TArray<FString>& UsedBy);

	/** A texture's pixel size: its source when it has one, else its platform data. */
	static FIntPoint TextureSize(const UTexture* Texture);

	/**
	 * The one texture-size rule (#452): the size a texture of Size publishes at, Size itself when its
	 * longest side is within MaxTextureSize, else scaled down, aspect kept, so that side is MaxTextureSize.
	 * Only uploaded materials are held to it; a library material is Mantle's own cooked asset and never uploaded.
	 */
	static FIntPoint PublishedTextureSize(FIntPoint Size, int32 MaxTextureSize);

	/**
	 * The one message for that rule, shared by Check this place and the converter: false when Size fits,
	 * else true with OutIssue the warning (never an error) "<What> is WxH; it is downscaled to ... when published.".
	 */
	static bool TextureDownscaleIssue(const FString& What, FIntPoint Size, int32 MaxTextureSize, FMantleValidationIssue& OutIssue);
};
