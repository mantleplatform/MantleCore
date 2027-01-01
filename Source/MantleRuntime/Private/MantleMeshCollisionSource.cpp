// Copyright Joshua Eger. All Rights Reserved.
#include "MantleMeshCollisionSource.h"

#include "Algo/BinarySearch.h"
#include "PhysicsEngine/BodySetup.h"

void UMantleMeshCollisionSource::SetTriangles(TArray<FVector3f>&& InVertices, TArray<FTriIndices>&& InIndices, TArray<uint16>&& InMaterials)
{
	Vertices = MoveTemp(InVertices);
	Indices = MoveTemp(InIndices);
	Materials = MoveTemp(InMaterials);
	MaterialRuns.Reset();
	FaceCount = Materials.Num();
	for (int32 Face = 0; Face < FaceCount; ++Face)
	{
		if (MaterialRuns.IsEmpty() || MaterialRuns.Last().Value != Materials[Face])
		{
			MaterialRuns.Emplace(Face, Materials[Face]);
		}
	}
}

int32 UMantleMeshCollisionSource::GetMaterialOfFace(const int32 Face) const
{
	if (Face < 0 || Face >= FaceCount)
	{
		return INDEX_NONE;
	}
	const int32 After = Algo::UpperBoundBy(MaterialRuns, Face, [](const TPair<int32, uint16>& Run) { return Run.Key; });
	return MaterialRuns[After - 1].Value;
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
