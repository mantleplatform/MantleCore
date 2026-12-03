// Copyright Joshua Eger. All Rights Reserved.
#include "MantleCustomAvatar.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace MantleCustomAvatarPrivate
{
	/** Slot names the document may carry as one clip, the ones with several, and the creator's extras are every other name. */
	bool ReadIds(const FJsonObject& Root, const TCHAR* Field, TArray<FString>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Root.TryGetArrayField(Field, Array))
		{
			return true;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Array)
		{
			FString Id;
			if (!Value.IsValid() || !Value->TryGetString(Id) || Id.IsEmpty())
			{
				return false;
			}
			Out.Add(Id);
		}
		return true;
	}

	bool ReadClipFact(const TSharedPtr<FJsonObject>& Object, FMantleCustomClipFact& Out)
	{
		double Duration = 0.0;
		if (!Object.IsValid() || !Object->TryGetStringField(TEXT("asset"), Out.Asset) || !Object->TryGetNumberField(TEXT("durationSeconds"), Duration)
			|| !FMath::IsFinite(Duration) || Duration < 0.0)
		{
			return false;
		}
		Out.DurationSeconds = static_cast<float>(Duration);
		const TArray<TSharedPtr<FJsonValue>>* Markers = nullptr;
		if (Object->TryGetArrayField(TEXT("markers"), Markers))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Markers)
			{
				const TSharedPtr<FJsonObject>* Marker = nullptr;
				FString Name;
				double Time = 0.0;
				if (!Value.IsValid() || !Value->TryGetObject(Marker) || !Marker || !(*Marker)->TryGetStringField(TEXT("name"), Name)
					|| !(*Marker)->TryGetNumberField(TEXT("time"), Time) || !FMath::IsFinite(Time))
				{
					return false;
				}
				Out.Markers.Emplace(FName(*Name), static_cast<float>(Time));
			}
			Out.Markers.StableSort([](const TPair<FName, float>& A, const TPair<FName, float>& B) { return A.Value < B.Value; });
		}
		return true;
	}

	bool ReadVector(const FJsonObject& Root, const TCHAR* Field, FVector3f& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Root.TryGetArrayField(Field, Array) || Array->Num() != 3)
		{
			return false;
		}
		double Values[3] = {};
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (!(*Array)[Index].IsValid() || !(*Array)[Index]->TryGetNumber(Values[Index]) || !FMath::IsFinite(Values[Index]))
			{
				return false;
			}
		}
		Out = FVector3f(static_cast<float>(Values[0]), static_cast<float>(Values[1]), static_cast<float>(Values[2]));
		return true;
	}

	void ReadSpeeds(const FJsonObject& Root, TMap<FName, float>& Out)
	{
		const TSharedPtr<FJsonObject>* Speeds = nullptr;
		if (!Root.TryGetObjectField(TEXT("speeds"), Speeds) || !Speeds)
		{
			return;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Speeds)->Values)
		{
			double Speed = 0.0;
			if (Pair.Value.IsValid() && Pair.Value->TryGetNumber(Speed) && FMath::IsFinite(Speed) && Speed > 0.0)
			{
				Out.Add(FName(*Pair.Key), static_cast<float>(Speed));
			}
		}
	}
}

const TArray<FName>& FMantleCustomAvatarSlots::Required()
{
	static const TArray<FName> Names = { FName(TEXT("idle")), FName(TEXT("walk")), FName(TEXT("run")), FName(TEXT("jump")), FName(TEXT("fall")), FName(TEXT("land")) };
	return Names;
}

bool FMantleCustomAvatarSlots::Loops(const FName Slot)
{
	static const TSet<FName> LoopSlots = {
		FName(TEXT("idle")), FName(TEXT("walk")), FName(TEXT("walk_left")), FName(TEXT("walk_right")), FName(TEXT("walk_back")), FName(TEXT("run")),
		FName(TEXT("sprint")), FName(TEXT("crouch_idle")), FName(TEXT("crouch_walk")), FName(TEXT("swim_idle")), FName(TEXT("swim")),
		FName(TEXT("seated")), FName(TEXT("turn_left")), FName(TEXT("turn_right")), FName(TEXT("fall")) };
	return LoopSlots.Contains(Slot);
}

FName FMantleCustomAvatarSlots::FallbackOf(const FName Slot)
{
	static const TMap<FName, FName> Fallbacks = {
		{ FName(TEXT("walk_left")), FName(TEXT("walk")) }, { FName(TEXT("walk_right")), FName(TEXT("walk")) },
		{ FName(TEXT("walk_back")), FName(TEXT("walk")) }, { FName(TEXT("sprint")), FName(TEXT("run")) },
		{ FName(TEXT("crouch_idle")), FName(TEXT("idle")) }, { FName(TEXT("crouch_walk")), FName(TEXT("walk")) },
		{ FName(TEXT("swim_idle")), FName(TEXT("idle")) }, { FName(TEXT("swim")), FName(TEXT("walk")) },
		{ FName(TEXT("seated")), FName(TEXT("idle")) }, { FName(TEXT("climb")), FName(TEXT("jump")) },
		{ FName(TEXT("vault")), FName(TEXT("jump")) }, { FName(TEXT("dodge")), FName(TEXT("run")) },
		{ FName(TEXT("slide")), FName(TEXT("run")) } };
	const FName* Found = Fallbacks.Find(Slot);
	return Found ? *Found : NAME_None;
}

bool FMantleCustomAvatarSlots::MatchesSpeed(const FName Slot)
{
	static const TSet<FName> Slots = { FName(TEXT("walk")), FName(TEXT("run")), FName(TEXT("sprint")), FName(TEXT("crouch_walk")),
		FName(TEXT("walk_left")), FName(TEXT("walk_right")), FName(TEXT("walk_back")), FName(TEXT("swim")) };
	return Slots.Contains(Slot);
}

int32 FMantleCustomAvatarFacts::Count(const FName Slot) const
{
	const TArray<FMantleCustomClipFact>* Clips = Slots.Find(Slot);
	return Clips ? Clips->Num() : 0;
}

FName FMantleCustomAvatarSlots::SplitIndex(const FString& Name, int32& OutIndex)
{
	OutIndex = INDEX_NONE;
	FString Slot;
	FString Index;
	if (Name.Split(TEXT(":"), &Slot, &Index) && Index.IsNumeric() && !Index.Contains(TEXT("-")))
	{
		OutIndex = FCString::Atoi(*Index);
		return FName(*Slot);
	}
	return FName(*Name);
}

float FMantleCustomCapsule::CameraScale(const float HalfHeight, const float DefaultHalfHeight)
{
	if (!(HalfHeight > 0.0f) || !(DefaultHalfHeight > 0.0f) || !FMath::IsFinite(HalfHeight))
	{
		return 1.0f;
	}
	return FMath::Clamp(HalfHeight / DefaultHalfHeight, 0.35f, 3.0f);
}

FMantleCustomCapsule FMantleCustomCapsule::Fit(const FVector3f& Min, const FVector3f& Max, const float DriverHangs)
{
	constexpr float Floor = 15.0f;
	FMantleCustomCapsule Capsule;
	const float Height = Max.Z - Min.Z;
	const float Narrow = FMath::Min(Max.X - Min.X, Max.Y - Min.Y);
	if (!(Height > 0.0f) || !(Narrow > 0.0f) || !FMath::IsFinite(Height) || !FMath::IsFinite(Narrow))
	{
		return Capsule;
	}
	Capsule.HalfHeight = FMath::Max(Floor, Height * 0.5f);
	Capsule.Radius = FMath::Min(FMath::Max(Floor, Narrow * 0.5f), Capsule.HalfHeight);
	// The driver's mesh hangs DriverHangs under the capsule's centre; the body's feet (its lowest point) go on the capsule's floor.
	Capsule.BodyOffsetZ = DriverHangs - Capsule.HalfHeight - Min.Z;
	return Capsule;
}

bool FMantleCustomAvatarDoc::Read(const TConstArrayView<uint8> Bytes, FMantleCustomAvatarDoc& OutDoc, FString& OutError)
{
	FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const FString Text(Converted.Length(), Converted.Get());
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		OutError = TEXT("the custom avatar document is not a JSON object");
		return false;
	}
	return FromJson(*Root, OutDoc, OutError);
}

bool FMantleCustomAvatarDoc::FromJson(const FJsonObject& Root, FMantleCustomAvatarDoc& OutDoc, FString& OutError)
{
	using namespace MantleCustomAvatarPrivate;
	FMantleCustomAvatarDoc Doc;
	FString Format;
	if (!Root.TryGetStringField(TEXT("format"), Format) || Format != TEXT("mantle.customavatar/1"))
	{
		OutError = FString::Printf(TEXT("the document's format is '%s', not mantle.customavatar/1"), *Format);
		return false;
	}
	if (!Root.TryGetStringField(TEXT("mesh"), Doc.Mesh) || Doc.Mesh.IsEmpty() || !ReadIds(Root, TEXT("materials"), Doc.Materials))
	{
		OutError = TEXT("the document names no body mesh, or its materials are not ids");
		return false;
	}
	const TSharedPtr<FJsonObject>* Clips = nullptr;
	if (!Root.TryGetObjectField(TEXT("clips"), Clips) || !Clips)
	{
		OutError = TEXT("the document has no clips");
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Clips)->Values)
	{
		TArray<FString> Ids;
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Pair.Value.IsValid() || !Pair.Value->TryGetArray(Array))
		{
			OutError = FString::Printf(TEXT("clips.%s is not a list of ids"), *Pair.Key);
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Array)
		{
			FString Id;
			if (!Value.IsValid() || !Value->TryGetString(Id) || Id.IsEmpty())
			{
				OutError = FString::Printf(TEXT("clips.%s holds something that is not an id"), *Pair.Key);
				return false;
			}
			Ids.Add(Id);
		}
		Doc.Clips.Add(FName(*Pair.Key), MoveTemp(Ids));
	}
	for (const FName Slot : FMantleCustomAvatarSlots::Required())
	{
		const TArray<FString>* Ids = Doc.Clips.Find(Slot);
		if (!Ids || Ids->IsEmpty())
		{
			OutError = FString::Printf(TEXT("the required slot %s has no clip"), *Slot.ToString());
			return false;
		}
	}
	const TSharedPtr<FJsonObject>* Extras = nullptr;
	if (Root.TryGetObjectField(TEXT("extras"), Extras) && Extras)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Extras)->Values)
		{
			FString Id;
			if (!Pair.Value.IsValid() || !Pair.Value->TryGetString(Id) || Id.IsEmpty())
			{
				OutError = FString::Printf(TEXT("extras.%s is not an id"), *Pair.Key);
				return false;
			}
			Doc.Extras.Add(FName(*Pair.Key), Id);
		}
	}
	ReadSpeeds(Root, Doc.Speeds);
	FString Bone;
	if (Root.TryGetStringField(TEXT("eyeBone"), Bone)) { Doc.EyeBone = FName(*Bone); }
	if (Root.TryGetStringField(TEXT("headBone"), Bone)) { Doc.HeadBone = FName(*Bone); }
	if (Root.TryGetStringField(TEXT("jawBone"), Bone)) { Doc.JawBone = FName(*Bone); }
	if (Root.TryGetStringField(TEXT("upperBodyBone"), Bone)) { Doc.UpperBodyBone = FName(*Bone); }
	OutDoc = MoveTemp(Doc);
	return true;
}

TArray<FString> FMantleCustomAvatarDoc::NamedIds() const
{
	TArray<FString> Ids;
	Ids.AddUnique(Mesh);
	for (const FString& Material : Materials)
	{
		Ids.AddUnique(Material);
	}
	for (const TPair<FName, TArray<FString>>& Slot : Clips)
	{
		for (const FString& Id : Slot.Value)
		{
			Ids.AddUnique(Id);
		}
	}
	for (const TPair<FName, FString>& Extra : Extras)
	{
		Ids.AddUnique(Extra.Value);
	}
	return Ids;
}

float FMantleCustomClipFact::MarkerTime(const FName Name) const
{
	for (const TPair<FName, float>& Marker : Markers)
	{
		if (Marker.Key == Name)
		{
			return Marker.Value;
		}
	}
	return -1.0f;
}

bool FMantleAnimPackFacts::FromJson(const FJsonObject& Facts, FMantleAnimPackFacts& OutFacts, FString& OutError)
{
	using namespace MantleCustomAvatarPrivate;
	FMantleAnimPackFacts Out;
	Facts.TryGetStringField(TEXT("document"), Out.Document);
	const TArray<TSharedPtr<FJsonValue>>* Clips = nullptr;
	if (!Facts.TryGetArrayField(TEXT("clips"), Clips) || Clips->IsEmpty())
	{
		OutError = TEXT("the pack names no clips");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Clips)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FMantleAnimPackClipFact Fact;
		if (!Value.IsValid() || !Value->TryGetObject(Object) || !Object || !ReadClipFact(*Object, Fact)
			|| !(*Object)->TryGetStringField(TEXT("name"), Fact.Name) || Fact.Name.IsEmpty()
			|| !(*Object)->TryGetStringField(TEXT("skeleton"), Fact.Skeleton))
		{
			OutError = TEXT("a pack clip has no name, asset, skeleton or length");
			return false;
		}
		Out.Clips.Add(MoveTemp(Fact));
	}
	OutFacts = MoveTemp(Out);
	return true;
}

const FMantleAnimPackClipFact* FMantleAnimPackFacts::Find(const FString& Name) const
{
	return Clips.FindByPredicate([&Name](const FMantleAnimPackClipFact& Clip) { return Clip.Name.Equals(Name, ESearchCase::IgnoreCase); });
}

bool FMantleCustomAvatarFacts::FromJson(const FJsonObject& Facts, FMantleCustomAvatarFacts& OutFacts, FString& OutError)
{
	using namespace MantleCustomAvatarPrivate;
	FMantleCustomAvatarFacts Out;
	FString Route;
	if (!Facts.TryGetStringField(TEXT("route"), Route) || Route != TEXT("custom") || !Facts.TryGetStringField(TEXT("document"), Out.Document)
		|| !Facts.TryGetStringField(TEXT("mesh"), Out.Mesh) || !ReadVector(Facts, TEXT("min"), Out.Min) || !ReadVector(Facts, TEXT("max"), Out.Max))
	{
		OutError = TEXT("the custom avatar facts are missing their route, document, mesh or bounds");
		return false;
	}
	Facts.TryGetStringField(TEXT("skeleton"), Out.Skeleton);
	const TSharedPtr<FJsonObject>* Slots = nullptr;
	if (!Facts.TryGetObjectField(TEXT("slots"), Slots) || !Slots)
	{
		OutError = TEXT("the custom avatar facts have no slots");
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Slots)->Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Pair.Value.IsValid() || !Pair.Value->TryGetArray(Array))
		{
			OutError = FString::Printf(TEXT("slots.%s is not a list"), *Pair.Key);
			return false;
		}
		TArray<FMantleCustomClipFact> Clips;
		for (const TSharedPtr<FJsonValue>& Value : *Array)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FMantleCustomClipFact Fact;
			if (!Value.IsValid() || !Value->TryGetObject(Object) || !ReadClipFact(*Object, Fact))
			{
				OutError = FString::Printf(TEXT("slots.%s has a clip with no asset or length"), *Pair.Key);
				return false;
			}
			Clips.Add(MoveTemp(Fact));
		}
		Out.Slots.Add(FName(*Pair.Key), MoveTemp(Clips));
	}
	const TSharedPtr<FJsonObject>* Extras = nullptr;
	if (Facts.TryGetObjectField(TEXT("extras"), Extras) && Extras)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Extras)->Values)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FMantleCustomClipFact Fact;
			if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(Object) || !ReadClipFact(*Object, Fact))
			{
				OutError = FString::Printf(TEXT("extras.%s has no asset or length"), *Pair.Key);
				return false;
			}
			Out.Extras.Add(FName(*Pair.Key), MoveTemp(Fact));
		}
	}
	ReadSpeeds(Facts, Out.Speeds);
	FString Bone;
	if (Facts.TryGetStringField(TEXT("upperBodyBone"), Bone)) { Out.UpperBodyBone = FName(*Bone); }
	if (!Out.IsUsable())
	{
		OutError = TEXT("the custom avatar facts have empty or non-finite bounds");
		return false;
	}
	OutFacts = MoveTemp(Out);
	return true;
}

bool FMantleCustomAvatarFacts::IsUsable() const
{
	return Capsule(0.0f).IsValid();
}

const FMantleCustomClipFact* FMantleCustomAvatarFacts::Find(const FString& Name, FName* OutSlot) const
{
	int32 Index = INDEX_NONE;
	FName Slot = FMantleCustomAvatarSlots::SplitIndex(Name, Index);
	// A creator's extra is played by name only.
	if (const FMantleCustomClipFact* Extra = Extras.Find(Slot))
	{
		if (OutSlot) { *OutSlot = Slot; }
		return Extra;
	}
	for (int32 Hops = 0; Hops < 4 && !Slot.IsNone(); ++Hops)
	{
		if (const TArray<FMantleCustomClipFact>* Clips = Slots.Find(Slot))
		{
			if (!Clips->IsEmpty())
			{
				if (OutSlot) { *OutSlot = Slot; }
				return &(*Clips)[Index != INDEX_NONE ? FMath::Clamp(Index, 0, Clips->Num() - 1) : 0];
			}
		}
		Slot = FMantleCustomAvatarSlots::FallbackOf(Slot);
	}
	return nullptr;
}

FName FMantleCustomLocomotion::ChooseSlot(const TFunctionRef<bool(FName)>& Has, const float WalkSpeed, const float RunSpeed) const
{
	// A slot the avatar has, or the first fallback it has.
	const auto Resolve = [&Has](FName Slot) -> FName
	{
		for (int32 Hops = 0; Hops < 4 && !Slot.IsNone(); ++Hops)
		{
			if (Has(Slot))
			{
				return Slot;
			}
			Slot = FMantleCustomAvatarSlots::FallbackOf(Slot);
		}
		return NAME_None;
	};
	if (bSeated)
	{
		return Resolve(FName(TEXT("seated")));
	}
	if (bSwimming)
	{
		return Resolve(Speed < FMantleCustomAvatarSlots::IdleBelowSpeed ? FName(TEXT("swim_idle")) : FName(TEXT("swim")));
	}
	if (bFalling)
	{
		return Resolve(FName(TEXT("fall")));
	}
	const bool bStill = Speed < FMantleCustomAvatarSlots::IdleBelowSpeed;
	if (bCrouched)
	{
		return Resolve(bStill ? FName(TEXT("crouch_idle")) : FName(TEXT("crouch_walk")));
	}
	if (bStill)
	{
		return Resolve(FName(TEXT("idle")));
	}
	const float Midpoint = (WalkSpeed > 0.0f && RunSpeed > WalkSpeed) ? (WalkSpeed + RunSpeed) * 0.5f : FMantleCustomAvatarSlots::RunAboveSpeed;
	if (bSprinting && Speed > Midpoint)
	{
		return Resolve(FName(TEXT("sprint")));
	}
	if (Speed > Midpoint)
	{
		return Resolve(FName(TEXT("run")));
	}
	if (bPlayer)
	{
		const float Direction = FMath::Abs(DirectionDegrees);
		if (Direction > 135.0f && Has(FName(TEXT("walk_back"))))
		{
			return FName(TEXT("walk_back"));
		}
		if (Direction > 45.0f && Direction <= 135.0f)
		{
			const FName Side = DirectionDegrees > 0.0f ? FName(TEXT("walk_right")) : FName(TEXT("walk_left"));
			if (Has(Side))
			{
				return Side;
			}
		}
	}
	return Resolve(FName(TEXT("walk")));
}
