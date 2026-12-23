// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "MantleBuilderPoint.h"
#include "MantleWeaponSource.generated.h"

/** How the character holds and uses a creator weapon. The same order as the editor's EMantleWeaponFitHold. */
UENUM()
enum class EMantleWeaponHold : uint8
{
	Pistol,
	Revolver,
	Rifle,
	Smg,
	Dmr,
	PumpShotgun,
	BoltSniper,
	Lmg,
	// Append only: the first eight values are already saved in creator assets.
	Melee1h,
	Melee2h,
	Spear,
	Staff,
	Bow,
	Unarmed,
	Shield,
	Throwable,
	/** A potion, a medkit, food: used on its holder (delivery Use, the Consumable numbers). */
	Consumable,
	/** A usable item (#333): held and used, with no effect of its own (delivery Signal; the place's script hears Backpack.ToolUsed). */
	Item,
	Count UMETA(Hidden)
};

/** Default uses the hold's first allowed delivery/resource, so old firearm sources remain hitscan/magazine. */
UENUM()
enum class EMantleWeaponSourceDelivery : uint8 { Default, Hitscan, Projectile, Sweep, Beam, Use, Signal };
UENUM()
enum class EMantleWeaponSourceResource : uint8 { Default, Magazine, Quiver, Charges, None };
UENUM()
enum class EMantleWeaponSourceStyle : uint8
{
	Rifle, Pistol, Shotgun, Laser, Fire, Ice, Lightning, Arcane, Venom, Water, Wind, Rock, Sand, Void, Dark, Light, Generic, Heal, Lava, Nature
};
UENUM()
enum class EMantleWeaponSourcePartRole : uint8 { Magazine, Round, Arrow };
UENUM()
enum class EMantleWeaponSourceAction : uint8
{
	Equip, Holster, Idle, Fire, FireLast, ReloadTactical, ReloadEmpty, ReloadStart, ReloadStartEmpty, ReloadLoop, ReloadEnd,
	ReloadPartial, Attack, Heavy, Block, Throw, Cast, Nock, Draw, Release, Use
};
/** Which of each hold's two potion clips a consumable plays (the document's consumable.style). */
UENUM()
enum class EMantleWeaponSourceUseStyle : uint8 { EatDrink, Use };
/** What a consumable does by itself (the document's consumable.effect): heal, nothing (the place's script does it), or (#333 G4, appended so saved
 *  sources keep their numbers) stamina, hunger or thirst. */
UENUM()
enum class EMantleWeaponSourceConsumableEffect : uint8 { Heal, None, Stamina, Hunger, Thirst };

USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceCharge
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bEnabled = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") float Seconds = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bRequired = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bReleaseOnFull = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bCancelable = true;
};

USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceProjectile
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") float Speed = 5000.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float Gravity = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float BlastRadius = 0.f;
	/** A grenade's fuse (a throwable that explodes), seconds. */
	UPROPERTY(EditAnywhere, Category = "Mantle") float FuseSeconds = 2.f;
	/** A throwable that leaves fire where it lands (a molotov): how long it burns (0: it does not), how much it hurts a second and how far it spreads. */
	UPROPERTY(EditAnywhere, Category = "Mantle") float LingerSeconds = 0.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float LingerDamagePerSecond = 20.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float LingerRadius = 250.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bThrown = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bStick = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bPickup = false;
	/** Optional projectile model; a thrown item flies as itself when unset. */
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<UObject> Model;
};

USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceSweep
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") float Reach = 100.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") int32 ComboCount = 1;
	UPROPERTY(EditAnywhere, Category = "Mantle") float HeavyMultiplier = 2.f;
	/** Optional builder role names (EdgeBase, EdgeTip, Tip, Grip, Face); leave both unset for the hold's edge. */
	UPROPERTY(EditAnywhere, Category = "Mantle") FName EdgeBase;
	UPROPERTY(EditAnywhere, Category = "Mantle") FName EdgeTip;
};

USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceBeam
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") float TickRate = 10.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float DamagePerSecond = 25.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float MaxSeconds = 5.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float Radius = 0.f;
	/** Zero inherits fire.maxRange. */
	UPROPERTY(EditAnywhere, Category = "Mantle") float Range = 0.f;
};

/** A staff's charges (the charges resource): how many casts it holds, and how long one takes to come back. */
USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceCharges
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") int32 Count = 3;
	UPROPERTY(EditAnywhere, Category = "Mantle") float RefillSeconds = 4.f;
};

/** Telekinesis's numbers beyond its cooldown and heaviest prop (the document's extra block); each starts at its usual value. */
USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceTelekinesis
{
	GENERATED_BODY()
	/** How far the crosshair reaches for a prop or a player, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 100.0, ClampMax = 10000.0)) float LiftRange = 2000.0f;
	/** Seconds a lifted prop is held before it drops by itself. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 1.0, ClampMax = 60.0)) float HoldSeconds = 5.0f;
	/** Seconds a lifted player or NPC is held before they drop by themselves. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 1.0, ClampMax = 60.0)) float PlayerHoldSeconds = 3.0f;
	/** How fast a thrown prop leaves, cm/s. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 100.0, ClampMax = 10000.0)) float ThrowSpeed = 2500.0f;
	/** How fast a slammed prop goes down, cm/s. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 100.0, ClampMax = 10000.0)) float SlamSpeed = 3000.0f;
	/** Damage a thrown prop does. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float ThrowDamage = 25.0f;
	/** Damage a slammed prop does. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float SlamDamage = 25.0f;
	/** Damage to a player thrown. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float PlayerThrowDamage = 20.0f;
	/** Damage to a player slammed down. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float PlayerSlamDamage = 25.0f;
	/** Damage of the choke. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float ChokeDamage = 20.0f;
};

/** A consumable's numbers (the document's consumable block). */
USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceConsumable
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceUseStyle Style = EMantleWeaponSourceUseStyle::EatDrink;
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceConsumableEffect Effect = EMantleWeaponSourceConsumableEffect::Heal;
	/** With effect Heal: health given (1..1000), and 0 for all at once or the seconds it is spread over. */
	UPROPERTY(EditAnywhere, Category = "Mantle") float Heal = 50.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float HealSeconds = 0.f;
	/** With effect Stamina, Hunger or Thirst: how much one use gives (1..10000). */
	UPROPERTY(EditAnywhere, Category = "Mantle") float Amount = 50.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") int32 Uses = 1;
	/** False: one use takes the clip's own length (2.5 s) and useSeconds is not written. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bOverrideUseSeconds = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") float UseSeconds = 2.5f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float CooldownSeconds = 0.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bMoveWhileUsing = true;
};

/** A separately selected rigid part, positioned in the body's original model space. */
USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourcePart
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourcePartRole Role = EMantleWeaponSourcePartRole::Magazine;
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<UObject> Model;
	UPROPERTY(EditAnywhere, Category = "Mantle") FTransform InBody = FTransform::Identity;
	/** For a stowed round/arrow, empty uses the hold's loading/drawing actions. */
	UPROPERTY(EditAnywhere, Category = "Mantle") TArray<EMantleWeaponSourceAction> ShownDuring;
};

/** Which half of a bolt sniper's bipod a fixed attachment is: shown while the bipod is folded, or while it is deployed (the document's bipod names both). */
UENUM()
enum class EMantleWeaponSourceBipodPart : uint8 { None, Folded, Deployed };

/** The slot an attachment option fills (the weapon file's attachment.slot); Fixed is a part that is always there. */
UENUM()
enum class EMantleWeaponSourceSlot : uint8
{
	Fixed,
	Sight,
	Muzzle,
	Underbarrel,
	Magazine,
	Light,
	Extra,
};

/** The multipliers an attachment option applies while fitted, 0.25 to 4 each, 1 = unchanged (the weapon file's attachment.stats). */
USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceOptionStats
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") float Damage = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float FireRate = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float Spread = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float Recoil = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float ReloadTime = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float MagazineSize = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float Range = 1.f;
};

/** Fixed mesh/effect attachment, positioned relative to a builder role, or the weapon root when Socket is unset. With a Slot it is an option: it shows only while fitted. */
USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponSourceAttachment
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category = "Mantle") FString Name;
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<UObject> Model;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bEffect = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceStyle Effect = EMantleWeaponSourceStyle::Generic;
	UPROPERTY(EditAnywhere, Category = "Mantle") FName Socket;
	UPROPERTY(EditAnywhere, Category = "Mantle") FTransform RelativeTransform = FTransform::Identity;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bHidden = false;
	/** A bolt sniper's bipod is one fixed attachment of each half; with only one of them there is no bipod. */
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceBipodPart BipodPart = EMantleWeaponSourceBipodPart::None;

	/** Fixed, or the slot this attachment is an option of. */
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceSlot Slot = EMantleWeaponSourceSlot::Fixed;
	/** The option the weapon comes with (one per slot). */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bFitted = false;
	/** Multipliers while fitted; the ones left at 1 are not written. */
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceOptionStats Stats;
	/** Names of fixed details, and bones of the weapon model, hidden while this option is fitted. */
	UPROPERTY(EditAnywhere, Category = "Mantle") TArray<FString> HideAttachments;
	UPROPERTY(EditAnywhere, Category = "Mantle") TArray<FString> HideBones;
	/** A sight option's aim point (relative to the option's own place), zoom 1 to 12 and, when bHasSightDistance, its sight distance. */
	UPROPERTY(EditAnywhere, Category = "Mantle") FTransform SightAim = FTransform::Identity;
	UPROPERTY(EditAnywhere, Category = "Mantle") float SightZoom = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bHasSightDistance = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") float SightDistance = 30.f;
	/** A muzzle option that makes the suppressed shot while fitted. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bSuppressed = false;
	/** A light option's flashlight and laser. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bFlashlight = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") FColor FlashlightColor = FColor::White;
	UPROPERTY(EditAnywhere, Category = "Mantle") float FlashlightBrightness = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float FlashlightRange = 2000.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float FlashlightConeDegrees = 25.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bLaser = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") FColor LaserColor = FColor(255, 0, 0);
	UPROPERTY(EditAnywhere, Category = "Mantle") float LaserRange = 5000.f;
};

/** The numbers a creator tunes in the weapon builder, within the ranges the builder allows. */
USTRUCT()
struct MANTLERUNTIME_API FMantleWeaponTuning
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Mantle")
	float Damage = 12.f;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	float ShotsPerSecond = 12.5f;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	int32 MagazineSize = 30;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	int32 SpareAmmo = 90;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	float ReloadSeconds = 1.7f;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	bool bAutomatic = true;

	/** Zero / -1 preserve the old hold-specific range and recoil on saved firearm sources. */
	UPROPERTY(EditAnywhere, Category = "Mantle") float MaxRange = 0.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float TraceSweepRadius = 5.5f;
	UPROPERTY(EditAnywhere, Category = "Mantle") int32 Pellets = 1;
	UPROPERTY(EditAnywhere, Category = "Mantle") float PelletSpread = 1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") float PlainRecoil = -1.f;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bBurstMode = false;
	/** Shots one pull fires in burst mode (2 to 10). */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 2, ClampMax = 10)) int32 BurstShots = 3;
};

/**
 * A creator weapon as the weapon builder saves it: the creator's own 3D model, which kind of hold it uses, the
 * points placed on the model and the tuning. Export turns this into the weapon's published files.
 */
UCLASS()
class MANTLERUNTIME_API UMantleWeaponSource : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FString DisplayName;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	EMantleWeaponHold Hold = EMantleWeaponHold::Rifle;

	/** The selected draw style for this hold; unset uses the first style in the hold's animation set. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName EquipStyle = NAME_None;

	/** The selected dodge for a hold with more than one (a shield, a sword beside one, knuckles); unset uses the hold's first. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName DodgeStyle = NAME_None;

	/** The selected combo for a hold with more than one (a sword beside a shield, knuckles, a two-handed spear); unset uses the hold's first. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName ComboSet = NAME_None;

	/** Where a bow's hand goes for the next arrow (back, hip or side); unset uses the hold's first, back. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName Quiver = NAME_None;

	/** How a bow is held to shoot (the document's style: a or c); unset uses the hold's first, a. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName ShootingStyle = NAME_None;

	/** What a tap does on a staff that casts spells (bolt, handFireball or aimedShock); unset uses the hold's first, bolt. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName TapLook = NAME_None;

	/** What a hold does on a staff (beam, chargedBlast, handFireballHeld, skyCall or whirlCharge); unset is beam on a staff with a beam, else chargedBlast. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName HoldLook = NAME_None;

	/** How the weapon is held for a hold with more than one stance (a spear beside a shield: ready or shoulder); unset uses the hold's first. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FName Stance = NAME_None;

	/** The creator's UStaticMesh or USkeletalMesh. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	TSoftObjectPtr<UObject> Model;

	/** Legacy separately selected magazine meshes, in body model space. Kept for saved source compatibility. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	TArray<TSoftObjectPtr<UObject>> MagazineSections;

	/** Uniform, centimeters per model unit. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	float FitScale = 1.f;

	/** True when the creator set the size; false when FitScale is the builder's own guess. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	bool bScaleOverridden = false;

	/** The creator's Flip and Turn corrections, applied to the model before it is fitted. */
	UPROPERTY(EditAnywhere, Category = "Mantle")
	FQuat FlipRotation = FQuat::Identity;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	TArray<FMantleBuilderPoint> Points;

	UPROPERTY(EditAnywhere, Category = "Mantle")
	FMantleWeaponTuning Tuning;

	/** Off keeps the hold's usual headshots (an instant shot: the head and neck; an arrow, launched round or spell: none) and writes nothing; on, only a hit on WeakSpotBones is one. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bOverrideWeakSpots = false;
	/** With bOverrideWeakSpots: the character's bones a hit on which counts as a headshot; empty is none. */
	UPROPERTY(EditAnywhere, Category = "Mantle") TArray<FString> WeakSpotBones = { TEXT("head"), TEXT("neck_01"), TEXT("neck_02") };
	/** How much of the sway and of the kick is left while a bolt sniper's bipod is deployed (0 to 1). */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1.0)) float BipodSwayScale = 0.25f;
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1.0)) float BipodRecoilScale = 0.5f;
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceDelivery Delivery = EMantleWeaponSourceDelivery::Default;
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceResource Resource = EMantleWeaponSourceResource::Default;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bOverrideTwoHanded = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bTwoHanded = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bOverrideStyle = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") EMantleWeaponSourceStyle Style = EMantleWeaponSourceStyle::Rifle;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bOverrideColor = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") FColor Color = FColor(40, 110, 160);
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceCharge Charge;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bBlock = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bBreakOnHeavy = true;
	/** Seconds a broken guard stuns the holder (0 to 5); 0 keeps the short guard break. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 5.0)) float StunSeconds = 1.5f;
	/** Raising the guard just before a melee hit lands parries it; off, the guard only blocks. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bParry = true;
	/** Seconds after the guard is raised that it parries. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 5.0)) float ParrySeconds = 0.3f;
	/** Seconds the guard must have been down before raising it can parry. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 10.0)) float ParryDownSeconds = 0.5f;
	/** A shield: seconds after a parry that the next attack is the guard counter; 0 gives no counter. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 10.0)) float CounterSeconds = 1.0f;
	/** The plunging attack of a blade, a spear or fists: on or off, the least height over the ground, and how far from the landing it hits, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bPlunge = true;
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 5000.0)) float PlungeMinHeight = 200.0f;
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 50.0, ClampMax = 2000.0)) float PlungeRadius = 200.0f;
	/** The power move on a held Melee key: on or off, and the seconds from one to the next. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bPowerMove = true;
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 60.0)) float PowerCooldownSeconds = 3.0f;
	/** A bow's bash on the Melee key: on by default; off, the Melee key does nothing with this bow. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bBash = true;
	/** Damage of each hit of the bash (the bare-hands punch's 20). */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float BashDamage = 20.0f;
	/** The strike on the Melee key, for a weapon with no melee of its own (a gun, a staff that does not fight, a consumable, a usable item): damage of one strike. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float StrikeDamage = 100.0f;
	/** How far the strike reaches, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 50.0, ClampMax = 1000.0)) float StrikeReach = 350.0f;
	/** How hard the strike throws the character it hurts, cm/s; 0 throws no one. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 5000.0)) float StrikeLaunch = 2200.0f;
	/** A shield's throw that returns (guard + Melee): off by default. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bShieldThrow = false;
	/** How far out the thrown shield flies before it comes back, cm (100 to 3000). */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 100.0, ClampMax = 3000.0)) float ShieldThrowRange = 1000.0f;
	/** Damage to each target the thrown shield hits (once per throw). */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 0.0, ClampMax = 1000.0)) float ShieldThrowDamage = 25.0f;
	/** A staff's own melee on the Melee key (the WZ three-hit combo, hold for the leap): off by default. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bStaffMelee = false;
	/** A staff's extra on Q, by its document spelling (telekinesis); none (unset) writes no extra. */
	UPROPERTY(EditAnywhere, Category = "Mantle") FName Extra = NAME_None;
	/** Seconds after the extra ends before Q works again. Below 0 (the default) means unset: the extra's own cooldown, nothing written. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = -1.0, ClampMax = 60.0)) float ExtraCooldownSeconds = -1.0f;
	/** Telekinesis's heaviest prop, kg. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 1.0, ClampMax = 5000.0)) float ExtraMaxMass = 300.0f;
	/** Telekinesis lifts players too (off writes liftPlayers false). */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bExtraLiftPlayers = true;
	/** Telekinesis's other numbers. */
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceTelekinesis Telekinesis;
	/** Levitate's highest over the floor below, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 100.0, ClampMax = 2000.0)) float ExtraMaxHeight = 500.0f;
	/** How long levitate's float lasts, s. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 1.0, ClampMax = 30.0)) float ExtraDurationSeconds = 6.0f;
	/** Blink's reach toward the crosshair, cm. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 300.0, ClampMax = 3000.0)) float ExtraRange = 1500.0f;
	/** Blink's look, by its document spelling (overhead, curl, sink); none (unset) writes no look (overhead). */
	UPROPERTY(EditAnywhere, Category = "Mantle") FName ExtraLook = NAME_None;
	/** The health heal gives back. */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 1.0, ClampMax = 1000.0)) float ExtraHeal = 35.0f;
	/** How far the dash goes, cm (700 to 2500). */
	UPROPERTY(EditAnywhere, Category = "Mantle", meta = (ClampMin = 700.0, ClampMax = 2500.0)) float ExtraDashDistance = 1200.0f;
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceProjectile Projectile;
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceSweep Sweep;
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceBeam Beam;
	/** A staff with the held beam also throws spells (a tap casts, holding is the beam): the projectile's numbers go with the beam's. */
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bSpellsBesideBeam = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceCharges Charges;
	/** Hold Consumable's numbers. */
	UPROPERTY(EditAnywhere, Category = "Mantle") FMantleWeaponSourceConsumable Consumable;
	UPROPERTY(EditAnywhere, Category = "Mantle") float BowStringRadiusCm = 1.5f;
	UPROPERTY(EditAnywhere, Category = "Mantle") TArray<FMantleWeaponSourcePart> Parts;
	UPROPERTY(EditAnywhere, Category = "Mantle") TArray<FMantleWeaponSourceAttachment> Attachments;
	/** (recolor): the model's material slots (their place in slot order) a player or a script can recolor; every other slot keeps its own material. */
	UPROPERTY(EditAnywhere, Category = "Mantle") TArray<int32> PaintSlots;
	/** A SoundWave copied into the weapon's assets; hold/style sounds apply when unset. */
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<class USoundWave> FireSound;
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<class USoundWave> FireSuppressedSound;
	UPROPERTY(EditAnywhere, Category = "Mantle") bool bSuppressed = false;
	UPROPERTY(EditAnywhere, Category = "Mantle") FString FireSoundTrigger;
	/** (mantle #333) Creator clips, Usable item and consumable holds only: animations copied into the item's assets, replacing the built-in ones. Hold loops on the upper body while the item is held, Use plays on use, Equip when it is taken out, PutAway when it is put away. Unset keeps the built-in. */
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<class UAnimSequence> ClipHold;
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<class UAnimSequence> ClipUse;
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<class UAnimSequence> ClipEquip;
	UPROPERTY(EditAnywhere, Category = "Mantle") TSoftObjectPtr<class UAnimSequence> ClipPutAway;
};
