// Copyright Joshua Eger. All Rights Reserved.
#include "MantleBulkUpload.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace MantleBulkUploadPrivate
{
	const TCHAR* StateName(EMantleBulkJobState State)
	{
		switch (State)
		{
		case EMantleBulkJobState::Running: return TEXT("running");
		case EMantleBulkJobState::Done: return TEXT("done");
		case EMantleBulkJobState::Failed: return TEXT("failed");
		default: return TEXT("waiting");
		}
	}

	EMantleBulkJobState StateFromName(const FString& Name)
	{
		// A job that was running when the editor stopped was interrupted: it goes again.
		if (Name == TEXT("done")) return EMantleBulkJobState::Done;
		if (Name == TEXT("failed")) return EMantleBulkJobState::Failed;
		return EMantleBulkJobState::Waiting;
	}
}

FString FMantleBulkJobList::DefaultFile()
{
	return FPaths::ProjectSavedDir() / TEXT("Mantle/BulkUploads/Jobs.json");
}

FString FMantleBulkJobList::ToJson() const
{
	using namespace MantleBulkUploadPrivate;
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FMantleBulkJob& Job : Jobs)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Job.Id);
		Object->SetStringField(TEXT("asset"), Job.AssetPath);
		Object->SetStringField(TEXT("class"), Job.ClassName);
		Object->SetStringField(TEXT("slot"), Job.Slot);
		Object->SetStringField(TEXT("name"), Job.Name);
		Object->SetStringField(TEXT("wearOffer"), Job.WearOffer);
		Object->SetStringField(TEXT("placeOffer"), Job.PlaceOffer);
		Object->SetStringField(TEXT("tags"), Job.TagsText);
		Object->SetBoolField(TEXT("rightsDeclared"), Job.bRightsDeclared);
		Object->SetStringField(TEXT("authoredOn"), Job.AuthoredOn);
		Object->SetStringField(TEXT("state"), StateName(Job.State));
		Object->SetStringField(TEXT("itemId"), Job.ItemId);
		Object->SetStringField(TEXT("message"), Job.Message);
		Object->SetNumberField(TEXT("attempts"), Job.Attempts);
		Values.Add(MakeShared<FJsonValueObject>(Object));
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetArrayField(TEXT("jobs"), Values);
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Root, Writer);
	return Out;
}

bool FMantleBulkJobList::FromJson(const FString& Json, FMantleBulkJobList& OutList, FString& OutError)
{
	using namespace MantleBulkUploadPrivate;
	OutList.Jobs.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("The saved upload list could not be read.");
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Root->TryGetArrayField(TEXT("jobs"), Values))
	{
		OutError = TEXT("The saved upload list has no jobs.");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		const TSharedPtr<FJsonObject> Object = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!Object.IsValid())
		{
			OutError = TEXT("The saved upload list has a job that is not an object.");
			return false;
		}
		FMantleBulkJob Job;
		Job.Id = Object->GetStringField(TEXT("id"));
		Job.AssetPath = Object->GetStringField(TEXT("asset"));
		Job.ClassName = Object->GetStringField(TEXT("class"));
		Job.Slot = Object->GetStringField(TEXT("slot"));
		Job.Name = Object->GetStringField(TEXT("name"));
		Job.WearOffer = Object->GetStringField(TEXT("wearOffer"));
		Job.PlaceOffer = Object->GetStringField(TEXT("placeOffer"));
		Job.TagsText = Object->GetStringField(TEXT("tags"));
		Job.bRightsDeclared = Object->GetBoolField(TEXT("rightsDeclared"));
		Object->TryGetStringField(TEXT("authoredOn"), Job.AuthoredOn);
		Job.State = StateFromName(Object->GetStringField(TEXT("state")));
		Job.ItemId = Object->GetStringField(TEXT("itemId"));
		Job.Message = Object->GetStringField(TEXT("message"));
		Job.Attempts = static_cast<int32>(Object->GetNumberField(TEXT("attempts")));
		if (Job.Id.IsEmpty() || Job.AssetPath.IsEmpty())
		{
			OutError = TEXT("The saved upload list has a job with no id or no asset.");
			return false;
		}
		OutList.Jobs.Add(MoveTemp(Job));
	}
	return true;
}

bool FMantleBulkJobList::Save(const FString& File) const
{
	// Written beside the target and moved over it, so a crash mid-write never leaves half a list.
	const FString Temp = File + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(ToJson(), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}
	return IFileManager::Get().Move(*File, *Temp, true, true);
}

bool FMantleBulkJobList::Load(const FString& File, FMantleBulkJobList& OutList, FString& OutError)
{
	OutList.Jobs.Reset();
	if (!IFileManager::Get().FileExists(*File))
	{
		return true;
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *File))
	{
		OutError = TEXT("The saved upload list could not be opened.");
		return false;
	}
	return FromJson(Text, OutList, OutError);
}

bool FMantleBulkJobList::Add(FMantleBulkJob Job, FString& OutError)
{
	if (Job.AssetPath.IsEmpty() || Job.ClassName.IsEmpty() || Job.Slot.IsEmpty())
	{
		OutError = TEXT("An upload needs an asset, a kind and a slot.");
		return false;
	}
	if (Job.WearOffer.IsEmpty() || Job.PlaceOffer.IsEmpty() || (Job.WearOffer == TEXT("off") && Job.PlaceOffer == TEXT("off")))
	{
		OutError = TEXT("Choose an offer for wearing and for place use, with at least one on.");
		return false;
	}
	if ((Job.WearOffer == TEXT("public") || Job.PlaceOffer == TEXT("public")) && !Job.bRightsDeclared)
	{
		OutError = TEXT("A public offer needs the rights declaration.");
		return false;
	}
	const FString TagsProblem = FMantleCosmeticPackage::TagsError(FMantleCosmeticPackage::ParseTags(Job.TagsText));
	if (!TagsProblem.IsEmpty())
	{
		OutError = TagsProblem;
		return false;
	}
	// The same source and slot waiting twice is one item, not two.
	for (const FMantleBulkJob& Other : Jobs)
	{
		if (Other.AssetPath == Job.AssetPath && Other.Slot == Job.Slot)
		{
			// A finished one counts too: adding a finished folder again would upload every item a second time. Clear finished
			// removes it from the list when a fresh upload is wanted.
			OutError = Other.State == EMantleBulkJobState::Done
				? FString::Printf(TEXT("%s was already uploaded for this slot. Clear finished uploads to upload it again."), *Job.AssetPath)
				: FString::Printf(TEXT("%s is already in the list for this slot."), *Job.AssetPath);
			return false;
		}
	}
	Job.Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Job.State = EMantleBulkJobState::Waiting;
	Job.ItemId.Reset();
	Job.Message.Reset();
	Job.Attempts = 0;
	Jobs.Add(MoveTemp(Job));
	return true;
}

int32 FMantleBulkJobList::NextWaiting() const
{
	return Jobs.IndexOfByPredicate([](const FMantleBulkJob& Job) { return Job.State == EMantleBulkJobState::Waiting; });
}

int32 FMantleBulkJobList::Count(EMantleBulkJobState State) const
{
	int32 Total = 0;
	for (const FMantleBulkJob& Job : Jobs)
	{
		Total += Job.State == State ? 1 : 0;
	}
	return Total;
}

int32 FMantleBulkJobList::RetryFailed()
{
	int32 Total = 0;
	for (FMantleBulkJob& Job : Jobs)
	{
		if (Job.State == EMantleBulkJobState::Failed)
		{
			Job.State = EMantleBulkJobState::Waiting;
			Job.Message.Reset();
			++Total;
		}
	}
	return Total;
}

int32 FMantleBulkJobList::ClearDone()
{
	return Jobs.RemoveAll([](const FMantleBulkJob& Job) { return Job.State == EMantleBulkJobState::Done; });
}

FString FMantleBulkJobList::Summary() const
{
	if (Jobs.IsEmpty())
	{
		return TEXT("Nothing is queued.");
	}
	FString Text = FString::Printf(TEXT("%d of %d done"), Count(EMantleBulkJobState::Done), Jobs.Num());
	if (const int32 Failed = Count(EMantleBulkJobState::Failed))
	{
		Text += FString::Printf(TEXT(", %d failed"), Failed);
	}
	if (const int32 Waiting = Count(EMantleBulkJobState::Waiting) + Count(EMantleBulkJobState::Running))
	{
		Text += FString::Printf(TEXT(", %d waiting"), Waiting);
	}
	return Text;
}

FMantleBulkRunner::FMantleBulkRunner(FString InFile, TFunction<TSharedRef<IMantleBulkWork>()> InMakeWork, TFunction<double()> InClock)
	: File(MoveTemp(InFile))
	, MakeWork(MoveTemp(InMakeWork))
	, Clock(InClock ? MoveTemp(InClock) : TFunction<double()>([] { return FPlatformTime::Seconds(); }))
{
}

bool FMantleBulkRunner::LoadSaved(FString& OutError)
{
	return FMantleBulkJobList::Load(File, List, OutError);
}

void FMantleBulkRunner::Persist()
{
	if (!File.IsEmpty())
	{
		List.Save(File);
	}
}

bool FMantleBulkRunner::Add(FMantleBulkJob Job, FString& OutError)
{
	if (!List.Add(MoveTemp(Job), OutError))
	{
		return false;
	}
	Persist();
	return true;
}

void FMantleBulkRunner::Start()
{
	bRunning = true;
}

void FMantleBulkRunner::Stop()
{
	bRunning = false;
	if (Work.IsValid())
	{
		Work->Cancel();
		Work.Reset();
	}
	if (List.Jobs.IsValidIndex(CurrentIndex) && List.Jobs[CurrentIndex].State == EMantleBulkJobState::Running)
	{
		List.Jobs[CurrentIndex].State = EMantleBulkJobState::Waiting;
		List.Jobs[CurrentIndex].Message = TEXT("Stopped. It continues when you start again.");
	}
	CurrentIndex = INDEX_NONE;
	Persist();
}

void FMantleBulkRunner::RetryFailed()
{
	List.RetryFailed();
	Persist();
}

void FMantleBulkRunner::RetryOne(int32 Index)
{
	if (List.Jobs.IsValidIndex(Index) && List.Jobs[Index].State == EMantleBulkJobState::Failed)
	{
		List.Jobs[Index].State = EMantleBulkJobState::Waiting;
		List.Jobs[Index].Message.Reset();
		Persist();
	}
}

bool FMantleBulkRunner::SetAuthoredOn(int32 Index, const FString& AssetPath)
{
	if (!List.Jobs.IsValidIndex(Index) || (List.Jobs[Index].State != EMantleBulkJobState::Failed && List.Jobs[Index].State != EMantleBulkJobState::Waiting))
	{
		return false;
	}
	List.Jobs[Index].AuthoredOn = AssetPath;
	Persist();
	return true;
}

void FMantleBulkRunner::ClearDone()
{
	if (!Work.IsValid())
	{
		List.ClearDone();
		CurrentIndex = INDEX_NONE;
		Persist();
	}
}

void FMantleBulkRunner::StartNext()
{
	const int32 Next = List.NextWaiting();
	if (Next == INDEX_NONE)
	{
		bRunning = false;
		return;
	}
	FMantleBulkJob& Job = List.Jobs[Next];
	const TSharedRef<IMantleBulkWork> NewWork = MakeWork();
	FString Error;
	++Job.Attempts;
	if (!NewWork->Start(Job, Error))
	{
		Job.State = EMantleBulkJobState::Failed;
		Job.Message = Error.IsEmpty() ? FString(TEXT("It could not start.")) : Error;
		Persist();
		return;
	}
	Job.State = EMantleBulkJobState::Running;
	Job.Message = TEXT("Uploading");
	CurrentIndex = Next;
	Work = NewWork;
	Persist();
}

void FMantleBulkRunner::Tick()
{
	if (!bRunning)
	{
		return;
	}
	const double Now = Clock();
	if (!Work.IsValid())
	{
		if (Now < NotBefore)
		{
			// Waiting out Mantle's hourly limit: say how long, so a creator sees a wait, not a stall.
			if (List.Jobs.IsValidIndex(CurrentIndex))
			{
				List.Jobs[CurrentIndex].Message = FString::Printf(TEXT("Mantle's hourly upload limit is reached. Continuing in %d minutes."),
					FMath::CeilToInt((NotBefore - Now) / 60.0));
			}
			return;
		}
		StartNext();
		return;
	}
	Work->Tick();
	const FMantleBulkWorkStatus Status = Work->GetStatus();
	FMantleBulkJob& Job = List.Jobs[CurrentIndex];
	if (!Status.bFinished)
	{
		if (!Status.Message.IsEmpty())
		{
			Job.Message = Status.Message;
		}
		return;
	}
	Work.Reset();
	if (Status.bSucceeded)
	{
		Job.State = EMantleBulkJobState::Done;
		Job.ItemId = Status.ItemId;
		Job.Message = TEXT("Uploaded");
		CurrentIndex = INDEX_NONE;
	}
	else if (Status.bRateLimited)
	{
		// Not a failure: the same job goes again once the limit has had time to clear. CurrentIndex stays,
		// so the wait shows on this job.
		Job.State = EMantleBulkJobState::Waiting;
		--Job.Attempts;
		NotBefore = Now + RateLimitWait;
		Job.Message = FString::Printf(TEXT("Mantle's hourly upload limit is reached. Continuing in %d minutes."), FMath::CeilToInt(RateLimitWait / 60.0f));
	}
	else
	{
		Job.State = EMantleBulkJobState::Failed;
		Job.Message = Status.Message.IsEmpty() ? FString(TEXT("Mantle did not take it.")) : Status.Message;
		CurrentIndex = INDEX_NONE;
	}
	Persist();
}
