// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "UObject/Object.h"
#include "MantleMeshCollisionSource.generated.h"

class UBodySetup;

/**
 * The collision of a mesh that was built without it: a body setup whose triangles come from here and not from a mesh's render data, so a mesh already drawn can be made solid
 * without being built again (FMantleRuntimeStaticMeshBuilder::MakeCollisionBody and AttachCollisionBody). It is the body's outer: after the attach the mesh holds the body, the body
 * holds this, and this holds the body the mesh had before.
 */
UCLASS(Transient)
class MANTLERUNTIME_API UMantleMeshCollisionSource : public UObject, public IInterface_CollisionDataProvider
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<UBodySetup> Body;

	/** The mesh's first body, kept for as long as the new one: a scene proxy made before the attach still points at it (debug collision drawing reads it). */
	UPROPERTY()
	TObjectPtr<UBodySetup> ReplacedBody;

	/** The triangles the body will be cooked from: FMantlePreparedCollision's. Before the cook is started. */
	void SetTriangles(TArray<FVector3f>&& InVertices, TArray<FTriIndices>&& InIndices, TArray<uint16>&& InMaterials);

	/** Hands the triangles over, once: the engine asks once per cook, and they are not held twice. */
	virtual bool GetPhysicsTriMeshData(FTriMeshCollisionData* CollisionData, bool InUseAllTriData) override;

	/** False when there are no triangles, or they have been handed over. */
	virtual bool ContainsPhysicsTriMeshData(bool InUseAllTriData) const override;

	virtual void BeginDestroy() override;

private:
	TArray<FVector3f> Vertices;
	TArray<FTriIndices> Indices;
	TArray<uint16> Materials;
};
