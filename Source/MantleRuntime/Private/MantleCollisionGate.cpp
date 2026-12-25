// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCollisionGate.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "MantleCellArea.h"
#include "MantleRuntime.h"

double FMantleCollisionGate::RadiusCm(const double BodyRadiusCm, const double SpeedCmPerSecond)
{
	return FMath::Max(BodyRadiusCm, 0.0) + MarginCm + FMath::Max(SpeedCmPerSecond, 0.0) * LookaheadSeconds;
}

bool FMantleCollisionGate::NextClosed(const bool bClosed, const bool bGroundStands, const double NowSeconds, double& InOutStandingSince)
{
	if (!bGroundStands)
	{
		InOutStandingSince = -1.0;
		return true;
	}
	if (!bClosed)
	{
		return false;
	}
	if (InOutStandingSince < 0.0)
	{
		InOutStandingSince = NowSeconds;
	}
	return NowSeconds - InOutStandingSince < ReopenSeconds;
}

void FMantleCollisionGate::UpdateSimulatedCharacter(ACharacter& Character)
{
	if (Character.GetLocalRole() != ROLE_SimulatedProxy)
	{
		return;
	}
	const UCapsuleComponent* Capsule = Character.GetCapsuleComponent();
	const bool bChanged = Update(Character.GetWorld(), Character.GetActorLocation(), Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 90.0,
		Character.GetReplicatedMovement().LinearVelocity.Size(), TEXT("character"), Character.GetName());
	UCharacterMovementComponent* Movement = Character.GetCharacterMovement();
	if (bClosed)
	{
		// No ground here: the copy stays where the server's updates put it. Gravity off is not enough: a simulated character that finds no floor goes into the engine's
		// falling mode all the same (CharacterMovementComponent.cpp:2331-2339), so it is kept out of every mode that simulates (MOVE_None returns before any of it).
		Character.bSimGravityDisabled = true;
		bOwnsSimGravityFlag = true;
		if (Movement && Movement->MovementMode != MOVE_None)
		{
			Movement->SetMovementMode(MOVE_None);
		}
	}
	else if (bOwnsSimGravityFlag)
	{
		Character.bSimGravityDisabled = false;
		bOwnsSimGravityFlag = false;
		if (Movement)
		{
			// The mode the server says it is in (it may have changed while this copy was held).
			Movement->ApplyNetworkMovementMode(Character.GetReplicatedMovementMode());
		}
	}
	if (bChanged)
	{
		UE_LOG(LogMantle, Log, TEXT("MANTLE_COL_GATE_MODE body=%s state=%s movement_mode=%s grav_disabled=%d"), *Character.GetName(), bClosed ? TEXT("closed") : TEXT("open"),
			Movement ? *Movement->GetMovementName() : TEXT("none"), Character.bSimGravityDisabled ? 1 : 0);
	}
}

bool FMantleCollisionGate::Update(UWorld* World, const FVector& Point, const double BodyRadiusCm, const double SpeedCmPerSecond, const TCHAR* Kind, const FString& Name)
{
	// Only a body that another machine owns asks (the callers return first for an authority body), so this is a client's: a dedicated server has none, and a standalone
	// game's authority bodies wait for their ground differently (AMantlePhysicsProp::BeginSimulation).
	if (!World)
	{
		return false;
	}
	const double Now = World->GetTimeSeconds();
	// Ground that goes is told by the streamer's take-down serial: ask again in this frame, not at the next interval.
	uint64 TakeDownSerial = 0;
	const bool bGroundMayHaveGone = FMantleCellArea::TakeDownSerial(World, /*bSolidOnly*/ true, TakeDownSerial) && TakeDownSerial != LastTakeDownSerial;
	LastTakeDownSerial = TakeDownSerial;
	const bool bDue = bGroundMayHaveGone || Now - LastAskSeconds >= AskIntervalSeconds || FVector::DistSquared(Point, LastAskPoint) >= ReaskDistanceCm * ReaskDistanceCm;
	if (bDue)
	{
		FMantleCellAreaQuery Query;
		Query.Point = Point;
		Query.RadiusCm = RadiusCm(BodyRadiusCm, SpeedCmPerSecond);
		Query.bSolidOnly = true;
		FMantleCellAreaState State;
		uint64 Serial = 0;
		// A world that builds no cells for this question (nothing streams here, or a standalone game keeps every solid thing) has ground everywhere.
		bLastGroundStands = !FMantleCellArea::Ask(World, Query, State, Serial) || State.AllStand();
		LastAskSeconds = Now;
		LastAskPoint = Point;
	}
	const bool bWasClosed = bClosed;
	bClosed = NextClosed(bClosed, bLastGroundStands, Now, StandingSince);
	if (bClosed == bWasClosed)
	{
		return false;
	}
	UE_LOG(LogMantle, Log, TEXT("MANTLE_COL_GATE body=%s kind=%s state=%s reason=%s t=%.2f at=(%.0f, %.0f, %.0f)"), *Name, Kind, bClosed ? TEXT("closed") : TEXT("open"),
		bClosed ? TEXT("the solid cells around it are not built here") : TEXT("the solid cells around it stand"), Now, Point.X, Point.Y, Point.Z);
	if (bClosed && FMantleCellArea::WaitReporter)
	{
		FMantleCellAreaQuery Waiting;
		Waiting.Point = Point;
		Waiting.RadiusCm = RadiusCm(BodyRadiusCm, SpeedCmPerSecond);
		Waiting.bSolidOnly = true;
		FMantleCellArea::WaitReporter(World, Waiting, Name, SpeedCmPerSecond);
	}
	return true;
}
