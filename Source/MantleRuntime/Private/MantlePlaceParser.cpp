// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceParser.h"
#include "MantlePlaceParserShared.h"
#include "MantleMemoryTags.h"
#include "MantlePlaceAssets.h"
#include "MantlePlaceLimits.h"
#include "MantlePlaceStorage.h"

#include "Containers/StringConv.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace MantlePlaceParserPrivate
{
	bool IsLocale(const FString& Value)
	{
		FString Language, Region;
		if (Value.Split(TEXT("-"), &Language, &Region))
		{
			return (Language.Len() == 2 || Language.Len() == 3) && Language.ToLower() == Language
				&& Region.Len() == 2 && Region.ToUpper() == Region;
		}
		return (Value.Len() == 2 || Value.Len() == 3) && Value.ToLower() == Value;
	}

	bool IsLocalizationKey(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > 96) return false;
		for (const TCHAR Character : Value)
		{
			if (!(FChar::IsAlnum(Character) || Character == TEXT('.') || Character == TEXT('_') ||
				Character == TEXT('-') || Character == TEXT(':'))) return false;
		}
		return true;
	}

	/**
	 * A script path is relative to Scripts/ and must start with exactly one of the three
	 * case-exact top folders, followed by non-empty segments of path-safe characters: the
	 * schema's pattern, as the backend applies it. On success OutTopFolder names which
	 * one, for the side/path match check.
	 */
	bool IsScriptPath(const FString& Value, FString& OutTopFolder)
	{
		return FMantlePlaceLimits::IsScriptPath(Value, &OutTopFolder);
	}

	/** The side a script's path top folder implies, matching IsScriptPath's OutTopFolder. */
	const TCHAR* ExpectedSideForTopFolder(const FString& TopFolder)
	{
		if (TopFolder == TEXT("Server")) return TEXT("server");
		if (TopFolder == TEXT("Client")) return TEXT("client");
		return TEXT("shared");
	}

	/** A socket's name or kind: [A-Za-z0-9_], 1 to FMantlePlaceLimits::MaxMeshSocketNameLength characters. */
	bool IsSocketIdentifier(const FString& Value)
	{
		if (Value.IsEmpty() || Value.Len() > FMantlePlaceLimits::MaxMeshSocketNameLength)
		{
			return false;
		}
		for (const TCHAR Char : Value)
		{
			if (Char > 127 || !(FChar::IsAlnum(Char) || Char == TEXT('_')))
			{
				return false;
			}
		}
		return true;
	}

	/** A socket's required string key that must be an identifier (name, kind); the failure is at the key. */
	bool ReadSocketIdentifier(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Socket, const TCHAR* Key, const FString& Path, FString& Out)
	{
		if (!RequireString(Ctx, Socket, Key, Path, Out))
		{
			return false;
		}
		if (!IsSocketIdentifier(Out))
		{
			Ctx.Fail(Join(Path, Key), FString::Printf(TEXT("'%s' must be 1 to %d letters, digits or underscores"), *Out, FMantlePlaceLimits::MaxMeshSocketNameLength));
			return false;
		}
		return true;
	}

	/**
	 * A socket's three-number array (position, rotation): finite numbers, and with Limit above zero each within it. Required
	 * here; the caller checks HasField first for an optional key.
	 */
	bool ReadSocketTriple(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Socket, const TCHAR* Key, const FString& Path, double Limit, double (&Out)[3])
	{
		const FString KeyPath = Join(Path, Key);
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Socket->TryGetArrayField(Key, Array))
		{
			Ctx.Fail(KeyPath, TEXT("required array of 3 numbers is missing or not an array"));
			return false;
		}
		if (Array->Num() != 3)
		{
			Ctx.Fail(KeyPath, FString::Printf(TEXT("expected 3 numbers, got %d"), Array->Num()));
			return false;
		}
		bool bOk = true;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const TSharedPtr<FJsonValue>& Item = (*Array)[Axis];
			if (!Item.IsValid() || Item->Type != EJson::Number || !FMath::IsFinite(Item->AsNumber()))
			{
				Ctx.Fail(Index(KeyPath, Axis), TEXT("expected a finite number"));
				bOk = false;
				continue;
			}
			Out[Axis] = Item->AsNumber();
			if (Limit > 0.0 && FMath::Abs(Out[Axis]) > Limit)
			{
				RangeCheck(Ctx, Out[Axis], -Limit, Limit, Index(KeyPath, Axis));
				bOk = false;
			}
		}
		return bOk;
	}

	/**
	 * A StaticMesh asset's sockets: at most FMantlePlaceLimits::MaxMeshSockets, names unique within the
	 * asset, each one's failures reported at its own key, as validate.py check_mesh_sockets and the backend do.
	 */
	void ReadMeshSockets(FParseContext& Ctx, const TSharedPtr<FJsonObject>& AssetObj, const FString& Path, TArray<FMantlePlaceSocket>& Out)
	{
		const FString SocketsPath = Join(Path, TEXT("sockets"));
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!AssetObj->TryGetArrayField(TEXT("sockets"), List))
		{
			Ctx.Fail(SocketsPath, TEXT("must be an array"));
			return;
		}
		if (List->Num() > FMantlePlaceLimits::MaxMeshSockets)
		{
			Ctx.Fail(SocketsPath, FString::Printf(TEXT("has %d sockets; an asset may have at most %d"), List->Num(), FMantlePlaceLimits::MaxMeshSockets));
		}
		TSet<FString> Names;
		for (int32 I = 0; I < List->Num(); ++I)
		{
			const FString SocketPath = Index(SocketsPath, I);
			const TSharedPtr<FJsonObject>* SocketObj = nullptr;
			if (!(*List)[I].IsValid() || !(*List)[I]->TryGetObject(SocketObj))
			{
				Ctx.Fail(SocketPath, TEXT("expected an object"));
				continue;
			}
			RequireNoUnknownKeys(Ctx, *SocketObj, { TEXT("name"), TEXT("kind"), TEXT("position"), TEXT("rotation"), TEXT("accepts") }, SocketPath);

			FMantlePlaceSocket Socket;
			if (ReadSocketIdentifier(Ctx, *SocketObj, TEXT("name"), SocketPath, Socket.Name))
			{
				bool bAlready = false;
				Names.Add(Socket.Name, &bAlready);
				if (bAlready)
				{
					Ctx.Fail(Join(SocketPath, TEXT("name")), FString::Printf(TEXT("'%s' names an earlier socket of this asset too"), *Socket.Name));
				}
			}
			ReadSocketIdentifier(Ctx, *SocketObj, TEXT("kind"), SocketPath, Socket.Kind);

			double Position[3] = { 0.0, 0.0, 0.0 };
			if (ReadSocketTriple(Ctx, *SocketObj, TEXT("position"), SocketPath, FMantlePlaceLimits::MaxMeshSocketPosition, Position))
			{
				Socket.Position = FVector(Position[0], Position[1], Position[2]);
			}
			// [pitch, yaw, roll] in degrees, as a transform's rotation is.
			if ((*SocketObj)->HasField(TEXT("rotation")))
			{
				double Rotation[3] = { 0.0, 0.0, 0.0 };
				if (ReadSocketTriple(Ctx, *SocketObj, TEXT("rotation"), SocketPath, 0.0, Rotation))
				{
					Socket.Rotation = FRotator(Rotation[0], Rotation[1], Rotation[2]);
				}
			}
			if ((*SocketObj)->HasField(TEXT("accepts")))
			{
				const FString AcceptsPath = Join(SocketPath, TEXT("accepts"));
				const TArray<TSharedPtr<FJsonValue>>* Accepts = nullptr;
				if (!(*SocketObj)->TryGetArrayField(TEXT("accepts"), Accepts))
				{
					Ctx.Fail(AcceptsPath, TEXT("must be an array"));
				}
				else
				{
					if (Accepts->Num() > FMantlePlaceLimits::MaxMeshSocketAccepts)
					{
						Ctx.Fail(AcceptsPath, FString::Printf(TEXT("has %d kinds; a socket accepts at most %d"), Accepts->Num(), FMantlePlaceLimits::MaxMeshSocketAccepts));
					}
					for (int32 K = 0; K < Accepts->Num(); ++K)
					{
						FString Accepted;
						if (!(*Accepts)[K].IsValid() || (*Accepts)[K]->Type != EJson::String || !(*Accepts)[K]->TryGetString(Accepted) || !IsSocketIdentifier(Accepted))
						{
							Ctx.Fail(Index(AcceptsPath, K), FString::Printf(TEXT("must be a socket kind: 1 to %d letters, digits or underscores"), FMantlePlaceLimits::MaxMeshSocketNameLength));
							continue;
						}
						Socket.Accepts.Add(MoveTemp(Accepted));
					}
				}
			}
			Out.Add(MoveTemp(Socket));
		}
	}
}

void MantlePlaceParserPrivate::ReadRevision(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// revision
	const TSharedPtr<FJsonObject>* RevisionObj = nullptr;
	if (Root->TryGetObjectField(TEXT("revision"), RevisionObj))
	{
		RequireNoUnknownKeys(
			Ctx, *RevisionObj,
			{ TEXT("number"), TEXT("notes"), TEXT("publishedAt"), TEXT("state") },
			TEXT("/revision"));

		double Number = 0.0;
		if (RequireNumber(Ctx, *RevisionObj, TEXT("number"), TEXT("/revision"), Number))
		{
			Place.Revision.Number = static_cast<int32>(Number);
			if (Place.Revision.Number < 1)
			{
				Ctx.Fail(TEXT("/revision/number"), TEXT("must be at least 1"));
			}
		}
		OptionalString(*RevisionObj, TEXT("notes"), Place.Revision.Notes);
		if (FMantlePlaceParser::CodePointLength(Place.Revision.Notes) > FMantlePlaceLimits::MaxRevisionNotesLength)
		{
			Ctx.Fail(TEXT("/revision/notes"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxRevisionNotesLength));
		}
		OptionalString(*RevisionObj, TEXT("publishedAt"), Place.Revision.PublishedAt);

		FString State;
		if (RequireString(Ctx, *RevisionObj, TEXT("state"), TEXT("/revision"), State)
			&& !MantleParseRevisionState(State, Place.Revision.State))
		{
			Ctx.Fail(TEXT("/revision/state"), FString::Printf(TEXT("'%s' is not a valid revision state"), *State));
		}
	}
	else
	{
		Ctx.Fail(TEXT("/revision"), TEXT("required object is missing"));
	}
}

void MantlePlaceParserPrivate::ReadMetadata(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// metadata
	const TSharedPtr<FJsonObject>* MetadataObj = nullptr;
	if (Root->TryGetObjectField(TEXT("metadata"), MetadataObj))
	{
		RequireNoUnknownKeys(
			Ctx, *MetadataObj,
			{ TEXT("name"), TEXT("description"), TEXT("authorId"), TEXT("createdAt"),
			  TEXT("updatedAt"), TEXT("thumbnail") },
			TEXT("/metadata"));

		if (RequireString(Ctx, *MetadataObj, TEXT("name"), TEXT("/metadata"), Place.Metadata.Name)
			&& FMantlePlaceParser::CodePointLength(Place.Metadata.Name) > FMantlePlaceLimits::MaxPlaceNameLength)
		{
			Ctx.Fail(TEXT("/metadata/name"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxPlaceNameLength));
		}
		RequireString(Ctx, *MetadataObj, TEXT("authorId"), TEXT("/metadata"), Place.Metadata.AuthorId);
		OptionalString(*MetadataObj, TEXT("description"), Place.Metadata.Description);
		OptionalString(*MetadataObj, TEXT("createdAt"), Place.Metadata.CreatedAt);
		OptionalString(*MetadataObj, TEXT("updatedAt"), Place.Metadata.UpdatedAt);
		OptionalString(*MetadataObj, TEXT("thumbnail"), Place.Metadata.Thumbnail);

		if (Place.Metadata.Name.IsEmpty())
		{
			Ctx.Fail(TEXT("/metadata/name"), TEXT("must not be empty"));
		}
	}
	else
	{
		Ctx.Fail(TEXT("/metadata"), TEXT("required object is missing"));
	}
}

void MantlePlaceParserPrivate::ReadLocalization(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// localization — optional, inert string tables consumed only by Mantle's UI host.
	const TSharedPtr<FJsonObject>* LocalizationObj = nullptr;
	if (Root->TryGetObjectField(TEXT("localization"), LocalizationObj))
	{
		RequireNoUnknownKeys(Ctx, *LocalizationObj, {TEXT("defaultLocale"), TEXT("translations")}, TEXT("/localization"));
		OptionalString(*LocalizationObj, TEXT("defaultLocale"), Place.Localization.DefaultLocale);
		if (!IsLocale(Place.Localization.DefaultLocale)) Ctx.Fail(TEXT("/localization/defaultLocale"), TEXT("expected a language tag such as en or fr-CA"));
		const TSharedPtr<FJsonObject>* Translations = nullptr;
		if ((*LocalizationObj)->TryGetObjectField(TEXT("translations"), Translations))
		{
			if ((*Translations)->Values.Num() > FMantlePlaceLimits::MaxLocales) Ctx.Fail(TEXT("/localization/translations"), FString::Printf(TEXT("must contain at most %d locales"), FMantlePlaceLimits::MaxLocales));
			for (const auto& LocalePair : (*Translations)->Values)
			{
				const FString Locale(LocalePair.Key.ToView());
				const FString LocalePath = TEXT("/localization/translations/") + Locale;
				if (!IsLocale(Locale)) Ctx.Fail(LocalePath, TEXT("invalid locale"));
				const TSharedPtr<FJsonObject>* Table = nullptr;
				if (!LocalePair.Value.IsValid() || !LocalePair.Value->TryGetObject(Table)) { Ctx.Fail(LocalePath, TEXT("expected an object")); continue; }
				if ((*Table)->Values.Num() > FMantlePlaceLimits::MaxLocaleStrings) Ctx.Fail(LocalePath, FString::Printf(TEXT("must contain at most %d strings"), FMantlePlaceLimits::MaxLocaleStrings));
				for (const auto& TextPair : (*Table)->Values)
				{
					const FString Key(TextPair.Key.ToView()); FString Text;
					if (!IsLocalizationKey(Key)) Ctx.Fail(LocalePath + TEXT("/") + Key, TEXT("invalid localization key"));
					if (!TextPair.Value.IsValid() || !TextPair.Value->TryGetString(Text) || FMantlePlaceParser::CodePointLength(Text) > FMantlePlaceLimits::MaxLocaleStringLength) Ctx.Fail(LocalePath + TEXT("/") + Key, FString::Printf(TEXT("expected a string no longer than %d characters"), FMantlePlaceLimits::MaxLocaleStringLength));
					else Place.Localization.Translations.FindOrAdd(Locale).Add(Key, MoveTemp(Text));
				}
			}
		}
	}
}

void MantlePlaceParserPrivate::ReadAudience(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// audience — optional. Catalog metadata the world never reads, but a place is
	// refused for a malformed one all the same, as the backend and validate.py refuse it.
	const TSharedPtr<FJsonValue> AudienceValue = Root->TryGetField(TEXT("audience"));
	if (AudienceValue.IsValid())
	{
		const TSharedPtr<FJsonObject>* AudienceObj = nullptr;
		if (!AudienceValue->TryGetObject(AudienceObj))
		{
			Ctx.Fail(TEXT("/audience"), TEXT("expected an object"));
		}
		else
		{
			RequireNoUnknownKeys(Ctx, *AudienceObj, { TEXT("maturity"), TEXT("platforms") }, TEXT("/audience"));

			if ((*AudienceObj)->HasField(TEXT("maturity")))
			{
				FString Maturity;
				if (RequireString(Ctx, *AudienceObj, TEXT("maturity"), TEXT("/audience"), Maturity)
					&& !MantleParseMaturity(Maturity, Place.Audience.Maturity))
				{
					Ctx.Fail(TEXT("/audience/maturity"), FString::Printf(TEXT("'%s' is not a valid maturity rating"), *Maturity));
				}
			}

			if ((*AudienceObj)->HasField(TEXT("platforms")))
			{
				const TArray<TSharedPtr<FJsonValue>>* PlatformsArray = nullptr;
				if (!(*AudienceObj)->TryGetArrayField(TEXT("platforms"), PlatformsArray))
				{
					Ctx.Fail(TEXT("/audience/platforms"), TEXT("expected an array"));
				}
				else if (PlatformsArray->Num() == 0)
				{
					// Absent means every platform; an empty list would mean none.
					Ctx.Fail(TEXT("/audience/platforms"), TEXT("must list at least one platform, or be left out for every platform"));
				}
				else
				{
					for (int32 i = 0; i < PlatformsArray->Num(); ++i)
					{
						const FString PlatformPath = Index(TEXT("/audience/platforms"), i);
						FString Name;
						EMantlePlatform Platform = EMantlePlatform::PC;
						if (!(*PlatformsArray)[i].IsValid() || (*PlatformsArray)[i]->Type != EJson::String
							|| !(*PlatformsArray)[i]->TryGetString(Name))
						{
							Ctx.Fail(PlatformPath, TEXT("expected a string"));
						}
						else if (!MantleParsePlatform(Name, Platform))
						{
							Ctx.Fail(PlatformPath, FString::Printf(TEXT("'%s' is not a valid platform"), *Name));
						}
						else if (Place.Audience.Platforms.Contains(Platform))
						{
							Ctx.Fail(PlatformPath, FString::Printf(TEXT("'%s' is listed more than once"), *Name));
						}
						else
						{
							Place.Audience.Platforms.Add(Platform);
						}
					}
				}
			}
		}
	}
}

bool MantlePlaceParserPrivate::ReadScriptApi(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// scriptApi — the API version a place with any scripts was exported against. Optional
	// when there are no scripts; required below once Place.Scripts is known.
	const TSharedPtr<FJsonObject>* ScriptApiObj = nullptr;
	const bool bHasScriptApi = Root->TryGetObjectField(TEXT("scriptApi"), ScriptApiObj);
	if (bHasScriptApi)
	{
		RequireNoUnknownKeys(Ctx, *ScriptApiObj, { TEXT("major"), TEXT("minor") }, TEXT("/scriptApi"));

		double Major = 0.0;
		if (RequireNumber(Ctx, *ScriptApiObj, TEXT("major"), TEXT("/scriptApi"), Major))
		{
			Place.ScriptApi.Major = static_cast<int32>(Major);
			if (Place.ScriptApi.Major < 0)
			{
				Ctx.Fail(TEXT("/scriptApi/major"), TEXT("must not be negative"));
			}
		}
		double Minor = 0.0;
		if (RequireNumber(Ctx, *ScriptApiObj, TEXT("minor"), TEXT("/scriptApi"), Minor))
		{
			Place.ScriptApi.Minor = static_cast<int32>(Minor);
			if (Place.ScriptApi.Minor < 0)
			{
				Ctx.Fail(TEXT("/scriptApi/minor"), TEXT("must not be negative"));
			}
		}
	}
	return bHasScriptApi;
}

void MantlePlaceParserPrivate::ReadAssets(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// assets
	const TArray<TSharedPtr<FJsonValue>>* AssetsArray = nullptr;
	if (Root->TryGetArrayField(TEXT("assets"), AssetsArray))
	{
		for (int32 i = 0; i < AssetsArray->Num(); ++i)
		{
			const FString Path = Index(TEXT("/assets"), i);
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*AssetsArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Path, TEXT("expected an object"));
				continue;
			}

			RequireNoUnknownKeys(Ctx, *Obj, { TEXT("id"), TEXT("kind"), TEXT("hash"), TEXT("bytes"), TEXT("lumen"), TEXT("nanite"), TEXT("engine"), TEXT("sockets") }, Path);

			FMantleAssetRef Asset;
			RequireString(Ctx, *Obj, TEXT("id"), Path, Asset.Id);
			RequireString(Ctx, *Obj, TEXT("hash"), Path, Asset.Hash);

			FString Kind;
			if (RequireString(Ctx, *Obj, TEXT("kind"), Path, Kind) && !MantleParseAssetKind(Kind, Asset.Kind))
			{
				Ctx.Fail(Join(Path, TEXT("kind")), FString::Printf(TEXT("'%s' is not a valid asset kind"), *Kind));
			}

			double Bytes = 0.0;
			if (RequireNumber(Ctx, *Obj, TEXT("bytes"), Path, Bytes))
			{
				Asset.Bytes = static_cast<int64>(Bytes);
				if (Asset.Bytes < 0)
				{
					Ctx.Fail(Join(Path, TEXT("bytes")), TEXT("must not be negative"));
				}
			}

			// #149: a StaticMesh may name its Lumen side file (another entry, checked below); a Lumen entry says its engine.
			if ((*Obj)->HasField(TEXT("lumen")))
			{
				if (Asset.Kind != EMantleAssetKind::StaticMesh)
				{
					Ctx.Fail(Join(Path, TEXT("lumen")), TEXT("only a StaticMesh may name a Lumen file"));
				}
				else if (RequireString(Ctx, *Obj, TEXT("lumen"), Path, Asset.Lumen) && !FMantlePlaceAssets::IsUploadedId(Asset.Lumen))
				{
					Ctx.Fail(Join(Path, TEXT("lumen")), TEXT("must be an uploaded asset id"));
				}
			}
			// A StaticMesh may likewise name its Nanite file; a Nanite entry says its engine like a Lumen one. The id is held to the same rule as
			// lumen's: an uploaded asset id (the backend's naniteLinks, validate.py check_nanite_links).
			if ((*Obj)->HasField(TEXT("nanite")))
			{
				if (Asset.Kind != EMantleAssetKind::StaticMesh)
				{
					Ctx.Fail(Join(Path, TEXT("nanite")), TEXT("only a StaticMesh may name a Nanite file"));
				}
				else if (RequireString(Ctx, *Obj, TEXT("nanite"), Path, Asset.Nanite) && !FMantlePlaceAssets::IsUploadedId(Asset.Nanite))
				{
					Ctx.Fail(Join(Path, TEXT("nanite")), TEXT("must be an uploaded asset id"));
				}
			}
			const bool bSaysEngine = Asset.Kind == EMantleAssetKind::Lumen || Asset.Kind == EMantleAssetKind::Nanite;
			if ((*Obj)->HasField(TEXT("engine")))
			{
				if (!bSaysEngine)
				{
					Ctx.Fail(Join(Path, TEXT("engine")), TEXT("only a Lumen or Nanite entry says its engine"));
				}
				else if (RequireString(Ctx, *Obj, TEXT("engine"), Path, Asset.Engine) && (Asset.Engine.IsEmpty() || Asset.Engine.Len() > 128))
				{
					Ctx.Fail(Join(Path, TEXT("engine")), TEXT("must be 1 to 128 characters"));
				}
			}
			else if (bSaysEngine)
			{
				Ctx.Fail(Join(Path, TEXT("engine")),
					FString::Printf(TEXT("a %s entry must say the engine it was baked by"), Asset.Kind == EMantleAssetKind::Lumen ? TEXT("Lumen") : TEXT("Nanite")));
			}

			// A StaticMesh may carry snap sockets for placing mode.
			if ((*Obj)->HasField(TEXT("sockets")))
			{
				if (Asset.Kind != EMantleAssetKind::StaticMesh)
				{
					Ctx.Fail(Join(Path, TEXT("sockets")), TEXT("only a StaticMesh may have sockets"));
				}
				else
				{
					ReadMeshSockets(Ctx, *Obj, Path, Asset.Sockets);
				}
			}

			Place.Assets.Add(MoveTemp(Asset));
		}
	}
	else
	{
		Ctx.Fail(TEXT("/assets"), TEXT("required array is missing"));
	}
	// Each asset's place in the manifest by id (the first of a repeated one), for the two link checks below.
	TMap<FString, int32> AssetIndexById;
	AssetIndexById.Reserve(Place.Assets.Num());
	for (int32 i = 0; i < Place.Assets.Num(); ++i)
	{
		AssetIndexById.FindOrAdd(Place.Assets[i].Id, i);
	}
	// #149: a mesh's lumen names a Lumen entry of this manifest (validate.py check_lumen_links, the backend's alike).
	for (int32 i = 0; i < Place.Assets.Num(); ++i)
	{
		const FString& LumenId = Place.Assets[i].Lumen;
		if (LumenId.IsEmpty())
		{
			continue;
		}
		const int32* LumenIndex = AssetIndexById.Find(LumenId);
		const FMantleAssetRef* Lumen = LumenIndex ? &Place.Assets[*LumenIndex] : nullptr;
		if (!Lumen || Lumen->Kind != EMantleAssetKind::Lumen)
		{
			Ctx.Fail(Join(Index(TEXT("/assets"), i), TEXT("lumen")), FString::Printf(TEXT("'%s' is not a Lumen entry of this place's assets"), *LumenId));
		}
	}
	// A mesh's nanite names a Nanite entry of this manifest.
	for (int32 i = 0; i < Place.Assets.Num(); ++i)
	{
		const FString& NaniteId = Place.Assets[i].Nanite;
		if (NaniteId.IsEmpty())
		{
			continue;
		}
		const int32* NaniteIndex = AssetIndexById.Find(NaniteId);
		const FMantleAssetRef* Nanite = NaniteIndex ? &Place.Assets[*NaniteIndex] : nullptr;
		if (!Nanite || Nanite->Kind != EMantleAssetKind::Nanite)
		{
			Ctx.Fail(Join(Index(TEXT("/assets"), i), TEXT("nanite")), FString::Printf(TEXT("'%s' is not a Nanite entry of this place's assets"), *NaniteId));
		}
	}
}

void MantlePlaceParserPrivate::ReadEntities(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// entities
	const TArray<TSharedPtr<FJsonValue>>* EntitiesArray = nullptr;
	if (Root->TryGetArrayField(TEXT("entities"), EntitiesArray))
	{
		for (int32 i = 0; i < EntitiesArray->Num(); ++i)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*EntitiesArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Index(TEXT("/entities"), i), TEXT("expected an object"));
				continue;
			}
			ParseEntity(Ctx, *Obj, Index(TEXT("/entities"), i), Place);
		}
	}
	else
	{
		Ctx.Fail(TEXT("/entities"), TEXT("required array is missing"));
	}
}

void MantlePlaceParserPrivate::ReadScripts(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, const bool bHasScriptApi, FMantlePlace& Place)
{
	// scripts — optional
	const TArray<TSharedPtr<FJsonValue>>* ScriptsArray = nullptr;
	if (Root->TryGetArrayField(TEXT("scripts"), ScriptsArray))
	{
		for (int32 i = 0; i < ScriptsArray->Num(); ++i)
		{
			const FString Path = Index(TEXT("/scripts"), i);
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!(*ScriptsArray)[i]->TryGetObject(Obj))
			{
				Ctx.Fail(Path, TEXT("expected an object"));
				continue;
			}

			RequireNoUnknownKeys(
				Ctx, *Obj,
				{ TEXT("id"), TEXT("name"), TEXT("path"), TEXT("side"), TEXT("language"), TEXT("source"), TEXT("authorSource"), TEXT("authoredAs") },
				Path);

			FMantleScript Script;
			RequireString(Ctx, *Obj, TEXT("id"), Path, Script.Id);
			if (RequireString(Ctx, *Obj, TEXT("name"), Path, Script.Name))
			{
				const int32 NameLength = FMantlePlaceParser::CodePointLength(Script.Name);
				if (NameLength == 0 || NameLength > FMantlePlaceLimits::MaxScriptNameLength)
				{
					Ctx.Fail(Path + TEXT("/name"), FString::Printf(TEXT("must be 1 to %d characters long"), FMantlePlaceLimits::MaxScriptNameLength));
				}
			}

			FString TopFolder;
			bool bPathOk = RequireString(Ctx, *Obj, TEXT("path"), Path, Script.Path);
			if (bPathOk && FMantlePlaceParser::CodePointLength(Script.Path) > FMantlePlaceLimits::MaxScriptPathLength)
			{
				Ctx.Fail(Path + TEXT("/path"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxScriptPathLength));
				bPathOk = false;
			}
			if (bPathOk && !IsScriptPath(Script.Path, TopFolder))
			{
				Ctx.Fail(
					Path + TEXT("/path"),
					TEXT("must start with exactly Server/, Client/ or Shared/ followed by a path of letters, digits, '_', '.' and '-' in non-empty folders"));
				bPathOk = false;
			}

			FString Side;
			bool bSideOk = false;
			if (RequireString(Ctx, *Obj, TEXT("side"), Path, Side))
			{
				if (MantleParseScriptSide(Side, Script.Side))
				{
					bSideOk = true;
				}
				else
				{
					Ctx.Fail(Path + TEXT("/side"), FString::Printf(TEXT("'%s' is not a valid script side"), *Side));
				}
			}
			if (bPathOk && bSideOk && !Side.Equals(ExpectedSideForTopFolder(TopFolder), ESearchCase::CaseSensitive))
			{
				Ctx.Fail(
					Path + TEXT("/side"),
					FString::Printf(TEXT("'%s' does not match the '%s/' path"), *Side, *TopFolder));
			}
			FString Language;
			if (RequireString(Ctx, *Obj, TEXT("language"), Path, Language)
				&& !MantleParseScriptLanguage(Language, Script.Language))
			{
				Ctx.Fail(
					Path + TEXT("/language"),
					FString::Printf(TEXT("'%s' is not a valid script language"), *Language));
			}
			if (RequireString(Ctx, *Obj, TEXT("source"), Path, Script.Source)
				&& !FMantlePlaceLimits::IsScriptSourceId(Script.Source))
			{
				Ctx.Fail(
					Path + TEXT("/source"),
					TEXT("expected src_ followed by 32 lowercase hexadecimal characters"));
			}
			if ((*Obj)->HasField(TEXT("authorSource")))
			{
				if (RequireString(Ctx, *Obj, TEXT("authorSource"), Path, Script.AuthorSource)
					&& !FMantlePlaceLimits::IsScriptSourceId(Script.AuthorSource))
				{
					Ctx.Fail(
						Path + TEXT("/authorSource"),
						TEXT("expected src_ followed by 32 lowercase hexadecimal characters"));
				}
			}
			FString AuthoredAs;
			if ((*Obj)->HasField(TEXT("authoredAs")))
			{
				if (RequireString(Ctx, *Obj, TEXT("authoredAs"), Path, AuthoredAs))
				{
					if (AuthoredAs == TEXT("graph"))
					{
						Script.bAuthoredAsGraph = true;
					}
					else
					{
						Ctx.Fail(Path + TEXT("/authoredAs"), TEXT("must be 'graph'"));
					}
				}
			}

			const bool bGraphPath = Script.Path.EndsWith(TEXT(".graph"), ESearchCase::CaseSensitive);
			if (bGraphPath && !Script.bAuthoredAsGraph)
			{
				Ctx.Fail(Path + TEXT("/authoredAs"), TEXT("required when path ends in .graph"));
			}
			if (Script.bAuthoredAsGraph)
			{
				if (!bGraphPath)
				{
					Ctx.Fail(Path + TEXT("/path"), TEXT("a graph-authored script must end in .graph"));
				}
				if (Script.Language != EMantleScriptLanguage::Luau)
				{
					Ctx.Fail(Path + TEXT("/language"), TEXT("a graph-authored script executes as luau"));
				}
				if (Script.AuthorSource.IsEmpty())
				{
					Ctx.Fail(Path + TEXT("/authorSource"), TEXT("a graph-authored script requires its graph source"));
				}
			}
			if (Script.Language == EMantleScriptLanguage::TypeScript && Script.AuthorSource.IsEmpty())
			{
				Ctx.Fail(Path + TEXT("/authorSource"), TEXT("TypeScript requires its original author source"));
			}
			else if (Script.Language != EMantleScriptLanguage::TypeScript && !Script.bAuthoredAsGraph && !Script.AuthorSource.IsEmpty())
			{
				Ctx.Fail(Path + TEXT("/authorSource"), TEXT("only TypeScript or graph-authored scripts may carry separate author source"));
			}
			Place.Scripts.Add(MoveTemp(Script));
		}
	}

	// scriptApi is meaningless, and not required, for a place with no scripts -- but is
	// mandatory once any script is present, since it records what the exporter targeted.
	if (Place.Scripts.Num() > 0 && !bHasScriptApi)
	{
		Ctx.Fail(TEXT("/scriptApi"), TEXT("required when scripts is non-empty"));
	}

	// Case-insensitive path collisions -- not expressible as a per-item schema rule, the same
	// reason the checks below (dangling parent, unknown script id) are done by hand rather
	// than declaratively. Two paths that differ only by case are ambiguous on a
	// case-insensitive filesystem, so the second occurrence is rejected outright.
	{
		TMap<FString, int32> FirstIndexByLowercasePath;
		for (int32 i = 0; i < Place.Scripts.Num(); ++i)
		{
			const FString& ScriptPath = Place.Scripts[i].Path;
			if (ScriptPath.IsEmpty())
			{
				continue;
			}
			const FString Lowercase = ScriptPath.ToLower();
			if (const int32* FirstIndex = FirstIndexByLowercasePath.Find(Lowercase))
			{
				Ctx.Fail(
					Index(TEXT("/scripts"), i) + TEXT("/path"),
					FString::Printf(
						TEXT("'%s' differs only in case from scripts/%d's path; script paths must be case-insensitively unique"),
						*ScriptPath,
						*FirstIndex));
			}
			else
			{
				FirstIndexByLowercasePath.Add(Lowercase, i);
			}
		}
	}
}

void MantlePlaceParserPrivate::ReadUIDocuments(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// uiDocuments — optional. RmlUi documents and styles, carried by reference exactly like
	// scripts: an id, a path under UI/ and a src_ id. Ids are unique, paths unique ignoring case.
	// An image (.png, .jpg) carries its Texture asset's id instead of a src_ id.
	if (Root->HasField(TEXT("uiDocuments")))
	{
		const TArray<TSharedPtr<FJsonValue>>* UIDocumentsArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("uiDocuments"), UIDocumentsArray))
		{
			Ctx.Fail(TEXT("/uiDocuments"), TEXT("expected an array"));
		}
		else
		{
			if (UIDocumentsArray->Num() > FMantlePlaceLimits::MaxUIEntries)
			{
				Ctx.Fail(
					TEXT("/uiDocuments"),
					FString::Printf(TEXT("has %d entries; at most %d are allowed"), UIDocumentsArray->Num(), FMantlePlaceLimits::MaxUIEntries));
			}
			// An image names one of the place's Texture assets (parsed above).
			// Matched case-sensitively, like every id (FString's own comparison ignores case).
			const auto IsTextureAsset = [&Place](const FString& Id)
			{
				return Place.Assets.ContainsByPredicate([&Id](const FMantleAssetRef& Asset)
				{
					return Asset.Kind == EMantleAssetKind::Texture && Asset.Id.Equals(Id, ESearchCase::CaseSensitive);
				});
			};
			int32 TextCount = 0;
			int32 ImageCount = 0;
			TMap<FString, int32> FirstIndexByUIDocumentId;
			TMap<FString, int32> FirstIndexByLowercaseUIPath;
			for (int32 i = 0; i < UIDocumentsArray->Num(); ++i)
			{
				const FString Path = Index(TEXT("/uiDocuments"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (!(*UIDocumentsArray)[i].IsValid() || !(*UIDocumentsArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("id"), TEXT("path"), TEXT("source"), TEXT("asset") }, Path);
				// Exactly one of source (a document or stylesheet) and asset (an image).
				const bool bHasAsset = (*Obj)->HasField(TEXT("asset"));
				const bool bHasSource = (*Obj)->HasField(TEXT("source"));
				if (bHasAsset && bHasSource)
				{
					Ctx.Fail(Path, TEXT("has both a source and an asset; a document or stylesheet has a source, an image an asset"));
				}

				FMantleUIDocument Document;
				if (RequireString(Ctx, *Obj, TEXT("id"), Path, Document.Id))
				{
					if (!FMantlePlaceLimits::IsUIDocumentId(Document.Id))
					{
						Ctx.Fail(Path + TEXT("/id"), TEXT("expected uid_ followed by 1 to 40 of a-z, 0-9 and '_'"));
					}
					else if (const int32* FirstId = FirstIndexByUIDocumentId.Find(Document.Id))
					{
						Ctx.Fail(Path + TEXT("/id"), FString::Printf(TEXT("'%s' repeats uiDocuments/%d's id"), *Document.Id, *FirstId));
					}
					else
					{
						FirstIndexByUIDocumentId.Add(Document.Id, i);
					}
				}
				if (RequireString(Ctx, *Obj, TEXT("path"), Path, Document.Path))
				{
					if (FMantlePlaceParser::CodePointLength(Document.Path) > FMantlePlaceLimits::MaxUIDocumentPathLength)
					{
						Ctx.Fail(Path + TEXT("/path"), FString::Printf(TEXT("is longer than %d characters"), FMantlePlaceLimits::MaxUIDocumentPathLength));
					}
					else if (bHasAsset ? !FMantlePlaceLimits::IsUIImagePath(Document.Path) : !FMantlePlaceLimits::IsUIDocumentPath(Document.Path))
					{
						Ctx.Fail(
							Path + TEXT("/path"),
							bHasAsset
								? TEXT("an image's path must start with exactly UI/ followed by non-empty folders of letters, digits, '_', '.' and '-', no '..', and end in .png or .jpg")
								: TEXT("must start with exactly UI/ followed by non-empty folders of letters, digits, '_', '.' and '-', no '..', and end in .rml or .rcss"));
					}
					else
					{
						// TMap<FString> keys ignore case already; lowering keeps the intent plain.
						const FString Lowercase = Document.Path.ToLower();
						if (const int32* FirstPath = FirstIndexByLowercaseUIPath.Find(Lowercase))
						{
							Ctx.Fail(
								Path + TEXT("/path"),
								FString::Printf(
									TEXT("'%s' differs only in case from uiDocuments/%d's path; UI document paths must be case-insensitively unique"),
									*Document.Path,
									*FirstPath));
						}
						else
						{
							FirstIndexByLowercaseUIPath.Add(Lowercase, i);
						}
					}
				}
				if (bHasAsset)
				{
					if (RequireString(Ctx, *Obj, TEXT("asset"), Path, Document.Asset) && !IsTextureAsset(Document.Asset))
					{
						Ctx.Fail(Path + TEXT("/asset"), FString::Printf(TEXT("'%s' is not one of the place's Texture assets"), *Document.Asset));
					}
					if (++ImageCount == FMantlePlaceLimits::MaxUIImages + 1)
					{
						Ctx.Fail(TEXT("/uiDocuments"), FString::Printf(TEXT("has more than %d images; at most %d are allowed"),
							FMantlePlaceLimits::MaxUIImages, FMantlePlaceLimits::MaxUIImages));
					}
				}
				else
				{
					if (RequireString(Ctx, *Obj, TEXT("source"), Path, Document.Source)
						&& !FMantlePlaceLimits::IsScriptSourceId(Document.Source))
					{
						Ctx.Fail(Path + TEXT("/source"), TEXT("expected src_ followed by 32 lowercase hexadecimal characters"));
					}
					if (++TextCount == FMantlePlaceLimits::MaxUIDocuments + 1)
					{
						Ctx.Fail(TEXT("/uiDocuments"), FString::Printf(TEXT("has more than %d documents and stylesheets; at most %d are allowed"),
							FMantlePlaceLimits::MaxUIDocuments, FMantlePlaceLimits::MaxUIDocuments));
					}
				}
				Place.UIDocuments.Add(MoveTemp(Document));
			}
		}
	}
}

void MantlePlaceParserPrivate::ReadStorage(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// storage — optional. The library items the place pins, by name: {name, item, version}.
	// The rules the schema states (the count, the name and item patterns, unique names, a version of at least 1)
	// are FMantleStorage::CheckEntries', shared with the exporter and the editor validator.
	if (Root->HasField(TEXT("storage")))
	{
		const TArray<TSharedPtr<FJsonValue>>* StorageArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("storage"), StorageArray))
		{
			Ctx.Fail(TEXT("/storage"), TEXT("expected an array"));
		}
		else
		{
			for (int32 i = 0; i < StorageArray->Num(); ++i)
			{
				const FString Path = Index(TEXT("/storage"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				// An entry that is not an object still takes its index, so every later path matches the file.
				FMantleStorageEntry Entry;
				if (!(*StorageArray)[i].IsValid() || !(*StorageArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					Place.Storage.Add(MoveTemp(Entry));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("name"), TEXT("item"), TEXT("version"), TEXT("settings") }, Path);
				RequireString(Ctx, *Obj, TEXT("name"), Path, Entry.Name);
				RequireString(Ctx, *Obj, TEXT("item"), Path, Entry.Item);
				double EntryVersion = 0.0;
				if (RequireNumber(Ctx, *Obj, TEXT("version"), Path, EntryVersion))
				{
					ReadBoundedInt(Ctx, EntryVersion, 1, MAX_int32, Join(Path, TEXT("version")), Entry.Version);
				}
				// A script package's settings, {key: text}. Only the shape is the parser's (the key rules and the
				// value length are CheckEntries' below); whether the item is a script is unknown here.
				if ((*Obj)->HasField(TEXT("settings")))
				{
					const FString SettingsPath = Join(Path, TEXT("settings"));
					const TSharedPtr<FJsonObject>* SettingsObject = nullptr;
					if (!(*Obj)->TryGetObjectField(TEXT("settings"), SettingsObject) || !SettingsObject || !SettingsObject->IsValid())
					{
						Ctx.Fail(SettingsPath, TEXT("must be an object of text values"));
					}
					else
					{
						for (const auto& Pair : (*SettingsObject)->Values)
						{
							// UE 5.8 keys FJsonObject::Values by TSharedString, not FString.
							const FString Key(Pair.Key.ToView());
							FString Value;
							if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::String || !Pair.Value->TryGetString(Value))
							{
								Ctx.Fail(Join(SettingsPath, Key), TEXT("must be a string"));
								continue;
							}
							if (Entry.Settings.Contains(Key))
							{
								// The map's keys ignore case; two spellings of one name are never two settings.
								Ctx.Fail(Join(SettingsPath, Key), TEXT("repeats another setting's name in another letter case"));
								continue;
							}
							Entry.Settings.Add(Key, MoveTemp(Value));
						}
					}
				}
				Place.Storage.Add(MoveTemp(Entry));
			}
			for (const FMantleStorageProblem& Problem : FMantleStorage::CheckEntries(Place.Storage))
			{
				Ctx.Fail(Problem.Path, Problem.Message);
			}
		}
	}
}

void MantlePlaceParserPrivate::ReadAvatarStorage(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, FMantlePlace& Place)
{
	// avatarStorage — optional (#296). The avatar items and custom avatars the place stores, by name: {name, kind, item, version}.
	// The rules the schema states are FMantleStorage::CheckAvatarEntries', shared with the editor validator.
	if (Root->HasField(TEXT("avatarStorage")))
	{
		const TArray<TSharedPtr<FJsonValue>>* AvatarArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("avatarStorage"), AvatarArray))
		{
			Ctx.Fail(TEXT("/avatarStorage"), TEXT("expected an array"));
		}
		else
		{
			for (int32 i = 0; i < AvatarArray->Num(); ++i)
			{
				const FString Path = Index(TEXT("/avatarStorage"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				FMantleAvatarStorageEntry Entry;
				if (!(*AvatarArray)[i].IsValid() || !(*AvatarArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					Place.AvatarStorage.Add(MoveTemp(Entry));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("name"), TEXT("kind"), TEXT("item"), TEXT("version"), TEXT("preload") }, Path);
				RequireString(Ctx, *Obj, TEXT("name"), Path, Entry.Name);
				RequireString(Ctx, *Obj, TEXT("kind"), Path, Entry.Kind);
				RequireString(Ctx, *Obj, TEXT("item"), Path, Entry.Item);
				if ((*Obj)->HasField(TEXT("preload")))
				{
					if ((*Obj)->Values.FindChecked(TEXT("preload"))->Type != EJson::Boolean)
					{
						Ctx.Fail(Join(Path, TEXT("preload")), TEXT("expected a boolean"));
					}
					else
					{
						Entry.bPreload = (*Obj)->GetBoolField(TEXT("preload"));
					}
				}
				double EntryVersion = 0.0;
				if (RequireNumber(Ctx, *Obj, TEXT("version"), Path, EntryVersion))
				{
					ReadBoundedInt(Ctx, EntryVersion, 1, MAX_int32, Join(Path, TEXT("version")), Entry.Version);
				}
				Place.AvatarStorage.Add(MoveTemp(Entry));
			}
			for (const FMantleStorageProblem& Problem : FMantleStorage::CheckAvatarEntries(Place.AvatarStorage))
			{
				Ctx.Fail(Problem.Path, Problem.Message);
			}
		}
	}
}

void MantlePlaceParserPrivate::ReadSeats(FParseContext& Ctx, const TSharedPtr<FJsonObject>& Root, const TSet<FString>& EntityIds, FMantlePlace& Place)
{
	// seats — optional. Sit spots: {entity, position, yaw, style}, each on an entity of this place.
	if (Root->HasField(TEXT("seats")))
	{
		const TArray<TSharedPtr<FJsonValue>>* SeatsArray = nullptr;
		if (!Root->TryGetArrayField(TEXT("seats"), SeatsArray))
		{
			Ctx.Fail(TEXT("/seats"), TEXT("expected an array"));
		}
		else
		{
			if (SeatsArray->Num() > FMantlePlaceLimits::MaxSeatsPerPlace)
			{
				Ctx.Fail(TEXT("/seats"), FString::Printf(TEXT("has %d seats; a place may have at most %d"),
					SeatsArray->Num(), FMantlePlaceLimits::MaxSeatsPerPlace));
			}
			for (int32 i = 0; i < SeatsArray->Num() && i < FMantlePlaceLimits::MaxSeatsPerPlace; ++i)
			{
				const FString Path = Index(TEXT("/seats"), i);
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				FMantleSeat Seat;
				if (!(*SeatsArray)[i].IsValid() || !(*SeatsArray)[i]->TryGetObject(Obj))
				{
					Ctx.Fail(Path, TEXT("expected an object"));
					Place.Seats.Add(MoveTemp(Seat));
					continue;
				}
				RequireNoUnknownKeys(Ctx, *Obj, { TEXT("entity"), TEXT("position"), TEXT("yaw"), TEXT("style") }, Path);
				if (RequireString(Ctx, *Obj, TEXT("entity"), Path, Seat.Entity) && !EntityIds.Contains(Seat.Entity))
				{
					Ctx.Fail(Join(Path, TEXT("entity")), FString::Printf(TEXT("'%s' does not name any entity in this place"), *Seat.Entity));
				}
				TArray<double> Position;
				if (ReadNumberArray(Ctx, *Obj, TEXT("position"), 3, Path, Position))
				{
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						RangeCheck(Ctx, Position[Axis], -FMantlePlaceLimits::MaxSeatOffset, FMantlePlaceLimits::MaxSeatOffset,
							Index(Join(Path, TEXT("position")), Axis));
					}
					Seat.Position = FVector(Position[0], Position[1], Position[2]);
				}
				double Yaw = 0.0;
				if (RequireNumber(Ctx, *Obj, TEXT("yaw"), Path, Yaw))
				{
					RangeCheck(Ctx, Yaw, -360.0, 360.0, Join(Path, TEXT("yaw")));
					Seat.Yaw = Yaw;
				}
				FString Style;
				if (RequireString(Ctx, *Obj, TEXT("style"), Path, Style) && !MantleParseSeatStyle(Style, Seat.Style))
				{
					Ctx.Fail(Join(Path, TEXT("style")), FString::Printf(TEXT("'%s' is not a seat style; the only one is 'bench'"), *Style));
				}
				Place.Seats.Add(MoveTemp(Seat));
			}
		}
	}
}

// A place the server accepted must not fail to load because an emoji counted as two.
int32 FMantlePlaceParser::CodePointLength(const FString& Value)
{
	int32 Length = 0;
	for (const TCHAR Char : Value)
	{
		if (!StringConv::IsLowSurrogate(Char))
		{
			++Length;
		}
	}
	return Length;
}

bool FMantlePlaceParser::ParseScatterProperties(const TSharedPtr<FJsonObject>& Properties, FMantleScatterParams& Out, TArray<FMantleParseError>& OutErrors)
{
	using namespace MantlePlaceParserPrivate;
	Out = FMantleScatterParams();
	if (!Properties.IsValid())
	{
		OutErrors.Add(FMantleParseError{ TEXT("/properties"), TEXT("expected an object") });
		return false;
	}
	FParseContext Ctx;
	ParseScatter(Ctx, Properties, TEXT("/properties"), Out);
	OutErrors.Append(Ctx.Errors);
	return Ctx.Errors.Num() == 0;
}

FMantleParseResult FMantlePlaceParser::ParseFromString(const FString& Json)
{
	return ParseFromString(Json, TArray<FString>());
}

FMantleParseResult FMantlePlaceParser::ParseFromString(const FString& Json, const TArray<FString>& DiskScriptPackages)
{
	return ParseFromString(Json, DiskScriptPackages, /*bAcceptDraftVehicleIds*/ false);
}

FMantleParseResult FMantlePlaceParser::ParseFromString(const FString& Json, const TArray<FString>& DiskScriptPackages, const bool bAcceptDraftVehicleIds)
{
	using namespace MantlePlaceParserPrivate;
	LLM_SCOPE_BYTAG(Mantle_PlaceParse);
	FMantleParseResult Result;
	FParseContext Ctx;
	Ctx.bAcceptDraftVehicleIds = bAcceptDraftVehicleIds;

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		Result.Errors.Add(FMantleParseError{ TEXT(""), TEXT("not valid JSON") });
		return Result;
	}

	FMantlePlace& Place = Result.Place;

	// Schema version is checked before anything else — a newer place must be refused
	// outright rather than partially understood.
	double Version = 0.0;
	if (!Root->TryGetNumberField(TEXT("schemaVersion"), Version))
	{
		Ctx.Fail(TEXT("/schemaVersion"), TEXT("required integer is missing"));
		Result.Errors = MoveTemp(Ctx.Errors);
		return Result;
	}

	Place.SchemaVersion = static_cast<int32>(Version);
	if (Place.SchemaVersion > MANTLE_PLACE_SCHEMA_VERSION)
	{
		Ctx.Fail(
			TEXT("/schemaVersion"),
			FString::Printf(
				TEXT("this place needs schema version %d; this client supports up to %d. Update Mantle to open it."),
				Place.SchemaVersion,
				MANTLE_PLACE_SCHEMA_VERSION));
		Result.Errors = MoveTemp(Ctx.Errors);
		return Result;
	}
	if (Place.SchemaVersion < 1)
	{
		Ctx.Fail(TEXT("/schemaVersion"), TEXT("must be at least 1"));
	}

	RequireNoUnknownKeys(
		Ctx, Root,
		{ TEXT("schemaVersion"), TEXT("placeId"), TEXT("revision"), TEXT("metadata"),
		  TEXT("settings"), TEXT("assets"), TEXT("entities"), TEXT("scripts"), TEXT("scriptApi"),
		  TEXT("uiDocuments"), TEXT("storage"), TEXT("avatarStorage"), TEXT("seats"), TEXT("localization"), TEXT("audience"), TEXT("cells"), TEXT("prefabs") },
		TEXT(""));

	RequireString(Ctx, Root, TEXT("placeId"), TEXT(""), Place.PlaceId);

	ReadRevision(Ctx, Root, Place);
	ReadMetadata(Ctx, Root, Place);
	ReadSettings(Ctx, Root, Place);
	ReadLocalization(Ctx, Root, Place);
	ReadAudience(Ctx, Root, Place);
	const bool bHasScriptApi = ReadScriptApi(Ctx, Root, Place);
	ReadAssets(Ctx, Root, Place);
	ReadCellsKey(Ctx, Root, Place);
	ReadEntities(Ctx, Root, Place);
	CheckInstanceTotal(Ctx, Place);
	CheckVoxelWorlds(Ctx, Place);
	CheckTerrains(Ctx, Place);
	ReadScripts(Ctx, Root, bHasScriptApi, Place);
	ReadUIDocuments(Ctx, Root, Place);
	ReadStorage(Ctx, Root, Place);
	ReadAvatarStorage(Ctx, Root, Place);
	CheckStorageItems(Ctx, DiskScriptPackages, Place);
	TSet<FString> EntityIds;
	TMap<FString, const FMantleEntity*> EntityById;
	CheckEntityIds(Ctx, Place, EntityIds, EntityById);
	ReadSeats(Ctx, Root, EntityIds, Place);
	CheckParentsExist(Ctx, Place, EntityIds);
	CheckInteractableReferences(Ctx, Place, EntityIds);
	CheckParentChains(Ctx, Place, EntityById);
	ReadPrefabs(Ctx, Root, EntityIds, Place);
	CheckCrowds(Ctx, Place, EntityById);
	CheckPhysicsTotal(Ctx, Place);
	CheckObjectBudgets(Ctx, Place);
	CheckScatterTotals(Ctx, Place);
	CheckConstraints(Ctx, Place, EntityById);

	Result.Errors = MoveTemp(Ctx.Errors);
	Result.bSuccess = Result.Errors.Num() == 0;
	return Result;
}

FMantleParseResult FMantlePlaceParser::ParseFromFile(const FString& FilePath)
{
	return ParseFromFile(FilePath, TArray<FString>(), /*bAcceptDraftVehicleIds*/ false);
}

FMantleParseResult FMantlePlaceParser::ParseFromFile(const FString& FilePath, const TArray<FString>& DiskScriptPackages, const bool bAcceptDraftVehicleIds)
{
	LLM_SCOPE_BYTAG(Mantle_PlaceParse);
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FilePath))
	{
		FMantleParseResult Result;
		Result.Errors.Add(FMantleParseError{ TEXT(""), FString::Printf(TEXT("could not read '%s'"), *FilePath) });
		return Result;
	}
	return ParseFromString(Json, DiskScriptPackages, bAcceptDraftVehicleIds);
}
