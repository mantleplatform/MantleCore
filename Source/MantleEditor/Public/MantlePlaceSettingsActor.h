// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Info.h"
#include "Materials/MaterialInterface.h"
#include "MantleThumbnailChoice.h"
#include "UObject/SoftObjectPtr.h"

#include "MantlePlaceSettingsActor.generated.h"

struct FMantleSettings;
struct FMantleAudience;
struct FMantleEnvironmentSettings;
struct FMantlePlacingSettings;
struct FMantleWorldItemsSettings;
struct FMantleFistsSettings;
struct FMantleMinimapSettings;
struct FMantleStorageEntry;
struct FMantleAvatarStorageEntry;
struct FMantlePlayStyle;

/** How a player who dies is placed back into the world (the place file's settings.respawnMode). */
UENUM()
enum class EMantleRespawnMode : uint8
{
	/** The Player Start closest to where the player died. */
	Nearest,
	/** Any Player Start, picked at random. */
	Random,
	/** Always the first Player Start. */
	First,
};

/** What becomes of the pieces players place with placing mode (the place file's settings.placing.persistence). In EMantlePlacingPersistence's order. */
UENUM()
enum class EMantlePlacePersistence : uint8
{
	/** Placed pieces last until the server ends. */
	None,
	/** Placed pieces are saved and come back when the server starts: private servers keep them online, self-hosted servers keep them beside themselves, public servers keep nothing. */
	Server,
};

/**
 * A place's maturity rating (#320), the place file's audience.maturity. In EMantleMaturity's
 * order. A placeholder until #42 decides the real rating taxonomy.
 */
UENUM()
enum class EMantlePlaceMaturity : uint8
{
	/** Not rated. Treated as the most restrictive rating once ratings are enforced. */
	Unrated,
	Everyone,
	Teen,
	Mature,
};

/** A platform a place may be offered on (#320). In EMantlePlatform's order; a bit in Platforms. */
UENUM(meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "false"))
enum class EMantlePlacePlatform : uint8
{
	PC,
	PlayStation,
	Xbox,
	Switch,
	IOS UMETA(DisplayName = "iOS"),
	Android,
};

/**
 * The weather a place starts in (#532), the place file's settings.environment.weather. LevelSky and
 * Natural both leave the key out; the rest are EMantleWeatherState's members, in its order, two steps up.
 */
UENUM()
enum class EMantlePlaceWeather : uint8
{
	/**
	 * The level's own look: a level with a sky of its own (clouds, an atmosphere, a sky light or a sun) is held at
	 * the weather its clouds show, or Clear; one without changes on its own.
	 */
	LevelSky UMETA(DisplayName = "Level's Sky"),
	/** The natural weather: mostly clear, changing on its own (even on a level with its own sky). */
	Natural,
	Clear,
	PartlyCloudy UMETA(DisplayName = "Partly Cloudy"),
	Overcast,
	Rain,
	Storm,
	Cloudy,
	Foggy,
	LightRain UMETA(DisplayName = "Light Rain"),
	LightSnow UMETA(DisplayName = "Light Snow"),
	Snow,
	Blizzard,
	DustCalm UMETA(DisplayName = "Dust (Calm)"),
	DustStorm UMETA(DisplayName = "Dust Storm"),
};

/**
 * Whether the level's sun lights the place (#722), the place file's settings.environment.sun.direct. Automatic and
 * Always both leave the key out; Never writes false.
 */
UENUM()
enum class EMantlePlaceDirectSun : uint8
{
	/** The export decides: no direct sun when no spawn point is in the sun's light (a sealed room), the level's sun otherwise. */
	Automatic,
	/** The level's sun lights the place, whatever the export finds. */
	Always,
	/** No direct sun: only the sky lights the place. */
	Never,
};

/**
 * Whether the place is outdoors or indoors (the place file's settings.environment.outdoors). Outdoor leaves the key out;
 * Indoor writes false. Nothing about the level changes it: it is what the creator chooses, Outdoor unless they say Indoor.
 */
UENUM()
enum class EMantlePlaceIndoorOutdoor : uint8
{
	/** Mantle's own sky, sun, clouds, fog and weather, with its day and night. */
	Outdoor,
	/** Only the level's own lights: no Mantle sun, sky, clouds or fog, and the weather stays clear. */
	Indoor,
};

/**
 * The color-grading preset a place starts in (#532), the place file's
 * settings.environment.colorGrading. None is the key left out; the rest are Environment.ColorGrading's
 * presets, numbered as MantleEnvironmentOverrideValues numbers them.
 */
UENUM()
enum class EMantlePlaceColorGrading : uint8
{
	/** No preset: the game's own color grading. */
	None,
	Warm,
	Cool,
	Noir,
	Sepia,
	Vivid,
	Faded,
};

/** The minimap's outline (#167), the place file's settings.minimap.shape. In EMantleMinimapShape's order. */
UENUM()
enum class EMantlePlaceMinimapShape : uint8
{
	Circle,
	Square,
};

/** The screen point the minimap sits against (#167), settings.minimap.anchor. In EMantleMinimapAnchor's order. */
UENUM()
enum class EMantlePlaceMinimapAnchor : uint8
{
	TopLeft UMETA(DisplayName = "Top Left"),
	TopCenter UMETA(DisplayName = "Top Center"),
	TopRight UMETA(DisplayName = "Top Right"),
	CenterLeft UMETA(DisplayName = "Center Left"),
	CenterRight UMETA(DisplayName = "Center Right"),
	BottomLeft UMETA(DisplayName = "Bottom Left"),
	BottomCenter UMETA(DisplayName = "Bottom Center"),
	BottomRight UMETA(DisplayName = "Bottom Right"),
};

/** What is at the top of the minimap (#167), settings.minimap.rotate. In EMantleMinimapRotate's order. */
UENUM()
enum class EMantlePlaceMinimapRotate : uint8
{
	/** The map turns with where the player looks. */
	Camera UMETA(DisplayName = "Turns with the Camera"),
	/** North is always at the top. */
	North UMETA(DisplayName = "North Up"),
};

/** Which other players the minimap shows (#167), settings.minimap.players. In EMantleMinimapPlayers's order. */
UENUM()
enum class EMantlePlaceMinimapPlayers : uint8
{
	/** The players near enough to be in the world around you, as dots. */
	Nearby UMETA(DisplayName = "Nearby Players"),
	Off UMETA(DisplayName = "None"),
};

/** Where the place's map picture comes from (#167). */
UENUM()
enum class EMantlePlaceMapPicture : uint8
{
	/** Drawn from the level at every publish: roads, buildings, water, parks and ground in flat colors. */
	Automatic UMETA(DisplayName = "Made Automatically"),
	/** A picture you made, stretched over the same area. */
	Own UMETA(DisplayName = "My Own Picture"),
};

/** How every player's camera and movement work from the start (#232), the place file's settings.playStyle. In EMantlePlayStyle's order. */
UENUM()
enum class EMantlePlacePlayStyle : uint8
{
	/** Mantle's normal first and third person camera. */
	Default,
	/** A high camera over the character, with WASD and the left stick moving relative to the screen. */
	TopDown UMETA(DisplayName = "Top-Down"),
	/** A side-on camera that follows the character along a flat path, with movement held to that path. */
	SideScroll UMETA(DisplayName = "Side-Scroll"),
};

/**
 * The Top-Down play style's options (#232), the place file's settings.playStyle.options: the same ones Player:SetPlayStyle
 * takes, with the schema's ranges and defaults. Lengths are cm, angles degrees. Only options changed from these are published.
 */
USTRUCT()
struct MANTLEEDITOR_API FMantleTopDownSetting
{
	GENERATED_BODY()

	/** The camera's distance from the character, cm. Must sit between Min Distance and Max Distance. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "400", ClampMax = "5000", UIMin = "400", UIMax = "5000"))
	float Distance = 1400.0f;

	/** The closest players can zoom in, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "400", ClampMax = "5000", UIMin = "400", UIMax = "5000"))
	float MinDistance = 800.0f;

	/** The farthest players can zoom out, cm. Set Min Distance and Max Distance to Distance to lock the zoom. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "400", ClampMax = "5000", UIMin = "400", UIMax = "5000"))
	float MaxDistance = 2400.0f;

	/** Degrees the camera looks down: 89 is almost straight down. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "20", ClampMax = "89", UIMin = "20", UIMax = "89"))
	float Pitch = 55.0f;

	/** The world heading the camera looks along, degrees: screen-up is that heading. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (UIMin = "-180", UIMax = "180"))
	float Yaw = 0.0f;

	/** How wide the camera sees, degrees. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (DisplayName = "Field of View", ClampMin = "30", ClampMax = "90", UIMin = "30", UIMax = "90"))
	float FieldOfView = 60.0f;

	/** Adds walking to where the player clicks the middle mouse button. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	bool bClickToMove = false;

	/** Hides what stands between the camera and the character, on each player's own screen. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	bool bHideWalls = true;
};

/** Where the Side-Scroll camera stops (#229), the place file's settings.playStyle.options.Bounds: cm along the Path from its first point. */
USTRUCT()
struct MANTLEEDITOR_API FMantleSideScrollBoundsSetting
{
	GENERATED_BODY()

	/** The camera stops here going back along the path, cm from its first point. Must be below Max. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "0", UIMin = "0"))
	float Min = 0.0f;

	/** The camera stops here going forward along the path, cm from its first point. At most the path's length. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "0", UIMin = "0"))
	float Max = 1000.0f;
};

/**
 * The Side-Scroll play style's options (#229), the place file's settings.playStyle.options: the same ones Player:SetPlayStyle
 * takes, with the schema's ranges and defaults. Lengths are cm, angles degrees. Only options changed from these are published.
 */
USTRUCT()
struct MANTLEEDITOR_API FMantleSideScrollSetting
{
	GENERATED_BODY()

	/**
	 * The path players are held to, as world points joined by straight lines: 2 to 64 points, each line at least 50 cm long. Only X
	 * and Y count; the path is flat. Empty: a straight line along +X through where each player stands when the style starts.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	TArray<FVector> Path;

	/** How far the camera sits from the path, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "300", ClampMax = "5000", UIMin = "300", UIMax = "5000"))
	float Distance = 1000.0f;

	/** How far above the character the camera looks, cm. The camera never tilts. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "-500", ClampMax = "1000", UIMin = "-500", UIMax = "1000"))
	float Height = 100.0f;

	/** How far ahead of the character, the way it faces, the camera aims, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "0", ClampMax = "1000", UIMin = "0", UIMax = "1000"))
	float LookAhead = 150.0f;

	/** How wide the camera sees, degrees. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (DisplayName = "Field of View", ClampMin = "30", ClampMax = "120", UIMin = "30", UIMax = "120"))
	float FieldOfView = 65.0f;

	/** Stop the camera at Bounds instead of letting it follow the whole path. Needs a Path. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (InlineEditConditionToggle))
	bool bSetBounds = false;

	/** Where the camera stops, cm along the Path from its first point. Needs a Path. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (EditCondition = "bSetBounds"))
	FMantleSideScrollBoundsSetting Bounds;
};

/**
 * What one landscape paint layer looks like in Mantle (#466). A landscape's own material blends its
 * layers in ways a player's client cannot rebuild, so each painted layer is published as one place
 * material, flattened and uploaded like any mesh's, repeated across the terrain every TilingCm.
 */
USTRUCT()
struct MANTLEEDITOR_API FMantleTerrainLayerSetting
{
	GENERATED_BODY()

	/** The paint layer's name, as the landscape's Paint tab (its layer info) shows it. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName Layer;

	/** The material the layer is drawn with in Mantle: its base color, normal and roughness maps and values. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	TObjectPtr<UMaterialInterface> Material;

	/** How big one repeat of the material's textures is on the ground, in cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "1", ClampMax = "100000", UIMin = "50", UIMax = "5000"))
	float TilingCm = 400.0f;

	/**
	 * The one landscape this entry draws, for a level whose landscapes paint a layer of the same name differently. Empty: every
	 * landscape's layer of this name. An entry for a landscape wins over an entry for every landscape.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (AllowedClasses = "/Script/Landscape.Landscape"))
	TSoftObjectPtr<AActor> Landscape;

	/** Whether this entry draws the landscape at LandscapePath: it names that landscape, or none. */
	bool AppliesTo(const FSoftObjectPath& LandscapePath) const { return Landscape.IsNull() || Landscape.ToSoftObjectPath() == LandscapePath; }
};

/**
 * One library item a place holds (#614 stage 4): a name the place's VehicleSpawns use, and the item
 * version it pins. Published as the place file's storage[]. Tools > Mantle > Library (stage 6) fills
 * it; the Details panel stays a plain way to rename or remove an entry.
 */
USTRUCT()
struct MANTLEEDITOR_API FMantleStorageSetting
{
	GENERATED_BODY()

	/** The name a VehicleSpawn's Storage Item uses: a letter, then up to 63 letters, digits or underscores. Unique in the place. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FString Name;

	/** The library item's id: itm_u and 32 lowercase hex digits. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FString Item;

	/** The item version the place is pinned to. Publishing a newer version never changes it. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "1"))
	int32 Version = 1;

	/**
	 * What the item is (#838): "vehicle", "weapon" or "script", recorded when Tools > Mantle > Library or a publish added the
	 * entry. Empty for an entry typed in by hand: Mantle checks its kind when the place is published.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Mantle")
	FString Kind;

	/**
	 * A script package's manifest as JSON (#838), {name, description, parameters}, when the Library panel or a publish knew it:
	 * a Script Point's Details panel shows its parameters from it. Not shown, not published.
	 */
	UPROPERTY()
	FString Manifest;

	/**
	 * A script package's settings (#838 stage 6), set once for the whole package: setting name to value, every value text whatever
	 * its type. Published as the storage entry's settings. With a known manifest the Details panel draws one typed row per declared
	 * setting (FMantleStorageSettingCustomization) instead of this map.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	TMap<FString, FString> Settings;
};

/**
 * One avatar item a place stores (mantle#296): a name, and the item version it is pinned to. Published as the place file's
 * avatarStorage[]. Tools > Mantle > Library (Avatar items) fills it; the same list holds #326's custom avatars (Kind customAvatar).
 */
USTRUCT()
struct MANTLEEDITOR_API FMantleAvatarStorageSetting
{
	GENERATED_BODY()

	/** What scripts, NPCs and looks call the entry: a letter, then up to 63 letters, digits or underscores. Unique in the place's avatar storage. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FString Name;

	/** "avatarItem" (a body, hair, clothing or emote), "customAvatar" or "animPack" (an animation pack). */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FString Kind = TEXT("avatarItem");

	/** The item's id: itm_u and 32 lowercase hex digits. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FString Item;

	/** The item version the place is pinned to. A newer version never reaches the place until you move the entry and publish again. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "1"))
	int32 Version = 1;

	/**
	 * Load when a player joins (#326): the avatar's files are fetched in the background as a player arrives, so it shows without a
	 * wait. At most 8 entries per place, since every joining player downloads what they name.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (DisplayName = "Load when a player joins"))
	bool bPreload = false;
};

/**
 * A level's Mantle place settings (#266). One per level: "Tools > Mantle > Place settings"
 * finds or adds it, and the exporter reads it into the place file's settings. A level
 * without one publishes the defaults.
 *
 * An AInfo, so the exporter treats it as infrastructure rather than an entity, and it needs
 * no change to the project's World Settings class.
 */
UCLASS(placeable, meta = (DisplayName = "Mantle Place Settings"),
	hidecategories = (Actor, Advanced, Cooking, DataLayers, HLOD, Input, LevelInstance, Networking, Physics, Replication, WorldPartition))
class MANTLEEDITOR_API AMantlePlaceSettingsActor : public AInfo
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	/** A ninth "Load when a player joins" is refused: the box is unticked again and the creator is told why. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	/** How many players one server holds. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = "1", ClampMax = "100", UIMin = "1", UIMax = "100"))
	int32 MaxPlayers = 16;

	/**
	 * How strongly everything falls, in cm/s^2, pulling down: 980 is Earth's gravity, 490 half
	 * of it, 0 none. Applied to the world on the server and every client (#453).
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (UIMin = "0", UIMax = "4000"))
	double Gravity = 980.0;

	/** Where a player who dies comes back. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	EMantleRespawnMode RespawnMode = EMantleRespawnMode::Nearest;

	/**
	 * Let other players host community servers for this place. Off by default: only you can
	 * host it. Places that turn this on need a Mantle client from after #178 to load.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	bool bAllowCommunityServers = false;

	/**
	 * Let other players create private servers for this place, to play it with the people they
	 * invite. Off by default: only you can. Places that turn this on need a Mantle client from
	 * after #416 to load.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	bool bAllowPrivateServers = false;

	/**
	 * Let players pull each other out of this place's cars: the vehicle key at an occupied seat
	 * takes it, throwing its occupant out. On by default. Places that turn this off need a Mantle
	 * client from after #546 to load.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	bool bCarjacking = true;

	// Health and combat (#332): both on by default in the editor, so a new place plays as Mantle always has. Only a switch that is
	// on is published (settings.health, settings.combat); a place file that leaves one out means it is off at runtime, and a place
	// that turns one on needs a Mantle client from after #332 to load. A script can change either for one player with
	// Player.HealthEnabled and Player.CombatEnabled.

	/** Players have health, take damage, can die and respawn. On by default. Turn it off for a place where nothing hurts a player and nobody dies. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style")
	bool bHealth = true;

	/** Players can punch, guard and dodge. On by default. Weapons a script gives out work either way. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style")
	bool bCombat = true;

	// How bare hands hit (settings.fists): only the numbers that differ from the usual ones are published, and a place that sets
	// one needs a Mantle client that reads settings.fists to load.

	/** How much a punch hurts. 20 is the usual. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style", meta = (DisplayName = "Punch Damage", ClampMin = 0, ClampMax = 1000, EditCondition = "bCombat"))
	float FistDamage = 20.0f;

	/** How far a punch reaches, in cm. 100 is the usual. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style", meta = (DisplayName = "Punch Reach (cm)", ClampMin = 30, ClampMax = 1000, EditCondition = "bCombat"))
	float FistReach = 100.0f;

	/** A fully charged punch hurts this many times as much. 2 is the usual. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style", meta = (DisplayName = "Charged Punch Multiplier", ClampMin = 1, ClampMax = 10, EditCondition = "bCombat"))
	float FistHeavyMultiplier = 2.0f;

	/** How many seconds a punch takes to charge fully. 1 is the usual. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style", meta = (DisplayName = "Punch Charge Time (seconds)", ClampMin = 0.1, ClampMax = 10, EditCondition = "bCombat"))
	float FistChargeSeconds = 1.0f;

	// The play style (#232, #229): how every player's camera and movement work from the start. A script can change it for one
	// player with Player:SetPlayStyle. Default publishes nothing.

	/** The style every player starts in. Default is Mantle's normal first and third person play. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style")
	EMantlePlacePlayStyle PlayStyle = EMantlePlacePlayStyle::Default;

	/** The Top-Down camera's options. Only options changed from their defaults are published. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style",
		meta = (DisplayName = "Top-Down Options", EditCondition = "PlayStyle == EMantlePlacePlayStyle::TopDown", EditConditionHides))
	FMantleTopDownSetting TopDown;

	/** The Side-Scroll camera's options and path. Only options changed from their defaults are published. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Play Style",
		meta = (DisplayName = "Side-Scroll Options", EditCondition = "PlayStyle == EMantlePlacePlayStyle::SideScroll", EditConditionHides))
	FMantleSideScrollSetting SideScroll;

	// Placing mode (#184): what is kept of the pieces players place with the Placing API. A script
	// turns placing mode on; nothing here does. Only values changed from these defaults are
	// published; a place that changes any needs a Mantle client from after #184 to load.

	/** Whether the pieces players place are saved. Server brings them back the next time the server starts. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Placing")
	EMantlePlacePersistence PlacedPieces = EMantlePlacePersistence::None;

	/** Set the most placed pieces with Max Placed Pieces instead of the most any place may have. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Placing", meta = (InlineEditConditionToggle))
	bool bSetMaxPlacedPieces = false;

	/** The most pieces players can have placed at once in this place, all players together. 2000 is the most any place may have. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Placing",
		meta = (EditCondition = "bSetMaxPlacedPieces", ClampMin = "1", ClampMax = "2000", UIMin = "1", UIMax = "2000"))
	int32 MaxPlacedPieces = 2000;

	// World items (#235): the items scripts and Item Spawns put in the world. A script turns world items on; nothing here does. Only
	// a value changed from its default is published; a place that changes one needs a Mantle client from after #235 to load.

	/** Keep the items lying in the world when the server stops, and bring them back when it starts. Off by default: world items last until the server ends. */
	UPROPERTY(EditAnywhere, Category = "Mantle|World Items")
	bool bSaveWorldItems = false;

	// The place's default look (#532): what every player starts in, with or without a script. A
	// server script's Environment writes change it from there. Only values changed from these
	// defaults are published; a place that changes any needs a Mantle client from after #532 to load.

	/** Start the clock at Clock Time instead of the default morning. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (InlineEditConditionToggle))
	bool bSetClockTime = false;

	/**
	 * The hour the clock is at when a server starts: 12 is noon, 21 night. It runs on from there at
	 * Time Scale.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment",
		meta = (EditCondition = "bSetClockTime", ClampMin = "0", ClampMax = "24", UIMin = "0", UIMax = "24"))
	double ClockTime = 12.0;

	/** How fast the clock runs: 1 is the normal 30-minute day, 0 stops it, 2 runs it twice as fast. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (ClampMin = "0", ClampMax = "60", UIMin = "0", UIMax = "4"))
	double TimeScale = 1.0;

	/**
	 * The weather players start in. Level's Sky (the default) holds a level with a sky of its own at the weather its
	 * clouds show, or Clear, and lets any other level change on its own; Natural lets it change on its own even then;
	 * any other choice holds it there until a script changes it.
	 * Saved by name and against the default, so an actor that never touched this loads as Level's Sky, as before.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment")
	EMantlePlaceWeather Weather = EMantlePlaceWeather::LevelSky;

	/** Set the sky light's strength with Sky Light Intensity instead of letting the export estimate it from the level's sky light. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (InlineEditConditionToggle))
	bool bSetSkyLightIntensity = false;

	/**
	 * How strongly Mantle's own sky light shines: 1 is its full outdoor sky, 0 none. An indoor level wants it low, or its
	 * walls are lit by a sky the level does not show. Left unset, the export estimates it from the level's sky light.
	 * Places that set it need a Mantle client that reads the sky light setting to load.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (EditCondition = "bSetSkyLightIntensity", ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1"))
	double SkyLightIntensity = 1.0;

	/**
	 * Whether the level's sun lights the place. Automatic turns it off for a level whose spawn points are all in the shade
	 * of its own meshes (a sealed room), as the editor's baked lighting shows it; Always and Never decide it yourself.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment")
	EMantlePlaceDirectSun DirectSun = EMantlePlaceDirectSun::Automatic;

	/**
	 * Whether the place is outdoors or indoors. Outdoor (the default) gets Mantle's own sky, sun, clouds, fog, weather and day and night.
	 * Indoor is lit only by the level's own lights: Mantle adds no sun, sky, clouds or fog, and the weather stays clear. Nothing in
	 * the level changes this, so a level with no sun or sky of its own is still outdoors unless you choose Indoor.
	 * Choose Indoor only for a place that should have no Mantle sky, sun or weather at all. Inside areas of an outdoor place look
	 * right as long as their ceilings and walls block the sun: the camera adjusts its exposure on its own.
	 * Indoor places need a Mantle client that reads the sky light setting to load.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (DisplayName = "Indoor or Outdoor"))
	EMantlePlaceIndoorOutdoor IndoorOutdoor = EMantlePlaceIndoorOutdoor::Outdoor;

	/** A color multiplied over the whole picture. White leaves it unchanged. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (HideAlphaChannel))
	FColor ColorTint = FColor::White;

	/** How colorful the picture is: 0 is black and white, 1 unchanged, 2 doubled. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (ClampMin = "0", ClampMax = "2", UIMin = "0", UIMax = "2"))
	double Saturation = 1.0;

	/** Set the bloom with Bloom instead of keeping the game's own. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (InlineEditConditionToggle))
	bool bSetBloom = false;

	/** How strongly bright things glow: 0 is no glow, up to 4. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment",
		meta = (EditCondition = "bSetBloom", ClampMin = "0", ClampMax = "4", UIMin = "0", UIMax = "4"))
	double Bloom = 1.0;

	/** Set the exposure with Exposure instead of keeping the game's own. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (InlineEditConditionToggle))
	bool bSetExposure = false;

	/**
	 * Makes the picture brighter or darker, in stops: 0 is the game's own, +1 doubles the light the camera takes in, -1 halves it.
	 * Upload leaves the level's own exposure out of an outdoor place, because it was tuned for a different sky; this is how you
	 * choose one on purpose. Off by default.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment",
		meta = (EditCondition = "bSetExposure", ClampMin = "-4", ClampMax = "4", UIMin = "-4", UIMax = "4"))
	double Exposure = 0.0;

	/** Set the sun's brightness with Sun Brightness instead of keeping the game's own. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (InlineEditConditionToggle))
	bool bSetSunBrightness = false;

	/**
	 * How bright the level's sun shines, as a multiple of the game's own sun: 1 is the game's sun, 0.5 half as bright, 2 twice as
	 * bright, up to 4. Upload gives the sun the game's brightness, because the level's own was tuned for a different sky; this is how
	 * you choose a different one on purpose. Off by default. Needs a Directional Light in the level.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment",
		meta = (EditCondition = "bSetSunBrightness", ClampMin = "0", ClampMax = "4", UIMin = "0", UIMax = "4"))
	double SunBrightness = 1.0;

	/** A color-grading look for the whole picture. None keeps the game's own. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment")
	EMantlePlaceColorGrading ColorGrading = EMantlePlaceColorGrading::None;

	/**
	 * How strongly the color grading shows, this one or one a script picks: 1 is the full look, 0
	 * none of it.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Environment", meta = (ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1"))
	double ColorGradingIntensity = 1.0;

	/**
	 * Who this place is for. Carried on its catalog card and used by the catalog's filters;
	 * nothing restricts who can join yet. Places that set a rating or limit their platforms
	 * need a Mantle client from after #320 to load.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Audience")
	EMantlePlaceMaturity Maturity = EMantlePlaceMaturity::Unrated;

	/** Offer this place on every platform, including ones Mantle adds later. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Audience")
	bool bAllPlatforms = true;

	/**
	 * The platforms this place may be offered on, when not all of them: for a place too heavy
	 * for phones, say. Choose at least one.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Audience",
		meta = (Bitmask, BitmaskEnum = "/Script/MantleEditor.EMantlePlacePlatform", EditCondition = "!bAllPlatforms"))
	int32 Platforms = 0;

	/**
	 * Meshes, materials and sounds to publish with the place though nothing in the level uses them,
	 * so its scripts can spawn or play them by id. Each is converted, checked and uploaded exactly
	 * like placed content; a mesh brings its own slot materials. Publish logs each one's id as
	 * "Script asset <path> = <id>", and lists them in Script Asset Ids below.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Scripts",
		meta = (AllowedClasses = "/Script/Engine.StaticMesh,/Script/Engine.MaterialInterface,/Script/Engine.SoundWave"))
	TArray<TSoftObjectPtr<UObject>> ScriptAssets;

	/**
	 * The id scripts use for each Script Asset, "<path> = <id>", from this editor session's last
	 * publish. Not saved: publish again to see them after reopening the level.
	 */
	UPROPERTY(VisibleAnywhere, Transient, Category = "Mantle|Scripts", meta = (DisplayName = "Script Asset Ids"))
	TArray<FString> PublishedScriptAssetIds;

	/**
	 * The level's landscapes as players see them (#466): one entry per paint layer, naming the material it
	 * is drawn with. An entry is for every landscape's layer of its name, or for one landscape (its Landscape),
	 * which wins over an entry for every landscape. Up to 8 painted layers publish per landscape. A landscape
	 * with no painted layer is drawn with the first entry that is for it.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Terrain")
	TArray<FMantleTerrainLayerSetting> TerrainLayers;

	/**
	 * The library items this place holds (#614 stage 4), at most 32: vehicle spawns name one by its Name in
	 * their Storage Item. Places that store any need a Mantle client from after #614 stage 4 to load.
	 * Find and add items with Tools > Mantle > Library: it adds, updates and removes entries here as undoable steps.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Storage",
		meta = (ToolTip = "The library items this place holds, at most 32. Vehicle Spawns name one by its Name in their Storage Item. Find and add items with Tools > Mantle > Library."))
	TArray<FMantleStorageSetting> Storage;

	/**
	 * The avatar items (bodies, hair, clothing, emotes) and custom avatars this place stores (mantle#296), at most 1,000, each
	 * pinned to a version. NPCs, session looks and the editor shop name an entry by its name or item id. Add and move entries
	 * with Tools > Mantle > Library (Avatar items): a newer version reaches the place only when you move the entry.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Storage",
		meta = (ToolTip = "The avatar items this place stores, at most 1,000. Add them with Tools > Mantle > Library (Avatar items)."))
	TArray<FMantleAvatarStorageSetting> AvatarStorage;

	// The minimap and full-screen map (#167). Every place gets a map picture at every publish, drawn from the level or your own;
	// these set how players first see the minimap. A script can show, hide or change it while playing. Only values changed from
	// these defaults are published.

	/** Show the minimap when a player joins. Off by default: the map picture still publishes, and a script can turn the minimap on. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Show the Minimap"))
	bool bShowMinimap = false;

	/** The minimap's outline. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Shape"))
	EMantlePlaceMinimapShape MinimapShape = EMantlePlaceMinimapShape::Circle;

	/** The screen corner or edge the minimap sits against. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Screen Position"))
	EMantlePlaceMinimapAnchor MinimapAnchor = EMantlePlaceMinimapAnchor::TopLeft;

	/** How far it sits in from that corner or edge, across and down, in screen points (positive moves it inward). */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Offset", ClampMin = "-1000", ClampMax = "1000", UIMin = "-200", UIMax = "400"))
	FVector2D MinimapOffset = FVector2D(16.0, 16.0);

	/** How wide the minimap is, in screen points. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Size", ClampMin = "96", ClampMax = "512", UIMin = "96", UIMax = "512"))
	double MinimapSize = 200.0;

	/** Draw the minimap's thin edge ring and its N mark. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Edge Ring and North Mark"))
	bool bMinimapRim = true;

	/** Whether the map turns with the camera or keeps north at the top. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Rotation"))
	EMantlePlaceMinimapRotate MinimapRotate = EMantlePlaceMinimapRotate::Camera;

	/** How far the minimap shows around the player, in meters from the middle to the edge. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Range (m)", ClampMin = "25", ClampMax = "2000", UIMin = "25", UIMax = "2000"))
	double MinimapRange = 150.0;

	/** Let players open the full-screen map. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Allow the Full-Screen Map"))
	bool bMinimapFullMap = true;

	/** Which other players show on the minimap. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Other Players"))
	EMantlePlaceMinimapPlayers MinimapPlayers = EMantlePlaceMinimapPlayers::Nearby;

	/** Where the map picture comes from: drawn from the level at every publish, or your own picture stretched over the same area. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap")
	EMantlePlaceMapPicture MapPicture = EMantlePlaceMapPicture::Automatic;

	/** Your own map picture: a texture in the project. Used before the file when both are set. North (the world's -Y) is its top edge. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Picture Texture", EditCondition = "MapPicture == EMantlePlaceMapPicture::Own", EditConditionHides))
	TSoftObjectPtr<UTexture2D> MapPictureTexture;

	/** Your own map picture: a PNG file. North (the world's -Y) is its top edge. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Minimap", meta = (DisplayName = "Picture File", FilePathFilter = "png", EditCondition = "MapPicture == EMantlePlaceMapPicture::Own", EditConditionHides))
	FFilePath MapPictureFile;

	/** Make the map picture now, as Publish will, save it to Saved/Mantle/Minimap and open it. */
	UFUNCTION(CallInEditor, Category = "Mantle|Minimap", meta = (DisplayName = "Show the Map Picture"))
	void ShowMapPicture();

	/** Your own map picture as the shared custom-image loader takes it (FMantleThumbnailResolver::LoadCustom). */
	FMantleThumbnailChoice MapPictureChoice() const;

	/** The minimap's starting layout (#167) from the Minimap fields, each clamped to the schema's range. The picture is made at publish, not here. */
	FMantleMinimapSettings MakeMinimapSettings() const;

	/** Sets the Minimap fields from a place file's settings.minimap; keys it leaves out reset to their defaults. Its picture is not kept. */
	void SetMinimapFrom(const FMantleMinimapSettings& Minimap);

	// The place's picture in the catalog (#786): taken at every publish, from the view below or, when none is chosen,
	// from above and behind the first Player Start. Publish shows it before anything is sent.

	/**
	 * How the thumbnail is made (#124): Automatic, Choose the angle (the camera below) or a Custom image. Set it in the Publish window's Thumbnail
	 * section, the same one every Mantle uploader shows.
	 */
	UPROPERTY(EditAnywhere, Category = "Mantle|Thumbnail")
	FMantleThumbnailChoice ThumbnailChoice;

	/** Where the thumbnail's camera stands when Choose the angle is on. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Thumbnail", meta = (DisplayName = "Camera Location"))
	FVector ThumbnailLocation = FVector::ZeroVector;

	/** Where it looks. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Thumbnail", meta = (DisplayName = "Camera Rotation"))
	FRotator ThumbnailRotation = FRotator::ZeroRotator;

	/** How wide it sees, in degrees across. */
	UPROPERTY(EditAnywhere, Category = "Mantle|Thumbnail",
		meta = (DisplayName = "Field of View", ClampMin = "10", ClampMax = "120", UIMin = "20", UIMax = "100"))
	float ThumbnailFOV = 60.f;

	/** Take the thumbnail from where the level viewport's camera is now. */
	UFUNCTION(CallInEditor, Category = "Mantle|Thumbnail")
	void UseCurrentView();

	/** Go back to the automatic thumbnail: from above and behind the first Player Start. */
	UFUNCTION(CallInEditor, Category = "Mantle|Thumbnail")
	void UseAutomaticView();

	/** Copies the active level viewport's camera into the chosen view, as an undoable change. False when it is not a perspective viewport. */
	bool SetThumbnailFromViewport();

	/**
	 * The entry for a paint layer of the landscape at LandscapePath, or null: one for that landscape first, else one for every
	 * landscape. An empty path finds only entries for every landscape.
	 */
	const FMantleTerrainLayerSetting* FindTerrainLayer(FName Layer, const FSoftObjectPath& LandscapePath = FSoftObjectPath()) const;

	/** The first entry with a material that draws the landscape at LandscapePath (for it, or for every landscape), or null. */
	const FMantleTerrainLayerSetting* FirstTerrainLayer(const FSoftObjectPath& LandscapePath = FSoftObjectPath()) const;

	/** The level's settings actor, or null. With more than one, the first found is used. */
	static AMantlePlaceSettingsActor* Find(UWorld* World);

	/** The level's settings actor, added (as an undoable change) when there is none. */
	static AMantlePlaceSettingsActor* FindOrAdd(UWorld* World);

	/** Copies this level's settings, if it has any, over the defaults in Out. */
	static void ApplyTo(UWorld* World, FMantleSettings& Out);

	/** Sets the level's settings from a place file's, adding the actor if needed. */
	static void SetFrom(UWorld* World, const FMantleSettings& Settings);

	/** The place's default look (#532) from the Environment fields: only what differs from the defaults is set. */
	FMantleEnvironmentSettings MakeEnvironmentSettings() const;

	/** The place's placing mode settings (#184) from the Placing fields; the schema's defaults unless the creator changed them. */
	FMantlePlacingSettings MakePlacingSettings() const;

	/**
	 * The place's play style (#232, #229) from the Play Style fields, each option clamped to its range. A Side-Scroll Path or Bounds
	 * that breaks the rules is left out; PlayStyleError names it.
	 */
	FMantlePlayStyle MakePlayStyle() const;

	/** Sets the Play Style fields from a place file's settings.playStyle; options it leaves out reset to their defaults. */
	void SetPlayStyleFrom(const FMantlePlayStyle& Style);

	/**
	 * Why the Play Style fields cannot be published, or empty when they can: a Top-Down Distance outside Min Distance to Max Distance,
	 * or a Side-Scroll Path or Bounds that breaks the rules (too few points, a line under 50 cm, Bounds without a Path or past its end).
	 */
	FString PlayStyleError() const;

	/** Sets the Placing fields from a place file's settings.placing. */
	void SetPlacingFrom(const FMantlePlacingSettings& Placing);

	/** The place's world items settings (#235) from the World Items fields; the schema's defaults (nothing saved) unless the creator changed them. */
	FMantleWorldItemsSettings MakeWorldItemsSettings() const;

	/** Sets the World Items fields from a place file's settings.worldItems. */
	void SetWorldItemsFrom(const FMantleWorldItemsSettings& WorldItems);

	/** The punch fields as settings.fists, each inside its limits. */
	FMantleFistsSettings MakeFistsSettings() const;

	/** Sets the punch fields from a place file's settings.fists. */
	void SetFistsFrom(const FMantleFistsSettings& Fists);

	/** Sets the Environment fields from a place file's settings.environment; a key it leaves out resets its field. */
	void SetEnvironmentFrom(const FMantleEnvironmentSettings& Environment);

	/** Copies this level's audience (#320), if it has a settings actor, over the defaults in Out. */
	static void ApplyTo(UWorld* World, FMantleAudience& Out);

	/** Sets the level's audience from a place file's, adding the actor if needed. */
	static void SetFrom(UWorld* World, const FMantleAudience& Audience);

	/** Appends this level's storage entries (#614 stage 4), if it has a settings actor, to Out. */
	static void ApplyStorageTo(UWorld* World, TArray<FMantleStorageEntry>& Out);

	/** Sets the level's storage from a place file's, adding the actor if needed. An entry for an item already stored keeps its Kind and Manifest. */
	static void SetStorageFrom(UWorld* World, const TArray<FMantleStorageEntry>& Storage);

	/**
	 * Replaces Storage with Entries (#838), with no transaction or change notification of its own. Each entry keeps the Kind and
	 * Manifest of the old entry for the same item; KindByItem, when it names the item, sets its Kind instead. Settings (stage 6) are
	 * each entry's own: a caller that rebuilds Entries from Storage carries them (ApplyStorageTo does).
	 */
	void ReplaceStorageKeepingKinds(const TArray<FMantleStorageEntry>& Entries, const TMap<FString, FString>& KindByItem = TMap<FString, FString>());

	/** The storage entry named exactly Name (case-sensitive), or null. */
	const FMantleStorageSetting* FindStorageEntry(const FString& Name) const;

	/** Appends this level's avatar storage entries (mantle#296), if it has a settings actor, to Out. */
	static void ApplyAvatarStorageTo(UWorld* World, TArray<FMantleAvatarStorageEntry>& Out);

	/** Sets the level's avatar storage from a place file's, adding the actor only when the file has entries or the level has an actor. */
	static void SetAvatarStorageFrom(UWorld* World, const TArray<FMantleAvatarStorageEntry>& Entries);

	/** True when the audience restricts platforms but names none, which cannot be published. */
	bool HasNoPlatformSelected() const { return !bAllPlatforms && (Platforms & AllPlatformBits()) == 0; }

	/** Every bit an EMantlePlacePlatform can set in Platforms. */
	static int32 AllPlatformBits();

	static const TCHAR* RespawnModeName(EMantleRespawnMode Mode);
	static EMantleRespawnMode ParseRespawnMode(const FString& Name);
};
