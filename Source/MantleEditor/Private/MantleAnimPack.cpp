// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAnimPack.h"

#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

bool FMantleAnimPack::ConvertClip(UAnimSequence* Sequence, USkeletalMesh* OwnMesh, FMantleCreatorClip& Out, FString& OutSkeleton, FString& OutError)
{
	OutSkeleton.Reset();
	if (!Sequence)
	{
		OutError = TEXT("No animation was given.");
		return false;
	}
	if (OwnMesh)
	{
		if (!FMantleCreatorClips::ConvertOnOwnMesh(Sequence, OwnMesh, Out, OutError))
		{
			return false;
		}
		OutSkeleton = Out.SkeletonHash;
		return true;
	}
	if (!FMantleCreatorClips::ConvertToUefn(Sequence, Out, OutError))
	{
		return false;
	}
	OutSkeleton = TEXT("uefn");
	return true;
}

TArray<FString> FMantleAnimPack::CheckPack(const TConstArrayView<FString> Names)
{
	TArray<FString> Problems;
	if (Names.IsEmpty())
	{
		Problems.Add(TEXT("The pack has no clips."));
		return Problems;
	}
	if (Names.Num() > MaxClips)
	{
		Problems.Add(FString::Printf(TEXT("The pack has %d clips; a pack may have at most %d."), Names.Num(), MaxClips));
	}
	TSet<FString> Seen;
	for (const FString& Name : Names)
	{
		if (Name.IsEmpty())
		{
			Problems.Add(TEXT("A clip in the pack has no name."));
			continue;
		}
		bool bAlready = false;
		Seen.Add(Name.ToLower(), &bAlready);
		if (bAlready)
		{
			Problems.Add(FString::Printf(TEXT("Two clips in the pack are named '%s'."), *Name));
		}
	}
	return Problems;
}

FString FMantleAnimPack::WriteDocument(const TConstArrayView<FEntry> Entries)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("format"), FString(DocumentFormat()));
	Writer->WriteArrayStart(TEXT("clips"));
	for (const FEntry& Entry : Entries)
	{
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("name"), Entry.Name);
		Writer->WriteValue(TEXT("asset"), Entry.AssetId);
		Writer->WriteValue(TEXT("skeleton"), Entry.Skeleton);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Text;
}
