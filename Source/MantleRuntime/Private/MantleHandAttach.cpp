// Copyright Joshua Eger. All Rights Reserved.
#include "MantleHandAttach.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

FTransform MantleHandAttach::DriverPalmOnHand(const bool bRightHand)
{
	// As the sockets sit on SK_UEFN_Mannequin, neither turned nor scaled (Mantle.UsableItem.PalmOnAnyBody holds these to the asset).
	return FTransform(bRightHand ? FVector(-7.5, 2.0, 0.0) : FVector(7.5, -2.35, 0.0));
}

MantleHandAttach::FPalm MantleHandAttach::FindPalm(const USkeletalMesh& Body, const bool bRightHand)
{
	const FName PalmSocket(bRightHand ? TEXT("palm_r_Socket") : TEXT("palm_l_Socket"));
	FPalm Out;
	if (Body.FindSocket(PalmSocket))
	{
		Out.Where = PalmSocket;
		return Out;
	}
	Out.Where = FName(bRightHand ? TEXT("hand_r") : TEXT("hand_l"));
	Out.Offset = DriverPalmOnHand(bRightHand);
	return Out;
}

FQuat MantleHandAttach::RelaxedHandInBody(const bool bRightHand)
{
	// Mantle.UsableItem.UprightDefaultGrip holds these to the idle.
	return (bRightHand ? FQuat(0.590967775, 0.285799062, 0.586783463, -0.474089815) : FQuat(0.448976976, 0.626815457, -0.174599909, 0.612402588)).GetNormalized();
}

FTransform MantleHandAttach::DefaultGripInMesh(const FBox& MeshBounds, const bool bRightHand)
{
	// The mesh's +X on the body's forward (+Y), its +Z on up.
	const FQuat Upright(FVector::UpVector, UE_DOUBLE_HALF_PI);
	const FVector Center = MeshBounds.GetCenter();
	// The grip's frame in the mesh: whatever the hand bone's must be for the mesh to come out upright.
	return FTransform(Upright.Inverse() * RelaxedHandInBody(bRightHand), FVector(Center.X, Center.Y, MeshBounds.Min.Z));
}

void MantleHandAttach::AttachToPalm(const TConstArrayView<USceneComponent*> Items, USkeletalMeshComponent& Body, const bool bRightHand,
	const FTransform& GripInMesh)
{
	const USkeletalMesh* BodyMesh = Body.GetSkeletalMeshAsset();
	if (!BodyMesh)
	{
		return;
	}
	const FPalm Palm = FindPalm(*BodyMesh, bRightHand);
	// The item in the palm's space, then the palm in the attach point's.
	const FTransform Relative = GripInMesh.Inverse() * Palm.Offset;
	for (USceneComponent* Item : Items)
	{
		Item->AttachToComponent(&Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Palm.Where);
		Item->SetRelativeTransform(Relative);
	}
}
