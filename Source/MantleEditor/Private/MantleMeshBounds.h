// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

class UStaticMesh;
class UStaticMeshComponent;
class UWorld;
struct FMantleValidationIssue;

/**
 * A mesh's size as publishing uses it: the one saved in the mesh, or the size of its points when the saved one is wrong. Its points
 * are those its LOD 0 triangles use; a point no triangle uses is never seen and never counts.
 *
 * A mesh made with Unreal's fast build option (the default of BuildFromStaticMeshDescriptions in Blueprint and Python) keeps the option
 * in its file (UStaticMesh::bDoFastBuild). When the engine builds such a mesh again it takes a path that never sets the render data's
 * bounds (UE 5.8 StaticMesh.cpp, FStaticMeshRenderData::Cache), and UStaticMesh::CalculateExtendedBounds saves whatever that memory
 * held: zero, a random number or an impossible one. Published as it is, a zero size makes a wall small clutter that is gone past
 * 60 m, and a huge one keeps the piece loaded for the whole place.
 */
struct FMantleMeshBounds
{
	/**
	 * Mesh's bounds, its Positive and Negative Bounds Extension in them. The saved ones, untouched, unless they are wrong:
	 *  - only a mesh with the fast build option, or a saved size no mesh can have (IsPossible), is looked at any closer;
	 *  - its saved size is wrong when it does not fit its LOD 0 points (Fits).
	 * bOutCorrected says whether the points' size was returned. A mesh whose points cannot be read keeps its saved size.
	 */
	static FBoxSphereBounds Of(const UStaticMesh* Mesh, bool* bOutCorrected = nullptr);

	/** Component's box in the world: Saved (what the caller read from the component), or its mesh's points' where the saved size is wrong. */
	static FBox WorldBox(const UStaticMeshComponent* Component, const FBox& Saved);

	/** A size a mesh with points can have: every number finite, none negative, not all zero, no bigger than Unreal's largest world. */
	static bool IsPossible(const FBoxSphereBounds& Bounds);

	/**
	 * Whether Saved is the size of points that measure Points: each side of the box within a margin of theirs, and the sphere's radius
	 * between the box's longest half side and its half diagonal, within the same margin. The margin is 1 cm, or 1% of the points'
	 * longest side when that is more.
	 */
	static bool Fits(const FBoxSphereBounds& Saved, const FBoxSphereBounds& Points);

	/** Check and Publish: a warning for each mesh of World whose saved size is wrong, each mesh once, named by the first actor that has it. */
	static void CheckLevel(UWorld* World, TArray<FMantleValidationIssue>& OutIssues);
};
