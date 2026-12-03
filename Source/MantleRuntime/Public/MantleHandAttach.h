// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

class USceneComponent;
class USkeletalMesh;
class USkeletalMeshComponent;

/** Where an item held in the palm (a usable item, a consumable) sits on a body, #333. Shared: the game and the plugin's Hold preview place it alike. */
namespace MantleHandAttach
{
	struct FPalm
	{
		/** The socket or bone of the body to attach to. */
		FName Where;
		/** The palm, relative to Where. */
		FTransform Offset = FTransform::Identity;
	};

	/** The UEFN driver skeleton's palm socket (palm_l_Socket, palm_r_Socket), relative to its hand bone. */
	MANTLERUNTIME_API FTransform DriverPalmOnHand(bool bRightHand);

	/**
	 * The palm of one of Body's hands: its palm socket where it has one (the UEFN driver skeleton's), else its hand bone (hand_l, hand_r) with
	 * DriverPalmOnHand on it. Avatar bodies have no palm socket.
	 */
	MANTLERUNTIME_API FPalm FindPalm(const USkeletalMesh& Body, bool bRightHand);

	/**
	 * A hand bone's rotation in the body's mesh space (forward +Y, up +Z) with the arm in the relaxed carry: the first frame of
	 * M_Relaxed_Stand_Idle_Loop.
	 */
	MANTLERUNTIME_API FQuat RelaxedHandInBody(bool bRightHand);

	/**
	 * The grip of an item whose creator placed none, as a GripInMesh for AttachToPalm: the bottom center of MeshBounds (the item mesh's, in its
	 * own space) sits in the palm, and with the arm in the relaxed carry the mesh stands upright, its +Z up and its +X forward.
	 */
	MANTLERUNTIME_API FTransform DefaultGripInMesh(const FBox& MeshBounds, bool bRightHand);

	/** Attaches each of Items to Body with the grip point (GripInMesh, in the item mesh's space) in the palm. */
	MANTLERUNTIME_API void AttachToPalm(TConstArrayView<USceneComponent*> Items, USkeletalMeshComponent& Body, bool bRightHand,
		const FTransform& GripInMesh);
}
