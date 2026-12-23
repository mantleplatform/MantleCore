// Copyright Joshua Eger. All Rights Reserved.
#include "MantleMyStorage.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleMyStoragePrivate
{
	TSharedPtr<FJsonObject> ParseStorageObject(const FString& Body)
	{
		TSharedPtr<FJsonObject> Root;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Root) ? Root : nullptr;
	}

	void ReadUses(const FJsonObject& From, TArray<FMantleStoredFileUse>& OutUses, int32& OutCount)
	{
		const TArray<TSharedPtr<FJsonValue>>* Uses = nullptr;
		if (From.TryGetArrayField(TEXT("usedBy"), Uses))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Uses)
			{
				const TSharedPtr<FJsonObject>* Object = nullptr;
				if (Value.IsValid() && Value->TryGetObject(Object))
				{
					FMantleStoredFileUse& Use = OutUses.AddDefaulted_GetRef();
					(*Object)->TryGetStringField(TEXT("type"), Use.Type);
					(*Object)->TryGetStringField(TEXT("id"), Use.Id);
					(*Object)->TryGetStringField(TEXT("name"), Use.Name);
					(*Object)->TryGetStringField(TEXT("version"), Use.Version);
					(*Object)->TryGetStringField(TEXT("via"), Use.Via);
				}
			}
		}
		From.TryGetNumberField(TEXT("usedByCount"), OutCount);
		OutCount = FMath::Max(OutCount, OutUses.Num());
	}

	FString UseText(const FMantleStoredFileUse& Use)
	{
		auto Named = [&Use](const TCHAR* Unnamed) { return Use.Name.IsEmpty() ? FString(Unnamed) : Use.Name; };
		FString Text;
		if (Use.Type == TEXT("place"))
		{
			Text = Named(TEXT("a place"));
		}
		else if (Use.Type == TEXT("library_item"))
		{
			Text = Named(TEXT("a library item"));
		}
		else if (Use.Type == TEXT("avatar_item"))
		{
			Text = Named(TEXT("an avatar item"));
		}
		else if (Use.Type == TEXT("profile"))
		{
			return TEXT("your profile picture");
		}
		else
		{
			Text = Named(TEXT("another file"));
		}
		if (Use.Via == TEXT("picture"))
		{
			Text = TEXT("the picture of ") + Text;
		}
		else if (Use.Via == TEXT("script"))
		{
			Text = TEXT("a script in ") + Text;
		}
		if (Use.Version == TEXT("draft"))
		{
			Text += TEXT(" (draft)");
		}
		else if (!Use.Version.IsEmpty())
		{
			Text += FString::Printf(TEXT(" (%s version)"), *Use.Version);
		}
		return Text;
	}
}

FString FMantleMyStorage::MakeListPath(const bool bUnusedOnly, const FString& After)
{
	FString Path = FString::Printf(TEXT("/assets/storage?show=%s&limit=%d"), bUnusedOnly ? TEXT("unused") : TEXT("all"), PageSize);
	if (!After.IsEmpty())
	{
		Path += TEXT("&after=") + FGenericPlatformHttp::UrlEncode(After);
	}
	return Path;
}

bool FMantleMyStorage::ParsePage(const FString& Body, FMantleStoragePage& Out)
{
	Out = FMantleStoragePage();
	const TSharedPtr<FJsonObject> Root = MantleMyStoragePrivate::ParseStorageObject(Body);
	const TArray<TSharedPtr<FJsonValue>>* Assets = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("assets"), Assets) || !Root->TryGetNumberField(TEXT("usedBytes"), Out.UsedBytes))
	{
		return false;
	}
	Root->TryGetNumberField(TEXT("limitBytes"), Out.LimitBytes);
	Root->TryGetNumberField(TEXT("totalCount"), Out.TotalCount);
	Root->TryGetNumberField(TEXT("unusedBytes"), Out.UnusedBytes);
	Root->TryGetNumberField(TEXT("unusedCount"), Out.UnusedCount);
	Root->TryGetBoolField(TEXT("processing"), Out.bProcessing);
	Root->TryGetStringField(TEXT("next"), Out.Next);
	for (const TSharedPtr<FJsonValue>& Value : *Assets)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FMantleStoredFile File;
		if (!Value.IsValid() || !Value->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("id"), File.Id) || File.Id.IsEmpty())
		{
			continue;
		}
		(*Object)->TryGetStringField(TEXT("name"), File.Name);
		(*Object)->TryGetStringField(TEXT("kind"), File.Kind);
		(*Object)->TryGetNumberField(TEXT("bytes"), File.Bytes);
		FString Uploaded;
		if (!(*Object)->TryGetStringField(TEXT("uploadedAt"), Uploaded) || !FDateTime::ParseIso8601(*Uploaded, File.UploadedAt))
		{
			File.UploadedAt = FDateTime(0);
		}
		(*Object)->TryGetBoolField(TEXT("inUse"), File.bInUse);
		(*Object)->TryGetBoolField(TEXT("canFree"), File.bCanFree);
		(*Object)->TryGetStringField(TEXT("reason"), File.Reason);
		MantleMyStoragePrivate::ReadUses(**Object, File.UsedBy, File.UsedByCount);
		(*Object)->TryGetNumberField(TEXT("alsoFrees"), File.AlsoFrees);
		(*Object)->TryGetNumberField(TEXT("alsoFreesBytes"), File.AlsoFreesBytes);
		Out.Files.Add(MoveTemp(File));
	}
	return true;
}

TArray<FString> FMantleMyStorage::MakeFreeBodies(const TArray<FString>& Ids)
{
	TArray<FString> Bodies;
	for (int32 First = 0; First < Ids.Num(); First += MaxFreeIds)
	{
		FString& Body = Bodies.AddDefaulted_GetRef();
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Body);
		Writer->WriteObjectStart();
		Writer->WriteArrayStart(TEXT("ids"));
		for (int32 Index = First; Index < FMath::Min(First + MaxFreeIds, Ids.Num()); ++Index)
		{
			Writer->WriteValue(Ids[Index]);
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
		Writer->Close();
	}
	return Bodies;
}

bool FMantleMyStorage::ParseFreeAnswer(const FString& Body, FMantleStorageFreeAnswer& Out)
{
	Out = FMantleStorageFreeAnswer();
	const TSharedPtr<FJsonObject> Root = MantleMyStoragePrivate::ParseStorageObject(Body);
	const TArray<TSharedPtr<FJsonValue>>* Results = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("results"), Results))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Results)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Value.IsValid() && Value->TryGetObject(Object))
		{
			FMantleStorageFreeResult& Result = Out.Results.AddDefaulted_GetRef();
			(*Object)->TryGetStringField(TEXT("id"), Result.Id);
			(*Object)->TryGetBoolField(TEXT("freed"), Result.bFreed);
			(*Object)->TryGetStringField(TEXT("reason"), Result.Reason);
			MantleMyStoragePrivate::ReadUses(**Object, Result.UsedBy, Result.UsedByCount);
		}
	}
	Root->TryGetNumberField(TEXT("freedCount"), Out.FreedCount);
	Root->TryGetNumberField(TEXT("freedBytes"), Out.FreedBytes);
	return true;
}

FString FMantleMyStorage::SizeText(const int64 Bytes)
{
	const double Size = static_cast<double>(FMath::Max<int64>(Bytes, 0));
	constexpr double KB = 1024.0;
	constexpr double MB = KB * 1024.0;
	constexpr double GB = MB * 1024.0;
	if (Size >= GB)
	{
		return FString::Printf(TEXT("%.1f GB"), Size / GB);
	}
	if (Size >= MB)
	{
		return FString::Printf(TEXT("%.1f MB"), Size / MB);
	}
	return FString::Printf(TEXT("%d KB"), static_cast<int32>(FMath::CeilToDouble(Size / KB)));
}

FString FMantleMyStorage::FilesText(const int32 Count)
{
	return Count == 1 ? FString(TEXT("1 file")) : FString::Printf(TEXT("%s files"), *FString::FormatAsNumber(Count));
}

FString FMantleMyStorage::KindText(const FString& Kind)
{
	if (Kind.IsEmpty())
	{
		return TEXT("File");
	}
	FString Text = Kind.Replace(TEXT("_"), TEXT(" "));
	Text[0] = FChar::ToUpper(Text[0]);
	return Text;
}

FString FMantleMyStorage::DateText(const FDateTime& Date)
{
	return Date.GetTicks() > 0 ? FText::AsDate(Date, EDateTimeStyle::Medium).ToString() : FString();
}

FString FMantleMyStorage::NameText(const FMantleStoredFile& File)
{
	if (!File.Name.IsEmpty())
	{
		return File.Name;
	}
	const FString Date = DateText(File.UploadedAt);
	return Date.IsEmpty() ? KindText(File.Kind) : FString::Printf(TEXT("%s from %s"), *KindText(File.Kind), *Date);
}

FString FMantleMyStorage::UsedByText(const TArray<FMantleStoredFileUse>& UsedBy, const int32 UsedByCount)
{
	if (UsedBy.IsEmpty())
	{
		return FString();
	}
	const FString First = MantleMyStoragePrivate::UseText(UsedBy[0]);
	const int32 More = FMath::Max(UsedByCount, UsedBy.Num()) - 1;
	return More > 0 ? FString::Printf(TEXT("%s and %d more"), *First, More) : First;
}

FString FMantleMyStorage::KeptText(const FString& Reason, const TArray<FMantleStoredFileUse>& UsedBy, const int32 UsedByCount)
{
	if (Reason == TEXT("in_use"))
	{
		const FString Uses = UsedByText(UsedBy, UsedByCount);
		return Uses.IsEmpty() ? FString(TEXT("Kept: in use.")) : FString::Printf(TEXT("Kept: used by %s."), *Uses);
	}
	if (Reason == TEXT("recent"))
	{
		return TEXT("Kept: uploaded in the last 7 days.");
	}
	if (Reason == TEXT("in_review"))
	{
		return TEXT("Kept: under review by Mantle.");
	}
	if (Reason == TEXT("not_yours"))
	{
		return TEXT("Already removed.");
	}
	return TEXT("Kept: it can't be removed right now.");
}

FString FMantleMyStorage::AlsoFreesText(const FMantleStoredFile& File)
{
	return File.AlsoFrees > 0
		? FString::Printf(TEXT("Also removes %s made from it (%s)"), *FilesText(File.AlsoFrees), *SizeText(File.AlsoFreesBytes)) : FString();
}

FString FMantleMyStorage::UsedText(const FMantleStoragePage& Page)
{
	return Page.LimitBytes > 0
		? FString::Printf(TEXT("%s of %s used"), *SizeText(Page.UsedBytes), *SizeText(Page.LimitBytes))
		: FString::Printf(TEXT("%s used"), *SizeText(Page.UsedBytes));
}

FString FMantleMyStorage::CanRemoveText(const FMantleStoragePage& Page)
{
	return Page.UnusedCount > 0
		? FString::Printf(TEXT("%s (%s) can be removed."), *FilesText(Page.UnusedCount), *SizeText(Page.UnusedBytes))
		: FString(TEXT("There is nothing to remove."));
}

FString FMantleMyStorage::ConfirmTitle(const int32 Count, const int64 Bytes)
{
	return FString::Printf(TEXT("Remove %s (%s)?"), *FilesText(Count), *SizeText(Bytes));
}

FString FMantleMyStorage::ConfirmBody(const bool bAlsoFrees)
{
	FString Text = TEXT("This can't be undone. To use them again, you will have to upload them from your project.");
	if (bAlsoFrees)
	{
		Text += TEXT(" Files made from them will be removed too.");
	}
	return Text;
}

FString FMantleMyStorage::DoneText(const FMantleStorageFreeAnswer& Answer, const TMap<FString, FString>& Names)
{
	constexpr int32 MaxKeptShown = 10;
	FString Text = FString::Printf(TEXT("Removed %s. Freed %s."), *FilesText(Answer.FreedCount), *SizeText(Answer.FreedBytes));
	TArray<FString> Kept;
	for (const FMantleStorageFreeResult& Result : Answer.Results)
	{
		// One that went along with an earlier file is gone, not kept.
		if (!Result.bFreed && Result.Reason != TEXT("not_yours"))
		{
			const FString* Name = Names.Find(Result.Id);
			Kept.Add(FString::Printf(TEXT("%s: %s"), Name ? **Name : TEXT("A file"), *KeptText(Result.Reason, Result.UsedBy, Result.UsedByCount)));
		}
	}
	if (Kept.Num() > 0)
	{
		Text += FString::Printf(TEXT("\n%s %s kept."), *FilesText(Kept.Num()), Kept.Num() == 1 ? TEXT("was") : TEXT("were"));
		for (int32 Index = 0; Index < FMath::Min(Kept.Num(), MaxKeptShown); ++Index)
		{
			Text += TEXT("\n") + Kept[Index];
		}
		if (Kept.Num() > MaxKeptShown)
		{
			Text += FString::Printf(TEXT("\nand %d more"), Kept.Num() - MaxKeptShown);
		}
	}
	return Text;
}
