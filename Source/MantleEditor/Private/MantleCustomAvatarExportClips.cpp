// Copyright Joshua Eger. All Rights Reserved.
#include "MantleAvatarContract.h"
#include "MantleCustomAvatar.h"
#include "MantleRuntime.h"

#include "Animation/AnimSequence.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// #326 (step 7): Mantle.CustomAvatar.ExportClips writes the clips of a set to a folder instead of uploading them, so a clip set made
// for a skeleton Mantle already has (a MetaHuman, the UE5, UE4 and UEFN mannequins) can be made once and shipped with the game.

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleExportClipsPrivate
{
	struct FExportClip
	{
		FName Slot;
		FString ExtraName;
		FString Asset;
		TArray<TPair<FString, float>> Markers;
	};

	UAnimSequence* LoadSequence(const FString& InPath)
	{
		FString Path = InPath;
		if (!FPackageName::GetShortName(Path).Contains(TEXT(".")))
		{
			Path += TEXT(".") + FPackageName::GetShortName(Path);
		}
		return LoadObject<UAnimSequence>(nullptr, *Path);
	}

	bool ReadClip(const TSharedPtr<FJsonValue>& Value, FExportClip& Out, FString& OutError)
	{
		if (Value->Type == EJson::String)
		{
			Out.Asset = Value->AsString();
			return true;
		}
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("asset"), Out.Asset))
		{
			OutError = TEXT("each clip is an animation path or an object with \"asset\" and optional \"markers\"");
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Markers = nullptr;
		if ((*Object)->TryGetArrayField(TEXT("markers"), Markers))
		{
			for (const TSharedPtr<FJsonValue>& Marker : *Markers)
			{
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				FString Name;
				double Time = 0.0;
				if (!Marker->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("name"), Name) || !(*Entry)->TryGetNumberField(TEXT("time"), Time))
				{
					OutError = FString::Printf(TEXT("a marker of %s needs a \"time\" (seconds) and a \"name\""), *Out.Asset);
					return false;
				}
				Out.Markers.Add(TPair<FString, float>(Name, static_cast<float>(Time)));
			}
		}
		return true;
	}

	TSharedRef<FJsonObject> Object() { return MakeShared<FJsonObject>(); }

	bool Save(const FString& Path, const TSharedRef<FJsonObject>& Json)
	{
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		FJsonSerializer::Serialize(Json, Writer);
		return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
}

namespace
{
	FAutoConsoleCommand GMantleCustomAvatarExportClipsCommand(
		TEXT("Mantle.CustomAvatar.ExportClips"),
		TEXT("Mantle.CustomAvatar.ExportClips <TargetSkeletalMesh> <SlotFile.json> <OutDir> [exit] -- converts the SlotFile's animations onto the target mesh as Custom avatar clips ")
		TEXT("(same steps as a publish) and writes <OutDir>/<slot>_<n>.man1, clipset.json (mantle.npcclipset/1) and clips-info.json. SlotFile: ")
		TEXT("{\"skeleton\":\"name\",\"upperBodyBone\":\"bone\",\"clips\":{\"idle\":\"/Game/A\",\"attack\":[\"/Game/B\",{\"asset\":\"/Game/C\",\"markers\":[{\"time\":0.33,\"name\":\"impact\"}]}],\"extra:wave\":\"/Game/D\"}}. ")
		TEXT("Logs MANTLE_EXPORT_CLIPS_DONE <count> or MANTLE_EXPORT_CLIPS_FAILED <why>."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& AllArgs)
		{
			using namespace MantleExportClipsPrivate;
			auto Fail = [](const FString& Why) { UE_LOG(LogMantle, Error, TEXT("MANTLE_EXPORT_CLIPS_FAILED %s"), *Why); };
			TArray<FString> Args;
			bool bExit = false;
			for (const FString& Arg : AllArgs)
			{
				if (Arg == TEXT("exit"))
				{
					bExit = true;
				}
				else
				{
					Args.Add(Arg);
				}
			}
			struct FQuit
			{
				bool bExit;
				~FQuit()
				{
					if (bExit)
					{
						FPlatformMisc::RequestExit(false);
					}
				}
			} Quit{ bExit };
			if (Args.Num() < 3)
			{
				Fail(TEXT("usage: Mantle.CustomAvatar.ExportClips <TargetSkeletalMesh> <SlotFile.json> <OutDir> [exit]"));
				return;
			}
			if (IAssetRegistry* Registry = IAssetRegistry::Get())
			{
				Registry->WaitForCompletion();
			}
			FString TargetPath = Args[0];
			if (!FPackageName::GetShortName(TargetPath).Contains(TEXT(".")))
			{
				TargetPath += TEXT(".") + FPackageName::GetShortName(TargetPath);
			}
			USkeletalMesh* Target = LoadObject<USkeletalMesh>(nullptr, *TargetPath);
			const FMantleAvatarContract* Contract = FMantleAvatarContract::Get();
			if (!Target || !Contract)
			{
				Fail(!Target ? FString::Printf(TEXT("%s did not load"), *TargetPath) : FString(TEXT("Mantle's limits could not be read")));
				return;
			}
			FString Text;
			TSharedPtr<FJsonObject> File;
			if (!FFileHelper::LoadFileToString(Text, *Args[1]) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), File) || !File.IsValid())
			{
				Fail(FString::Printf(TEXT("%s could not be read as JSON"), *Args[1]));
				return;
			}
			const TSharedPtr<FJsonObject>* ClipsObject = nullptr;
			if (!File->TryGetObjectField(TEXT("clips"), ClipsObject))
			{
				Fail(TEXT("the SlotFile has no \"clips\" object"));
				return;
			}

			// The clips, in slot-table order (idle first, so the standing height jumps return to comes from it), then the extras.
			TArray<FExportClip> Clips;
			for (const FMantleCustomSlot& Slot : FMantleCustomAvatar::Slots())
			{
				const FString SlotName = Slot.Name.ToString();
				const TSharedPtr<FJsonValue> Value = (*ClipsObject)->TryGetField(SlotName);
				if (!Value.IsValid())
				{
					continue;
				}
				TArray<TSharedPtr<FJsonValue>> List;
				if (Value->Type == EJson::Array)
				{
					List = Value->AsArray();
				}
				else
				{
					List.Add(Value);
				}
				if (List.Num() > Slot.MaxClips)
				{
					Fail(FString::Printf(TEXT("slot %s holds at most %d clips, the SlotFile gives %d"), *Slot.Name.ToString(), Slot.MaxClips, List.Num()));
					return;
				}
				for (const TSharedPtr<FJsonValue>& Item : List)
				{
					FExportClip& Clip = Clips.AddDefaulted_GetRef();
					Clip.Slot = Slot.Name;
					FString Why;
					if (!ReadClip(Item, Clip, Why))
					{
						Fail(FString::Printf(TEXT("slot %s: %s"), *Slot.Name.ToString(), *Why));
						return;
					}
				}
			}
			for (const auto& Entry : (*ClipsObject)->Values)
			{
				const FString EntryKey = *Entry.Key;
				if (!EntryKey.StartsWith(TEXT("extra:")))
				{
					if (!FMantleCustomAvatar::FindSlot(FName(*EntryKey)))
					{
						Fail(FString::Printf(TEXT("%s is not a slot name (use extra:<name> for an extra)"), *EntryKey));
						return;
					}
					continue;
				}
				FExportClip& Clip = Clips.AddDefaulted_GetRef();
				Clip.ExtraName = EntryKey.Mid(6);
				if (!FMantleCustomAvatar::IsExtraNameValid(Clip.ExtraName))
				{
					Fail(FString::Printf(TEXT("the extra name %s is not allowed (lowercase letters, digits and _, 1 to 32 long)"), *Clip.ExtraName));
					return;
				}
				FString Why;
				if (!ReadClip(Entry.Value, Clip, Why))
				{
					Fail(FString::Printf(TEXT("extra %s: %s"), *Clip.ExtraName, *Why));
					return;
				}
			}
			if (Clips.IsEmpty())
			{
				Fail(TEXT("the SlotFile names no clips"));
				return;
			}

			FMantleCustomAvatar::FLimits Limits = FMantleCustomAvatar::FLimits::FromContract(*Contract);
			FName HeightBoneName;
			FVector Up = FVector::UpVector;
			FMantleCustomAvatar::HeightBoneOf(*Target, HeightBoneName, Up);

			// The same fitting as a publish: every clip, and when the set is over its total, again at lower frame rates before it is refused.
			const double SourceCap = Limits.MaxClipFrameRate;
			TArray<FMantleCustomAvatar::FClipResult> Results;
			int64 Total = 0;
			bool bFitted = false;
			for (const double Cap : { SourceCap, 30.0, 20.0, 15.0 })
			{
				if (Cap > SourceCap + 0.01)
				{
					continue;
				}
				Limits.MaxClipFrameRate = Cap;
				Results.Reset();
				Total = 0;
				TOptional<double> Standing;
				bool bFirstIdle = true;
				for (const FExportClip& Clip : Clips)
				{
					UAnimSequence* Sequence = LoadSequence(Clip.Asset);
					if (!Sequence)
					{
						Fail(FString::Printf(TEXT("%s did not load as an animation"), *Clip.Asset));
						return;
					}
					FMantleCustomAvatar::FClipRequest Request;
					Request.Sequence = Sequence;
					Request.Mesh = Target;
					Request.Slot = Clip.ExtraName.IsEmpty() ? Clip.Slot : FName(NAME_None);
					Request.Scale = 1.0;
					Request.FeetZ = 0.0;
					Request.StandingUpCm = Standing;
					Request.ExtraMarkers = Clip.Markers;
					FMantleCustomAvatar::FClipResult Result;
					FString Error;
					if (!FMantleCustomAvatar::ConvertClip(Request, Limits, Result, Error))
					{
						Fail(FString::Printf(TEXT("%s: %s"), *Clip.Asset, *Error));
						return;
					}
					if (Clip.Slot == TEXT("idle") && bFirstIdle)
					{
						bFirstIdle = false;
						Standing = FMantleCustomAvatar::MeanUpCm(Result.Clip, HeightBoneName, Up);
					}
					Total += Result.Bytes.Num();
					Results.Add(MoveTemp(Result));
				}
				if (Total <= Limits.MaxTotalBytes)
				{
					bFitted = true;
					break;
				}
			}
			if (!bFitted)
			{
				Fail(FString::Printf(TEXT("the clips come to %.1f MB even at 15 frames per second; the limit is %.0f MB"), Total / 1048576.0, Limits.MaxTotalBytes / 1048576.0));
				return;
			}

			const FString OutDir = Args[2];
			IFileManager::Get().MakeDirectory(*OutDir, true);
			TSharedRef<FJsonObject> Set = Object();
			Set->SetStringField(TEXT("format"), TEXT("mantle.npcclipset/1"));
			FString SkeletonName;
			if (File->TryGetStringField(TEXT("skeleton"), SkeletonName) && !SkeletonName.IsEmpty())
			{
				Set->SetStringField(TEXT("skeleton"), SkeletonName);
			}
			FString UpperBodyBone;
			if (File->TryGetStringField(TEXT("upperBodyBone"), UpperBodyBone) && !UpperBodyBone.IsEmpty())
			{
				Set->SetStringField(TEXT("upperBodyBone"), UpperBodyBone);
			}
			TSharedRef<FJsonObject> SlotFiles = Object();
			TSharedRef<FJsonObject> ExtraFiles = Object();
			TSharedRef<FJsonObject> Speeds = Object();
			TArray<TSharedPtr<FJsonValue>> Info;
			TMap<FName, int32> PerSlot;
			for (int32 Index = 0; Index < Clips.Num(); ++Index)
			{
				const FExportClip& Clip = Clips[Index];
				const FMantleCustomAvatar::FClipResult& Result = Results[Index];
				const FString Base = Clip.ExtraName.IsEmpty() ? Clip.Slot.ToString() : TEXT("extra_") + Clip.ExtraName;
				const int32 Number = ++PerSlot.FindOrAdd(FName(*Base));
				const FString FileName = FString::Printf(TEXT("%s_%d.man1"), *Base, Number);
				if (!FFileHelper::SaveArrayToFile(Result.Bytes, *(OutDir / FileName)))
				{
					Fail(FString::Printf(TEXT("%s could not be written"), *(OutDir / FileName)));
					return;
				}
				if (Clip.ExtraName.IsEmpty())
				{
					TArray<TSharedPtr<FJsonValue>> List = SlotFiles->HasField(Clip.Slot.ToString()) ? SlotFiles->GetArrayField(Clip.Slot.ToString()) : TArray<TSharedPtr<FJsonValue>>();
					List.Add(MakeShared<FJsonValueString>(FileName));
					SlotFiles->SetArrayField(Clip.Slot.ToString(), List);
					const FMantleCustomSlot* Slot = FMantleCustomAvatar::FindSlot(Clip.Slot);
					if (Slot && Slot->bLocomotion && Result.SpeedCmS.IsSet() && !Speeds->HasField(Clip.Slot.ToString()))
					{
						Speeds->SetNumberField(Clip.Slot.ToString(), FMath::RoundToDouble(Result.SpeedCmS.GetValue() * 10.0) / 10.0);
					}
				}
				else
				{
					ExtraFiles->SetStringField(Clip.ExtraName, FileName);
				}
				TSharedRef<FJsonObject> Row = Object();
				Row->SetStringField(TEXT("file"), FileName);
				Row->SetStringField(TEXT("slot"), Clip.ExtraName.IsEmpty() ? Clip.Slot.ToString() : TEXT("extra:") + Clip.ExtraName);
				Row->SetStringField(TEXT("asset"), Clip.Asset);
				Row->SetNumberField(TEXT("frames"), Result.Clip.FrameCount);
				Row->SetNumberField(TEXT("fps"), Result.FrameRate);
				Row->SetNumberField(TEXT("bytes"), Result.Bytes.Num());
				const FMantleCustomSlot* Slot = Clip.ExtraName.IsEmpty() ? FMantleCustomAvatar::FindSlot(Clip.Slot) : nullptr;
				Row->SetBoolField(TEXT("loop"), Slot && Slot->bLoops);
				Row->SetNumberField(TEXT("events"), Result.Clip.Events.Num());
				if (Result.SpeedCmS.IsSet())
				{
					Row->SetNumberField(TEXT("speedCmPerSec"), Result.SpeedCmS.GetValue());
				}
				TArray<TSharedPtr<FJsonValue>> Notes;
				for (const FString& Note : Result.Notes)
				{
					Notes.Add(MakeShared<FJsonValueString>(Note));
				}
				Row->SetArrayField(TEXT("notes"), Notes);
				Info.Add(MakeShared<FJsonValueObject>(Row));
				UE_LOG(LogMantle, Log, TEXT("MANTLE_EXPORT_CLIPS %s -> %s (%d bytes, %d frames at %g fps)"), *Clip.Asset, *FileName, Result.Bytes.Num(), Result.Clip.FrameCount, Result.FrameRate);
			}
			Set->SetObjectField(TEXT("clips"), SlotFiles);
			if (ExtraFiles->Values.Num() > 0)
			{
				Set->SetObjectField(TEXT("extras"), ExtraFiles);
			}
			Set->SetObjectField(TEXT("speeds"), Speeds);
			TSharedRef<FJsonObject> InfoFile = Object();
			InfoFile->SetStringField(TEXT("target"), Target->GetPathName());
			InfoFile->SetNumberField(TEXT("totalBytes"), static_cast<double>(Total));
			InfoFile->SetArrayField(TEXT("clips"), Info);
			if (!Save(OutDir / TEXT("clipset.json"), Set) || !Save(OutDir / TEXT("clips-info.json"), InfoFile))
			{
				Fail(TEXT("clipset.json or clips-info.json could not be written"));
				return;
			}
			UE_LOG(LogMantle, Log, TEXT("MANTLE_EXPORT_CLIPS_DONE %d"), Clips.Num());
		}));
}
