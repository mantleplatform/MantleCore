// Copyright Joshua Eger. All Rights Reserved.
#include "MantleOverlayFit.h"

#include "Async/ParallelFor.h"

#ifndef EIGEN_MPL2_ONLY
#define EIGEN_MPL2_ONLY
#endif

#if defined(_MSC_VER) && USING_CODE_ANALYSIS
#pragma warning(push)
#pragma warning(disable:6294) // Ill-defined for-loop:  initial condition does not satisfy test.  Loop body not executed.
#endif
PRAGMA_DEFAULT_VISIBILITY_START
THIRD_PARTY_INCLUDES_START
#include <Eigen/Core>
#include <Eigen/SVD>
THIRD_PARTY_INCLUDES_END
PRAGMA_DEFAULT_VISIBILITY_END
#if defined(_MSC_VER) && USING_CODE_ANALYSIS
#pragma warning(pop)
#endif

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleOverlayFitPrivate
{
	int32 FindRoot(TArray<int32>& Parent, int32 Vertex)
	{
		while (Parent[Vertex] != Vertex)
		{
			Parent[Vertex] = Parent[Parent[Vertex]];
			Vertex = Parent[Vertex];
		}
		return Vertex;
	}

	void Join(TArray<int32>& Parent, const int32 A, const int32 B)
	{
		const int32 RootA = FindRoot(Parent, A);
		const int32 RootB = FindRoot(Parent, B);
		if (RootA != RootB)
		{
			Parent[RootB] = RootA;
		}
	}

	/** Joins every vertex with the first one that rounds to the same WeldCm cell. */
	void WeldByPosition(TConstArrayView<FVector3f> Positions, TArray<int32>& Parent)
	{
		TMap<FIntVector, int32> FirstInCell;
		FirstInCell.Reserve(Positions.Num());
		const float Inverse = 1.0f / FMantleOverlayFit::WeldCm;
		for (int32 Vertex = 0; Vertex < Positions.Num(); ++Vertex)
		{
			const FVector3f& P = Positions[Vertex];
			const FIntVector Cell(FMath::RoundToInt(P.X * Inverse), FMath::RoundToInt(P.Y * Inverse), FMath::RoundToInt(P.Z * Inverse));
			if (const int32* Found = FirstInCell.Find(Cell))
			{
				Join(Parent, *Found, Vertex);
			}
			else
			{
				FirstInCell.Add(Cell, Vertex);
			}
		}
	}

	/** Each vertex's neighbours over the triangles, welded vertices sharing theirs (one list per weld root, Root[v] names it). */
	void BuildNeighbours(TConstArrayView<FVector3f> Positions, TConstArrayView<uint32> Indices, TArray<int32>& OutRoot, TArray<TArray<int32>>& OutNeighbours)
	{
		const int32 Num = Positions.Num();
		TArray<int32> Parent;
		Parent.SetNumUninitialized(Num);
		for (int32 Vertex = 0; Vertex < Num; ++Vertex)
		{
			Parent[Vertex] = Vertex;
		}
		WeldByPosition(Positions, Parent);
		OutRoot.SetNumUninitialized(Num);
		for (int32 Vertex = 0; Vertex < Num; ++Vertex)
		{
			OutRoot[Vertex] = FindRoot(Parent, Vertex);
		}
		OutNeighbours.Reset();
		OutNeighbours.SetNum(Num);
		for (int32 Corner = 0; Corner + 2 < Indices.Num(); Corner += 3)
		{
			const int32 Corners[3] = { static_cast<int32>(Indices[Corner]), static_cast<int32>(Indices[Corner + 1]), static_cast<int32>(Indices[Corner + 2]) };
			if (Corners[0] >= Num || Corners[1] >= Num || Corners[2] >= Num)
			{
				continue;
			}
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				const int32 A = OutRoot[Corners[Edge]];
				const int32 B = OutRoot[Corners[(Edge + 1) % 3]];
				if (A != B)
				{
					OutNeighbours[A].AddUnique(B);
					OutNeighbours[B].AddUnique(A);
				}
			}
		}
	}
}

int32 FMantleOverlayFit::FindPieces(TConstArrayView<FVector3f> Positions, TConstArrayView<uint32> Indices, TArray<int32>& OutPiece)
{
	using namespace MantleOverlayFitPrivate;
	const int32 Num = Positions.Num();
	TArray<int32> Parent;
	Parent.SetNumUninitialized(Num);
	for (int32 Vertex = 0; Vertex < Num; ++Vertex)
	{
		Parent[Vertex] = Vertex;
	}
	TBitArray<> Used(false, Num);
	for (int32 Corner = 0; Corner + 2 < Indices.Num(); Corner += 3)
	{
		const int32 A = static_cast<int32>(Indices[Corner]);
		const int32 B = static_cast<int32>(Indices[Corner + 1]);
		const int32 C = static_cast<int32>(Indices[Corner + 2]);
		if (A >= Num || B >= Num || C >= Num)
		{
			continue;
		}
		Used[A] = true;
		Used[B] = true;
		Used[C] = true;
		Join(Parent, A, B);
		Join(Parent, A, C);
	}
	WeldByPosition(Positions, Parent);
	OutPiece.Init(INDEX_NONE, Num);
	TMap<int32, int32> PieceOfRoot;
	for (int32 Vertex = 0; Vertex < Num; ++Vertex)
	{
		if (!Used[Vertex])
		{
			continue;
		}
		const int32 Root = FindRoot(Parent, Vertex);
		int32* Found = PieceOfRoot.Find(Root);
		if (!Found)
		{
			Found = &PieceOfRoot.Add(Root, PieceOfRoot.Num());
		}
		OutPiece[Vertex] = *Found;
	}
	return PieceOfRoot.Num();
}

bool FMantleOverlayFit::Similarity(TConstArrayView<FVector3f> From, TConstArrayView<FVector3f> To, FQuat4f& OutRotation, float& OutScale,
	FVector3f& OutFromCenter, FVector3f& OutToCenter, float* OutErrorCm)
{
	const int32 Num = From.Num();
	if (Num < 3 || To.Num() != Num)
	{
		return false;
	}
	Eigen::Vector3d FromCenter = Eigen::Vector3d::Zero();
	Eigen::Vector3d ToCenter = Eigen::Vector3d::Zero();
	for (int32 Index = 0; Index < Num; ++Index)
	{
		FromCenter += Eigen::Vector3d(From[Index].X, From[Index].Y, From[Index].Z);
		ToCenter += Eigen::Vector3d(To[Index].X, To[Index].Y, To[Index].Z);
	}
	FromCenter /= Num;
	ToCenter /= Num;
	Eigen::Matrix3d Covariance = Eigen::Matrix3d::Zero();
	double FromVariance = 0.0;
	for (int32 Index = 0; Index < Num; ++Index)
	{
		const Eigen::Vector3d X = Eigen::Vector3d(From[Index].X, From[Index].Y, From[Index].Z) - FromCenter;
		const Eigen::Vector3d Y = Eigen::Vector3d(To[Index].X, To[Index].Y, To[Index].Z) - ToCenter;
		Covariance += Y * X.transpose();
		FromVariance += X.squaredNorm();
	}
	Covariance /= Num;
	FromVariance /= Num;
	if (FromVariance < 1e-8)
	{
		return false;
	}
	// Umeyama (1991): Covariance = U D V^T, Rotation = U S V^T, S flips the last axis when that would mirror.
	const Eigen::JacobiSVD<Eigen::Matrix3d> Svd(Covariance, Eigen::ComputeFullU | Eigen::ComputeFullV);
	const Eigen::Vector3d Singular = Svd.singularValues();
	if (Singular(1) <= Singular(0) * 1e-6)
	{
		// The points lie on a line: the turn about it is unknown.
		return false;
	}
	Eigen::Vector3d Signs(1.0, 1.0, 1.0);
	auto Determinant = [](const Eigen::Matrix3d& M)
	{
		return M(0, 0) * (M(1, 1) * M(2, 2) - M(1, 2) * M(2, 1)) - M(0, 1) * (M(1, 0) * M(2, 2) - M(1, 2) * M(2, 0))
			+ M(0, 2) * (M(1, 0) * M(2, 1) - M(1, 1) * M(2, 0));
	};
	if (Determinant(Svd.matrixU()) * Determinant(Svd.matrixV()) < 0.0)
	{
		Signs(2) = -1.0;
	}
	const Eigen::Matrix3d Rotation = Svd.matrixU() * Signs.asDiagonal() * Svd.matrixV().transpose();
	const double Scale = Singular.dot(Signs) / FromVariance;
	if (!FMath::IsFinite(Scale) || Scale <= 0.0)
	{
		return false;
	}
	// Unreal's matrices take row vectors (v * M), so row i is where axis i goes: column i of Rotation.
	FMatrix44f Turn = FMatrix44f::Identity;
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Column = 0; Column < 3; ++Column)
		{
			Turn.M[Row][Column] = static_cast<float>(Rotation(Column, Row));
		}
	}
	OutRotation = FQuat4f(Turn).GetNormalized();
	OutScale = static_cast<float>(Scale);
	OutFromCenter = FVector3f(static_cast<float>(FromCenter.x()), static_cast<float>(FromCenter.y()), static_cast<float>(FromCenter.z()));
	OutToCenter = FVector3f(static_cast<float>(ToCenter.x()), static_cast<float>(ToCenter.y()), static_cast<float>(ToCenter.z()));
	if (OutErrorCm)
	{
		double Sum = 0.0;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const Eigen::Vector3d X = Eigen::Vector3d(From[Index].X, From[Index].Y, From[Index].Z) - FromCenter;
			const Eigen::Vector3d Y = Eigen::Vector3d(To[Index].X, To[Index].Y, To[Index].Z);
			Sum += (Scale * (Rotation * X) + ToCenter - Y).squaredNorm();
		}
		*OutErrorCm = static_cast<float>(FMath::Sqrt(Sum / Num));
	}
	return true;
}

bool FMantleOverlayFit::Place(const FMantleSkinnedMesh& Garment, TConstArrayView<FVector3f> SourceBody, const FMantleSkinnedMeshLOD& Wearer,
	FMantleSkinnedMesh& InOutFitted, FMantleOverlayFitStats* OutStats, FString* OutError)
{
	using namespace MantleOverlayFitPrivate;
	auto Refuse = [OutError](const FString& Why)
	{
		if (OutError)
		{
			*OutError = Why;
		}
		return false;
	};
	if (SourceBody.Num() == 0 || SourceBody.Num() != Wearer.NumVertices())
	{
		return Refuse(FString::Printf(TEXT("the source body has %d vertices and the wearer %d: they must share the reference topology"),
			SourceBody.Num(), Wearer.NumVertices()));
	}
	if (InOutFitted.LODs.Num() != Garment.LODs.Num())
	{
		return Refuse(FString::Printf(TEXT("the fitted mesh has %d LODs and the item %d"), InOutFitted.LODs.Num(), Garment.LODs.Num()));
	}
	for (int32 LOD = 0; LOD < Garment.LODs.Num(); ++LOD)
	{
		if (InOutFitted.LODs[LOD].NumVertices() != Garment.LODs[LOD].NumVertices())
		{
			return Refuse(FString::Printf(TEXT("LOD %d of the fitted mesh has %d vertices and the item's %d"), LOD,
				InOutFitted.LODs[LOD].NumVertices(), Garment.LODs[LOD].NumVertices()));
		}
	}

	// The body's connectivity, welded across its UV seams by the source positions.
	TArray<int32> BodyRoot;
	TArray<TArray<int32>> BodyNeighbours;
	BuildNeighbours(SourceBody, Wearer.Indices, BodyRoot, BodyNeighbours);

	FMantleOverlayFitStats Stats;
	Stats.MinScale = TNumericLimits<float>::Max();
	Stats.MaxScale = 0.0f;
	for (int32 LOD = 0; LOD < Garment.LODs.Num(); ++LOD)
	{
		const FMantleSkinnedMeshLOD& Source = Garment.LODs[LOD];
		FMantleSkinnedMeshLOD& Fitted = InOutFitted.LODs[LOD];
		TArray<int32> Piece;
		const int32 NumPieces = FindPieces(Source.Positions, Source.Indices, Piece);
		Stats.NumPieces += NumPieces;
		TArray<TArray<int32>> Members;
		Members.SetNum(NumPieces);
		for (int32 Vertex = 0; Vertex < Piece.Num(); ++Vertex)
		{
			if (Piece[Vertex] != INDEX_NONE)
			{
				Members[Piece[Vertex]].Add(Vertex);
			}
		}
		const bool bTangents = Source.Tangents.Num() == Source.NumVertices() && Fitted.Tangents.Num() == Fitted.NumVertices();

		struct FMove
		{
			bool bPlaced = false;
			FQuat4f Rotation = FQuat4f::Identity;
			float Scale = 1.0f;
			FVector3f From = FVector3f::ZeroVector;
			FVector3f To = FVector3f::ZeroVector;
			float ErrorCm = 0.0f;
		};
		TArray<FMove> Moves;
		Moves.SetNum(NumPieces);
		ParallelFor(NumPieces, [&](const int32 Index)
		{
			const TArray<int32>& Vertices = Members[Index];
			FVector3f Center = FVector3f::ZeroVector;
			for (const int32 Vertex : Vertices)
			{
				Center += Source.Positions[Vertex];
			}
			Center /= static_cast<float>(FMath::Max(1, Vertices.Num()));
			float Radius = 0.0f;
			for (const int32 Vertex : Vertices)
			{
				Radius = FMath::Max(Radius, FVector3f::Dist(Source.Positions[Vertex], Center));
			}
			const float Reach = Radius + PatchMarginCm;
			const float ReachSquared = Reach * Reach;

			// The body vertex closest to the piece's middle, then the skin connected to it within reach.
			int32 Seed = INDEX_NONE;
			float SeedSquared = ReachSquared;
			for (int32 Vertex = 0; Vertex < SourceBody.Num(); ++Vertex)
			{
				const float DistSquared = FVector3f::DistSquared(SourceBody[Vertex], Center);
				if (DistSquared <= SeedSquared)
				{
					SeedSquared = DistSquared;
					Seed = Vertex;
				}
			}
			if (Seed == INDEX_NONE)
			{
				return;
			}
			TArray<int32> Patch;
			TSet<int32> Seen;
			TArray<int32> Open;
			Open.Add(BodyRoot[Seed]);
			Seen.Add(BodyRoot[Seed]);
			while (Open.Num() > 0)
			{
				const int32 Vertex = Open.Pop(EAllowShrinking::No);
				Patch.Add(Vertex);
				for (const int32 Next : BodyNeighbours[Vertex])
				{
					if (!Seen.Contains(Next) && FVector3f::DistSquared(SourceBody[Next], Center) <= ReachSquared)
					{
						Seen.Add(Next);
						Open.Add(Next);
					}
				}
			}
			if (Patch.Num() < MinPatchVertices)
			{
				return;
			}
			TArray<FVector3f> From;
			TArray<FVector3f> To;
			From.Reserve(Patch.Num());
			To.Reserve(Patch.Num());
			for (const int32 Vertex : Patch)
			{
				From.Add(SourceBody[Vertex]);
				To.Add(Wearer.Positions[Vertex]);
			}
			FMove& Move = Moves[Index];
			if (Similarity(From, To, Move.Rotation, Move.Scale, Move.From, Move.To, &Move.ErrorCm))
			{
				Move.Scale = FMath::Clamp(Move.Scale, MinScale, MaxScale);
				Move.bPlaced = true;
			}
		});

		for (int32 Index = 0; Index < NumPieces; ++Index)
		{
			const FMove& Move = Moves[Index];
			if (!Move.bPlaced)
			{
				continue;
			}
			++Stats.NumPlaced;
			Stats.MaxPatchErrorCm = FMath::Max(Stats.MaxPatchErrorCm, Move.ErrorCm);
			Stats.MinScale = FMath::Min(Stats.MinScale, Move.Scale);
			Stats.MaxScale = FMath::Max(Stats.MaxScale, Move.Scale);
			for (const int32 Vertex : Members[Index])
			{
				Fitted.Positions[Vertex] = Move.To + Move.Rotation.RotateVector(Source.Positions[Vertex] - Move.From) * Move.Scale;
				Fitted.Normals[Vertex] = Move.Rotation.RotateVector(Source.Normals[Vertex]).GetSafeNormal();
				if (bTangents)
				{
					const FVector4f Tangent = Source.Tangents[Vertex];
					const FVector3f Turned = Move.Rotation.RotateVector(FVector3f(Tangent.X, Tangent.Y, Tangent.Z));
					Fitted.Tangents[Vertex] = FVector4f(Turned.X, Turned.Y, Turned.Z, Tangent.W);
				}
			}
		}
	}
	if (Stats.NumPlaced == 0)
	{
		Stats.MinScale = 1.0f;
		Stats.MaxScale = 1.0f;
	}
	if (OutStats)
	{
		*OutStats = Stats;
	}
	return true;
}
