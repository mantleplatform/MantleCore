// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
class UMantleWeaponSource;

/**
 * The moment a consumable's effect lands when the creator brings their own Use clip (mantle #333, the document's hidden
 * useEffectSeconds). The creator never types it: it is a fixed share of the clip. Without a Use clip nothing is written and
 * the built-in clip's own moment applies. Pure editor code.
 */
struct FMantleConsumableEffect
{
	/** How far through the Use clip the effect lands. */
	static constexpr double ClipShare = 0.6;
	/** The effect lands at least this long before the clip ends. */
	static constexpr double EndMarginSeconds = 0.1;

	/** Sequence's length as Mantle's converted clip has it: whole frames at the place clip rate. */
	static double ConvertedSeconds(const UAnimSequence& Sequence);

	/** Seconds into a Use clip of ClipSeconds when the effect lands; unset for a clip with no length (it has no moment before its end). */
	static TOptional<double> MomentIn(double ClipSeconds);

	/** The document's useEffectSeconds for a source: set only for a consumable with a Use clip. Loads the clip. Game thread. */
	static TOptional<double> DocumentSeconds(const UMantleWeaponSource& Source);

	/**
	 * The line the builder shows beside the Use slot, with the time as it plays: a chosen use time speeds the clip up or slows it
	 * down, and the moment moves with it. Empty when DocumentSeconds is unset. Loads the clip. Game thread.
	 */
	static FText Line(const UMantleWeaponSource& Source);
};
