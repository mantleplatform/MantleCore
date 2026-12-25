// Copyright Joshua Eger. All Rights Reserved.
#include "MantleMeshCollisionSource.h"

#include "PhysicsEngine/BodySetup.h"

void UMantleMeshCollisionSource::SetTriangles(TArray<FVector3f>&& InVertices, TArray<FTriIndices>&& InIndices, TArray<uint16>&& InMaterials)
{
	Vertices = MoveTemp(InVertices);
	Indices = MoveTemp(InIndices);
	Materials = MoveTemp(InMaterials);
}

bool UMantleMeshCollisionSource::GetPhysicsTriMeshData(FTriMeshCollisionData* CollisionData, bool InUseAllTriData)
{
	if (!ContainsPhysicsTriMeshData(InUseAllTriData))
	{
		return false;
	}
	CollisionData->Vertices = MoveTemp(Vertices);
	CollisionData->Indices = MoveTemp(Indices);
	CollisionData->MaterialIndices = MoveTemp(Materials);
	// As UStaticMesh says of its own triangles.
	CollisionData->bFlipNormals = true;
	return true;
}

bool UMantleMeshCollisionSource::ContainsPhysicsTriMeshData(bool InUseAllTriData) const
{
	return Vertices.Num() > 0 && Indices.Num() > 0;
}

void UMantleMeshCollisionSource::BeginDestroy()
{
	if (Body)
	{
		Body->AbortPhysicsMeshAsyncCreation();
	}
	Super::BeginDestroy();
}
