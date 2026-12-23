// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleSkinnedMesh.h"
#include "MantleVehicleDifferential.h"
#include "UObject/Object.h"
#include "MantleVehicleAsset.generated.h"

class USkeletalMesh;
class USkeleton;

/** One wheel of a creator vehicle: schema/vehicle.schema.json wheels[], as the cook resolved it. */
struct FMantleVehicleWheelDesc
{
	/** The wheel-center bone of the body. */
	FName Bone;
	bool bSteering = false;
	bool bDriven = true;
	bool bHandbrake = false;
	/** cm: measured by the cook from the geometry weighted to the bone, or the document's. */
	double Radius = 0.0;
	double Width = 0.0;
	/** The body sections (material names) that are this wheel's rim, which a wheel swap hides. Empty: nothing of this wheel can be swapped. */
	TArray<FString> RimSections;
	/** cm: how far the car's own rim reaches from the bone; a swapped wheel is scaled to meet it. 0: the document gave none (Radius is used). */
	double RimRadius = 0.0;
};

/** A suspension linkage rule's kind: schema/vehicle.schema.json $defs.linkageRule type. */
UENUM(BlueprintType)
enum class EMantleVehicleLinkageType : uint8
{
	/** Turn Bone so the direction it had toward Target in the reference pose points at Target now (Up keeps its twist). */
	Aim,
	/** A damper: Bone aims at End; End moves where Target carries it (or stays where its parents put it) and aims back. */
	Stretch,
	/** Bone takes Source's movement since the reference pose: its translation, its rotation (or only the part about Axis), or both. */
	Copy,
};

/**
 * One suspension linkage rule of a creator vehicle, as the cook resolved it: every bone named in the body's
 * own spelling, Weight set. A name the rule's type does not use is NAME_None.
 */
struct FMantleVehicleLinkageRule
{
	EMantleVehicleLinkageType Type = EMantleVehicleLinkageType::Aim;
	/** The bone the rule moves. */
	FName Bone;
	/** Aim: the bone pointed at. Stretch: the bone that carries End (optional). */
	FName Target;
	/** Aim only, optional: the bone that keeps the rule's twist about its aim. */
	FName Up;
	/** Stretch only: the damper's other end, which the rule also moves. */
	FName End;
	/** Copy only: the bone whose movement is copied. */
	FName Source;
	/** Copy only: which parts. */
	bool bRotation = true;
	bool bTranslation = true;
	/** Copy only: the body axis (0 X, 1 Y, 2 Z) the copied rotation is limited to; INDEX_NONE for all of it. */
	int32 Axis = INDEX_NONE;
	/** 0 leaves the bone where it was, 1 moves it all the way. */
	double Weight = 1.0;
};

/**
 * The paint's other layers beyond the primary (the document's paint.layers and a part's layerSlots): a second paint color, the wheels'
 * rims, the interior's trim and the dashboard, each with its own color and finish.
 */
struct MANTLERUNTIME_API FMantleVehiclePaintNames
{
	/** Whether Layer is one of secondary, wheels, interior, dashboard. */
	static bool IsLayer(const FString& Layer);

	/** Whether Finish is one of gloss, metallic, pearl, matte, satin, metal, chrome, trim, or one of the pattern finishes (carbon, brushed, ..., soft_rubber). */
	static bool IsFinish(const FString& Finish);
};

/** One of the paint's other layers, as the cook resolved it: the body sections it covers, its default color (linear RGB) and finish. */
struct FMantleVehiclePaintLayerDesc
{
	FString Layer;
	TArray<FString> Sections;
	FLinearColor Color = FLinearColor::White;
	FString Finish;
};

/** The slots of a part that wear one paint layer. */
struct FMantleVehiclePartLayerSlotsDesc
{
	FString Layer;
	TArray<int32> Slots;
};

/**
 * One attached part of a creator vehicle, as the cook resolved it: an uploaded static mesh riding Bone (in the
 * body's own spelling) at Transform, in the bone's space. Drawn only: it neither collides nor weighs anything.
 */
struct FMantleVehiclePartDesc
{
	/** The uploaded static mesh (kind mesh) the part draws. */
	FString Mesh;
	/** The body's bone it rides. */
	FName Bone;
	/** Where it sits on the bone (rotation normalized). */
	FTransform Transform = FTransform::Identity;
	/** The uploaded material of each of the mesh's slots, slot 0 first; an empty entry, or a slot past the list, draws Mantle's default surface. */
	TArray<FString> Materials;
	/** The mesh's slots drawn with the vehicle's paint (its color and livery), as the body's paint sections are; empty when none is. */
	TArray<int32> PaintSlots;
	/** The mesh's slots drawn with one of the paint's other layers, each layer once; empty when none is. */
	TArray<FMantleVehiclePartLayerSlotsDesc> LayerSlots;
};

/**
 * A part of a creator vehicle the car clips turn on a hinge: a door, the trunk lid, the hood, as the cook resolved it. Bone turns
 * (in the body's own spelling; NAME_None: no hinge) about the line through Pivot along Axis, both in the body's space as the
 * seat is, by the clips' angle times Scale. Axis is as the document gives it, never near zero length: only its direction counts.
 */
struct FMantleVehicleHingeDesc
{
	FName Bone;
	FVector Pivot = FVector::ZeroVector;
	FVector Axis = FVector::UpVector;
	double Scale = 1.0;

	bool IsSet() const { return !Bone.IsNone(); }
};

/**
 * A part someone standing outside opens and shuts with the trunk clips: the hood, a rear door. Its hinge (as a door's), where
 * a character stands to open it (in the body's space) and the way it faces there, degrees about Z (0: the body's +X). bSet: the car has one.
 */
struct FMantleVehicleOpeningDesc
{
	bool bSet = false;
	FMantleVehicleHingeDesc Hinge;
	FVector Stand = FVector::ZeroVector;
	double Yaw = 0.0;
};

/** What a seat's hands hold: schema/vehicle.schema.json $defs.hands kind. Bikes and aircraft add their grips. */
UENUM(BlueprintType)
enum class EMantleVehicleHandsKind : uint8
{
	/** No hand targets: the seat clips' own hands. */
	None,
	/** The driver's steering wheel: each hand a point on its rim with the wheel straight ahead, turned round the hub with it. */
	Wheel,
	/** Points that stay where they are in the vehicle: a grab handle, the dashboard, the lap. */
	Fixed,
};

/**
 * One contact point of a seat, as the cook resolved it: a target transform in the vehicle's own space, never a
 * character's skeleton. Location and Rotation are in the body's space (as the seat's location) when Bone is NAME_None, else in
 * Bone's reference-pose space (in the body's own spelling), so the point moves with the bone.
 */
struct FMantleVehicleContactDesc
{
	FName Bone;
	FVector Location = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
};

/** One standing spot beside the vehicle: on the ground in the body's space, facing Yaw degrees about Z (0: the body's +X). */
struct FMantleVehicleExitDesc
{
	FVector Location = FVector::ZeroVector;
	double Yaw = 0.0;
};

/**
 * A seat's contact points (the document's seat or passengerSeat pelvis, hands, feet and exits): where a seated body puts
 * its pelvis, palms and balls of its feet, and where it stands after getting out. Each group is optional; an unset one leaves
 * the seat clips' own.
 */
struct FMantleVehicleSeatContactsDesc
{
	bool bPelvis = false;
	FMantleVehicleContactDesc Pelvis;
	/** None: no hand targets. */
	EMantleVehicleHandsKind Hands = EMantleVehicleHandsKind::None;
	FMantleVehicleContactDesc LeftHand;
	FMantleVehicleContactDesc RightHand;
	bool bFeet = false;
	FMantleVehicleContactDesc LeftFoot;
	FMantleVehicleContactDesc RightFoot;
	/** In the order they are tried, the seat's own side first; empty when the document gives none. */
	TArray<FMantleVehicleExitDesc> Exits;

	bool HasAny() const { return bPelvis || Hands != EMantleVehicleHandsKind::None || bFeet || Exits.Num() > 0; }
};

/** A seat's creator-set gun aim arc: yaw and pitch bounds relative to the vehicle's +X, degrees, yaw positive toward +Y.
 *  bSet false (the document has no weaponArc): the seat's arc is worked out from where it sits (MantleSeatAim::ArcFor). */
struct FMantleVehicleWeaponArcDesc
{
	bool bSet = false;
	double YawMin = -180.0;
	double YawMax = 180.0;
	double PitchMin = -90.0;
	double PitchMax = 90.0;
};

/** One chassis collision box in the body's component space: center and half size, cm. */
struct FMantleVehicleBoxDesc
{
	FVector Center = FVector::ZeroVector;
	FVector Extent = FVector::OneVector;
};

/** One headlight beam: where it starts (cm, the vehicle's own space) and which way it points (unit length once read). */
struct FMantleVehicleLightBeamDesc
{
	FVector Position = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
};

/**
 * Which simulation builds a vehicle (the document's movementType). A truck, six-wheeler and motorcycle are Wheeled; a jet is a Plane; a tank
 * and a bulldozer are Tracked. (Not FMantleVehicleMovementType, the gameplay module's registry class.)
 */
UENUM(BlueprintType)
enum class EMantleVehicleMovementKind : uint8
{
	Wheeled,
	Plane,
	Helicopter,
	Hover,
	/** A boat or a jet ski (#15): floats on a place's water on its hull's points, pushed by a propeller or a jet. */
	Boat,
	/** Towed by a vehicle with a hitch (#446): no engine of its own; every wheel rolls free and brakes, none steers. */
	Trailer,
	Tracked,
};

/** What couples a trailer to the vehicle that tows it (#446): a semi's fifth wheel and kingpin, or a tow ball and its coupler. Both sides must match. */
UENUM(BlueprintType)
enum class EMantleVehicleHitchKind : uint8
{
	FifthWheel,
	Ball,
};

/** A seat's kind (the document's seat.kind): the clip set its occupant plays (MantleVehicleSeatAssets::ForDriverSeatKind). */
UENUM(BlueprintType)
enum class EMantleVehicleSeatKind : uint8
{
	/** The character's own car clips. */
	Car,
	/** A motorcycle's rider set. */
	Motorcycle,
	/** A pilot's set. */
	Pilot,
};

/** An aerofoil's job (schema/vehicle.schema.json $defs.aerofoil type). */
UENUM(BlueprintType)
enum class EMantleVehicleAerofoilKind : uint8
{
	Fixed,
	Wing,
	Elevator,
	Rudder,
};

/**
 * One point a hand or foot holds ($defs.grip): Location in the body's space at the reference pose, moving with Bone. Bone is NAME_None only
 * while a document is parsed that leaves it out; Read (and the chassis builder) name the root bone (or the rider's fork, for a handlebar) in its place.
 */
struct FMantleVehicleGripDesc
{
	FName Bone;
	FVector Location = FVector::ZeroVector;
};

/** A left grip and a right one (left is the vehicle's -Y side). */
struct FMantleVehicleGripPairDesc
{
	FMantleVehicleGripDesc Left;
	FMantleVehicleGripDesc Right;
};

/**
 * One lifting surface of a plane (FMantleVehicleAerofoil), every default the contract's. Bone, when set, is the control-surface bone that
 * deflects; AreaM2 is m^2 and the angles degrees.
 */
struct FMantleVehicleAerofoilDesc
{
	FName Bone;
	FVector Location = FVector::ZeroVector;
	EMantleVehicleAerofoilKind Type = EMantleVehicleAerofoilKind::Fixed;
	bool bMirror = false;
	double AreaM2 = 0.0;
	double Camber = 5.0;
	double MaxControlAngle = 12.0;
	double StallAngle = 20.0;
	/** The peak lift coefficient (#379, maxLift); 0 when the document has none: the type's. */
	double MaxLift = 0.0;
	/** The whole surface's span^2 / area (#379, aspectRatio); 0 when the document has none: the type's. */
	double AspectRatio = 0.0;
};

/** One engine's push (FMantleVehicleThruster). Bone, when set, is where it pushes from (a reference, never posed). Direction is as given: only its direction counts. */
struct FMantleVehicleThrusterDesc
{
	FName Bone;
	FVector Location = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
	double MaxThrustNewtons = 0.0;
	/** Shaft power, kW (#379, power): above 0 a propeller, whose push falls off with speed; 0 a jet. */
	double PowerKw = 0.0;
	/** A jet's thrust with the afterburner lit, N (#379, afterburnerThrust); 0: none. */
	double AfterburnerNewtons = 0.0;
};

/** A propeller or rotor bone that turns while someone is aboard (FMantleVehicleSpinBone); cosmetic. Axis is in the body's space. */
struct FMantleVehicleSpinBoneDesc
{
	FName Bone;
	FVector Axis = FVector::ForwardVector;
	double Rpm = 0.0;
};

/** A plane's flight block (MovementType Plane): the numbers ApplyAircraft sets. Speeds cm/s, dampings per second. */
struct FMantleVehicleFlightDesc
{
	double AirSpeedLimit = 0.0;
	double CruiseThrottle = 0.4;
	double PitchAuthority = 0.5;
	double ThrottleLeverRate = 0.5;
	double LinearDamping = 0.0;
	double AngularDamping = 0.0;
	/** A jet's seconds from idle to full thrust (#379, spoolTime); below 0 when the document has none: 4 for a jet (no thruster with power), 0 for propellers. */
	double SpoolTime = -1.0;
	/** The player's assists (#379, assists.stallProtection / assists.coordinatedTurns); absent: on. */
	bool bStallProtection = true;
	bool bCoordinatedTurns = true;
	TArray<FMantleVehicleAerofoilDesc> Aerofoils;
	TArray<FMantleVehicleThrusterDesc> Thrusters;
	TArray<FMantleVehicleSpinBoneDesc> SpinBones;
	/** The pilot's hands: left on the throttle, right on the stick. */
	bool bPilotGrips = false;
	FMantleVehicleGripPairDesc PilotGrips;
};

/** One rotor (FMantleVehicleRotor), every default the contract's. The accelerations are rad/s^2. */
struct FMantleVehicleRotorDesc
{
	FName Bone;
	FVector Location = FVector::ZeroVector;
	FVector Axis = FVector::UpVector;
	double MaxThrustNewtons = 0.0;
	/** The disc's diameter, cm (#380): sizes the ground cushion and the downwash. 0 (absent): worked out from the mass. */
	double Diameter = 0.0;
	double PitchAcceleration = 1.5;
	double RollAcceleration = 1.5;
	double YawAcceleration = 1.0;
	bool bStabilityAssist = true;
	double StabilityStiffness = 3.0;
	double StabilityDamping = 2.0;
	double StabilityMaxAcceleration = 4.0;
};

/** A helicopter's block (MovementType Helicopter): the numbers DeriveHelicopter (MantleVehicleChassisDocument) sets. */
struct FMantleVehicleHelicopterDesc
{
	double AirSpeedLimit = 0.0;
	/** The collective that holds the weight: weight over rotor thrust. */
	double HoverCollective = 0.0;
	double ThrottleLeverRate = 1.0;
	/** #380: the rotor's drag is the chassis's speed-squared drag now, so no body damping by default. */
	double LinearDamping = 0.0;
	double AngularDamping = 0.0;
	/** #380, creator settings: height hold (W/S ask for a climb, letting go holds the height; off: a real collective lever and the vortex ring) and the yaw
	 *  assist (the pedals ask for a yaw rate, no torque swing). Absent: on. */
	bool bHeightHold = true;
	bool bYawHold = true;
	/** #380: the fin (and any surface the creator adds), the same as a plane's aerofoils. */
	TArray<FMantleVehicleAerofoilDesc> Aerofoils;
	TArray<FMantleVehicleRotorDesc> Rotors;
	TArray<FMantleVehicleSpinBoneDesc> SpinBones;
	/** The pilot's hands: left on the collective, right on the cyclic. */
	bool bPilotGrips = false;
	FMantleVehicleGripPairDesc PilotGrips;
};

/** One hover pad (FMantleVehicleHoverPad), every default the struct's. Lengths cm. */
struct FMantleVehicleHoverPadDesc
{
	FVector Location = FVector::ZeroVector;
	double MaxRaise = 10.0;
	double MaxDrop = 50.0;
	double SpringRate = 37.0;
	double SpringDamping = 0.6;
};

/** A hovercraft's fan: its place and push, and FMantleVehicleHoverThrust. TopSpeedCmPerSec 0 is no falloff. */
struct FMantleVehicleHoverThrusterDesc
{
	FVector Location = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
	double MaxThrustNewtons = 0.0;
	double ReverseShare = 0.5;
	double VectorAngleDegrees = 25.0;
	double TopSpeedCmPerSec = 2500.0;
	double BrakeFadeCmPerSec = 100.0;
};

/** A hovercraft's fin: a rudder aerofoil with no bone that follows the steering. */
struct FMantleVehicleHoverRudderDesc
{
	FVector Location = FVector::ZeroVector;
	double AreaM2 = 0.0;
	double Camber = 0.0;
	double MaxControlAngle = 0.0;
	double StallAngle = 0.0;
};

/** What stands in for a tire's grip on a hover (FMantleVehicleHoverDamping). */
struct FMantleVehicleHoverDampingDesc
{
	/** The slide assist when a document gives none: real light hovercraft turn nose-first and keep sliding the old way (#381; DiscoverHover guide 12, Vanguard manual). */
	double LateralPerSecond = 0.3;
	double MaxLateralAccel = 100.0;
	double YawPerSecond = 1.0;
	double MaxYawAccelDegrees = 90.0;
	double SkirtBrakePerSecond = 2.0;
	double MaxSkirtBrakeAccel = 500.0;
};

/** A hovercraft's block (MovementType Hover): the numbers DeriveHovercraft (MantleVehicleChassisDocument) sets. */
struct FMantleVehicleHoverDesc
{
	TArray<FMantleVehicleHoverPadDesc> Pads;
	FMantleVehicleHoverThrusterDesc Thruster;
	bool bRudder = false;
	FMantleVehicleHoverRudderDesc Rudder;
	FMantleVehicleHoverDampingDesc Damping;
	/** The chassis's angular damping on the ground and in the air alike. */
	double AngularDamping = 0.5;
};

/** A hitch (the document's hitch block, a towing vehicle's) or a coupler (trailer.coupler): its kind and where it is, cm, in the body's space. */
struct FMantleVehicleHitchDesc
{
	EMantleVehicleHitchKind Kind = EMantleVehicleHitchKind::FifthWheel;
	FVector Location = FVector::ZeroVector;
};

/** A trailer's block (MovementType Trailer, #446): its coupler, the legs it stands on while uncoupled, and how much cargo it may carry. */
struct FMantleVehicleTrailerDesc
{
	FMantleVehicleHitchDesc Coupler;
	/** The landing gear (a jockey stand on a ball trailer): one collision box, cm in the body's space, that collides only while the trailer is uncoupled. */
	bool bLandingGear = false;
	FVector LandingGearCenter = FVector::ZeroVector;
	FVector LandingGearExtent = FVector::ZeroVector;
	/** The most cargo it may carry, kg, and where its center sits (unset: the center of mass). Cargo is set by script and is 0 when spawned. */
	double MaxCargoKg = 0.0;
	bool bCargoLocation = false;
	FVector CargoLocation = FVector::ZeroVector;
};

/** A boat's hull (boat.hull): the box its water points are made from, and how the water holds and drags it (FMantleVehicleBoatHull). Lengths cm. */
struct FMantleVehicleBoatHullDesc
{
	/** The keel's middle, in the body's space: the hull runs Length along X and Beam across Y about it, its bottom here. */
	FVector Location = FVector::ZeroVector;
	double Length = 600.0;
	double Beam = 240.0;
	/** How deep a point can sink and still lift more: the hull's own depth. */
	double Depth = 90.0;
	double DeadriseDegrees = 20.0;
	/** Points along each of the hull's three rows. */
	int32 Points = 6;
	double DragAlong = 0.02;
	double DragAcross = 0.4;
	/** Up-and-down damping as a ratio of critical: 0 none, 1 critical. */
	double HeaveDamping = 0.3;
};

/** A boat's drive (boat.propulsion): a propeller or a jet, where it pushes from and how hard (FMantleVehicleBoatPropulsion). */
struct FMantleVehicleBoatPropulsionDesc
{
	/** 0 a propeller, 1 a jet (the document's "propeller" or "jet"). */
	int32 Kind = 0;
	FVector Location = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
	double MaxThrustNewtons = 0.0;
	double ReverseShare = 0.4;
	double VectorAngleDegrees = 25.0;
	double TopSpeedCmPerSec = 2000.0;
	double BrakeFadeCmPerSec = 100.0;
	/** A propeller's sideways push at the stern in reverse, as a share of the reverse push. */
	double PropWalk = 0.05;
};

/** A boat's rudder (boat.rudder): a foil in the water that follows the steering. */
struct FMantleVehicleBoatRudderDesc
{
	FVector Location = FVector::ZeroVector;
	double AreaM2 = 0.0;
	double MaxControlAngle = 0.0;
	double StallAngle = 20.0;
};

/** A boat's block (MovementType Boat). */
struct FMantleVehicleBoatDesc
{
	FMantleVehicleBoatHullDesc Hull;
	/** cm/s where the hull is fully on plane; 0 a displacement hull, which never planes. */
	double PlaningSpeedCmPerSec = 0.0;
	FMantleVehicleBoatPropulsionDesc Propulsion;
	bool bRudder = false;
	FMantleVehicleBoatRudderDesc Rudder;
	/** The body's angular damping, in the water and out of it. */
	double AngularDamping = 0.3;
};

/**
 * A sprocket, idler or return roller of a tracked vehicle (tracked.rollers[]): a bone the belt runs round, spun at its side's belt speed over its
 * Radius (cm). Spin only, no suspension. Its side is the sign of its bone's rest Y, as a road wheel's.
 */
struct FMantleVehicleTrackRollerDesc
{
	FName Bone;
	double Radius = 0.0;
};

/**
 * A tracked vehicle's block (MovementType Tracked): two tracks, each the row of road wheels (the document's wheels) on its side of the body sharing
 * one belt. Speeds cm/s, lengths cm. Every default the contract's.
 */
struct FMantleVehicleTrackedDesc
{
	/** How fast each track runs, the two opposite ways, in a pivot at full steering. */
	double PivotTrackSpeed = 100.0;
	/** The track's sideways resistance over its grip (mu_t / mu): what holds it in a turn and what a pivot has to overcome. */
	double LateralShare = 0.8;
	/** A track's pad width (with the mass, the ground pressure). Required: a document always gives it. */
	double TrackWidth = 0.0;
	/** One pad's length along the belt: the belt material's pattern. */
	double PadPitch = 15.0;
	/** The sprockets, idlers and return rollers; empty when the document has none. */
	TArray<FMantleVehicleTrackRollerDesc> Rollers;
};

/**
 * ChaosVehicles' arcade rotation control as a rider writes it: an absent key is 0 or false here, not the definition's default, so a cooked
 * document writes all fourteen.
 */
struct FMantleVehicleRotationControlDesc
{
	bool bTorqueControl = false;
	double TorqueRotationDamping = 0.0;
	bool bTargetRotation = false;
	bool bRollVsSpeed = false;
	double RollControlScaling = 0.0;
	double RollMaxAngle = 0.0;
	double PitchControlScaling = 0.0;
	double PitchMaxAngle = 0.0;
	double RotationStiffness = 0.0;
	double RotationDamping = 0.0;
	double MaxAccel = 0.0;
	double AutoCenterRollStrength = 0.0;
	double AutoCenterPitchStrength = 0.0;
	double AutoCenterYawStrength = 0.0;
};

/**
 * A motorcycle rider's fit (the driver seat's rider block): the handlebar on the fork, the foot pegs, the rider's offsets and the rotation
 * control. RearTireFriction and RearBrakeTorque, when set, are every non-steering wheel's own.
 */
struct FMantleVehicleRiderDesc
{
	/** The steered wheel's SteerBone and the handlebar grips' bone. */
	FName ForkBone;
	FMantleVehicleGripPairDesc Handlebar;
	FMantleVehicleGripPairDesc FootPegs;
	FVector PelvisOffset = FVector::ZeroVector;
	FVector StopPelvisShift = FVector::ZeroVector;
	double KneeSplayDegrees = 8.0;
	bool bRearTireFriction = false;
	double RearTireFriction = 0.0;
	bool bRearBrakeTorque = false;
	double RearBrakeTorque = 0.0;
	FMantleVehicleRotationControlDesc RotationControl;
	/**
	 * #447: a bicycle's crank (seat.rider.crank). bCrank: the feet pedal round CrankCenter (the body's space, cm), each pedal CrankLength from it, the
	 * left on the left foot peg's Y and the right on the right's; the foot pegs are then the pedals with the cranks level. CrankBone: a body bone the
	 * crank turns (about Y); NAME_None, nothing on the body turns.
	 */
	bool bCrank = false;
	FVector CrankCenter = FVector::ZeroVector;
	double CrankLength = 0.0;
	FName CrankBone;
	/** #447: how much more the pelvis moves while sprinting, standing on the pedals (seat.rider.sprintPelvisShift), seat frame, cm. */
	FVector SprintPelvisShift = FVector::ZeroVector;
};

/**
 * #447: a pedalled vehicle's rider (the document's pedal block): the rider is the engine. The power a rider holds, the power of a sprint, how much
 * effort above the held power a sprint spends (W', kJ), the cadence where the push runs out and the one the gears shift to hold.
 */
struct FMantleVehiclePedalDesc
{
	double RiderPower = 250.0;
	double SprintPower = 900.0;
	double SprintReserve = 15.0;
	double MaxCadence = 200.0;
	double Cadence = 85.0;
};

/** A livery that lights up with one of the car's lights (the document's liveryGlow entry). */
struct FMantleVehicleLiveryGlowDesc
{
	/** The lights block's kind it glows with (head, rear, reverse, left, right); empty: it does not glow. */
	FString Light;
	/** How bright it glows with the light fully on: 1 is the livery's own color. */
	double Strength = 1.0;
};

/** A vehicle document's engine.induction (#444): what UMantleVehicleDefinition's EMantleVehicleInduction becomes (MantlePlaceVehicle). */
enum class EMantleVehicleDescInduction : uint8
{
	None,
	Turbo,
	Supercharger
};

/**
 * A cooked vehicle's resolved document (MVH1's JSON, schema/vehicle.schema.json with every default
 * filled by the cook). Unreal units: cm, kg, Nm, degrees, cm/s. Nothing in it names an asset path.
 */
struct MANTLERUNTIME_API FMantleVehicleDesc
{
	double Mass = 1500.0;
	/** cm/s: the governed top speed (the drive fades out over the last 2% below it). 0 (the document has none): no governor. */
	double MaxSpeed = 0.0;
	bool bCenterOfMass = false;
	FVector CenterOfMass = FVector::ZeroVector;
	double DragCoefficient = 0.3;
	/** m^2. */
	double FrontalArea = 2.2;

	double MaxTorque = 0.0;
	int32 MaxRPM = 0;
	int32 IdleRPM = 900;
	/** (rpm, fraction of MaxTorque), rpm strictly rising. */
	TArray<FVector2D> TorqueCurve;
	/** engine.tractionControl: a driven wheel never pushes harder than its grip. Absent: on. */
	bool bTractionControl = true;
	/** engine.engineBraking: brake torque (Nm) per engine RPM on each driven wheel with the throttle released. Absent: 0. */
	double EngineBraking = 0.0;
	/** engine.drive "electric" (#445): an electric motor. MaxTorque is its peak torque and MaxRPM its top speed; it has no idle and no torque curve
	 *  (IdleRPM 0, TorqueCurve empty), and one gear. Absent or "combustion": false. */
	bool bElectric = false;
	/** engine.peakPower, kW (electric only). */
	double PeakPower = 0.0;
	/** engine.regenBraking, g of lift-off deceleration (electric only). Absent on an electric car: DefaultRegenBraking. */
	double RegenBraking = 0.0;
	/** engine.batteryCapacity, kWh (electric only). Absent on an electric car: DefaultBatteryCapacity. */
	double BatteryCapacity = 0.0;
	static constexpr double DefaultRegenBraking = 0.15;
	static constexpr double DefaultBatteryCapacity = 60.0;
	/** engine.induction (#444): "none", "turbo" or "supercharger". Absent: none. The torque curve is the engine at full boost. */
	EMantleVehicleDescInduction Induction = EMantleVehicleDescInduction::None;
	/** engine.maxBoost, psi: the boost at full throttle from spoolRPM up. Absent: 10. */
	double MaxBoost = 10.0;
	/** engine.spoolRPM: full boost from here up (above idleRPM, at most maxRPM). Absent (-1): 40% of maxRPM. */
	int32 SpoolRPM = -1;
	/** engine.spoolTime, s: a turbo's lag from no boost to full boost. Absent: 0.8. */
	double SpoolTime = 0.8;
	/** engine.displacement (#378): the engine's size in cc, as a motorcycle's engine pick sets it; read by sound and scripts, never by the driving. 0: not given. */
	int32 Displacement = 0;
	/** engine.sound (#258): the engine sound the creator picked, an engine type id (FMantleEngineSounds). None: the vehicle type's default. Read as
	 *  any string: the cook checks it, and a sound this client does not have plays the default. */
	FName EngineSound;

	/** Forward gears, first gear first. */
	TArray<float> GearRatios;
	double ReverseRatio = 3.0;
	double FinalDrive = 0.0;
	int32 ChangeUpRPM = 0;
	int32 ChangeDownRPM = 0;
	/** transmission.shiftTime: seconds each gear change takes (no drive while it shifts). Absent: 0.5, Epic's GearChangeTime default. */
	double ShiftTime = 0.5;
	/** transmission.cvt (ATV follow-on): a belt drive. The engine holds CvtShiftRPM at full throttle (idle at a closed one) while the belt slides from
	 *  CvtLowRatio to CvtHighRatio; GearRatios has the one gear after the belt, and it never shifts (ChangeUpRPM MaxRPM, ChangeDownRPM 0). */
	bool bCvt = false;
	double CvtLowRatio = 0.0;
	double CvtHighRatio = 0.0;
	int32 CvtShiftRPM = 0;
	/** transmission.lowRange (#376 off-road): the transfer case's low-range ratio; 0 = none. */
	double LowRange = 0.0;
	/** transmission.differentials (#376 off-road): each side's type (None = Mantle's equal split) and a limited-slip one's bias ratio. */
	EMantleVehicleDifferential FrontDifferential = EMantleVehicleDifferential::None;
	EMantleVehicleDifferential RearDifferential = EMantleVehicleDifferential::None;
	double FrontDifferentialBias = 1.0;
	double RearDifferentialBias = 1.0;

	double SuspensionMaxRaise = 10.0;
	double SuspensionMaxDrop = 10.0;
	double SpringRate = 250.0;
	double SpringPreload = 50.0;
	double SpringDamping = 0.5;

	double MaxSteeringAngle = 35.0;
	bool bAckermann = true;
	/**
	 * How much of the lock the steering gives at a speed (steering.speedCurve): (mph, share) points, mph strictly rising; empty (absent) is the full lock at
	 * every speed. A ground car's document carries the chassis cars' curve, so a published car steers as the developer build's does.
	 */
	TArray<FVector2D> SteeringSpeedCurve;

	double BrakeTorque = 1500.0;
	double HandbrakeTorque = 3000.0;
	/** brakes.abs: a braked wheel holds at its grip instead of locking (the handbrake still locks). Absent: on. */
	bool bABS = true;
	/** brakes.frontShare: the share of the total brake torque (BrakeTorque x wheel count) on the steered wheels. Absent: 0.65. */
	double BrakeFrontShare = 0.65;
	double TireFriction = 2.0;
	/** The grip of every wheel that does not steer (tires.rearFriction), where TireFriction is the steered wheels'; unset, TireFriction is every wheel's. */
	bool bTireRearFriction = false;
	double TireRearFriction = 0.0;
	/** tires.rollingResistance: the rolling-resistance coefficient every wheel uses (a track's road wheels 0.04). Absent: 0.012, a car tyre's. */
	double TiresRollingResistance = 0.012;

	/** #447: the pedal block; bPedal, the rider pedals it and the engine block drives nothing (as a plane's). */
	bool bPedal = false;
	FMantleVehiclePedalDesc Pedal;

	TArray<FMantleVehicleWheelDesc> Wheels;

	/** Where the seated driver's capsule center goes, in the body's space, cm. */
	FVector SeatLocation = FVector::ZeroVector;
	FMantleVehicleWeaponArcDesc SeatWeaponArc;

	/**
	 * The seat's steering wheel, the rim the driver's hands hold. bSteeringWheel: the seat has one. Its hub in the
	 * body's space (as SeatLocation), turned so its X runs along the column away from the driver and its Z towards the top
	 * of the rim; the rim's radius where the hands grip it, cm.
	 */
	bool bSteeringWheel = false;
	FVector SteeringWheelLocation = FVector::ZeroVector;
	FRotator SteeringWheelRotation = FRotator::ZeroRotator;
	double SteeringWheelRadius = 0.0;
	/** The body's bone the steering wheel is on, which turns with it about the hub's X; NAME_None: nothing turns. */
	FName SteeringWheelBone;
	/** The door beside the driver; unset on a car without one. */
	FMantleVehicleHingeDesc SeatDoor;
	/** The driver's contact points; none set on a seat without them. */
	FMantleVehicleSeatContactsDesc SeatContacts;
	/** The document's seat.hidden: a model with no inside, so the driver is not drawn while seated. */
	bool bSeatHidden = false;

	/**
	 * A front passenger seat. bPassengerSeat: the car has one. Where the seated passenger's capsule center goes, in the
	 * body's space (as SeatLocation), and the door beside it (unset without one).
	 */
	bool bPassengerSeat = false;
	FVector PassengerSeatLocation = FVector::ZeroVector;
	FMantleVehicleWeaponArcDesc PassengerSeatWeaponArc;
	FMantleVehicleHingeDesc PassengerSeatDoor;
	/** The passenger's contact points; never Wheel hands. */
	FMantleVehicleSeatContactsDesc PassengerSeatContacts;
	/** The document's passengerSeat.hidden: the passenger is not drawn while seated. */
	bool bPassengerSeatHidden = false;

	/**
	 * The trunk. bTrunk: the car has one. Its lid, where a character stands to open it (on the ground behind the car, in
	 * the body's space) and the way it faces there, degrees about Z (0: the body's +X, towards the car).
	 */
	bool bTrunk = false;
	FMantleVehicleHingeDesc TrunkLid;
	FVector TrunkStand = FVector::ZeroVector;
	double TrunkYaw = 0.0;

	/**
	 * The hood and the two rear doors, opened from outside as the trunk is. The left door is on the car's -Y side (the driver's),
	 * the right on +Y.
	 */
	FMantleVehicleOpeningDesc Hood;
	FMantleVehicleOpeningDesc RearLeftDoor;
	FMantleVehicleOpeningDesc RearRightDoor;

	/**
	 * The horn: the uploaded sound (kind sound, as a SoundEmitter's) the driver's horn plays; empty on a car without one,
	 * which plays Mantle's built-in horn instead.
	 */
	FString HornSound;

	double CameraArmLength = 650.0;
	double CameraHeight = 150.0;

	/** The chase camera's orbit point (camera.boomLocation), in the body's space; unset, the definition's own. A flier's sets it. */
	bool bCameraBoom = false;
	FVector CameraBoomLocation = FVector::ZeroVector;

	/**
	 * What simulation builds it (movementType). A plane has Flight, a helicopter Helicopter, a hovercraft Hover, a boat Boat and a tracked vehicle Tracked,
	 * and only that one is meaningful. The wheels stay required for every type (the reader needs a steered and a driven one); a type's rules say what they
	 * do. A tracked vehicle's wheels are its road wheels, 3 to 10 a side: none steers, every one is driven and has the handbrake.
	 */
	EMantleVehicleMovementKind MovementType = EMantleVehicleMovementKind::Wheeled;
	FMantleVehicleFlightDesc Flight;
	FMantleVehicleHelicopterDesc Helicopter;
	FMantleVehicleHoverDesc Hover;
	FMantleVehicleBoatDesc Boat;
	/** A trailer's coupler, legs and cargo (MovementType Trailer). */
	FMantleVehicleTrailerDesc Trailer;
	/** A towing vehicle's hitch (the hitch block, #446): wheeled vehicles only. */
	bool bHitch = false;
	FMantleVehicleHitchDesc Hitch;
	FMantleVehicleTrackedDesc Tracked;

	/** The seats' kinds (seat.kind and passengerSeat.kind). */
	EMantleVehicleSeatKind SeatKind = EMantleVehicleSeatKind::Car;
	EMantleVehicleSeatKind PassengerSeatKind = EMantleVehicleSeatKind::Car;
	/** How far to the side an exiting driver is put, cm (seat.exitSideDistance); unset, the client's car rule. */
	bool bSeatExitSideDistance = false;
	double SeatExitSideDistance = 0.0;
	/** The driver's motorcycle rider fit (seat.rider); needs SeatKind Motorcycle. */
	bool bRider = false;
	FMantleVehicleRiderDesc Rider;

	TArray<FMantleVehicleBoxDesc> Collision;

	/** The uploaded material each body section is drawn with, by the section's material name. */
	TMap<FString, FString> Materials;

	/**
	 * The paint (the document's paint): the body sections, and the parts' PaintSlots, drawn with
	 * Mantle's car paint instead of their material, and its finish. bPaint: the document has paint (it paints a body
	 * section, a part's slot or both); without it the vehicle draws every section as authored.
	 */
	bool bPaint = false;
	TArray<FString> PaintSections;
	/** Linear RGB. */
	FLinearColor PaintColor = FLinearColor(0.02f, 0.09f, 0.3f);
	double PaintMetallic = 0.5;
	double PaintRoughness = 0.4;
	double FlakeDensity = 0.5;
	/** cm. */
	double FlakeSize = 0.06;
	FLinearColor FlakeTint = FLinearColor::White;
	double ClearCoat = 1.0;
	double ClearCoatRoughness = 0.05;
	/** The pearlescent color (linear RGB) and how strongly it shows; bPaintPearl: the document gives one. */
	bool bPaintPearl = false;
	FLinearColor PaintPearlColor = FLinearColor::White;
	double PaintPearlStrength = 0.6;
	/** The paint's other layers (secondary, wheels, interior, dashboard), each once; empty when it has none. */
	TArray<FMantleVehiclePaintLayerDesc> PaintLayers;

	/** The liveries: uploaded texture ids, picked by index; empty when it has none. Needs paint. */
	TArray<FString> Liveries;
	/** What a menu calls each livery, by the same index as Liveries: empty (no names) or one per livery, each at most 40 characters; an entry may be empty. */
	TArray<FString> LiveryNames;
	/**
	 * Which liveries light up with a light, by the same index as Liveries: empty (none glows) or one per livery. An entry with an empty Light
	 * does not glow; else Light is the lights block's kind (head, rear, reverse, left, right) and Strength the cook's resolved 0..100.
	 */
	TArray<FMantleVehicleLiveryGlowDesc> LiveryGlows;
	/** The body's UV set the liveries are laid out on: always 0, the one UV set a vehicle body carries. */
	int32 LiveryUV = 0;
	/** The livery a spawned car wears, an index into Liveries; INDEX_NONE for none. */
	int32 DefaultLivery = INDEX_NONE;

	/** The suspension linkage, applied in this order after the wheel bones are posed; empty when it has none. */
	TArray<FMantleVehicleLinkageRule> Linkage;

	/** The attached parts: static meshes riding the body's bones; empty when it has none. */
	TArray<FMantleVehiclePartDesc> Parts;

	/**
	 * The lights (the document's lights block): the body sections that glow as each kind of light, and the headlight beams.
	 * bLights: the document has the block; without it the car has no lights.
	 */
	bool bLights = false;
	TArray<FString> LightHead;
	TArray<FString> LightRear;
	TArray<FString> LightReverse;
	TArray<FString> LightLeft;
	TArray<FString> LightRight;
	TArray<FMantleVehicleLightBeamDesc> LightBeams;

	bool HasPaint() const { return bPaint || PaintSections.Num() > 0; }

	/** Whether any part has a painted slot. */
	bool HasPartPaint() const
	{
		return Parts.ContainsByPredicate([](const FMantleVehiclePartDesc& Part) { return Part.PaintSlots.Num() > 0 || Part.LayerSlots.Num() > 0; });
	}

	/** Every uploaded material the vehicle draws with, its body's sections' and then its parts', each once. */
	TArray<FString> MaterialIds() const;

	/** Every uploaded mesh its parts draw, each once, in the parts' order. */
	TArray<FString> PartMeshIds() const;

	bool HasHorn() const { return !HornSound.IsEmpty(); }

	/** Every uploaded sound it plays (its horn's), each once. */
	TArray<FString> SoundIds() const;
};

/** MVH1 read: the resolved document and the body (MSK1 role 4). Holds no UObjects: any thread. */
struct FMantleVehicleAsset
{
	FMantleVehicleDesc Desc;
	FMantleSkinnedMesh Body;

	/** Each wheel's bone position in the body's reference pose, component space, cm, in Desc.Wheels order. */
	TArray<FVector> WheelPositions;

	/** The body's root bone in its reference pose, component space. */
	FTransform RootBoneTransform = FTransform::Identity;

	/**
	 * A car split into a body and attached parts: the parts' triangles at their rest pose, component space, cm (MVH1 version 2's collision section),
	 * to add to the body's own for characters, cameras and weapon traces. Empty for a car whose surface is all in its body.
	 */
	TArray<FVector3f> CollisionPositions;
	TArray<uint32> CollisionIndices;
};

/**
 * limits.json placeAssets.vehicle as this build reads it. The cook enforces the same numbers on
 * every upload; the client checks them again because MVH1 arrives over the network.
 */
struct MANTLERUNTIME_API FMantleVehicleLimits
{
	static constexpr int32 MinWheels = 2;
	static constexpr int32 MaxWheels = 8;
	static constexpr int32 MaxTorqueCurvePoints = 16;
	/** placeAssets.vehicle.maxLightBeams: real lights on every machine. A car published before the limit keeps its first ones. */
	static constexpr int32 MaxLightBeams = 8;
	static constexpr int32 MaxGears = 8;
	static constexpr int32 MaxCollisionBoxes = 8;
	/** placeAssets.vehicle.body.maxSections: one material per section at most. */
	static constexpr int32 MaxSections = 64;
	static constexpr int32 MaxBones = 128;
	/** placeAssets.vehicle.body.maxTriangles and maxInfluencesPerVertex. */
	static constexpr int32 MaxTriangles = 200000;
	static constexpr int32 MaxInfluences = 4;
	/** placeAssets.vehicle.wheelMinVertices: vertices weighted to a wheel bone alone that a measurement needs. */
	static constexpr int32 WheelMinVertices = 8;
	/** placeAssets.livery.maxLiveries: textures a vehicle's liveries list may hold. */
	static constexpr int32 MaxLiveries = 8;
	/** placeAssets.vehicle.maxLinkageRules: rules a vehicle's linkage may hold. */
	static constexpr int32 MaxLinkageRules = 64;
	/** placeAssets.vehicle.maxParts: attached parts a vehicle may carry. */
	static constexpr int32 MaxParts = 16;
	/** placeAssets.staticMesh.maxSections: the materials a part may list, one per slot of its mesh. */
	static constexpr int32 MaxPartMaterials = 64;
	/** How far from 1 a part's rotation quaternion's length may be, and how near 0 its scale on an axis (the cook's partRules). */
	static constexpr double PartRotationTolerance = 0.01;
	static constexpr double PartMinScale = 0.001;
	/** How short a hinge's axis may be (the cook's carRules): shorter, it has no direction to turn about. */
	static constexpr double HingeMinAxis = 0.01;
	/** placeAssets.vehicle.maxSeatExits: the standing spots a seat's exits may list. */
	static constexpr int32 MaxSeatExits = 4;
	/** placeAssets.vehicle.contactReach: how far, cm, a pelvis, hand or foot target in the body's space may be from its seat's location. */
	static constexpr double ContactReach = 150.0;
	/** placeAssets.vehicle.wheelHandTolerance: how far, cm, a hand holding the steering wheel may be from its rim. */
	static constexpr double WheelHandTolerance = 5.0;
	/** placeAssets.vehicle maxAerofoils, maxThrusters, maxSpinBones (a flight or helicopter block), maxRotors and minHoverPads to maxHoverPads. */
	static constexpr int32 MaxAerofoils = 8;
	static constexpr int32 MaxThrusters = 4;
	static constexpr int32 MaxSpinBones = 8;
	static constexpr int32 MaxRotors = 4;
	static constexpr int32 MinHoverPads = 3;
	static constexpr int32 MaxHoverPads = 8;
	/** placeAssets.vehicle.maxSteeringCurvePoints: the points of steering.speedCurve. */
	static constexpr int32 MaxSteeringCurvePoints = 8;
	/**
	 * A tracked vehicle's wheels (its road wheels): placeAssets.vehicle.maxTrackedWheels in all (MaxWheels stays every other type's), and
	 * minTrackRoadWheelsPerSide to maxTrackRoadWheelsPerSide on each side; maxTrackRollers caps tracked.rollers.
	 */
	static constexpr int32 MaxTrackedWheels = 20;
	static constexpr int32 MinTrackRoadWheelsPerSide = 3;
	static constexpr int32 MaxTrackRoadWheelsPerSide = 10;
	static constexpr int32 MaxTrackRollers = 8;
	/** How far, cm, a road wheel's bone must be off the centerline (|rest Y|) for its track to be told: nearer, it is on neither. */
	static constexpr double TrackSideMinOffset = 1.0;
	/**
	 * A tracked vehicle turns on the spot only while its contact length over its gauge, times its lateral share, stays under this (the cook's and
	 * validate.py's steerability rule): past it the tracks' sideways resistance is more than their grip can twist round.
	 */
	static constexpr double TrackedMaxTurnRatio = 2.0;
	/** How short a thrust direction, a spin axis or a rotor axis may be (the cook's movementRules): shorter, it points nowhere. */
	static constexpr double DirectionMinLength = 0.01;

	/**
	 * placeAssets.vehicle.ranges[Path]: Path is limits.json's key, such as "engine/maxRPM" (a star stands
	 * for any array item). False when this build has no such range.
	 */
	static bool GetRange(const FString& Path, double& OutMin, double& OutMax);

	/** Every path this build has a range for. */
	static TArray<FString> GetRangePaths();
};

/**
 * Reads MVH1, a creator vehicle the cook wrote (backend/internal/cook/vehicle_format.go): "MVH1", version 1 or 2,
 * the resolved document (length-prefixed UTF-8 JSON), then the body as MSK1 role 4 on skeleton
 * "vehicle" (length-prefixed). Version 2 has one section more, the attached parts' collision triangles
 * (length-prefixed: uint32 vertexCount, uint32 indexCount, float32 x3 per vertex, uint32 per index). Nothing else may follow.
 *
 * Strict, like every cooked-format reader: these bytes came from a stranger. The document must hold
 * exactly the schema's keys with every value the cook resolves (each wheel's radius and width, the seat,
 * the collision boxes, the shift points; with paint, its every finish value; with liveries, liveryUV; with
 * linkage, each rule's weight and a copy's parts; with parts, each one's location, rotation and scale; with a
 * steering wheel, its rotation; with a door, the hood or a trunk lid, its scale; with a trunk, the hood or a rear door, its yaw; with a contact point, its
 * rotation; with an exit, its yaw), numbers finite and within FMantleVehicleLimits' ranges, a seat's contact points held
 * to its reach and a hand on the steering wheel to its rim (the cook's contactRules); the body must read
 * (FMantleSkinnedMeshReader) as a vehicle body with every wheel bone in it, none of them the root, every bone a linkage
 * rule names, none it moves the root, a wheel bone or a bone a wheel hangs from, every bone a part rides, every bone the
 * car clips turn (the steering wheel's, the doors', the trunk lid's, the hood's), none of them the root, a wheel bone or a bone a
 * wheel hangs from, every bone a contact point is on, and every bone a movement block or the rider names
 * (ResolveMovementBones), and a tracked vehicle's wheels laid out as two tracks it can turn on (CheckTrackedLayout). A document with a movement type has its block and no other; a block's optional
 * numbers read as the contract's defaults when left out, and a key the reader does not know is refused. A refusal is false
 * with the reason. No UObjects: any thread.
 */
class MANTLERUNTIME_API FMantleVehicleAssetReader
{
public:
	/** The newest MVH1 version this build reads (the worker writes 2 when a car has collision triangles of parts, else 1). Must match VehicleVersion in the worker. */
	static constexpr uint32 SupportedVersion = 2;

	/** The document's size cap (MaxVehicleDocumentBytes in the worker). */
	static constexpr int32 MaxDocumentBytes = 64 * 1024;

	/**
	 * Parses a resolved vehicle document. A key with a default (a block's optional numbers) may be left out and reads as the contract's default, so the
	 * cook's resolved form and the editor's own composed one both read; a grip that names no bone is left NAME_None for ResolveMovementBones.
	 */
	static bool ParseDocument(TConstArrayView<uint8> Json, FMantleVehicleDesc& Out, FString& OutError);

	/**
	 * Checks the bones the movement blocks and the rider name against the body's (the cook's resolveMovement) and names them as the body
	 * does: a bone the body lacks is refused; a posed bone (an aerofoil's, a spin bone, a track's roller) is not the root, a wheel's bone or one a wheel hangs from; a
	 * fork is neither the root nor a wheel's bone; a grip that names no bone is on the root (a handlebar: the fork). Read does this; so does the
	 * chassis builder for the body it makes.
	 */
	static bool ResolveMovementBones(FMantleVehicleDesc& Desc, TConstArrayView<FMantleSkinnedMeshBone> Bones, FString& OutError);

	/**
	 * A tracked vehicle's layout, which needs where its wheels are (WheelPositions, in Desc.Wheels order: the bones' rest positions in the body's
	 * component space, cm), so ParseDocument cannot check it: each road wheel is on the left (Y below 0) or the right (Y above 0) track, never within
	 * TrackSideMinOffset of Y 0 (its side could not be told);
	 * each side has MinTrackRoadWheelsPerSide to MaxTrackRoadWheelsPerSide; and it can turn on the spot: with B the gauge (the left wheels' mean |Y| plus
	 * the right's) and l the contact length (the wheels' longest X less their shortest, plus their mean radius), l / B x tracked.lateralShare is under
	 * TrackedMaxTurnRatio (the cook's and validate.py's rule). True for every other type. Read does this; so does the chassis builder for the body it makes.
	 */
	static bool CheckTrackedLayout(const FMantleVehicleDesc& Desc, TConstArrayView<FVector> WheelPositions, FString& OutError);

	/** Reads a whole MVH1 file. */
	static bool Read(TConstArrayView<uint8> Data, FMantleVehicleAsset& Out, FString& OutError);
};

/**
 * The surface of a vehicle's body as the exact shape characters collide with ("what you see is what you stand on"), in the
 * body's reference pose and component space, cm. The wheels are left out: a wheel moves, spins and steers, and the car's physics
 * owns where it is. Plain arrays, no engine collision types; the game module turns them into a query-only collision component.
 */
struct MANTLERUNTIME_API FMantleVehicleBodyCollision
{
	/** Only the vertices a kept triangle uses. */
	TArray<FVector3f> Positions;

	/** Triangle list of indices into Positions. */
	TArray<int32> Indices;

	int32 NumTriangles() const { return Indices.Num() / 3; }

	/**
	 * Body's LOD0 triangles that are not the wheels': a triangle is dropped when any of its vertices has a wheel bone (one named in
	 * WheelBones) as its heaviest influence (the cook's rule for what is the chassis), and a triangle with no area is dropped too.
	 * Null when the body has no LOD or skin data to tell by, or nothing is left.
	 */
	static TSharedPtr<const FMantleVehicleBodyCollision> FromBody(const FMantleSkinnedMesh& Body, TConstArrayView<FName> WheelBones);

	/**
	 * Body's shape with the triangles of a car's attached parts added (FMantleVehicleAsset::CollisionPositions and CollisionIndices, already at
	 * their rest pose in the body's component space), as one shape for characters, cameras and weapon traces: a car that was split into a body and
	 * parts (a model with more materials than a body may draw) has most of its surface in its parts. Body may be null (a car whose body is all
	 * wheels or whose triangles all went to parts). The reader has checked the arrays (whole triangles, indices in range, finite); the cook dropped
	 * the triangles with no area. Null when nothing is left. Pure arithmetic over the arrays, so the same on a server and a client: built once for a
	 * vehicle type, with the body's cook shared by its cars.
	 */
	static TSharedPtr<const FMantleVehicleBodyCollision> WithParts(const TSharedPtr<const FMantleVehicleBodyCollision>& Body, TConstArrayView<FVector3f> PartPositions,
		TConstArrayView<uint32> PartIndices);
};

/**
 * A creator vehicle built for this process: its body as a transient USkeletalMesh on a transient
 * USkeleton made from the body's own bone table, with the document. FMantlePlaceAssets builds one per
 * uploaded vehicle id a place uses (on the game thread, after the MVH1 read); MantleGameplay turns it into
 * the vehicle definition AMantleVehicle builds from. No gameplay types here: MantleCore stays free of them.
 */
UCLASS(Transient)
class MANTLERUNTIME_API UMantleBuiltVehicle : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<USkeletalMesh> Mesh;

	UPROPERTY()
	TObjectPtr<USkeleton> Skeleton;

	FMantleVehicleDesc Desc;

	/** Each wheel's reference-pose bone position, component space, in Desc.Wheels order. */
	TArray<FVector> WheelPositions;

	/** The root bone's reference pose in component space (the chassis boxes are authored in component space). */
	FTransform RootBoneTransform = FTransform::Identity;

	/** The body's triangles off the wheels, for the exact character collision; null when there are none. */
	TSharedPtr<const FMantleVehicleBodyCollision> BodyCollision;

	/**
	 * Builds from a read MVH1: the skeleton from the body's bone table and reference pose, the mesh on it
	 * (every LOD the body carries, switched at limits.json lods.screenSizes; material slots named after the body's
	 * sections, shared by every LOD). Game thread. Null, with the reason in
	 * OutError, when the body will not build.
	 */
	static UMantleBuiltVehicle* Build(const FMantleVehicleAsset& Asset, UObject* Outer, FString* OutError = nullptr);
};
