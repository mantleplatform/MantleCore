// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleSkinnedMesh.h"

struct FMeshDescription;
struct FReferenceSkeleton;
class USkeletalMesh;

/** What FMantleNailSeating::Seat did, for the log, the notes and the tests. */
struct FMantleNailSeatingResult
{
	/** Separate pieces (connected shells) of the nail mesh with at least one triangle. */
	int32 NumIslands = 0;

	/** Islands moved to the seat; the others had no vertex within the search of the body. */
	int32 NumSeated = 0;

	/** The farthest any vertex moved in total (cm). */
	float MaxMoveCm = 0.0f;

	/** After the last pass, over the seated islands: the lowest and the highest of their closest vertices' clearance (cm, negative under the skin). */
	float LowestClearanceCm = 0.0f;
	float HighestClearanceCm = 0.0f;
};

/** A fingertip measured on a skin, in one pose: where the finger ends, the way it points, and how thick it is there. */
struct FMantleFingertip
{
	/** On the finger's axis, level with its farthest skin (cm). */
	FVector3f Tip = FVector3f::ZeroVector;

	/** From the parent joint to the distal joint (unit). */
	FVector3f Axis = FVector3f::ForwardVector;

	/** The median distance of the distal segment's skin from the axis (cm). */
	float RadiusCm = 0.0f;

	/** The distal joint (cm): the tip's distance from it along Axis is the fingertip's length. */
	FVector3f Joint = FVector3f::ZeroVector;

	/** The skin of the last two finger segments (vertices bound mainly to the distal bone or its parent) and its triangles, for ReshapeOntoFingertip. */
	TArray<FVector3f> SkinPositions;
	TArray<uint32> SkinIndices;
};

/** The fingertips a nail pack was authored on (From, carried onto the target's pose) and the target body's own (To), by distal bone name. */
struct FMantleNailFingertips
{
	TMap<FName, FMantleFingertip> From;
	TMap<FName, FMantleFingertip> To;

	/** For the log and the notes: the mesh From was measured on. */
	FString FromName;
};

/** What FMantleNailSeating::MatchFingertipsMeshDescription did. */
struct FMantleFingertipMatchResult
{
	int32 NumIslands = 0;
	/** Islands moved: their strongest bone has a fingertip on both sides. */
	int32 NumMatched = 0;
	/** Of those, the islands reshaped onto the body's nail bed (ReshapeOntoFingertip); the rest were moved whole (MoveBetweenFingertips). */
	int32 NumReshaped = 0;
	float MaxMoveCm = 0.0f;
	float MinScale = 1.0f;
	float MaxScale = 1.0f;
};

/**
 * #740: seats shaped nails on the reference body they were refitted onto. A nail pack authored without the body (or
 * placed by its bones alone) lands sunk into the fingertips, and the warp-only fit every wearer
 * gets carries that placement unchanged, so it has to be right on the authoring body.
 *
 * Per island (a connected shell, one nail): its normal is the smallest principal axis of its vertices, flipped to
 * point away from the skin (against the mean oriented normal of the body triangles under it); the island is
 * translated rigidly along it until its closest vertex sits SeatCm above the body. Three passes, as the body under
 * the island changes as it moves. Not along the fingertip's surface normal: that slides nails off the top of
 * the finger. A rigid move keeps each nail's shape exactly.
 *
 * Pure over arrays except ReadBodySurface and SeatMeshDescription; may run on any thread.
 */
class MANTLEEDITOR_API FMantleNailSeating
{
public:
	/** The closest vertex of a seated nail is this far above the body (cm). */
	static constexpr float SeatCm = 0.05f;

	/** Passes. */
	static constexpr int32 Passes = 3;

	/** Vertices further than this from the body do not steer the move (cm); a nail is within a centimeter of its fingertip. */
	static constexpr float SearchCm = 10.0f;

	/**
	 * A nail carried onto the body by its finger bone (FMantleRefitPlan::bOnBones) is seated by at most this much (cm);
	 * more says it is not bound to the finger it sits on.
	 */
	static constexpr float MaxSeatMoveCm = 2.0f;

	/**
	 * The connected shells of a triangle list: OutIsland gets each vertex's island (0 up), INDEX_NONE for a vertex no
	 * triangle uses. Returns the number of islands. Pure (tested).
	 */
	static int32 FindIslands(TConstArrayView<uint32> Indices, int32 NumVertices, TArray<int32>& OutIsland);

	/** The unit direction of least spread of Points (the smallest principal axis); zero for fewer than three points. Pure (tested). */
	static FVector3f ThinAxis(TConstArrayView<FVector3f> Points);

	/**
	 * Moves Positions (the nail mesh's vertices, Indices its triangles) as the class comment says over Body. False
	 * with why on bad inputs. Pure (tested).
	 */
	static bool Seat(TArray<FVector3f>& Positions, TConstArrayView<uint32> Indices, const FMantleSkinnedMeshLOD& Body,
		FMantleNailSeatingResult& Out, FString& OutError);

	/** One LOD's mesh description seated over Body (vertex positions only). */
	static bool SeatMeshDescription(FMeshDescription& Mesh, const FMantleSkinnedMeshLOD& Body, FMantleNailSeatingResult& Out, FString& OutError);

	/**
	 * LOD LODIndex of Body as a surface (positions, normals, triangles) from its mesh description, else its imported
	 * model. False with why when it has neither. Editor data; game thread.
	 */
	static bool ReadBodySurface(const USkeletalMesh& Body, int32 LODIndex, FMantleSkinnedMeshLOD& Out, FString& OutError);

	/**
	 * Carried by its finger bone, a nail keeps its distance from the joint, so on a body whose last finger segments are
	 * longer or shorter than the hands it was made on it lands off the nail bed (hanging past the tip, or short of it).
	 * Fingertip matching fixes that before seating: each nail moves from its fingertip on the hands it was authored on to the
	 * same fingertip on the body, keeping its place relative to the tip, scaled by how much thicker or thinner the finger is.
	 */
	static constexpr int32 MinFingertipVertices = 8;
	static constexpr float MinFingertipScale = 0.7f;
	static constexpr float MaxFingertipScale = 1.4f;

	/** True for the distal finger bones fingertips are measured on: thumb, index, middle, ring and pinky _03 (either side). */
	static bool IsDistalFingerBone(const FName& Bone);

	/**
	 * The fingertip of Skin (the vertices bound mainly to a distal finger bone at Joint, its parent at ParentJoint). False for
	 * fewer than MinFingertipVertices or a zero-length bone. Pure (tested).
	 */
	static bool MeasureFingertip(TConstArrayView<FVector3f> Skin, const FVector3f& Joint, const FVector3f& ParentJoint, FMantleFingertip& Out);

	/**
	 * Moves Points from fingertip From to fingertip To: turned from From's axis to To's about the tip, then scaled about it by
	 * To.RadiusCm / From.RadiusCm (clamped to MinFingertipScale..MaxFingertipScale). Returns the scale. Pure (tested).
	 */
	static float MoveBetweenFingertips(TArrayView<FVector3f> Points, const FMantleFingertip& From, const FMantleFingertip& To);

	/** The fingertip's length is scaled by at most this much either way when reshaping. */
	static constexpr float MaxFingertipLengthScale = 1.6f;

	/**
	 * Reshapes Points (a nail, near From's skin) onto To's skin: each point keeps where it sits on its fingertip, not where it
	 * sits from the joint. Its closest point on From's skin gives how far back from the tip it is (scaled by the fingertips'
	 * lengths), which way round the finger (or, on the rounded end, which way off it) and how high above the skin; the same
	 * place on To's skin, found along that direction, at the same height, is where it goes. So a nail made on another hand
	 * takes this fingertip's nail bed: its width, its curve, its place along the finger. Points only move, so the nail's UVs
	 * and texture are kept. False, Points unchanged, when a point's place is not found on To's skin. Pure (tested).
	 */
	static bool ReshapeOntoFingertip(TArrayView<FVector3f> Points, const FMantleFingertip& From, const FMantleFingertip& To);

	/**
	 * The fingertips of LOD LODIndex of Mesh by distal bone name (IsDistalFingerBone), each vertex counted for its strongest
	 * bone, in Mesh's reference pose; with CarryTo, each carried rigidly by its bone onto CarryTo's reference pose (the bone
	 * found by name), as the refit carries a nail. False with why when the LOD has no mesh description or skin weights.
	 */
	static bool ReadFingertips(const USkeletalMesh& Mesh, int32 LODIndex, const FReferenceSkeleton* CarryTo, TMap<FName, FMantleFingertip>& Out,
		FString& OutError);

	/**
	 * Each nail island of Mesh (bound to Bones, already refitted into the target's pose) reshaped by ReshapeOntoFingertip from its
	 * strongest bone's fingertip in Fingertips.From to the same in Fingertips.To, or moved whole by MoveBetweenFingertips when it
	 * cannot be. Islands without both fingertips are left alone.
	 */
	static bool MatchFingertipsMeshDescription(FMeshDescription& Mesh, const FReferenceSkeleton& Bones, const FMantleNailFingertips& Fingertips,
		FMantleFingertipMatchResult& Out, FString& OutError);
};
