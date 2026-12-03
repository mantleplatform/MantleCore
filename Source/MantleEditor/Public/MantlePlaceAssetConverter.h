// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleApiClient.h"
#include "MantleGlbWriter.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceMaterial.h"
#include "MantlePlaceValidator.h"
#include "MantleVehicleCollision.h"
#include "MantleVehicleSource.h"

class AActor;
class FJsonObject;
class FMantleMeshLumenJob;
class UAnimSequence;
class UMantleVehicleSource;
class UMaterialInterface;
class USkeletalMesh;
class USoundWave;
class UStaticMesh;
class UWorld;
struct FMantleTerrainSource;

// EMantlePlaceTextureSlot (schema/material.schema.json's four texture slots, then a layer blend's three, #533) is
// MantleRuntime's, from MantlePlaceMaterial.h: one definition, so a unity blob that sees both headers still compiles.

/**
 * One upload's place in the order the upload queue sends them (F4 #338): textures, then materials
 * (which name texture ids), then meshes, then skeletal meshes and their clips (#469), then sounds (#324)
 * and terrain heightfields (#466), which nothing depends on, then creator vehicles (#435), last, whose
 * documents name their materials' ids.
 */
enum class EMantlePlaceUploadStage : uint8
{
	Texture,
	Material,
	Mesh,
	SkeletalMesh,
	AnimClip,
	Sound,
	/** A landscape's heights; its weightmap is a texture and goes with the textures. */
	Heightfield,
	/** A creator vehicle (#435): its document names its materials' ids, so it goes after everything else. */
	Vehicle,
	/** A creator weapon (#789): its document names its skeletal mesh's and materials' ids, so it goes after them. */
	Weapon,
	/** A creator wheel: its document names its static mesh's and materials' ids, so it goes after them. */
	Wheel,
	/** A Custom avatar (#326): its document names its skeletal mesh's, materials' and clips' ids, so it goes after them. */
	CustomAvatar,
	/** An animation pack (#333 G10): its document names its clips' ids, so it goes after them. */
	AnimPack,
	/** A cell file of the place's scenery (large places): it names assets by id only, uploaded by a queue of its own after them. */
	Cell,
	/** The cell index: it names the cell files' uploaded ids, so it goes after them. */
	CellIndex
};

/** A uploaded asset as the upload queue recorded it: what the exporter writes for its local key. */
struct MANTLEEDITOR_API FMantlePlaceUploadedRef
{
	/** ast_u + 32 hex digits. */
	FString Id;

	/** "sha256:" + hex of the uploaded bytes (the API's content address, and the manifest's hash). */
	FString Hash;

	int64 Bytes = 0;
};

/** One texture slot's own UV transform in a material document (uvTransforms, #471; glTF KHR_texture_transform). */
struct MANTLEEDITOR_API FMantlePlaceDocumentUvTransform
{
	double Offset[2] = { 0.0, 0.0 };
	double Scale[2] = { 1.0, 1.0 };

	/** Radians; written wrapped into a half turn either way. */
	double Rotation = 0.0;
};

/** One water normal layer in a material document (water.normal, water.normal2, #628): space, tiling or world size, and panning. */
struct MANTLEEDITOR_API FMantlePlaceDocumentWaterNormal
{
	/** Space world (worldSizeCm a repeat) rather than uv (the mesh's first UV set, Tiling repeats across it). */
	bool bWorld = false;
	double Tiling[2] = { 1.0, 1.0 };
	double WorldSizeCm = 100.0;

	/** Repeats a second. */
	double Panning[2] = { 0.0, 0.0 };

	/** The schema's defaults: uv, tiling 1 by 1, still. */
	bool IsDefault() const
	{
		return !bWorld && Tiling[0] == 1.0 && Tiling[1] == 1.0 && Panning[0] == 0.0 && Panning[1] == 0.0;
	}
};

/**
 * A material flattened to schema/material.schema.json (v1), with textures named by the local key
 * of a converted texture until they have ids. ToJson writes the uploaded document once every
 * texture it names has an id.
 */
struct MANTLEEDITOR_API FMantlePlaceMaterialDocument
{
	/**
	 * opaque | mask | blend | additive (#628). Additive writes only what it reads: emissiveFactor, emissiveStrength, the
	 * emissive slot's texture, transform and pan, doubleSided and the shared uvScale and uvOffset (the schema: baseColor,
	 * metallic, roughness, orm and normal do nothing on it).
	 */
	FString AlphaMode = TEXT("opaque");
	double AlphaCutoff = 0.5;
	bool bDoubleSided = false;
	double BaseColorFactor[4] = { 1.0, 1.0, 1.0, 1.0 };
	double MetallicFactor = 1.0;
	double RoughnessFactor = 1.0;
	double EmissiveFactor[3] = { 0.0, 0.0, 0.0 };
	double EmissiveStrength = 1.0;

	/**
	 * rim (F4): an additive document's Fresnel rim glow, color x strength x pow(1 - N dot V, power) on top of the glow (FMantleRimGlow).
	 * Color 0..1 each, strength 0..100, power 0..64; written only when bRim and the document is written additive.
	 */
	bool bRim = false;
	double RimColor[3] = { 0.0, 0.0, 0.0 };
	double RimStrength = 1.0;
	double RimPower = 5.0;

	double UvScale[2] = { 1.0, 1.0 };
	double UvOffset[2] = { 0.0, 0.0 };

	/**
	 * #471's keys, each written only away from its default, so a material without them keeps its bytes
	 * (and stays on M_MantlePlace). Slot (baseColor, normal, orm, emissive) to its own UV transform, for
	 * a slot whose transform differs from UvScale/UvOffset.
	 */
	TMap<FString, FMantlePlaceDocumentUvTransform> UvTransforms;
	double NormalScale = 1.0;
	double OcclusionStrength = 1.0;
	/** 0 or 1. */
	int32 OcclusionUV = 0;
	/** none | multiplyBaseColor. */
	FString VertexColor = TEXT("none");

	/**
	 * #533's keys, each written only when set, so a material without them keeps its bytes. Slot (baseColor,
	 * normal, orm, emissive) to its pan in UV units a second (X u, Y v); a zero pan is not written.
	 */
	TMap<FString, FVector2D> UvPanning;

	/** wind: intensity and speed 0..4, weight vertexColorR | uvV | uniform. */
	bool bWind = false;
	double WindIntensity = 0.0;
	double WindSpeed = 0.0;
	FString WindWeight = TEXT("uniform");

	/** worldAligned: tile size 1..100000 cm, sharpness 1..16. */
	bool bWorldAligned = false;
	double TileSizeCm = 100.0;
	double Sharpness = 1.0;

	/** layerBlend: channel r | g | b | a and the layer's base color factor; its textures are Textures' layer keys. */
	bool bLayerBlend = false;
	FString LayerChannel = TEXT("r");
	double LayerBaseColorFactor[4] = { 1.0, 1.0, 1.0, 1.0 };

	/**
	 * foliage (#628): Two Sided Foliage shading on a masked, two-sided document; goes with wind. Tint 0..1 each,
	 * strength 0..4, vertex-color weight 0..1; written only when the document is masked and two-sided.
	 */
	bool bFoliage = false;
	double FoliageTint[3] = { 1.0, 1.0, 1.0 };
	double FoliageStrength = 1.0;
	double FoliageVertexColorWeight = 0.0;

	/**
	 * water (#628): Single Layer Water on its own master, an opaque document. It writes only baseColorFactor (the surface
	 * color), roughnessFactor, normalScale, textures.normal and the water object (the schema: no baseColor, orm or
	 * emissive texture, vertex color, occlusion, metallic, emissive, uvScale, uvOffset, uvTransforms or uvPanning on
	 * it), so a document that is not written as water keeps all of those for the client that cannot read the key
	 * (FMantleTargetFeatures::DowngradeMaterial). Coefficients are per centimeter, 0..1; phase g -1..1. The first
	 * normal map is Textures["normal"] with WaterNormal's layout; the second (when there is one) is
	 * Textures["waterNormal2"] with WaterNormal2's.
	 */
	bool bWater = false;
	double WaterScattering[3] = { 0.002, 0.002, 0.002 };
	double WaterAbsorption[3] = { 0.02, 0.007, 0.005 };
	double WaterPhaseG = 0.0;
	double WaterColorScaleBehindWater = 1.0;
	FMantlePlaceDocumentWaterNormal WaterNormal;
	FMantlePlaceDocumentWaterNormal WaterNormal2;

	/**
	 * Slot (baseColor, normal, orm, emissive) to a converted texture's key; a layer blend's slots under
	 * SlotName's layerBaseColor, layerNormal and layerOrm (written inside layerBlend, #533), and water's second normal
	 * under waterNormal2 (written as water.normal2.texture, #628).
	 */
	TMap<FString, FString> Textures;

	/**
	 * Shading carPaint and its finish (#487): the source material is Clear Coat, opaque and
	 * one-sided. Written only when true (and the document is opaque and one-sided), so every
	 * other document is byte-identical to one written before car paint existed.
	 */
	bool bCarPaint = false;
	FMantleCarPaintFinish CarPaint;

	/**
	 * The material asset's bytes: a closed JSON object, keys in a fixed order, numbers rounded, so
	 * the same material always hashes the same. False (and nothing written) when a texture has no
	 * id in TextureIds or an id is not ast_u + 32 hex.
	 */
	bool ToJson(const TMap<FString, FString>& TextureIds, FString& OutJson, FString& OutError) const;

	/** The same with texture keys in place of ids: what the conversion cache stores. */
	FString ToTemplateJson() const;
	static bool FromTemplateJson(const FString& Json, FMantlePlaceMaterialDocument& Out);

	/** The schema's slot name for Slot; layerBaseColor, layerNormal or layerOrm for a layer blend's (the keys Textures holds them under). */
	static const TCHAR* SlotName(EMantlePlaceTextureSlot Slot);

	/** #533: whether the document sets any of uvPanning, wind, worldAligned, layerBlend and (#628) foliage and water. */
	bool HasFidelity2() const { return UvPanning.Num() > 0 || bWind || bWorldAligned || bLayerBlend || bFoliage || bWater; }

	/** The document is written with the water key (#628): water, opaque. */
	bool WritesWater() const { return bWater && AlphaMode == TEXT("opaque") && !bCarPaint; }

	/** The document is written with the foliage key: wind-driven foliage, masked and two-sided only. */
	bool WritesFoliage() const { return bFoliage && AlphaMode == TEXT("mask") && bDoubleSided && !bWorldAligned && !bLayerBlend; }

	/** The document is written as alphaMode additive (#628): emissive-driven, nothing of its base color. */
	bool WritesAdditive() const { return AlphaMode == TEXT("additive") && !bCarPaint; }
};

/**
 * #533: what ConvertMaterial hands MaterialFromGltf beyond GLTFExporter's glTF: the graph's vertex-color tint
 * (#471) and FMantleMaterialFidelity2 with its source textures already read.
 */
struct MANTLEEDITOR_API FMantleMaterialExtras
{
	/** FMantleBakeSurface::bTintMask: the base color picture is published as a light gray mask (FMantlePlaceAssetConverter::NormalizeTintMask). */
	bool bTintMask = false;

	/** FMantleMaterialAnalysis::bVertexColorTintsBaseColor. */
	bool bVertexColorTintsBaseColor = false;

	/** The recognized patterns (FMantlePlaceAssets::AnalyzeMaterial); its texture pointers are not read here. */
	FMantleMaterialFidelity2 Fidelity;

	/**
	 * Per slot (base color, normal, ORM, emissive, then the layer's base color, normal, ORM): the image a
	 * source slot publishes instead of GLTFExporter's bake (PNG; a normal map in glTF's green-up convention),
	 * and a name for messages, then water's second normal map (#628, EMantlePlaceTextureSlot::WaterNormal2, slot 7).
	 * Empty where the slot keeps the bake.
	 */
	TArray<uint8> SourceImages[8];
	FString SourceNames[8];

	/**
	 * The graph's own cut-out threshold for a masked material: its scalar parameter "Alpha Threshold" when it is set between 0 and 1
	 * (a master such as a foliage branch material applies the threshold in its graph and leaves the material's Opacity Mask Clip
	 * Value at 0), else 0. Used only when GLTFExporter's alphaCutoff is 0 (FMantlePlaceAssetConverter::ResolveMaskCutoff).
	 */
	double SourceAlphaThreshold = 0.0;
};

/** One texture file ready to upload: PNG or JPEG, at most the texture size and byte caps. */
struct MANTLEEDITOR_API FMantleConvertedTexture
{
	/** "texture:" + role + ":" + the bytes' SHA-256: equal pixels in the same role are one upload. */
	FString Key;

	/** For messages: the Unreal texture (or the bake) and where it is used, e.g. "T_Crate_D (base color of MI_Crate)". */
	FString Name;

	/** color | normal | data: the upload's role option (F9 #343), which picks the GPU format. */
	FString Role;

	/** png | jpeg. */
	FString Format;

	int32 Width = 0;
	int32 Height = 0;
	TArray<uint8> Bytes;

	/** "sha256:" + hex of Bytes. */
	FString Hash;
};

/** One material, flattened. */
struct MANTLEEDITOR_API FMantleConvertedMaterial
{
	/** FMantlePlaceAssets::MaterialKey. */
	FString Key;
	FString Name;
	FString Path;
	FMantlePlaceMaterialDocument Document;
	bool bFromCache = false;
};

/** One static mesh, as its upload GLB. */
struct MANTLEEDITOR_API FMantleConvertedMesh
{
	/** FMantlePlaceAssets::MeshKey. */
	FString Key;
	FString Name;
	FString Path;

	/** Epic's glTF convention, render vertices and triangles in their own order, one glTF material per slot, no images. */
	TArray<uint8> Bytes;
	FString Hash;

	/** Per glTF material (= MRM2 slot): the mesh's own material slot, and its section name. */
	TArray<int32> Slots;
	TArray<FString> SectionNames;

	/** LOD0's. */
	int32 Triangles = 0;
	int32 Vertices = 0;

	/** #470: the LODs the GLB carries (LOD0 included), and its simple collision's shapes (0: the client collides with the triangles). */
	int32 LODs = 1;
	int32 CollisionShapes = 0;

	/**
	 * #149: the mesh's Lumen side file (FMantleMeshLumenFile, MLD1, baked from LOD0 by FMantleMeshLumenBake), uploaded as an
	 * asset of kind lumen beside the mesh and named by its manifest entry, and its hash. Empty when it has none, with the
	 * reason in LumenNone (what Check this place reports for a level that asks for Lumen).
	 */
	TArray<uint8> Lumen;
	FString LumenHash;
	FString LumenNone;

	/** The upload key of the Lumen side file: the mesh's own key, marked. */
	FString LumenKey() const { return Key + TEXT("#lumen"); }

	/**
	 * Stage N: the mesh's Nanite side file as it is uploaded: the MNZ2 container (a zlib stream per piece) of the MND1 that FMantleMeshNaniteBake baked
	 * from the mesh the converter was given (the creator's full-detail model, whatever the GLB had to drop), at most
	 * FMantleMeshNaniteFile::MaxUploadBytes (a bigger model is baked coarser, never refused). Empty when it has none, with the reason
	 * in NaniteNone (a phrase finishing "so players see its plain model: ..."; a Check warning says it too). NaniteHash is the hash of
	 * these bytes, which the local cache checks and the place file lists until the upload gives the file its own.
	 */
	TArray<uint8> Nanite;
	FString NaniteHash;
	FString NaniteNone;

	/** The upload key of the Nanite side file: the mesh's own key, marked. */
	FString NaniteKey() const { return Key + NaniteKeySuffix(); }
	static const TCHAR* NaniteKeySuffix() { return TEXT("#nanite"); }
	static bool IsNaniteKey(const FString& UploadKey) { return UploadKey.EndsWith(NaniteKeySuffix(), ESearchCase::CaseSensitive); }

	bool bFromCache = false;
};

/**
 * One creator sound (#324), as its upload: a canonical WAV (RIFF/WAVE, format 1 PCM, 16-bit, mono
 * or stereo, a 44-byte header and nothing else), which the cook worker parses into MAU1.
 */
struct MANTLEEDITOR_API FMantleConvertedSound
{
	/** FMantlePlaceAssets::SoundKey. */
	FString Key;
	FString Name;
	FString Path;

	TArray<uint8> Bytes;
	FString Hash;

	int32 SampleRate = 0;
	int32 Channels = 0;
	int32 Frames = 0;
};

/**
 * One skeletal mesh on its own skeleton (#469), as its upload: LOD 0 as a skinned GLB in Epic's glTF convention, every
 * bone of its reference skeleton a joint, at most eight influences a vertex (#484), one glTF material per slot in the order
 * sections first use them. The cook worker writes MSK1 role 3 from it.
 */
struct MANTLEEDITOR_API FMantleConvertedSkeletalMesh
{
	/** FMantlePlaceAssets::SkeletalMeshKey. */
	FString Key;
	FString Name;
	FString Path;

	TArray<uint8> Bytes;
	FString Hash;

	/** Per glTF material (= MSK1 section): the mesh's own material slot. */
	TArray<int32> Slots;

	int32 Bones = 0;
	int32 Triangles = 0;

	/** Its skeleton's hash (FMantleSkeletonHash): what its clips must carry. */
	FString SkeletonHash;
};

/**
 * One animation clip for a place skeletal mesh (#469), as its upload: MAN1 sampled at FMantlePlaceAssetLimits::ClipFrameRate
 * over the bones of the mesh it plays on, carrying that mesh's bone table and its hash. One per (sequence, mesh).
 */
struct MANTLEEDITOR_API FMantleConvertedClip
{
	/** FMantlePlaceAssets::ClipKey. */
	FString Key;
	FString Name;
	FString Path;

	TArray<uint8> Bytes;
	FString Hash;

	int32 Frames = 0;
	int32 Tracks = 0;
	FString SkeletonHash;
};

/** A landscape (#466) as its upload: its heights as MHF1, and the key of its weightmap texture when it has one. */
struct MANTLEEDITOR_API FMantleConvertedHeightfield
{
	/** FMantleTerrainExport::HeightfieldKey. */
	FString Key;
	FString Name;
	FString Path;

	TArray<uint8> Bytes;
	FString Hash;

	int32 Width = 0;
	int32 Height = 0;

	/** FMantleTerrainExport::WeightmapKey, the key of its texture in Textures; empty with one layer. */
	FString WeightmapKey;
};

/** A Mantle Voxel World's blocks (#168 step 6) as their upload: the MBW1 file it holds, uploaded with the heightfields (nothing names it but the place). */
struct MANTLEEDITOR_API FMantleConvertedVoxelWorld
{
	/** AMantleVoxelWorldActor::WorldKey. */
	FString Key;
	FString Name;
	FString Path;

	TArray<uint8> Bytes;
	FString Hash;
};

/**
 * One creator vehicle (#435), ready but for its materials' ids: the body as it uploads (LOD0 with its tires
 * merged) and the vehicle document without materials. FMantlePlaceAssetSet::VehicleBytes writes the upload once
 * every section's material has an id.
 */
struct MANTLEEDITOR_API FMantleConvertedVehicle
{
	/** FMantleVehicleConverter::VehicleKey. */
	FString Key;
	FString Name;
	FString Path;

	/**
	 * The file name (no folders) the body skeletal mesh was imported from, cleaned (FMantleProvenance::ImportFilenameOf); empty
	 * when it has none. A public library publish sends it with Path as the item's provenance (#614 stage 7).
	 */
	FString ImportFilename;

	FMantleGlbMesh Body;

	/** Its lower LODs (FMantleVehicleBodyLODs: limits.json lods, vehicle_body), uploaded after Body; empty when none could be made. */
	TArray<FMantleGlbMesh> LowerLODs;
	TSharedPtr<FJsonObject> Document;

	/** A body section (glTF material name) to its material's FMantlePlaceAssets::MaterialKey; library materials are left out. */
	TMap<FString, FString> SectionMaterialKeys;

	/**
	 * A body section (glTF material name) to the built-in material the converter gives it (FMantleVehicleBuiltInMaterials: ast_mat_glass, ast_mat_rubber, ast_mat_chrome,
	 * ast_mat_light_lens, ast_mat_carbon), because the section is glass, a tire, chrome, carbon fiber or a lamp. Nothing uploads for it; the document names the built-in id.
	 */
	TMap<FString, FString> BuiltInSections;

	/**
	 * Its liveries (#488), in order: each one's gathered key (FMantleVehicleConverter::LiveryTextureKeys), which
	 * FMantlePlaceAssetSet::DecalTextures maps to the converted texture that uploads it. The textures upload first.
	 */
	TArray<FString> LiveryTextureKeys;

	/** One attached part (#435 item 2) as it uploads: its mesh's key and each upload slot's material key. */
	struct FPart
	{
		/** FMantlePlaceAssets::MeshKey: converted and uploaded as a mesh is, before the vehicle. */
		FString MeshKey;
		FName Bone;
		FTransform Transform;
		/** FMantlePlaceAssets::UploadSlots order; empty for a slot drawn with Mantle's default surface (a library material). */
		TArray<FString> MaterialKeys;
		/** Same length as MaterialKeys: the built-in material id an upload slot is given (its MaterialKeys entry is then empty), else empty. */
		TArray<FString> BuiltInIds;
		/** The upload slots that wear the vehicle's paint (FMantleVehicleConverter::PartUploadPaintSlots). */
		TArray<int32> PaintSlots;
		/** The upload slots that wear one of the paint's other layers (FMantleVehicleConverter::PartUploadLayerSlots). */
		TArray<FMantleVehicleSourcePartLayerSlots> LayerSlots;
	};

	/** Its attached parts (#435 item 2), in the source's order. */
	TArray<FPart> Parts;

	/**
	 * Its attached parts' collision triangles (FMantleVehicleCollision), written into the vehicle's upload so the car's shape for characters and weapons has them
	 * without a server loading any part mesh; empty for a car with no parts off the wheels.
	 */
	FMantleVehicleCollision Collision;

	/**
	 * Its horn's sound (#546): FMantlePlaceAssets::SoundKey, converted and uploaded as a SoundEmitter's sound is, before the
	 * vehicle; empty for none (a car then plays Mantle's built-in horn).
	 */
	FString HornSoundKey;

	/**
	 * Its library card's picture (#821): the key of the texture upload that carries UMantleVehicleSource::ThumbnailPng (a 512 x 512 PNG, no role, so the backend keeps
	 * it as it is), converted and uploaded with the other textures, before the vehicle. Empty for a vehicle with no picture. The library item names it as its thumbnail.
	 */
	FString ThumbnailKey;

	int32 Triangles = 0;
};

/**
 * One creator weapon (#789), ready but for its ids: the weapon builder's settings file as text, the key of its 3D model and the
 * material of each of the model's upload slots, and (#898) its extra parts' and attack sounds' keys. FMantlePlaceAssetSet::WeaponBytes
 * writes the upload once they have ids.
 */
struct MANTLEEDITOR_API FMantleConvertedWeapon
{
	/** FMantlePlaceAssets::WeaponKey. */
	FString Key;
	FString Name;

	/** /Game/MantleWeapons/<Name>: what its library item is remembered under. */
	FString Path;

	/** The file name the 3D model was imported from, cleaned; empty when it has none (a public library publish sends it as provenance). */
	FString ImportFilename;

	/** #124: the key of the texture upload that carries its library picture (a 512 x 512 PNG, no role); empty for none. The library item names it as its thumbnail. */
	FString ThumbnailKey;

	/** The settings file, as the weapon builder wrote it. */
	FString DocumentText;

	/** FMantlePlaceAssets::SkeletalMeshKey of its 3D model, converted and uploaded as a place skeletal mesh is. */
	FString MeshKey;

	/** One per upload slot of the model, in slot order: the key of its material, always uploaded (#892: the weapon cook takes no library id). */
	struct FSlot
	{
		FString MaterialKey;
	};
	TArray<FSlot> Slots;

	/**
	 * #898: one per attachments[] entry of the settings file, in order: the key of its model (FMantlePlaceAssets::MeshKey or
	 * SkeletalMeshKey), converted and uploaded as a place mesh or skeletal mesh is, and its upload slots' materials as Slots holds the weapon's.
	 */
	struct FAttachment
	{
		FString MeshKey;
		TArray<FSlot> Slots;
	};
	TArray<FAttachment> Attachments;

	/** #905: projectile.mesh's model (a launcher's round, an arrow) and its slots' materials, as an extra part's; MeshKey empty when the
	 *  file names none. WeaponBytes writes projectile.mesh and projectile.materials by uploaded id. */
	FAttachment Projectile;

	/** #898: FMantlePlaceAssets::SoundKey of the attack sounds (sounds.fire, sounds.fireSuppressed), empty for one the file leaves. */
	FString FireSoundKey;
	FString FireSuppressedSoundKey;

	/** mantle #333: slot name (hold, use, equip, putAway) and the key of the animclip upload (FMantlePlaceAssetSet::Clips) that clips.<slot> names. */
	TArray<TPair<FString, FString>> ClipKeys;
};

/**
 * One creator wheel (the wheel publish), ready but for its ids: its measured size, the key of its static mesh, the key of the material
 * of each of the mesh's upload slots and which of those slots wear the wheels paint layer. FMantlePlaceAssetSet::WheelBytes writes the
 * upload (FMantleWheelDocument::Build) once they have ids.
 */
struct MANTLEEDITOR_API FMantleConvertedWheel
{
	/** The wheel publish's key. */
	FString Key;
	FString Name;

	/** /Game/MantleWheels/<Name>: what its library item is remembered under. */
	FString Path;

	/** The file name the 3D model was imported from, cleaned; empty when it has none. */
	FString ImportFilename;

	/** FMantlePlaceAssets::MeshKey of its model, converted and uploaded as a place mesh is. */
	FString MeshKey;

	/** One per upload slot of the model, in slot order: the key of its material, always uploaded. */
	TArray<FString> MaterialKeys;

	/** cm, as FMantleWheelItem measured them. */
	double ReferenceRadius = 0.0;
	double ReferenceWidth = 0.0;

	/** Indexes into MaterialKeys of the slots that wear the car's wheels paint layer. */
	TArray<int32> WheelSlots;

	/** The key (FMantlePlaceAssetSet::AddTexture) of the wheel's library picture, uploaded beside it; empty when it has none. */
	FString ThumbnailKey;
};

/**
 * One Custom avatar (#326), ready but for its ids: the key of its body (a place skeletal mesh on its own skeleton), of each slot's
 * material, and of each clip (a place animclip, FMantleConvertedClip) by slot and by extra name. FMantlePlaceAssetSet::CustomAvatarBytes
 * writes its document (FMantleCustomAvatar::WriteDocument) once they have ids.
 */
struct MANTLEEDITOR_API FMantleConvertedCustomAvatar
{
	/** The publish's key. */
	FString Key;
	FString Name;

	/** /Game/MantleCustomAvatars/<Name>: what its library item is remembered under. */
	FString Path;

	/** The file name the model was imported from, cleaned; empty when it has none. */
	FString ImportFilename;

	/** FMantlePlaceAssets::SkeletalMeshKey of its body, and one material key per upload slot, in slot order. */
	FString MeshKey;
	TArray<FString> MaterialKeys;

	/** Each filled slot's clips' keys (FMantleConvertedClip::Key), in the order the creator gave them. */
	TArray<TPair<FName, TArray<FString>>> SlotClipKeys;

	/** Extra clips by name and key. */
	TArray<TPair<FString, FString>> ExtraClipKeys;

	/** Measured speeds (cm/s) by slot, from the clip step or typed by the creator. */
	TMap<FName, double> Speeds;

	/** Bone names, None for unset. */
	FName EyeBone;
	FName HeadBone;
	FName JawBone;
	FName UpperBodyBone;

	/** The key of its library picture's texture upload; empty when it has none. */
	FString ThumbnailKey;
};

/**
 * One animation pack (#333 G10), ready but for its ids: each clip's name, the key of its animclip upload (FMantleConvertedClip::Key) and
 * its skeleton field ("uefn" or a skeleton hash). FMantlePlaceAssetSet::AnimPackBytes writes its document (FMantleAnimPack::WriteDocument)
 * once the clips have ids.
 */
struct MANTLEEDITOR_API FMantleConvertedAnimPack
{
	struct FEntry
	{
		FString Name;
		FString ClipKey;
		FString Skeleton;
	};

	/** The publish's key. */
	FString Key;
	FString Name;

	/** /Game/MantleAnimPacks/<Name>: what its library item is remembered under. */
	FString Path;

	/** The clips, in the order the creator gave them. */
	TArray<FEntry> Entries;
};

/** One file for the upload queue (F4 #338): its kind and options, bytes, content address, and the Unreal asset to name in messages. */
struct MANTLEEDITOR_API FMantlePlaceUpload
{
	FString Key;
	EMantlePlaceUploadStage Stage = EMantlePlaceUploadStage::Texture;
	FMantleAssetUploadOptions Options;
	TArray<uint8> Bytes;
	FString Hash;

	/** The Unreal asset, never an id or a hash (F6 #340's rule for messages). */
	FString SourceName;

	/**
	 * #804: where the bytes are when they are not in Bytes (the publish spilled them to disk, FMantlePlacePublishSession::FTiming),
	 * and their size. The upload queue reads the file when it sends. Empty for an upload that holds its bytes.
	 */
	FString File;
	int64 FileSize = 0;
};

/** #804: a converted file written to disk (FMantlePlaceAssetSet::SpillBytes): where, and its size. */
struct MANTLEEDITOR_API FMantleSpilledFile
{
	FString Path;
	int64 Size = 0;
};

/**
 * Everything a level needs uploaded, converted (F5 #339). This is the seam between the three Fab
 * tickets: F5 fills the meshes, materials and textures; the upload queue (F4 #338) takes
 * TakeUploads stage by stage and records each result with RecordUpload; the exporter (through
 * FMantleExportOptions::Assets) writes the recorded ids into the place file and its assets[].
 */
struct MANTLEEDITOR_API FMantlePlaceAssetSet
{
	TArray<FMantleConvertedMesh> Meshes;
	TArray<FMantleConvertedMaterial> Materials;
	TArray<FMantleConvertedTexture> Textures;

	/** AmbientSounds' own sounds (#324), uploaded in their own stage. */
	TArray<FMantleConvertedSound> Sounds;

	/** SkeletalMesh actors' meshes and the clips they play (#469). */
	TArray<FMantleConvertedSkeletalMesh> SkeletalMeshes;
	TArray<FMantleConvertedClip> Clips;

	/** The landscape's heights (#466), uploaded in their own stage, last; its weightmap is in Textures. */
	TArray<FMantleConvertedHeightfield> Heightfields;

	/** Block worlds' blocks (#168 step 6), uploaded in the heightfield stage; their tiles are in Textures. */
	TArray<FMantleConvertedVoxelWorld> VoxelWorlds;

	/** Creator vehicles (#435), uploaded last: their documents name their materials' ids. */
	TArray<FMantleConvertedVehicle> Vehicles;

	/** Creator weapons (#789), uploaded after the vehicles: their documents name their model's and materials' ids. */
	TArray<FMantleConvertedWeapon> Weapons;

	/** Creator wheels, uploaded after the weapons: their documents name their model's and materials' ids. */
	TArray<FMantleConvertedWheel> Wheels;

	/** Custom avatars (#326), uploaded after the wheels: their documents name their body's, materials' and clips' ids. */
	TArray<FMantleConvertedCustomAvatar> CustomAvatars;

	/** Animation packs (#333 G10), uploaded after the Custom avatars: their documents name their clips' ids. */
	TArray<FMantleConvertedAnimPack> AnimPacks;

	/** What conversion changed or could not do, in plain words, naming the Unreal asset. Errors stop the publish. */
	TArray<FMantleValidationIssue> Issues;

	/** Local key to the uploaded asset, filled by the upload queue. */
	TMap<FString, FMantlePlaceUploadedRef> Uploaded;

	/**
	 * A decal's gathered texture (FMantlePlaceAssets::DecalTextureKey) to the key of the converted
	 * texture in Textures that uploads it (#472), which is what Uploaded records.
	 */
	TMap<FString, FString> DecalTextures;

	/**
	 * #556 item 5: an image in the level's UI/ folder, by place path ("UI/icons/sword.png"), to the
	 * key of the converted texture in Textures that uploads it, which is what Uploaded records.
	 */
	TMap<FString, FString> UIImages;

	/** #786: the key of the converted texture in Textures that is the place's catalog picture; empty when there is none. */
	FString Thumbnail;

	/**
	 * #167: the place's map picture (settings.minimap.image): the keys of its tiles' converted textures in Textures, rows top (north,
	 * MinY) to bottom, and the world box (cm) the whole picture covers. Empty when there is none.
	 */
	TArray<TArray<FString>> MinimapTiles;
	FBox2D MinimapBounds = FBox2D(ForceInit);

	bool HasErrors() const;

	const FMantleConvertedMesh* FindMesh(const FString& Key) const;
	const FMantleConvertedMaterial* FindMaterial(const FString& Key) const;
	const FMantleConvertedTexture* FindTexture(const FString& Key) const;
	const FMantleConvertedSound* FindSound(const FString& Key) const;
	const FMantleConvertedSkeletalMesh* FindSkeletalMesh(const FString& Key) const;
	const FMantleConvertedClip* FindClip(const FString& Key) const;
	const FMantleConvertedHeightfield* FindHeightfield(const FString& Key) const;
	const FMantleConvertedVoxelWorld* FindVoxelWorld(const FString& Key) const;
	const FMantleConvertedVehicle* FindVehicle(const FString& Key) const;
	const FMantleConvertedWeapon* FindWeapon(const FString& Key) const;
	const FMantleConvertedWheel* FindWheel(const FString& Key) const;
	const FMantleConvertedCustomAvatar* FindCustomAvatar(const FString& Key) const;
	const FMantleConvertedAnimPack* FindAnimPack(const FString& Key) const;

	/** Records an uploaded (or already held) asset under its local key. */
	void RecordUpload(const FString& Key, const FString& Id, const FString& Hash, int64 Bytes);

	/**
	 * Local key to the size of a file whose bytes TakeUploads has handed on (#804). The set's own byte arrays are empty
	 * after that, so a size is read through UploadSize, never from them.
	 */
	TMap<FString, int64> TakenSizes;

	/** #804: converted files SpillBytes wrote to disk, by local key. Their byte arrays here are empty. */
	TMap<FString, FMantleSpilledFile> Spilled;

	/**
	 * The uploads of one stage, in a stable order. Materials need their textures recorded first
	 * (their bytes name the texture ids): false, naming the first texture without an id, when
	 * one is not.
	 *
	 * #804: the bytes of a texture, mesh, sound, skeletal mesh, clip or heightfield are MOVED into the uploads (the set holds
	 * them once, not twice), or, for a file SpillBytes wrote, the upload carries its path instead. A file is taken once: a
	 * second call, such as the one after the level changed and was gathered again, leaves out every key an earlier call took
	 * (its upload was recorded, or refused, by then). Materials, vehicles and weapons are written from their documents each
	 * time.
	 */
	bool TakeUploads(EMantlePlaceUploadStage Stage, TArray<FMantlePlaceUpload>& OutUploads, FString& OutError);

	/**
	 * The size of the file under Key: what TakeUploads or SpillBytes recorded, else InMemory (the byte count the caller
	 * has for it while the bytes are still here).
	 */
	int64 UploadSize(const FString& Key, int64 InMemory) const;

	/**
	 * #804: writes each converted file of at least MinBytes under Directory (named by its hash, so equal files are one file)
	 * and empties its byte array; the set keeps the path and size in Spilled and the hash it always had. The upload that
	 * takes it reads the file when it sends. Files not yet taken only. Returns how many were written; OutError names the
	 * first file that could not be (its bytes stay in memory, and the rest are still written).
	 */
	int32 SpillBytes(const FString& Directory, int64 MinBytes, FString& OutError);

	/** #804: the bytes the converted files hold in memory right now (not the taken or spilled ones). */
	int64 HeldBytes() const;

	/**
	 * #149: a mesh whose Lumen bake is running on a worker thread (FMantlePlaceAssetConverter::ConvertMesh with DeferLumenBakes on). The
	 * mesh is in Meshes already, its Lumen fields empty until the bake is joined: ApplyFinishedLumen takes the bakes that are done,
	 * FinishLumen waits for the rest. SpillBytes leaves a mesh still waiting in memory (its cache entry is written when its bake is
	 * joined, and needs the bytes).
	 */
	struct FPendingLumen
	{
		FString Key;
		int32 Index = INDEX_NONE;
		TSharedPtr<FMantleMeshLumenJob> Job;

		/** Called with the mesh once its Lumen fields are filled: the cache write, the stats. */
		TFunction<void(const FMantleConvertedMesh&, double BakeSeconds)> OnApplied;
	};
	TArray<FPendingLumen> PendingLumen;

	/** Time the game thread spent in the Lumen phase of conversion: waiting for a free worker, and joining at the end. */
	double LumenWaitSeconds = 0.0;

	/** How many deferred Lumen bakes were joined, and their time added up (each ran on its own worker thread). */
	int32 LumenBakesJoined = 0;
	double LumenBakeSeconds = 0.0;

	/** Fills in the meshes whose Lumen bake has finished, without waiting. Game thread. */
	void ApplyFinishedLumen();

	/** Waits for every running Lumen bake and fills in its mesh; logs the Lumen totals if any ran. Game thread. */
	void FinishLumen();

	/** Whether the mesh under Key still waits for its Lumen bake. */
	bool IsLumenPending(const FString& Key) const;

	/**
	 * #804: frees every byte array (converted files, a vehicle's body) once the publish is over. Hashes, sizes, documents
	 * and recorded ids stay, so a finished session can still be read.
	 */
	void ReleaseBytes();

	/** A material's upload bytes (FMantlePlaceMaterialDocument::ToJson with the recorded texture ids). */
	bool MaterialBytes(const FMantleConvertedMaterial& Material, TArray<uint8>& OutBytes, FString& OutError) const;

	/**
	 * A vehicle's upload bytes: its body with its document, the materials, liveries (#488) and attached parts' meshes and
	 * materials (#435 item 2) the recorded ids. False naming the first material, livery or part without one.
	 */
	bool VehicleBytes(const FMantleConvertedVehicle& Vehicle, TArray<uint8>& OutBytes, FString& OutError) const;

	/**
	 * #789: a weapon's upload bytes: its settings file with "mesh" the uploaded id of its 3D model and "materials" the uploaded id
	 * of each slot's material (#898: each extra part's too; #905: and the round's, projectile.mesh and projectile.materials), as compact
	 * JSON. False naming the first model or material without an id.
	 */
	bool WeaponBytes(const FMantleConvertedWeapon& Weapon, TArray<uint8>& OutBytes, FString& OutError) const;

	/** A Custom avatar's upload bytes: its document with the uploaded ids of its body, materials and clips. False naming the first without an id. */
	bool CustomAvatarBytes(const FMantleConvertedCustomAvatar& Avatar, TArray<uint8>& OutBytes, FString& OutError) const;

	/** An animation pack's upload bytes: its document (FMantleAnimPack::WriteDocument) with the uploaded id of each clip. False naming the first clip without an id. */
	bool AnimPackBytes(const FMantleConvertedAnimPack& Pack, TArray<uint8>& OutBytes, FString& OutError) const;

	/** A wheel's upload bytes: its document (FMantleWheelDocument::Build) with the uploaded ids of its model and materials. False naming the first without an id. */
	bool WheelBytes(const FMantleConvertedWheel& Wheel, TArray<uint8>& OutBytes, FString& OutError) const;

	/** #488: the uploaded ids of a vehicle's liveries, in order; false naming the first without one. */
	bool VehicleLiveryIds(const FMantleConvertedVehicle& Vehicle, TArray<FString>& OutIds, FString& OutError) const;

	/** Adds a texture unless one with its key is there already; returns the key. */
	FString AddTexture(FMantleConvertedTexture&& Texture);
};

/** How GLTFExporter bakes (and so part of every cached conversion's key). */
struct MANTLEEDITOR_API FMantleFlattenSettings
{
	/** Bake size for inputs with no texture to size from; inputs with textures bake at their largest texture's size (then capped). */
	int32 DefaultBakeSize = 1024;

	/**
	 * The largest side a bake may use. A material with a texture bigger than this (or one whose size cannot be read) is baked at
	 * DefaultBakeSize or this, never at the texture's size: Unreal's bake crashes the editor when asked for more than its render target holds.
	 */
	int32 MaxBakeSize = 2048;

	/**
	 * What the material is drawn on for the bake. The plain surface is GLTFExporter's own card (white vertex colors, UVs 0 to 1); any
	 * other is a one-quad mesh with that vertex color and UV range, baked with GLTFExporter's mesh data (FMantleGltfMaterialFlattener).
	 */
	FMantleBakeSurface Surface;
};

/**
 * Flattens one material to glTF metallic-roughness. The production one is GLTFExporter
 * (FMantleGltfMaterialFlattener); tests substitute a scripted one, so what the converter does with
 * a flattened material, and whether it calls the flattener at all, is testable without a renderer.
 */
class MANTLEEDITOR_API IMantleMaterialFlattener
{
public:
	virtual ~IMantleMaterialFlattener() = default;

	/** A GLB (JSON and binary chunk) whose materials[0] is Material, its images embedded. OutMessages are the exporter's warnings. */
	virtual bool Flatten(UMaterialInterface* Material, const FMantleFlattenSettings& Settings, FMantleGlbDocument& OutDocument,
		TArray<FString>& OutMessages, FString& OutError) = 0;

	/** Identifies the flattener and anything else that changes its output (whether a renderer was available): part of the cache key. */
	virtual FString Describe() const = 0;

	/** False when it can only write factors (no renderer to bake or read textures): the converter says so once per material. */
	virtual bool CanBakeTextures() const { return true; }

	/**
	 * The world-mapping check's bakes: Material's base color alone, Size pixels, on Settings' card moved by each of ShiftsCm
	 * (FMantleBakeSurface::WorldShiftCm), as the sRGB bytes a glTF base color image holds; one image per shift, in order. Far cheaper than
	 * a whole Flatten (one input, no image files). False when it cannot: the converter then compares two whole Flattens.
	 */
	virtual bool BakeBaseColors(UMaterialInterface* Material, const FMantleFlattenSettings& Settings, TConstArrayView<double> ShiftsCm, FIntPoint Size,
		TArray<TArray<FColor>>& OutImages)
	{
		return false;
	}
};

/**
 * GLTFExporter's material bake (decision 11, shared with A2.4): UGLTFExporter::ExportToGLTF of the
 * material alone, BakeMaterialInputs Simple, DefaultMaterialBakeSize with auto-detect (inputs that
 * are a plain texture keep it, with KHR_texture_transform), PNG images, normal maps adjusted to
 * glTF's convention, emissive strength and unlit kept. Without a renderer (-NullRHI) GLTFExporter
 * writes factors only; Describe says so, so such a result is never reused by a session that can
 * render.
 */
class MANTLEEDITOR_API FMantleGltfMaterialFlattener : public IMantleMaterialFlattener
{
public:
	virtual bool Flatten(UMaterialInterface* Material, const FMantleFlattenSettings& Settings, FMantleGlbDocument& OutDocument,
		TArray<FString>& OutMessages, FString& OutError) override;
	virtual FString Describe() const override;
	virtual bool CanBakeTextures() const override;

	/** IMaterialBakingModule, as GLTFExporter's own bake of the base color calls it (FGLTFMaterialUtilities::BakeMaterialProperty), on each moved card at once. */
	virtual bool BakeBaseColors(UMaterialInterface* Material, const FMantleFlattenSettings& Settings, TConstArrayView<double> ShiftsCm, FIntPoint Size,
		TArray<TArray<FColor>>& OutImages) override;

	/**
	 * True when auto-detect must be switched off for a material whose textures are TextureSizes: one is bigger than Settings.MaxBakeSize
	 * or has no readable size. OutSize is then the power-of-two side to bake at (the default size, held to the cap).
	 */
	static bool ChooseFixedBakeSize(const TArray<FIntPoint>& TextureSizes, const FMantleFlattenSettings& Settings, int32& OutSize);
};

/** What a Convert did: for the progress panel, the log and the cache test. */
struct MANTLEEDITOR_API FMantlePlaceConversionStats
{
	int32 MeshesConverted = 0;
	int32 MeshesFromCache = 0;
	int32 MaterialsConverted = 0;
	int32 MaterialsFromCache = 0;

	/** Sounds written as WAV (#324): never cached, it is a copy of the imported samples. */
	int32 SoundsConverted = 0;

	/** Skeletal meshes written as GLB and clips as MAN1 (#469): never cached, both are read straight from the assets. */
	int32 SkeletalMeshesConverted = 0;
	int32 ClipsConverted = 0;

	/** A decal's textures (#472), read from their source pixels every time: nothing to bake, so nothing cached. */
	int32 DecalTexturesConverted = 0;

	/** Calls into the flattener (GLTFExporter). A republish of unchanged content makes none. */
	int32 FlattenerCalls = 0;

	/**
	 * #149: time spent baking meshes' Lumen data (FMantleMeshLumenBake), which a mesh from the cache does not repeat. Added up over the
	 * bakes, so with bakes running side by side it is more than the time the publish waited (FMantlePlaceAssetSet::LumenWaitSeconds).
	 */
	double LumenSeconds = 0.0;

	/** Stage N: time spent baking meshes' Nanite data (FMantleMeshNaniteBake), which a mesh from the cache does not repeat. */
	double NaniteSeconds = 0.0;

	/** Materials ConvertMaterial was asked for that the set did not have yet, from the cache or baked. Every 50th logs MANTLE_BAKE_MEMORY. */
	int32 MaterialsSeen = 0;

	/** Garbage collections Convert ran between its steps (FMantlePlaceAssetConverter::CollectGarbageEverySteps). */
	int32 GarbageCollections = 0;
};

/**
 * Converts a level's gathered dependencies (F5 #339, FAB_ASSETS_252.md section 6 steps 3 and 4).
 *
 * - Meshes: LOD 0's render data (a Nanite mesh's fallback) through A2.4's reader and GLB writer:
 *   Epic's axes, glTF triangle order, one primitive per section, one named glTF material per
 *   slot, no images (FMantleCosmeticExport::ReadStaticMesh, FMantleGlbWriter), with UV channel 1
 *   and vertex colors when the mesh has them (#470). Also #470: the mesh's own lower LODs, up to
 *   limits.json placeAssets.staticMesh.lods (each within its triangle cap, no larger than the LOD
 *   before, drawing only LOD0's slots; the first that is not, and every LOD after it, is left off
 *   with a warning) at the mesh's screen sizes; and its simple collision (boxes, spheres, capsules,
 *   convex hulls, unless its collision complexity is Use Complex As Simple). A shape the cook would
 *   refuse (degenerate, or a kind Mantle does not carry) is left out with a warning naming it; past
 *   placeAssets.staticMesh.collision's caps the whole simple collision is left off with a warning,
 *   and the mesh collides with its triangles as before. #804: a mesh over the triangle or vertex limit is converted from
 *   its first lower LOD that fits (that LOD is then its LOD 0), else from a transient copy reduced to fit
 *   (FMantleMeshReduce); the creator's mesh is only read, and Check this place gives the notice.
 * - Materials: flattened through the flattener (GLTFExporter), then mapped to
 *   material.schema.json: alpha mode, two-sided, factors, emissive strength, one UV transform (and
 *   per-texture ones where textures differ), normal and occlusion strength, occlusion's UV set, and
 *   vertex color tinting the base color (#471); UV panning, foliage wind, world-aligned mapping and
 *   vertex-color layer blends the graph shows in a recognized shape (#533), a panned, world-aligned or
 *   layered slot publishing its source texture instead of the bake;
 *   base color and emissive as JPEG (PNG when the alpha matters), normal and ORM as PNG
 *   (occlusion merged into ORM's red), each at most MaxTextureSize and MaxTextureBytes,
 *   downscaled or re-encoded with a warning otherwise.
 * - Sounds (#324): an AmbientSound's own sound wave, its imported PCM16 samples written as a
 *   canonical WAV (USoundWave::GetImportedSoundWaveData), held to FMantlePlaceAssets::CheckSoundRule
 *   and to what the samples themselves say. Not cached: it is a copy, not a bake.
 * - Cache: under Saved/Mantle/AssetCache, keyed by the saved hash of every package the result
 *   depends on (the mesh's; the material's, its parents', functions' and textures') and the
 *   settings, so a republish converts only what changed. A package with unsaved changes, or one
 *   with no saved hash and no file, is converted every time and never stored.
 */
class MANTLEEDITOR_API FMantlePlaceAssetConverter
{
public:
	/** The GLTFExporter flattener and the project's cache directory. */
	FMantlePlaceAssetConverter();
	FMantlePlaceAssetConverter(TSharedRef<IMantleMaterialFlattener> InFlattener, const FString& InCacheDirectory);

	/** Converts every gathered asset into Out (appended, deduplicated). False when a conversion error stops the publish (Out.Issues says which). */
	bool Convert(const FMantlePlaceDependencies& Dependencies, FMantlePlaceAssetSet& Out);

	/** bCollisionOnly: every use of the mesh is collision only (never drawn), so no Lumen or Nanite data is baked for it. */
	bool ConvertMesh(UStaticMesh* Mesh, FMantlePlaceAssetSet& Out, bool bCollisionOnly = false);
	bool ConvertMaterial(UMaterialInterface* Material, FMantlePlaceAssetSet& Out);

	/**
	 * ConvertMaterial baked on Surface (gather's FMantleGatheredMaterial::BakeSurface): the vertex color is kept only for a material whose
	 * graph reads vertex color beyond a base color tint (EffectiveBakeSurface), and the cache keys on what is kept.
	 */
	bool ConvertMaterial(UMaterialInterface* Material, const FMantleBakeSurface& Surface, FMantlePlaceAssetSet& Out);

	/**
	 * The surface a material is really baked on: Surface with its vertex color put back to white unless Analysis has a VertexColor loss
	 * (a tint, bVertexColorTintsBaseColor, publishes as one and so needs none in the bake).
	 */
	static FMantleBakeSurface EffectiveBakeSurface(const FMantleMaterialAnalysis& Analysis, const FMantleBakeSurface& Surface);

	/**
	 * A bake over UVs 0 to UvRange is drawn on a terrain whose own UVs run 0 to 1 per tile: each texture transform of material Index's
	 * textures (KHR_texture_transform) has its scale multiplied by UvRange, and a texture with none gets one of that scale. GLTFExporter's
	 * baked textures come out with a scale of 1 / UvRange, so they cover one tile; a source texture it kept keeps its own tiling inside it.
	 */
	static void ScaleTextureTransforms(FMantleGlbDocument& Document, int32 Index, double UvRange);

	/**
	 * A flat convex collision hull (every point on one plane, at least three not on a line) as a slab FlatHullHalfThicknessCm to each
	 * side of that plane: each point twice, once each way along the plane's normal. Unreal collides with a flat hull, but the cook takes
	 * only hulls with volume. False, unchanged, when the points span no plane.
	 */
	static bool ThickenFlatHull(TArray<FVector3f>& Points);
	static constexpr double FlatHullHalfThicknessCm = 1.0;

	/**
	 * A material baked as one world tile (Surface.WorldTileCm above 0) publishes worldAligned at that tile size, when the document is
	 * opaque and carries no other mapping (wind, a layer blend, water): the format holds one. Anything else is left as it is.
	 */
	static void ApplyWorldTile(FMantlePlaceMaterialDocument& Doc, const FMantleBakeSurface& Surface);

	/** The worldAligned sharpness a world-tile bake publishes with: how sharply its top and side projections meet. */
	static constexpr double WorldTileSharpness = 4.0;

	/** How far the comparison bake's card is moved, as a share of the tile: not a whole number of any likely repeat. */
	static constexpr double WorldShiftFraction = 0.37;

	/** The base color a moved card must change by (MeanPixelDifference) for the material to count as world-mapped. */
	static constexpr double WorldMappedDifference = 0.03;

	/** The mean difference of two equal-sized images' RGB, 0 (the same) to 1; 1 when their sizes differ or one is empty. */
	static double MeanPixelDifference(const TArray<FColor>& A, const TArray<FColor>& B);

	/** MeanPixelDifference of two bakes' first material's base color images: 0 for a constant color, 1 when either cannot be read. */
	static double BakedBaseColorDifference(const FMantleGlbDocument& First, const FMantleGlbDocument& Second);

	/**
	 * The size of a bake's first material's base color image, read from its header: what the world-mapping check bakes at. False when it has
	 * none: bOutConstant then says whether that is a constant color (nothing to compare) or an unreadable bake.
	 */
	static bool BakedBaseColorSize(const FMantleGlbDocument& Document, FIntPoint& OutSize, bool& bOutConstant);

	/**
	 * A1: a bake's first material's base color image over UVs 0 to 1, alpha included, as sRGB BGRA pixels with baseColorFactor applied (a
	 * Decal Actor's baked shape, FMantleDecalBake). False with the reason, a clause, when it has none (one flat color), when GLTFExporter
	 * kept a tiled source texture rather than baking the material, or when the image can't be read.
	 */
	static bool BakedBaseColorImage(const FMantleGlbDocument& Document, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutWhy);

	/**
	 * A1: a bake's first material's normal map over UVs 0 to 1, as the image holds it (glTF's green-up convention, bAdjustNormalmaps).
	 * False when it has none (bOutFlat: the material's normal is flat), or with the reason, a clause, when it can't be used as it is.
	 */
	static bool BakedNormalImage(const FMantleGlbDocument& Document, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, bool& bOutFlat, FString& OutWhy);

	/** MeanPixelDifference of the check's two base color bakes (BakeBaseColors), with one of one color (shrunk to one pixel) counted as not moving: 0. */
	static double MovedCardDifference(const TArray<FColor>& Here, const TArray<FColor>& Moved);

	/** A collision box's full size with one side of zero (a flat sheet) made 2 x FlatHullHalfThicknessCm; a box flat on two or three sides is returned as it is. */
	static FVector ThickenFlatBox(const FVector& Size);

	/** The salt a material's cache key is made with (Describe is the flattener's): Surface's CacheTag is empty for the plain surface. */
	static FString MaterialCacheSalt(const FString& Describe, const FMantleFlattenSettings& Settings, const FMantlePlaceAssetLimits& Limits,
		const UMaterialInterface* Material, bool bPerInstanceVariation, const FMantleBakeSurface& Surface, bool bOpaqueInDisguise = false,
		bool bScrollingTint = false, bool bOpacityAsMask = false);

	/** A1: sets a bake's first material back to see-through (alphaMode BLEND, no cut-off): a translucent material baked through its Masked copy. */
	static void SetBakeBlended(FMantleGlbDocument& Document);

	/**
	 * A1: sets a bake's first material to a cut-out (alphaMode MASK) at Cutoff: a mesh decal baked through its Masked copy. Unreal draws a
	 * see-through surface with a decal's textures dark (lit through the translucency volume), where the decal itself is lit with the surface
	 * under it; a cut-out is lit like that.
	 */
	static void SetBakeMasked(FMantleGlbDocument& Document, double Cutoff);

	/**
	 * A1: the cut-off at which a mesh decal's cut-out covers as much as the see-through decal did: the alpha level whose share of pixels at
	 * or above it is closest to the mean alpha (a decal at alpha 0.5 covers half its texel). Never above the image's highest alpha, so a
	 * faint decal (grime at alpha 0.3) is kept, at full strength, where a fixed 0.5 would drop it whole. Between two alphas the image doesn't
	 * hold it cuts midway: one alpha everywhere (a stain at 0.3 over its whole card) is cut at half that alpha, so all of it shows. 0.5 when
	 * every alpha is 0.
	 */
	static double CoverageCutoff(const TArray<FColor>& Pixels);

	/**
	 * A1: a mesh decal's cut-off from its Masked copy's bake: CoverageCutoff of its base color image, or, when the bake is one flat color (no
	 * image), half its baseColorFactor alpha (the same rule for one alpha everywhere). OutHow says which, for the log.
	 */
	static double DecalMaskCutoff(const FMantleGlbDocument& Document, FString& OutHow);

	bool ConvertSound(USoundWave* Sound, FMantlePlaceAssetSet& Out);

	/**
	 * #469: a skeletal mesh on its own skeleton, LOD 0 through A2.4's skeletal reader (the eight heaviest influences of a
	 * vertex kept and renormalized, #484, with a note naming how many were capped) and GLB writer. Held to
	 * FMantlePlaceAssets::CheckSkeletalMesh first.
	 */
	bool ConvertSkeletalMesh(USkeletalMesh* Mesh, FMantlePlaceAssetSet& Out);

	/**
	 * #469: Sequence sampled over Mesh's bones (FMantleAnimClipWriter::SampleOnMesh) and encoded as a place clip, carrying
	 * Mesh's bone table and its hash, held to limits.json placeAssets.animClip.
	 */
	bool ConvertClip(UAnimSequence* Sequence, USkeletalMesh* Mesh, FMantlePlaceAssetSet& Out);

	/**
	 * A creator vehicle (#435): its body read as it uploads and its document, checked with Check this place's rules
	 * (FMantleVehicleConverter::CheckSource), whose errors stop the publish. Not cached: reading a body is not a bake.
	 */
	bool ConvertVehicle(UMantleVehicleSource* Vehicle, FMantlePlaceAssetSet& Out);

	/**
	 * A creator weapon (#789): the weapon builder's settings file read and held to what can be published
	 * (FMantlePlaceAssets::WeaponDocumentProblem), with the key of its 3D model and its slots' materials. The model and the
	 * materials convert on their own, as gathered. Not cached: it is a small text file.
	 */
	bool ConvertWeapon(const FMantleGatheredWeapon& Weapon, FMantlePlaceAssetSet& Out);

	/**
	 * mantle #333: an item's own clips by slot (FMantleBuiltWeaponParts::Clips), converted to the UEFN mannequin's skeleton and added
	 * to Out as animclips, checked one by one and together. OutSlotKeys gets {slot, upload key} per filled slot. False, with the
	 * reasons in Out.Issues and no clip added, when one cannot be used.
	 */
	bool ConvertItemClips(const FString& WeaponName, const TMap<FName, UAnimSequence*>& Clips, FMantlePlaceAssetSet& Out,
		TArray<TPair<FString, FString>>& OutSlotKeys);

	/**
	 * A wheel's library picture (#124), the same shared thumbnail system a weapon's uses: the creator's saved choice for this wheel
	 * (FMantleThumbnailStore, class "wheel", under WheelThumbnailStoreKey; Automatic when none) resolved against a render of Model in the
	 * catalog's thumbnail scene. A texture upload beside the wheel, its key in Wheel.ThumbnailKey. A picture that cannot be made is a warning
	 * in Out.Issues and the wheel publishes without one. Model may be null (no picture).
	 */
	static void ConvertWheelThumbnail(UStaticMesh* Model, FMantleConvertedWheel& Wheel, FMantlePlaceAssetSet& Out);

	/** What a wheel's thumbnail choice is remembered under: its library path, /Game/MantleWheels/<Name>. */
	static FString WheelThumbnailStoreKey(const FString& WheelName);

	/** The upload key of a wheel picture whose PNG has Hash ("sha256:..."): "wheelpicture:<hex>". Pure. */
	static FString WheelPictureKey(const FString& Hash);

	/**
	 * A publish converts what it gathered one step at a time, so the editor keeps running between steps: meshes, materials, decal
	 * textures, sounds, skeletal meshes, clips, landscapes, block worlds (#168), vehicles, then weapons, each one step. A place's own steps (its UI images,
	 * its thumbnail) follow these. #840: shared by the level and the weapon builder's publish.
	 */
	static int32 NumDependencySteps(const FMantlePlaceDependencies& Dependencies);
	static FString DependencyStepName(const FMantlePlaceDependencies& Dependencies, int32 Step);
	void ConvertDependencyStep(const FMantlePlaceDependencies& Dependencies, int32 Step, FMantlePlaceAssetSet& Out);

	/**
	 * One of a decal's textures (#472), from its source pixels: a base color as PNG with its alpha
	 * (the decal's coverage), a normal map as PNG in glTF's green-up convention (the cook flips it
	 * back to Unreal's), each held to MaxTextureSize and MaxTextureBytes like a material's. Records
	 * Texture.Key in Out.DecalTextures. False, with an error issue naming the decal, when the
	 * texture's pixels cannot be read.
	 */
	bool ConvertDecalTexture(const FMantleGatheredTexture& Texture, FMantlePlaceAssetSet& Out);

	/**
	 * #556 item 5: one PNG or JPEG file from the level's UI/ folder (PlacePath "UI/...", read from
	 * DiskPath), prepared exactly as a decal's base color is (straight alpha kept, held to
	 * MaxTextureSize and MaxTextureBytes), so it takes the same texture upload, cook and screening.
	 * Records the texture's key in Out.UIImages. False, with an error issue naming the file, when it
	 * is missing, over FMantlePlaceLimits::MaxUIImageBytes or not a readable PNG or JPEG.
	 */
	bool ConvertUIImage(const FString& PlacePath, const FString& DiskPath, FMantlePlaceAssetSet& Out);

	/**
	 * #786: the place's captured catalog picture (Width x Height opaque pixels, top row first), encoded as a base
	 * color would be (JPEG, held to MaxTextureSize and MaxTextureBytes) but uploaded with no role (#796), so the backend
	 * keeps the JPEG file the catalog serves; a comment segment keeps its bytes apart from any color texture's.
	 * Records the texture's key in Out.Thumbnail. False, with a warning, when it cannot be encoded: the place publishes
	 * without a picture rather than not at all.
	 */
	bool ConvertThumbnail(TConstArrayView<FColor> Pixels, int32 Width, int32 Height, FMantlePlaceAssetSet& Out);

	/**
	 * #167: one tile of the place's map picture, Width x Height opaque pixels, as a color-role PNG texture (cooked to BC1, the GPU format
	 * of an opaque color map). Never JPEG (it rings around the drawn map's flat colors). OutKey is the texture's key in Out.Textures.
	 */
	bool ConvertMinimapTile(TConstArrayView<FColor> Pixels, int32 Width, int32 Height, FMantlePlaceAssetSet& Out, FString& OutKey);

	/**
	 * A landscape (#466, FMantleTerrainExport): its heights as MHF1 (a landscape larger than one heightfield is cut into
	 * terrain tiles, one MHF1 each, at its own spacing), and with more than one painted layer its weightmap as an RGBA PNG uploaded without
	 * a role (kept lossless), halved until it fits MaxTextureBytes. Its layer materials convert as
	 * materials (FMantlePlaceDependencies::AddTerrain). Not cached: it is read, not baked.
	 */
	bool ConvertTerrain(AActor* Landscape, FMantlePlaceAssetSet& Out);

	/**
	 * A Mantle Voxel World's blocks (#168 step 6): the MBW1 it holds, read back first (FMantleVoxelWorldFile::Read) so a file the
	 * cook would refuse stops the publish here, naming the world. Its tiles convert as decal textures. Not cached: it is a copy.
	 */
	bool ConvertVoxelWorld(const FMantleGatheredVoxelWorld& World, FMantlePlaceAssetSet& Out);

	/**
	 * Converts an already-read landscape: what ConvertTerrain does after reading it, split out so tests
	 * need no landscape. Label names it in messages; World finds its Mantle Place Settings.
	 */
	bool ConvertTerrainSource(UWorld* World, const FMantleTerrainSource& Source, const FString& Key, const FString& WeightmapKey,
		const FString& Label, const FString& Path, FMantlePlaceAssetSet& Out, bool bResampled = false);

	/**
	 * One Terrain's files (a whole landscape of at most one heightfield, or one tile of a larger one: FMantleTerrainExport::CutTile): its
	 * heightfield, and with more than one of Layers its weightmaps, and its hole mask when it has holes. Layers are the landscape's, chosen once.
	 * ConvertTerrainSource calls this for each tile with its key, WeightmapKey and Path ending in the tile's "#tx,ty".
	 */
	bool ConvertTerrainTile(const FMantleTerrainSource& Source, const TArray<FMantleTerrainLayerChoice>& Layers, const FString& Key,
		const FString& WeightmapKey, const FString& Label, const FString& Path, FMantlePlaceAssetSet& Out);

	/** Called before each asset (done, total, the Unreal asset's name). Return false to cancel. For F6's progress panel. */
	TFunction<bool(int32, int32, const FString&)> OnProgress;

	/**
	 * The canonical WAV the cook worker accepts (#324): "RIFF", size, "WAVE", a 16-byte fmt chunk
	 * (format 1, 16-bit, the byte rate and block align that agree with them), then one data chunk
	 * holding Pcm16 as it is. False when the samples are not whole frames or too large for a RIFF.
	 */
	static bool WriteSoundWav(TConstArrayView<uint8> Pcm16, int32 SampleRate, int32 Channels, TArray<uint8>& OutWav);

	FMantleFlattenSettings Settings;
	FMantlePlaceAssetLimits Limits;

	/**
	 * Whether ConvertMesh bakes each mesh's Nanite file (FMantleMeshNaniteBake). True for a place; the weapon and wheel publishes
	 * upload no Nanite files, so they turn it off rather than bake what nobody uploads. Not a player-facing switch. Its cache entries are
	 * keyed apart from a place's (the salt says nanite=off), because an entry made with it off says "no file".
	 */
	bool bBakeNanite = true;

	/**
	 * #149: bake each mesh's Lumen data on a worker thread instead of inline, so a level with thousands of meshes bakes them side by
	 * side. The caller then owes FMantlePlaceAssetSet::FinishLumen before it reads the meshes' Lumen files (Convert does it; the publish
	 * session does it when its last step is done). Off by default: ConvertMesh on its own returns with the mesh complete.
	 */
	bool bDeferLumenBakes = false;

	/**
	 * Collect garbage between Convert's steps: after every this many steps (0 never, the default), and sooner once the computer's free
	 * memory has fallen by CollectGarbageFreeRamDropBytes since the last collection. Each material bake leaves memory only a collection
	 * frees: GLTFExporter draws every texture it writes out into a render target of its own, never reused (FGLTFDelayedTexture2DTask::Process,
	 * 64 MB for a 4096 texture), and the material baking module keeps each material's compiled proxies until the next collection
	 * (FMaterialBakingModule::OnPreGarbageCollect). A caller that blocks the editor never lets it collect: the preview export of London's
	 * 534 materials took the free memory from 30 GB to 8 GB in 334 of them. While it collects, Convert holds what it gathered
	 * (FMantleDependencyPins), as the publish session does between the same steps. Frees memory only: what is baked does not change.
	 */
	int32 CollectGarbageEverySteps = 0;
	int64 CollectGarbageFreeRamDropBytes = 2LL * 1024 * 1024 * 1024;

	const FMantlePlaceConversionStats& GetStats() const { return Stats; }
	const FString& GetCacheDirectory() const { return CacheDirectory; }

	/** <Project>/Saved/Mantle/AssetCache. */
	static FString DefaultCacheDirectory();

	/**
	 * The cache key for a result that depends on Objects' packages: SHA-256 over Salt and each
	 * package's name and saved hash (its file's MD5 when it has none), sorted, with the saved
	 * packages each depends on (asset registry, hard) followed. False with the reason when a
	 * package has unsaved changes or no saved state: the result is then not cached.
	 */
	static bool ComputeCacheKey(const FString& Salt, const TArray<const UObject*>& Objects, FString& OutKey, FString& OutWhyNot);

	/**
	 * The salt a mesh's cache key is made with: the LOD and collision caps, the upload limit and the mesh's path. #804: a
	 * mesh published from a lower LOD (FromLOD above 0) adds " fromlod=N", and one published from a reduced copy
	 * (ReducedTag not empty, FMantleMeshReduce::CacheTag) adds " reduced=<ReducedTag>". A mesh that fits adds neither, so
	 * its key, and the hash of what it converts to, are as they were. bNanite is the converter's bBakeNanite: one that bakes no Nanite
	 * file adds " nanite=off" instead of the Nanite bake's own salt, so its entries (which say "no file") are kept apart from a place's.
	 */
	static FString MeshCacheSalt(const FMantlePlaceAssetLimits& Limits, const UStaticMesh& Mesh, int32 FromLOD, const FString& ReducedTag, bool bNanite = true);

	/**
	 * #149: the part of MeshCacheSalt the mesh's Lumen side file adds: the engine that bakes it and each slot material's blend
	 * mode and two-sidedness (materials are not in the mesh's package, so they are named here).
	 */
	static FString MeshLumenSalt(const UStaticMesh& Mesh);

	/**
	 * #628: makes a mesh's LOD screen sizes ones the cook accepts, on the export's copy only (never the asset). Values that
	 * are already valid are kept: LOD0 is limited to 1 (a size above 1 means nothing more than "always"), and each later
	 * LOD must be finite, above 0 and strictly below the one before. One that is not (a repeat, a rise, 0, NaN) takes half
	 * of the one before it, and the LODs after it are checked against that. Returns true when anything changed.
	 */
	static bool RepairLODScreenSizes(TArray<float>& InOutSizes);

	/**
	 * #628: a translucent material's refraction (its glTF KHR_materials_ior), drawn as the closest look a place material has:
	 * Mantle's translucent surface has no refraction and no specular key, so the glass is as reflective as the default (an
	 * index of 1.5, F0 0.04). The reflectance the source's index implies, F0 = ((n - 1) / (n + 1))^2, is made up for in the
	 * opacity: the part that reflects instead of passing the scene through, F0 minus 0.04, is added to it. A glass thinner than
	 * MinGlassOpacity is raised to it so thick glass still reads as glass. Tint (baseColorFactor) and roughness are kept.
	 * Returns the opacity to publish.
	 */
	static double GlassOpacityFromIor(double Ior, double Opacity);

	/** The least opacity a refractive glass publishes with. */
	static constexpr double MinGlassOpacity = 0.1;

	/**
	 * A Modulate material multiplies what is behind it by its color (scene x c). A black sheet of opacity a gives scene x (1 - a), so
	 * the sheet that darkens as much is a = 1 - brightness(c): exact for a grey color, and a colored one keeps how much it darkens, not
	 * its hue. Brightness is the color's luminance (linear, Rec. 709). Returns the opacity, 0..1.
	 */
	static double ModulateOpacity(const double (&Color)[3]);

	/**
	 * A modulate color texture (BGRA8, sRGB) times its factor, as the darkening sheet's image: black, with the alpha ModulateOpacity
	 * gives each pixel. Pixels is the texture as stored; the result has the same size.
	 */
	static void ModulateSheet(const TArray<FColor>& Pixels, const double (&Factor)[3], TArray<FColor>& OutSheet);

	/**
	 * Maps materials[Index] of a flattened GLB to the material document, preparing its textures
	 * (added to OutSet) and reporting what did not carry over. MaterialName names the Unreal
	 * material in messages. bSourceTexturesReported: the material's oversized source textures
	 * were already named by Check this place, so their downscale is not repeated.
	 * bVertexColorTintsBaseColor: the Unreal graph multiplies its base color by Vertex Color
	 * (FMantleMaterialAnalysis, #471), which the bake cannot carry; the document says vertexColor
	 * multiplyBaseColor instead (a lit material only).
	 */
	static FMantlePlaceMaterialDocument MaterialFromGltf(const FMantleGlbDocument& Document, int32 Index, const FString& MaterialName,
		const FMantlePlaceAssetLimits& Limits, bool bSourceTexturesReported, FMantlePlaceAssetSet& OutSet, bool bVertexColorTintsBaseColor = false);

	/**
	 * As above with #533's extras: a slot with a source image publishes that image instead of the bake's (with its
	 * own tiling as its uvTransforms entry, and the ORM factors the graph gives), a panned slot its uvPanning, and
	 * wind, worldAligned and layerBlend (with the layer's images) as recognized. World-aligned, layer-blended and
	 * unlit documents keep their rules: an unlit material carries panning on its emissive (glow) only.
	 */
	static FMantlePlaceMaterialDocument MaterialFromGltf(const FMantleGlbDocument& Document, int32 Index, const FString& MaterialName,
		const FMantlePlaceAssetLimits& Limits, bool bSourceTexturesReported, FMantlePlaceAssetSet& OutSet, const FMantleMaterialExtras& Extras);

	/** The cut-off a masked material with no usable one publishes with: the value foliage materials are authored at. */
	static constexpr double DefaultMaskCutoff = 0.3333;

	/**
	 * The alphaCutoff a masked material publishes. A cut-off of 0 keeps every pixel (the game keeps alpha >= cutoff, so even a fully
	 * transparent one passes), which draws a leaf card as a solid rectangle: it is never published. GLTFExporter writes the material's
	 * Opacity Mask Clip Value, which is 0 for a master that applies its threshold in the graph, so a real one is taken from there
	 * first (Cutoff above 0, kept as it is), then from SourceThreshold (the graph's "Alpha Threshold", when it is between 0 and 1),
	 * else DefaultMaskCutoff. bOutGuessed is true only for that last case: nothing real was found.
	 */
	static double ResolveMaskCutoff(double Cutoff, double SourceThreshold, bool& bOutGuessed);

	/**
	 * One image as an upload for Slot: decoded, downscaled to Limits.MaxTextureSize, encoded (JPEG
	 * for color whose alpha does not matter, PNG otherwise), then made to fit MaxTextureBytes
	 * (lower JPEG quality, or halved). What names it in messages. False when the image cannot be read.
	 */
	static bool PrepareTexture(TConstArrayView<uint8> Image, EMantlePlaceTextureSlot Slot, bool bKeepAlpha, const FMantlePlaceAssetLimits& Limits,
		const FString& What, bool bWarnDownscale, FMantleConvertedTexture& Out, TArray<FMantleValidationIssue>& OutIssues, bool bTintMask = false);

	/**
	 * A GTA model's tint layer picture (PRIMARY, SECONDARY, WHEEL) is a mask: the game multiplies it by the car's color. Its light and dark are kept, rescaled so the picture
	 * reads light (the scale stops at 12 times, so a very dark picture lands under white and its brightest grain clips), and its color is dropped to gray. Alpha is untouched.
	 * A picture that is already light, or has no pixels, is left as it is; an all-black picture (no variation to keep) becomes flat light. Exposed for tests.
	 */
	static void NormalizeTintMask(TArray<FColor>& Pixels);

	/** The per-mesh cache's two ends, under <CacheDirectory>/meshes/<CacheKey>.*. Exposed for tests. */
	bool LoadCachedMesh(const FString& CacheKey, FMantleConvertedMesh& Out, TArray<FMantleValidationIssue>& OutIssues) const;
	void StoreCachedMesh(const FString& CacheKey, const FMantleConvertedMesh& Mesh, const TArray<FMantleValidationIssue>& Issues) const;

private:
	TSharedRef<IMantleMaterialFlattener> Flattener;
	FString CacheDirectory;
	FMantlePlaceConversionStats Stats;

	bool LoadCachedMaterial(const FString& CacheKey, FMantleConvertedMaterial& Out, TArray<FMantleConvertedTexture>& OutTextures,
		TArray<FMantleValidationIssue>& OutIssues) const;
	void StoreCachedMaterial(const FString& CacheKey, const FMantleConvertedMaterial& Material, const FMantlePlaceAssetSet& Set,
		const TArray<FMantleValidationIssue>& Issues) const;
};
