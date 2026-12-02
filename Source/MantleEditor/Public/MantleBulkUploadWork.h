// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleBulkUpload.h"
#include "MantleCosmeticExport.h"

/**
 * The real worker behind the bulk upload: for each job it loads the source asset, builds the same package the Cosmetics panel
 * builds with its default settings for that kind of item, and uploads it with FMantleCosmeticUploadSession (which already
 * sends only what Mantle does not have, and remembers the item it created so a second run never makes it twice).
 */
namespace MantleBulkUploadWork
{
	/** A worker that talks to Mantle. */
	MANTLEEDITOR_API TSharedRef<IMantleBulkWork> Make();

	/** The draft a job stands for: its asset, kind, slot, name, offers, tags and declaration. False with a sentence when the kind or asset is unknown. */
	/**
	 * What the Cosmetics panel does to a draft right before Build (FMantleEditorActions::PrepareCosmeticBuild, for the route the
	 * source body was converted on): an avatar's publication mode and converted face, the Outfit fit check. False with the
	 * blockers when the draft must not be built. The bulk worker and a test both go through here.
	 */
	MANTLEEDITOR_API bool PrepareDraft(FMantleCosmeticDraft& Draft, TArray<FMantleCosmeticIssue>& OutBlockers);

	MANTLEEDITOR_API bool MakeDraft(const FMantleBulkJob& Job, FMantleCosmeticDraft& OutDraft, FString& OutError);
}
