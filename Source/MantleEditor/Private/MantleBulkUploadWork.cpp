// Copyright Joshua Eger. All Rights Reserved.
#include "MantleBulkUploadWork.h"

#include "MantleAvatarContract.h"
#include "MantleCosmeticExport.h"
#include "MantleCosmeticPackage.h"
#include "MantleCosmeticUpload.h"
#include "MantleCosmeticValidation.h"
#include "MantleCreatorSignIn.h"
#include "MantleEditorActions.h"
#include "UObject/UObjectGlobals.h"

namespace MantleBulkUploadWork
{
	bool PrepareDraft(FMantleCosmeticDraft& Draft, TArray<FMantleCosmeticIssue>& OutBlockers)
	{
		return FMantleEditorActions::PrepareCosmeticBuild(Draft, FMantleEditorActions::CosmeticRouteOf(Draft.Source.Get()), OutBlockers);
	}

	bool MakeDraft(const FMantleBulkJob& Job, FMantleCosmeticDraft& OutDraft, FString& OutError)
	{
		bool bKnown = false;
		for (const EMantleCosmeticClass Class : { EMantleCosmeticClass::Hair, EMantleCosmeticClass::Garment, EMantleCosmeticClass::Accessory,
			EMantleCosmeticClass::Avatar, EMantleCosmeticClass::Emote, EMantleCosmeticClass::Overlay })
		{
			if (Job.ClassName == LexToString(Class))
			{
				OutDraft.Class = Class;
				bKnown = true;
			}
		}
		if (!bKnown)
		{
			OutError = FString::Printf(TEXT("\"%s\" is not a kind of item."), *Job.ClassName);
			return false;
		}
		UObject* Source = LoadObject<UObject>(nullptr, *Job.AssetPath);
		if (!Source)
		{
			OutError = FString::Printf(TEXT("%s was not found in this project."), *Job.AssetPath);
			return false;
		}
		OutDraft.Source = Source;
		OutDraft.Slot = Job.Slot;
		OutDraft.Name = Job.Name.IsEmpty() ? Source->GetName() : Job.Name;
		OutDraft.WearOffer = Job.WearOffer;
		OutDraft.PlaceOffer = Job.PlaceOffer;
		OutDraft.TagsText = Job.TagsText;
		OutDraft.bRightsDeclared = Job.bRightsDeclared;
		return true;
	}

	class FCosmeticWork : public IMantleBulkWork
	{
	public:
		virtual bool Start(const FMantleBulkJob& Job, FString& OutError) override
		{
			if (!FMantleCreatorSignIn::EnsureSignedIn(NSLOCTEXT("MantleBulk", "SignIn", "Sign in to upload your items to Mantle.")))
			{
				OutError = TEXT("Sign in to Mantle, then start again.");
				return false;
			}
			FMantleCosmeticDraft Draft;
			if (!MakeDraft(Job, Draft, OutError))
			{
				return false;
			}
			FString ContractError;
			const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&ContractError);
			if (!Contract)
			{
				OutError = ContractError;
				return false;
			}
			// The panel's own preparation: the avatar's publication mode for the route its body was made on, its converted face,
			// and the Outfit fit-source refusal. Without it a body would go up with no mode and no face.
			TArray<FMantleCosmeticIssue> Blockers;
			FMantleCosmeticPackage Package;
			if (MantleBulkUploadWork::PrepareDraft(Draft, Blockers))
			{
				Package = FMantleCosmeticExport::Build(Draft, *Contract);
			}
			else
			{
				Package.Issues = MoveTemp(Blockers);
			}
			if (Package.HasErrors())
			{
				for (const FMantleCosmeticIssue& Issue : Package.Issues)
				{
					if (Issue.Severity == EMantleCosmeticSeverity::Error)
					{
						OutError = Issue.ToString();
						break;
					}
				}
				return false;
			}
			Session = MakeShared<FMantleCosmeticUploadSession>(Package, MakeShared<FMantleApiUploadTransport>(),
				FMantleCosmeticUploadSession::DefaultResumeFile(Job.AssetPath, Job.Slot));
			Session->Start();
			return true;
		}

		virtual void Tick() override
		{
			if (Session.IsValid())
			{
				Session->Tick();
			}
		}

		virtual FMantleBulkWorkStatus GetStatus() const override
		{
			FMantleBulkWorkStatus Status;
			if (!Session.IsValid())
			{
				Status.bFinished = true;
				return Status;
			}
			Status.bFinished = Session->IsFinished();
			Status.bSucceeded = Session->Succeeded();
			Status.ItemId = Session->GetItemId();
			Status.bRateLimited = Session->FailedByRateLimit();
			Status.Message = Status.bFinished && !Status.bSucceeded ? Session->GetFailure() : Session->GetStatusText();
			return Status;
		}

		virtual void Cancel() override
		{
			if (Session.IsValid())
			{
				Session->Cancel();
			}
		}

	private:
		TSharedPtr<FMantleCosmeticUploadSession> Session;
	};

	TSharedRef<IMantleBulkWork> Make()
	{
		return MakeShared<FCosmeticWork>();
	}
}
