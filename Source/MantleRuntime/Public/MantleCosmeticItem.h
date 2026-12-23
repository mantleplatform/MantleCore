// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleAssetStore.h"
#include "MantleNativeEye.h"
#include "MantleNativeHair.h"
#include "MantleClothingColor.h"

class FJsonValue;
class FJsonObject;
struct FMantleSkinnedMesh;

// ---- What the catalog says about an item (POST /avatar/items/batch) ---------------------------------
//
// The catalog's description of an item, shared by the plugin's cosmetic preview and the client's cosmetic cache.

/** What an avatar item is (backend avatar_items.kind). */
enum class EMantleCosmeticKind : uint8
{
	Avatar,
	Skinned,
	Rigid,
	Emote,
	/** A skin overlay (scar or tattoo): a mask texture and an optional normal map, never a worn mesh. */
	Overlay,
	/** A kind this build does not know (a newer catalog, or the dropped 2D clothing): never loaded. */
	Unknown,
};

/**
 * One cooked asset an item names: where to download it and what the downloaded bytes must hash to.
 *
 * The hash is the cooked object's BLAKE3 ("cookedHash"), which FMantleAssetStore verifies
 * every download against. An asset with a URL and no cooked hash cannot be verified, so the cache
 * does not load it (the item is reported NotLoadable), rather than trusting unverified bytes.
 */
struct MANTLERUNTIME_API FMantleCosmeticAssetRef
{
	FString Url;
	FMantleContentHash Hash;
	/** Size of the cooked object ("cookedBytes"); 0 when the API does not say. */
	int64 Bytes = 0;

	/** The API names this asset (a URL; null when the item has none of it or it is not approved yet). */
	bool IsPresent() const { return !Url.IsEmpty(); }
	/** Present and verifiable: what the store can fetch. */
	bool IsLoadable() const { return IsPresent() && Hash.IsValid(); }

	FMantleStoredAssetRef ToStoreRef() const;
};

/**
 * An avatar's socket override or a rigid accessory's attach offset as the catalog serves it (backend
 * avatar.Transform): location in cm and rotation in degrees (pitch, yaw, roll), both in Unreal axes, and a
 * per-axis scale. An absent part is the socket's own (an override) or identity (an attach offset). The
 * server refuses values past 50 cm, 180 degrees and scale 0.5 to 2; the client clamps them again
 * (FMantleAvatarAccessories).
 */
struct MANTLERUNTIME_API FMantleCosmeticTransform
{
	TOptional<FVector> Location;
	TOptional<FRotator> Rotation;
	TOptional<FVector> Scale;

	bool IsEmpty() const { return !Location.IsSet() && !Rotation.IsSet() && !Scale.IsSet(); }
};

/**
 * One mesh section's material: its role (skin, eyes, other, hair_cards) and cooked textures. Entry k is section k.
 * A hair_cards section (a groom's cards) has the cards attribute atlas as its albedo (coverage in R, seed
 * in B: data, not color). Generic artist cards use HairColor. Native v2 cards additionally require
 * nativeHair with signed direction data and explicit source color settings; normal/ORM keep their ordinary meanings.
 */
struct MANTLERUNTIME_API FMantleCosmeticNativeEye
{
	FMantleNativeEyeSettings Settings;
	TMap<FName, FMantleCosmeticAssetRef> Textures;
};

/** Catalog form: immutable cooked direction texture plus the explicit source color recipe. */
struct MANTLERUNTIME_API FMantleCosmeticNativeHair
{
	FMantleNativeHairSettings Settings;
	FMantleCosmeticAssetRef Tangent;
};

struct MANTLERUNTIME_API FMantleCosmeticMaterial
{
	FString Role;
	/** Fixed client resource identifier; never a catalog-selected object path. */
	FString ClientMaterial;
	FMantleCosmeticAssetRef Albedo;
	FMantleCosmeticAssetRef Normal;
	FMantleCosmeticAssetRef ORM;
	/** Optional glow texture (sRGB, the albedo's shape) and its multiplier, 0 to 100 (#326 step 3c). Absent means no glow, as before. */
	FMantleCosmeticAssetRef Emissive;
	float EmissiveStrength = 1.0f;
	/** hair_cards only ("hairColor": [r, g, b], linear); unset elsewhere. */
	TOptional<FLinearColor> HairColor;
	/** Avatar face eyes only: fixed native shader settings and approved verified textures. */
	TOptional<FMantleCosmeticNativeEye> NativeEye;
	/** Audited normalized native Groom atlas profile; empty preserves artist alpha handling. */
	FString NativeHairProfile;
	TOptional<FMantleCosmeticNativeHair> NativeHair;
	/** Optional fixed mask-driven clothing color customization. */
	FMantleCosmeticAssetRef ColorMask;
	TArray<FMantleClothingColorRegion> ColorRegions;

	/** Role is hair_cards (limits.json sectionRoles; compared case-sensitively, as the API spells it). */
	bool IsHairCards() const;
};

/**
 * An avatar body's measurements as the catalog serves them ("bodyMetrics": backend cook.AvatarMetrics,
 * limits.json contentLimits.avatar_body.metrics), in cm, from its reference pose. standingHeightCm is the top of the
 * mesh (the face's on a MetaHuman avatar); eyeHeightCm the mean height of its eye bones, absent without any. Null on
 * an item cooked before bodyMetrics existed, and on anything that is not an avatar. The character's gameplay size is the
 * dedicated server's own read of these (POST /server/avatar/metrics), never a client's.
 */
struct MANTLERUNTIME_API FMantleAvatarBodyMetrics
{
	double StandingHeightCm = 0.0;
	TOptional<double> EyeHeightCm;
	double PelvisHeightCm = 0.0;
	double ArmLengthCm = 0.0;
	double LegLengthCm = 0.0;
	double ShoulderWidthCm = 0.0;
	double HipWidthCm = 0.0;
};

/** Approved internal source of one logical clothing item. */
struct MANTLERUNTIME_API FMantleCosmeticGarmentVariant
{
	FString Id;
	FString NativeSourceSize;
	FMantleCosmeticAssetRef Mesh;
	FMantleCosmeticAssetRef SourceShape;
	FMantleCosmeticAssetRef FaceMesh;
	FMantleCosmeticAssetRef Coverage;
	TArray<FMantleCosmeticMaterial> Materials;
};

/** An item with everything needed to load it (backend avatar.Item). */
struct MANTLERUNTIME_API FMantleCosmeticItem
{
	FString Id;
	/** The API's slot id ("avatar", "top", "acc_hat", ...). */
	FString Slot;
	EMantleCosmeticKind Kind = EMantleCosmeticKind::Unknown;
	/** Bumps whenever the item's assets change; the cache keys fits and built avatars by it. */
	int32 Version = 0;
	/** Seeded from a localDraft bundle entry (offline preview only): its id is registered with MantleCosmetic::RegisterLocalDraftId and never leaves the process. */
	bool bLocalDraft = false;
	/** Avatars: their appearance skeleton ("metahuman", "ue5mannequin", "ue4mannequin", "uefnmannequin") and whether they take clothing. */
	FString Skeleton;
	bool bGarmentCompatible = false;
	FString AvatarPublicationMode;
	/** Read-only server fact; absence/unknown defaults false. */
	bool bCustomizationEligible = false;

	FMantleCosmeticAssetRef Mesh;
	FMantleCosmeticAssetRef FaceMesh;
	FMantleCosmeticAssetRef Texture;
	FMantleCosmeticAssetRef Clip;
	FMantleCosmeticAssetRef SourceShape;
	FMantleCosmeticAssetRef Coverage;
	FMantleCosmeticAssetRef IrisMask;
	FMantleCosmeticAssetRef Dna;
	/** Overlays: the optional scar normal map ("normal"). The mask is the item's "texture". */
	FMantleCosmeticAssetRef Normal;
	TArray<FMantleCosmeticMaterial> Materials;
	TArray<FMantleCosmeticMaterial> FaceMaterials;
	TArray<FMantleCosmeticGarmentVariant> GarmentVariants;
	FString DefaultGarmentVariant;
	FString GarmentVariantPolicy;

	/** Avatars: per-socket overrides ("acc_hat" ...) for bodies whose proportions differ from the reference body's. */
	TMap<FString, FMantleCosmeticTransform> Sockets;
	/** Avatars: the bone voice lip-sync opens ("jawBone"; the API defaults it to FACIAL_C_Jaw on an avatar
	 *  with a MetaHuman face, in the cooked bone table's spelling). Empty: the avatar has no jaw (A3.6). */
	FString JawBone;
	/** Rigid accessories: the offset from the slot's socket. */
	FMantleCosmeticTransform Attach;
	/** Avatars: the body's measurements; unset when the catalog has none or they were unreadable. */
	TOptional<FMantleAvatarBodyMetrics> BodyMetrics;
	/**
	 * Avatars: "secondaryMotion", each mapped secondary motion chain's preset by chain id ("hair_a": "hair"), as the
	 * API spells them. A chain the body carries and this leaves out moves with its default preset. Empty when the item has
	 * none or it was unreadable.
	 */
	TMap<FString, FString> SecondaryMotion;

	/**
	 * The creator's item settings (#65, #136, #389: schema/avatar/limits.json itemSettings), plain top-level fields the
	 * API leaves out when unset; an absent, unreadable or unknown value is the default here. Each is only meaningful on
	 * the slots limits.json lists for it.
	 * - bTuckable (top): false marks a top that cannot be tucked in (the worn entry's tucked flag is then ignored).
	 * - bTallBoots (footwear): true puts the footwear over the bottom.
	 * - HairRule (acc_hat, acc_face, outerwear): "underIt", "hideAll" or "leaveAlone". Stored for the hair-under-hats work.
	 * - PairId (acc_ear_l, acc_ear_r): joins two earrings into a pair; empty: none. Stored for the earring pairs.
	 */
	bool bTuckable = true;
	bool bTallBoots = false;
	FString HairRule = TEXT("underIt");
	FString PairId;

	/** Fields that came with a URL but no usable cooked hash, for the log ("mesh", "materials[0].albedo (sha256 ...)"). */
	TArray<FString> UnverifiedAssets;

	/** "<id>@<version>": what fits and built avatars are keyed by. */
	FString VersionKey() const;
};

/** What one resolve call got back. */
struct MANTLERUNTIME_API FMantleCosmeticResolveResult
{
	/** The API answered and the body was read. False is a transient failure: the ids are retried. */
	bool bSuccess = false;
	int32 StatusCode = 0;
	FString Error;
	TArray<FMantleCosmeticItem> Items;
	/** Ids the API does not serve (unknown, delisted, not approved): taken down, removed locally. */
	TArray<FString> Missing;
	/** Ids answered with something this version cannot read: tried again later, not taken down. */
	TArray<FString> Unreadable;
};

/** The item lookup under the cache and the plugin's preview: POST /avatar/items/batch for real, a stub in tests. */
class MANTLERUNTIME_API IMantleCosmeticResolver
{
public:
	virtual ~IMantleCosmeticResolver() = default;

	/** Called on the game thread with at most 100 ids (FMantleCosmeticCacheSettings::MaxIdsPerResolve in the client).
	 *  OnDone is called exactly once, from any thread. */
	virtual void Resolve(const TArray<FString>& ItemIds, TFunction<void(const FMantleCosmeticResolveResult&)> OnDone) = 0;
};

namespace MantleCosmetic
{
	/** The logical controls shared across an item's sections, for detail/creator UI. */
	MANTLERUNTIME_API bool ReadClothingColorRegions(const TSharedPtr<FJsonObject>& Object,
		TArray<FMantleClothingColorRegion>& Out, FString& OutWhyNot);
	/** limits.json's section role for a groom's cards (FMantleCosmeticMaterial::IsHairCards). */
	inline constexpr const TCHAR* HairCardsRole = TEXT("hair_cards");
	inline constexpr const TCHAR* NativeHairProfileV1 = TEXT("metahuman_cards_v1");
	inline constexpr const TCHAR* NativeHairMaskedCardsV1 = TEXT("metahuman_masked_cards_v1");
	inline constexpr const TCHAR* NativeHairTranslucentCardsV1 = TEXT("metahuman_translucent_cards_v1");

	/** Shader family is independent of the body/face component that animates cards. */
	inline constexpr const TCHAR* NativeHairMaskedCardsV2 = TEXT("metahuman_masked_cards_v2");
	inline constexpr const TCHAR* NativeHairTranslucentCardsV2 = TEXT("metahuman_translucent_cards_v2");
	enum class ENativeHairProfile : uint8 { Artist, Legacy, MaskedCards, TranslucentCards, MaskedCardsV2, TranslucentCardsV2, Unsupported };
	inline bool RequiresNativeHairSettings(ENativeHairProfile Profile)
	{ return Profile == ENativeHairProfile::MaskedCardsV2 || Profile == ENativeHairProfile::TranslucentCardsV2; }
	inline ENativeHairProfile NativeHairProfileFromString(const FString& Value)
	{
		if (Value.IsEmpty()) return ENativeHairProfile::Artist;
		if (Value == NativeHairProfileV1) return ENativeHairProfile::Legacy;
		if (Value == NativeHairMaskedCardsV2) return ENativeHairProfile::MaskedCardsV2;
		if (Value == NativeHairTranslucentCardsV2) return ENativeHairProfile::TranslucentCardsV2;
		if (Value == NativeHairMaskedCardsV1) return ENativeHairProfile::MaskedCards;
		if (Value == NativeHairTranslucentCardsV1) return ENativeHairProfile::TranslucentCards;
		return ENativeHairProfile::Unsupported;
	}
	inline const TCHAR* NativeHairParentPath(ENativeHairProfile Profile, bool bLegacyFacial)
	{
		if (Profile == ENativeHairProfile::MaskedCardsV2) return TEXT("/Game/Mantle/Materials/Hair/MI_MantleHair_NativeMaskedV2.MI_MantleHair_NativeMaskedV2");
		if (Profile == ENativeHairProfile::TranslucentCardsV2) return TEXT("/Game/Mantle/Materials/Hair/MI_MantleHair_NativeTranslucentV2.MI_MantleHair_NativeTranslucentV2");
		if (Profile == ENativeHairProfile::Legacy) Profile = bLegacyFacial ? ENativeHairProfile::TranslucentCards : ENativeHairProfile::MaskedCards;
		if (Profile == ENativeHairProfile::MaskedCards) return TEXT("/Game/Mantle/Materials/Hair/MI_MantleHair_NativeCards.MI_MantleHair_NativeCards");
		if (Profile == ENativeHairProfile::TranslucentCards) return TEXT("/Game/Mantle/Materials/Hair/MI_MantleHair_NativeFacialCards.MI_MantleHair_NativeFacialCards");
		return nullptr;
	}

	/** "avatar", "skinned", "rigid", "emote"; Unknown for anything else. */
	MANTLERUNTIME_API EMantleCosmeticKind KindFromApi(const FString& Value);
	MANTLERUNTIME_API const TCHAR* KindName(EMantleCosmeticKind Kind);
	/** Any section binding opts the whole avatar into the geometry-only client profile. */
	MANTLERUNTIME_API bool UsesClientMaterials(const FMantleCosmeticItem& Item);
	MANTLERUNTIME_API bool ValidateClientMaterials(const FMantleCosmeticItem& Item, FString& OutWhyNot);
	/** Fixed body/face resource paths; eyes use the native procedural family. */
	MANTLERUNTIME_API FString ClientMaterialPath(const FString& Binding);
	MANTLERUNTIME_API bool IsClientMaterialBinding(const FString& Binding, const FString& Role, bool bFace);
	/** Verify every decoded LOD's semantic bindings before assigning client-owned resources. */
	MANTLERUNTIME_API bool ValidateClientMaterialGeometry(const FMantleSkinnedMesh& Mesh,
		const TArray<FMantleCosmeticMaterial>& Materials, bool bFace, FString& OutWhyNot);

	/** itm_u + 32 lowercase hex digits (the schema's item id pattern). */
	MANTLERUNTIME_API bool IsItemId(const FString& Value);

	/**
	 * Local-draft item ids (an avatar a creator is testing from an offline preview, never published). The offline
	 * preview registers each id it seeds from a localDraft bundle entry; nothing else does. A registered id is not a
	 * catalog id: no request to the backend and no replicated appearance may carry one. Thread-safe.
	 */
	MANTLERUNTIME_API void RegisterLocalDraftId(const FString& ItemId);
	MANTLERUNTIME_API bool IsLocalDraftId(const FString& ItemId);
	/** Whether any local-draft id is registered: false everywhere but a preview testing a draft avatar. */
	MANTLERUNTIME_API bool HasLocalDraftIds();
	/** Whether Text (a request path or body, a serialized descriptor) names any registered local-draft id. */
	MANTLERUNTIME_API bool ContainsLocalDraftId(const FString& Text);
	/** Test seam: forgets every registered id. */
	MANTLERUNTIME_API void ClearLocalDraftIdsForTesting();

	/**
	 * The POST /avatar/items/batch body, {"ids":[...]} plus "placeId" while a place is set (SetBatchPlaceId), condensed
	 * JSON. With a place the backend serves the versions that place's session pins (#296), for a caller seated in it.
	 */
	MANTLERUNTIME_API FString BuildItemBatchBody(const TArray<FString>& ItemIds, bool bPlacePath = true);

	/**
	 * The place whose session this process is seated in, which every batch call then names (the Batch place path), or
	 * empty: the plain path. Set by a player's client that joined a session; never by a server, a local run or a preview,
	 * where no seat exists. Thread-safe.
	 */
	MANTLERUNTIME_API void SetBatchPlaceId(const FString& PlaceId);
	MANTLERUNTIME_API FString GetBatchPlaceId();
	/** Changes whenever SetBatchPlaceId changes the place: a cheap check (no lock, no string) that what was resolved under another place is stale. */
	MANTLERUNTIME_API uint32 BatchPlaceSerial();

	/** What a cache or lookup keys an item version by: "<id>" for no version (0, as the session serves it), else "<id>@<version>". */
	MANTLERUNTIME_API FString ItemKey(const FString& ItemId, int32 Version);

	/**
	 * POST /places/{id}/avatar-storage/resolve's {items, missing: [{kind, item, version}]}: the items (the same shape as a
	 * batch's) at their pinned versions, and the item ids that did not resolve. False when the answer is not that shape.
	 */
	MANTLERUNTIME_API bool ParseAvatarStorageResolve(const FString& Json, TArray<FMantleCosmeticItem>& OutItems,
		TArray<FString>& OutMissing, FString& OutWhyNot);

	/**
	 * Items a local run has resolved through the owner's resolve route (a place with no live session to be seated in): the
	 * API resolver answers these ids from here instead of asking Batch, only while no place is set (SetBatchPlaceId). Registering
	 * replaces whatever was pinned before, and makes records resolved earlier stale (BatchPlaceSerial). Thread-safe.
	 */
	MANTLERUNTIME_API void RegisterPinnedItems(const TArray<FMantleCosmeticItem>& Items);
	MANTLERUNTIME_API bool FindPinnedItem(const FString& ItemId, FMantleCosmeticItem& OutItem);
	MANTLERUNTIME_API void ClearPinnedItemsForTesting();

	/** Strict server publication fact. No descriptor or editor checkbox can set eligibility. */
	MANTLERUNTIME_API bool ReadAvatarPublication(const TSharedPtr<FJsonObject>& Object, const FString& Where,
		bool bAvatar, const FString& Skeleton, bool bGarmentCompatible, FString& OutMode, bool& bOutEligible, FString& OutWhyNot);

	/**
	 * POST /avatar/items/batch's {items, missing} read for loading: each item's kind, version, skeleton and every
	 * cooked asset with its URL and cooked hash. An asset reference is read in either of two shapes, "<name>":
	 * {url, cookedHash, cookedBytes} or the flat "<name>Url" / "<name>CookedHash" / "<name>CookedBytes" (materials:
	 * albedo, normal, orm); null or absent means none. A URL without a usable blake3 cooked hash is kept, named in
	 * the item's UnverifiedAssets, and never fetched. Items of an unknown kind are kept with kind Unknown; an item
	 * that cannot be read fails the whole answer, unless OutUnreadable is given: then it is left out and its id added there
	 * (an entry that is not an object or has no id still fails the answer).
	 */
	MANTLERUNTIME_API bool ParseItemBatch(const FString& Json, TArray<FMantleCosmeticItem>& OutItems, TArray<FString>& OutMissing,
		FString& OutWhyNot, TArray<FString>* OutUnreadable = nullptr);

	/**
	 * An item's "secondaryMotion": an object of chain id to preset id, both strings. Absent or null: true and Out
	 * empty. Ids are kept as sent (the runtime ignores ones it does not know). Anything else is false with a why-not and
	 * Out empty. Where prefixes the why-not.
	 */
	MANTLERUNTIME_API bool ReadSecondaryMotion(const TSharedPtr<FJsonValue>& Value, const FString& Where, TMap<FString, FString>& Out,
		FString& OutWhyNot);

	/**
	 * The creator's item settings (limits.json itemSettings) of an item or card object: tuckable and tallBoots (booleans),
	 * hairRule (underIt, hideAll or leaveAlone) and pairId (a string). Each is a plain top-level field the API leaves out
	 * when unset; one that is absent, null, of the wrong type or (hairRule) not one of the three rules leaves the value
	 * passed in alone, so a caller starts from the defaults (true, false, "underIt", empty) and a bad value never fails an answer.
	 */
	MANTLERUNTIME_API void ReadItemSettings(const TSharedPtr<FJsonObject>& Object, bool& bInOutTuckable, bool& bInOutTallBoots,
		FString& InOutHairRule, FString& InOutPairId);

	/**
	 * An item's "bodyMetrics". Absent or null: true with Out unset. An object: its six lengths are required,
	 * finite and not negative (standingHeightCm above 0), eyeHeightCm optional (absent or null: unset); keys it does not
	 * know are ignored. Anything else is false with a why-not, and Out unset. Where prefixes the why-not.
	 */
	MANTLERUNTIME_API bool ReadBodyMetrics(const TSharedPtr<FJsonValue>& Value, const FString& Where,
		TOptional<FMantleAvatarBodyMetrics>& Out, FString& OutWhyNot);

	/**
	 * POST /server/avatar/metrics's answer, {items: [{id, bodyMetrics}], missing: [id]}: every item's metrics by
	 * id (unset for an item with none, or whose metrics are unreadable), and the ids the catalog does not serve. False
	 * when the answer is not that shape.
	 */
	MANTLERUNTIME_API bool ParseServerBodyMetrics(const FString& Json, TMap<FString, TOptional<FMantleAvatarBodyMetrics>>& OutMetrics,
		TArray<FString>& OutMissing, FString& OutWhyNot);

	/** POST /avatar/items/batch through FMantleApiClient (the process's API address and sign-in: a player's in the
	 *  client, the creator's in the editor). */
	MANTLERUNTIME_API TSharedRef<IMantleCosmeticResolver> CreateApiResolver();
}
