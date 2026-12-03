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
