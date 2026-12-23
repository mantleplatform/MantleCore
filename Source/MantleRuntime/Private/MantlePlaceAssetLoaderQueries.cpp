// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceAssets.h"

#include "MantleAnimClip.h"
#include "MantlePlaceAssetLoaderShared.h"
#include "MantleTerrainSurface.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodySetup.h"

namespace MantlePlaceAssetsPrivate
{
	/** Convex hulls of Body whose physics shape was cooked. */
	int32 CookedConvexHulls(const UBodySetup* Body)
	{
		int32 Cooked = 0;
		for (const FKConvexElem& Hull : Body->AggGeom.ConvexElems)
		{
			Cooked += Hull.GetChaosConvexMesh().IsValid() ? 1 : 0;
		}
		return Cooked;
	}

	/** Whether Body blocks anything: cooked triangles, or simple shapes that need no cooking or were cooked. */
	bool HasCookedCollision(const UBodySetup* Body)
	{
		return Body && (Body->TriMeshGeometries.Num() > 0 || Body->AggGeom.BoxElems.Num() > 0 || Body->AggGeom.SphereElems.Num() > 0
			|| Body->AggGeom.SphylElems.Num() > 0 || CookedConvexHulls(Body) > 0);
	}

	/** What Body's collision is, for the log: complex-as-simple triangles, or the simple shapes and the trace flag. */
	FString DescribeCookedCollision(const UBodySetup* Body)
	{
		if (!Body)
		{
			return TEXT("no body setup");
		}
		if (Body->CollisionTraceFlag == CTF_UseComplexAsSimple)
		{
			return FString::Printf(TEXT("%d triangle meshes"), Body->TriMeshGeometries.Num());
		}
		return FString::Printf(TEXT("simple: %d boxes, %d spheres, %d capsules, %d of %d convex hulls; complex queries on %s (%d triangle meshes)"),
			Body->AggGeom.BoxElems.Num(), Body->AggGeom.SphereElems.Num(), Body->AggGeom.SphylElems.Num(), CookedConvexHulls(Body),
			Body->AggGeom.ConvexElems.Num(), Body->CollisionTraceFlag == CTF_UseSimpleAsComplex ? TEXT("the simple shapes") : TEXT("the triangles"),
			Body->TriMeshGeometries.Num());
	}
}

bool FMantlePlaceAssets::CollidesAfterCook(const UBodySetup* Body)
{
	return MantlePlaceAssetsPrivate::HasCookedCollision(Body);
}

UStaticMesh* FMantlePlaceAssets::FindLiveMesh(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Mesh))
		{
			return GLiveSets[Index]->FindMesh(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded mesh no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

UMaterialInterface* FMantlePlaceAssets::FindLiveMaterial(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Material))
		{
			return GLiveSets[Index]->FindMaterial(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded material no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

USkeletalMesh* FMantlePlaceAssets::FindLiveSkeletalMesh(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::SkeletalMesh))
		{
			return GLiveSets[Index]->FindSkeletalMesh(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded skeletal mesh no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

TSharedPtr<const FMantleAnimClip> FMantlePlaceAssets::FindLiveClip(const FString& Id, FString& OutError, bool* bOutStillLoading)
{
	using namespace MantlePlaceAssetsPrivate;
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::AnimClip))
		{
			return GLiveSets[Index]->FindClip(Id, &OutError, bOutStillLoading);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded animation clip no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

bool FMantlePlaceAssets::IsLiveClip(const FString& Id)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::AnimClip))
		{
			return true;
		}
	}
	return false;
}

UMantleBuiltVehicle* FMantlePlaceAssets::FindLiveVehicle(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Vehicle))
		{
			return GLiveSets[Index]->FindVehicle(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded vehicle no loaded place prepared (the place must list it or park it)"), *Id);
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveVehicleState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Vehicle, OutError);
}

UMantleBuiltWeapon* FMantlePlaceAssets::FindLiveWeapon(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Weapon))
		{
			return GLiveSets[Index]->FindWeapon(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded weapon no loaded place prepared (the place must list it or spawn it)"), *Id);
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveWeaponState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Weapon, OutError);
}

UMantleBuiltWheel* FMantlePlaceAssets::FindLiveWheel(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Wheel))
		{
			return GLiveSets[Index]->FindWheel(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded wheel no loaded place prepared (the place must store it)"), *Id);
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveWheelState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Wheel, OutError);
}

TSharedPtr<const FMantleSoundData> FMantlePlaceAssets::FindLiveSound(const FString& Id, FString& OutError, bool* bOutStillLoading)
{
	using namespace MantlePlaceAssetsPrivate;
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Sound))
		{
			return GLiveSets[Index]->FindSound(Id, &OutError, bOutStillLoading);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded sound no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

bool FMantlePlaceAssets::WhenLiveSoundSettles(const FString& Id, TFunction<void(TSharedPtr<const FMantleSoundData> Sound, const FString& Error)> OnSettled)
{
	using namespace MantlePlaceAssetsPrivate;
	check(IsInGameThread());
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		FMantlePlaceAssets* Set = GLiveSets[Index];
		if (!Set->FindRecord(Id, EAssetKind::Sound))
		{
			continue;
		}
		FString Error;
		bool bStillLoading = false;
		TSharedPtr<const FMantleSoundData> Sound = Set->FindSound(Id, &Error, &bStillLoading);
		if (bStillLoading)
		{
			Set->SoundWaiters.FindOrAdd(Id).Add(MoveTemp(OnSettled));
			return false;
		}
		OnSettled(MoveTemp(Sound), Error);
		return true;
	}
	FString Error;
	OnSettled(FindLiveSound(Id, Error), Error);
	return true;
}

UTexture* FMantlePlaceAssets::FindLiveTexture(const FString& Id, const EMantleTextureRole Role, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	const FString Key = RecordKey(Id, EAssetKind::Texture, Role);
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (const FRecord* Record = GLiveSets[Index]->Records.Find(Key))
		{
			return Cast<UTexture>(GLiveSets[Index]->ObjectOf(Record, Id, EAssetKind::Texture, &OutError));
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded texture no loaded place prepared as a %s texture (FMantlePlaceAssets::Prepare runs before the place is built)"),
		*Id, RoleName(Role));
	return nullptr;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveTextureState(const FString& Id, const EMantleTextureRole Role, FString* OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	const FString Key = RecordKey(Id, EAssetKind::Texture, Role);
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (const FRecord* Record = GLiveSets[Index]->Records.Find(Key))
		{
			return GLiveSets[Index]->StateOf(*Record, OutError);
		}
	}
	if (OutError)
	{
		*OutError = FString::Printf(TEXT("uploaded texture '%s' was not downloaded for this place as a %s texture"), *Id, RoleName(Role));
	}
	return EMantleLiveAssetState::NotPrepared;
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveMeshState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Mesh, OutError);
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveMaterialState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::Material, OutError);
}

EMantleLiveAssetState FMantlePlaceAssets::GetLiveSkeletalMeshState(const FString& Id, FString* OutError)
{
	return LiveStateOf(Id, EAssetKind::SkeletalMesh, OutError);
}

EMantleLiveAssetState FMantlePlaceAssets::LiveStateOf(const FString& Id, const EAssetKind Kind, FString* OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (const FRecord* Record = GLiveSets[Index]->FindRecord(Id, Kind))
		{
			return GLiveSets[Index]->StateOf(*Record, OutError);
		}
	}
	// A place that streams its cells has the assets of the cells around the players only: one a script asks for that is in the place's manifest is fetched now.
	if (Kind == EAssetKind::Mesh || Kind == EAssetKind::Material)
	{
		if (const TSharedPtr<FMantlePlaceAssets> Streaming = GStreamingSet.Pin())
		{
			if (Streaming->OnDemandStateOf(Id, Kind) == EMantleLiveAssetState::Loading)
			{
				return EMantleLiveAssetState::Loading;
			}
		}
	}
	if (OutError)
	{
		*OutError = FString::Printf(TEXT("uploaded %s '%s' was not downloaded for this place"), KindName(Kind), *Id);
	}
	return EMantleLiveAssetState::NotPrepared;
}

EMantleLiveAssetState FMantlePlaceAssets::StateOf(const FRecord& Record, FString* OutError) const
{
	auto Failed = [OutError, &Record](const FString& Why)
	{
		if (OutError)
		{
			*OutError = FString::Printf(TEXT("uploaded %s '%s' %s"), KindName(Record.Kind), *Record.Id, *Why);
		}
		return EMantleLiveAssetState::Failed;
	};
	if (Record.bFailed)
	{
		return Failed(Record.Error);
	}
	const FBuild* Build = Record.Build.IsSet() ? Builds.Find(Record.Build.GetValue()) : nullptr;
	if (!Build)
	{
		// Still resolving (or resolving again after an expired URL); a completed set has nothing left to try, except a streaming one, which takes records after it completes.
		return (bCompleted && !bStreaming) ? Failed(TEXT("was never built")) : EMantleLiveAssetState::Loading;
	}
	if (Build->State == EBuildState::Failed)
	{
		return Failed(Build->Error);
	}
	if (Build->State == EBuildState::Ready && Build->Object)
	{
		return EMantleLiveAssetState::Ready;
	}
	return EMantleLiveAssetState::Loading;
}

TSharedPtr<const FMantleHeightfield> FMantlePlaceAssets::FindLiveHeightfield(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::Heightfield))
		{
			return GLiveSets[Index]->FindHeightfield(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded heightfield no loaded place prepared (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> FMantlePlaceAssets::FindLiveVoxelFile(const FString& Id, bool bTile, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	const EAssetKind Kind = bTile ? EAssetKind::VoxelTile : EAssetKind::VoxelWorld;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		const FMantlePlaceAssets& Set = *GLiveSets[Index];
		const FRecord* Record = Set.FindRecord(Id, Kind);
		if (!Record)
		{
			continue;
		}
		const FBuild* Build = Record->Build.IsSet() ? Set.Builds.Find(Record->Build.GetValue()) : nullptr;
		if (!Build || Build->State != EBuildState::Ready || !Build->VoxelFile.IsValid())
		{
			OutError = FString::Printf(TEXT("'%s' did not load: %s"), *Id, Build && !Build->Error.IsEmpty() ? *Build->Error : TEXT("it is not ready"));
			return nullptr;
		}
		return Build->VoxelFile;
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded %s no loaded place prepared"), *Id, bTile ? TEXT("block tile") : TEXT("VoxelWorldData"));
	return nullptr;
}

TSharedPtr<const FMantleTerrainWeights> FMantlePlaceAssets::FindLiveTerrainWeights(const FString& Id, FString& OutError)
{
	using namespace MantlePlaceAssetsPrivate;
	for (int32 Index = GLiveSets.Num() - 1; Index >= 0; --Index)
	{
		if (GLiveSets[Index]->FindRecord(Id, EAssetKind::TerrainWeights))
		{
			return GLiveSets[Index]->FindTerrainWeights(Id, &OutError);
		}
	}
	OutError = FString::Printf(TEXT("'%s' is an uploaded weightmap no loaded place prepared for its surfaces (FMantlePlaceAssets::Prepare runs before the place is built)"), *Id);
	return nullptr;
}

int64 FMantlePlaceAssets::GetLiveTextureBytes()
{
	int64 Bytes = 0;
	for (const FMantlePlaceAssets* Set : MantlePlaceAssetsPrivate::GLiveSets)
	{
		Bytes += Set->HeldTextureBytes;
	}
	return Bytes;
}

// ---- Lookups ------------------------------------------------------------------------------------------

const FMantlePlaceAssets::FRecord* FMantlePlaceAssets::FindRecord(const FString& Id, const EAssetKind Kind) const
{
	return Records.Find(RecordKey(Id, Kind, EMantleTextureRole::Color));
}

UObject* FMantlePlaceAssets::FindObject(const FString& Id, const EAssetKind Kind, FString* OutError) const
{
	return ObjectOf(FindRecord(Id, Kind), Id, Kind, OutError);
}

UObject* FMantlePlaceAssets::ObjectOf(const FRecord* Record, const FString& Id, const EAssetKind Kind, FString* OutError) const
{
	auto Fail = [OutError](const FString& Error) -> UObject*
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded %ss"), *Id, KindName(Kind)));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded %s '%s' %s"), KindName(Kind), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded %s '%s' %s"), KindName(Kind), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->Object)
	{
		return Fail(FString::Printf(TEXT("uploaded %s '%s' is still loading"), KindName(Kind), *Id));
	}
	return Build->Object.Get();
}

UStaticMesh* FMantlePlaceAssets::FindMesh(const FString& Id, FString* OutError) const
{
	return Cast<UStaticMesh>(FindObject(Id, EAssetKind::Mesh, OutError));
}

UMaterialInterface* FMantlePlaceAssets::FindMaterial(const FString& Id, FString* OutError) const
{
	return Cast<UMaterialInterface>(FindObject(Id, EAssetKind::Material, OutError));
}

USkeletalMesh* FMantlePlaceAssets::FindSkeletalMesh(const FString& Id, FString* OutError) const
{
	return Cast<USkeletalMesh>(FindObject(Id, EAssetKind::SkeletalMesh, OutError));
}

TSharedPtr<const FMantleAnimClip> FMantlePlaceAssets::FindClip(const FString& Id, FString* OutError, bool* bOutStillLoading) const
{
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleAnimClip>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::AnimClip);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded animation clips"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build && !bCompleted)
	{
		// Still resolving: the set has not finished, so it may yet arrive (StateOf's rule).
		if (bOutStillLoading)
		{
			*bOutStillLoading = true;
		}
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' is still loading"), *Id));
	}
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' %s"), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->Clip.IsValid())
	{
		if (bOutStillLoading && Build->State != EBuildState::Ready)
		{
			*bOutStillLoading = true;
		}
		return Fail(FString::Printf(TEXT("uploaded animation clip '%s' is still loading"), *Id));
	}
	return Build->Clip;
}

TSharedPtr<const FMantleHeightfield> FMantlePlaceAssets::FindHeightfield(const FString& Id, FString* OutError) const
{
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleHeightfield>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::Heightfield);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded heightfields"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded heightfield '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded heightfield '%s' %s"), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->Heightfield.IsValid())
	{
		return Fail(FString::Printf(TEXT("uploaded heightfield '%s' is still loading"), *Id));
	}
	return Build->Heightfield;
}

TSharedPtr<const FMantleTerrainWeights> FMantlePlaceAssets::FindTerrainWeights(const FString& Id, FString* OutError) const
{
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleTerrainWeights>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::TerrainWeights);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded weightmaps read for surfaces"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded weightmap '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (!Build || Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded weightmap '%s' %s"), *Id, Build ? *Build->Error : TEXT("was never built")));
	}
	if (Build->State != EBuildState::Ready || !Build->TerrainWeights.IsValid())
	{
		return Fail(FString::Printf(TEXT("uploaded weightmap '%s' is still loading"), *Id));
	}
	return Build->TerrainWeights;
}

UMantleBuiltVehicle* FMantlePlaceAssets::FindVehicle(const FString& Id, FString* OutError) const
{
	return Cast<UMantleBuiltVehicle>(FindObject(Id, EAssetKind::Vehicle, OutError));
}

UMantleBuiltWeapon* FMantlePlaceAssets::FindWeapon(const FString& Id, FString* OutError) const
{
	return Cast<UMantleBuiltWeapon>(FindObject(Id, EAssetKind::Weapon, OutError));
}

UMantleBuiltWheel* FMantlePlaceAssets::FindWheel(const FString& Id, FString* OutError) const
{
	return Cast<UMantleBuiltWheel>(FindObject(Id, EAssetKind::Wheel, OutError));
}

TSharedPtr<const FMantleSoundData> FMantlePlaceAssets::FindSound(const FString& Id, FString* OutError, bool* bOutStillLoading) const
{
	if (bOutStillLoading)
	{
		*bOutStillLoading = false;
	}
	auto Fail = [OutError](const FString& Error) -> TSharedPtr<const FMantleSoundData>
	{
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	};
	const FRecord* Record = FindRecord(Id, EAssetKind::Sound);
	if (!Record)
	{
		return Fail(FString::Printf(TEXT("'%s' is not among this place's uploaded sounds"), *Id));
	}
	if (Record->bFailed)
	{
		return Fail(FString::Printf(TEXT("uploaded sound '%s' %s"), *Id, *Record->Error));
	}
	const FBuild* Build = Record->Build.IsSet() ? Builds.Find(Record->Build.GetValue()) : nullptr;
	if (Build && Build->State == EBuildState::Failed)
	{
		return Fail(FString::Printf(TEXT("uploaded sound '%s' %s"), *Id, *Build->Error));
	}
	if (!Build || Build->State != EBuildState::Ready)
	{
		// Not resolved yet, or on its way: the builder binds it when it arrives.
		if (bOutStillLoading)
		{
			*bOutStillLoading = true;
		}
		return Fail(FString::Printf(TEXT("uploaded sound '%s' is still loading"), *Id));
	}
	if (!Build->Sound.IsValid())
	{
		return Fail(FString::Printf(TEXT("uploaded sound '%s' has no samples"), *Id));
	}
	return Build->Sound;
}
