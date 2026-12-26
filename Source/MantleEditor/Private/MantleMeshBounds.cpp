// Copyright Joshua Eger. All Rights Reserved.
#include "MantleMeshBounds.h"

#include "MantlePlaceExporter.h"
#include "MantlePlaceValidator.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "EngineUtils.h"
#include "StaticMeshResources.h"

// Named, not anonymous: MantleEditor builds as a unity build.
namespace MantleMeshBoundsPrivate
{
	/**
	 * The size of what Mesh's LOD 0 draws with its bounds extension, as UStaticMesh::CalculateExtendedBounds makes it. False without triangles.
	 * Only the points a triangle uses: a fast build keeps the ones that are left over when triangles were deleted, and they can lie meters off.
	 */
	bool MeasurePoints(const UStaticMesh* Mesh, FBoxSphereBounds& Out)
	{
		const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
		if (!RenderData || RenderData->LODResources.Num() == 0)
		{
			return false;
		}
		const FPositionVertexBuffer& Positions = RenderData->LODResources[0].VertexBuffers.PositionVertexBuffer;
		const FIndexArrayView Indices = RenderData->LODResources[0].IndexBuffer.GetArrayView();
		if (Positions.GetNumVertices() == 0 || !Positions.GetVertexData() || Indices.Num() == 0)
		{
			return false;
		}
		FBox Box(ForceInit);
		for (int32 Index = 0; Index < Indices.Num(); ++Index)
		{
			if (Indices[Index] >= Positions.GetNumVertices())
			{
				return false;
			}
			Box += FVector(Positions.VertexPosition(Indices[Index]));
		}
		const FVector& Negative = Mesh->GetNegativeBoundsExtension();
		const FVector& Positive = Mesh->GetPositiveBoundsExtension();
		if (!Negative.IsZero() || !Positive.IsZero())
		{
			Box = FBox(Box.Min - Negative, Box.Max + Positive);
			Out = FBoxSphereBounds(Box); // the engine's radius for an extended box: its half diagonal
			return true;
		}
		Out = FBoxSphereBounds(Box);
		double RadiusSquared = 0.0;
		for (int32 Index = 0; Index < Indices.Num(); ++Index)
		{
			RadiusSquared = FMath::Max(RadiusSquared, FVector::DistSquared(FVector(Positions.VertexPosition(Indices[Index])), Out.Origin));
		}
		Out.SphereRadius = FMath::Sqrt(RadiusSquared);
		return true;
	}

	/** "400 x 20 x 300 cm", or that a number is not one. */
	FString DescribeSize(const FBoxSphereBounds& Bounds)
	{
		if (!FMantleMeshBounds::IsPossible(Bounds) && !Bounds.BoxExtent.IsZero())
		{
			return TEXT("a size no mesh can have");
		}
		const FVector Size = Bounds.BoxExtent * 2.0;
		return FString::Printf(TEXT("%.0f x %.0f x %.0f cm"), Size.X, Size.Y, Size.Z);
	}
}

bool FMantleMeshBounds::IsPossible(const FBoxSphereBounds& Bounds)
{
	// ContainsNaN is also true for an infinite number.
	return !Bounds.ContainsNaN() && Bounds.BoxExtent.GetMin() >= 0.0 && Bounds.SphereRadius > 0.0 && !Bounds.BoxExtent.IsZero()
		&& Bounds.BoxExtent.GetMax() <= UE_LARGE_WORLD_MAX && Bounds.SphereRadius <= UE_LARGE_WORLD_MAX && Bounds.Origin.GetAbsMax() <= UE_LARGE_WORLD_MAX;
}

bool FMantleMeshBounds::Fits(const FBoxSphereBounds& Saved, const FBoxSphereBounds& Points)
{
	if (!IsPossible(Saved))
	{
		return false;
	}
	const double Margin = FMath::Max(1.0, Points.BoxExtent.GetMax() * 2.0 * 0.01);
	const FBox SavedBox = Saved.GetBox();
	const FBox PointsBox = Points.GetBox();
	return SavedBox.Min.Equals(PointsBox.Min, Margin) && SavedBox.Max.Equals(PointsBox.Max, Margin)
		&& Saved.SphereRadius >= Saved.BoxExtent.GetMax() - Margin && Saved.SphereRadius <= Saved.BoxExtent.Size() + Margin;
}

FBoxSphereBounds FMantleMeshBounds::Of(const UStaticMesh* Mesh, bool* bOutCorrected)
{
	if (bOutCorrected)
	{
		*bOutCorrected = false;
	}
	if (!Mesh)
	{
		return FBoxSphereBounds(ForceInit);
	}
	const FBoxSphereBounds Saved = Mesh->GetBounds();
	if (!Mesh->bDoFastBuild && IsPossible(Saved))
	{
		return Saved;
	}
	FBoxSphereBounds Points(ForceInit);
	// Points that measure no size (all in one place) say nothing about the saved one.
	if (!MantleMeshBoundsPrivate::MeasurePoints(Mesh, Points) || !IsPossible(Points) || Fits(Saved, Points))
	{
		return Saved;
	}
	if (bOutCorrected)
	{
		*bOutCorrected = true;
	}
	return Points;
}

FBox FMantleMeshBounds::WorldBox(const UStaticMeshComponent* Component, const FBox& Saved)
{
	bool bCorrected = false;
	const FBoxSphereBounds Local = Of(Component ? Component->GetStaticMesh() : nullptr, &bCorrected);
	if (!bCorrected)
	{
		return Saved;
	}
	const FBox Box = Local.GetBox();
	const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Component);
	if (!Instanced)
	{
		return Box.TransformBy(Component->GetComponentTransform());
	}
	FBox World(ForceInit);
	for (int32 Index = 0; Index < Instanced->GetInstanceCount(); ++Index)
	{
		FTransform Instance;
		if (Instanced->GetInstanceTransform(Index, Instance, /*bWorldSpace*/ true))
		{
			World += Box.TransformBy(Instance);
		}
	}
	return World;
}

void FMantleMeshBounds::CheckLevel(UWorld* World, TArray<FMantleValidationIssue>& OutIssues)
{
	if (!World)
	{
		return;
	}
	TSet<const UStaticMesh*> Seen;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		const AActor* Actor = *It;
		if (!IsValid(Actor) || Actor->IsEditorOnly() || FMantlePlaceExporter::IsEngineInfrastructure(Actor) || FMantlePlaceExporter::IsProvidedByMantle(Actor))
		{
			continue;
		}
		TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
		for (const UStaticMeshComponent* Component : Components)
		{
			const UStaticMesh* Mesh = Component && !Component->IsEditorOnly() ? Component->GetStaticMesh() : nullptr;
			bool bSeen = !Mesh;
			if (Mesh)
			{
				Seen.Add(Mesh, &bSeen);
			}
			if (bSeen)
			{
				continue;
			}
			bool bCorrected = false;
			const FBoxSphereBounds Points = Of(Mesh, &bCorrected);
			if (bCorrected)
			{
				OutIssues.Add({ EMantleIssueSeverity::Warning, Actor->GetActorNameOrLabel(),
					FString::Printf(TEXT("Mesh '%s' has the wrong size saved in it (%s; its shape is %s)."), *Mesh->GetName(),
						*MantleMeshBoundsPrivate::DescribeSize(Mesh->GetBounds()), *MantleMeshBoundsPrivate::DescribeSize(Points)),
					TEXT("It publishes with the size of its shape. The editor still uses the wrong one and can hide the mesh too soon: import the mesh again, or build it again with Fast Build off if a script made it.") });
			}
		}
	}
}
