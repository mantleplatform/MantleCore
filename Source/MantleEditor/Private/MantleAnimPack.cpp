// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAnimPack.h"

#include "MantleCustomAvatar.h"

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

bool FMantleAnimPack::IsNameValid(const FString& Name)
{
	if (Name.IsEmpty() || Name.Len() > 64)
	{
		return false;
	}
	for (int32 Index = 0; Index < Name.Len(); ++Index)
	{
		const TCHAR Char = Name[Index];
		const bool bLetter = (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('A') && Char <= TEXT('Z'));
		if (!bLetter && (Index == 0 || (!(Char >= TEXT('0') && Char <= TEXT('9')) && Char != TEXT('_'))))
		{
			return false;
		}
	}
	return true;
}

FString FMantleAnimPack::NameFrom(const FString& AssetName)
{
	const FString Name = FMantleCustomAvatar::ExtraNameFor(AssetName);
	if (Name.IsEmpty())
	{
		return TEXT("clip");
	}
	return IsNameValid(Name) ? Name : (TEXT("clip_") + Name).Left(64);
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
		if (!IsNameValid(Name))
		{
			Problems.Add(FString::Printf(TEXT("The clip name '%s' can't be used: start with a letter, then letters, digits or _, at most 64."), *Name));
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

FString FMantleAnimPack::PublishedMessage(const FString& Name, const bool bPublic, const int32 Version, const FString& ItemId)
{
	return FString::Printf(TEXT("'%s' is in your library (%s, version %d). To use it in a place, choose Tools > Mantle > Place settings and add an Avatar Storage entry: a Name, Kind %s, Item %s, Version %d."),
		*Name, bPublic ? TEXT("public") : TEXT("private"), Version, LibraryKind(), *ItemId, Version);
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
