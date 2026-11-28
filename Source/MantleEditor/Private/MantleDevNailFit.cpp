// Copyright Joshua Eger. All Rights Reserved.
//
// Maintainer command: Mantle.Dev.NailFit <Nails> <AuthoringBody> <Directory> <avatar item id>... [quit]
// Measures and pictures nails on catalog avatars as the client fits them. Each avatar is resolved and downloaded through the
// fit preview (FMantleCosmeticPreviewSession::RequestAvatar: the creator's sign-in, the asset store), then the nails are fitted
// twice from the shape of AuthoringBody: the warp alone (what clients did before FMantleOverlayFit) and the warp followed by
// FMantleOverlayFit::Place (what they do now). For each, every piece's gap to the wearer's skin is measured (the lowest of its
// vertices' distances along the skin normal of the nearest wearer vertex; the authoring body's own gap is the baseline), logged as
// MANTLE_NAILFIT lines and written to <Directory>/nailfit.json. Pictures go through the catalog capture (FMantleCosmeticThumbnail,
// NailsSubject's framing, 30 settle frames): <avatar>_<before|after>_<view>.png, and the item's own catalog thumbnail,
// <Nails>_thumbnail.png. Saves and uploads nothing. With quit, the editor exits when done.
#include "MantleAvatarContract.h"
#include "MantleCatalogGarmentFit.h"
#include "MantleCosmeticItem.h"
#include "MantleCosmeticPreview.h"
#include "MantleCosmeticThumbnail.h"
#include "MantleGarmentFitter.h"
#include "MantleOverlayFit.h"
#include "MantlePng.h"
#include "MantleRuntimeSkeletalMeshBuilder.h"
#include "MantleSkinnedMesh.h"
#include "MantleAssetStore.h"

#include "Async/ParallelFor.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogMantleNailFit, Log, All);

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleDevNailFitPrivate
{
	/** Per piece of a fitted LOD: the lowest gap of its vertices to the skin (cm, negative under it) and its middle. */
	struct FPieceGap
	{
		float LowestCm = 0.0f;
		float HighestCm = 0.0f;
		FVector3f Center = FVector3f::ZeroVector;
	};

	TArray<FPieceGap> MeasureGaps(const FMantleSkinnedMeshLOD& Nails, TConstArrayView<FVector3f> SkinPositions, TConstArrayView<FVector3f> SkinNormals,
		TConstArrayView<int32> Piece, const int32 NumPieces)
	{
		TArray<FPieceGap> Gaps;
		Gaps.SetNum(NumPieces);
		TArray<int32> Counts;
		Counts.Init(0, NumPieces);
		for (FPieceGap& Gap : Gaps)
		{
			Gap.LowestCm = TNumericLimits<float>::Max();
			Gap.HighestCm = -TNumericLimits<float>::Max();
		}
		TArray<float> Distance;
		Distance.SetNumZeroed(Nails.NumVertices());
		ParallelFor(Nails.NumVertices(), [&](const int32 Vertex)
		{
			const FVector3f P = Nails.Positions[Vertex];
			int32 Best = 0;
			float BestSquared = TNumericLimits<float>::Max();
			for (int32 Skin = 0; Skin < SkinPositions.Num(); ++Skin)
			{
				const float DistSquared = FVector3f::DistSquared(P, SkinPositions[Skin]);
				if (DistSquared < BestSquared)
				{
					BestSquared = DistSquared;
					Best = Skin;
				}
			}
			Distance[Vertex] = FVector3f::DotProduct(P - SkinPositions[Best], SkinNormals[Best].GetSafeNormal());
		});
		for (int32 Vertex = 0; Vertex < Nails.NumVertices(); ++Vertex)
		{
			const int32 Index = Piece[Vertex];
			if (Index == INDEX_NONE)
			{
				continue;
			}
			Gaps[Index].LowestCm = FMath::Min(Gaps[Index].LowestCm, Distance[Vertex]);
			Gaps[Index].HighestCm = FMath::Max(Gaps[Index].HighestCm, Distance[Vertex]);
			Gaps[Index].Center += Nails.Positions[Vertex];
			++Counts[Index];
		}
		for (int32 Index = 0; Index < NumPieces; ++Index)
		{
			Gaps[Index].Center /= static_cast<float>(FMath::Max(1, Counts[Index]));
		}
		return Gaps;
	}

	TSharedRef<FJsonObject> Summarize(const TCHAR* Label, const FString& Wearer, TConstArrayView<FPieceGap> Gaps, TConstArrayView<FPieceGap> Baseline)
	{
		int32 Sunk = 0;
		int32 Floating = 0;
		float WorstOffCm = 0.0f;
		TArray<TSharedPtr<FJsonValue>> Pieces;
		for (int32 Index = 0; Index < Gaps.Num(); ++Index)
		{
			const float Off = Gaps[Index].LowestCm - (Baseline.IsValidIndex(Index) ? Baseline[Index].LowestCm : 0.05f);
			WorstOffCm = FMath::Max(WorstOffCm, FMath::Abs(Off));
			Sunk += Gaps[Index].LowestCm < -0.05f ? 1 : 0;
			Floating += Gaps[Index].LowestCm > 0.25f ? 1 : 0;
			TSharedRef<FJsonObject> Piece = MakeShared<FJsonObject>();
			Piece->SetNumberField(TEXT("lowestCm"), Gaps[Index].LowestCm);
			Piece->SetNumberField(TEXT("highestCm"), Gaps[Index].HighestCm);
			Piece->SetNumberField(TEXT("offFromAuthoredCm"), Off);
			Pieces.Add(MakeShared<FJsonValueObject>(Piece));
		}
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT %s %s pieces=%d sunk=%d floating=%d worstOffFromAuthoredCm=%.3f"),
			*Wearer, Label, Gaps.Num(), Sunk, Floating, WorstOffCm);
		TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetNumberField(TEXT("sunk"), Sunk);
		Out->SetNumberField(TEXT("floating"), Floating);
		Out->SetNumberField(TEXT("worstOffFromAuthoredCm"), WorstOffCm);
		Out->SetArrayField(TEXT("pieces"), Pieces);
		return Out;
	}

	bool SaveShot(const FMantleThumbnailSubject& Shot, const int32 Size, const FString& File)
	{
		TArray<FColor> Pixels;
		FString Error;
		if (!FMantleCosmeticThumbnail::Capture(Shot, Size, Pixels, Error) || !FFileHelper::SaveArrayToFile(FMantlePng::EncodeRGBA8(Size, Size, Pixels), *File))
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT picture %s failed: %s"), *File, *Error);
			return false;
		}
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT picture %s"), *File);
		return true;
	}

	/** Close-ups of the nails on a body: the catalog framing, then turned to each side and seen from the fingertips. */
	void SaveViews(USkeletalMesh* Nails, USkeletalMesh* Body, const FString& Prefix)
	{
		const FMantleThumbnailSubject Base = FMantleCosmeticThumbnail::NailsSubject(Nails, Body);
		const TPair<const TCHAR*, FRotator> Turns[] = {
			{ TEXT("catalog"), FRotator::ZeroRotator },
			{ TEXT("left"), FRotator(0.0, -40.0, 0.0) },
			{ TEXT("right"), FRotator(0.0, 40.0, 0.0) },
			{ TEXT("above"), FRotator(-35.0, 0.0, 0.0) },
			{ TEXT("below"), FRotator(30.0, 0.0, 0.0) },
		};
		for (const TPair<const TCHAR*, FRotator>& Turn : Turns)
		{
			FMantleThumbnailSubject Shot = Base;
			Shot.View = FRotator(FMath::Clamp(Base.View.Pitch + Turn.Value.Pitch, -85.0, 85.0), Base.View.Yaw + Turn.Value.Yaw, 0.0);
			Shot.SettleFrames = 30;
			SaveShot(Shot, 1024, FString::Printf(TEXT("%s_%s.png"), *Prefix, Turn.Key));
		}
	}

	/** One run: the inputs, the session and the avatars still to do. Lives until the ticker returns false. */
	struct FRun
	{
		TStrongObjectPtr<USkeletalMesh> Nails;
		TStrongObjectPtr<USkeletalMesh> Body;
		FString Directory;
		TArray<FString> Avatars;
		int32 Next = 0;
		bool bQuit = false;
		bool bWaiting = false;
		double Started = 0.0;
		FMantlePreviewGarment Garment;
		TSharedPtr<FMantleBodyShape> Shape;
		TArray<FSkeletalMaterial> Materials;
		TSharedPtr<FMantleCosmeticPreviewSession> Session;
		TSharedRef<FJsonObject> Report = MakeShared<FJsonObject>();
		TArray<TStrongObjectPtr<USkeletalMesh>> KeepAlive;
	};

	void Finish(FRun& Run)
	{
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		FJsonSerializer::Serialize(Run.Report, Writer);
		FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Run.Directory, TEXT("nailfit.json")));
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT done"));
		if (Run.bQuit)
		{
			FPlatformMisc::RequestExit(false, TEXT("Mantle.Dev.NailFit"));
		}
	}

	/** The avatar Run.Session shows is ready: fit, measure, picture. */
	void Measure(FRun& Run, const FString& AvatarId, USkeletalMesh* WearerMesh)
	{
		FMantleSkinnedMesh Wearer;
		FString Error;
		if (!FMantleSkinnedMesh::ExtractFromSkeletalMesh(WearerMesh, Wearer, &Error) || Wearer.LODs.Num() == 0
			|| Wearer.LODs[0].NumVertices() != Run.Shape->Positions.Num())
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: the wearer cannot be read at the reference topology (%s, %d vertices for %d)"), *AvatarId, *Error,
				Wearer.LODs.Num() > 0 ? Wearer.LODs[0].NumVertices() : 0, Run.Shape->Positions.Num());
			return;
		}
		const TSharedPtr<const FMantleWarpField> Field = FMantleCatalogGarmentFit::ComputeField(*Run.Shape, Wearer, Error);
		FMantleSkinnedMesh Before;
		if (!Field.IsValid() || !FMantleCatalogGarmentFit::Fit(*Run.Garment.Garment, *Field, Wearer, nullptr, Before, &Error))
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: the warp fit failed: %s"), *AvatarId, *Error);
			return;
		}
		FMantleSkinnedMesh After = Before;
		FMantleOverlayFitStats Stats;
		if (!FMantleOverlayFit::Place(*Run.Garment.Garment, Run.Shape->Positions, Wearer.LODs[0], After, &Stats, &Error))
		{
			UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: placing failed: %s"), *AvatarId, *Error);
			return;
		}
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT %s placed %d of %d pieces, patch error up to %.3f cm, scale %.3f to %.3f"), *AvatarId,
			Stats.NumPlaced, Stats.NumPieces, Stats.MaxPatchErrorCm, Stats.MinScale, Stats.MaxScale);

		const FMantleSkinnedMeshLOD& Source = Run.Garment.Garment->LODs[0];
		TArray<int32> Piece;
		const int32 NumPieces = FMantleOverlayFit::FindPieces(Source.Positions, Source.Indices, Piece);
		const FMantleSkinnedMeshLOD& SourceBody = Run.Garment.SourceBody->LODs[0];
		const TArray<FPieceGap> Baseline = MeasureGaps(Source, SourceBody.Positions, SourceBody.Normals, Piece, NumPieces);
		const TArray<FPieceGap> GapsBefore = MeasureGaps(Before.LODs[0], Wearer.LODs[0].Positions, Wearer.LODs[0].Normals, Piece, NumPieces);
		const TArray<FPieceGap> GapsAfter = MeasureGaps(After.LODs[0], Wearer.LODs[0].Positions, Wearer.LODs[0].Normals, Piece, NumPieces);
		float Moved = 0.0f;
		for (int32 Index = 0; Index < NumPieces; ++Index)
		{
			Moved = FMath::Max(Moved, FVector3f::Dist(GapsBefore[Index].Center, GapsAfter[Index].Center));
		}
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT %s the fix moves pieces by up to %.3f cm"), *AvatarId, Moved);
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetObjectField(TEXT("authored"), Summarize(TEXT("authored"), AvatarId, Baseline, Baseline));
		Entry->SetObjectField(TEXT("before"), Summarize(TEXT("before"), AvatarId, GapsBefore, Baseline));
		Entry->SetObjectField(TEXT("after"), Summarize(TEXT("after"), AvatarId, GapsAfter, Baseline));
		Entry->SetNumberField(TEXT("fixMovesUpToCm"), Moved);
		Entry->SetNumberField(TEXT("patchErrorCm"), Stats.MaxPatchErrorCm);
		Run.Report->SetObjectField(AvatarId, Entry);

		// Pictures: each fit built against the wearer as the client builds a garment, on the wearer's body.
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			FMantleSkinnedMeshBuildParams Params;
			Params.Skeleton = WearerMesh->GetSkeleton();
			Params.ReferencePose = &WearerMesh->GetRefSkeleton();
			Params.bAllowMissingHelperBones = true;
			Params.Materials = Run.Materials;
			USkeletalMesh* Built = FMantleRuntimeSkeletalMeshBuilder::Build(Pass == 0 ? Before : After, Params, &Error);
			if (!Built)
			{
				UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: building the %s fit failed: %s"), *AvatarId, Pass == 0 ? TEXT("before") : TEXT("after"), *Error);
				continue;
			}
			Run.KeepAlive.Emplace(Built);
			SaveViews(Built, WearerMesh, FPaths::Combine(Run.Directory, FString::Printf(TEXT("%s_%s"), *AvatarId, Pass == 0 ? TEXT("before") : TEXT("after"))));
		}
	}

	bool Tick(const TSharedRef<FRun>& Run)
	{
		Run->Session->Pump();
		if (Run->bWaiting)
		{
			const FMantlePreviewView& View = Run->Session->GetView();
			const FString& Id = Run->Avatars[Run->Next];
			if (View.State == EMantlePreviewState::Ready && View.Body)
			{
				Measure(*Run, Id, View.Body);
			}
			else if (View.State != EMantlePreviewState::Failed && FPlatformTime::Seconds() - Run->Started < 300.0)
			{
				return true;
			}
			else
			{
				UE_LOG(LogMantleNailFit, Warning, TEXT("MANTLE_NAILFIT %s: the avatar did not load: %s"), *Id, *View.Status);
			}
			Run->bWaiting = false;
			++Run->Next;
		}
		if (Run->Next >= Run->Avatars.Num())
		{
			Finish(*Run);
			return false;
		}
		Run->Session->RequestAvatar(FMantlePreviewTarget::Catalog(Run->Avatars[Run->Next]));
		Run->bWaiting = true;
		Run->Started = FPlatformTime::Seconds();
		return true;
	}

	void Start(const TArray<FString>& Args)
	{
		TArray<FString> Rest;
		bool bQuit = false;
		for (const FString& Arg : Args)
		{
			if (Arg.Equals(TEXT("quit"), ESearchCase::IgnoreCase))
			{
				bQuit = true;
			}
			else
			{
				Rest.Add(Arg);
			}
		}
		if (Rest.Num() < 3)
		{
			UE_LOG(LogMantleNailFit, Error, TEXT("Usage: Mantle.Dev.NailFit <Nails> <AuthoringBody> <Directory> <avatar item id>... [quit]"));
			return;
		}
		TSharedRef<FRun> Run = MakeShared<FRun>();
		Run->Nails.Reset(LoadObject<USkeletalMesh>(nullptr, *Rest[0]));
		Run->Body.Reset(LoadObject<USkeletalMesh>(nullptr, *Rest[1]));
		Run->Directory = Rest[2];
		Run->bQuit = bQuit;
		for (int32 Index = 3; Index < Rest.Num(); ++Index)
		{
			Run->Avatars.Add(Rest[Index]);
		}
		FString Error;
		const FMantleAvatarContract* Contract = FMantleAvatarContract::Get(&Error);
		if (!Run->Nails.IsValid() || !Run->Body.IsValid() || !Contract
			|| !FMantlePreviewGarment::FromAssets(Run->Nails.Get(), Run->Body.Get(), TEXT("nails"), *Contract, Run->Garment, Error))
		{
			UE_LOG(LogMantleNailFit, Error, TEXT("MANTLE_NAILFIT cannot start: %s"), Error.IsEmpty() ? TEXT("the nails or the body did not load") : *Error);
			if (bQuit)
			{
				FPlatformMisc::RequestExit(false, TEXT("Mantle.Dev.NailFit"));
			}
			return;
		}
		Run->Shape = MakeShared<FMantleBodyShape>(*Run->Garment.SourceShape);
		if (!Run->Shape->HasWeights() && !FMantleGarmentFitter::ComputeSourceWeights(*Run->Shape, Contract->WarpPointCount, Contract->TopologyVertexCount, &Error))
		{
			UE_LOG(LogMantleNailFit, Error, TEXT("MANTLE_NAILFIT the shape's weights failed: %s"), *Error);
			return;
		}
		Run->Materials = Run->Garment.Materials;
		IFileManager::Get().MakeDirectory(*Run->Directory, true);

		// The catalog thumbnail exactly as the upload makes it.
		FMantleThumbnailSubject Thumbnail = FMantleCosmeticThumbnail::NailsSubject(Run->Nails.Get(), Run->Body.Get());
		UE_LOG(LogMantleNailFit, Display, TEXT("MANTLE_NAILFIT thumbnail %s"), *Thumbnail.Describe);
		SaveShot(Thumbnail, 512, FPaths::Combine(Run->Directory, Run->Nails->GetName() + TEXT("_thumbnail.png")));
		SaveViews(Run->Nails.Get(), Run->Body.Get(), FPaths::Combine(Run->Directory, TEXT("authored")));

		FMantleCosmeticPreviewSettings Settings;
		Settings.SourceBodyMesh = Run->Body.Get();
		Run->Session = FMantleCosmeticPreviewSession::Create(Settings, MantleCosmetic::CreateApiResolver(), FMantleAssetStore::Get().AsShared());
		Run->Session->SetSourceMeshes(Run->Body.Get(), nullptr);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(Run); }), 0.0f);
	}

	FAutoConsoleCommand GMantleDevNailFitCommand(
		TEXT("Mantle.Dev.NailFit"),
		TEXT("Mantle.Dev.NailFit <Nails> <AuthoringBody> <Directory> <avatar item id>... [quit] -- fits the nails onto each catalog avatar as the client does, ")
		TEXT("before and after the skin-patch placement, measures each nail's gap to the skin (nailfit.json) and pictures them close up with the catalog capture. Saves and uploads nothing."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Start));
}
