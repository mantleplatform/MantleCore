// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

/**
 * The slots a crowd look's worn entry may name (place.schema.json crowdLook wearing[].slot), for the place parser and the crowd spawner: avatar
 * descriptor v2's wear- and accessory-group slots (schema/avatar/limits.json), less nails and acc_ring (a ring's worn entry needs a finger a
 * crowd entry cannot carry).
 */
namespace MantleCrowdWornSlots
{
	inline const TCHAR* const Names[] = {
		TEXT("hair"), TEXT("eyebrows"), TEXT("eyelashes"), TEXT("facial_hair"), TEXT("top"), TEXT("bottom"),
		TEXT("footwear"), TEXT("socks"), TEXT("legwear"), TEXT("outerwear"), TEXT("gloves"),
		TEXT("acc_hat"), TEXT("acc_face"), TEXT("acc_neck"),
		TEXT("acc_shoulder_l"), TEXT("acc_shoulder_r"), TEXT("acc_front"), TEXT("acc_back"), TEXT("acc_waist"),
		TEXT("acc_eyes"), TEXT("acc_ear_l"), TEXT("acc_ear_r"), TEXT("acc_nose"), TEXT("acc_wrist_l"), TEXT("acc_wrist_r")
	};

	inline bool IsKnown(const FString& Slot)
	{
		for (const TCHAR* Known : Names)
		{
			if (Slot.Equals(Known, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}
}
