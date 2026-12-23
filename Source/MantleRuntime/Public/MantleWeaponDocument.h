// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleGravityGunDefaults.h"

// A creator weapon's document (schema/weapon.schema.json) as plain types, with its strict reader and its writer.
// The plugin's weapon builder writes it; the client builds its weapon definition from it (MantleGameplay). A creator
// supplies a weapon's mesh only: every clip it plays comes from the client's animation set for its hold, so the
// document holds no clips, only which bones play which part of the hold's clips. Nothing here names an asset path:
// meshes and sounds are local names inside the weapon's own set, which the reader of the document resolves. No UObjects:
// any thread.
//
// Schema v2 names the hold (eighteen: the eight firearm archetypes, then melee_1h, melee_2h, spear, staff, bow,
// unarmed, shield, throwable, consumable, item) and the delivery (hitscan, projectile, sweep, beam, use, signal), with
// charge, block, a resource and each delivery's numbers. A v1 document (archetype) reads as v2 with hold = archetype, delivery = hitscan and resource =
// magazine; Write always writes v2. Decision 4 (2026-10-11): a shield is its own item (hold shield), which the client
// pairs at run time with a main-hand weapon by the schema's x-pairings (MantleWeaponArchetypeLibrary::FindPairing); a
// document has no off-hand mesh.
//
// The consumable hold (a potion, a medkit, food) with its one delivery, use, and the consumable block: an item used
// on its holder, no fire. It has no built-in clips of its own: its use plays the potion clip of whatever the holder holds.
// The item hold (#333) with its one delivery, signal, is a creator's usable item: no fire and no effect, each use told
// to the place's script. Both may carry creator clips (x-clips).

/**
 * An optional value of the document: Value holds the schema's default until the document sets it, and bSet says whether
 * it did (the writer writes only what is set, so a document round-trips as it was written).
 */
template <typename T>
struct TMantleWeaponDocValue
{
	T Value;
	bool bSet = false;

	TMantleWeaponDocValue() : Value() {}
	explicit TMantleWeaponDocValue(const T& InDefault) : Value(InDefault) {}

	void Set(const T& InValue)
	{
		Value = InValue;
		bSet = true;
	}
};

/** schema archetype: v1's hold, v2's optional alias of a firearm hold, in the schema's order (the first eight holds). */
enum class EMantleWeaponDocArchetype : uint8
{
	Pistol,
	Revolver,
	Rifle,
	Smg,
	Dmr,
	PumpShotgun,
	BoltSniper,
	Lmg,
	Count
};

/** schema hold: the animation set the weapon plays, in the schema's order. The first eight are the archetypes, in
 *  their order, so a firearm hold and its archetype convert by value. EMantleWeaponDefHold (MantleGameplay) mirrors it value
 *  for value. Never stored by value: documents spell it, definitions are transient. */
enum class EMantleWeaponDocHold : uint8
{
	Pistol,
	Revolver,
	Rifle,
	Smg,
	Dmr,
	PumpShotgun,
	BoltSniper,
	Lmg,
	Melee1h,
	Melee2h,
	Spear,
	Staff,
	Bow,
	Unarmed,
	/** Decision 4: a shield, the off-hand item (x-pairings). */
	Shield,
	/** One hand, thrown overhand; its projectile is the weapon itself. */
	Throwable,
	/** An item used on its holder (delivery use, the consumable block). */
	Consumable,
	/** A creator's usable item (delivery signal, #333): no built-in attack or effect; each use reaches the place's script. */
	Item,
	Count
};

/** schema delivery: what an attack does on the server. */
enum class EMantleWeaponDocDelivery : uint8
{
	Hitscan,
	Projectile,
	Sweep,
	Beam,
	/** No attack; the item is used on its holder (a consumable). */
	Use,
	/** No built-in attack or effect; each use is reported to the place's script (a usable item, #333). */
	Signal,
	Count
};

/** schema resource: what an attack spends. */
enum class EMantleWeaponDocResource : uint8
{
	Magazine,
	Quiver,
	Charges,
	None,
	Count
};

/** schema x-holds charge: whether a hold's clips charge. */
enum class EMantleWeaponDocChargeRule : uint8
{
	/** No charge (the firearms): a document's charge is refused. */
	None,
	/** A melee heavy, a charged cast: a document may have charge. */
	Optional,
	/** A bow's draw: a document must have charge, with required true. */
	Required,
};

/** schema x-holds block: whether a hold's clips block. */
enum class EMantleWeaponDocBlockRule : uint8
{
	/** No block (the firearms, throwables and items): a document's block is refused. */
	None,
	/** The melee holds and unarmed: a document may have block. */
	Optional,
	/** A shield: a document must have block, and it is never disabled. */
	Required,
};

/**
 * schema effects: the firearms' three shot styles, then the elements, in EMantleWeaponSourceStyle's order. An element is valid on a
 * projectile or beam weapon (IsElement; a firearm's too, a laser rifle's beam, a launcher's trail); a firearm style only on a
 * firearm hold.
 */
enum class EMantleWeaponDocEffects : uint8
{
	Rifle,
	Pistol,
	Shotgun,
	Laser,
	Fire,
	Ice,
	Lightning,
	Arcane,
	Venom,
	Water,
	Wind,
	Rock,
	Sand,
	Void,
	Dark,
	Light,
	Generic,
	Heal,
	Lava,
	Nature,
	Count
};

/** schema fire.modes items. */
enum class EMantleWeaponDocFireMode : uint8
{
	Semi,
	Burst,
	Auto,
	Count
};

/** schema reload.style. */
enum class EMantleWeaponDocReloadStyle : uint8
{
	Magazine,
	PerRound,
	ByRoundCount,
	Count
};

/** schema parts' roles: the bones the archetype's weapon clips move, in the schema's order. */
enum class EMantleWeaponDocRole : uint8
{
	Bolt,
	Trigger,
	Hammer,
	Slide,
	Cylinder,
	Pump,
	Feed,
	Magazine,
	MagazineRelease,
	Shell,
	Cartridge,
	SpeedLoader,
	/** A bone of the mesh the suppressor toggle hides and shows (never moved by a clip). */
	Suppressor,
	/** Stowed roles (x-holds stowedRoles). */
	Round,
	Arrow,
	Count
};

/** schema $defs.action: an action of an archetype's animation set, in the schema's order. */
enum class EMantleWeaponDocAction : uint8
{
	Equip,
	Holster,
	Idle,
	Fire,
	FireLast,
	ReloadTactical,
	ReloadEmpty,
	ReloadStart,
	ReloadStartEmpty,
	ReloadLoop,
	ReloadEnd,
	ReloadPartial,
	/** The melee, magic and bow holds' actions. */
	Attack,
	Heavy,
	Block,
	Throw,
	Cast,
	Nock,
	Draw,
	Release,
	/** A consumable's use. */
	Use,
	Count
};

/** schema sockets, in the schema's order. */
enum class EMantleWeaponDocSocket : uint8
{
	Sight,
	Muzzle,
	GripR,
	GripL,
	Magazine,
	ShellEject,
	/** The melee, magic and bow holds' points. */
	EdgeBase,
	EdgeTip,
	Tip,
	Focus,
	StringTop,
	StringBottom,
	Nock,
	/** Decision 4: a shield's handle and the middle of its face. */
	Grip,
	Face,
	Count
};

/** A curve key's interpolation: [t, v] and [t, v, "linear"] are linear. */
enum class EMantleWeaponDocInterp : uint8
{
	Linear,
	Constant,
	Cubic,
	Count
};

/** schema attachment.slot, in the schema's order: the slot an attachment option fills. */
enum class EMantleWeaponDocSlot : uint8
{
	Sight,
	Muzzle,
	Underbarrel,
	Magazine,
	Light,
	Extra,
	Count,
};

/** schema x-holds (x-archetypes before it, whose rows are the firearm holds'): what the client's animation set for a
 *  hold does. */
struct FMantleWeaponDocHoldInfo
{
	/** The way its clips reload: a document's reload.style must be this. Unset (bHasReloadStyle false) on a hold whose
	 *  resources hold no rounds. */
	bool bHasReloadStyle = true;
	EMantleWeaponDocReloadStyle ReloadStyle = EMantleWeaponDocReloadStyle::Magazine;
	/** Held in both hands when the document does not say; a two-handed hold cannot be made one-handed. */
	bool bTwoHanded = true;
	/** The effects when the document does not say; a hold without (bHasEffects false) refuses a document's effects. */
	bool bHasEffects = true;
	EMantleWeaponDocEffects Effects = EMantleWeaponDocEffects::Rifle;
	/** The parts its weapon clips move: with StowedRoles, the only roles a document of this hold may map. */
	TArray<EMantleWeaponDocRole> Roles;
	/** Roles it accepts only as stowed parts (with shownDuring): a projectile gun's round, a bow's arrow. */
	TArray<EMantleWeaponDocRole> StowedRoles;
	/** Its actions: the only ones a stowed part may be shown during. */
	TArray<EMantleWeaponDocAction> Actions;
	/** The deliveries it may use. */
	TArray<EMantleWeaponDocDelivery> Deliveries;
	/** Whether a document charges. */
	EMantleWeaponDocChargeRule Charge = EMantleWeaponDocChargeRule::None;
	/** The resources it may use; the first is a document's when it names none. */
	TArray<EMantleWeaponDocResource> Resources;
	/** Whether a document blocks: never, may, or must (a shield). */
	EMantleWeaponDocBlockRule BlockRule = EMantleWeaponDocBlockRule::None;
	/** A document needs a mesh: x-holds mesh, required on every hold (unarmed's is the fist weapon on the hand). */
	bool bMeshRequired = true;
	/** The points a document must place, and those it may. */
	TArray<EMantleWeaponDocSocket> Sockets;
	TArray<EMantleWeaponDocSocket> OptionalSockets;
	/** The equip style ids available to this hold, in order; the first is the default. Empty means no style selection. */
	TArray<FString> EquipStyles;
	/** The dodge style ids (x-dodgeStyles) of a hold with more than one dodge, the default first. Empty: one dodge, no choice. */
	TArray<FString> DodgeStyles;
	/** The combo set ids (x-comboSets) of a hold with more than one combo, the default first. Empty: one combo, no choice. */
	TArray<FString> ComboSets;
	/** The quiver positions (x-quivers) of a hold that places one (the bow), the default first. Empty: no quiver to place. */
	TArray<FString> Quivers;
	/** The hold has a bash on the Melee key (x-bash: the bow). */
	bool bHasBash = false;
	/** The hold can toggle a suppressor with the toggle key (x-suppressor: every firearm). */
	bool bHasSuppressor = false;
	/** The hold can deploy a bipod (x-bipod: the bolt sniper). */
	bool bHasBipod = false;
	/** The hold may throw itself and catch it again (x-throw: the shield). */
	bool bHasShieldThrow = false;
	/** The hold may fight with the Melee key in its own combo (x-staffMelee: the staff). */
	bool bHasStaffMelee = false;
	/** The hold has a plunging attack (x-plunge: the swords, the spear and the fist weapons). */
	bool bHasPlunge = false;
	/** The hold has a power move on a held Melee key (x-power: the plunging holds and the staff's leap). */
	bool bHasPower = false;
	/** The hold takes creator clips (x-clips: the consumable and the usable item). The effect moment is the consumable's alone. */
	bool bHasClips = false;
	/** The hold carries one extra on Q (x-extra: the staff). */
	bool bHasExtra = false;
	/** The hold may be a gravity gun (x-gravity: the firearm holds). */
	bool bHasGravity = false;
	/** (x-attachmentSlots): the slots the hold's attachment options may fill. The firearm holds take all six; the others none this round. */
	TArray<EMantleWeaponDocSlot> AttachmentSlots;
	/** (x-attachmentStats): the stats an option may scale, by name (damage, fireRate, spread, recoil, reloadTime, magazineSize, range). */
	TArray<FString> AttachmentStats;
	/** The shooting style ids (x-shootingStyles) of a hold held more than one way to shoot (the bow), the default first. Empty: one way. */
	TArray<FString> ShootingStyles;
	/** The tap looks (x-tapLooks) of a hold whose tap can look more than one way (the staff), the default first. Empty: no choice. */
	TArray<FString> TapLooks;
	/** The hold looks (x-holdLooks) of a hold whose hold can look more than one way (the staff), the default first
	 *  (a staff's real default is beam when it has a beam block, else chargedBlast: see GetBeamLooks). Empty: no choice. */
	TArray<FString> HoldLooks;
	/** The stance ids (x-stances) of a hold that can be held more than one way, the default first. Empty: one stance, no choice.
	 *  Every one is built, the Battle Mage included. */
	TArray<FString> Stances;
	/** x-withStance: the stance a document must hold the weapon in to pick one of EquipStyles / DodgeStyles. Empty: any stance of
	 *  the hold (a sword's styles do not depend on one). A melee_2h picks its back or hip draw and its dodge only as a longsword. */
	FString EquipStylesStance;
	FString DodgeStylesStance;
};

/** The pre-hold name: an archetype's entry is its firearm hold's. */
using FMantleWeaponDocArchetypeInfo = FMantleWeaponDocHoldInfo;

/** A curve key: [time, value], [time, value, "linear" | "constant"] or [time, value, "cubic", arrive, leave]. */
struct FMantleWeaponDocCurveKey
{
	double Time = 0.0;
	double Value = 0.0;
	EMantleWeaponDocInterp Interp = EMantleWeaponDocInterp::Linear;
	/** Cubic only. */
	double ArriveTangent = 0.0;
	double LeaveTangent = 0.0;
};

/** Keys in strictly rising time. */
using FMantleWeaponDocCurve = TArray<FMantleWeaponDocCurveKey>;

/** schema $defs.curve3: one curve per channel. */
struct FMantleWeaponDocCurve3
{
	FMantleWeaponDocCurve X;
	FMantleWeaponDocCurve Y;
	FMantleWeaponDocCurve Z;
};

/** A point on the weapon in a bone's space. */
struct FMantleWeaponDocSocket
{
	/** A bone of the weapon mesh, spelled as the document spells it (bone names ignore case). */
	FString Bone;
	/** cm. */
	TMantleWeaponDocValue<FVector> Location{ FVector::ZeroVector };
	/** A unit quaternion (within 0.01). */
	TMantleWeaponDocValue<FQuat> Rotation{ FQuat::Identity };
};

/** The bone that plays a role of the archetype's clips. */
struct FMantleWeaponDocPart
{
	FString Bone;
	/** Set: a stowed part, hidden except while one of these of the archetype's actions plays. */
	TMantleWeaponDocValue<TArray<EMantleWeaponDocAction>> ShownDuring;
};

/** schema parts: by role. */
struct FMantleWeaponDocParts
{
	TMantleWeaponDocValue<FMantleWeaponDocPart> Roles[static_cast<int32>(EMantleWeaponDocRole::Count)];

	TMantleWeaponDocValue<FMantleWeaponDocPart>& operator[](const EMantleWeaponDocRole Role) { return Roles[static_cast<int32>(Role)]; }
	const TMantleWeaponDocValue<FMantleWeaponDocPart>& operator[](const EMantleWeaponDocRole Role) const { return Roles[static_cast<int32>(Role)]; }
};

/** schema attachment.stats: the multipliers an option applies while fitted, each 0.25 to 4. */
struct FMantleWeaponDocStats
{
	TMantleWeaponDocValue<double> Damage{ 1.0 };
	TMantleWeaponDocValue<double> FireRate{ 1.0 };
	TMantleWeaponDocValue<double> Spread{ 1.0 };
	TMantleWeaponDocValue<double> Recoil{ 1.0 };
	TMantleWeaponDocValue<double> ReloadTime{ 1.0 };
	TMantleWeaponDocValue<double> MagazineSize{ 1.0 };
	TMantleWeaponDocValue<double> Range{ 1.0 };
};

/** schema attachment.sight: a sight option's aim point (relative to the option's own place), zoom and sight distance. */
struct FMantleWeaponDocSightOption
{
	TMantleWeaponDocValue<FVector> Location{ FVector::ZeroVector };
	TMantleWeaponDocValue<FQuat> Rotation{ FQuat::Identity };
	TMantleWeaponDocValue<double> Zoom{ 1.0 };
	/** Unset: the weapon's own firstPerson.sightDistance. */
	TMantleWeaponDocValue<double> SightDistance;
};

/** schema attachment.light.flashlight. */
struct FMantleWeaponDocFlashlight
{
	TMantleWeaponDocValue<FColor> Color{ FColor::White };
	TMantleWeaponDocValue<double> Brightness{ 1.0 };
	TMantleWeaponDocValue<double> Range{ 2000.0 };
	TMantleWeaponDocValue<double> ConeDegrees{ 25.0 };
};

/** schema attachment.light.laser. */
struct FMantleWeaponDocLaser
{
	TMantleWeaponDocValue<FColor> Color{ FColor(255, 0, 0) };
	TMantleWeaponDocValue<double> Range{ 5000.0 };
};

/** schema attachment.light: a flashlight, a laser or both. */
struct FMantleWeaponDocLight
{
	TMantleWeaponDocValue<FMantleWeaponDocFlashlight> Flashlight;
	TMantleWeaponDocValue<FMantleWeaponDocLaser> Laser;
};

/** A mesh, an effect or both that the weapon carries on its mesh (mesh or effect is required). */
struct FMantleWeaponDocAttachment
{
	/** Letters, digits and _; unique in the weapon (ignoring case). */
	FString Name;
	/** A local name; empty on an effect-only attachment. */
	FString Mesh;
	/** An element's held effect, looping where the attachment sits (a staff's glowing head). */
	TMantleWeaponDocValue<EMantleWeaponDocEffects> Effect;
	/** Unset: the weapon mesh's origin. Never with Socket. */
	TMantleWeaponDocValue<FString> Bone;
	/** One of the document's points it rides (location, rotation and scale then relative to it); the point must be set. */
	TMantleWeaponDocValue<EMantleWeaponDocSocket> Socket;
	TMantleWeaponDocValue<FVector> Location{ FVector::ZeroVector };
	TMantleWeaponDocValue<FQuat> Rotation{ FQuat::Identity };
	TMantleWeaponDocValue<FVector> Scale{ FVector::OneVector };
	TMantleWeaponDocValue<bool> bHidden{ false };
	/**
	 * Optional: the material for each slot of the attachment's mesh in slot order, local names (an uploaded material's id
	 * once published), as the weapon's own Materials. Unset: the mesh draws with the materials it was built with (a local test) or
	 * untextured (a published weapon: an uploaded mesh carries only its slots' names).
	 */
	TMantleWeaponDocValue<TArray<FString>> Materials;
	/** The slot this attachment is an option of; unset: a fixed part. */
	TMantleWeaponDocValue<EMantleWeaponDocSlot> Slot;
	/** The option the weapon comes with (needs Slot). */
	TMantleWeaponDocValue<bool> bFitted{ false };
	/** Multipliers applied while fitted (needs Slot, not on an extra). */
	TMantleWeaponDocValue<FMantleWeaponDocStats> Stats;
	/** Fixed parts (attachment names) and bones hidden while this option is fitted. */
	TMantleWeaponDocValue<TArray<FString>> HideAttachments;
	TMantleWeaponDocValue<TArray<FString>> HideBones;
	/** A sight option's aim (slot sight only). */
	TMantleWeaponDocValue<FMantleWeaponDocSightOption> Sight;
	/** A muzzle option plays the suppressed shot while fitted (slot muzzle only). */
	TMantleWeaponDocValue<bool> bSuppressed{ false };
	/** A light option's lights (slot light only). */
	TMantleWeaponDocValue<FMantleWeaponDocLight> Light;
};

struct FMantleWeaponDocFire
{
	/** Seconds between shots (required). */
	double Interval = 0.1;
	TMantleWeaponDocValue<bool> bAutomatic{ true };
	TMantleWeaponDocValue<TArray<EMantleWeaponDocFireMode>> Modes;
	/** Shots one pull fires in burst mode. */
	TMantleWeaponDocValue<int32> BurstShots{ 3 };
	TMantleWeaponDocValue<double> Damage{ 25.0 };
	TMantleWeaponDocValue<double> MaxRange{ 25000.0 };
	TMantleWeaponDocValue<double> TraceSweepRadius{ 0.0 };
	TMantleWeaponDocValue<int32> Pellets{ 1 };
	TMantleWeaponDocValue<double> PelletSpread{ 1.0 };
	TMantleWeaponDocValue<double> PlainRecoil{ 0.5 };
	/** Bones of the character struck that count as a headshot; a set but empty list: none. */
	TMantleWeaponDocValue<TArray<FString>> WeakSpotBones{ TArray<FString>{ TEXT("head"), TEXT("neck_01"), TEXT("neck_02") } };
};

struct FMantleWeaponDocMagazine
{
	/** Rounds (required). */
	int32 Size = 1;
	TMantleWeaponDocValue<int32> StartingReserve{ 120 };
};

struct FMantleWeaponDocReload
{
	/** Required; the archetype's. */
	EMantleWeaponDocReloadStyle Style = EMantleWeaponDocReloadStyle::Magazine;
	TMantleWeaponDocValue<double> Seconds{ 1.6 };
};

/** schema bipod: the two attachments a bolt sniper swaps as its bipod deploys and stows. Names of the document's attachments. */
struct FMantleWeaponDocBipod
{
	/** Shown while the bipod is stowed (required). */
	FString Folded;
	/** Shown while the bipod is deployed (required). */
	FString Deployed;
	/** How much of the sway and of the kick is left while deployed (0 to 1). */
	TMantleWeaponDocValue<double> SwayScale{ 0.25 };
	TMantleWeaponDocValue<double> RecoilScale{ 0.5 };
};

struct FMantleWeaponDocSounds
{
	/** Local names. */
	TMantleWeaponDocValue<FString> Fire;
	TMantleWeaponDocValue<FString> FireSuppressed;
	TMantleWeaponDocValue<bool> bSuppressed{ false };
	/** A trigger input on the fire sound; unset: one-shots. */
	TMantleWeaponDocValue<FString> Trigger;
};

/** schema charge: hold to charge, release to attack. */
struct FMantleWeaponDocCharge
{
	/** Seconds to a full charge (required). */
	double Seconds = 1.0;
	TMantleWeaponDocValue<bool> bRequired{ false };
	TMantleWeaponDocValue<bool> bReleaseOnFull{ false };
	TMantleWeaponDocValue<bool> bCancelable{ true };
};

/** schema block. */
struct FMantleWeaponDocBlock
{
	TMantleWeaponDocValue<bool> bEnabled{ true };
	TMantleWeaponDocValue<bool> bBreakOnHeavy{ true };
	double StunSeconds = 1.5;
	/** Raising the guard just before a melee hit lands parries it. */
	TMantleWeaponDocValue<bool> bParry{ true };
	/** Seconds after the guard is raised that it parries (0 to 5). */
	TMantleWeaponDocValue<double> ParrySeconds{ 0.3 };
	/** Seconds the guard must have been down before a raise can parry (0 to 10). */
	TMantleWeaponDocValue<double> ParryDownSeconds{ 0.5 };
	/** Seconds after a parry the next attack is the guard counter, beside a shield (0 to 10; the shield's block says it). */
	TMantleWeaponDocValue<double> CounterSeconds{ 1.0 };
};

/** schema plunge: the plunging attack, on a hold that has it (x-plunge). On unless enabled is false. */
struct FMantleWeaponDocPlunge
{
	TMantleWeaponDocValue<bool> bEnabled{ true };
	/** How high over the ground the feet must be, cm (0 to 5000). */
	TMantleWeaponDocValue<double> MinHeight{ 200.0 };
	/** How far from the landing it hits, cm (50 to 2000). */
	TMantleWeaponDocValue<double> Radius{ 200.0 };
};

/** schema power: the power move on a held Melee key, on a hold that has it (x-power). On unless enabled is false. */
struct FMantleWeaponDocPower
{
	TMantleWeaponDocValue<bool> bEnabled{ true };
	/** Seconds from one power move to the next (0 to 60). */
	TMantleWeaponDocValue<double> CooldownSeconds{ 3.0 };
};

/** schema strike: the weapon-butt strike on the Melee key, on a weapon with no melee of its own. */
struct FMantleWeaponDocStrike
{
	TMantleWeaponDocValue<double> Damage{ 100.0 };
	/** How far it reaches, cm. */
	TMantleWeaponDocValue<double> Reach{ 350.0 };
	/** How hard it throws the character it hurts, cm/s. */
	TMantleWeaponDocValue<double> Launch{ 2200.0 };
};

/** schema bash: a bow's bash on the Melee key. On unless enabled is false. */
struct FMantleWeaponDocBash
{
	TMantleWeaponDocValue<bool> bEnabled{ true };
	double Damage = 20.0;
};

/** schema throw: a shield's throw that returns. Absent: off; present, on unless enabled is false. */
struct FMantleWeaponDocShieldThrow
{
	TMantleWeaponDocValue<bool> bEnabled{ true };
	/** How far out it flies before it comes back, cm. */
	double Range = 1000.0;
	double Damage = 25.0;
};

/** schema charges: the charges resource's numbers. */
struct FMantleWeaponDocCharges
{
	int32 Count = 1;
	double RefillSeconds = 1.0;
};

/** schema projectile. */
struct FMantleWeaponDocProjectile
{
	/** cm/s (required). */
	double Speed = 5000.0;
	TMantleWeaponDocValue<double> Gravity{ 1.0 };
	TMantleWeaponDocValue<double> BlastRadius{ 0.0 };
	/** A grenade's fuse, seconds (needs a blast). */
	TMantleWeaponDocValue<double> FuseSeconds{ 2.0 };
	TMantleWeaponDocValue<bool> bThrown{ false };
	TMantleWeaponDocValue<bool> bStick{ false };
	TMantleWeaponDocValue<bool> bPickup{ false };
	/** The burning area it leaves where it lands, seconds (a molotov); with its damage a second and its radius (cm). */
	TMantleWeaponDocValue<double> LingerSeconds{ 0.0 };
	TMantleWeaponDocValue<double> LingerDamagePerSecond{ 0.0 };
	TMantleWeaponDocValue<double> LingerRadius{ 200.0 };
	/** A local name, the static or skeletal mesh that flies (a launcher's rocket, a creator's arrow); never on a thrown one, which
	 *  flies as the weapon itself. Unset: a bow's arrow is a thin shaft, a launcher's round its element's trail or a small dark ball. */
	TMantleWeaponDocValue<FString> Mesh;
	/** That mesh's material per slot, as an attachment's (FMantleWeaponDocAttachment::Materials); without Mesh they go on nothing. */
	TMantleWeaponDocValue<TArray<FString>> Materials;
};

/** schema sweep.edge: the two sockets the edge sweeps between. */
struct FMantleWeaponDocSweepEdge
{
	EMantleWeaponDocSocket Base = EMantleWeaponDocSocket::EdgeBase;
	EMantleWeaponDocSocket Tip = EMantleWeaponDocSocket::EdgeTip;
};

/** schema sweep. */
struct FMantleWeaponDocSweep
{
	/** cm (required). */
	double Reach = 100.0;
	/** Unset: edgeBase to edgeTip (edgeBase to tip on a spear hold, grip to face on a shield; unarmed sweeps from the hands). */
	TMantleWeaponDocValue<FMantleWeaponDocSweepEdge> Edge;
	TMantleWeaponDocValue<int32> ComboCount{ 1 };
	TMantleWeaponDocValue<double> HeavyMultiplier{ 2.0 };
};

/** schema beam. */
struct FMantleWeaponDocBeam
{
	TMantleWeaponDocValue<double> TickRate{ 10.0 };
	/** Required. */
	double DamagePerSecond = 0.0;
	TMantleWeaponDocValue<double> MaxSeconds{ 5.0 };
	/** Cm, the beam's thickness (a sphere swept along it, a flamethrower's stream); 0 traces a line (a laser). */
	TMantleWeaponDocValue<double> Radius{ 0.0 };
	/** Cm the beam reaches; unset: fire.maxRange. */
	TMantleWeaponDocValue<double> Range{ 25000.0 };
};

/** schema consumable.style: which of each hold's two potion clips a use plays. */
/** schema extra.kind: a staff's one extra on Q, in the enum's order. Every one is built. */
enum class EMantleWeaponDocExtra : uint8
{
	None,
	Telekinesis,
	Blink,
	Heal,
	Dash,
	Levitate,
	Count
};

/** schema extra.look: how a blink leaves and arrives, in the enum's order (the pack's WZ_Teleport_01, _02 and _03). */
enum class EMantleWeaponDocBlinkLook : uint8
{
	/** The staff raised overhead, gone, a wide braced landing (Teleport_01). */
	Overhead,
	/** A small hop curling into a ball, unfolding into the landing (Teleport_02). */
	Curl,
	/** A hop and a sink into the floor, a burst back up out of it (Teleport_03); overhead where either floor is not flat and solid. */
	Sink,
	Count
};

/** schema extra: a staff's extra on Q. Unset is none. */
struct FMantleWeaponDocExtra
{
	/** Required. */
	EMantleWeaponDocExtra Kind = EMantleWeaponDocExtra::None;
	/** Seconds after the extra ends before Q works again. Unset: the kind's own (telekinesis 3). */
	TMantleWeaponDocValue<double> CooldownSeconds{ 3.0 };
	/** Telekinesis only: the heaviest prop it lifts, kg. */
	TMantleWeaponDocValue<double> MaxMass{ 300.0 };
	/** Telekinesis only: it lifts players too. Unset: true. */
	TMantleWeaponDocValue<bool> bLiftPlayers{ true };
	/** Levitate only: the highest over the floor below, cm (100 to 2000). Unset: 500. */
	TMantleWeaponDocValue<double> MaxHeight{ 500.0 };
	/** Levitate only: how long a float lasts before it drifts down by itself, s (1 to 30). Unset: 6. */
	TMantleWeaponDocValue<double> DurationSeconds{ 6.0 };
	/** Blink only: how far it reaches toward the crosshair, cm in a straight line from the eyes (300 to 3000). */
	TMantleWeaponDocValue<double> Range{ 1500.0 };
	/** Blink only: how the body leaves and arrives. Unset: overhead. */
	TMantleWeaponDocValue<EMantleWeaponDocBlinkLook> Look{ EMantleWeaponDocBlinkLook::Overhead };
	/** Heal only: the health it gives back (1 to 1000). */
	TMantleWeaponDocValue<double> Heal{ 35.0 };
	/** Dash only: how far it goes, cm (700 to 2500). Unset: 1200. */
	TMantleWeaponDocValue<double> DashDistance{ 1200.0 };
	/** Telekinesis only: how far the crosshair reaches for a prop or a player, cm. */
	TMantleWeaponDocValue<double> LiftRange{ 2000.0 };
	/** Telekinesis only: how long a lifted prop is held before it drops by itself, seconds. */
	TMantleWeaponDocValue<double> HoldSeconds{ 5.0 };
	/** Telekinesis only: how long a lifted player or NPC is held before they drop by themselves, seconds. */
	TMantleWeaponDocValue<double> PlayerHoldSeconds{ 3.0 };
	/** Telekinesis only: how fast a thrown prop leaves, cm/s. */
	TMantleWeaponDocValue<double> ThrowSpeed{ 2500.0 };
	/** Telekinesis only: how fast a slammed prop goes down, cm/s. */
	TMantleWeaponDocValue<double> SlamSpeed{ 3000.0 };
	/** Telekinesis only: damage a thrown prop does to the first player or NPC it hits. */
	TMantleWeaponDocValue<double> ThrowDamage{ 25.0 };
	/** Telekinesis only: damage a slammed prop does to everyone where it lands. */
	TMantleWeaponDocValue<double> SlamDamage{ 25.0 };
	/** Telekinesis only: damage a thrown player or NPC takes as they land. */
	TMantleWeaponDocValue<double> PlayerThrowDamage{ 20.0 };
	/** Telekinesis only: damage a slammed player or NPC takes as they land. */
	TMantleWeaponDocValue<double> PlayerSlamDamage{ 25.0 };
	/** Telekinesis only: damage a choke does, never the last point of health. */
	TMantleWeaponDocValue<double> ChokeDamage{ 20.0 };
};

/** schema gravity: a gun that grabs props instead of shooting. Defaults: MantleGravityGunDefaults. */
struct FMantleWeaponDocGravity
{
	/** cm the crosshair reaches for a prop. */
	TMantleWeaponDocValue<double> Range{ MantleGravityGunDefaults::RangeCm };
	/** kg, the heaviest prop. */
	TMantleWeaponDocValue<double> MaxMass{ MantleGravityGunDefaults::MaxMassKg };
	/** s a grabbed prop is held before it drops by itself; 0: no limit. */
	TMantleWeaponDocValue<double> HoldSeconds{ MantleGravityGunDefaults::HoldSeconds };
	/** cm in front of the muzzle the held prop sits. */
	TMantleWeaponDocValue<double> HoldDistance{ MantleGravityGunDefaults::HoldDistanceCm };
	/** cm/s a launched prop leaves at. */
	TMantleWeaponDocValue<double> LaunchSpeed{ MantleGravityGunDefaults::LaunchSpeedCmS };
	/** Damage a launched prop does to a player or NPC it strikes. */
	TMantleWeaponDocValue<double> LaunchDamage{ MantleGravityGunDefaults::LaunchDamage };
	/** s after a let-go before the next grab. */
	TMantleWeaponDocValue<double> CooldownSeconds{ MantleGravityGunDefaults::CooldownSeconds };
};

enum class EMantleWeaponDocUseStyle : uint8
{
	/** Raised to the mouth: each hold's _Potion_01 clip (a potion, a drink, food). */
	EatDrink,
	/** Lifted beside the head and crushed: each hold's _Potion_02 clip (a medkit, a charm). */
	Use,
	Count
};

/** schema consumable.effect: what the item does by itself at the effect moment. */
enum class EMantleWeaponDocConsumableEffect : uint8
{
	/** Heals the holder (Heal, HealSeconds). */
	Heal,
	/** Nothing built in: the place's server script does it all (Backpack.ItemUsed fires either way). */
	None,
	/** #333 G4: gives the holder stamina (Stamina), while the place's script has it on. */
	Stamina,
	/** #333 G4: fills the holder's hunger (Hunger), while the place's script has it on. */
	Hunger,
	/** #333 G4: fills the holder's thirst (Thirst), while the place's script has it on. */
	Thirst,
	Count
};

/** schema consumable: the use delivery's numbers. */
struct FMantleWeaponDocConsumable
{
	/** Required. */
	EMantleWeaponDocUseStyle Style = EMantleWeaponDocUseStyle::EatDrink;
	TMantleWeaponDocValue<EMantleWeaponDocConsumableEffect> Effect{ EMantleWeaponDocConsumableEffect::Heal };
	/** With effect heal: health given, up to the maximum. */
	TMantleWeaponDocValue<double> Heal{ 50.0 };
	/** With effect heal. 0: the whole heal at the effect moment; above 0: spread evenly over this many seconds from it. */
	TMantleWeaponDocValue<double> HealSeconds{ 0.0 };
	/** #333 G4, each with its own effect only: stamina given (up to the maximum), hunger and thirst filled (up to theirs). 1 to 10000. */
	TMantleWeaponDocValue<double> Stamina{ 50.0 };
	TMantleWeaponDocValue<double> Hunger{ 50.0 };
	TMantleWeaponDocValue<double> Thirst{ 50.0 };
	TMantleWeaponDocValue<int32> Uses{ 1 };
	/** Seconds one use takes; unset: the clip's own length (the value here is only the clips' length, 2.5). */
	TMantleWeaponDocValue<double> UseSeconds{ 2.5 };
	TMantleWeaponDocValue<double> CooldownSeconds{ 0.0 };
	TMantleWeaponDocValue<bool> bMoveWhileUsing{ true };
};

/** The walk and sprint clips' play rates are the archetype library's, not the weapon's. */
struct FMantleWeaponDocFirstPerson
{
	TMantleWeaponDocValue<double> SightDistance{ 0.0 };
	TMantleWeaponDocValue<double> WalkFullWeightSpeed{ 200.0 };
};

struct FMantleWeaponDocSpreadState
{
	TMantleWeaponDocValue<double> Multiplier{ 1.0 };
	TMantleWeaponDocValue<double> Rate{ 5.0 };
};

struct FMantleWeaponDocSpread
{
	TMantleWeaponDocValue<double> Exponent{ 1.0 };
	TMantleWeaponDocValue<FMantleWeaponDocCurve> HeatToSpread;
	TMantleWeaponDocValue<FMantleWeaponDocCurve> HeatToHeatPerShot;
	TMantleWeaponDocValue<FMantleWeaponDocCurve> HeatToCooldownPerSecond;
	TMantleWeaponDocValue<double> RecoveryDelay{ 0.0 };
	TMantleWeaponDocValue<bool> bFirstShotAccuracy{ false };
	TMantleWeaponDocValue<FMantleWeaponDocSpreadState> Aiming;
	TMantleWeaponDocValue<FMantleWeaponDocSpreadState> StandingStill;
	TMantleWeaponDocValue<FMantleWeaponDocSpreadState> Crouching;
	TMantleWeaponDocValue<FMantleWeaponDocSpreadState> JumpingOrFalling;
	TMantleWeaponDocValue<double> StandingStillSpeed{ 80.0 };
	TMantleWeaponDocValue<double> StandingStillToMovingRange{ 20.0 };
	TMantleWeaponDocValue<FMantleWeaponDocCurve> DamageFalloff;
	TMantleWeaponDocValue<double> WeakSpotMultiplier{ 1.5 };
};

/** schema $defs.swayVector. The vectors have no schema default; unset they read as zero. */
struct FMantleWeaponDocSwayVector
{
	TMantleWeaponDocValue<FVector> Stiffness{ FVector::ZeroVector };
	TMantleWeaponDocValue<FVector> Damping{ FVector::ZeroVector };
	TMantleWeaponDocValue<FVector> InterpSpeed{ FVector::ZeroVector };
	TMantleWeaponDocValue<FVector> SmoothingSpeed{ FVector::ZeroVector };
	TMantleWeaponDocValue<FVector> Clamp{ FVector::ZeroVector };
	TMantleWeaponDocValue<FVector> Scale{ FVector::ZeroVector };
	TMantleWeaponDocValue<double> AimScale{ 1.0 };
};

struct FMantleWeaponDocSwayBlock
{
	TMantleWeaponDocValue<FMantleWeaponDocSwayVector> Position;
	TMantleWeaponDocValue<FMantleWeaponDocSwayVector> Rotation;
};

struct FMantleWeaponDocSway
{
	TMantleWeaponDocValue<FMantleWeaponDocSwayBlock> Movement;
	TMantleWeaponDocValue<FMantleWeaponDocSwayBlock> Look;
};

/** schema $defs.recoilKick: [min, max] ranges; Yaw and Roll hold two ranges, [X..Y] and [Z..W]. */
struct FMantleWeaponDocRecoilKick
{
	TMantleWeaponDocValue<FVector2D> Pitch{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector4> Yaw{ FVector4(0.0, 0.0, 0.0, 0.0) };
	TMantleWeaponDocValue<FVector4> Roll{ FVector4(0.0, 0.0, 0.0, 0.0) };
	TMantleWeaponDocValue<FVector2D> Back{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> Right{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> Up{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector> Pivot{ FVector::ZeroVector };
};

struct FMantleWeaponDocSpringAmount
{
	TMantleWeaponDocValue<double> Amount{ 0.0 };
	TMantleWeaponDocValue<double> Damping{ 0.0 };
	TMantleWeaponDocValue<double> InterpSpeed{ 0.0 };
};

struct FMantleWeaponDocRecoilCurves
{
	TMantleWeaponDocValue<FMantleWeaponDocCurve3> SemiRotation;
	TMantleWeaponDocValue<FMantleWeaponDocCurve3> SemiLocation;
	TMantleWeaponDocValue<FMantleWeaponDocCurve3> AutoRotation;
	TMantleWeaponDocValue<FMantleWeaponDocCurve3> AutoLocation;
};

struct FMantleWeaponDocRecoilNoise
{
	TMantleWeaponDocValue<FVector2D> Target{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> InterpSpeed{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> Damping{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<double> AimScale{ 1.0 };
};

struct FMantleWeaponDocRecoilProgress
{
	TMantleWeaponDocValue<FMantleWeaponDocSpringAmount> Pitch;
	TMantleWeaponDocValue<FMantleWeaponDocSpringAmount> Up;
	TMantleWeaponDocValue<double> AimScale{ 1.0 };
};

struct FMantleWeaponDocRecoilSway
{
	TMantleWeaponDocValue<FVector2D> Pitch{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> Yaw{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<double> RollScale{ 0.0 };
	TMantleWeaponDocValue<double> Damping{ 0.0 };
	TMantleWeaponDocValue<double> InterpSpeed{ 0.0 };
	TMantleWeaponDocValue<double> AimScale{ 1.0 };
	TMantleWeaponDocValue<FVector> Pivot{ FVector::ZeroVector };
};

struct FMantleWeaponDocControllerRecoil
{
	TMantleWeaponDocValue<FVector2D> YawStep{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> PitchStep{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> InterpSpeed{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<double> Damping{ 0.0 };
	TMantleWeaponDocValue<double> Compensation{ 0.0 };
};

struct FMantleWeaponDocCameraShake
{
	TMantleWeaponDocValue<FMantleWeaponDocCurve3> Curve;
	TMantleWeaponDocValue<FVector2D> Pitch{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> Yaw{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<FVector2D> Roll{ FVector2D::ZeroVector };
	TMantleWeaponDocValue<double> Smoothing{ 0.0 };
	TMantleWeaponDocValue<double> PlayRate{ 1.0 };
};

struct FMantleWeaponDocRecoil
{
	TMantleWeaponDocValue<FMantleWeaponDocRecoilKick> Hip;
	TMantleWeaponDocValue<FMantleWeaponDocRecoilKick> Aim;
	TMantleWeaponDocValue<FMantleWeaponDocRecoilCurves> Curves;
	TMantleWeaponDocValue<FVector> SmoothRotation{ FVector::ZeroVector };
	TMantleWeaponDocValue<FVector> SmoothLocation{ FVector::ZeroVector };
	TMantleWeaponDocValue<FVector> AutoRotationScale{ FVector::OneVector };
	TMantleWeaponDocValue<FVector> AutoLocationScale{ FVector::OneVector };
	TMantleWeaponDocValue<bool> bAlternateRoll{ false };
	/** [pitch, yaw, roll] degrees from the weapon's frame. */
	TMantleWeaponDocValue<FVector> Space{ FVector::ZeroVector };
	TMantleWeaponDocValue<double> PlayRate{ 1.0 };
	TMantleWeaponDocValue<double> PlaybackOffset{ 0.0 };
	TMantleWeaponDocValue<double> BurstEndSeconds{ 0.1 };
	TMantleWeaponDocValue<FMantleWeaponDocRecoilNoise> Noise;
	TMantleWeaponDocValue<FMantleWeaponDocSpringAmount> Pushback;
	TMantleWeaponDocValue<FMantleWeaponDocRecoilProgress> Progress;
	TMantleWeaponDocValue<FMantleWeaponDocRecoilSway> Sway;
	TMantleWeaponDocValue<FMantleWeaponDocControllerRecoil> Controller;
	TMantleWeaponDocValue<FMantleWeaponDocCameraShake> CameraShake;
};

/**
 * A creator weapon's document, schema/weapon.schema.json v2, field for field; a v1 document reads into it as v2.
 * Units are Unreal's (cm, degrees, seconds, cm/s); the weapon's axes are +X down the bore, +Y right, +Z up. An unset block
 * (Spread, Sway, Recoil) means the hold's; IsTwoHanded and GetEffects apply the hold's when the document leaves them out.
 */
struct MANTLERUNTIME_API FMantleWeaponDesc
{
	/** The schemaVersion the document was read from (Parse sets it; Write always writes FMantleWeaponDocument::SchemaVersion). */
	int32 ReadSchemaVersion = 2;
	/** The display name. */
	FString Name;
	/**
	 * The firearm alias of the hold: Parse keeps it equal to Hold when Hold is a firearm (v1's archetype, v2's hold), and
	 * leaves it at its default otherwise, so read it only through GetHold / IsFirearmHold. Write never writes it (v2
	 * writers set hold). Code from before holds that sets only Archetype gets that firearm as its hold (GetHold).
	 */
	EMantleWeaponDocArchetype Archetype = EMantleWeaponDocArchetype::Rifle;
	/** Unset: Archetype's firearm hold (GetHold). Parse always sets it. */
	TMantleWeaponDocValue<EMantleWeaponDocHold> Hold;
	/** Unset: hitscan (GetDelivery). Parse always sets it. */
	TMantleWeaponDocValue<EMantleWeaponDocDelivery> Delivery;
	/** Unset: the hold's (IsTwoHanded). */
	TMantleWeaponDocValue<bool> bTwoHanded;
	/** Unset: the hold's (GetEffects). */
	TMantleWeaponDocValue<EMantleWeaponDocEffects> Effects;
	/** Unset: the first style in the hold's x-equipStyles (equipStyle is a creator selection, not an asset path). */
	TMantleWeaponDocValue<FString> EquipStyle;
	/** Unset: the first style in the hold's x-dodgeStyles (a creator selection, not an asset path). */
	TMantleWeaponDocValue<FString> DodgeStyle;
	/** Unset: the hold's first set in x-comboSets, its own chain (a creator selection, not an asset path). */
	TMantleWeaponDocValue<FString> ComboSet;
	/** Unset: back, the first in the hold's x-quivers (a creator selection, not an asset path). */
	TMantleWeaponDocValue<FString> Quiver;
	/** The document's style. Unset: a, the first in the hold's x-shootingStyles (a creator selection, not an asset path). */
	TMantleWeaponDocValue<FString> ShootingStyle;
	/** The name of one of the document's attachments, the suppressor the toggle key puts on and takes off. Unset: no toggle.
	 *  sounds.suppressed is the state the weapon starts in. */
	TMantleWeaponDocValue<FString> Suppressor;
	/** A bolt sniper's folded and deployed attachments. Unset: no bipod. */
	TMantleWeaponDocValue<FMantleWeaponDocBipod> Bipod;
	/** What a tap does on a staff. Unset: bolt, the first in the hold's x-tapLooks (a creator selection, not an asset path). */
	TMantleWeaponDocValue<FString> TapLook;
	/** What a hold does on a staff. Unset: beam on a staff with a beam block, else chargedBlast (a creator selection, not an asset path). */
	TMantleWeaponDocValue<FString> HoldLook;
	/** The stance the hold is held in. Unset: the first in the hold's x-stances, the hold's own clip set (a creator selection,
	 *  not an asset path). A spear's shoulder plays only beside a shield (the pair's clip set, HCS_SpearShield_Shoulder). */
	TMantleWeaponDocValue<FString> Stance;
	/** A staff's own melee on the Melee key (a three-hit combo, and a hold the leaping power move). Unset: off, the Melee key
	 *  keeps the generic weapon-butt strike. */
	TMantleWeaponDocValue<bool> bStaffMelee{ false };
	/** sRGB. */
	TMantleWeaponDocValue<FColor> Color{ FColor(40, 110, 160) };
	/** sRGB, multiplied into the element's effects; only where the weapon has an element (GetElement). Unset: the element's own colors. */
	TMantleWeaponDocValue<FColor> EffectsColor;
	/** The weapon's skeletal mesh, a local name; every version-2 hold needs one, so empty only on a refused document. */
	FString Mesh;
	/**
	 * Optional: the material for each slot of the mesh in slot order, local names (an uploaded material's id once
	 * published). Unset: the slots draw untextured, or with whatever the caller passes beside the document.
	 */
	TMantleWeaponDocValue<TArray<FString>> Materials;
	/**
	 * Optional (recolor): the mesh's material slots (their place in slot order, as Materials) a script or player can paint with one color on the
	 * car-paint material; every other slot keeps the creator's material. Unset or empty: nothing to paint. Needs Mesh; a number past the mesh's last
	 * slot is ignored. Every hold.
	 */
	TMantleWeaponDocValue<TArray<int32>> PaintSlots;
	/**
	 * Optional: the texture the hotbar shows for the weapon, a local name (an uploaded texture's id once published), the
	 * library thumbnail. Empty: the hotbar shows no picture.
	 */
	FString Icon;
	/**
	 * Optional, consumables and usable items only (x-clips, #333): animclip assets (ast_u... ids) replacing the built-in animations. Each slot is optional and
	 * empty keeps the built-in: Hold loops on the upper body while the item is held, Use plays on use, Equip when it is taken out, PutAway
	 * when it is put away. A weapon keeps its own animations and refuses the block.
	 */
	FString ClipHold;
	FString ClipUse;
	FString ClipEquip;
	FString ClipPutAway;
	/** True when the document wrote a clips block, even an empty one. */
	bool bClips = false;
	/**
	 * Optional, consumables only (#333): seconds after the Use clip starts when the effect lands. The plugin writes 0.6 x the Use clip's
	 * length; the backend bounds it (at least 0, before the clip's end).
	 */
	TMantleWeaponDocValue<double> UseEffectSeconds;
	/** The hold's sockets are required, its optional sockets allowed (x-holds); the sockets block is written when any is set. */
	TMantleWeaponDocValue<FMantleWeaponDocSocket> Sockets[static_cast<int32>(EMantleWeaponDocSocket::Count)];
	TMantleWeaponDocValue<FMantleWeaponDocParts> Parts;
	TMantleWeaponDocValue<TArray<FMantleWeaponDocAttachment>> Attachments;
	FMantleWeaponDocFire Fire;
	/** The charge modifier (required on a bow, refused on a firearm). */
	TMantleWeaponDocValue<FMantleWeaponDocCharge> Charge;
	/** In the document (read and written) exactly when the resource holds rounds (UsesRounds). */
	FMantleWeaponDocMagazine Magazine;
	FMantleWeaponDocReload Reload;
	/** Unset: the hold's first resource (GetResource). */
	TMantleWeaponDocValue<EMantleWeaponDocResource> Resource;
	/** The charges resource's numbers, exactly when the resource is charges. */
	TMantleWeaponDocValue<FMantleWeaponDocCharges> Charges;
	/** Each delivery's numbers: the delivery's own is required; no other but a spear's throw beside its sweep. */
	TMantleWeaponDocValue<FMantleWeaponDocProjectile> Projectile;
	TMantleWeaponDocValue<FMantleWeaponDocSweep> Sweep;
	TMantleWeaponDocValue<FMantleWeaponDocBeam> Beam;
	/** The use delivery's numbers, exactly when the delivery is use. */
	TMantleWeaponDocValue<FMantleWeaponDocConsumable> Consumable;
	/** Blocking, on a hold that blocks. */
	TMantleWeaponDocValue<FMantleWeaponDocBlock> Block;
	/** The plunging attack; unset is on with its own numbers. */
	TMantleWeaponDocValue<FMantleWeaponDocPlunge> Plunge;
	/** The power move; unset is on with its own cooldown. */
	TMantleWeaponDocValue<FMantleWeaponDocPower> Power;
	/** A bow's bash; unset is on with 20 damage. */
	TMantleWeaponDocValue<FMantleWeaponDocBash> Bash;
	/** The weapon-butt strike's numbers; unset is 100 damage, 350 cm and a 2200 cm/s launch. */
	TMantleWeaponDocValue<FMantleWeaponDocStrike> Strike;
	/** A shield's throw (the document's throw); unset is off. */
	TMantleWeaponDocValue<FMantleWeaponDocShieldThrow> ShieldThrow;
	/** A staff's extra on Q (the document's extra); unset is none. */
	TMantleWeaponDocValue<FMantleWeaponDocExtra> Extra;
	/** A firearm that grabs props instead of shooting (the document's gravity); unset is a plain gun. */
	TMantleWeaponDocValue<FMantleWeaponDocGravity> Gravity;
	TMantleWeaponDocValue<FMantleWeaponDocSounds> Sounds;
	TMantleWeaponDocValue<FMantleWeaponDocFirstPerson> FirstPerson;
	TMantleWeaponDocValue<FMantleWeaponDocSpread> Spread;
	TMantleWeaponDocValue<FMantleWeaponDocSway> Sway;
	TMantleWeaponDocValue<FMantleWeaponDocRecoil> Recoil;

	TMantleWeaponDocValue<FMantleWeaponDocSocket>& Socket(const EMantleWeaponDocSocket Which) { return Sockets[static_cast<int32>(Which)]; }
	const TMantleWeaponDocValue<FMantleWeaponDocSocket>& Socket(const EMantleWeaponDocSocket Which) const { return Sockets[static_cast<int32>(Which)]; }

	/** The hold: Hold when set, else Archetype's firearm hold. */
	EMantleWeaponDocHold GetHold() const;

	/** The delivery: Delivery when set, else hitscan. */
	EMantleWeaponDocDelivery GetDelivery() const;

	/** The resource: Resource when set, else the hold's first. */
	EMantleWeaponDocResource GetResource() const;

	/** The resource holds rounds (magazine or quiver): the document has a magazine and a reload. */
	bool UsesRounds() const;

	/** The document's twoHanded, else the hold's. */
	bool IsTwoHanded() const;

	/** The document's effects, else the hold's (rifle on a hold without effects; HasEffects says whether it has any). */
	EMantleWeaponDocEffects GetEffects() const;

	/** The weapon has a firearm's shot effects: the document names a firearm style, or its hold has them. */
	bool HasEffects() const;

	/** The weapon's element: the document's effects when it is one, else Arcane on a staff (its hold's look); false for none. */
	bool GetElement(EMantleWeaponDocEffects& OutElement) const;

	/** The part playing Role, or null when the weapon maps none. */
	const FMantleWeaponDocPart* FindPart(EMantleWeaponDocRole Role) const;
};

/** Why a document was refused: where (a JSON pointer without its leading slash, "" for the document), which rule, and what to do. */
struct MANTLERUNTIME_API FMantleWeaponDocError
{
	/** As validate.py reports it, such as "sockets/gripR/rotation". */
	FString Path;
	/** The JSON Schema keyword that refuses it (required, type, minimum, enum, pattern...), or "mantle" for a rule across fields (validate.py's check_weapon_rules), or "json" when the text is not JSON. */
	FString Keyword;
	/** What is wrong, then what to do about it. */
	FString Message;

	/** "/sockets/gripR/rotation is a quaternion of length 0.500 ...". */
	FString ToString() const;
};

/**
 * Reads and writes the weapon document. Parse is strict, like every reader of what a creator hands in: unknown keys
 * (case-sensitive), wrong types, values out of the schema's ranges or patterns, and every rule validate.py's
 * check_weapon_rules applies are refused, each with where it is and what to do. Write puts keys in the schema's order,
 * only what is set, numbers in their shortest exact form: Write(Parse(x)) is x canonicalised, and parses back to the same
 * document.
 */
class MANTLERUNTIME_API FMantleWeaponDocument
{
public:
	/** The schemaVersion this build writes; it reads it and every older one (1). */
	static constexpr int32 SchemaVersion = 2;

	/** The oldest schemaVersion this build reads. */
	static constexpr int32 OldestSchemaVersion = 1;

	/** The longest document text read, in characters. */
	static constexpr int32 MaxDocumentLength = 1024 * 1024;

	/** The refusal of an unarmed document without a mesh, in a creator's words and the same as validate.py's and the
	 *  cook's: a fist weapon is worn on the hand; empty hands are built into the game and are never a document. */
	static constexpr const TCHAR* FistWeaponNeedsModel =
		TEXT("needs a 3D model: a fist weapon is the knuckles, claws or gauntlet the hand wears; pick that model");

	/** Parses a document. False with every problem found; Out is then the default. */
	static bool Parse(const FString& Json, FMantleWeaponDesc& Out, TArray<FMantleWeaponDocError>& OutErrors);

	/** Parses a document; OutError holds every problem, one per line. */
	static bool Parse(const FString& Json, FMantleWeaponDesc& Out, FString& OutError);

	/**
	 * The rules across fields (validate.py's check_weapon_rules) on a document whose every value is already within the
	 * schema: the hold's hands, points, parts, actions and reload style; gripL on every two-handed weapon (optional on a
	 * one-handed one, the support hand); unit rotations; no attachment scaled to nothing and none named twice; one role per
	 * bone; curves in rising time; and the hold's allow-list: its deliveries and the delivery's block, its charge
	 * and block rules, its resources and the charges' numbers, a mesh where the hold needs one. What depends on
	 * which keys the text has (version 1's fields, the archetype alias, a magazine or reload the resource does not hold,
	 * points without a mesh) is Parse's.
	 */
	static void CheckRules(const FMantleWeaponDesc& Desc, TArray<FMantleWeaponDocError>& OutErrors);

	/** Whether a document built in code (the converter's) is one Parse accepts: Write, then Parse. */
	static bool Validate(const FMantleWeaponDesc& Desc, TArray<FMantleWeaponDocError>& OutErrors);

	/** schema x-beamLooks, the hold looks that channel the staff's beam (they need its beam block; the others charge). */
	static TConstArrayView<const TCHAR*> GetBeamLooks();

	/** The staff's Battle Mage stance ("battleMage"). A document in it fights with its staff (staffMelee on: true or absent, never
	 *  false) and takes no tapLook or holdLook (the validator refuses them; the weapon builder hides their rows). */
	static const TCHAR* GetBattleMageStance();

	/** The document's text, UTF-8-ready, "\n" line ends, a line end at the end. */
	static FString Write(const FMantleWeaponDesc& Desc);

	/** schema x-holds' entry for Hold. */
	static const FMantleWeaponDocHoldInfo& GetHoldInfo(EMantleWeaponDocHold Hold);

	/** schema x-holds' entry for Archetype's firearm hold (x-archetypes' before holds). */
	static const FMantleWeaponDocArchetypeInfo& GetArchetypeInfo(EMantleWeaponDocArchetype Archetype);

	/** A firearm hold: one of the eight archetypes. */
	static bool IsFirearmHold(EMantleWeaponDocHold Hold);

	/** A delivery that attacks with nothing, so the document has no fire and no weapon numbers: use (a consumable) and signal (a usable item). */
	static bool IsUsedNotFired(EMantleWeaponDocDelivery Delivery);

	/** Archetype's hold. */
	static EMantleWeaponDocHold HoldOfArchetype(EMantleWeaponDocArchetype Archetype);

	/** Hold's archetype, false when Hold is no firearm. */
	static bool ArchetypeOfHold(EMantleWeaponDocHold Hold, EMantleWeaponDocArchetype& OutArchetype);

	/** The document's spellings. */
	static const TCHAR* ArchetypeName(EMantleWeaponDocArchetype Archetype);
	static const TCHAR* HoldName(EMantleWeaponDocHold Hold);
	static const TCHAR* DeliveryName(EMantleWeaponDocDelivery Delivery);
	static const TCHAR* ResourceName(EMantleWeaponDocResource Resource);
	static const TCHAR* RoleName(EMantleWeaponDocRole Role);
	static const TCHAR* ActionName(EMantleWeaponDocAction Action);
	static const TCHAR* SocketName(EMantleWeaponDocSocket Socket);
	static const TCHAR* ReloadStyleName(EMantleWeaponDocReloadStyle Style);
	static const TCHAR* EffectsName(EMantleWeaponDocEffects Effects);
	/** extra.kind's spelling (none, telekinesis, ...). */
	static const TCHAR* ExtraName(EMantleWeaponDocExtra Extra);
	/** extra.look's spelling ("overhead"). */
	static const TCHAR* BlinkLookName(EMantleWeaponDocBlinkLook Look);
	/** The cooldown an extra has when the document sets none (telekinesis 3, blink 5, heal 20, dash 4, levitate 8; none 3). */
	static double DefaultExtraCooldownSeconds(EMantleWeaponDocExtra Extra);

	/** Effects is an element (not one of the firearms' rifle, pistol and shotgun). */
	static bool IsElement(EMantleWeaponDocEffects Effects) { return Effects > EMantleWeaponDocEffects::Shotgun && Effects < EMantleWeaponDocEffects::Count; }
};
