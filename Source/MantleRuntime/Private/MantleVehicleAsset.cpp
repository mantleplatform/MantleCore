// Copyright Joshua Eger. All Rights Reserved.
#include "MantleVehicleAsset.h"

#include "Animation/Skeleton.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "MantleAssetLibrary.h"
#include "MantleCookedCursor.h"
#include "MantleRuntime.h"
#include "MantleRuntimeSkeletalMeshBuilder.h"
#include "MantleSkinnedMeshReader.h"
#include "ReferenceSkeleton.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleVehicleAssetPrivate
{
	/** A string's length in code points, as the cook and the schema count it (FString::Len counts UTF-16 units, so an emoji is two). */
	int32 CountCodePoints(const FString& Text)
	{
		int32 Count = 0;
		for (const TCHAR Unit : Text)
		{
			// A low surrogate (0xDC00 to 0xDFFF) is the second half of a pair; the pair is one code point.
			Count += (Unit >= 0xDC00 && Unit <= 0xDFFF) ? 0 : 1;
		}
		return Count;
	}

	struct FVehicleRange
	{
		const TCHAR* Path;
		double Min;
		double Max;
	};

	/** limits.json placeAssets.vehicle.ranges, key for key. */
	const FVehicleRange GVehicleRanges[] = {
		// #448: room for a main battle tank (the tank preset is 55 t), which the old 20 t could not say.
		{ TEXT("mass"), 50.0, 80000.0 },
		{ TEXT("maxSpeed"), 100.0, 12000.0 },
		{ TEXT("centerOfMass/*"), -1000.0, 1000.0 },
		{ TEXT("dragCoefficient"), 0.0, 2.0 },
		{ TEXT("frontalArea"), 0.0, 20.0 },
		{ TEXT("engine/maxTorque"), 10.0, 5000.0 },
		{ TEXT("engine/maxRPM"), 1000.0, 20000.0 },
		{ TEXT("engine/idleRPM"), 300.0, 5000.0 },
		{ TEXT("engine/torqueCurve/*/0"), 0.0, 20000.0 },
		{ TEXT("engine/torqueCurve/*/1"), 0.0, 1.0 },
		{ TEXT("engine/engineBraking"), 0.0, 5.0 },
		{ TEXT("engine/peakPower"), 10.0, 1500.0 },
		{ TEXT("engine/regenBraking"), 0.0, 0.3 },
		{ TEXT("engine/batteryCapacity"), 1.0, 200.0 },
		{ TEXT("engine/maxBoost"), 0.0, 40.0 },
		{ TEXT("engine/spoolRPM"), 500.0, 20000.0 },
		{ TEXT("engine/spoolTime"), 0.1, 3.0 },
		{ TEXT("engine/displacement"), 50.0, 2500.0 },
		{ TEXT("transmission/gearRatios/*"), 0.1, 10.0 },
		{ TEXT("transmission/reverseRatio"), 0.1, 10.0 },
		{ TEXT("transmission/finalDrive"), 0.1, 10.0 },
		{ TEXT("transmission/changeUpRPM"), 500.0, 20000.0 },
		{ TEXT("transmission/changeDownRPM"), 300.0, 20000.0 },
		{ TEXT("transmission/shiftTime"), 0.05, 2.0 },
		{ TEXT("transmission/cvt/lowRatio"), 1.5, 6.0 },
		{ TEXT("transmission/cvt/highRatio"), 0.3, 1.5 },
		{ TEXT("transmission/cvt/shiftRPM"), 1000.0, 20000.0 },
		{ TEXT("transmission/lowRange"), 1.1, 6.0 },
		{ TEXT("transmission/differentials/front/biasRatio"), 1.5, 10.0 },
		{ TEXT("transmission/differentials/rear/biasRatio"), 1.5, 10.0 },
		{ TEXT("suspension/maxRaise"), 0.0, 50.0 },
		{ TEXT("suspension/maxDrop"), 0.0, 50.0 },
		{ TEXT("suspension/springRate"), 1.0, 5000.0 },
		{ TEXT("suspension/springPreload"), 0.0, 5000.0 },
		{ TEXT("suspension/damping"), 0.0, 5.0 },
		{ TEXT("steering/maxAngle"), 5.0, 70.0 },
		{ TEXT("steering/speedCurve/*/0"), 0.0, 200.0 },
		{ TEXT("steering/speedCurve/*/1"), 0.1, 1.0 },
		{ TEXT("brakes/brakeTorque"), 0.0, 20000.0 },
		{ TEXT("brakes/handbrakeTorque"), 0.0, 20000.0 },
		{ TEXT("brakes/frontShare"), 0.0, 1.0 },
		{ TEXT("tires/friction"), 0.1, 5.0 },
		{ TEXT("tires/rearFriction"), 0.1, 10.0 },
		{ TEXT("tires/rollingResistance"), 0.002, 0.05 },
		{ TEXT("wheels/*/radius"), 5.0, 150.0 },
		{ TEXT("wheels/*/width"), 2.0, 100.0 },
		{ TEXT("wheels/*/rimRadius"), 2.0, 150.0 },
		{ TEXT("seat/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/weaponArc/yawMin"), -180.0, 180.0 },
		{ TEXT("seat/weaponArc/yawMax"), -180.0, 180.0 },
		{ TEXT("seat/weaponArc/pitchMin"), -90.0, 90.0 },
		{ TEXT("seat/weaponArc/pitchMax"), -90.0, 90.0 },
		// The seat's steering wheel.
		{ TEXT("seat/steeringWheel/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/steeringWheel/rotation/*"), -180.0, 180.0 },
		{ TEXT("seat/steeringWheel/radius"), 10.0, 30.0 },
		// The doors, the passenger seat, the trunk, the hood and the rear doors.
		{ TEXT("seat/door/pivot/*"), -1000.0, 1000.0 },
		{ TEXT("seat/door/axis/*"), -1.0, 1.0 },
		{ TEXT("seat/door/scale"), -2.0, 2.0 },
		{ TEXT("passengerSeat/location/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/weaponArc/yawMin"), -180.0, 180.0 },
		{ TEXT("passengerSeat/weaponArc/yawMax"), -180.0, 180.0 },
		{ TEXT("passengerSeat/weaponArc/pitchMin"), -90.0, 90.0 },
		{ TEXT("passengerSeat/weaponArc/pitchMax"), -90.0, 90.0 },
		{ TEXT("passengerSeat/door/pivot/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/door/axis/*"), -1.0, 1.0 },
		{ TEXT("passengerSeat/door/scale"), -2.0, 2.0 },
		{ TEXT("trunk/lid/pivot/*"), -1000.0, 1000.0 },
		{ TEXT("trunk/lid/axis/*"), -1.0, 1.0 },
		{ TEXT("trunk/lid/scale"), -2.0, 2.0 },
		{ TEXT("trunk/stand/*"), -1000.0, 1000.0 },
		{ TEXT("trunk/yaw"), -180.0, 180.0 },
		{ TEXT("hood/lid/pivot/*"), -1000.0, 1000.0 },
		{ TEXT("hood/lid/axis/*"), -1.0, 1.0 },
		{ TEXT("hood/lid/scale"), -2.0, 2.0 },
		{ TEXT("hood/stand/*"), -1000.0, 1000.0 },
		{ TEXT("hood/yaw"), -180.0, 180.0 },
		{ TEXT("rearLeftDoor/door/pivot/*"), -1000.0, 1000.0 },
		{ TEXT("rearLeftDoor/door/axis/*"), -1.0, 1.0 },
		{ TEXT("rearLeftDoor/door/scale"), -2.0, 2.0 },
		{ TEXT("rearLeftDoor/stand/*"), -1000.0, 1000.0 },
		{ TEXT("rearLeftDoor/yaw"), -180.0, 180.0 },
		{ TEXT("rearRightDoor/door/pivot/*"), -1000.0, 1000.0 },
		{ TEXT("rearRightDoor/door/axis/*"), -1.0, 1.0 },
		{ TEXT("rearRightDoor/door/scale"), -2.0, 2.0 },
		{ TEXT("rearRightDoor/stand/*"), -1000.0, 1000.0 },
		{ TEXT("rearRightDoor/yaw"), -180.0, 180.0 },
		// The seats' contact points.
		{ TEXT("seat/pelvis/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/pelvis/rotation/*"), -180.0, 180.0 },
		{ TEXT("seat/hands/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/hands/left/rotation/*"), -180.0, 180.0 },
		{ TEXT("seat/hands/right/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/hands/right/rotation/*"), -180.0, 180.0 },
		{ TEXT("seat/feet/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/feet/left/rotation/*"), -180.0, 180.0 },
		{ TEXT("seat/feet/right/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/feet/right/rotation/*"), -180.0, 180.0 },
		{ TEXT("seat/exits/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/exits/*/yaw"), -180.0, 180.0 },
		{ TEXT("passengerSeat/pelvis/location/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/pelvis/rotation/*"), -180.0, 180.0 },
		{ TEXT("passengerSeat/hands/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/hands/left/rotation/*"), -180.0, 180.0 },
		{ TEXT("passengerSeat/hands/right/location/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/hands/right/rotation/*"), -180.0, 180.0 },
		{ TEXT("passengerSeat/feet/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/feet/left/rotation/*"), -180.0, 180.0 },
		{ TEXT("passengerSeat/feet/right/location/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/feet/right/rotation/*"), -180.0, 180.0 },
		{ TEXT("passengerSeat/exits/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("passengerSeat/exits/*/yaw"), -180.0, 180.0 },
		{ TEXT("camera/armLength"), 100.0, 3000.0 },
		{ TEXT("camera/height"), 0.0, 1000.0 },
		{ TEXT("collision/*/center/*"), -1000.0, 1000.0 },
		{ TEXT("collision/*/extent/*"), 1.0, 1000.0 },
		// (f) paint and liveries.
		{ TEXT("paint/color/*"), 0.0, 1.0 },
		{ TEXT("paint/metallic"), 0.0, 1.0 },
		{ TEXT("paint/roughness"), 0.0, 1.0 },
		{ TEXT("paint/flakeDensity"), 0.0, 1.0 },
		{ TEXT("paint/flakeSize"), 0.01, 1.0 },
		{ TEXT("paint/flakeTint/*"), 0.0, 1.0 },
		{ TEXT("paint/clearCoat"), 0.0, 1.0 },
		{ TEXT("paint/clearCoatRoughness"), 0.0, 1.0 },
		{ TEXT("paint/pearl/color/*"), 0.0, 1.0 },
		{ TEXT("paint/pearl/strength"), 0.0, 1.0 },
		{ TEXT("paint/layers/*/color/*"), 0.0, 1.0 },
		// Vehicle lights.
		{ TEXT("lights/beams/*/position/*"), -1000.0, 1000.0 },
		{ TEXT("lights/beams/*/direction/*"), -1.0, 1.0 },
		{ TEXT("liveryUV"), 0.0, 0.0 },
		{ TEXT("defaultLivery"), 0.0, 7.0 },
		{ TEXT("liveryGlow/*/strength"), 0.0, 100.0 },
		// (b) suspension linkage.
		{ TEXT("linkage/*/weight"), 0.0, 1.0 },
		// Item 2 attached parts.
		{ TEXT("parts/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("parts/*/rotation/*"), -1.0, 1.0 },
		{ TEXT("parts/*/scale/*"), -100.0, 100.0 },
		{ TEXT("parts/*/paintSlots/*"), 0.0, 63.0 },
		{ TEXT("parts/*/layerSlots/*/slots/*"), 0.0, 63.0 },
		// Seat kinds, the rider's fit and the chase camera's boom.
		{ TEXT("seat/exitSideDistance"), 0.0, 1000.0 },
		{ TEXT("seat/rider/handlebar/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/rider/handlebar/right/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/rider/footPegs/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/rider/footPegs/right/location/*"), -1000.0, 1000.0 },
		{ TEXT("seat/rider/pelvisOffset/*"), -100.0, 100.0 },
		{ TEXT("seat/rider/stopPelvisShift/*"), -100.0, 100.0 },
		// #447: a bicycle's rider (the crank the feet pedal round, the pelvis standing to sprint) and its pedal block.
		{ TEXT("seat/rider/sprintPelvisShift/*"), -100.0, 100.0 },
		{ TEXT("seat/rider/crank/center/*"), -1000.0, 1000.0 },
		{ TEXT("seat/rider/crank/length"), 5.0, 30.0 },
		{ TEXT("pedal/riderPower"), 50.0, 600.0 },
		{ TEXT("pedal/sprintPower"), 100.0, 2500.0 },
		{ TEXT("pedal/sprintReserve"), 0.0, 60.0 },
		{ TEXT("pedal/maxCadence"), 60.0, 300.0 },
		{ TEXT("pedal/cadence"), 40.0, 150.0 },
		{ TEXT("seat/rider/kneeSplayDegrees"), -30.0, 45.0 },
		{ TEXT("seat/rider/rearTireFriction"), 0.1, 20.0 },
		{ TEXT("seat/rider/rearBrakeTorque"), 0.0, 20000.0 },
		{ TEXT("seat/rider/rotationControl/torqueRotationDamping"), 0.0, 100.0 },
		{ TEXT("seat/rider/rotationControl/rollControlScaling"), 0.0, 10.0 },
		{ TEXT("seat/rider/rotationControl/rollMaxAngle"), 0.0, 90.0 },
		{ TEXT("seat/rider/rotationControl/pitchControlScaling"), 0.0, 10.0 },
		{ TEXT("seat/rider/rotationControl/pitchMaxAngle"), 0.0, 90.0 },
		{ TEXT("seat/rider/rotationControl/rotationStiffness"), 0.0, 1000.0 },
		{ TEXT("seat/rider/rotationControl/rotationDamping"), 0.0, 1000.0 },
		{ TEXT("seat/rider/rotationControl/maxAccel"), 0.0, 1000.0 },
		{ TEXT("seat/rider/rotationControl/autoCenterRollStrength"), 0.0, 10.0 },
		{ TEXT("seat/rider/rotationControl/autoCenterPitchStrength"), 0.0, 10.0 },
		{ TEXT("seat/rider/rotationControl/autoCenterYawStrength"), 0.0, 10.0 },
		{ TEXT("camera/boomLocation/*"), -1000.0, 1000.0 },
		// A plane's flight block.
		{ TEXT("flight/airSpeedLimit"), 500.0, 60000.0 },
		{ TEXT("flight/cruiseThrottle"), 0.0, 1.0 },
		{ TEXT("flight/pitchAuthority"), 0.0, 1.0 },
		{ TEXT("flight/throttleLeverRate"), 0.05, 20.0 },
		{ TEXT("flight/linearDamping"), 0.0, 5.0 },
		{ TEXT("flight/angularDamping"), 0.0, 5.0 },
		{ TEXT("flight/aerofoils/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("flight/aerofoils/*/area"), 0.01, 500.0 },
		{ TEXT("flight/aerofoils/*/camber"), -30.0, 30.0 },
		{ TEXT("flight/aerofoils/*/maxControlAngle"), 0.0, 60.0 },
		{ TEXT("flight/aerofoils/*/stallAngle"), 5.0, 30.0 },
		{ TEXT("flight/aerofoils/*/maxLift"), 0.3, 3.0 },
		{ TEXT("flight/aerofoils/*/aspectRatio"), 0.5, 30.0 },
		{ TEXT("flight/thrusters/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("flight/thrusters/*/direction/*"), -1.0, 1.0 },
		{ TEXT("flight/thrusters/*/maxThrust"), 0.0, 2000000.0 },
		{ TEXT("flight/thrusters/*/power"), 1.0, 20000.0 },
		{ TEXT("flight/thrusters/*/afterburnerThrust"), 0.0, 2000000.0 },
		{ TEXT("flight/spoolTime"), 0.0, 20.0 },
		{ TEXT("flight/spinBones/*/axis/*"), -1.0, 1.0 },
		{ TEXT("flight/spinBones/*/rpm"), -10000.0, 10000.0 },
		{ TEXT("flight/pilotGrips/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("flight/pilotGrips/right/location/*"), -1000.0, 1000.0 },
		// A helicopter's block.
		{ TEXT("helicopter/airSpeedLimit"), 500.0, 60000.0 },
		{ TEXT("helicopter/hoverCollective"), 0.05, 1.0 },
		{ TEXT("helicopter/throttleLeverRate"), 0.05, 20.0 },
		{ TEXT("helicopter/linearDamping"), 0.0, 5.0 },
		{ TEXT("helicopter/angularDamping"), 0.0, 5.0 },
		{ TEXT("helicopter/rotors/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("helicopter/rotors/*/axis/*"), -1.0, 1.0 },
		{ TEXT("helicopter/rotors/*/maxThrust"), 0.0, 2000000.0 },
		{ TEXT("helicopter/rotors/*/diameter"), 50.0, 4000.0 },
		{ TEXT("helicopter/rotors/*/pitchAcceleration"), 0.0, 20.0 },
		{ TEXT("helicopter/rotors/*/rollAcceleration"), 0.0, 20.0 },
		{ TEXT("helicopter/rotors/*/yawAcceleration"), 0.0, 20.0 },
		{ TEXT("helicopter/rotors/*/stabilityStiffness"), 0.0, 50.0 },
		{ TEXT("helicopter/rotors/*/stabilityDamping"), 0.0, 50.0 },
		{ TEXT("helicopter/rotors/*/stabilityMaxAcceleration"), 0.0, 50.0 },
		{ TEXT("helicopter/spinBones/*/axis/*"), -1.0, 1.0 },
		{ TEXT("helicopter/spinBones/*/rpm"), -10000.0, 10000.0 },
		{ TEXT("helicopter/pilotGrips/left/location/*"), -1000.0, 1000.0 },
		{ TEXT("helicopter/pilotGrips/right/location/*"), -1000.0, 1000.0 },
		{ TEXT("helicopter/aerofoils/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("helicopter/aerofoils/*/area"), 0.01, 500.0 },
		{ TEXT("helicopter/aerofoils/*/camber"), -30.0, 30.0 },
		{ TEXT("helicopter/aerofoils/*/maxControlAngle"), 0.0, 60.0 },
		{ TEXT("helicopter/aerofoils/*/stallAngle"), 5.0, 30.0 },
		{ TEXT("helicopter/aerofoils/*/maxLift"), 0.3, 3.0 },
		{ TEXT("helicopter/aerofoils/*/aspectRatio"), 0.5, 30.0 },
		// A hovercraft's block.
		{ TEXT("hover/pads/*/location/*"), -1000.0, 1000.0 },
		{ TEXT("hover/pads/*/maxRaise"), 0.0, 100.0 },
		{ TEXT("hover/pads/*/maxDrop"), 0.0, 200.0 },
		{ TEXT("hover/pads/*/springRate"), 0.0, 1000.0 },
		{ TEXT("hover/pads/*/springDamping"), 0.0, 1.0 },
		{ TEXT("hover/thruster/location/*"), -1000.0, 1000.0 },
		{ TEXT("hover/thruster/direction/*"), -1.0, 1.0 },
		{ TEXT("hover/thruster/maxThrust"), 0.0, 500000.0 },
		{ TEXT("hover/thruster/reverseShare"), 0.0, 1.0 },
		{ TEXT("hover/thruster/vectorAngle"), 0.0, 45.0 },
		{ TEXT("hover/thruster/topSpeed"), 0.0, 12000.0 },
		{ TEXT("hover/thruster/brakeFade"), 1.0, 1000.0 },
		{ TEXT("hover/rudder/location/*"), -1000.0, 1000.0 },
		{ TEXT("hover/rudder/area"), 0.01, 50.0 },
		{ TEXT("hover/rudder/camber"), -30.0, 30.0 },
		{ TEXT("hover/rudder/maxControlAngle"), 0.0, 60.0 },
		{ TEXT("hover/rudder/stallAngle"), 1.0, 90.0 },
		{ TEXT("hover/damping/lateralPerSecond"), 0.0, 50.0 },
		{ TEXT("hover/damping/maxLateralAccel"), 0.0, 5000.0 },
		{ TEXT("hover/damping/yawPerSecond"), 0.0, 50.0 },
		{ TEXT("hover/damping/maxYawAccel"), 0.0, 5000.0 },
		{ TEXT("hover/damping/skirtBrakePerSecond"), 0.0, 50.0 },
		{ TEXT("hover/damping/maxSkirtBrakeAccel"), 0.0, 5000.0 },
		{ TEXT("hover/angularDamping"), 0.0, 5.0 },
		// A boat's block (#15).
		{ TEXT("boat/hull/location/*"), -1000.0, 1000.0 },
		{ TEXT("boat/hull/length"), 100.0, 3000.0 },
		{ TEXT("boat/hull/beam"), 50.0, 1000.0 },
		{ TEXT("boat/hull/depth"), 20.0, 300.0 },
		{ TEXT("boat/hull/deadrise"), 0.0, 30.0 },
		{ TEXT("boat/hull/points"), 3.0, 8.0 },
		{ TEXT("boat/hull/dragAlong"), 0.001, 0.1 },
		{ TEXT("boat/hull/dragAcross"), 0.1, 2.0 },
		{ TEXT("boat/hull/heaveDamping"), 0.0, 1.0 },
		{ TEXT("boat/planingSpeed"), 0.0, 4000.0 },
		{ TEXT("boat/propulsion/location/*"), -1000.0, 1000.0 },
		{ TEXT("boat/propulsion/direction/*"), -1.0, 1.0 },
		{ TEXT("boat/propulsion/maxThrust"), 0.0, 500000.0 },
		{ TEXT("boat/propulsion/reverseShare"), 0.0, 1.0 },
		{ TEXT("boat/propulsion/vectorAngle"), 0.0, 45.0 },
		{ TEXT("boat/propulsion/topSpeed"), 0.0, 6000.0 },
		{ TEXT("boat/propulsion/brakeFade"), 1.0, 1000.0 },
		{ TEXT("boat/propulsion/propWalk"), 0.0, 0.2 },
		{ TEXT("boat/rudder/location/*"), -1000.0, 1000.0 },
		{ TEXT("boat/rudder/area"), 0.001, 0.5 },
		{ TEXT("boat/rudder/maxControlAngle"), 0.0, 45.0 },
		{ TEXT("boat/rudder/stallAngle"), 1.0, 90.0 },
		{ TEXT("boat/angularDamping"), 0.0, 5.0 },
		// A trailer's block and a towing vehicle's hitch (#446). A trailer's points reach twice as far as a position (its origin is under its axles, and a 53 ft
		// trailer's kingpin is 12.5 m ahead of them).
		{ TEXT("trailer/coupler/location/*"), -2000.0, 2000.0 },
		{ TEXT("trailer/landingGear/center/*"), -2000.0, 2000.0 },
		{ TEXT("trailer/landingGear/extent/*"), 1.0, 1000.0 },
		{ TEXT("trailer/cargo/maxLoad"), 0.0, 30000.0 },
		{ TEXT("trailer/cargo/location/*"), -2000.0, 2000.0 },
		{ TEXT("hitch/location/*"), -1000.0, 1000.0 },
		// A tracked vehicle's block.
		{ TEXT("tracked/pivotTrackSpeed"), 5.0, 500.0 },
		{ TEXT("tracked/lateralShare"), 0.3, 1.5 },
		{ TEXT("tracked/trackWidth"), 5.0, 200.0 },
		{ TEXT("tracked/padPitch"), 2.0, 50.0 },
		{ TEXT("tracked/rollers/*/radius"), 2.0, 150.0 },
	};

	/** The longest wheel bone name the schema allows, in characters. */
	constexpr int32 MaxBoneNameLength = 64;

	/** The longest section name a materials key may be (the schema's propertyNames maxLength). */
	constexpr int32 MaxSectionNameLength = 256;

	/** A material a vehicle may name: an upload, or a built-in library material (ast_mat_rubber and the like). */
	bool IsVehicleMaterialId(const FString& Id);

	bool IsUploadedAssetId(const FString& Id)
	{
		if (Id.Len() != 37 || !Id.StartsWith(TEXT("ast_u"), ESearchCase::CaseSensitive))
		{
			return false;
		}
		for (int32 Index = 5; Index < Id.Len(); ++Index)
		{
			const TCHAR Character = Id[Index];
			if (!((Character >= TEXT('0') && Character <= TEXT('9')) || (Character >= TEXT('a') && Character <= TEXT('f'))))
			{
				return false;
			}
		}
		return true;
	}

	bool IsVehicleMaterialId(const FString& Id)
	{
		if (IsUploadedAssetId(Id))
		{
			return true;
		}
		const FMantleAssetEntry* Entry = FMantleAssetLibrary::Get().Find(Id);
		return Entry && Entry->Kind == EMantleAssetKind::Material;
	}

	/** Walks the resolved document; the first problem wins and names its JSON pointer. */
	class FVehicleDocParser
	{
	public:
		FString Error;

		bool Fail(const FString& Pointer, const FString& Why)
		{
			if (Error.IsEmpty())
			{
				Error = FString::Printf(TEXT("%s %s"), Pointer.IsEmpty() ? TEXT("the vehicle document") : *Pointer, *Why);
			}
			return false;
		}

		bool Ok() const { return Error.IsEmpty(); }

		/** Only the known keys, and every required one. */
		bool Keys(const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, std::initializer_list<const TCHAR*> Known,
			std::initializer_list<const TCHAR*> Required)
		{
			for (const auto& Pair : Obj->Values)
			{
				const FString Key(Pair.Key.ToView());
				bool bKnown = false;
				for (const TCHAR* Name : Known)
				{
					bKnown = bKnown || Key.Equals(Name, ESearchCase::CaseSensitive);
				}
				if (!bKnown)
				{
					return Fail(Pointer, FString::Printf(TEXT("has %s, which a vehicle document does not have"), *Key));
				}
			}
			for (const TCHAR* Name : Required)
			{
				if (!Obj->HasField(Name))
				{
					return Fail(Pointer, FString::Printf(TEXT("is missing %s (a cooked vehicle carries every value)"), Name));
				}
			}
			return true;
		}

		/** A finite number (whole when bInteger), within RangePath's range when one is given. */
		bool NumberValue(const TSharedPtr<FJsonValue>& Value, const FString& Pointer, const TCHAR* RangePath, const bool bInteger, double& Out)
		{
			if (!Value.IsValid() || Value->Type != EJson::Number)
			{
				return Fail(Pointer, TEXT("must be a number"));
			}
			const double Number = Value->AsNumber();
			if (!FMath::IsFinite(Number))
			{
				return Fail(Pointer, TEXT("must be a finite number"));
			}
			if (bInteger && Number != FMath::RoundToDouble(Number))
			{
				return Fail(Pointer, TEXT("must be a whole number"));
			}
			if (RangePath)
			{
				double Min = 0.0;
				double Max = 0.0;
				if (!FMantleVehicleLimits::GetRange(RangePath, Min, Max))
				{
					return Fail(Pointer, FString::Printf(TEXT("has no range in this build (%s)"), RangePath));
				}
				if (Number < Min || Number > Max)
				{
					return Fail(Pointer, FString::Printf(TEXT("is %g, outside [%g, %g]"), Number, Min, Max));
				}
			}
			Out = Number;
			return true;
		}

		bool Number(const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* Key, const TCHAR* RangePath, double& Out,
			const bool bInteger = false)
		{
			return NumberValue(Obj->TryGetField(Key), Pointer + TEXT("/") + Key, RangePath, bInteger, Out);
		}

		/** A number the object may leave out: Out keeps its value (the contract's default) when the key is absent. */
		bool OptNumber(const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* Key, const TCHAR* RangePath, double& Out)
		{
			return !Obj->HasField(Key) || Number(Obj, Pointer, Key, RangePath, Out);
		}

		bool Int(const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* Key, const TCHAR* RangePath, int32& Out)
		{
			double Number = 0.0;
			if (!NumberValue(Obj->TryGetField(Key), Pointer + TEXT("/") + Key, RangePath, true, Number))
			{
				return false;
			}
			Out = static_cast<int32>(Number);
			return true;
		}

		bool Bool(const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* Key, bool& Out)
		{
			const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Key);
			if (!Value.IsValid() || Value->Type != EJson::Boolean)
			{
				return Fail(Pointer + TEXT("/") + Key, TEXT("must be true or false"));
			}
			Out = Value->AsBool();
			return true;
		}

		bool Object(const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* Key, TSharedPtr<FJsonObject>& Out)
		{
			const TSharedPtr<FJsonValue> Value = Obj->TryGetField(Key);
			if (!Value.IsValid() || Value->Type != EJson::Object || !Value->AsObject().IsValid())
			{
				return Fail(Pointer + TEXT("/") + Key, TEXT("must be an object"));
			}
			Out = Value->AsObject();
			return true;
		}

		bool Array(const TSharedPtr<FJsonValue>& Value, const FString& Pointer, const int32 Min, const int32 Max,
			const TArray<TSharedPtr<FJsonValue>>*& Out)
		{
			if (!Value.IsValid() || Value->Type != EJson::Array)
			{
				return Fail(Pointer, TEXT("must be an array"));
			}
			Out = &Value->AsArray();
			if (Out->Num() < Min || Out->Num() > Max)
			{
				return Fail(Pointer, FString::Printf(TEXT("has %d entries, not %d to %d"), Out->Num(), Min, Max));
			}
			return true;
		}

		/** Three numbers, each within RangePath's range. */
		bool Vector(const TSharedPtr<FJsonValue>& Value, const FString& Pointer, const TCHAR* RangePath, FVector& Out)
		{
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			if (!Array(Value, Pointer, 3, 3, Items))
			{
				return false;
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				double Component = 0.0;
				if (!NumberValue((*Items)[Axis], FString::Printf(TEXT("%s/%d"), *Pointer, Axis), RangePath, false, Component))
				{
					return false;
				}
				Out[Axis] = Component;
			}
			return true;
		}
	};

	/** engine.sound (#258): an engine type id, any non-empty string (the cook checks it against the vehicle; a sound this client lacks plays the
	 *  vehicle type's default). Absent: None, the default. */
	void ReadEngineSound(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Engine, FMantleVehicleDesc& D)
	{
		if (!P.Ok() || !Engine->HasField(TEXT("sound")))
		{
			return;
		}
		// The value's own type, not TryGetStringField: that turns a number into its text.
		const TSharedPtr<FJsonValue> Value = Engine->TryGetField(TEXT("sound"));
		const FString Sound = Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
		if (Sound.IsEmpty() || Sound.Len() >= NAME_SIZE)
		{
			P.Fail(TEXT("/engine/sound"), TEXT("must be an engine sound's id"));
			return;
		}
		D.EngineSound = FName(*Sound);
	}

	/** transmission.differentials (#376 off-road): front and rear, each a type and, for limitedSlip only, its biasRatio. Absent: none. */
	void ReadDifferentials(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Transmission, FMantleVehicleDesc& D)
	{
		TSharedPtr<FJsonObject> Differentials;
		if (!P.Ok() || !Transmission->HasField(TEXT("differentials"))
			|| !P.Object(Transmission, TEXT("/transmission"), TEXT("differentials"), Differentials)
			|| !P.Keys(Differentials, TEXT("/transmission/differentials"), { TEXT("front"), TEXT("rear") }, {}))
		{
			return;
		}
		const auto ReadSide = [&P, &Differentials](const TCHAR* Side, EMantleVehicleDifferential& OutType, double& OutBias)
		{
			const FString Pointer = FString(TEXT("/transmission/differentials/")) + Side;
			TSharedPtr<FJsonObject> Entry;
			if (!Differentials->HasField(Side) || !P.Object(Differentials, TEXT("/transmission/differentials"), Side, Entry)
				|| !P.Keys(Entry, Pointer, { TEXT("type"), TEXT("biasRatio") }, { TEXT("type") }))
			{
				return;
			}
			FString Type;
			Entry->TryGetStringField(TEXT("type"), Type);
			const EMantleVehicleDifferential Kind = MantleDifferentialFromName(Type);
			if (Kind == EMantleVehicleDifferential::None)
			{
				P.Fail(Pointer + TEXT("/type"), FString::Printf(TEXT("is \"%s\", not open, limitedSlip, locked or selectable"), *Type));
				return;
			}
			if ((Kind == EMantleVehicleDifferential::LimitedSlip) != Entry->HasField(TEXT("biasRatio")))
			{
				P.Fail(Pointer, TEXT("has a biasRatio exactly when it is limitedSlip"));
				return;
			}
			const FString RangePath = FString(TEXT("transmission/differentials/")) + Side + TEXT("/biasRatio");
			if (P.OptNumber(Entry, Pointer, TEXT("biasRatio"), *RangePath, OutBias))
			{
				OutType = Kind;
			}
		};
		ReadSide(TEXT("front"), D.FrontDifferential, D.FrontDifferentialBias);
		ReadSide(TEXT("rear"), D.RearDifferential, D.RearDifferentialBias);
	}

	/** How far Point is from a steering wheel's rim: the circle of Radius round Hub, square to the hub's X (its column). */
	double VehicleOffRim(const FVector& Point, const FVector& Hub, const FRotator& Turn, const double Radius)
	{
		const FVector Axis = FRotator(Turn.Pitch, Turn.Yaw, 0.0).Vector();
		const FVector Offset = Point - Hub;
		const double Along = FVector::DotProduct(Offset, Axis);
		const double Across = FMath::Sqrt(FMath::Max(0.0, Offset.SizeSquared() - Along * Along));
		return FMath::Sqrt(FMath::Square(Across - Radius) + FMath::Square(Along));
	}

	/**
	 * A seat's contact points (the cook's contactRules): hands of kind Wheel are the driver's, on a seat with a steering
	 * wheel, in the body's space and within WheelHandTolerance of its rim; a pelvis, hand or foot in the body's space is within
	 * ContactReach of the seat's location; none rides a wheel's bone. Seat is the document's key ("seat").
	 */
	bool CheckVehicleSeatContacts(FVehicleDocParser& P, const FMantleVehicleDesc& D, const TCHAR* Seat, const FVector& SeatLocation,
		const FMantleVehicleSeatContactsDesc& C, const bool bDriver)
	{
		const FString Pointer = FString(TEXT("/")) + Seat;
		if (C.Hands == EMantleVehicleHandsKind::Wheel)
		{
			if (!bDriver)
			{
				return P.Fail(Pointer + TEXT("/hands/kind"), TEXT("is wheel, but a passenger has no steering wheel to hold"));
			}
			if (!D.bSteeringWheel)
			{
				return P.Fail(Pointer + TEXT("/hands/kind"), TEXT("is wheel, but the seat has no steering wheel to hold"));
			}
			const TPair<const TCHAR*, const FMantleVehicleContactDesc*> WheelHands[] = {
				{ TEXT("/hands/left"), &C.LeftHand }, { TEXT("/hands/right"), &C.RightHand } };
			for (const TPair<const TCHAR*, const FMantleVehicleContactDesc*>& Hand : WheelHands)
			{
				if (!Hand.Value->Bone.IsNone())
				{
					return P.Fail(Pointer + Hand.Key + TEXT("/bone"), TEXT("is on a bone, but a hand on the steering wheel is in the body's space"));
				}
				const double Off = VehicleOffRim(Hand.Value->Location, D.SteeringWheelLocation, D.SteeringWheelRotation, D.SteeringWheelRadius);
				if (Off > FMantleVehicleLimits::WheelHandTolerance)
				{
					return P.Fail(Pointer + Hand.Key + TEXT("/location"), FString::Printf(TEXT("is %.1f cm off the steering wheel's rim (at most %g)"),
						Off, FMantleVehicleLimits::WheelHandTolerance));
				}
			}
		}
		TArray<TPair<const TCHAR*, const FMantleVehicleContactDesc*>, TInlineAllocator<5>> Points;
		if (C.bPelvis)
		{
			Points.Add({ TEXT("/pelvis"), &C.Pelvis });
		}
		if (C.Hands != EMantleVehicleHandsKind::None)
		{
			Points.Add({ TEXT("/hands/left"), &C.LeftHand });
			Points.Add({ TEXT("/hands/right"), &C.RightHand });
		}
		if (C.bFeet)
		{
			Points.Add({ TEXT("/feet/left"), &C.LeftFoot });
			Points.Add({ TEXT("/feet/right"), &C.RightFoot });
		}
		for (const TPair<const TCHAR*, const FMantleVehicleContactDesc*>& Entry : Points)
		{
			const FMantleVehicleContactDesc& Point = *Entry.Value;
			if (!Point.Bone.IsNone())
			{
				// FName compares without regard to case, as the body's bone names do.
				for (const FMantleVehicleWheelDesc& Wheel : D.Wheels)
				{
					if (Wheel.Bone == Point.Bone)
					{
						return P.Fail(Pointer + Entry.Key + TEXT("/bone"), FString::Printf(TEXT("is %s, a wheel's bone, which spins"), *Point.Bone.ToString()));
					}
				}
				continue;
			}
			const double Reach = FVector::Dist(Point.Location, SeatLocation);
			if (Reach > FMantleVehicleLimits::ContactReach)
			{
				return P.Fail(Pointer + Entry.Key + TEXT("/location"), FString::Printf(TEXT("is %.0f cm from the seat's location (at most %g)"),
					Reach, FMantleVehicleLimits::ContactReach));
			}
		}
		return true;
	}

	/** The resolved document's rules across fields: the cook's (vehicle.go rules) and validate.py's. */
	bool CheckVehicleRules(FVehicleDocParser& P, const FMantleVehicleDesc& D)
	{
		if (D.IdleRPM >= D.MaxRPM)
		{
			return P.Fail(TEXT("/engine/idleRPM"), FString::Printf(TEXT("is %d, not below maxRPM %d"), D.IdleRPM, D.MaxRPM));
		}
		for (int32 Index = 1; Index < D.TorqueCurve.Num(); ++Index)
		{
			if (D.TorqueCurve[Index].X <= D.TorqueCurve[Index - 1].X || D.TorqueCurve[Index].X > D.MaxRPM)
			{
				return P.Fail(FString::Printf(TEXT("/engine/torqueCurve/%d/0"), Index), TEXT("does not rise, or passes maxRPM"));
			}
		}
		if (D.bElectric && D.GearRatios.Num() != 1)
		{
			return P.Fail(TEXT("/transmission/gearRatios"), FString::Printf(TEXT("has %d gears; an electric motor has one fixed reduction"), D.GearRatios.Num()));
		}
		// A belt drive (ATV follow-on): its high ratio is the lower one, and it holds an rpm above idle and no higher than the red line.
		if (D.bCvt && D.CvtHighRatio >= D.CvtLowRatio)
		{
			return P.Fail(TEXT("/transmission/cvt/highRatio"), FString::Printf(TEXT("is %g, not below lowRatio %g"), D.CvtHighRatio, D.CvtLowRatio));
		}
		if (D.bCvt && (D.CvtShiftRPM <= D.IdleRPM || D.CvtShiftRPM > D.MaxRPM))
		{
			return P.Fail(TEXT("/transmission/cvt/shiftRPM"), FString::Printf(TEXT("is %d, not above idle %d and at most maxRPM %d"), D.CvtShiftRPM, D.IdleRPM, D.MaxRPM));
		}
		// #444: full boost arrives above idle and no later than the rev limit.
		if (D.SpoolRPM >= 0 && (D.SpoolRPM <= D.IdleRPM || D.SpoolRPM > D.MaxRPM))
		{
			return P.Fail(TEXT("/engine/spoolRPM"), FString::Printf(TEXT("is %d, not above idleRPM %d and at most maxRPM %d"), D.SpoolRPM, D.IdleRPM, D.MaxRPM));
		}
		if (D.ChangeUpRPM > D.MaxRPM || D.ChangeDownRPM >= D.ChangeUpRPM)
		{
			return P.Fail(TEXT("/transmission"), FString::Printf(TEXT("shifts up at %d and down at %d with maxRPM %d"),
				D.ChangeUpRPM, D.ChangeDownRPM, D.MaxRPM));
		}
		int32 Driven = 0;
		int32 Steered = 0;
		const bool bTracked = D.MovementType == EMantleVehicleMovementKind::Tracked;
		for (int32 Index = 0; Index < D.Wheels.Num(); ++Index)
		{
			const FMantleVehicleWheelDesc& Wheel = D.Wheels[Index];
			Driven += Wheel.bDriven ? 1 : 0;
			Steered += Wheel.bSteering ? 1 : 0;
			for (int32 Other = 0; Other < Index; ++Other)
			{
				// FName compares without regard to case, as the body's bone names do.
				if (D.Wheels[Other].Bone == Wheel.Bone)
				{
					return P.Fail(FString::Printf(TEXT("/wheels/%d/bone"), Index), TEXT("is another wheel's bone"));
				}
			}
			// A tracked vehicle's wheels are its road wheels: it turns by running its two tracks at different speeds, the belt pushes wherever it
			// touches the ground, and the handbrake locks the whole track. So none steers, and every one is driven and has the handbrake.
			if (bTracked && Wheel.bSteering)
			{
				return P.Fail(FString::Printf(TEXT("/wheels/%d/steering"), Index),
					TEXT("is true, but a tracked vehicle's road wheels never steer: it turns by running its tracks at different speeds"));
			}
			if (bTracked && !Wheel.bDriven)
			{
				return P.Fail(FString::Printf(TEXT("/wheels/%d/driven"), Index), TEXT("is false, but every road wheel of a tracked vehicle is driven: the belt drives them all"));
			}
			if (bTracked && !Wheel.bHandbrake)
			{
				return P.Fail(FString::Printf(TEXT("/wheels/%d/handbrake"), Index), TEXT("is false, but the handbrake locks a tracked vehicle's whole track, every road wheel of it"));
			}
		}
		// A tracked vehicle steers no wheel (above); every other type needs one wheel that steers and one that is driven.
		if (!bTracked && (Driven == 0 || Steered == 0))
		{
			return P.Fail(TEXT("/wheels"), TEXT("needs at least one driven and one steering wheel"));
		}
		// A livery lies on the paint, and the default is one of the list.
		if (D.Liveries.Num() > 0 && !D.HasPaint())
		{
			return P.Fail(TEXT("/liveries"), TEXT("has no paint sections to lie on"));
		}
		if (D.DefaultLivery != INDEX_NONE && !D.Liveries.IsValidIndex(D.DefaultLivery))
		{
			return P.Fail(TEXT("/defaultLivery"), FString::Printf(TEXT("is %d, not one of the %d liveries"), D.DefaultLivery, D.Liveries.Num()));
		}
		// Item 2: a part's painted slots wear the vehicle's paint, and the paint paints something (a section or a part's slot).
		for (int32 Index = 0; Index < D.Parts.Num(); ++Index)
		{
			if (D.Parts[Index].PaintSlots.Num() > 0 && !D.bPaint)
			{
				return P.Fail(FString::Printf(TEXT("/parts/%d/paintSlots"), Index), TEXT("paints with no paint to wear"));
			}
		}
		// The paint layers: a part's layer slots name a layer the paint has, a slot wears one layer, and each layer covers something.
		for (int32 Index = 0; Index < D.Parts.Num(); ++Index)
		{
			const FMantleVehiclePartDesc& Part = D.Parts[Index];
			if (Part.LayerSlots.Num() > 0 && !D.bPaint)
			{
				return P.Fail(FString::Printf(TEXT("/parts/%d/layerSlots"), Index), TEXT("paints with no paint to wear"));
			}
			TArray<int32> Named = Part.PaintSlots;
			for (int32 Entry = 0; Entry < Part.LayerSlots.Num(); ++Entry)
			{
				const FMantleVehiclePartLayerSlotsDesc& Layer = Part.LayerSlots[Entry];
				const FString LayerPointer = FString::Printf(TEXT("/parts/%d/layerSlots/%d"), Index, Entry);
				if (!D.PaintLayers.ContainsByPredicate([&Layer](const FMantleVehiclePaintLayerDesc& Has) { return Has.Layer == Layer.Layer; }))
				{
					return P.Fail(LayerPointer + TEXT("/layer"), FString::Printf(TEXT("is %s, which paint.layers does not have"), *Layer.Layer));
				}
				for (const int32 Slot : Layer.Slots)
				{
					if (Named.Contains(Slot))
					{
						return P.Fail(LayerPointer + TEXT("/slots"), FString::Printf(TEXT("names slot %d, which already wears a layer"), Slot));
					}
					Named.Add(Slot);
				}
			}
		}
		for (int32 Index = 0; Index < D.PaintLayers.Num(); ++Index)
		{
			const FMantleVehiclePaintLayerDesc& Layer = D.PaintLayers[Index];
			const bool bSlots = D.Parts.ContainsByPredicate([&Layer](const FMantleVehiclePartDesc& Part)
			{
				return Part.LayerSlots.ContainsByPredicate([&Layer](const FMantleVehiclePartLayerSlotsDesc& Has) { return Has.Layer == Layer.Layer; });
			});
			if (Layer.Sections.IsEmpty() && !bSlots)
			{
				return P.Fail(FString::Printf(TEXT("/paint/layers/%d"), Index), TEXT("paints nothing (no body section and no part's slot)"));
			}
		}
		const bool bLayerSections = D.PaintLayers.ContainsByPredicate([](const FMantleVehiclePaintLayerDesc& Layer) { return !Layer.Sections.IsEmpty(); });
		if (D.bPaint && D.PaintSections.IsEmpty() && !D.HasPartPaint() && !bLayerSections)
		{
			return P.Fail(TEXT("/paint"), TEXT("paints nothing (no body section and no part's slot)"));
		}
		// No two of the parts the car clips turn share a bone (FName compares without regard to case, as the body's do).
		struct FTurned
		{
			const TCHAR* Pointer;
			FName Bone;
		};
		const FTurned Turned[] = {
			{ TEXT("/seat/steeringWheel/bone"), D.SteeringWheelBone },
			{ TEXT("/seat/door/bone"), D.SeatDoor.Bone },
			{ TEXT("/passengerSeat/door/bone"), D.PassengerSeatDoor.Bone },
			{ TEXT("/trunk/lid/bone"), D.TrunkLid.Bone },
			{ TEXT("/hood/lid/bone"), D.Hood.Hinge.Bone },
			{ TEXT("/rearLeftDoor/door/bone"), D.RearLeftDoor.Hinge.Bone },
			{ TEXT("/rearRightDoor/door/bone"), D.RearRightDoor.Hinge.Bone },
		};
		for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Turned)); ++Index)
		{
			for (int32 Before = 0; Before < Index && !Turned[Index].Bone.IsNone(); ++Before)
			{
				if (Turned[Before].Bone == Turned[Index].Bone)
				{
					return P.Fail(Turned[Index].Pointer, FString::Printf(TEXT("is %s, the bone at %s too"), *Turned[Index].Bone.ToString(), Turned[Before].Pointer));
				}
			}
		}
		// Each seat's contact points.
		if (!CheckVehicleSeatContacts(P, D, TEXT("seat"), D.SeatLocation, D.SeatContacts, true))
		{
			return false;
		}
		return !D.bPassengerSeat || CheckVehicleSeatContacts(P, D, TEXT("passengerSeat"), D.PassengerSeatLocation, D.PassengerSeatContacts, false);
	}

	/** Three numbers within RangePath's range, as a linear color. */
	bool ReadVehicleColor(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const TCHAR* RangePath, FLinearColor& Out)
	{
		FVector Value;
		if (!P.Vector(Obj->TryGetField(Key), FString(TEXT("/paint/")) + Key, RangePath, Value))
		{
			return false;
		}
		Out = FLinearColor(static_cast<float>(Value.X), static_cast<float>(Value.Y), static_cast<float>(Value.Z), 1.f);
		return true;
	}

	/** The resolved document's pearlescent color (the paint's pearl, when it has one): its color and strength, both written by the cook. */
	void ReadVehiclePaintPearl(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Paint, FMantleVehicleDesc& D)
	{
		if (!P.Ok() || !Paint->HasField(TEXT("pearl")))
		{
			return;
		}
		TSharedPtr<FJsonObject> Pearl;
		if (!P.Object(Paint, TEXT("/paint"), TEXT("pearl"), Pearl) || !P.Keys(Pearl, TEXT("/paint/pearl"), { TEXT("color"), TEXT("strength") }, { TEXT("color"), TEXT("strength") }))
		{
			return;
		}
		D.bPaintPearl = true;
		FVector Color = FVector::OneVector;
		if (P.Vector(Pearl->TryGetField(TEXT("color")), TEXT("/paint/pearl/color"), TEXT("paint/pearl/color/*"), Color))
		{
			D.PaintPearlColor = FLinearColor(static_cast<float>(Color.X), static_cast<float>(Color.Y), static_cast<float>(Color.Z), 1.f);
		}
		P.Number(Pearl, TEXT("/paint/pearl"), TEXT("strength"), TEXT("paint/pearl/strength"), D.PaintPearlStrength);
	}

	/** The resolved document's paint layers: each of secondary, wheels, interior and dashboard once, its sections each once across every layer and the primary. */
	void ReadVehiclePaintLayers(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Paint, FMantleVehicleDesc& D)
	{
		const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
		if (!P.Ok() || !Paint->HasField(TEXT("layers")) || !P.Array(Paint->TryGetField(TEXT("layers")), TEXT("/paint/layers"), 1, 4, Layers))
		{
			return;
		}
		TArray<FString> Named = D.PaintSections;
		for (int32 Index = 0; Index < Layers->Num() && P.Ok(); ++Index)
		{
			const FString Pointer = FString::Printf(TEXT("/paint/layers/%d"), Index);
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			if (!(*Layers)[Index].IsValid() || !(*Layers)[Index]->TryGetObject(Entry) || !Entry || !Entry->IsValid())
			{
				P.Fail(Pointer, TEXT("must be an object"));
				return;
			}
			if (!P.Keys(*Entry, Pointer, { TEXT("layer"), TEXT("sections"), TEXT("color"), TEXT("finish") }, { TEXT("layer"), TEXT("sections"), TEXT("color"), TEXT("finish") }))
			{
				return;
			}
			FMantleVehiclePaintLayerDesc Layer;
			if (!(*Entry)->TryGetStringField(TEXT("layer"), Layer.Layer) || !FMantleVehiclePaintNames::IsLayer(Layer.Layer)
				|| D.PaintLayers.ContainsByPredicate([&Layer](const FMantleVehiclePaintLayerDesc& Seen) { return Seen.Layer == Layer.Layer; }))
			{
				P.Fail(Pointer + TEXT("/layer"), TEXT("must be secondary, wheels, interior or dashboard, each once"));
				return;
			}
			const TArray<TSharedPtr<FJsonValue>>* Sections = nullptr;
			if (!P.Array((*Entry)->TryGetField(TEXT("sections")), Pointer + TEXT("/sections"), 0, FMantleVehicleLimits::MaxSections, Sections))
			{
				return;
			}
			for (int32 Section = 0; Section < Sections->Num() && P.Ok(); ++Section)
			{
				FString Name;
				const TSharedPtr<FJsonValue>& Value = (*Sections)[Section];
				if (!Value.IsValid() || !Value->TryGetString(Name) || Name.IsEmpty() || Name.Len() > MaxSectionNameLength
					|| Named.ContainsByPredicate([&Name](const FString& Seen) { return Seen.Equals(Name, ESearchCase::CaseSensitive); }))
				{
					P.Fail(FString::Printf(TEXT("%s/sections/%d"), *Pointer, Section), TEXT("must name a body section that wears one layer"));
					return;
				}
				Named.Add(Name);
				Layer.Sections.Add(Name);
			}
			FVector Color = FVector::OneVector;
			if (!P.Vector((*Entry)->TryGetField(TEXT("color")), Pointer + TEXT("/color"), TEXT("paint/layers/*/color/*"), Color))
			{
				return;
			}
			Layer.Color = FLinearColor(static_cast<float>(Color.X), static_cast<float>(Color.Y), static_cast<float>(Color.Z), 1.f);
			if (!(*Entry)->TryGetStringField(TEXT("finish"), Layer.Finish) || !FMantleVehiclePaintNames::IsFinish(Layer.Finish))
			{
				P.Fail(Pointer + TEXT("/finish"), TEXT("must be gloss, metallic, pearl, matte, satin, metal, chrome, trim, carbon, brushed, sandblast, anodized, leather, perforated, suede, fabric, woven, carpet, plastic_smooth, plastic_grain, plastic_soft, wood or soft_rubber"));
				return;
			}
			D.PaintLayers.Add(MoveTemp(Layer));
		}
	}

	/** The resolved document's paint: every key the cook fills, the sections each once. */
	void ReadVehiclePaint(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		TSharedPtr<FJsonObject> Paint;
		if (!P.Object(Root, TEXT(""), TEXT("paint"), Paint)
			|| !P.Keys(Paint, TEXT("/paint"),
				{ TEXT("sections"), TEXT("color"), TEXT("metallic"), TEXT("roughness"), TEXT("flakeDensity"), TEXT("flakeSize"),
				  TEXT("flakeTint"), TEXT("clearCoat"), TEXT("clearCoatRoughness"), TEXT("pearl"), TEXT("layers") },
				{ TEXT("sections"), TEXT("color"), TEXT("metallic"), TEXT("roughness"), TEXT("flakeDensity"), TEXT("flakeSize"),
				  TEXT("flakeTint"), TEXT("clearCoat"), TEXT("clearCoatRoughness") }))
		{
			return;
		}
		D.bPaint = true;
		// Empty when only parts' slots are painted (the OffroadCar's shell is a part).
		const TArray<TSharedPtr<FJsonValue>>* Sections = nullptr;
		if (P.Array(Paint->TryGetField(TEXT("sections")), TEXT("/paint/sections"), 0, FMantleVehicleLimits::MaxSections, Sections))
		{
			for (int32 Index = 0; Index < Sections->Num() && P.Ok(); ++Index)
			{
				FString Section;
				const TSharedPtr<FJsonValue>& Value = (*Sections)[Index];
				if (!Value.IsValid() || !Value->TryGetString(Section) || Section.IsEmpty() || Section.Len() > MaxSectionNameLength
					|| D.PaintSections.ContainsByPredicate([&Section](const FString& Seen) { return Seen.Equals(Section, ESearchCase::CaseSensitive); }))
				{
					P.Fail(FString::Printf(TEXT("/paint/sections/%d"), Index), TEXT("must name a body section, once"));
					break;
				}
				D.PaintSections.Add(Section);
			}
		}
		ReadVehicleColor(P, Paint, TEXT("color"), TEXT("paint/color/*"), D.PaintColor);
		ReadVehicleColor(P, Paint, TEXT("flakeTint"), TEXT("paint/flakeTint/*"), D.FlakeTint);
		P.Number(Paint, TEXT("/paint"), TEXT("metallic"), TEXT("paint/metallic"), D.PaintMetallic);
		P.Number(Paint, TEXT("/paint"), TEXT("roughness"), TEXT("paint/roughness"), D.PaintRoughness);
		P.Number(Paint, TEXT("/paint"), TEXT("flakeDensity"), TEXT("paint/flakeDensity"), D.FlakeDensity);
		P.Number(Paint, TEXT("/paint"), TEXT("flakeSize"), TEXT("paint/flakeSize"), D.FlakeSize);
		P.Number(Paint, TEXT("/paint"), TEXT("clearCoat"), TEXT("paint/clearCoat"), D.ClearCoat);
		P.Number(Paint, TEXT("/paint"), TEXT("clearCoatRoughness"), TEXT("paint/clearCoatRoughness"), D.ClearCoatRoughness);
		ReadVehiclePaintPearl(P, Paint, D);
		ReadVehiclePaintLayers(P, Paint, D);
	}

	/** The resolved document's lights: every key the cook fills, a section once within its kind, and the beams. */
	void ReadVehicleLights(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		TSharedPtr<FJsonObject> Lights;
		if (!P.Object(Root, TEXT(""), TEXT("lights"), Lights)
			|| !P.Keys(Lights, TEXT("/lights"), { TEXT("head"), TEXT("rear"), TEXT("reverse"), TEXT("left"), TEXT("right"), TEXT("beams") },
				{ TEXT("head"), TEXT("rear"), TEXT("reverse"), TEXT("left"), TEXT("right"), TEXT("beams") }))
		{
			return;
		}
		D.bLights = true;
		const auto ReadKind = [&](const TCHAR* Key, TArray<FString>& Out)
		{
			const FString Pointer = FString(TEXT("/lights/")) + Key;
			const TArray<TSharedPtr<FJsonValue>>* Sections = nullptr;
			if (!P.Array(Lights->TryGetField(Key), Pointer, 0, MAX_int32, Sections))
			{
				return;
			}
			for (int32 Index = 0; Index < Sections->Num() && P.Ok(); ++Index)
			{
				FString Section;
				const TSharedPtr<FJsonValue>& Value = (*Sections)[Index];
				if (!Value.IsValid() || !Value->TryGetString(Section) || Section.IsEmpty() || Section.Len() > MaxSectionNameLength
					|| Out.ContainsByPredicate([&Section](const FString& Seen) { return Seen.Equals(Section, ESearchCase::CaseSensitive); }))
				{
					P.Fail(FString::Printf(TEXT("%s/%d"), *Pointer, Index), TEXT("must name a body section, once"));
					break;
				}
				Out.Add(Section);
			}
		};
		ReadKind(TEXT("head"), D.LightHead);
		ReadKind(TEXT("rear"), D.LightRear);
		ReadKind(TEXT("reverse"), D.LightReverse);
		ReadKind(TEXT("left"), D.LightLeft);
		ReadKind(TEXT("right"), D.LightRight);
		const TArray<TSharedPtr<FJsonValue>>* Beams = nullptr;
		if (!P.Ok() || !P.Array(Lights->TryGetField(TEXT("beams")), TEXT("/lights/beams"), 0, MAX_int32, Beams))
		{
			return;
		}
		for (int32 Index = 0; Index < FMath::Min(Beams->Num(), FMantleVehicleLimits::MaxLightBeams) && P.Ok(); ++Index)
		{
			const FString Pointer = FString::Printf(TEXT("/lights/beams/%d"), Index);
			const TSharedPtr<FJsonObject>* Beam = nullptr;
			if (!(*Beams)[Index].IsValid() || !(*Beams)[Index]->TryGetObject(Beam) || !Beam)
			{
				P.Fail(Pointer, TEXT("must be an object"));
				break;
			}
			if (!P.Keys(*Beam, Pointer, { TEXT("position"), TEXT("direction") }, { TEXT("position"), TEXT("direction") }))
			{
				break;
			}
			FMantleVehicleLightBeamDesc& Out = D.LightBeams.AddDefaulted_GetRef();
			FVector Direction;
			if (!P.Vector((*Beam)->TryGetField(TEXT("position")), Pointer + TEXT("/position"), TEXT("lights/beams/*/position/*"), Out.Position)
				|| !P.Vector((*Beam)->TryGetField(TEXT("direction")), Pointer + TEXT("/direction"), TEXT("lights/beams/*/direction/*"), Direction))
			{
				break;
			}
			if (!Direction.Normalize())
			{
				P.Fail(Pointer + TEXT("/direction"), TEXT("must point somewhere (not all zero)"));
				break;
			}
			Out.Direction = Direction;
		}
	}

	/** The resolved document's liveries: uploaded texture ids, each once, with liveryUV (the cook fills it). */
	void ReadVehicleLiveries(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const TArray<TSharedPtr<FJsonValue>>* Liveries = nullptr;
		if (!P.Array(Root->TryGetField(TEXT("liveries")), TEXT("/liveries"), 1, FMantleVehicleLimits::MaxLiveries, Liveries))
		{
			return;
		}
		for (int32 Index = 0; Index < Liveries->Num() && P.Ok(); ++Index)
		{
			FString Id;
			const TSharedPtr<FJsonValue>& Value = (*Liveries)[Index];
			if (!Value.IsValid() || !Value->TryGetString(Id) || !IsUploadedAssetId(Id)
				|| D.Liveries.ContainsByPredicate([&Id](const FString& Seen) { return Seen.Equals(Id, ESearchCase::CaseSensitive); }))
			{
				P.Fail(FString::Printf(TEXT("/liveries/%d"), Index), TEXT("must be an uploaded texture's id, once"));
				break;
			}
			D.Liveries.Add(Id);
		}
		if (P.Ok() && !Root->HasField(TEXT("liveryUV")))
		{
			P.Fail(TEXT(""), TEXT("is missing liveryUV (a cooked vehicle with liveries carries it)"));
		}
		// The names a menu shows, one per livery in the same order (a name may be empty).
		if (P.Ok() && Root->HasField(TEXT("liveryNames")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
			if (!P.Array(Root->TryGetField(TEXT("liveryNames")), TEXT("/liveryNames"), D.Liveries.Num(), D.Liveries.Num(), Names))
			{
				return;
			}
			for (int32 Index = 0; Index < Names->Num() && P.Ok(); ++Index)
			{
				FString Name;
				if (!(*Names)[Index].IsValid() || !(*Names)[Index]->TryGetString(Name) || CountCodePoints(Name) > 40)
				{
					P.Fail(FString::Printf(TEXT("/liveryNames/%d"), Index), TEXT("must be a name of at most 40 characters"));
					break;
				}
				D.LiveryNames.Add(Name);
			}
		}
		// Which liveries glow with a light, one per livery in the same order (null for one that does not).
		if (P.Ok() && Root->HasField(TEXT("liveryGlow")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Glows = nullptr;
			if (!P.Array(Root->TryGetField(TEXT("liveryGlow")), TEXT("/liveryGlow"), D.Liveries.Num(), D.Liveries.Num(), Glows))
			{
				return;
			}
			for (int32 Index = 0; Index < Glows->Num() && P.Ok(); ++Index)
			{
				const FString Pointer = FString::Printf(TEXT("/liveryGlow/%d"), Index);
				FMantleVehicleLiveryGlowDesc& Glow = D.LiveryGlows.AddDefaulted_GetRef();
				const TSharedPtr<FJsonValue>& Value = (*Glows)[Index];
				if (!Value.IsValid() || Value->IsNull())
				{
					continue;
				}
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				if (!Value->TryGetObject(Entry) || !Entry || !P.Keys(*Entry, Pointer, { TEXT("light"), TEXT("strength") }, { TEXT("light"), TEXT("strength") }))
				{
					P.Fail(Pointer, TEXT("must be null or a light and its strength"));
					break;
				}
				FString Light;
				if (!(*Entry)->TryGetStringField(TEXT("light"), Light)
					|| !(Light == TEXT("head") || Light == TEXT("rear") || Light == TEXT("reverse") || Light == TEXT("left") || Light == TEXT("right")))
				{
					P.Fail(Pointer + TEXT("/light"), TEXT("must be head, rear, reverse, left or right"));
					break;
				}
				Glow.Light = Light;
				P.Number(*Entry, Pointer, TEXT("strength"), TEXT("liveryGlow/*/strength"), Glow.Strength);
			}
		}
	}

	/** A linkage rule's bone name: 1 to MaxBoneNameLength characters. */
	bool ReadLinkageBone(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Rule, const FString& Pointer, const TCHAR* Key, FName& Out)
	{
		FString Bone;
		if (!Rule->TryGetStringField(Key, Bone) || Bone.IsEmpty() || Bone.Len() > MaxBoneNameLength)
		{
			return P.Fail(Pointer + TEXT("/") + Key, FString::Printf(TEXT("must be a bone name of 1 to %d characters"), MaxBoneNameLength));
		}
		Out = FName(*Bone);
		return true;
	}

	/**
	 * The resolved document's linkage: every rule with exactly its type's keys, the cook's resolved weight, a
	 * copy's rotation and translation; no rule moving a wheel bone or reading a bone it moves (the cook's linkageRules).
	 */
	void ReadVehicleLinkage(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rules = nullptr;
		if (!P.Array(Root->TryGetField(TEXT("linkage")), TEXT("/linkage"), 1, FMantleVehicleLimits::MaxLinkageRules, Rules))
		{
			return;
		}
		for (int32 Index = 0; Index < Rules->Num() && P.Ok(); ++Index)
		{
			const FString Pointer = FString::Printf(TEXT("/linkage/%d"), Index);
			const TSharedPtr<FJsonValue>& Value = (*Rules)[Index];
			const TSharedPtr<FJsonObject> Rule = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			FString Type;
			if (!Rule.IsValid() || !Rule->TryGetStringField(TEXT("type"), Type))
			{
				P.Fail(Pointer, TEXT("must be a rule with a type"));
				break;
			}
			FMantleVehicleLinkageRule R;
			bool bKeys = false;
			if (Type.Equals(TEXT("aim"), ESearchCase::CaseSensitive))
			{
				R.Type = EMantleVehicleLinkageType::Aim;
				bKeys = P.Keys(Rule, Pointer, { TEXT("type"), TEXT("bone"), TEXT("target"), TEXT("up"), TEXT("weight") },
					{ TEXT("type"), TEXT("bone"), TEXT("target"), TEXT("weight") })
					&& ReadLinkageBone(P, Rule, Pointer, TEXT("target"), R.Target)
					&& (!Rule->HasField(TEXT("up")) || ReadLinkageBone(P, Rule, Pointer, TEXT("up"), R.Up));
			}
			else if (Type.Equals(TEXT("stretch"), ESearchCase::CaseSensitive))
			{
				R.Type = EMantleVehicleLinkageType::Stretch;
				bKeys = P.Keys(Rule, Pointer, { TEXT("type"), TEXT("bone"), TEXT("end"), TEXT("target"), TEXT("weight") },
					{ TEXT("type"), TEXT("bone"), TEXT("end"), TEXT("weight") })
					&& ReadLinkageBone(P, Rule, Pointer, TEXT("end"), R.End)
					&& (!Rule->HasField(TEXT("target")) || ReadLinkageBone(P, Rule, Pointer, TEXT("target"), R.Target));
			}
			else if (Type.Equals(TEXT("copy"), ESearchCase::CaseSensitive))
			{
				R.Type = EMantleVehicleLinkageType::Copy;
				bKeys = P.Keys(Rule, Pointer, { TEXT("type"), TEXT("bone"), TEXT("source"), TEXT("rotation"), TEXT("translation"), TEXT("axis"), TEXT("weight") },
					{ TEXT("type"), TEXT("bone"), TEXT("source"), TEXT("rotation"), TEXT("translation"), TEXT("weight") })
					&& ReadLinkageBone(P, Rule, Pointer, TEXT("source"), R.Source)
					&& P.Bool(Rule, Pointer, TEXT("rotation"), R.bRotation)
					&& P.Bool(Rule, Pointer, TEXT("translation"), R.bTranslation);
				FString Axis;
				if (bKeys && Rule->HasField(TEXT("axis")))
				{
					R.Axis = Rule->TryGetStringField(TEXT("axis"), Axis) && Axis.Len() == 1 ? FString(TEXT("xyz")).Find(Axis, ESearchCase::CaseSensitive) : INDEX_NONE;
					bKeys = R.Axis != INDEX_NONE || P.Fail(Pointer + TEXT("/axis"), TEXT("must be \"x\", \"y\" or \"z\""));
				}
				if (bKeys && !R.bRotation && !R.bTranslation)
				{
					bKeys = P.Fail(Pointer, TEXT("copies neither rotation nor translation"));
				}
			}
			else
			{
				P.Fail(Pointer + TEXT("/type"), FString::Printf(TEXT("is '%s'; this build reads aim, stretch and copy rules"), *Type));
				break;
			}
			if (!bKeys || !ReadLinkageBone(P, Rule, Pointer, TEXT("bone"), R.Bone)
				|| !P.Number(Rule, Pointer, TEXT("weight"), TEXT("linkage/*/weight"), R.Weight))
			{
				break;
			}
			// FName compares without regard to case, as the body's bone names do.
			for (const FName Read : { R.Target, R.Up, R.Source })
			{
				if (!Read.IsNone() && (Read == R.Bone || Read == R.End))
				{
					P.Fail(Pointer, FString::Printf(TEXT("reads %s, a bone it moves"), *Read.ToString()));
				}
			}
			for (const FMantleVehicleWheelDesc& Wheel : D.Wheels)
			{
				if (Wheel.Bone == R.Bone || Wheel.Bone == R.End)
				{
					P.Fail(Pointer, FString::Printf(TEXT("moves %s, a wheel's bone (the simulation moves the wheels)"), *Wheel.Bone.ToString()));
				}
			}
			D.Linkage.Add(R);
		}
	}

	/**
	 * The resolved seat's steering wheel: exactly the wheel's keys, its hub's location and the rotation the cook filled
	 * ([pitch, yaw, roll] degrees), and its rim's radius, each within its range, and the bone that turns with it when it names
	 * one.
	 */
	void ReadVehicleSteeringWheel(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Seat, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/seat/steeringWheel");
		TSharedPtr<FJsonObject> Wheel;
		FVector Rotation = FVector::ZeroVector;
		if (!P.Object(Seat, TEXT("/seat"), TEXT("steeringWheel"), Wheel)
			|| !P.Keys(Wheel, Pointer, { TEXT("location"), TEXT("rotation"), TEXT("radius"), TEXT("bone") }, { TEXT("location"), TEXT("rotation"), TEXT("radius") })
			|| !P.Vector(Wheel->TryGetField(TEXT("location")), Pointer + TEXT("/location"), TEXT("seat/steeringWheel/location/*"), D.SteeringWheelLocation)
			|| !P.Vector(Wheel->TryGetField(TEXT("rotation")), Pointer + TEXT("/rotation"), TEXT("seat/steeringWheel/rotation/*"), Rotation)
			|| !P.Number(Wheel, Pointer, TEXT("radius"), TEXT("seat/steeringWheel/radius"), D.SteeringWheelRadius))
		{
			return;
		}
		// The bone that turns with it: optional.
		if (Wheel->HasField(TEXT("bone")) && !ReadLinkageBone(P, Wheel, Pointer, TEXT("bone"), D.SteeringWheelBone))
		{
			return;
		}
		D.SteeringWheelRotation = FRotator(Rotation.X, Rotation.Y, Rotation.Z);
		D.bSteeringWheel = true;
	}

	/**
	 * A resolved hinge (a door, the trunk lid, the hood) at Parent's Key: exactly the hinge's keys, its bone's name, a point on it
	 * and its direction (not near zero length) within RangePath's ranges ("seat/door"), and the scale the cook filled. Whether
	 * the bone is the body's is Read's to check, with the body.
	 */
	bool ReadVehicleHinge(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Parent, const FString& ParentPointer, const TCHAR* Key,
		const FString& RangePath, FMantleVehicleHingeDesc& Out)
	{
		const FString Pointer = ParentPointer + TEXT("/") + Key;
		const FString PivotRange = RangePath + TEXT("/pivot/*");
		const FString AxisRange = RangePath + TEXT("/axis/*");
		const FString ScaleRange = RangePath + TEXT("/scale");
		TSharedPtr<FJsonObject> Hinge;
		FMantleVehicleHingeDesc H;
		if (!P.Object(Parent, ParentPointer, Key, Hinge)
			|| !P.Keys(Hinge, Pointer, { TEXT("bone"), TEXT("pivot"), TEXT("axis"), TEXT("scale") }, { TEXT("bone"), TEXT("pivot"), TEXT("axis"), TEXT("scale") })
			|| !ReadLinkageBone(P, Hinge, Pointer, TEXT("bone"), H.Bone)
			|| !P.Vector(Hinge->TryGetField(TEXT("pivot")), Pointer + TEXT("/pivot"), *PivotRange, H.Pivot)
			|| !P.Vector(Hinge->TryGetField(TEXT("axis")), Pointer + TEXT("/axis"), *AxisRange, H.Axis)
			|| !P.Number(Hinge, Pointer, TEXT("scale"), *ScaleRange, H.Scale))
		{
			return false;
		}
		if (H.Axis.Size() < FMantleVehicleLimits::HingeMinAxis)
		{
			return P.Fail(Pointer + TEXT("/axis"), TEXT("has no direction to turn about (near zero length)"));
		}
		Out = H;
		return true;
	}

	/**
	 * A resolved contact point at Parent's Key: exactly a contact point's keys, its location and the rotation the cook
	 * filled ([pitch, yaw, roll] degrees) within RangePath's ranges ("seat/pelvis"), and its bone when it names one. Whether the
	 * bone is the body's is Read's to check, with the body.
	 */
	bool ReadVehicleContact(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Parent, const FString& ParentPointer, const TCHAR* Key,
		const FString& RangePath, FMantleVehicleContactDesc& Out)
	{
		const FString Pointer = ParentPointer + TEXT("/") + Key;
		const FString LocationRange = RangePath + TEXT("/location/*");
		const FString RotationRange = RangePath + TEXT("/rotation/*");
		TSharedPtr<FJsonObject> Point;
		FMantleVehicleContactDesc C;
		FVector Rotation = FVector::ZeroVector;
		if (!P.Object(Parent, ParentPointer, Key, Point)
			|| !P.Keys(Point, Pointer, { TEXT("location"), TEXT("rotation"), TEXT("bone") }, { TEXT("location"), TEXT("rotation") })
			|| !P.Vector(Point->TryGetField(TEXT("location")), Pointer + TEXT("/location"), *LocationRange, C.Location)
			|| !P.Vector(Point->TryGetField(TEXT("rotation")), Pointer + TEXT("/rotation"), *RotationRange, Rotation)
			|| (Point->HasField(TEXT("bone")) && !ReadLinkageBone(P, Point, Pointer, TEXT("bone"), C.Bone)))
		{
			return false;
		}
		C.Rotation = FRotator(Rotation.X, Rotation.Y, Rotation.Z);
		Out = C;
		return true;
	}

	/**
	 * A resolved seat's contact points, each group where the seat has it: the pelvis, the hands (their kind, wheel or
	 * fixed, and both), the feet (both) and the exits (1 to MaxSeatExits, each with the yaw the cook filled). Seat is the seat's
	 * object, Pointer its JSON pointer ("/seat") and RangePath its ranges' prefix ("seat").
	 */
	bool ReadVehicleSeatContacts(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Seat, const FString& Pointer, const FString& RangePath,
		FMantleVehicleSeatContactsDesc& Out)
	{
		FMantleVehicleSeatContactsDesc C;
		if (Seat->HasField(TEXT("pelvis")))
		{
			if (!ReadVehicleContact(P, Seat, Pointer, TEXT("pelvis"), RangePath + TEXT("/pelvis"), C.Pelvis))
			{
				return false;
			}
			C.bPelvis = true;
		}
		if (Seat->HasField(TEXT("hands")))
		{
			const FString HandsPointer = Pointer + TEXT("/hands");
			TSharedPtr<FJsonObject> Hands;
			FString Kind;
			if (!P.Object(Seat, Pointer, TEXT("hands"), Hands)
				|| !P.Keys(Hands, HandsPointer, { TEXT("kind"), TEXT("left"), TEXT("right") }, { TEXT("kind"), TEXT("left"), TEXT("right") }))
			{
				return false;
			}
			const bool bKind = Hands->TryGetStringField(TEXT("kind"), Kind);
			if (bKind && Kind.Equals(TEXT("wheel"), ESearchCase::CaseSensitive))
			{
				C.Hands = EMantleVehicleHandsKind::Wheel;
			}
			else if (bKind && Kind.Equals(TEXT("fixed"), ESearchCase::CaseSensitive))
			{
				C.Hands = EMantleVehicleHandsKind::Fixed;
			}
			else
			{
				return P.Fail(HandsPointer + TEXT("/kind"), TEXT("must be \"wheel\" or \"fixed\" in this build"));
			}
			if (!ReadVehicleContact(P, Hands, HandsPointer, TEXT("left"), RangePath + TEXT("/hands/left"), C.LeftHand)
				|| !ReadVehicleContact(P, Hands, HandsPointer, TEXT("right"), RangePath + TEXT("/hands/right"), C.RightHand))
			{
				return false;
			}
		}
		if (Seat->HasField(TEXT("feet")))
		{
			const FString FeetPointer = Pointer + TEXT("/feet");
			TSharedPtr<FJsonObject> Feet;
			if (!P.Object(Seat, Pointer, TEXT("feet"), Feet)
				|| !P.Keys(Feet, FeetPointer, { TEXT("left"), TEXT("right") }, { TEXT("left"), TEXT("right") })
				|| !ReadVehicleContact(P, Feet, FeetPointer, TEXT("left"), RangePath + TEXT("/feet/left"), C.LeftFoot)
				|| !ReadVehicleContact(P, Feet, FeetPointer, TEXT("right"), RangePath + TEXT("/feet/right"), C.RightFoot))
			{
				return false;
			}
			C.bFeet = true;
		}
		if (Seat->HasField(TEXT("exits")))
		{
			const FString LocationRange = RangePath + TEXT("/exits/*/location/*");
			const FString YawRange = RangePath + TEXT("/exits/*/yaw");
			const TArray<TSharedPtr<FJsonValue>>* Exits = nullptr;
			if (!P.Array(Seat->TryGetField(TEXT("exits")), Pointer + TEXT("/exits"), 1, FMantleVehicleLimits::MaxSeatExits, Exits))
			{
				return false;
			}
			for (int32 Index = 0; Index < Exits->Num(); ++Index)
			{
				const FString ExitPointer = FString::Printf(TEXT("%s/exits/%d"), *Pointer, Index);
				const TSharedPtr<FJsonValue>& Value = (*Exits)[Index];
				const TSharedPtr<FJsonObject> Exit = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
				if (!Exit.IsValid())
				{
					return P.Fail(ExitPointer, TEXT("must be an object"));
				}
				FMantleVehicleExitDesc E;
				if (!P.Keys(Exit, ExitPointer, { TEXT("location"), TEXT("yaw") }, { TEXT("location"), TEXT("yaw") })
					|| !P.Vector(Exit->TryGetField(TEXT("location")), ExitPointer + TEXT("/location"), *LocationRange, E.Location)
					|| !P.Number(Exit, ExitPointer, TEXT("yaw"), *YawRange, E.Yaw))
				{
					return false;
				}
				C.Exits.Add(E);
			}
		}
		Out = MoveTemp(C);
		return true;
	}

	/** One seat's optional gun aim arc. Without one the seat's arc is worked out from where it sits; Out.bSet says which. */
	bool ReadVehicleWeaponArc(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Seat, const FString& Pointer, const FString& RangePath,
		FMantleVehicleWeaponArcDesc& Out)
	{
		if (!Seat->HasField(TEXT("weaponArc")))
		{
			return true;
		}
		TSharedPtr<FJsonObject> Arc;
		if (!P.Object(Seat, Pointer, TEXT("weaponArc"), Arc)
			|| !P.Keys(Arc, Pointer + TEXT("/weaponArc"),
				{ TEXT("yawMin"), TEXT("yawMax"), TEXT("pitchMin"), TEXT("pitchMax") },
				{ TEXT("yawMin"), TEXT("yawMax"), TEXT("pitchMin"), TEXT("pitchMax") })
			|| !P.Number(Arc, Pointer + TEXT("/weaponArc"), TEXT("yawMin"), *(RangePath + TEXT("/weaponArc/yawMin")), Out.YawMin)
			|| !P.Number(Arc, Pointer + TEXT("/weaponArc"), TEXT("yawMax"), *(RangePath + TEXT("/weaponArc/yawMax")), Out.YawMax)
			|| !P.Number(Arc, Pointer + TEXT("/weaponArc"), TEXT("pitchMin"), *(RangePath + TEXT("/weaponArc/pitchMin")), Out.PitchMin)
			|| !P.Number(Arc, Pointer + TEXT("/weaponArc"), TEXT("pitchMax"), *(RangePath + TEXT("/weaponArc/pitchMax")), Out.PitchMax))
		{
			return false;
		}
		if (Out.YawMin >= Out.YawMax)
		{
			return P.Fail(Pointer + TEXT("/weaponArc/yawMin"), TEXT("must be below yawMax"));
		}
		if (Out.PitchMin >= Out.PitchMax)
		{
			return P.Fail(Pointer + TEXT("/weaponArc/pitchMin"), TEXT("must be below pitchMax"));
		}
		Out.bSet = true;
		return true;
	}

	// Defined with the rest of the grip and spin-bone readers below.
	bool ReadVehicleSeatKind(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Seat, const FString& Pointer, EMantleVehicleSeatKind& Out);

	/** The resolved passenger seat: exactly its keys, where the passenger sits, optionally the door beside it, and its kind. */
	void ReadVehiclePassengerSeat(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/passengerSeat");
		TSharedPtr<FJsonObject> Seat;
		if (!P.Object(Root, TEXT(""), TEXT("passengerSeat"), Seat)
			|| !P.Keys(Seat, Pointer, { TEXT("location"), TEXT("door"), TEXT("pelvis"), TEXT("hands"), TEXT("feet"), TEXT("exits"), TEXT("hidden"), TEXT("kind"), TEXT("weaponArc") },
				{ TEXT("location") })
			|| !P.Vector(Seat->TryGetField(TEXT("location")), Pointer + TEXT("/location"), TEXT("passengerSeat/location/*"), D.PassengerSeatLocation)
			|| !ReadVehicleWeaponArc(P, Seat, Pointer, TEXT("passengerSeat"), D.PassengerSeatWeaponArc)
			|| !ReadVehicleSeatKind(P, Seat, Pointer, D.PassengerSeatKind)
			|| (Seat->HasField(TEXT("hidden")) && !P.Bool(Seat, Pointer, TEXT("hidden"), D.bPassengerSeatHidden))
			|| (Seat->HasField(TEXT("door")) && !ReadVehicleHinge(P, Seat, Pointer, TEXT("door"), TEXT("passengerSeat/door"), D.PassengerSeatDoor))
			|| !ReadVehicleSeatContacts(P, Seat, Pointer, TEXT("passengerSeat"), D.PassengerSeatContacts))
		{
			return;
		}
		D.bPassengerSeat = true;
	}

	/** The resolved trunk: exactly its keys, its lid, where to stand to open it and the yaw the cook filled. */
	void ReadVehicleTrunk(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/trunk");
		TSharedPtr<FJsonObject> Trunk;
		if (!P.Object(Root, TEXT(""), TEXT("trunk"), Trunk)
			|| !P.Keys(Trunk, Pointer, { TEXT("lid"), TEXT("stand"), TEXT("yaw") }, { TEXT("lid"), TEXT("stand"), TEXT("yaw") })
			|| !ReadVehicleHinge(P, Trunk, Pointer, TEXT("lid"), TEXT("trunk/lid"), D.TrunkLid)
			|| !P.Vector(Trunk->TryGetField(TEXT("stand")), Pointer + TEXT("/stand"), TEXT("trunk/stand/*"), D.TrunkStand)
			|| !P.Number(Trunk, Pointer, TEXT("yaw"), TEXT("trunk/yaw"), D.TrunkYaw))
		{
			return;
		}
		D.bTrunk = true;
	}

	/**
	 * A resolved hood or rear door, at Key ("hood", "rearLeftDoor"): exactly its keys, its hinge under HingeKey ("lid", "door"), where
	 * to stand to open it and the yaw the cook filled, within Key's ranges. Out is left unset when it does not read.
	 */
	void ReadVehicleOpening(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, const TCHAR* Key, const TCHAR* HingeKey, FMantleVehicleOpeningDesc& Out)
	{
		const FString Pointer = FString(TEXT("/")) + Key;
		const FString RangePath = Key;
		TSharedPtr<FJsonObject> Opening;
		FMantleVehicleOpeningDesc O;
		if (!P.Object(Root, TEXT(""), Key, Opening)
			|| !P.Keys(Opening, Pointer, { HingeKey, TEXT("stand"), TEXT("yaw") }, { HingeKey, TEXT("stand"), TEXT("yaw") })
			|| !ReadVehicleHinge(P, Opening, Pointer, HingeKey, RangePath + TEXT("/") + HingeKey, O.Hinge)
			|| !P.Vector(Opening->TryGetField(TEXT("stand")), Pointer + TEXT("/stand"), *(RangePath + TEXT("/stand/*")), O.Stand)
			|| !P.Number(Opening, Pointer, TEXT("yaw"), *(RangePath + TEXT("/yaw")), O.Yaw))
		{
			return;
		}
		O.bSet = true;
		Out = O;
	}

	/** The resolved horn: exactly its key, its sound an uploaded id (never Mantle's built-in horn, which is what a car without one plays). */
	void ReadVehicleHorn(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/horn");
		TSharedPtr<FJsonObject> Horn;
		FString Sound;
		if (!P.Object(Root, TEXT(""), TEXT("horn"), Horn) || !P.Keys(Horn, Pointer, { TEXT("sound") }, { TEXT("sound") }))
		{
			return;
		}
		if (!Horn->TryGetStringField(TEXT("sound"), Sound) || !IsUploadedAssetId(Sound))
		{
			P.Fail(Pointer + TEXT("/sound"), TEXT("must be an uploaded sound's id"));
			return;
		}
		D.HornSound = Sound;
	}

	/**
	 * The resolved document's parts: each with exactly the part's keys, its mesh an uploaded id, its transform
	 * the cook filled (a unit quaternion, no axis of its scale near 0), and its materials, when it lists any, uploaded ids or
	 * null. Whether its bone is the body's is Read's to check, with the body.
	 */
	void ReadVehicleParts(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
		if (!P.Array(Root->TryGetField(TEXT("parts")), TEXT("/parts"), 1, FMantleVehicleLimits::MaxParts, Parts))
		{
			return;
		}
		for (int32 Index = 0; Index < Parts->Num() && P.Ok(); ++Index)
		{
			const FString Pointer = FString::Printf(TEXT("/parts/%d"), Index);
			const TSharedPtr<FJsonValue>& Value = (*Parts)[Index];
			const TSharedPtr<FJsonObject> Part = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Part.IsValid())
			{
				P.Fail(Pointer, TEXT("must be an object"));
				break;
			}
			if (!P.Keys(Part, Pointer, { TEXT("mesh"), TEXT("bone"), TEXT("location"), TEXT("rotation"), TEXT("scale"), TEXT("materials"), TEXT("paintSlots"), TEXT("layerSlots") },
				{ TEXT("mesh"), TEXT("bone"), TEXT("location"), TEXT("rotation"), TEXT("scale") }))
			{
				break;
			}
			FMantleVehiclePartDesc Desc;
			if (!Part->TryGetStringField(TEXT("mesh"), Desc.Mesh) || !IsUploadedAssetId(Desc.Mesh))
			{
				P.Fail(Pointer + TEXT("/mesh"), TEXT("must be an uploaded mesh's id"));
				break;
			}
			if (!ReadLinkageBone(P, Part, Pointer, TEXT("bone"), Desc.Bone))
			{
				break;
			}
			FVector Location = FVector::ZeroVector;
			FVector Scale = FVector::OneVector;
			const TArray<TSharedPtr<FJsonValue>>* Rotation = nullptr;
			if (!P.Vector(Part->TryGetField(TEXT("location")), Pointer + TEXT("/location"), TEXT("parts/*/location/*"), Location)
				|| !P.Vector(Part->TryGetField(TEXT("scale")), Pointer + TEXT("/scale"), TEXT("parts/*/scale/*"), Scale)
				|| !P.Array(Part->TryGetField(TEXT("rotation")), Pointer + TEXT("/rotation"), 4, 4, Rotation))
			{
				break;
			}
			double Quat[4] = { 0.0, 0.0, 0.0, 1.0 };
			for (int32 Axis = 0; Axis < 4 && P.Ok(); ++Axis)
			{
				P.NumberValue((*Rotation)[Axis], FString::Printf(TEXT("%s/rotation/%d"), *Pointer, Axis), TEXT("parts/*/rotation/*"), false, Quat[Axis]);
			}
			if (!P.Ok())
			{
				break;
			}
			const FQuat Turn(Quat[0], Quat[1], Quat[2], Quat[3]);
			if (FMath::Abs(Turn.Size() - 1.0) > FMantleVehicleLimits::PartRotationTolerance)
			{
				P.Fail(Pointer + TEXT("/rotation"), TEXT("is not a unit quaternion"));
				break;
			}
			if (Scale.GetAbsMin() < FMantleVehicleLimits::PartMinScale)
			{
				P.Fail(Pointer + TEXT("/scale"), TEXT("flattens the part (an axis near 0)"));
				break;
			}
			Desc.Transform = FTransform(Turn.GetNormalized(), Location, Scale);
			if (Part->HasField(TEXT("materials")))
			{
				const TArray<TSharedPtr<FJsonValue>>* Materials = nullptr;
				if (!P.Array(Part->TryGetField(TEXT("materials")), Pointer + TEXT("/materials"), 0, FMantleVehicleLimits::MaxPartMaterials, Materials))
				{
					break;
				}
				for (int32 Slot = 0; Slot < Materials->Num() && P.Ok(); ++Slot)
				{
					const TSharedPtr<FJsonValue>& Entry = (*Materials)[Slot];
					FString Id;
					if (!Entry.IsValid() || Entry->IsNull())
					{
						Desc.Materials.Add(FString());
					}
					else if (Entry->TryGetString(Id) && IsVehicleMaterialId(Id))
					{
						Desc.Materials.Add(Id);
					}
					else
					{
						P.Fail(FString::Printf(TEXT("%s/materials/%d"), *Pointer, Slot), TEXT("must be an uploaded or built-in material's id or null"));
					}
				}
			}
			// The slots drawn with the vehicle's paint: each a slot index, once.
			if (P.Ok() && Part->HasField(TEXT("paintSlots")))
			{
				const TArray<TSharedPtr<FJsonValue>>* Painted = nullptr;
				if (!P.Array(Part->TryGetField(TEXT("paintSlots")), Pointer + TEXT("/paintSlots"), 1, FMantleVehicleLimits::MaxPartMaterials, Painted))
				{
					break;
				}
				for (int32 Entry = 0; Entry < Painted->Num() && P.Ok(); ++Entry)
				{
					double Slot = 0.0;
					const FString SlotPointer = FString::Printf(TEXT("%s/paintSlots/%d"), *Pointer, Entry);
					if (P.NumberValue((*Painted)[Entry], SlotPointer, TEXT("parts/*/paintSlots/*"), true, Slot))
					{
						if (Desc.PaintSlots.Contains(static_cast<int32>(Slot)))
						{
							P.Fail(SlotPointer, TEXT("names a slot twice"));
						}
						Desc.PaintSlots.Add(static_cast<int32>(Slot));
					}
				}
			}
			// The slots drawn with one of the paint's other layers: each layer once, each slot an index.
			if (P.Ok() && Part->HasField(TEXT("layerSlots")))
			{
				const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
				if (!P.Array(Part->TryGetField(TEXT("layerSlots")), Pointer + TEXT("/layerSlots"), 1, 4, Layers))
				{
					break;
				}
				for (int32 Entry = 0; Entry < Layers->Num() && P.Ok(); ++Entry)
				{
					const FString LayerPointer = FString::Printf(TEXT("%s/layerSlots/%d"), *Pointer, Entry);
					const TSharedPtr<FJsonObject>* Object = nullptr;
					if (!(*Layers)[Entry].IsValid() || !(*Layers)[Entry]->TryGetObject(Object) || !Object || !Object->IsValid())
					{
						P.Fail(LayerPointer, TEXT("must be an object"));
						break;
					}
					if (!P.Keys(*Object, LayerPointer, { TEXT("layer"), TEXT("slots") }, { TEXT("layer"), TEXT("slots") }))
					{
						break;
					}
					FMantleVehiclePartLayerSlotsDesc Layer;
					if (!(*Object)->TryGetStringField(TEXT("layer"), Layer.Layer) || !FMantleVehiclePaintNames::IsLayer(Layer.Layer)
						|| Desc.LayerSlots.ContainsByPredicate([&Layer](const FMantleVehiclePartLayerSlotsDesc& Seen) { return Seen.Layer == Layer.Layer; }))
					{
						P.Fail(LayerPointer + TEXT("/layer"), TEXT("must be secondary, wheels, interior or dashboard, each once"));
						break;
					}
					const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
					if (!P.Array((*Object)->TryGetField(TEXT("slots")), LayerPointer + TEXT("/slots"), 1, FMantleVehicleLimits::MaxPartMaterials, Slots))
					{
						break;
					}
					for (int32 Slot = 0; Slot < Slots->Num() && P.Ok(); ++Slot)
					{
						double SlotIndex = 0.0;
						const FString SlotPointer = FString::Printf(TEXT("%s/slots/%d"), *LayerPointer, Slot);
						if (P.NumberValue((*Slots)[Slot], SlotPointer, TEXT("parts/*/layerSlots/*/slots/*"), true, SlotIndex))
						{
							if (Layer.Slots.Contains(static_cast<int32>(SlotIndex)))
							{
								P.Fail(SlotPointer, TEXT("names a slot twice"));
							}
							Layer.Slots.Add(static_cast<int32>(SlotIndex));
						}
					}
					Desc.LayerSlots.Add(MoveTemp(Layer));
				}
			}
			if (!P.Ok())
			{
				break;
			}
			D.Parts.Add(MoveTemp(Desc));
		}
	}

	// ---- the movement type, its blocks, the seat kinds and the rider -------------------------------------------------------------

	/**
	 * A grip ($defs.grip) at Parent's Key: exactly its keys, its location within RangePath's ranges ("flight/pilotGrips/left") and the bone it
	 * moves with when it names one. Whether the bone is the body's is ResolveMovementBones'.
	 */
	bool ReadVehicleGrip(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Parent, const FString& ParentPointer, const TCHAR* Key,
		const FString& RangePath, FMantleVehicleGripDesc& Out)
	{
		const FString Pointer = ParentPointer + TEXT("/") + Key;
		const FString LocationRange = RangePath + TEXT("/location/*");
		TSharedPtr<FJsonObject> Grip;
		FMantleVehicleGripDesc G;
		if (!P.Object(Parent, ParentPointer, Key, Grip)
			|| !P.Keys(Grip, Pointer, { TEXT("bone"), TEXT("location") }, { TEXT("location") })
			|| !P.Vector(Grip->TryGetField(TEXT("location")), Pointer + TEXT("/location"), *LocationRange, G.Location)
			|| (Grip->HasField(TEXT("bone")) && !ReadLinkageBone(P, Grip, Pointer, TEXT("bone"), G.Bone)))
		{
			return false;
		}
		Out = G;
		return true;
	}

	/** A left grip and a right one ($defs.gripPair), both required, within RangePath's ranges ("flight/pilotGrips"). */
	bool ReadVehicleGripPair(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Parent, const FString& ParentPointer, const TCHAR* Key,
		const FString& RangePath, FMantleVehicleGripPairDesc& Out)
	{
		const FString Pointer = ParentPointer + TEXT("/") + Key;
		TSharedPtr<FJsonObject> Pair;
		return P.Object(Parent, ParentPointer, Key, Pair)
			&& P.Keys(Pair, Pointer, { TEXT("left"), TEXT("right") }, { TEXT("left"), TEXT("right") })
			&& ReadVehicleGrip(P, Pair, Pointer, TEXT("left"), RangePath + TEXT("/left"), Out.Left)
			&& ReadVehicleGrip(P, Pair, Pointer, TEXT("right"), RangePath + TEXT("/right"), Out.Right);
	}

	/** A direction or an axis at Obj's Key: three numbers within RangePath's range (a slash and a star are added), pointing somewhere. A missing key keeps Out. */
	bool ReadVehicleDirection(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* Key, const FString& RangePath,
		FVector& Out)
	{
		if (!Obj->HasField(Key))
		{
			return true;
		}
		FVector Direction = FVector::ZeroVector;
		if (!P.Vector(Obj->TryGetField(Key), Pointer + TEXT("/") + Key, *(RangePath + TEXT("/*")), Direction))
		{
			return false;
		}
		if (Direction.Size() < FMantleVehicleLimits::DirectionMinLength)
		{
			return P.Fail(Pointer + TEXT("/") + Key, FString::Printf(TEXT("has length %.3f, so it points nowhere (at least %g)"), Direction.Size(),
				FMantleVehicleLimits::DirectionMinLength));
		}
		Out = Direction;
		return true;
	}

	/** A bone name the object may leave out (a reference or a posed bone: the block's rules say which). */
	bool ReadVehicleOptionalBone(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, FName& Out)
	{
		return !Obj->HasField(TEXT("bone")) || ReadLinkageBone(P, Obj, Pointer, TEXT("bone"), Out);
	}

	/** A block's spin bones ($defs.spinBone), 0 to MaxSpinBones, each a bone, an axis and a speed, no bone twice. Block is "flight" or "helicopter". */
	bool ReadVehicleSpinBones(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& BlockObject, const TCHAR* Block, TArray<FMantleVehicleSpinBoneDesc>& Out)
	{
		if (!BlockObject->HasField(TEXT("spinBones")))
		{
			return true;
		}
		const FString Pointer = FString(TEXT("/")) + Block + TEXT("/spinBones");
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!P.Array(BlockObject->TryGetField(TEXT("spinBones")), Pointer, 0, FMantleVehicleLimits::MaxSpinBones, Items))
		{
			return false;
		}
		for (int32 Index = 0; Index < Items->Num(); ++Index)
		{
			const FString ItemPointer = FString::Printf(TEXT("%s/%d"), *Pointer, Index);
			const TSharedPtr<FJsonValue>& Value = (*Items)[Index];
			const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Item.IsValid())
			{
				return P.Fail(ItemPointer, TEXT("must be an object"));
			}
			FMantleVehicleSpinBoneDesc Spin;
			if (!P.Keys(Item, ItemPointer, { TEXT("bone"), TEXT("axis"), TEXT("rpm") }, { TEXT("bone"), TEXT("axis"), TEXT("rpm") })
				|| !ReadLinkageBone(P, Item, ItemPointer, TEXT("bone"), Spin.Bone)
				|| !ReadVehicleDirection(P, Item, ItemPointer, TEXT("axis"), FString::Printf(TEXT("%s/spinBones/*/axis"), Block), Spin.Axis)
				|| !P.Number(Item, ItemPointer, TEXT("rpm"), *FString::Printf(TEXT("%s/spinBones/*/rpm"), Block), Spin.Rpm))
			{
				return false;
			}
			for (int32 Before = 0; Before < Out.Num(); ++Before)
			{
				// FName compares without regard to case, as the body's bone names do.
				if (Out[Before].Bone == Spin.Bone)
				{
					return P.Fail(ItemPointer + TEXT("/bone"), FString::Printf(TEXT("is %s, spinBones/%d's bone too; each spinning bone has its own"),
						*Spin.Bone.ToString(), Before));
				}
			}
			Out.Add(Spin);
		}
		return true;
	}

	/** The enum a string key names: Names[i] is the string of the i-th value. The key must be there, a string, and one of Names. */
	bool ReadVehicleEnumName(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* Key,
		TConstArrayView<const TCHAR*> Names, int32& OutIndex)
	{
		FString Text;
		if (Obj->TryGetStringField(Key, Text))
		{
			for (int32 Index = 0; Index < Names.Num(); ++Index)
			{
				if (Text.Equals(Names[Index], ESearchCase::CaseSensitive))
				{
					OutIndex = Index;
					return true;
				}
			}
		}
		FString Choices;
		for (const TCHAR* Name : Names)
		{
			Choices += (Choices.IsEmpty() ? TEXT("") : TEXT(", ")) + FString(Name);
		}
		return P.Fail(Pointer + TEXT("/") + Key, FString::Printf(TEXT("must be one of %s"), *Choices));
	}

	/** A flight or helicopter block's aerofoils (BlockName "flight" or "helicopter"), MinItems to MaxAerofoils of them; an absent array is none when MinItems is 0. */
	bool ReadVehicleAerofoils(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Block, const FString& Pointer, const FString& BlockName, const int32 MinItems,
		TArray<FMantleVehicleAerofoilDesc>& Out)
	{
		if (MinItems == 0 && !Block->HasField(TEXT("aerofoils")))
		{
			return true;
		}
		const TArray<TSharedPtr<FJsonValue>>* Aerofoils = nullptr;
		if (!P.Array(Block->TryGetField(TEXT("aerofoils")), Pointer + TEXT("/aerofoils"), MinItems, FMantleVehicleLimits::MaxAerofoils, Aerofoils))
		{
			return false;
		}
		static const TCHAR* const Kinds[] = { TEXT("fixed"), TEXT("wing"), TEXT("elevator"), TEXT("rudder") };
		for (int32 Index = 0; Index < Aerofoils->Num(); ++Index)
		{
			const FString ItemPointer = FString::Printf(TEXT("%s/aerofoils/%d"), *Pointer, Index);
			const TSharedPtr<FJsonValue>& Value = (*Aerofoils)[Index];
			const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Item.IsValid())
			{
				P.Fail(ItemPointer, TEXT("must be an object"));
				return false;
			}
			FMantleVehicleAerofoilDesc A;
			int32 Kind = 0;
			if (!P.Keys(Item, ItemPointer,
					{ TEXT("bone"), TEXT("location"), TEXT("type"), TEXT("mirror"), TEXT("area"), TEXT("camber"), TEXT("maxControlAngle"), TEXT("stallAngle"),
				  TEXT("maxLift"), TEXT("aspectRatio") },
					{ TEXT("location"), TEXT("type"), TEXT("area") })
				|| !ReadVehicleOptionalBone(P, Item, ItemPointer, A.Bone)
				|| !P.Vector(Item->TryGetField(TEXT("location")), ItemPointer + TEXT("/location"), *(BlockName + TEXT("/aerofoils/*/location/*")), A.Location)
				|| !ReadVehicleEnumName(P, Item, ItemPointer, TEXT("type"), Kinds, Kind)
				|| (Item->HasField(TEXT("mirror")) && !P.Bool(Item, ItemPointer, TEXT("mirror"), A.bMirror))
				|| !P.Number(Item, ItemPointer, TEXT("area"), *(BlockName + TEXT("/aerofoils/*/area")), A.AreaM2)
				|| !P.OptNumber(Item, ItemPointer, TEXT("camber"), *(BlockName + TEXT("/aerofoils/*/camber")), A.Camber)
				|| !P.OptNumber(Item, ItemPointer, TEXT("maxControlAngle"), *(BlockName + TEXT("/aerofoils/*/maxControlAngle")), A.MaxControlAngle)
				|| !P.OptNumber(Item, ItemPointer, TEXT("stallAngle"), *(BlockName + TEXT("/aerofoils/*/stallAngle")), A.StallAngle)
				|| !P.OptNumber(Item, ItemPointer, TEXT("maxLift"), *(BlockName + TEXT("/aerofoils/*/maxLift")), A.MaxLift)
				|| !P.OptNumber(Item, ItemPointer, TEXT("aspectRatio"), *(BlockName + TEXT("/aerofoils/*/aspectRatio")), A.AspectRatio))
			{
				return false;
			}
			A.Type = static_cast<EMantleVehicleAerofoilKind>(Kind);
			Out.Add(A);
		}
		return true;
	}

	/** A plane's flight block: exactly its keys, aerofoils, thrusters and spin bones within their caps and ranges, the optional numbers the contract's defaults. */
	void ReadVehicleFlight(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/flight");
		TSharedPtr<FJsonObject> Block;
		FMantleVehicleFlightDesc F;
		if (!P.Object(Root, TEXT(""), TEXT("flight"), Block)
			|| !P.Keys(Block, Pointer,
				{ TEXT("airSpeedLimit"), TEXT("cruiseThrottle"), TEXT("pitchAuthority"), TEXT("throttleLeverRate"), TEXT("linearDamping"), TEXT("angularDamping"),
				  TEXT("spoolTime"), TEXT("assists"), TEXT("aerofoils"), TEXT("thrusters"), TEXT("spinBones"), TEXT("pilotGrips") },
				{ TEXT("airSpeedLimit"), TEXT("aerofoils"), TEXT("thrusters") })
			|| !P.Number(Block, Pointer, TEXT("airSpeedLimit"), TEXT("flight/airSpeedLimit"), F.AirSpeedLimit)
			|| !P.OptNumber(Block, Pointer, TEXT("cruiseThrottle"), TEXT("flight/cruiseThrottle"), F.CruiseThrottle)
			|| !P.OptNumber(Block, Pointer, TEXT("pitchAuthority"), TEXT("flight/pitchAuthority"), F.PitchAuthority)
			|| !P.OptNumber(Block, Pointer, TEXT("throttleLeverRate"), TEXT("flight/throttleLeverRate"), F.ThrottleLeverRate)
			|| !P.OptNumber(Block, Pointer, TEXT("linearDamping"), TEXT("flight/linearDamping"), F.LinearDamping)
			|| !P.OptNumber(Block, Pointer, TEXT("angularDamping"), TEXT("flight/angularDamping"), F.AngularDamping)
			|| !P.OptNumber(Block, Pointer, TEXT("spoolTime"), TEXT("flight/spoolTime"), F.SpoolTime))
		{
			return;
		}
		// The player's assists (#379): each optional, absent on.
		if (Block->HasField(TEXT("assists")))
		{
			TSharedPtr<FJsonObject> Assists;
			const FString AssistsPointer = Pointer + TEXT("/assists");
			if (!P.Object(Block, Pointer, TEXT("assists"), Assists)
				|| !P.Keys(Assists, AssistsPointer, { TEXT("stallProtection"), TEXT("coordinatedTurns") }, {})
				|| (Assists->HasField(TEXT("stallProtection")) && !P.Bool(Assists, AssistsPointer, TEXT("stallProtection"), F.bStallProtection))
				|| (Assists->HasField(TEXT("coordinatedTurns")) && !P.Bool(Assists, AssistsPointer, TEXT("coordinatedTurns"), F.bCoordinatedTurns)))
			{
				return;
			}
		}

		if (!ReadVehicleAerofoils(P, Block, Pointer, TEXT("flight"), 1, F.Aerofoils))
		{
			return;
		}

		const TArray<TSharedPtr<FJsonValue>>* Thrusters = nullptr;
		if (!P.Array(Block->TryGetField(TEXT("thrusters")), Pointer + TEXT("/thrusters"), 1, FMantleVehicleLimits::MaxThrusters, Thrusters))
		{
			return;
		}
		for (int32 Index = 0; Index < Thrusters->Num(); ++Index)
		{
			const FString ItemPointer = FString::Printf(TEXT("%s/thrusters/%d"), *Pointer, Index);
			const TSharedPtr<FJsonValue>& Value = (*Thrusters)[Index];
			const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Item.IsValid())
			{
				P.Fail(ItemPointer, TEXT("must be an object"));
				return;
			}
			FMantleVehicleThrusterDesc T;
			if (!P.Keys(Item, ItemPointer, { TEXT("bone"), TEXT("location"), TEXT("direction"), TEXT("maxThrust"), TEXT("power"), TEXT("afterburnerThrust") },
					{ TEXT("location"), TEXT("maxThrust") })
				|| !ReadVehicleOptionalBone(P, Item, ItemPointer, T.Bone)
				|| !P.Vector(Item->TryGetField(TEXT("location")), ItemPointer + TEXT("/location"), TEXT("flight/thrusters/*/location/*"), T.Location)
				|| !ReadVehicleDirection(P, Item, ItemPointer, TEXT("direction"), TEXT("flight/thrusters/*/direction"), T.Direction)
				|| !P.Number(Item, ItemPointer, TEXT("maxThrust"), TEXT("flight/thrusters/*/maxThrust"), T.MaxThrustNewtons)
				|| !P.OptNumber(Item, ItemPointer, TEXT("power"), TEXT("flight/thrusters/*/power"), T.PowerKw)
				|| !P.OptNumber(Item, ItemPointer, TEXT("afterburnerThrust"), TEXT("flight/thrusters/*/afterburnerThrust"), T.AfterburnerNewtons))
			{
				return;
			}
			F.Thrusters.Add(T);
		}
		if (!ReadVehicleSpinBones(P, Block, TEXT("flight"), F.SpinBones))
		{
			return;
		}
		if (Block->HasField(TEXT("pilotGrips")))
		{
			if (!ReadVehicleGripPair(P, Block, Pointer, TEXT("pilotGrips"), TEXT("flight/pilotGrips"), F.PilotGrips))
			{
				return;
			}
			F.bPilotGrips = true;
		}
		D.Flight = MoveTemp(F);
	}

	/** A helicopter's block: exactly its keys, its rotors and spin bones within their caps and ranges, the optional numbers the contract's defaults. */
	void ReadVehicleHelicopter(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/helicopter");
		TSharedPtr<FJsonObject> Block;
		FMantleVehicleHelicopterDesc H;
		const TArray<TSharedPtr<FJsonValue>>* Rotors = nullptr;
		if (!P.Object(Root, TEXT(""), TEXT("helicopter"), Block)
			|| !P.Keys(Block, Pointer,
				{ TEXT("airSpeedLimit"), TEXT("hoverCollective"), TEXT("throttleLeverRate"), TEXT("linearDamping"), TEXT("angularDamping"), TEXT("rotors"),
				  TEXT("spinBones"), TEXT("pilotGrips"), TEXT("heightHold"), TEXT("yawHold"), TEXT("aerofoils") },
				{ TEXT("airSpeedLimit"), TEXT("hoverCollective"), TEXT("rotors") })
			|| !P.Number(Block, Pointer, TEXT("airSpeedLimit"), TEXT("helicopter/airSpeedLimit"), H.AirSpeedLimit)
			|| !P.Number(Block, Pointer, TEXT("hoverCollective"), TEXT("helicopter/hoverCollective"), H.HoverCollective)
			|| !P.OptNumber(Block, Pointer, TEXT("throttleLeverRate"), TEXT("helicopter/throttleLeverRate"), H.ThrottleLeverRate)
			|| !P.OptNumber(Block, Pointer, TEXT("linearDamping"), TEXT("helicopter/linearDamping"), H.LinearDamping)
			|| !P.OptNumber(Block, Pointer, TEXT("angularDamping"), TEXT("helicopter/angularDamping"), H.AngularDamping)
			|| (Block->HasField(TEXT("heightHold")) && !P.Bool(Block, Pointer, TEXT("heightHold"), H.bHeightHold))
			|| (Block->HasField(TEXT("yawHold")) && !P.Bool(Block, Pointer, TEXT("yawHold"), H.bYawHold))
			|| !ReadVehicleAerofoils(P, Block, Pointer, TEXT("helicopter"), 0, H.Aerofoils)
			|| !P.Array(Block->TryGetField(TEXT("rotors")), Pointer + TEXT("/rotors"), 1, FMantleVehicleLimits::MaxRotors, Rotors))
		{
			return;
		}
		for (int32 Index = 0; Index < Rotors->Num(); ++Index)
		{
			const FString ItemPointer = FString::Printf(TEXT("%s/rotors/%d"), *Pointer, Index);
			const TSharedPtr<FJsonValue>& Value = (*Rotors)[Index];
			const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Item.IsValid())
			{
				P.Fail(ItemPointer, TEXT("must be an object"));
				return;
			}
			FMantleVehicleRotorDesc R;
			if (!P.Keys(Item, ItemPointer,
					{ TEXT("bone"), TEXT("location"), TEXT("axis"), TEXT("maxThrust"), TEXT("diameter"), TEXT("pitchAcceleration"), TEXT("rollAcceleration"), TEXT("yawAcceleration"),
					  TEXT("stabilityAssist"), TEXT("stabilityStiffness"), TEXT("stabilityDamping"), TEXT("stabilityMaxAcceleration") },
					{ TEXT("location"), TEXT("maxThrust") })
				|| !ReadVehicleOptionalBone(P, Item, ItemPointer, R.Bone)
				|| !P.Vector(Item->TryGetField(TEXT("location")), ItemPointer + TEXT("/location"), TEXT("helicopter/rotors/*/location/*"), R.Location)
				|| !ReadVehicleDirection(P, Item, ItemPointer, TEXT("axis"), TEXT("helicopter/rotors/*/axis"), R.Axis)
				|| !P.Number(Item, ItemPointer, TEXT("maxThrust"), TEXT("helicopter/rotors/*/maxThrust"), R.MaxThrustNewtons)
				|| !P.OptNumber(Item, ItemPointer, TEXT("diameter"), TEXT("helicopter/rotors/*/diameter"), R.Diameter)
				|| !P.OptNumber(Item, ItemPointer, TEXT("pitchAcceleration"), TEXT("helicopter/rotors/*/pitchAcceleration"), R.PitchAcceleration)
				|| !P.OptNumber(Item, ItemPointer, TEXT("rollAcceleration"), TEXT("helicopter/rotors/*/rollAcceleration"), R.RollAcceleration)
				|| !P.OptNumber(Item, ItemPointer, TEXT("yawAcceleration"), TEXT("helicopter/rotors/*/yawAcceleration"), R.YawAcceleration)
				|| (Item->HasField(TEXT("stabilityAssist")) && !P.Bool(Item, ItemPointer, TEXT("stabilityAssist"), R.bStabilityAssist))
				|| !P.OptNumber(Item, ItemPointer, TEXT("stabilityStiffness"), TEXT("helicopter/rotors/*/stabilityStiffness"), R.StabilityStiffness)
				|| !P.OptNumber(Item, ItemPointer, TEXT("stabilityDamping"), TEXT("helicopter/rotors/*/stabilityDamping"), R.StabilityDamping)
				|| !P.OptNumber(Item, ItemPointer, TEXT("stabilityMaxAcceleration"), TEXT("helicopter/rotors/*/stabilityMaxAcceleration"), R.StabilityMaxAcceleration))
			{
				return;
			}
			H.Rotors.Add(R);
		}
		if (!ReadVehicleSpinBones(P, Block, TEXT("helicopter"), H.SpinBones))
		{
			return;
		}
		if (Block->HasField(TEXT("pilotGrips")))
		{
			if (!ReadVehicleGripPair(P, Block, Pointer, TEXT("pilotGrips"), TEXT("helicopter/pilotGrips"), H.PilotGrips))
			{
				return;
			}
			H.bPilotGrips = true;
		}
		D.Helicopter = MoveTemp(H);
	}

	/** A hovercraft's block: exactly its keys, its pads within their caps, the fan, the optional fin and damping, and the optional numbers the contract's defaults. */
	void ReadVehicleHover(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/hover");
		TSharedPtr<FJsonObject> Block;
		FMantleVehicleHoverDesc H;
		const TArray<TSharedPtr<FJsonValue>>* Pads = nullptr;
		if (!P.Object(Root, TEXT(""), TEXT("hover"), Block)
			|| !P.Keys(Block, Pointer, { TEXT("pads"), TEXT("thruster"), TEXT("rudder"), TEXT("damping"), TEXT("angularDamping") }, { TEXT("pads"), TEXT("thruster") })
			|| !P.Array(Block->TryGetField(TEXT("pads")), Pointer + TEXT("/pads"), FMantleVehicleLimits::MinHoverPads, FMantleVehicleLimits::MaxHoverPads, Pads))
		{
			return;
		}
		for (int32 Index = 0; Index < Pads->Num(); ++Index)
		{
			const FString ItemPointer = FString::Printf(TEXT("%s/pads/%d"), *Pointer, Index);
			const TSharedPtr<FJsonValue>& Value = (*Pads)[Index];
			const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Item.IsValid())
			{
				P.Fail(ItemPointer, TEXT("must be an object"));
				return;
			}
			FMantleVehicleHoverPadDesc Pad;
			if (!P.Keys(Item, ItemPointer, { TEXT("location"), TEXT("maxRaise"), TEXT("maxDrop"), TEXT("springRate"), TEXT("springDamping") }, { TEXT("location") })
				|| !P.Vector(Item->TryGetField(TEXT("location")), ItemPointer + TEXT("/location"), TEXT("hover/pads/*/location/*"), Pad.Location)
				|| !P.OptNumber(Item, ItemPointer, TEXT("maxRaise"), TEXT("hover/pads/*/maxRaise"), Pad.MaxRaise)
				|| !P.OptNumber(Item, ItemPointer, TEXT("maxDrop"), TEXT("hover/pads/*/maxDrop"), Pad.MaxDrop)
				|| !P.OptNumber(Item, ItemPointer, TEXT("springRate"), TEXT("hover/pads/*/springRate"), Pad.SpringRate)
				|| !P.OptNumber(Item, ItemPointer, TEXT("springDamping"), TEXT("hover/pads/*/springDamping"), Pad.SpringDamping))
			{
				return;
			}
			H.Pads.Add(Pad);
		}

		TSharedPtr<FJsonObject> Fan;
		FMantleVehicleHoverThrusterDesc& T = H.Thruster;
		const FString FanPointer = Pointer + TEXT("/thruster");
		if (!P.Object(Block, Pointer, TEXT("thruster"), Fan)
			|| !P.Keys(Fan, FanPointer,
				{ TEXT("location"), TEXT("direction"), TEXT("maxThrust"), TEXT("reverseShare"), TEXT("vectorAngle"), TEXT("topSpeed"), TEXT("brakeFade") },
				{ TEXT("location"), TEXT("maxThrust") })
			|| !P.Vector(Fan->TryGetField(TEXT("location")), FanPointer + TEXT("/location"), TEXT("hover/thruster/location/*"), T.Location)
			|| !ReadVehicleDirection(P, Fan, FanPointer, TEXT("direction"), TEXT("hover/thruster/direction"), T.Direction)
			|| !P.Number(Fan, FanPointer, TEXT("maxThrust"), TEXT("hover/thruster/maxThrust"), T.MaxThrustNewtons)
			|| !P.OptNumber(Fan, FanPointer, TEXT("reverseShare"), TEXT("hover/thruster/reverseShare"), T.ReverseShare)
			|| !P.OptNumber(Fan, FanPointer, TEXT("vectorAngle"), TEXT("hover/thruster/vectorAngle"), T.VectorAngleDegrees)
			|| !P.OptNumber(Fan, FanPointer, TEXT("topSpeed"), TEXT("hover/thruster/topSpeed"), T.TopSpeedCmPerSec)
			|| !P.OptNumber(Fan, FanPointer, TEXT("brakeFade"), TEXT("hover/thruster/brakeFade"), T.BrakeFadeCmPerSec))
		{
			return;
		}

		if (Block->HasField(TEXT("rudder")))
		{
			TSharedPtr<FJsonObject> Fin;
			FMantleVehicleHoverRudderDesc& R = H.Rudder;
			const FString FinPointer = Pointer + TEXT("/rudder");
			if (!P.Object(Block, Pointer, TEXT("rudder"), Fin)
				|| !P.Keys(Fin, FinPointer, { TEXT("location"), TEXT("area"), TEXT("camber"), TEXT("maxControlAngle"), TEXT("stallAngle") },
					{ TEXT("location"), TEXT("area"), TEXT("maxControlAngle"), TEXT("stallAngle") })
				|| !P.Vector(Fin->TryGetField(TEXT("location")), FinPointer + TEXT("/location"), TEXT("hover/rudder/location/*"), R.Location)
				|| !P.Number(Fin, FinPointer, TEXT("area"), TEXT("hover/rudder/area"), R.AreaM2)
				|| !P.OptNumber(Fin, FinPointer, TEXT("camber"), TEXT("hover/rudder/camber"), R.Camber)
				|| !P.Number(Fin, FinPointer, TEXT("maxControlAngle"), TEXT("hover/rudder/maxControlAngle"), R.MaxControlAngle)
				|| !P.Number(Fin, FinPointer, TEXT("stallAngle"), TEXT("hover/rudder/stallAngle"), R.StallAngle))
			{
				return;
			}
			H.bRudder = true;
		}
		if (Block->HasField(TEXT("damping")))
		{
			TSharedPtr<FJsonObject> Damping;
			FMantleVehicleHoverDampingDesc& M = H.Damping;
			const FString DampingPointer = Pointer + TEXT("/damping");
			if (!P.Object(Block, Pointer, TEXT("damping"), Damping)
				|| !P.Keys(Damping, DampingPointer,
					{ TEXT("lateralPerSecond"), TEXT("maxLateralAccel"), TEXT("yawPerSecond"), TEXT("maxYawAccel"), TEXT("skirtBrakePerSecond"), TEXT("maxSkirtBrakeAccel") }, {})
				|| !P.OptNumber(Damping, DampingPointer, TEXT("lateralPerSecond"), TEXT("hover/damping/lateralPerSecond"), M.LateralPerSecond)
				|| !P.OptNumber(Damping, DampingPointer, TEXT("maxLateralAccel"), TEXT("hover/damping/maxLateralAccel"), M.MaxLateralAccel)
				|| !P.OptNumber(Damping, DampingPointer, TEXT("yawPerSecond"), TEXT("hover/damping/yawPerSecond"), M.YawPerSecond)
				|| !P.OptNumber(Damping, DampingPointer, TEXT("maxYawAccel"), TEXT("hover/damping/maxYawAccel"), M.MaxYawAccelDegrees)
				|| !P.OptNumber(Damping, DampingPointer, TEXT("skirtBrakePerSecond"), TEXT("hover/damping/skirtBrakePerSecond"), M.SkirtBrakePerSecond)
				|| !P.OptNumber(Damping, DampingPointer, TEXT("maxSkirtBrakeAccel"), TEXT("hover/damping/maxSkirtBrakeAccel"), M.MaxSkirtBrakeAccel))
			{
				return;
			}
		}
		if (!P.OptNumber(Block, Pointer, TEXT("angularDamping"), TEXT("hover/angularDamping"), H.AngularDamping))
		{
			return;
		}
		D.Hover = MoveTemp(H);
	}

	/** A hitch or coupler object (#446): exactly type and location, both required; type fifthWheel or ball. */
	bool ReadVehicleHitchObject(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Obj, const FString& Pointer, const TCHAR* RangePrefix, FMantleVehicleHitchDesc& Out)
	{
		static const TCHAR* const Kinds[] = { TEXT("fifthWheel"), TEXT("ball") };
		int32 Kind = 0;
		const FString LocationRange = FString(RangePrefix) + TEXT("/location/*");
		if (!P.Keys(Obj, Pointer, { TEXT("type"), TEXT("location") }, { TEXT("type"), TEXT("location") })
			|| !ReadVehicleEnumName(P, Obj, Pointer, TEXT("type"), Kinds, Kind)
			|| !P.Vector(Obj->TryGetField(TEXT("location")), Pointer + TEXT("/location"), *LocationRange, Out.Location))
		{
			return false;
		}
		Out.Kind = static_cast<EMantleVehicleHitchKind>(Kind);
		return true;
	}

	/** A trailer's block: exactly its keys, the coupler required, the landing gear box and the cargo optional. */
	void ReadVehicleTrailer(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/trailer");
		TSharedPtr<FJsonObject> Block;
		TSharedPtr<FJsonObject> Coupler;
		FMantleVehicleTrailerDesc T;
		if (!P.Object(Root, TEXT(""), TEXT("trailer"), Block)
			|| !P.Keys(Block, Pointer, { TEXT("coupler"), TEXT("landingGear"), TEXT("cargo") }, { TEXT("coupler") })
			|| !P.Object(Block, Pointer, TEXT("coupler"), Coupler)
			|| !ReadVehicleHitchObject(P, Coupler, Pointer + TEXT("/coupler"), TEXT("trailer/coupler"), T.Coupler))
		{
			return;
		}
		if (Block->HasField(TEXT("landingGear")))
		{
			TSharedPtr<FJsonObject> Gear;
			const FString GearPointer = Pointer + TEXT("/landingGear");
			if (!P.Object(Block, Pointer, TEXT("landingGear"), Gear)
				|| !P.Keys(Gear, GearPointer, { TEXT("center"), TEXT("extent") }, { TEXT("center"), TEXT("extent") })
				|| !P.Vector(Gear->TryGetField(TEXT("center")), GearPointer + TEXT("/center"), TEXT("trailer/landingGear/center/*"), T.LandingGearCenter)
				|| !P.Vector(Gear->TryGetField(TEXT("extent")), GearPointer + TEXT("/extent"), TEXT("trailer/landingGear/extent/*"), T.LandingGearExtent))
			{
				return;
			}
			T.bLandingGear = true;
		}
		if (Block->HasField(TEXT("cargo")))
		{
			TSharedPtr<FJsonObject> Cargo;
			const FString CargoPointer = Pointer + TEXT("/cargo");
			if (!P.Object(Block, Pointer, TEXT("cargo"), Cargo)
				|| !P.Keys(Cargo, CargoPointer, { TEXT("maxLoad"), TEXT("location") }, {})
				|| !P.OptNumber(Cargo, CargoPointer, TEXT("maxLoad"), TEXT("trailer/cargo/maxLoad"), T.MaxCargoKg))
			{
				return;
			}
			if (Cargo->HasField(TEXT("location")))
			{
				if (!P.Vector(Cargo->TryGetField(TEXT("location")), CargoPointer + TEXT("/location"), TEXT("trailer/cargo/location/*"), T.CargoLocation))
				{
					return;
				}
				T.bCargoLocation = true;
			}
		}
		D.Trailer = MoveTemp(T);
	}

	/** A towing vehicle's hitch: a wheeled or tracked vehicle's only, so a trailer can't tow another (one trailer per vehicle). */
	void ReadVehicleHitch(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		if (D.MovementType != EMantleVehicleMovementKind::Wheeled && D.MovementType != EMantleVehicleMovementKind::Tracked)
		{
			P.Fail(TEXT("/hitch"), TEXT("is only for a wheeled or tracked vehicle: a trailer, plane, helicopter, hovercraft or boat tows nothing"));
			return;
		}
		TSharedPtr<FJsonObject> Block;
		FMantleVehicleHitchDesc Hitch;
		if (P.Object(Root, TEXT(""), TEXT("hitch"), Block) && ReadVehicleHitchObject(P, Block, TEXT("/hitch"), TEXT("hitch"), Hitch))
		{
			D.bHitch = true;
			D.Hitch = Hitch;
		}
	}

	/**
	 * A boat's block (#15): its hull, the optional planing speed, its drive (a propeller or a jet), the optional rudder and angular damping, and the optional
	 * numbers the contract's defaults.
	 */
	void ReadVehicleBoat(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/boat");
		TSharedPtr<FJsonObject> Block;
		FMantleVehicleBoatDesc B;
		if (!P.Object(Root, TEXT(""), TEXT("boat"), Block)
			|| !P.Keys(Block, Pointer, { TEXT("hull"), TEXT("planingSpeed"), TEXT("propulsion"), TEXT("rudder"), TEXT("angularDamping") },
				{ TEXT("hull"), TEXT("propulsion") }))
		{
			return;
		}

		TSharedPtr<FJsonObject> Hull;
		FMantleVehicleBoatHullDesc& H = B.Hull;
		const FString HullPointer = Pointer + TEXT("/hull");
		if (!P.Object(Block, Pointer, TEXT("hull"), Hull)
			|| !P.Keys(Hull, HullPointer,
				{ TEXT("location"), TEXT("length"), TEXT("beam"), TEXT("depth"), TEXT("deadrise"), TEXT("points"), TEXT("dragAlong"), TEXT("dragAcross"),
				  TEXT("heaveDamping") },
				{ TEXT("location"), TEXT("length"), TEXT("beam") })
			|| !P.Vector(Hull->TryGetField(TEXT("location")), HullPointer + TEXT("/location"), TEXT("boat/hull/location/*"), H.Location)
			|| !P.Number(Hull, HullPointer, TEXT("length"), TEXT("boat/hull/length"), H.Length)
			|| !P.Number(Hull, HullPointer, TEXT("beam"), TEXT("boat/hull/beam"), H.Beam)
			|| !P.OptNumber(Hull, HullPointer, TEXT("depth"), TEXT("boat/hull/depth"), H.Depth)
			|| !P.OptNumber(Hull, HullPointer, TEXT("deadrise"), TEXT("boat/hull/deadrise"), H.DeadriseDegrees)
			|| (Hull->HasField(TEXT("points")) && !P.Int(Hull, HullPointer, TEXT("points"), TEXT("boat/hull/points"), H.Points))
			|| !P.OptNumber(Hull, HullPointer, TEXT("dragAlong"), TEXT("boat/hull/dragAlong"), H.DragAlong)
			|| !P.OptNumber(Hull, HullPointer, TEXT("dragAcross"), TEXT("boat/hull/dragAcross"), H.DragAcross)
			|| !P.OptNumber(Hull, HullPointer, TEXT("heaveDamping"), TEXT("boat/hull/heaveDamping"), H.HeaveDamping))
		{
			return;
		}
		if (!P.OptNumber(Block, Pointer, TEXT("planingSpeed"), TEXT("boat/planingSpeed"), B.PlaningSpeedCmPerSec))
		{
			return;
		}

		TSharedPtr<FJsonObject> Drive;
		FMantleVehicleBoatPropulsionDesc& T = B.Propulsion;
		const FString DrivePointer = Pointer + TEXT("/propulsion");
		static const TCHAR* const DriveKinds[] = { TEXT("propeller"), TEXT("jet") };
		if (!P.Object(Block, Pointer, TEXT("propulsion"), Drive)
			|| !P.Keys(Drive, DrivePointer,
				{ TEXT("kind"), TEXT("location"), TEXT("direction"), TEXT("maxThrust"), TEXT("reverseShare"), TEXT("vectorAngle"), TEXT("topSpeed"),
				  TEXT("brakeFade"), TEXT("propWalk") },
				{ TEXT("kind"), TEXT("location"), TEXT("maxThrust") })
			|| !ReadVehicleEnumName(P, Drive, DrivePointer, TEXT("kind"), DriveKinds, T.Kind)
			|| !P.Vector(Drive->TryGetField(TEXT("location")), DrivePointer + TEXT("/location"), TEXT("boat/propulsion/location/*"), T.Location)
			|| !ReadVehicleDirection(P, Drive, DrivePointer, TEXT("direction"), TEXT("boat/propulsion/direction"), T.Direction)
			|| !P.Number(Drive, DrivePointer, TEXT("maxThrust"), TEXT("boat/propulsion/maxThrust"), T.MaxThrustNewtons)
			|| !P.OptNumber(Drive, DrivePointer, TEXT("reverseShare"), TEXT("boat/propulsion/reverseShare"), T.ReverseShare)
			|| !P.OptNumber(Drive, DrivePointer, TEXT("vectorAngle"), TEXT("boat/propulsion/vectorAngle"), T.VectorAngleDegrees)
			|| !P.OptNumber(Drive, DrivePointer, TEXT("topSpeed"), TEXT("boat/propulsion/topSpeed"), T.TopSpeedCmPerSec)
			|| !P.OptNumber(Drive, DrivePointer, TEXT("brakeFade"), TEXT("boat/propulsion/brakeFade"), T.BrakeFadeCmPerSec)
			|| !P.OptNumber(Drive, DrivePointer, TEXT("propWalk"), TEXT("boat/propulsion/propWalk"), T.PropWalk))
		{
			return;
		}
		if (T.Kind == 1 && Drive->HasField(TEXT("propWalk")))
		{
			P.Fail(DrivePointer + TEXT("/propWalk"), TEXT("is a propeller's; a jet has none"));
			return;
		}

		if (Block->HasField(TEXT("rudder")))
		{
			TSharedPtr<FJsonObject> Fin;
			FMantleVehicleBoatRudderDesc& R = B.Rudder;
			const FString FinPointer = Pointer + TEXT("/rudder");
			if (!P.Object(Block, Pointer, TEXT("rudder"), Fin)
				|| !P.Keys(Fin, FinPointer, { TEXT("location"), TEXT("area"), TEXT("maxControlAngle"), TEXT("stallAngle") },
					{ TEXT("location"), TEXT("area"), TEXT("maxControlAngle") })
				|| !P.Vector(Fin->TryGetField(TEXT("location")), FinPointer + TEXT("/location"), TEXT("boat/rudder/location/*"), R.Location)
				|| !P.Number(Fin, FinPointer, TEXT("area"), TEXT("boat/rudder/area"), R.AreaM2)
				|| !P.Number(Fin, FinPointer, TEXT("maxControlAngle"), TEXT("boat/rudder/maxControlAngle"), R.MaxControlAngle)
				|| !P.OptNumber(Fin, FinPointer, TEXT("stallAngle"), TEXT("boat/rudder/stallAngle"), R.StallAngle))
			{
				return;
			}
			B.bRudder = true;
		}
		if (!P.OptNumber(Block, Pointer, TEXT("angularDamping"), TEXT("boat/angularDamping"), B.AngularDamping))
		{
			return;
		}
		D.Boat = MoveTemp(B);
	}

	/**
	 * A tracked vehicle's block: exactly its keys, the track's width, the optional numbers the contract's defaults, and the sprockets, idlers and return
	 * rollers within their cap, each on a bone of its own. Its road wheels are the document's wheels (CheckVehicleRules has their rules).
	 */
	void ReadVehicleTracked(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/tracked");
		TSharedPtr<FJsonObject> Block;
		FMantleVehicleTrackedDesc T;
		if (!P.Object(Root, TEXT(""), TEXT("tracked"), Block)
			|| !P.Keys(Block, Pointer, { TEXT("pivotTrackSpeed"), TEXT("lateralShare"), TEXT("trackWidth"), TEXT("padPitch"), TEXT("rollers") }, { TEXT("trackWidth") })
			|| !P.OptNumber(Block, Pointer, TEXT("pivotTrackSpeed"), TEXT("tracked/pivotTrackSpeed"), T.PivotTrackSpeed)
			|| !P.OptNumber(Block, Pointer, TEXT("lateralShare"), TEXT("tracked/lateralShare"), T.LateralShare)
			|| !P.Number(Block, Pointer, TEXT("trackWidth"), TEXT("tracked/trackWidth"), T.TrackWidth)
			|| !P.OptNumber(Block, Pointer, TEXT("padPitch"), TEXT("tracked/padPitch"), T.PadPitch))
		{
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* Rollers = nullptr;
		if (Block->HasField(TEXT("rollers")) && !P.Array(Block->TryGetField(TEXT("rollers")), Pointer + TEXT("/rollers"), 0, FMantleVehicleLimits::MaxTrackRollers, Rollers))
		{
			return;
		}
		for (int32 Index = 0; Rollers && Index < Rollers->Num(); ++Index)
		{
			const FString ItemPointer = FString::Printf(TEXT("%s/rollers/%d"), *Pointer, Index);
			const TSharedPtr<FJsonValue>& Value = (*Rollers)[Index];
			const TSharedPtr<FJsonObject> Item = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Item.IsValid())
			{
				P.Fail(ItemPointer, TEXT("must be an object"));
				return;
			}
			FMantleVehicleTrackRollerDesc Roller;
			if (!P.Keys(Item, ItemPointer, { TEXT("bone"), TEXT("radius") }, { TEXT("bone"), TEXT("radius") })
				|| !ReadLinkageBone(P, Item, ItemPointer, TEXT("bone"), Roller.Bone)
				|| !P.Number(Item, ItemPointer, TEXT("radius"), TEXT("tracked/rollers/*/radius"), Roller.Radius))
			{
				return;
			}
			for (int32 Before = 0; Before < T.Rollers.Num(); ++Before)
			{
				// FName compares without regard to case, as the body's bone names do. One bone spins at one speed.
				if (T.Rollers[Before].Bone == Roller.Bone)
				{
					P.Fail(ItemPointer + TEXT("/bone"), FString::Printf(TEXT("is %s, rollers/%d's bone too; each roller has its own"), *Roller.Bone.ToString(), Before));
					return;
				}
			}
			T.Rollers.Add(Roller);
		}
		D.Tracked = MoveTemp(T);
	}

	/** A seat's kind (seat.kind or passengerSeat.kind) when it names one: car, motorcycle or pilot. */
	bool ReadVehicleSeatKind(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Seat, const FString& Pointer, EMantleVehicleSeatKind& Out)
	{
		if (!Seat->HasField(TEXT("kind")))
		{
			return true;
		}
		static const TCHAR* const Kinds[] = { TEXT("car"), TEXT("motorcycle"), TEXT("pilot") };
		int32 Kind = 0;
		if (!ReadVehicleEnumName(P, Seat, Pointer, TEXT("kind"), Kinds, Kind))
		{
			return false;
		}
		Out = static_cast<EMantleVehicleSeatKind>(Kind);
		return true;
	}

	/** The rider's rotation control: exactly its keys, an absent one 0 or false (not the definition's default), each number within its range. */
	bool ReadVehicleRotationControl(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Rider, const FString& RiderPointer, FMantleVehicleRotationControlDesc& Out)
	{
		TSharedPtr<FJsonObject> Control;
		const FString Pointer = RiderPointer + TEXT("/rotationControl");
		FMantleVehicleRotationControlDesc C;
		if (!P.Object(Rider, RiderPointer, TEXT("rotationControl"), Control)
			|| !P.Keys(Control, Pointer,
				{ TEXT("torqueControl"), TEXT("torqueRotationDamping"), TEXT("targetRotation"), TEXT("rollVsSpeed"), TEXT("rollControlScaling"), TEXT("rollMaxAngle"),
				  TEXT("pitchControlScaling"), TEXT("pitchMaxAngle"), TEXT("rotationStiffness"), TEXT("rotationDamping"), TEXT("maxAccel"),
				  TEXT("autoCenterRollStrength"), TEXT("autoCenterPitchStrength"), TEXT("autoCenterYawStrength") }, {})
			|| (Control->HasField(TEXT("torqueControl")) && !P.Bool(Control, Pointer, TEXT("torqueControl"), C.bTorqueControl))
			|| (Control->HasField(TEXT("targetRotation")) && !P.Bool(Control, Pointer, TEXT("targetRotation"), C.bTargetRotation))
			|| (Control->HasField(TEXT("rollVsSpeed")) && !P.Bool(Control, Pointer, TEXT("rollVsSpeed"), C.bRollVsSpeed))
			|| !P.OptNumber(Control, Pointer, TEXT("torqueRotationDamping"), TEXT("seat/rider/rotationControl/torqueRotationDamping"), C.TorqueRotationDamping)
			|| !P.OptNumber(Control, Pointer, TEXT("rollControlScaling"), TEXT("seat/rider/rotationControl/rollControlScaling"), C.RollControlScaling)
			|| !P.OptNumber(Control, Pointer, TEXT("rollMaxAngle"), TEXT("seat/rider/rotationControl/rollMaxAngle"), C.RollMaxAngle)
			|| !P.OptNumber(Control, Pointer, TEXT("pitchControlScaling"), TEXT("seat/rider/rotationControl/pitchControlScaling"), C.PitchControlScaling)
			|| !P.OptNumber(Control, Pointer, TEXT("pitchMaxAngle"), TEXT("seat/rider/rotationControl/pitchMaxAngle"), C.PitchMaxAngle)
			|| !P.OptNumber(Control, Pointer, TEXT("rotationStiffness"), TEXT("seat/rider/rotationControl/rotationStiffness"), C.RotationStiffness)
			|| !P.OptNumber(Control, Pointer, TEXT("rotationDamping"), TEXT("seat/rider/rotationControl/rotationDamping"), C.RotationDamping)
			|| !P.OptNumber(Control, Pointer, TEXT("maxAccel"), TEXT("seat/rider/rotationControl/maxAccel"), C.MaxAccel)
			|| !P.OptNumber(Control, Pointer, TEXT("autoCenterRollStrength"), TEXT("seat/rider/rotationControl/autoCenterRollStrength"), C.AutoCenterRollStrength)
			|| !P.OptNumber(Control, Pointer, TEXT("autoCenterPitchStrength"), TEXT("seat/rider/rotationControl/autoCenterPitchStrength"), C.AutoCenterPitchStrength)
			|| !P.OptNumber(Control, Pointer, TEXT("autoCenterYawStrength"), TEXT("seat/rider/rotationControl/autoCenterYawStrength"), C.AutoCenterYawStrength))
		{
			return false;
		}
		Out = C;
		return true;
	}

	/**
	 * #447: the pedal block. Exactly its keys, each optional with its default; the rider can't sprint weaker than it rides, and the gears shift
	 * to a cadence at least 20 rpm under the one where the push runs out (the cook's rules).
	 */
	void ReadVehiclePedal(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/pedal");
		TSharedPtr<FJsonObject> Block;
		FMantleVehiclePedalDesc Pedal;
		if (!P.Object(Root, TEXT(""), TEXT("pedal"), Block)
			|| !P.Keys(Block, Pointer, { TEXT("riderPower"), TEXT("sprintPower"), TEXT("sprintReserve"), TEXT("maxCadence"), TEXT("cadence") }, {})
			|| !P.OptNumber(Block, Pointer, TEXT("riderPower"), TEXT("pedal/riderPower"), Pedal.RiderPower)
			|| !P.OptNumber(Block, Pointer, TEXT("sprintPower"), TEXT("pedal/sprintPower"), Pedal.SprintPower)
			|| !P.OptNumber(Block, Pointer, TEXT("sprintReserve"), TEXT("pedal/sprintReserve"), Pedal.SprintReserve)
			|| !P.OptNumber(Block, Pointer, TEXT("maxCadence"), TEXT("pedal/maxCadence"), Pedal.MaxCadence)
			|| !P.OptNumber(Block, Pointer, TEXT("cadence"), TEXT("pedal/cadence"), Pedal.Cadence))
		{
			return;
		}
		if (Pedal.SprintPower < Pedal.RiderPower)
		{
			P.Fail(Pointer + TEXT("/sprintPower"), FString::Printf(TEXT("is %g W, under riderPower's %g; a sprint is at least the rider's own power"), Pedal.SprintPower, Pedal.RiderPower));
			return;
		}
		if (Pedal.Cadence + 20.0 > Pedal.MaxCadence)
		{
			P.Fail(Pointer + TEXT("/cadence"), FString::Printf(TEXT("is %g rpm; keep it at least 20 under maxCadence (%g), where the push runs out"), Pedal.Cadence, Pedal.MaxCadence));
			return;
		}
		D.Pedal = Pedal;
		D.bPedal = true;
	}

	/** The driver's motorcycle rider fit (seat.rider): exactly its keys, the fork bone, both grip pairs, the offsets and the rotation control. That the seat is a motorcycle's is CheckVehicleMovementRules'. */
	void ReadVehicleRider(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Seat, FMantleVehicleDesc& D)
	{
		const FString Pointer = TEXT("/seat/rider");
		TSharedPtr<FJsonObject> Rider;
		FMantleVehicleRiderDesc R;
		if (!P.Object(Seat, TEXT("/seat"), TEXT("rider"), Rider)
			|| !P.Keys(Rider, Pointer,
				{ TEXT("forkBone"), TEXT("handlebar"), TEXT("footPegs"), TEXT("pelvisOffset"), TEXT("stopPelvisShift"), TEXT("kneeSplayDegrees"), TEXT("rearTireFriction"),
				  TEXT("rearBrakeTorque"), TEXT("rotationControl"), TEXT("crank"), TEXT("sprintPelvisShift") },
				{ TEXT("forkBone"), TEXT("handlebar"), TEXT("footPegs") })
			|| !ReadLinkageBone(P, Rider, Pointer, TEXT("forkBone"), R.ForkBone)
			|| !ReadVehicleGripPair(P, Rider, Pointer, TEXT("handlebar"), TEXT("seat/rider/handlebar"), R.Handlebar)
			|| !ReadVehicleGripPair(P, Rider, Pointer, TEXT("footPegs"), TEXT("seat/rider/footPegs"), R.FootPegs)
			|| (Rider->HasField(TEXT("pelvisOffset")) && !P.Vector(Rider->TryGetField(TEXT("pelvisOffset")), Pointer + TEXT("/pelvisOffset"), TEXT("seat/rider/pelvisOffset/*"), R.PelvisOffset))
			|| (Rider->HasField(TEXT("stopPelvisShift"))
				&& !P.Vector(Rider->TryGetField(TEXT("stopPelvisShift")), Pointer + TEXT("/stopPelvisShift"), TEXT("seat/rider/stopPelvisShift/*"), R.StopPelvisShift))
			|| !P.OptNumber(Rider, Pointer, TEXT("kneeSplayDegrees"), TEXT("seat/rider/kneeSplayDegrees"), R.KneeSplayDegrees)
			|| (Rider->HasField(TEXT("rotationControl")) && !ReadVehicleRotationControl(P, Rider, Pointer, R.RotationControl))
			|| (Rider->HasField(TEXT("sprintPelvisShift"))
				&& !P.Vector(Rider->TryGetField(TEXT("sprintPelvisShift")), Pointer + TEXT("/sprintPelvisShift"), TEXT("seat/rider/sprintPelvisShift/*"), R.SprintPelvisShift)))
		{
			return;
		}
		// #447: a bicycle's crank, which the feet pedal round.
		if (Rider->HasField(TEXT("crank")))
		{
			const FString CrankPointer = Pointer + TEXT("/crank");
			TSharedPtr<FJsonObject> Crank;
			if (!P.Object(Rider, Pointer, TEXT("crank"), Crank)
				|| !P.Keys(Crank, CrankPointer, { TEXT("center"), TEXT("length"), TEXT("bone") }, { TEXT("center"), TEXT("length") })
				|| !P.Vector(Crank->TryGetField(TEXT("center")), CrankPointer + TEXT("/center"), TEXT("seat/rider/crank/center/*"), R.CrankCenter)
				|| !P.Number(Crank, CrankPointer, TEXT("length"), TEXT("seat/rider/crank/length"), R.CrankLength)
				|| (Crank->HasField(TEXT("bone")) && !ReadLinkageBone(P, Crank, CrankPointer, TEXT("bone"), R.CrankBone)))
			{
				return;
			}
			R.bCrank = true;
		}
		if (Rider->HasField(TEXT("rearTireFriction")))
		{
			if (!P.Number(Rider, Pointer, TEXT("rearTireFriction"), TEXT("seat/rider/rearTireFriction"), R.RearTireFriction))
			{
				return;
			}
			R.bRearTireFriction = true;
		}
		if (Rider->HasField(TEXT("rearBrakeTorque")))
		{
			if (!P.Number(Rider, Pointer, TEXT("rearBrakeTorque"), TEXT("seat/rider/rearBrakeTorque"), R.RearBrakeTorque))
			{
				return;
			}
			R.bRearBrakeTorque = true;
		}
		// A handlebar grip that names no bone is on the fork.
		for (FMantleVehicleGripDesc* Grip : { &R.Handlebar.Left, &R.Handlebar.Right })
		{
			if (Grip->Bone.IsNone())
			{
				Grip->Bone = R.ForkBone;
			}
		}
		D.Rider = MoveTemp(R);
		D.bRider = true;
	}

	/**
	 * The movement blocks' rules across fields (the cook's movementRules): each aerofoil bone once and not also a spin bone; no grip, and not the
	 * fork, on a wheel's bone; a rider only on a motorcycle seat.
	 */
	bool CheckVehicleMovementRules(FVehicleDocParser& P, const FMantleVehicleDesc& D)
	{
		auto OnWheel = [&D](const FName Bone)
		{
			// FName compares without regard to case, as the body's bone names do.
			return !Bone.IsNone() && D.Wheels.ContainsByPredicate([Bone](const FMantleVehicleWheelDesc& Wheel) { return Wheel.Bone == Bone; });
		};
		auto CheckGrips = [&](const FString& Pointer, const FMantleVehicleGripPairDesc& Pair)
		{
			const TPair<const TCHAR*, const FMantleVehicleGripDesc*> Sides[] = { { TEXT("/left/bone"), &Pair.Left }, { TEXT("/right/bone"), &Pair.Right } };
			for (const TPair<const TCHAR*, const FMantleVehicleGripDesc*>& Side : Sides)
			{
				if (OnWheel(Side.Value->Bone))
				{
					return P.Fail(Pointer + Side.Key, FString::Printf(TEXT("is %s, a wheel's bone, which spins; hold on to another bone"), *Side.Value->Bone.ToString()));
				}
			}
			return true;
		};
		if (D.MovementType == EMantleVehicleMovementKind::Plane)
		{
			const FMantleVehicleFlightDesc& F = D.Flight;
			for (int32 Index = 0; Index < F.Aerofoils.Num(); ++Index)
			{
				const FName Bone = F.Aerofoils[Index].Bone;
				if (Bone.IsNone())
				{
					continue;
				}
				for (int32 Before = 0; Before < Index; ++Before)
				{
					if (F.Aerofoils[Before].Bone == Bone)
					{
						return P.Fail(FString::Printf(TEXT("/flight/aerofoils/%d/bone"), Index),
							FString::Printf(TEXT("is %s, aerofoils/%d's bone too; each control surface has its own"), *Bone.ToString(), Before));
					}
				}
				if (F.SpinBones.ContainsByPredicate([Bone](const FMantleVehicleSpinBoneDesc& Spin) { return Spin.Bone == Bone; }))
				{
					return P.Fail(FString::Printf(TEXT("/flight/aerofoils/%d/bone"), Index),
						FString::Printf(TEXT("is %s, also a spinning bone; a bone is posed by one thing"), *Bone.ToString()));
				}
			}
			if (F.bPilotGrips && !CheckGrips(TEXT("/flight/pilotGrips"), F.PilotGrips))
			{
				return false;
			}
		}
		if (D.bPedal && D.MovementType != EMantleVehicleMovementKind::Wheeled)
		{
			return P.Fail(TEXT("/pedal"), TEXT("is for a wheeled vehicle a rider pedals; no other movement type has one"));
		}
		if (D.MovementType == EMantleVehicleMovementKind::Helicopter && D.Helicopter.bPilotGrips && !CheckGrips(TEXT("/helicopter/pilotGrips"), D.Helicopter.PilotGrips))
		{
			return false;
		}
		// A roller spins at its belt's speed over its own radius; a road wheel already spins with its own suspension and ground, so it is not one too.
		if (D.MovementType == EMantleVehicleMovementKind::Tracked)
		{
			for (int32 Index = 0; Index < D.Tracked.Rollers.Num(); ++Index)
			{
				if (OnWheel(D.Tracked.Rollers[Index].Bone))
				{
					return P.Fail(FString::Printf(TEXT("/tracked/rollers/%d/bone"), Index),
						FString::Printf(TEXT("is %s, a road wheel's bone; a sprocket, idler or return roller has a bone of its own"), *D.Tracked.Rollers[Index].Bone.ToString()));
				}
			}
		}
		if (D.bRider)
		{
			if (D.SeatKind != EMantleVehicleSeatKind::Motorcycle)
			{
				return P.Fail(TEXT("/seat/rider"), TEXT("is a motorcycle rider's fit, but the seat's kind is not motorcycle; set seat.kind to motorcycle"));
			}
			if (OnWheel(D.Rider.ForkBone))
			{
				return P.Fail(TEXT("/seat/rider/forkBone"), FString::Printf(TEXT("is %s, a wheel's bone; the fork is the bone the steered wheel hangs under"),
					*D.Rider.ForkBone.ToString()));
			}
			if (D.Rider.bCrank && OnWheel(D.Rider.CrankBone))
			{
				return P.Fail(TEXT("/seat/rider/crank/bone"), FString::Printf(TEXT("is %s, a wheel's bone; the crank turns a bone of its own"), *D.Rider.CrankBone.ToString()));
			}
			return CheckGrips(TEXT("/seat/rider/handlebar"), D.Rider.Handlebar) && CheckGrips(TEXT("/seat/rider/footPegs"), D.Rider.FootPegs);
		}
		return true;
	}

	/** The movement type the document names: wheeled when it names none, else wheeled, plane, helicopter, hover, boat, trailer or tracked. */
	bool ReadVehicleMovementType(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, FMantleVehicleDesc& D)
	{
		if (!Root->HasField(TEXT("movementType")))
		{
			return true;
		}
		// In EMantleVehicleMovementKind's order.
		static const TCHAR* const Kinds[] = { TEXT("wheeled"), TEXT("plane"), TEXT("helicopter"), TEXT("hover"), TEXT("boat"), TEXT("trailer"), TEXT("tracked") };
		int32 Kind = 0;
		if (!ReadVehicleEnumName(P, Root, TEXT(""), TEXT("movementType"), Kinds, Kind))
		{
			return false;
		}
		D.MovementType = static_cast<EMantleVehicleMovementKind>(Kind);
		return true;
	}

	/**
	 * Whether the movement blocks agree with the movement type (the cook's movementRules): a plane has a flight block, a helicopter a helicopter block, a
	 * hovercraft a hover block and a tracked vehicle a tracked block, and no other type has any block.
	 */
	bool CheckVehicleMovementBlocks(FVehicleDocParser& P, const TSharedPtr<FJsonObject>& Root, const EMantleVehicleMovementKind Movement)
	{
		struct FBlock
		{
			EMantleVehicleMovementKind Movement;
			const TCHAR* Key;
			const TCHAR* Name;
		};
		static const FBlock Blocks[] = {
			{ EMantleVehicleMovementKind::Plane, TEXT("flight"), TEXT("plane") },
			{ EMantleVehicleMovementKind::Helicopter, TEXT("helicopter"), TEXT("helicopter") },
			{ EMantleVehicleMovementKind::Hover, TEXT("hover"), TEXT("hover") },
			{ EMantleVehicleMovementKind::Boat, TEXT("boat"), TEXT("boat") },
			{ EMantleVehicleMovementKind::Trailer, TEXT("trailer"), TEXT("trailer") },
			{ EMantleVehicleMovementKind::Tracked, TEXT("tracked"), TEXT("tracked") },
		};
		// In EMantleVehicleMovementKind's order.
		static const TCHAR* const Names[] = { TEXT("wheeled"), TEXT("plane"), TEXT("helicopter"), TEXT("hover"), TEXT("boat"), TEXT("trailer"), TEXT("tracked") };
		for (const FBlock& Block : Blocks)
		{
			const bool bHas = Root->HasField(Block.Key);
			if (Movement == Block.Movement && !bHas)
			{
				return P.Fail(TEXT("/movementType"), FString::Printf(TEXT("is \"%s\", which needs a %s block"), Block.Name, Block.Key));
			}
			if (Movement != Block.Movement && bHas)
			{
				return P.Fail(FString(TEXT("/")) + Block.Key, FString::Printf(TEXT("belongs to movementType \"%s\"; this vehicle is \"%s\""), Block.Name,
					Names[static_cast<int32>(Movement)]));
			}
		}
		return true;
	}

	bool FailVehicle(FString& OutError, const FString& Why)
	{
		OutError = Why;
		return false;
	}
}

bool FMantleVehiclePaintNames::IsLayer(const FString& Layer)
{
	return Layer == TEXT("secondary") || Layer == TEXT("wheels") || Layer == TEXT("interior") || Layer == TEXT("dashboard");
}

bool FMantleVehiclePaintNames::IsFinish(const FString& Finish)
{
	static const TCHAR* const Finishes[] = { TEXT("gloss"), TEXT("metallic"), TEXT("pearl"), TEXT("matte"), TEXT("satin"), TEXT("metal"), TEXT("chrome"), TEXT("trim"), TEXT("carbon"), TEXT("brushed"), TEXT("sandblast"), TEXT("anodized"), TEXT("leather"), TEXT("perforated"), TEXT("suede"), TEXT("fabric"), TEXT("woven"), TEXT("carpet"), TEXT("plastic_smooth"), TEXT("plastic_grain"), TEXT("plastic_soft"), TEXT("wood"), TEXT("soft_rubber") };
	for (const TCHAR* Name : Finishes)
	{
		if (Finish == Name)
		{
			return true;
		}
	}
	return false;
}

TArray<FString> FMantleVehicleDesc::MaterialIds() const
{
	// The uploads only: a built-in material ships in the client, so nothing downloads or waits for it.
	TArray<FString> Ids;
	for (const TPair<FString, FString>& Section : Materials)
	{
		if (FMantleAssetLibrary::Get().Find(Section.Value) == nullptr)
		{
			Ids.AddUnique(Section.Value);
		}
	}
	for (const FMantleVehiclePartDesc& Part : Parts)
	{
		for (const FString& Id : Part.Materials)
		{
			if (!Id.IsEmpty() && FMantleAssetLibrary::Get().Find(Id) == nullptr)
			{
				Ids.AddUnique(Id);
			}
		}
	}
	return Ids;
}

TArray<FString> FMantleVehicleDesc::PartMeshIds() const
{
	TArray<FString> Ids;
	for (const FMantleVehiclePartDesc& Part : Parts)
	{
		Ids.AddUnique(Part.Mesh);
	}
	return Ids;
}

TArray<FString> FMantleVehicleDesc::SoundIds() const
{
	TArray<FString> Ids;
	if (HasHorn())
	{
		Ids.Add(HornSound);
	}
	return Ids;
}

TArray<FString> FMantleVehicleLimits::GetRangePaths()
{
	TArray<FString> Paths;
	for (const MantleVehicleAssetPrivate::FVehicleRange& Range : MantleVehicleAssetPrivate::GVehicleRanges)
	{
		Paths.Add(Range.Path);
	}
	return Paths;
}

bool FMantleVehicleLimits::GetRange(const FString& Path, double& OutMin, double& OutMax)
{
	for (const MantleVehicleAssetPrivate::FVehicleRange& Range : MantleVehicleAssetPrivate::GVehicleRanges)
	{
		if (Path.Equals(Range.Path, ESearchCase::CaseSensitive))
		{
			OutMin = Range.Min;
			OutMax = Range.Max;
			return true;
		}
	}
	return false;
}

bool FMantleVehicleAssetReader::ParseDocument(const TConstArrayView<uint8> Json, FMantleVehicleDesc& Out, FString& OutError)
{
	using namespace MantleVehicleAssetPrivate;

	Out = FMantleVehicleDesc();
	if (Json.Num() == 0 || Json.Num() > MaxDocumentBytes)
	{
		return FailVehicle(OutError, FString::Printf(TEXT("the vehicle document is %d bytes (1 to %d)"), Json.Num(), MaxDocumentBytes));
	}
	const auto Converted = StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Json.GetData()), Json.Num());
	const FString Text = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return FailVehicle(OutError, TEXT("the vehicle document is not a JSON object"));
	}

	FVehicleDocParser P;
	FMantleVehicleDesc D;
	// The preset the vehicle was built from is the cook's to enforce and it strips the key; it is accepted and ignored here,
	// checked first so a wrong preset is named even when other keys are also wrong.
	if (Root->HasField(TEXT("preset")) && !Root->HasTypedField<EJson::String>(TEXT("preset")))
	{
		P.Fail(TEXT("/preset"), TEXT("is not a string"));
	}

	// Required: every value a cooked vehicle always carries. maxSpeed may be absent: then it has no governor.
	P.Keys(Root, TEXT(""),
		{ TEXT("schemaVersion"), TEXT("mass"), TEXT("maxSpeed"), TEXT("centerOfMass"), TEXT("dragCoefficient"), TEXT("frontalArea"),
		  TEXT("engine"), TEXT("transmission"), TEXT("suspension"), TEXT("steering"), TEXT("brakes"), TEXT("tires"), TEXT("wheels"),
		  TEXT("seat"), TEXT("camera"), TEXT("collision"), TEXT("materials"), TEXT("paint"), TEXT("lights"), TEXT("liveries"), TEXT("liveryNames"), TEXT("liveryGlow"), TEXT("liveryUV"),
		  TEXT("defaultLivery"), TEXT("linkage"), TEXT("parts"), TEXT("passengerSeat"), TEXT("trunk"), TEXT("hood"), TEXT("rearLeftDoor"), TEXT("rearRightDoor"), TEXT("horn"), TEXT("preset"), TEXT("movementType"),
		  TEXT("flight"), TEXT("helicopter"), TEXT("hover"), TEXT("boat"), TEXT("trailer"), TEXT("hitch"), TEXT("pedal"), TEXT("tracked") },
		{ TEXT("schemaVersion"), TEXT("mass"), TEXT("dragCoefficient"), TEXT("frontalArea"), TEXT("engine"),
		  TEXT("transmission"), TEXT("suspension"), TEXT("steering"), TEXT("brakes"), TEXT("tires"), TEXT("wheels"), TEXT("seat"),
		  TEXT("camera"), TEXT("collision") });

	double Version = 0.0;
	if (P.Ok() && P.Number(Root, TEXT(""), TEXT("schemaVersion"), nullptr, Version, true) && Version != 1.0)
	{
		P.Fail(TEXT("/schemaVersion"), FString::Printf(TEXT("is %g; this build reads vehicle documents of version 1 (update Mantle)"), Version));
	}
	if (P.Ok())
	{
		P.Number(Root, TEXT(""), TEXT("mass"), TEXT("mass"), D.Mass);
		P.OptNumber(Root, TEXT(""), TEXT("maxSpeed"), TEXT("maxSpeed"), D.MaxSpeed); // absent: 0, no governor
		P.Number(Root, TEXT(""), TEXT("dragCoefficient"), TEXT("dragCoefficient"), D.DragCoefficient);
		P.Number(Root, TEXT(""), TEXT("frontalArea"), TEXT("frontalArea"), D.FrontalArea);
		if (Root->HasField(TEXT("centerOfMass")))
		{
			D.bCenterOfMass = P.Vector(Root->TryGetField(TEXT("centerOfMass")), TEXT("/centerOfMass"), TEXT("centerOfMass/*"), D.CenterOfMass);
		}
		// Wheeled when it names none.
		if (P.Ok())
		{
			ReadVehicleMovementType(P, Root, D);
		}
	}

	TSharedPtr<FJsonObject> Engine;
	// An electric motor (engine.drive "electric", #445) has peak power, regen and a battery instead of an idle and a torque curve.
	FString Drive;
	if (P.Ok() && P.Object(Root, TEXT(""), TEXT("engine"), Engine) && Engine->HasField(TEXT("drive")))
	{
		// Only a string: a null, list or object is refused rather than read as combustion.
		const TSharedPtr<FJsonValue> DriveValue = Engine->TryGetField(TEXT("drive"));
		if (!DriveValue.IsValid() || DriveValue->Type != EJson::String)
		{
			P.Fail(TEXT("/engine/drive"), TEXT("must be a string"));
		}
		else if ((Drive = DriveValue->AsString()) == TEXT("electric"))
		{
			D.bElectric = true;
		}
		else if (Drive != TEXT("combustion"))
		{
			P.Fail(TEXT("/engine/drive"), FString::Printf(TEXT("is \"%s\", not \"combustion\" or \"electric\""), *Drive));
		}
	}
	if (P.Ok() && Engine.IsValid() && D.bElectric
		&& P.Keys(Engine, TEXT("/engine"), { TEXT("drive"), TEXT("maxTorque"), TEXT("maxRPM"), TEXT("peakPower"), TEXT("regenBraking"), TEXT("batteryCapacity"),
			TEXT("tractionControl"), TEXT("sound") }, { TEXT("maxTorque"), TEXT("maxRPM"), TEXT("peakPower") }))
	{
		P.Number(Engine, TEXT("/engine"), TEXT("maxTorque"), TEXT("engine/maxTorque"), D.MaxTorque);
		P.Int(Engine, TEXT("/engine"), TEXT("maxRPM"), TEXT("engine/maxRPM"), D.MaxRPM);
		P.Number(Engine, TEXT("/engine"), TEXT("peakPower"), TEXT("engine/peakPower"), D.PeakPower);
		D.IdleRPM = 0;
		D.RegenBraking = FMantleVehicleDesc::DefaultRegenBraking;
		D.BatteryCapacity = FMantleVehicleDesc::DefaultBatteryCapacity;
		if (P.Ok())
		{
			P.OptNumber(Engine, TEXT("/engine"), TEXT("regenBraking"), TEXT("engine/regenBraking"), D.RegenBraking);
		}
		if (P.Ok())
		{
			P.OptNumber(Engine, TEXT("/engine"), TEXT("batteryCapacity"), TEXT("engine/batteryCapacity"), D.BatteryCapacity);
		}
		if (P.Ok() && Engine->HasField(TEXT("tractionControl")))
		{
			P.Bool(Engine, TEXT("/engine"), TEXT("tractionControl"), D.bTractionControl);
		}
		ReadEngineSound(P, Engine, D);
	}
	else if (P.Ok() && Engine.IsValid() && !D.bElectric
		&& P.Keys(Engine, TEXT("/engine"), { TEXT("drive"), TEXT("maxTorque"), TEXT("maxRPM"), TEXT("idleRPM"), TEXT("torqueCurve"), TEXT("tractionControl"),
			TEXT("engineBraking"), TEXT("displacement"), TEXT("induction"), TEXT("maxBoost"), TEXT("spoolRPM"), TEXT("spoolTime"), TEXT("sound") },
			{ TEXT("maxTorque"), TEXT("maxRPM"), TEXT("idleRPM"), TEXT("torqueCurve") }))
	{
		P.Number(Engine, TEXT("/engine"), TEXT("maxTorque"), TEXT("engine/maxTorque"), D.MaxTorque);
		P.Int(Engine, TEXT("/engine"), TEXT("maxRPM"), TEXT("engine/maxRPM"), D.MaxRPM);
		P.Int(Engine, TEXT("/engine"), TEXT("idleRPM"), TEXT("engine/idleRPM"), D.IdleRPM);
		// The driver aids (#376) are optional: absent (a vehicle cooked before they existed) is traction control on and no engine braking.
		if (P.Ok() && Engine->HasField(TEXT("tractionControl")))
		{
			P.Bool(Engine, TEXT("/engine"), TEXT("tractionControl"), D.bTractionControl);
		}
		if (P.Ok())
		{
			P.OptNumber(Engine, TEXT("/engine"), TEXT("engineBraking"), TEXT("engine/engineBraking"), D.EngineBraking);
		}
		// A turbo or supercharger (#444), all optional: absent is none (and the boost fields' defaults).
		if (P.Ok() && Engine->HasField(TEXT("induction")))
		{
			FString Induction;
			if (!Engine->TryGetStringField(TEXT("induction"), Induction))
			{
				P.Fail(TEXT("/engine/induction"), TEXT("must be a string"));
			}
			else if (Induction.Equals(TEXT("none"), ESearchCase::CaseSensitive)) D.Induction = EMantleVehicleDescInduction::None;
			else if (Induction.Equals(TEXT("turbo"), ESearchCase::CaseSensitive)) D.Induction = EMantleVehicleDescInduction::Turbo;
			else if (Induction.Equals(TEXT("supercharger"), ESearchCase::CaseSensitive)) D.Induction = EMantleVehicleDescInduction::Supercharger;
			else P.Fail(TEXT("/engine/induction"), FString::Printf(TEXT("is \"%s\", not none, turbo or supercharger"), *Induction));
		}
		if (P.Ok())
		{
			P.OptNumber(Engine, TEXT("/engine"), TEXT("maxBoost"), TEXT("engine/maxBoost"), D.MaxBoost);
		}
		if (P.Ok() && Engine->HasField(TEXT("spoolRPM")))
		{
			P.Int(Engine, TEXT("/engine"), TEXT("spoolRPM"), TEXT("engine/spoolRPM"), D.SpoolRPM);
		}
		if (P.Ok())
		{
			P.OptNumber(Engine, TEXT("/engine"), TEXT("spoolTime"), TEXT("engine/spoolTime"), D.SpoolTime);
		}
		// The engine's size (#378), optional: absent is not given (0).
		if (P.Ok() && Engine->HasField(TEXT("displacement")))
		{
			P.Int(Engine, TEXT("/engine"), TEXT("displacement"), TEXT("engine/displacement"), D.Displacement);
		}
		ReadEngineSound(P, Engine, D);
		const TArray<TSharedPtr<FJsonValue>>* Curve = nullptr;
		if (P.Ok() && P.Array(Engine->TryGetField(TEXT("torqueCurve")), TEXT("/engine/torqueCurve"), 2, FMantleVehicleLimits::MaxTorqueCurvePoints, Curve))
		{
			for (int32 Index = 0; Index < Curve->Num() && P.Ok(); ++Index)
			{
				const FString Pointer = FString::Printf(TEXT("/engine/torqueCurve/%d"), Index);
				const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
				double Rpm = 0.0;
				double Torque = 0.0;
				if (P.Array((*Curve)[Index], Pointer, 2, 2, Pair)
					&& P.NumberValue((*Pair)[0], Pointer + TEXT("/0"), TEXT("engine/torqueCurve/*/0"), false, Rpm)
					&& P.NumberValue((*Pair)[1], Pointer + TEXT("/1"), TEXT("engine/torqueCurve/*/1"), false, Torque))
				{
					D.TorqueCurve.Add(FVector2D(Rpm, Torque));
				}
			}
		}
	}

	TSharedPtr<FJsonObject> Transmission;
	// An electric car's (#445) one fixed reduction: its gear ratio and final drive only. Reverse turns the motor backwards through the same ratio, and it
	// never shifts, so the change points are its top speed and none.
	if (P.Ok() && D.bElectric && P.Object(Root, TEXT(""), TEXT("transmission"), Transmission)
		&& P.Keys(Transmission, TEXT("/transmission"), { TEXT("gearRatios"), TEXT("finalDrive"), TEXT("differentials") }, { TEXT("gearRatios"), TEXT("finalDrive") }))
	{
		ReadDifferentials(P, Transmission, D);
		const TArray<TSharedPtr<FJsonValue>>* Gears = nullptr;
		double Ratio = 0.0;
		if (P.Array(Transmission->TryGetField(TEXT("gearRatios")), TEXT("/transmission/gearRatios"), 1, 1, Gears)
			&& P.NumberValue((*Gears)[0], TEXT("/transmission/gearRatios/0"), TEXT("transmission/gearRatios/*"), false, Ratio))
		{
			D.GearRatios.Add(static_cast<float>(Ratio));
			D.ReverseRatio = Ratio;
		}
		P.Number(Transmission, TEXT("/transmission"), TEXT("finalDrive"), TEXT("transmission/finalDrive"), D.FinalDrive);
		D.ChangeUpRPM = D.MaxRPM;
		D.ChangeDownRPM = 0;
		D.ShiftTime = 0.0;
	}
	// A belt drive (ATV follow-on): the one gear after the belt, the final drive and reverse, and the belt. It never shifts, so the change points are
	// its red line and none, as an electric car's.
	else if (P.Ok() && !D.bElectric && P.Object(Root, TEXT(""), TEXT("transmission"), Transmission) && Transmission->HasField(TEXT("cvt")))
	{
		TSharedPtr<FJsonObject> Belt;
		const TArray<TSharedPtr<FJsonValue>>* Gears = nullptr;
		double Ratio = 0.0;
		if (P.Keys(Transmission, TEXT("/transmission"), { TEXT("gearRatios"), TEXT("reverseRatio"), TEXT("finalDrive"), TEXT("cvt"), TEXT("lowRange"),
				TEXT("differentials") },
				{ TEXT("gearRatios"), TEXT("reverseRatio"), TEXT("finalDrive"), TEXT("cvt") })
			&& P.Array(Transmission->TryGetField(TEXT("gearRatios")), TEXT("/transmission/gearRatios"), 1, 1, Gears)
			&& P.NumberValue((*Gears)[0], TEXT("/transmission/gearRatios/0"), TEXT("transmission/gearRatios/*"), false, Ratio))
		{
			D.GearRatios.Add(static_cast<float>(Ratio));
		}
		P.Number(Transmission, TEXT("/transmission"), TEXT("reverseRatio"), TEXT("transmission/reverseRatio"), D.ReverseRatio);
		P.Number(Transmission, TEXT("/transmission"), TEXT("finalDrive"), TEXT("transmission/finalDrive"), D.FinalDrive);
		// A transfer case's low range behind the belt (an ATV's), and the axles' differentials (#376 off-road), as on a geared box.
		P.OptNumber(Transmission, TEXT("/transmission"), TEXT("lowRange"), TEXT("transmission/lowRange"), D.LowRange);
		ReadDifferentials(P, Transmission, D);
		if (P.Ok() && P.Object(Transmission, TEXT("/transmission"), TEXT("cvt"), Belt)
			&& P.Keys(Belt, TEXT("/transmission/cvt"), { TEXT("lowRatio"), TEXT("highRatio"), TEXT("shiftRPM") },
				{ TEXT("lowRatio"), TEXT("highRatio"), TEXT("shiftRPM") }))
		{
			D.bCvt = true;
			P.Number(Belt, TEXT("/transmission/cvt"), TEXT("lowRatio"), TEXT("transmission/cvt/lowRatio"), D.CvtLowRatio);
			P.Number(Belt, TEXT("/transmission/cvt"), TEXT("highRatio"), TEXT("transmission/cvt/highRatio"), D.CvtHighRatio);
			P.Int(Belt, TEXT("/transmission/cvt"), TEXT("shiftRPM"), TEXT("transmission/cvt/shiftRPM"), D.CvtShiftRPM);
		}
		D.ChangeUpRPM = D.MaxRPM;
		D.ChangeDownRPM = 0;
		D.ShiftTime = 0.0;
	}
	else if (P.Ok() && !D.bElectric && P.Object(Root, TEXT(""), TEXT("transmission"), Transmission)
		&& P.Keys(Transmission, TEXT("/transmission"),
			{ TEXT("gearRatios"), TEXT("reverseRatio"), TEXT("finalDrive"), TEXT("changeUpRPM"), TEXT("changeDownRPM"), TEXT("shiftTime"), TEXT("lowRange"),
				TEXT("differentials") },
			{ TEXT("gearRatios"), TEXT("reverseRatio"), TEXT("finalDrive"), TEXT("changeUpRPM"), TEXT("changeDownRPM") }))
	{
		// The off-road driveline (#376 off-road): a transfer case's low range, and the axles' differentials.
		P.OptNumber(Transmission, TEXT("/transmission"), TEXT("lowRange"), TEXT("transmission/lowRange"), D.LowRange);
		ReadDifferentials(P, Transmission, D);
		const TArray<TSharedPtr<FJsonValue>>* Gears = nullptr;
		if (P.Array(Transmission->TryGetField(TEXT("gearRatios")), TEXT("/transmission/gearRatios"), 1, FMantleVehicleLimits::MaxGears, Gears))
		{
			for (int32 Index = 0; Index < Gears->Num() && P.Ok(); ++Index)
			{
				double Ratio = 0.0;
				if (P.NumberValue((*Gears)[Index], FString::Printf(TEXT("/transmission/gearRatios/%d"), Index),
					TEXT("transmission/gearRatios/*"), false, Ratio))
				{
					D.GearRatios.Add(static_cast<float>(Ratio));
				}
			}
		}
		P.Number(Transmission, TEXT("/transmission"), TEXT("reverseRatio"), TEXT("transmission/reverseRatio"), D.ReverseRatio);
		P.Number(Transmission, TEXT("/transmission"), TEXT("finalDrive"), TEXT("transmission/finalDrive"), D.FinalDrive);
		P.Int(Transmission, TEXT("/transmission"), TEXT("changeUpRPM"), TEXT("transmission/changeUpRPM"), D.ChangeUpRPM);
		P.Int(Transmission, TEXT("/transmission"), TEXT("changeDownRPM"), TEXT("transmission/changeDownRPM"), D.ChangeDownRPM);
		P.OptNumber(Transmission, TEXT("/transmission"), TEXT("shiftTime"), TEXT("transmission/shiftTime"), D.ShiftTime);
	}

	TSharedPtr<FJsonObject> Suspension;
	if (P.Ok() && P.Object(Root, TEXT(""), TEXT("suspension"), Suspension)
		&& P.Keys(Suspension, TEXT("/suspension"),
			{ TEXT("maxRaise"), TEXT("maxDrop"), TEXT("springRate"), TEXT("springPreload"), TEXT("damping") },
			{ TEXT("maxRaise"), TEXT("maxDrop"), TEXT("springRate"), TEXT("springPreload"), TEXT("damping") }))
	{
		P.Number(Suspension, TEXT("/suspension"), TEXT("maxRaise"), TEXT("suspension/maxRaise"), D.SuspensionMaxRaise);
		P.Number(Suspension, TEXT("/suspension"), TEXT("maxDrop"), TEXT("suspension/maxDrop"), D.SuspensionMaxDrop);
		P.Number(Suspension, TEXT("/suspension"), TEXT("springRate"), TEXT("suspension/springRate"), D.SpringRate);
		P.Number(Suspension, TEXT("/suspension"), TEXT("springPreload"), TEXT("suspension/springPreload"), D.SpringPreload);
		P.Number(Suspension, TEXT("/suspension"), TEXT("damping"), TEXT("suspension/damping"), D.SpringDamping);
	}

	TSharedPtr<FJsonObject> Steering;
	if (P.Ok() && P.Object(Root, TEXT(""), TEXT("steering"), Steering)
		&& P.Keys(Steering, TEXT("/steering"), { TEXT("maxAngle"), TEXT("ackermann"), TEXT("speedCurve") }, { TEXT("maxAngle"), TEXT("ackermann") }))
	{
		P.Number(Steering, TEXT("/steering"), TEXT("maxAngle"), TEXT("steering/maxAngle"), D.MaxSteeringAngle);
		P.Bool(Steering, TEXT("/steering"), TEXT("ackermann"), D.bAckermann);
		// Optional, and absent from a car that steers its full lock at every speed.
		const TArray<TSharedPtr<FJsonValue>>* Curve = nullptr;
		if (P.Ok() && Steering->HasField(TEXT("speedCurve"))
			&& P.Array(Steering->TryGetField(TEXT("speedCurve")), TEXT("/steering/speedCurve"), 1, FMantleVehicleLimits::MaxSteeringCurvePoints, Curve))
		{
			for (int32 Index = 0; Index < Curve->Num() && P.Ok(); ++Index)
			{
				const FString Pointer = FString::Printf(TEXT("/steering/speedCurve/%d"), Index);
				const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
				double Mph = 0.0;
				double Share = 0.0;
				if (P.Array((*Curve)[Index], Pointer, 2, 2, Pair)
					&& P.NumberValue((*Pair)[0], Pointer + TEXT("/0"), TEXT("steering/speedCurve/*/0"), false, Mph)
					&& P.NumberValue((*Pair)[1], Pointer + TEXT("/1"), TEXT("steering/speedCurve/*/1"), false, Share))
				{
					if (D.SteeringSpeedCurve.Num() > 0 && Mph <= D.SteeringSpeedCurve.Last().X)
					{
						P.Fail(Pointer + TEXT("/0"), FString::Printf(TEXT("mph %g does not rise past the point before (%g)"), Mph, D.SteeringSpeedCurve.Last().X));
					}
					else
					{
						D.SteeringSpeedCurve.Add(FVector2D(Mph, Share));
					}
				}
			}
		}
	}

	TSharedPtr<FJsonObject> Brakes;
	if (P.Ok() && P.Object(Root, TEXT(""), TEXT("brakes"), Brakes)
		&& P.Keys(Brakes, TEXT("/brakes"), { TEXT("brakeTorque"), TEXT("handbrakeTorque"), TEXT("abs"), TEXT("frontShare") }, { TEXT("brakeTorque"), TEXT("handbrakeTorque") }))
	{
		P.Number(Brakes, TEXT("/brakes"), TEXT("brakeTorque"), TEXT("brakes/brakeTorque"), D.BrakeTorque);
		P.Number(Brakes, TEXT("/brakes"), TEXT("handbrakeTorque"), TEXT("brakes/handbrakeTorque"), D.HandbrakeTorque);
		// Optional (#376): absent is ABS on and 0.65 of the braking on the steered wheels.
		if (P.Ok() && Brakes->HasField(TEXT("abs")))
		{
			P.Bool(Brakes, TEXT("/brakes"), TEXT("abs"), D.bABS);
		}
		if (P.Ok())
		{
			P.OptNumber(Brakes, TEXT("/brakes"), TEXT("frontShare"), TEXT("brakes/frontShare"), D.BrakeFrontShare);
		}
	}

	TSharedPtr<FJsonObject> Tires;
	if (P.Ok() && P.Object(Root, TEXT(""), TEXT("tires"), Tires)
		&& P.Keys(Tires, TEXT("/tires"), { TEXT("friction"), TEXT("rearFriction"), TEXT("rollingResistance") }, { TEXT("friction") }))
	{
		P.Number(Tires, TEXT("/tires"), TEXT("friction"), TEXT("tires/friction"), D.TireFriction);
		// Optional, and absent from a vehicle whose every wheel grips alike.
		if (P.Ok() && Tires->HasField(TEXT("rearFriction")))
		{
			D.bTireRearFriction = P.Number(Tires, TEXT("/tires"), TEXT("rearFriction"), TEXT("tires/rearFriction"), D.TireRearFriction);
		}
		// Optional (#448, shared with #447): absent is a car tyre's 0.012, so a vehicle cooked before it existed rolls as it did.
		if (P.Ok())
		{
			P.OptNumber(Tires, TEXT("/tires"), TEXT("rollingResistance"), TEXT("tires/rollingResistance"), D.TiresRollingResistance);
		}
	}

	// #447: a pedalled vehicle. Optional; every number has its default when absent.
	if (P.Ok() && Root->HasField(TEXT("pedal")))
	{
		ReadVehiclePedal(P, Root, D);
	}

	// A tracked vehicle's wheels are its road wheels, 3 to 10 on each side (CheckTrackedLayout counts the sides where the bones are known): more than any
	// other type may have, and never fewer than three a side.
	const bool bTrackedWheels = D.MovementType == EMantleVehicleMovementKind::Tracked;
	const int32 MinWheelCount = bTrackedWheels ? 2 * FMantleVehicleLimits::MinTrackRoadWheelsPerSide : FMantleVehicleLimits::MinWheels;
	const int32 MaxWheelCount = bTrackedWheels ? FMantleVehicleLimits::MaxTrackedWheels : FMantleVehicleLimits::MaxWheels;
	const TArray<TSharedPtr<FJsonValue>>* Wheels = nullptr;
	if (P.Ok() && P.Array(Root->TryGetField(TEXT("wheels")), TEXT("/wheels"), MinWheelCount, MaxWheelCount, Wheels))
	{
		for (int32 Index = 0; Index < Wheels->Num() && P.Ok(); ++Index)
		{
			const FString Pointer = FString::Printf(TEXT("/wheels/%d"), Index);
			const TSharedPtr<FJsonValue>& Value = (*Wheels)[Index];
			const TSharedPtr<FJsonObject> Wheel = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Wheel.IsValid())
			{
				P.Fail(Pointer, TEXT("must be an object"));
				break;
			}
			if (!P.Keys(Wheel, Pointer,
				{ TEXT("bone"), TEXT("steering"), TEXT("driven"), TEXT("handbrake"), TEXT("radius"), TEXT("width"), TEXT("rimRadius"), TEXT("rimSections") },
				{ TEXT("bone"), TEXT("steering"), TEXT("driven"), TEXT("handbrake"), TEXT("radius"), TEXT("width") }))
			{
				break;
			}
			FMantleVehicleWheelDesc W;
			FString Bone;
			if (!Wheel->TryGetStringField(TEXT("bone"), Bone) || Bone.IsEmpty() || Bone.Len() > MaxBoneNameLength)
			{
				P.Fail(Pointer + TEXT("/bone"), FString::Printf(TEXT("must be a bone name of 1 to %d characters"), MaxBoneNameLength));
				break;
			}
			W.Bone = FName(*Bone);
			P.Bool(Wheel, Pointer, TEXT("steering"), W.bSteering);
			P.Bool(Wheel, Pointer, TEXT("driven"), W.bDriven);
			P.Bool(Wheel, Pointer, TEXT("handbrake"), W.bHandbrake);
			P.Number(Wheel, Pointer, TEXT("radius"), TEXT("wheels/*/radius"), W.Radius);
			P.Number(Wheel, Pointer, TEXT("width"), TEXT("wheels/*/width"), W.Width);
			if (Wheel->HasField(TEXT("rimRadius")))
			{
				P.Number(Wheel, Pointer, TEXT("rimRadius"), TEXT("wheels/*/rimRadius"), W.RimRadius);
			}
			if (Wheel->HasField(TEXT("rimSections")))
			{
				const TArray<TSharedPtr<FJsonValue>>* Rims = nullptr;
				if (!P.Array(Wheel->TryGetField(TEXT("rimSections")), Pointer + TEXT("/rimSections"), 0, FMantleVehicleLimits::MaxSections, Rims))
				{
					break;
				}
				for (int32 Rim = 0; Rim < Rims->Num() && P.Ok(); ++Rim)
				{
					FString Name;
					const TSharedPtr<FJsonValue>& RimValue = (*Rims)[Rim];
					if (!RimValue.IsValid() || !RimValue->TryGetString(Name) || Name.IsEmpty() || Name.Len() > MaxSectionNameLength
						|| W.RimSections.ContainsByPredicate([&Name](const FString& Seen) { return Seen.Equals(Name, ESearchCase::CaseSensitive); }))
					{
						P.Fail(FString::Printf(TEXT("%s/rimSections/%d"), *Pointer, Rim), TEXT("must name a body section, once"));
						break;
					}
					W.RimSections.Add(Name);
				}
			}
			D.Wheels.Add(W);
		}
	}

	TSharedPtr<FJsonObject> Seat;
	if (P.Ok() && P.Object(Root, TEXT(""), TEXT("seat"), Seat)
		&& P.Keys(Seat, TEXT("/seat"),
			{ TEXT("location"), TEXT("steeringWheel"), TEXT("door"), TEXT("pelvis"), TEXT("hands"), TEXT("feet"), TEXT("exits"), TEXT("hidden"), TEXT("kind"), TEXT("weaponArc"),
			  TEXT("exitSideDistance"), TEXT("rider") },
			{ TEXT("location") }))
	{
		P.Vector(Seat->TryGetField(TEXT("location")), TEXT("/seat/location"), TEXT("seat/location/*"), D.SeatLocation);
		if (P.Ok())
		{
			ReadVehicleWeaponArc(P, Seat, TEXT("/seat"), TEXT("seat"), D.SeatWeaponArc);
		}
		// Optional: a model with no inside hides the people sitting in it. A value that isn't true or false is refused.
		if (P.Ok() && Seat->HasField(TEXT("hidden")))
		{
			P.Bool(Seat, TEXT("/seat"), TEXT("hidden"), D.bSeatHidden);
		}
		// Optional, and absent from a seat without one.
		if (P.Ok() && Seat->HasField(TEXT("steeringWheel")))
		{
			ReadVehicleSteeringWheel(P, Seat, D);
		}
		if (P.Ok() && Seat->HasField(TEXT("door")))
		{
			ReadVehicleHinge(P, Seat, TEXT("/seat"), TEXT("door"), TEXT("seat/door"), D.SeatDoor);
		}
		// Optional, each group absent from a seat without it.
		if (P.Ok())
		{
			ReadVehicleSeatContacts(P, Seat, TEXT("/seat"), TEXT("seat"), D.SeatContacts);
		}
		// The seat's kind, how far the driver steps out to the side, and a motorcycle rider's fit; each optional.
		if (P.Ok())
		{
			ReadVehicleSeatKind(P, Seat, TEXT("/seat"), D.SeatKind);
		}
		if (P.Ok() && Seat->HasField(TEXT("exitSideDistance")))
		{
			D.bSeatExitSideDistance = P.Number(Seat, TEXT("/seat"), TEXT("exitSideDistance"), TEXT("seat/exitSideDistance"), D.SeatExitSideDistance);
		}
		if (P.Ok() && Seat->HasField(TEXT("rider")))
		{
			ReadVehicleRider(P, Seat, D);
		}
	}
	// Optional, and absent from a car without them.
	if (P.Ok() && Root->HasField(TEXT("passengerSeat")))
	{
		ReadVehiclePassengerSeat(P, Root, D);
	}
	if (P.Ok() && Root->HasField(TEXT("trunk")))
	{
		ReadVehicleTrunk(P, Root, D);
	}
	if (P.Ok() && Root->HasField(TEXT("hood")))
	{
		ReadVehicleOpening(P, Root, TEXT("hood"), TEXT("lid"), D.Hood);
	}
	if (P.Ok() && Root->HasField(TEXT("rearLeftDoor")))
	{
		ReadVehicleOpening(P, Root, TEXT("rearLeftDoor"), TEXT("door"), D.RearLeftDoor);
	}
	if (P.Ok() && Root->HasField(TEXT("rearRightDoor")))
	{
		ReadVehicleOpening(P, Root, TEXT("rearRightDoor"), TEXT("door"), D.RearRightDoor);
	}
	if (P.Ok() && Root->HasField(TEXT("horn")))
	{
		ReadVehicleHorn(P, Root, D);
	}

	TSharedPtr<FJsonObject> Camera;
	if (P.Ok() && P.Object(Root, TEXT(""), TEXT("camera"), Camera)
		&& P.Keys(Camera, TEXT("/camera"), { TEXT("armLength"), TEXT("height"), TEXT("boomLocation") }, { TEXT("armLength"), TEXT("height") }))
	{
		P.Number(Camera, TEXT("/camera"), TEXT("armLength"), TEXT("camera/armLength"), D.CameraArmLength);
		P.Number(Camera, TEXT("/camera"), TEXT("height"), TEXT("camera/height"), D.CameraHeight);
		// Where the chase camera orbits; optional.
		if (P.Ok() && Camera->HasField(TEXT("boomLocation")))
		{
			D.bCameraBoom = P.Vector(Camera->TryGetField(TEXT("boomLocation")), TEXT("/camera/boomLocation"), TEXT("camera/boomLocation/*"), D.CameraBoomLocation);
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Boxes = nullptr;
	if (P.Ok() && P.Array(Root->TryGetField(TEXT("collision")), TEXT("/collision"), 1, FMantleVehicleLimits::MaxCollisionBoxes, Boxes))
	{
		for (int32 Index = 0; Index < Boxes->Num() && P.Ok(); ++Index)
		{
			const FString Pointer = FString::Printf(TEXT("/collision/%d"), Index);
			const TSharedPtr<FJsonValue>& Value = (*Boxes)[Index];
			const TSharedPtr<FJsonObject> Box = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Box.IsValid())
			{
				P.Fail(Pointer, TEXT("must be an object"));
				break;
			}
			FMantleVehicleBoxDesc B;
			if (P.Keys(Box, Pointer, { TEXT("center"), TEXT("extent") }, { TEXT("center"), TEXT("extent") })
				&& P.Vector(Box->TryGetField(TEXT("center")), Pointer + TEXT("/center"), TEXT("collision/*/center/*"), B.Center)
				&& P.Vector(Box->TryGetField(TEXT("extent")), Pointer + TEXT("/extent"), TEXT("collision/*/extent/*"), B.Extent))
			{
				D.Collision.Add(B);
			}
		}
	}

	if (P.Ok() && Root->HasField(TEXT("materials")))
	{
		TSharedPtr<FJsonObject> Materials;
		if (P.Object(Root, TEXT(""), TEXT("materials"), Materials))
		{
			if (Materials->Values.Num() > FMantleVehicleLimits::MaxSections)
			{
				P.Fail(TEXT("/materials"), FString::Printf(TEXT("names %d sections; a body has at most %d"),
					Materials->Values.Num(), FMantleVehicleLimits::MaxSections));
			}
			for (const auto& Pair : Materials->Values)
			{
				const FString Section(Pair.Key.ToView());
				FString Id;
				if (Section.IsEmpty() || Section.Len() > MaxSectionNameLength || !Pair.Value.IsValid()
					|| !Pair.Value->TryGetString(Id) || !IsVehicleMaterialId(Id))
				{
					P.Fail(TEXT("/materials/") + Section, TEXT("must name a body section and an uploaded or built-in material's id"));
					break;
				}
				D.Materials.Add(Section, Id);
			}
		}
	}

	// (f) and liveries: optional, and absent from a vehicle without them.
	if (P.Ok() && Root->HasField(TEXT("paint")))
	{
		ReadVehiclePaint(P, Root, D);
	}
	if (P.Ok() && Root->HasField(TEXT("lights")))
	{
		ReadVehicleLights(P, Root, D);
	}
	if (P.Ok() && Root->HasField(TEXT("liveries")))
	{
		ReadVehicleLiveries(P, Root, D);
	}
	else if (P.Ok() && Root->HasField(TEXT("liveryNames")))
	{
		P.Fail(TEXT("/liveryNames"), TEXT("has no liveries to name"));
	}
	else if (P.Ok() && Root->HasField(TEXT("liveryGlow")))
	{
		P.Fail(TEXT("/liveryGlow"), TEXT("has no liveries to light up"));
	}
	if (P.Ok() && Root->HasField(TEXT("liveryUV")))
	{
		P.Int(Root, TEXT(""), TEXT("liveryUV"), TEXT("liveryUV"), D.LiveryUV);
	}
	if (P.Ok() && Root->HasField(TEXT("defaultLivery")))
	{
		P.Int(Root, TEXT(""), TEXT("defaultLivery"), TEXT("defaultLivery"), D.DefaultLivery);
	}
	// (b): after the wheels, which the linkage may not move.
	if (P.Ok() && Root->HasField(TEXT("linkage")))
	{
		ReadVehicleLinkage(P, Root, D);
	}
	// Item 2: optional, and absent from a vehicle without parts.
	if (P.Ok() && Root->HasField(TEXT("parts")))
	{
		ReadVehicleParts(P, Root, D);
	}

	// The movement type's block, after the wheels and the seats its rules read.
	if (P.Ok())
	{
		CheckVehicleMovementBlocks(P, Root, D.MovementType);
	}
	if (P.Ok() && D.MovementType == EMantleVehicleMovementKind::Plane)
	{
		ReadVehicleFlight(P, Root, D);
	}
	if (P.Ok() && D.MovementType == EMantleVehicleMovementKind::Helicopter)
	{
		ReadVehicleHelicopter(P, Root, D);
	}
	if (P.Ok() && D.MovementType == EMantleVehicleMovementKind::Hover)
	{
		ReadVehicleHover(P, Root, D);
	}
	if (P.Ok() && D.MovementType == EMantleVehicleMovementKind::Boat)
	{
		ReadVehicleBoat(P, Root, D);
	}
	if (P.Ok() && D.MovementType == EMantleVehicleMovementKind::Trailer)
	{
		ReadVehicleTrailer(P, Root, D);
	}
	if (P.Ok() && Root->HasField(TEXT("hitch")))
	{
		ReadVehicleHitch(P, Root, D);
	}
	if (P.Ok() && D.MovementType == EMantleVehicleMovementKind::Tracked)
	{
		ReadVehicleTracked(P, Root, D);
	}

	if (P.Ok())
	{
		CheckVehicleRules(P, D);
	}
	if (P.Ok())
	{
		CheckVehicleMovementRules(P, D);
	}
	if (!P.Ok())
	{
		OutError = P.Error;
		return false;
	}
	Out = MoveTemp(D);
	return true;
}

bool FMantleVehicleAssetReader::ResolveMovementBones(FMantleVehicleDesc& D, const TConstArrayView<FMantleSkinnedMeshBone> Bones, FString& OutError)
{
	using namespace MantleVehicleAssetPrivate;

	if (Bones.Num() == 0)
	{
		return true;
	}
	auto FindBone = [&Bones](const FName Name)
	{
		return Bones.IndexOfByPredicate([Name](const FMantleSkinnedMeshBone& Bone) { return Bone.Name == Name; });
	};
	TSet<int32> WheelBones;
	TSet<int32> CarriesWheel;
	for (const FMantleVehicleWheelDesc& Wheel : D.Wheels)
	{
		const int32 Found = FindBone(Wheel.Bone);
		if (Found != INDEX_NONE)
		{
			WheelBones.Add(Found);
		}
		for (int32 Bone = Found; Bone != INDEX_NONE; Bone = Bones[Bone].ParentIndex)
		{
			CarriesWheel.Add(Bone);
		}
	}

	// How the movement blocks use a bone: a posed one (an aerofoil's, a spin bone, a track's roller) is not the root, a wheel's or one a wheel hangs from; the fork is neither the
	// root nor a wheel's; a grip's bone is any (an unnamed one is the root); a thruster's or a rotor's is a reference only.
	enum class EUse : uint8
	{
		Reference,
		Posed,
		Fork,
		Grip,
	};
	struct FRef
	{
		FName* Name;
		FString Pointer;
		EUse Use;
	};
	TArray<FRef> Refs;
	auto AddSpins = [&Refs](const TCHAR* Block, TArray<FMantleVehicleSpinBoneDesc>& Spins)
	{
		for (int32 Index = 0; Index < Spins.Num(); ++Index)
		{
			Refs.Add({ &Spins[Index].Bone, FString::Printf(TEXT("%s spin bone %d"), Block, Index), EUse::Posed });
		}
	};
	auto AddGrips = [&Refs](const TCHAR* What, FMantleVehicleGripPairDesc& Pair)
	{
		Refs.Add({ &Pair.Left.Bone, FString::Printf(TEXT("%s left grip"), What), EUse::Grip });
		Refs.Add({ &Pair.Right.Bone, FString::Printf(TEXT("%s right grip"), What), EUse::Grip });
	};
	if (D.MovementType == EMantleVehicleMovementKind::Plane)
	{
		for (int32 Index = 0; Index < D.Flight.Aerofoils.Num(); ++Index)
		{
			if (!D.Flight.Aerofoils[Index].Bone.IsNone())
			{
				Refs.Add({ &D.Flight.Aerofoils[Index].Bone, FString::Printf(TEXT("aerofoil %d"), Index), EUse::Posed });
			}
		}
		for (int32 Index = 0; Index < D.Flight.Thrusters.Num(); ++Index)
		{
			if (!D.Flight.Thrusters[Index].Bone.IsNone())
			{
				Refs.Add({ &D.Flight.Thrusters[Index].Bone, FString::Printf(TEXT("thruster %d"), Index), EUse::Reference });
			}
		}
		AddSpins(TEXT("flight"), D.Flight.SpinBones);
		if (D.Flight.bPilotGrips)
		{
			AddGrips(TEXT("pilot's"), D.Flight.PilotGrips);
		}
	}
	if (D.MovementType == EMantleVehicleMovementKind::Helicopter)
	{
		for (int32 Index = 0; Index < D.Helicopter.Rotors.Num(); ++Index)
		{
			if (!D.Helicopter.Rotors[Index].Bone.IsNone())
			{
				Refs.Add({ &D.Helicopter.Rotors[Index].Bone, FString::Printf(TEXT("rotor %d"), Index), EUse::Reference });
			}
		}
		AddSpins(TEXT("helicopter"), D.Helicopter.SpinBones);
		if (D.Helicopter.bPilotGrips)
		{
			AddGrips(TEXT("pilot's"), D.Helicopter.PilotGrips);
		}
	}
	// A tracked vehicle's sprockets, idlers and return rollers spin at their belt's speed: posed, so free of the root and the road wheels.
	if (D.MovementType == EMantleVehicleMovementKind::Tracked)
	{
		for (int32 Index = 0; Index < D.Tracked.Rollers.Num(); ++Index)
		{
			Refs.Add({ &D.Tracked.Rollers[Index].Bone, FString::Printf(TEXT("track roller %d"), Index), EUse::Posed });
		}
	}
	if (D.bRider)
	{
		Refs.Add({ &D.Rider.ForkBone, TEXT("rider's fork"), EUse::Fork });
		AddGrips(TEXT("handlebar"), D.Rider.Handlebar);
		AddGrips(TEXT("foot peg"), D.Rider.FootPegs);
	}

	for (const FRef& Ref : Refs)
	{
		if (Ref.Name->IsNone())
		{
			// A grip left to the cook: the body's root bone.
			if (Ref.Use == EUse::Grip)
			{
				*Ref.Name = Bones[0].Name;
				continue;
			}
		}
		const int32 Bone = FindBone(*Ref.Name);
		if (Bone == INDEX_NONE)
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's %s names bone %s, which is not in its body"), *Ref.Pointer, *Ref.Name->ToString()));
		}
		if ((Ref.Use == EUse::Posed || Ref.Use == EUse::Fork) && Bone == 0)
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's %s names the root bone %s, which carries the chassis; give it a bone of its own under the root"),
				*Ref.Pointer, *Ref.Name->ToString()));
		}
		if (Ref.Use == EUse::Posed && CarriesWheel.Contains(Bone))
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's %s names bone %s, which is a wheel's or carries one, so the wheel would turn with it; give it a bone of its own"),
				*Ref.Pointer, *Ref.Name->ToString()));
		}
		if ((Ref.Use == EUse::Fork || Ref.Use == EUse::Grip) && WheelBones.Contains(Bone))
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's %s names bone %s, a wheel's bone, which spins"), *Ref.Pointer, *Ref.Name->ToString()));
		}
		// The body's own spelling, which the skeleton and the simulation modules use.
		*Ref.Name = Bones[Bone].Name;
	}
	return true;
}

bool FMantleVehicleAssetReader::CheckTrackedLayout(const FMantleVehicleDesc& Desc, const TConstArrayView<FVector> WheelPositions, FString& OutError)
{
	using namespace MantleVehicleAssetPrivate;

	if (Desc.MovementType != EMantleVehicleMovementKind::Tracked)
	{
		return true;
	}
	if (WheelPositions.Num() != Desc.Wheels.Num())
	{
		return FailVehicle(OutError, FString::Printf(TEXT("that tracked vehicle has %d wheels but %d wheel positions"), Desc.Wheels.Num(), WheelPositions.Num()));
	}
	// Each road wheel is on the track of its side: the sign of its bone's rest Y (as WheelSide). A wheel within a centimeter of the centerline belongs to
	// neither: its side cannot be told, so it is refused rather than guessed.
	int32 Count[2] = { 0, 0 };
	double SumAbsY[2] = { 0.0, 0.0 };
	double MinX = TNumericLimits<double>::Max();
	double MaxX = -TNumericLimits<double>::Max();
	double SumRadius = 0.0;
	for (int32 Index = 0; Index < Desc.Wheels.Num(); ++Index)
	{
		const FVector& Position = WheelPositions[Index];
		if (FMath::Abs(Position.Y) < FMantleVehicleLimits::TrackSideMinOffset)
		{
			return FailVehicle(OutError, FString::Printf(
				TEXT("that tracked vehicle's wheel %d (bone %s) is on the centerline (Y %.2f cm), so it is on neither track; move its bone at least %g cm to the left (-Y) or the right (+Y)"),
				Index, *Desc.Wheels[Index].Bone.ToString(), Position.Y, FMantleVehicleLimits::TrackSideMinOffset));
		}
		const int32 Side = Position.Y < 0.0 ? 0 : 1;
		++Count[Side];
		SumAbsY[Side] += FMath::Abs(Position.Y);
		MinX = FMath::Min(MinX, Position.X);
		MaxX = FMath::Max(MaxX, Position.X);
		SumRadius += Desc.Wheels[Index].Radius;
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		if (Count[Side] < FMantleVehicleLimits::MinTrackRoadWheelsPerSide || Count[Side] > FMantleVehicleLimits::MaxTrackRoadWheelsPerSide)
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that tracked vehicle has %d road wheels on its %s track; each track has %d to %d"), Count[Side],
				Side == 0 ? TEXT("left (-Y)") : TEXT("right (+Y)"), FMantleVehicleLimits::MinTrackRoadWheelsPerSide, FMantleVehicleLimits::MaxTrackRoadWheelsPerSide));
		}
	}
	// Turning on the spot: each track slides sideways against its own lateral resistance, which twists back harder the longer the track is against the
	// gauge that levers it round. Past l / B x lateralShare = 2 the tracks' grip cannot turn it (the cook's and validate.py's rule).
	const double Gauge = SumAbsY[0] / Count[0] + SumAbsY[1] / Count[1];
	const double ContactLength = (MaxX - MinX) + SumRadius / Desc.Wheels.Num();
	const double TurnRatio = ContactLength / Gauge * Desc.Tracked.LateralShare;
	if (TurnRatio >= FMantleVehicleLimits::TrackedMaxTurnRatio)
	{
		return FailVehicle(OutError, FString::Printf(
			TEXT("this tracked vehicle can't turn on the spot: its tracks are too long for their gauge (contact length %.0f cm over gauge %.0f cm, times lateralShare %g, is %.2f; it must be under %g)"),
			ContactLength, Gauge, Desc.Tracked.LateralShare, TurnRatio, FMantleVehicleLimits::TrackedMaxTurnRatio));
	}
	return true;
}

namespace MantleVehicleAssetPrivate
{
	/**
	 * The collision section: uint32 byte length, then uint32 vertexCount, uint32 indexCount, float32 x3 per vertex, uint32 per index. Strict: the length
	 * is exactly what the counts say, whole triangles, at most the body's triangle limit, every number finite, every index a vertex.
	 */
	bool ReadVehicleCollision(MantleCookedFormat::FCursor& Cursor, FMantleVehicleAsset& Out, FString& OutError)
	{
		const uint32 SectionBytes = Cursor.U32();
		if (Cursor.Failed() || SectionBytes < 8 || !Cursor.Has(SectionBytes))
		{
			return FailVehicle(OutError, TEXT("that vehicle is incomplete or corrupt (collision)"));
		}
		const uint32 NumVertices = Cursor.U32();
		const uint32 NumIndices = Cursor.U32();
		const uint32 MaxIndices = 3u * static_cast<uint32>(FMantleVehicleLimits::MaxTriangles);
		if (Cursor.Failed() || NumVertices == 0 || NumIndices == 0 || NumIndices % 3 != 0 || NumIndices > MaxIndices || NumVertices > NumIndices)
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's collision has %u vertices and %u indices, which are not whole triangles within the limit"), NumVertices, NumIndices));
		}
		const uint64 Expected = 8ull + 12ull * NumVertices + 4ull * NumIndices;
		if (Expected != SectionBytes)
		{
			return FailVehicle(OutError, TEXT("that vehicle's collision is not the size its counts say"));
		}
		if (!Cursor.Array(Out.CollisionPositions, NumVertices) || !Cursor.Array(Out.CollisionIndices, NumIndices))
		{
			return FailVehicle(OutError, TEXT("that vehicle is incomplete or corrupt (collision)"));
		}
		for (const FVector3f& Position : Out.CollisionPositions)
		{
			if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) || !FMath::IsFinite(Position.Z))
			{
				return FailVehicle(OutError, TEXT("that vehicle's collision has a vertex that is not a finite number"));
			}
		}
		for (const uint32 Index : Out.CollisionIndices)
		{
			if (Index >= NumVertices)
			{
				return FailVehicle(OutError, TEXT("that vehicle's collision has an index past its vertices"));
			}
		}
		return true;
	}
}

bool FMantleVehicleAssetReader::Read(const TConstArrayView<uint8> Data, FMantleVehicleAsset& Out, FString& OutError)
{
	using namespace MantleVehicleAssetPrivate;
	using MantleCookedFormat::FCursor;

	Out = FMantleVehicleAsset();
	FCursor Cursor(Data);
	if (!Cursor.Magic("MVH1"))
	{
		return FailVehicle(OutError, TEXT("that asset is not a Mantle vehicle"));
	}
	const uint32 Version = Cursor.U32();
	if (Cursor.Failed())
	{
		return FailVehicle(OutError, TEXT("that vehicle is incomplete (header)"));
	}
	if (Version < 1 || Version > SupportedVersion)
	{
		return FailVehicle(OutError, FString::Printf(
			TEXT("that vehicle was cooked for a newer version of Mantle (format %u, this build reads %u)"), Version, SupportedVersion));
	}

	const uint32 DocumentBytes = Cursor.U32();
	if (Cursor.Failed() || DocumentBytes < 1 || DocumentBytes > static_cast<uint32>(MaxDocumentBytes) || !Cursor.Has(DocumentBytes))
	{
		return FailVehicle(OutError, TEXT("that vehicle is incomplete or corrupt (document)"));
	}
	const TConstArrayView<uint8> Document(Data.GetData() + Cursor.Offset(), static_cast<int32>(DocumentBytes));
	Cursor.Skip(DocumentBytes);

	const uint32 BodyBytes = Cursor.U32();
	if (Cursor.Failed() || BodyBytes < 1 || !Cursor.Has(BodyBytes))
	{
		return FailVehicle(OutError, TEXT("that vehicle is incomplete or corrupt (body)"));
	}
	const TConstArrayView<uint8> BodyData(Data.GetData() + Cursor.Offset(), static_cast<int32>(BodyBytes));
	Cursor.Skip(BodyBytes);

	// Version 2: the attached parts' collision triangles (the cook's encodeVehicleCollision). Version 1 has none.
	if (Version >= 2 && !ReadVehicleCollision(Cursor, Out, OutError))
	{
		return false;
	}
	if (Cursor.Failed() || Cursor.Remaining() != 0)
	{
		return FailVehicle(OutError, TEXT("that vehicle has bytes after its body"));
	}

	FString Why;
	if (!ParseDocument(Document, Out.Desc, Why))
	{
		return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's document is not valid: %s"), *Why));
	}

	FMantleSkinnedMeshReadResult Body = FMantleSkinnedMeshReader::Read(BodyData);
	if (!Body.bSuccess)
	{
		return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's body is not valid: %s"), *Body.Error));
	}
	if (Body.Header.Role != EMantleSkinnedMeshRole::VehicleBody)
	{
		return FailVehicle(OutError, TEXT("that vehicle's body is not a vehicle body"));
	}
	if (Body.Mesh.Bones.Num() > FMantleVehicleLimits::MaxBones || !Body.Mesh.HasReferencePose())
	{
		return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's body has %d bones (at most %d, with a reference pose)"),
			Body.Mesh.Bones.Num(), FMantleVehicleLimits::MaxBones));
	}
	Out.Body = MoveTemp(Body.Mesh);

	// The reference pose in component space: each bone's local transform on its parent's.
	const TArray<FMantleSkinnedMeshBone>& Bones = Out.Body.Bones;
	TArray<FTransform> Component;
	Component.SetNum(Bones.Num());
	for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
	{
		const FTransform& Local = Out.Body.ReferencePose[Bone];
		Component[Bone] = Bones[Bone].ParentIndex >= 0 ? Local * Component[Bones[Bone].ParentIndex] : Local;
	}
	Out.RootBoneTransform = Component[0];

	for (int32 Wheel = 0; Wheel < Out.Desc.Wheels.Num(); ++Wheel)
	{
		FMantleVehicleWheelDesc& Desc = Out.Desc.Wheels[Wheel];
		int32 Found = INDEX_NONE;
		for (int32 Bone = 0; Bone < Bones.Num() && Found == INDEX_NONE; ++Bone)
		{
			if (Bones[Bone].Name == Desc.Bone)
			{
				Found = Bone;
			}
		}
		if (Found <= 0)
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's wheel %d names bone %s, which is %s"), Wheel, *Desc.Bone.ToString(),
				Found == 0 ? TEXT("the root") : TEXT("not in its body")));
		}
		// The body's own spelling, which the skeleton and the simulation modules use.
		Desc.Bone = Bones[Found].Name;
		Out.WheelPositions.Add(Component[Found].GetLocation());
	}
	// A tracked vehicle's two tracks, now that its road wheels have their places.
	if (!CheckTrackedLayout(Out.Desc, Out.WheelPositions, Why))
	{
		return FailVehicle(OutError, Why);
	}

	// (b): every bone the linkage names is the body's (in its spelling), and none it moves is the root, a wheel
	// bone or a bone a wheel hangs from: the cook refuses those (resolveLinkage), and the wheels are the simulation's.
	auto FindBone = [&Bones](const FName Name)
	{
		return Bones.IndexOfByPredicate([Name](const FMantleSkinnedMeshBone& Bone) { return Bone.Name == Name; });
	};
	TSet<int32> CarriesWheel;
	for (const FMantleVehicleWheelDesc& Wheel : Out.Desc.Wheels)
	{
		for (int32 Bone = FindBone(Wheel.Bone); Bone != INDEX_NONE; Bone = Bones[Bone].ParentIndex)
		{
			CarriesWheel.Add(Bone);
		}
	}
	for (int32 Index = 0; Index < Out.Desc.Linkage.Num(); ++Index)
	{
		FMantleVehicleLinkageRule& Rule = Out.Desc.Linkage[Index];
		for (FName* Name : { &Rule.Bone, &Rule.End, &Rule.Target, &Rule.Up, &Rule.Source })
		{
			if (Name->IsNone())
			{
				continue;
			}
			const int32 Bone = FindBone(*Name);
			if (Bone == INDEX_NONE)
			{
				return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's linkage rule %d names bone %s, which is not in its body"), Index,
					*Name->ToString()));
			}
			*Name = Bones[Bone].Name;
			if ((Name == &Rule.Bone || Name == &Rule.End) && CarriesWheel.Contains(Bone))
			{
				return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's linkage rule %d moves bone %s, which is the root or carries a wheel"),
					Index, *Name->ToString()));
			}
		}
	}

	// Every bone the car clips turn (the steering wheel's, the doors', the trunk lid's, the hood's) is the body's (in its spelling), and
	// none is the root, a wheel bone or a bone a wheel hangs from: the cook refuses those (resolveCarParts).
	for (FName* Name : { &Out.Desc.SteeringWheelBone, &Out.Desc.SeatDoor.Bone, &Out.Desc.PassengerSeatDoor.Bone, &Out.Desc.TrunkLid.Bone,
		&Out.Desc.Hood.Hinge.Bone, &Out.Desc.RearLeftDoor.Hinge.Bone, &Out.Desc.RearRightDoor.Hinge.Bone })
	{
		if (Name->IsNone())
		{
			continue;
		}
		const int32 Bone = FindBone(*Name);
		if (Bone == INDEX_NONE)
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle turns bone %s with the car clips, which is not in its body"), *Name->ToString()));
		}
		if (Bone == 0 || CarriesWheel.Contains(Bone))
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle turns bone %s with the car clips, which is the root or carries a wheel"),
				*Name->ToString()));
		}
		*Name = Bones[Bone].Name;
	}

	// Every bone a contact point is on is the body's (in its spelling): the cook refuses others (resolveContacts), and a
	// wheel's the rules already have.
	for (FMantleVehicleSeatContactsDesc* Contacts : { &Out.Desc.SeatContacts, &Out.Desc.PassengerSeatContacts })
	{
		for (FMantleVehicleContactDesc* Point : { &Contacts->Pelvis, &Contacts->LeftHand, &Contacts->RightHand, &Contacts->LeftFoot, &Contacts->RightFoot })
		{
			if (Point->Bone.IsNone())
			{
				continue;
			}
			const int32 Bone = FindBone(Point->Bone);
			if (Bone == INDEX_NONE)
			{
				return FailVehicle(OutError, FString::Printf(TEXT("that vehicle puts a contact point on bone %s, which is not in its body"),
					*Point->Bone.ToString()));
			}
			Point->Bone = Bones[Bone].Name;
		}
	}

	// Item 2: every part rides a bone of the body (any one), named in the body's spelling for the socket it attaches to.
	for (int32 Index = 0; Index < Out.Desc.Parts.Num(); ++Index)
	{
		FMantleVehiclePartDesc& Part = Out.Desc.Parts[Index];
		const int32 Bone = FindBone(Part.Bone);
		if (Bone == INDEX_NONE)
		{
			return FailVehicle(OutError, FString::Printf(TEXT("that vehicle's part %d rides bone %s, which is not in its body"), Index,
				*Part.Bone.ToString()));
		}
		Part.Bone = Bones[Bone].Name;
	}

	// Every bone the movement blocks and the rider name is the body's (in its spelling); the cook refuses the rest (resolveMovement).
	if (!ResolveMovementBones(Out.Desc, Out.Body.Bones, Why))
	{
		return FailVehicle(OutError, Why);
	}
	return true;
}

TSharedPtr<const FMantleVehicleBodyCollision> FMantleVehicleBodyCollision::FromBody(const FMantleSkinnedMesh& Body, const TConstArrayView<FName> WheelBones)
{
	if (Body.LODs.Num() == 0)
	{
		return nullptr;
	}
	const FMantleSkinnedMeshLOD& Lod = Body.LODs[0];
	const int32 NumVertices = Lod.Positions.Num();
	const int32 Slots = Lod.NumInfluences;
	if (NumVertices == 0 || Lod.Indices.Num() < 3 || Slots <= 0
		|| Lod.InfluenceBones.Num() < NumVertices * Slots || Lod.InfluenceWeights.Num() < NumVertices * Slots)
	{
		return nullptr;
	}

	TArray<bool> BoneIsWheel;
	BoneIsWheel.Init(false, Body.Bones.Num());
	for (int32 Bone = 0; Bone < Body.Bones.Num(); ++Bone)
	{
		BoneIsWheel[Bone] = WheelBones.Contains(Body.Bones[Bone].Name);
	}

	// A vertex is a wheel's when the bone that moves it most is a wheel bone (the first of equal weights wins, as the cook reads them).
	TArray<bool> WheelVertex;
	WheelVertex.Init(false, NumVertices);
	for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
	{
		int32 Heaviest = 0;
		for (int32 Slot = 1; Slot < Slots; ++Slot)
		{
			if (Lod.InfluenceWeights[Vertex * Slots + Slot] > Lod.InfluenceWeights[Vertex * Slots + Heaviest])
			{
				Heaviest = Slot;
			}
		}
		const int32 Bone = Lod.InfluenceBones[Vertex * Slots + Heaviest];
		WheelVertex[Vertex] = BoneIsWheel.IsValidIndex(Bone) && BoneIsWheel[Bone];
	}

	TSharedRef<FMantleVehicleBodyCollision> Out = MakeShared<FMantleVehicleBodyCollision>();
	TArray<int32> Remap;
	Remap.Init(INDEX_NONE, NumVertices);
	for (int32 First = 0; First + 2 < Lod.Indices.Num(); First += 3)
	{
		const uint32 Raw[3] = { Lod.Indices[First], Lod.Indices[First + 1], Lod.Indices[First + 2] };
		if (Raw[0] >= static_cast<uint32>(NumVertices) || Raw[1] >= static_cast<uint32>(NumVertices) || Raw[2] >= static_cast<uint32>(NumVertices))
		{
			continue;
		}
		const int32 Corners[3] = { static_cast<int32>(Raw[0]), static_cast<int32>(Raw[1]), static_cast<int32>(Raw[2]) };
		if (WheelVertex[Corners[0]] || WheelVertex[Corners[1]] || WheelVertex[Corners[2]])
		{
			continue;
		}
		const FVector3f& A = Lod.Positions[Corners[0]];
		const FVector3f& B = Lod.Positions[Corners[1]];
		const FVector3f& C = Lod.Positions[Corners[2]];
		if (FVector3f::CrossProduct(B - A, C - A).SizeSquared() <= UE_SMALL_NUMBER)
		{
			continue;
		}
		for (const int32 Vertex : Corners)
		{
			if (Remap[Vertex] == INDEX_NONE)
			{
				Remap[Vertex] = Out->Positions.Add(Lod.Positions[Vertex]);
			}
			Out->Indices.Add(Remap[Vertex]);
		}
	}
	if (Out->Indices.Num() == 0)
	{
		return nullptr;
	}
	return Out;
}

TSharedPtr<const FMantleVehicleBodyCollision> FMantleVehicleBodyCollision::WithParts(const TSharedPtr<const FMantleVehicleBodyCollision>& Body,
	const TConstArrayView<FVector3f> PartPositions, const TConstArrayView<uint32> PartIndices)
{
	TSharedRef<FMantleVehicleBodyCollision> Out = MakeShared<FMantleVehicleBodyCollision>();
	if (Body.IsValid())
	{
		Out->Positions = Body->Positions;
		Out->Indices = Body->Indices;
	}
	const int32 FirstVertex = Out->Positions.Num();
	const uint32 NumVertices = static_cast<uint32>(PartPositions.Num());
	Out->Positions.Append(PartPositions.GetData(), PartPositions.Num());
	for (int32 First = 0; First + 2 < PartIndices.Num(); First += 3)
	{
		if (PartIndices[First] >= NumVertices || PartIndices[First + 1] >= NumVertices || PartIndices[First + 2] >= NumVertices)
		{
			continue;
		}
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Out->Indices.Add(FirstVertex + static_cast<int32>(PartIndices[First + Corner]));
		}
	}
	if (Out->Indices.Num() == 0)
	{
		return nullptr;
	}
	return Out;
}

UMantleBuiltVehicle* UMantleBuiltVehicle::Build(const FMantleVehicleAsset& Asset, UObject* Outer, FString* OutError)
{
	check(IsInGameThread());
	auto Fail = [OutError](const FString& Why) -> UMantleBuiltVehicle*
	{
		if (OutError)
		{
			*OutError = Why;
		}
		return nullptr;
	};
	const FMantleSkinnedMesh& Body = Asset.Body;
	if (Body.Bones.Num() == 0 || Body.ReferencePose.Num() != Body.Bones.Num())
	{
		return Fail(TEXT("the body has no bones or no reference pose"));
	}
	UObject* Owner = Outer ? Outer : GetTransientPackage();

	// A skeleton of the body's own: its bone table and reference pose, made the way the engine
	// makes a skeleton from its first mesh.
	FReferenceSkeleton Reference;
	{
		FReferenceSkeletonModifier Modifier(Reference, nullptr);
		for (int32 Bone = 0; Bone < Body.Bones.Num(); ++Bone)
		{
			const FName Name = Body.Bones[Bone].Name;
			Modifier.Add(FMeshBoneInfo(Name, Name.ToString(), Body.Bones[Bone].ParentIndex), Body.ReferencePose[Bone]);
		}
	}
	USkeletalMesh* Template = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	Template->SetRefSkeleton(Reference);
	USkeleton* Skeleton = NewObject<USkeleton>(Owner, NAME_None, RF_Transient);
	Skeleton->MergeAllBonesToBoneTree(Template, /*bShowProgress*/ false);

	FMantleSkinnedMeshBuildParams Params;
	Params.Skeleton = Skeleton;
	// Every LOD the cook wrote (limits.json lods, vehicle_body), at the builder's screen sizes (lods.screenSizes).
	Params.MaxLODs = Body.LODs.Num();
	Params.Outer = Owner;
	// Nothing reads a vehicle body back: a cooked client drops the CPU copies once the GPU has them.
	Params.bKeepCPUData = false;
	FString Error;
	USkeletalMesh* Mesh = FMantleRuntimeSkeletalMeshBuilder::Build(Body, Params, &Error);
	if (!Mesh)
	{
		return Fail(FString::Printf(TEXT("the body could not be built: %s"), *Error));
	}

	UMantleBuiltVehicle* Vehicle = NewObject<UMantleBuiltVehicle>(Owner, NAME_None, RF_Transient);
	Vehicle->Mesh = Mesh;
	Vehicle->Skeleton = Skeleton;
	Vehicle->Desc = Asset.Desc;
	Vehicle->WheelPositions = Asset.WheelPositions;
	Vehicle->RootBoneTransform = Asset.RootBoneTransform;
	TArray<FName> WheelBones;
	for (const FMantleVehicleWheelDesc& Wheel : Asset.Desc.Wheels)
	{
		WheelBones.Add(Wheel.Bone);
	}
	Vehicle->BodyCollision = FMantleVehicleBodyCollision::FromBody(Body, WheelBones);
	if (Asset.CollisionIndices.Num() > 0)
	{
		Vehicle->BodyCollision = FMantleVehicleBodyCollision::WithParts(Vehicle->BodyCollision, Asset.CollisionPositions, Asset.CollisionIndices);
	}
	return Vehicle;
}
