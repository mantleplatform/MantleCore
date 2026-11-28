// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleSkinnedMesh.h"

/** What FMantleOverlayFit::Place did, for the log and the tests. */
struct FMantleOverlayFitStats
{
	/** Separate pieces (welded shells) over every LOD: a nail, a gem on a nail. */
	int32 NumPieces = 0;

	/** Pieces moved by their skin patch; the others had no patch (nothing of the body within reach) and keep the warp. */
	int32 NumPlaced = 0;

	/** The largest root-mean-square distance between a patch carried by its piece's move and the wearer's patch (cm): how well one move fits the skin there. */
	float MaxPatchErrorCm = 0.0f;

	/** The smallest and the largest size change of a placed piece (1 keeps its size). */
	float MinScale = 1.0f;
	float MaxScale = 1.0f;
};

/**
 * Nails (an overlay slot) on the wearer: each piece is carried by the patch of skin under it, not by the whole-body warp.
 *
 * A nail is a centimeter across and sits half a millimeter above its fingertip. The warp field the client fits garments
 * with is an RBF over a few hundred points of the whole body, centimeters apart, so between a body and a wearer with
 * other hands it lands nails off their fingertips (sunk, floating, or down the finger). Both bodies share Mantle's
 * reference topology, so the skin under a nail on the body it was authored on is the same vertices on the wearer.
 *
 * Per piece (connected triangles, welded where two vertices share a position): the patch is the body's vertices
 * connected to the one closest to the piece's middle, within the piece's radius plus PatchMarginCm of it (one fingertip,
 * not the finger beside it). The best similarity (rotation, uniform scale, translation; Umeyama's least squares) from
 * the patch on the source body to the same vertices on the wearer moves the piece: its shape is kept, it turns with the
 * fingertip, and it grows or shrinks with it (clamped to MinScale..MaxScale). Normals and tangents turn with it.
 *
 * Pure over arrays; may run on any thread.
 */
class MANTLERUNTIME_API FMantleOverlayFit
{
public:
	/** The patch reaches this much past the piece's own radius (cm): the whole fingertip under a nail. */
	static constexpr float PatchMarginCm = 1.0f;

	/** Fewer patch vertices than this leave the piece where the warp put it. */
	static constexpr int32 MinPatchVertices = 4;

	/** A piece is never scaled past these. */
	static constexpr float MinScale = 0.5f;
	static constexpr float MaxScale = 2.0f;

	/** Two vertices closer than this are one (cm): a piece split along a UV seam stays one piece. */
	static constexpr float WeldCm = 0.001f;

	/**
	 * The pieces of a triangle list: OutPiece gets each vertex's piece (0 up), INDEX_NONE for a vertex no triangle uses.
	 * Vertices within WeldCm of each other join. Returns the number of pieces. Pure (tested).
	 */
	static int32 FindPieces(TConstArrayView<FVector3f> Positions, TConstArrayView<uint32> Indices, TArray<int32>& OutPiece);

	/**
	 * The similarity that best takes From onto To (equal counts, at least three points not on a line): To ~ Scale * Rotation * (From - FromCenter) + ToCenter.
	 * False when the points are too few or degenerate. Pure (tested).
	 */
	static bool Similarity(TConstArrayView<FVector3f> From, TConstArrayView<FVector3f> To, FQuat4f& OutRotation, float& OutScale,
		FVector3f& OutFromCenter, FVector3f& OutToCenter, float* OutErrorCm = nullptr);

	/**
	 * Moves InOutFitted (Garment after the warp fit: same LODs and vertices) as the class comment says. Garment is the
	 * item as uploaded, in SourceBody's space; SourceBody is the shape it was uploaded with (the reference topology's
	 * positions); Wearer is the wearer's LOD0 at the same topology, in the space InOutFitted is in. False with why when the
	 * counts disagree; pieces without a patch are left as they were.
	 */
	static bool Place(const FMantleSkinnedMesh& Garment, TConstArrayView<FVector3f> SourceBody, const FMantleSkinnedMeshLOD& Wearer,
		FMantleSkinnedMesh& InOutFitted, FMantleOverlayFitStats* OutStats = nullptr, FString* OutError = nullptr);
};
