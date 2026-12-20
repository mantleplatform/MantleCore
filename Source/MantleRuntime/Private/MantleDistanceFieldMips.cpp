// Copyright Joshua Eger. All Rights Reserved.
#include "MantleDistanceFieldMips.h"

#include "DistanceFieldAtlas.h"

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleDistanceFieldMipsPrivate
{
	constexpr int32 Unique = DistanceField::UniqueDataBrickSize;
	constexpr int32 Side = DistanceField::BrickSize;
	constexpr int32 BrickBytes = Side * Side * Side;

	/** Where a mip's samples are, as the engine lays them out. */
	struct FLayout
	{
		FIntVector Dimensions = FIntVector::ZeroValue;
		FVector3f Min = FVector3f::ZeroVector;
		FVector3f Voxel = FVector3f::ZeroVector;
		float LocalToVolume = 0.0f;

		/** The largest distance the mip stores, in the mesh's own units. */
		float Band = 0.0f;

		FLayout(const FBox3f& Bounds, const FIntVector& InDimensions)
			: Dimensions(InDimensions)
		{
			const FVector3f Cells(Dimensions * Unique);
			const FVector3f Texel = Bounds.GetSize() / FVector3f(Dimensions * Unique - FIntVector(2 * DistanceField::MeshDistanceFieldObjectBorder));
			const FBox3f Volume = Bounds.ExpandBy(Texel);
			Min = Volume.Min;
			Voxel = Volume.GetSize() / Cells;
			LocalToVolume = 1.0f / Bounds.GetExtent().GetMax();
			Band = Voxel.Size() * DistanceField::BandSizeInVoxels;
		}
	};

	/** Reads the finest mip at any point. */
	struct FFineField
	{
		FLayout Layout;
		TArray<uint32> Index;
		const uint8* Bricks = nullptr;

		FFineField(const FBox3f& Bounds, const FSparseDistanceFieldMip& Mip, const TConstArrayView<uint8> Bytes)
			: Layout(Bounds, Mip.IndirectionDimensions)
		{
			const int32 Cells = Mip.IndirectionDimensions.X * Mip.IndirectionDimensions.Y * Mip.IndirectionDimensions.Z;
			Index.SetNumUninitialized(Cells);
			FMemory::Memcpy(Index.GetData(), Bytes.GetData(), Cells * sizeof(uint32));
			Bricks = Bytes.GetData() + Cells * sizeof(uint32);
		}

		int32 CellOf(const int32 X, const int32 Y, const int32 Z) const
		{
			return (Z * Layout.Dimensions.Y + Y) * Layout.Dimensions.X + X;
		}

		/**
		 * The field at Position, which is inside the volume: the distance and the direction it grows in (not normalized). False when Position is past the band, where the mip stores none.
		 *
		 * The sign is only good near the surface. The engine calls a sample inside when a quarter of the rays it sends from it, each as long as the band, hit a back face, so behind a
		 * flat wall a sample deeper than half the band counts as outside again. A cell across such a jump holds no surface: its distances are read without their signs.
		 */
		bool Sample(const FVector3f& Position, float& OutDistance, FVector3f& OutGradient) const
		{
			const FVector3f Grid = (Position - Layout.Min) / Layout.Voxel;
			int32 Cell[3];
			int32 Corner[3];
			float Part[3];
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const float Along = FMath::Clamp(Grid[Axis], 0.0f, static_cast<float>(Layout.Dimensions[Axis] * Unique));
				Cell[Axis] = FMath::Min(static_cast<int32>(Along) / Unique, Layout.Dimensions[Axis] - 1);
				const float Local = Along - static_cast<float>(Cell[Axis] * Unique);
				Corner[Axis] = FMath::Min(static_cast<int32>(Local), Unique - 1);
				Part[Axis] = Local - static_cast<float>(Corner[Axis]);
			}
			const int32 CellIndex = CellOf(Cell[0], Cell[1], Cell[2]);
			if (Index[CellIndex] == DistanceField::InvalidBrickIndex)
			{
				return false;
			}
			const uint8* const At = Bricks + static_cast<int64>(Index[CellIndex]) * BrickBytes + (Corner[2] * Side + Corner[1]) * Side + Corner[0];
			const uint8 Stored[8] = { At[0], At[1], At[Side], At[Side + 1], At[Side * Side], At[Side * Side + 1], At[Side * Side + Side], At[Side * Side + Side + 1] };
			float V[8];
			bool bStored = true;
			float Deepest = 0.0f;
			float Highest = 0.0f;
			for (int32 Index8 = 0; Index8 < 8; ++Index8)
			{
				bStored &= Stored[Index8] != 0 && Stored[Index8] != 255;
				V[Index8] = (Stored[Index8] / 255.0f * 2.0f - 1.0f) * Layout.Band;
				Deepest = FMath::Max(Deepest, -V[Index8]);
				Highest = FMath::Max(Highest, V[Index8]);
			}
			if (!bStored)
			{
				return false;
			}
			// Two corners on the two sides of a surface are no farther from it, together, than from each other.
			if (Deepest > 0.0f && Highest > 0.0f && Deepest + Highest > 1.1f * Layout.Voxel.Size())
			{
				for (float& Value : V)
				{
					Value = FMath::Abs(Value);
				}
			}
			const float X0 = FMath::Lerp(V[0], V[1], Part[0]);
			const float X1 = FMath::Lerp(V[2], V[3], Part[0]);
			const float X2 = FMath::Lerp(V[4], V[5], Part[0]);
			const float X3 = FMath::Lerp(V[6], V[7], Part[0]);
			const float Y0 = FMath::Lerp(X0, X1, Part[1]);
			const float Y1 = FMath::Lerp(X2, X3, Part[1]);
			OutDistance = FMath::Lerp(Y0, Y1, Part[2]);
			const float GradX = FMath::Lerp(FMath::Lerp(V[1] - V[0], V[3] - V[2], Part[1]), FMath::Lerp(V[5] - V[4], V[7] - V[6], Part[1]), Part[2]);
			const float GradY = FMath::Lerp(X1 - X0, X3 - X2, Part[2]);
			OutGradient = FVector3f(GradX, GradY, Y1 - Y0) / Layout.Voxel;
			return true;
		}
	};

	/** One sample of the rougher mip while it is made. */
	struct FRoughSample
	{
		/** The surface point the distance is to, when bPoint. */
		FVector3f Point = FVector3f::ZeroVector;

		/** Without its sign; MAX_flt until something is known. */
		float Distance = MAX_flt;
		bool bInside = false;
		bool bPoint = false;

		/** Read from the finest mip: never changed after. */
		bool bFixed = false;
	};
}

void FMantleDistanceFieldMips::SetMipNumbers(const FBox3f& Bounds, const FIntVector& Dimensions, FSparseDistanceFieldMip& OutMip)
{
	using namespace MantleDistanceFieldMipsPrivate;

	const FLayout Layout(Bounds, Dimensions);
	const float MaxDistance = (Layout.Voxel * Layout.LocalToVolume).Size() * DistanceField::BandSizeInVoxels;
	const FVector3f Samples(Dimensions * Unique);
	const FVector3f UVMin = FVector3f(static_cast<float>(DistanceField::MeshDistanceFieldObjectBorder)) / Samples;
	const FVector3f UVSize = FVector3f(Dimensions * Unique - FIntVector(2 * DistanceField::MeshDistanceFieldObjectBorder)) / Samples;
	const FVector3f Extent = Bounds.GetExtent() * Layout.LocalToVolume;
	OutMip.IndirectionDimensions = Dimensions;
	OutMip.DistanceFieldToVolumeScaleBias = FVector2f(2.0f * MaxDistance, -MaxDistance);
	OutMip.VolumeToVirtualUVScale = UVSize / (2.0f * Extent);
	OutMip.VolumeToVirtualUVAdd = Extent * OutMip.VolumeToVirtualUVScale + UVMin;
}

bool FMantleDistanceFieldMips::IsWellFormed(const FSparseDistanceFieldMip& Mip, const TConstArrayView<uint8> Bytes)
{
	using namespace MantleDistanceFieldMipsPrivate;

	const FIntVector Dimensions = Mip.IndirectionDimensions;
	const int32 Largest = static_cast<int32>(DistanceField::MaxIndirectionDimension) - 1;
	if (Dimensions.GetMin() < 1 || Dimensions.GetMax() > Largest || Mip.NumDistanceFieldBricks < 0)
	{
		return false;
	}
	const int64 Cells = static_cast<int64>(Dimensions.X) * Dimensions.Y * Dimensions.Z;
	if (Cells * static_cast<int64>(sizeof(uint32)) + static_cast<int64>(Mip.NumDistanceFieldBricks) * BrickBytes != Bytes.Num())
	{
		return false;
	}
	for (int64 Cell = 0; Cell < Cells; ++Cell)
	{
		uint32 Brick = 0;
		FMemory::Memcpy(&Brick, Bytes.GetData() + Cell * sizeof(uint32), sizeof(uint32));
		if (Brick != DistanceField::InvalidBrickIndex && Brick >= static_cast<uint32>(Mip.NumDistanceFieldBricks))
		{
			return false;
		}
	}
	return true;
}

bool FMantleDistanceFieldMips::MakeRougher(const FBox3f& Bounds, const FSparseDistanceFieldMip& Fine, const TConstArrayView<uint8> FineBytes, const int32 MipIndex,
	FSparseDistanceFieldMip& OutMip, TArray<uint8>& OutBytes)
{
	using namespace MantleDistanceFieldMipsPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleDistanceField_MakeRougher");

	OutMip = FSparseDistanceFieldMip();
	OutBytes.Reset();
	const FVector3f Extent = Bounds.GetExtent();
	if (MipIndex < 1 || Bounds.Min.ContainsNaN() || Bounds.Max.ContainsNaN() || Extent.GetMin() <= 0.0f || !IsWellFormed(Fine, FineBytes))
	{
		return false;
	}
	FSparseDistanceFieldMip Expected;
	SetMipNumbers(Bounds, Fine.IndirectionDimensions, Expected);
	const auto Near = [](const float A, const float B) { return FMath::Abs(A - B) <= 0.01f * FMath::Abs(B); };
	if (!Near(Fine.DistanceFieldToVolumeScaleBias.X, Expected.DistanceFieldToVolumeScaleBias.X) || !Near(Fine.VolumeToVirtualUVScale.X, Expected.VolumeToVirtualUVScale.X)
		|| !Near(Fine.VolumeToVirtualUVScale.Y, Expected.VolumeToVirtualUVScale.Y) || !Near(Fine.VolumeToVirtualUVScale.Z, Expected.VolumeToVirtualUVScale.Z))
	{
		return false;
	}

	const FIntVector Dimensions(
		FMath::DivideAndRoundUp(Fine.IndirectionDimensions.X, 1 << MipIndex),
		FMath::DivideAndRoundUp(Fine.IndirectionDimensions.Y, 1 << MipIndex),
		FMath::DivideAndRoundUp(Fine.IndirectionDimensions.Z, 1 << MipIndex));
	if (Dimensions == Fine.IndirectionDimensions)
	{
		// A mesh of one brick: every mip is the same.
		OutMip = Fine;
		OutMip.BulkOffset = 0;
		OutMip.BulkSize = FineBytes.Num();
		OutBytes.Append(FineBytes.GetData(), FineBytes.Num());
		return true;
	}

	const FFineField Field(Bounds, Fine, FineBytes);
	const FLayout Layout(Bounds, Dimensions);
	const FVector3f FineMax = Field.Layout.Min + Field.Layout.Voxel * FVector3f(Fine.IndirectionDimensions * Unique);
	const FIntVector Count = Dimensions * Unique + FIntVector(1);
	const int32 StrideY = Count.X;
	const int32 StrideZ = Count.X * Count.Y;
	const auto PositionOf = [&Layout](const int32 X, const int32 Y, const int32 Z)
	{
		return Layout.Min + FVector3f(static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z)) * Layout.Voxel;
	};

	// What the finest mip knows.
	TArray<FRoughSample> Samples;
	Samples.SetNum(Count.X * Count.Y * Count.Z);
	TArray<FIntVector> Front;
	for (int32 Z = 0; Z < Count.Z; ++Z)
	{
		for (int32 Y = 0; Y < Count.Y; ++Y)
		{
			for (int32 X = 0; X < Count.X; ++X)
			{
				FRoughSample& Sample = Samples[Z * StrideZ + Y * StrideY + X];
				const FVector3f Position = PositionOf(X, Y, Z);
				// The rougher mip's border is wider than the finest one's: a sample past it is measured from the nearest point in it.
				const FVector3f Inside = FVector3f::Max(Field.Layout.Min, FVector3f::Min(FineMax, Position));
				float Distance = 0.0f;
				FVector3f Gradient = FVector3f::ZeroVector;
				Sample.bFixed = Field.Sample(Inside, Distance, Gradient);
				if (!Sample.bFixed)
				{
					continue;
				}
				Sample.bInside = Distance < 0.0f;
				const float Length = Gradient.Size();
				Sample.bPoint = Length > 0.5f;
				if (Sample.bPoint)
				{
					Sample.Point = Inside - Gradient * (Distance / Length);
				}
				Sample.Distance = Inside.Equals(Position, 0.0f) ? FMath::Abs(Distance)
					: Sample.bPoint ? FVector3f::Distance(Position, Sample.Point) : FMath::Abs(Distance) + FVector3f::Distance(Position, Inside);
				Front.Add(FIntVector(X, Y, Z));
			}
		}
	}

	// Past the finest mip's band: each sample takes the surface point of the neighbor that puts it closest, going outward until the rougher mip's own band ends.
	const float Floor = 0.75f * Field.Layout.Band; // a sample the finest mip has no distance for is at least this far (its band less one voxel)
	const FIntVector Steps[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	TArray<FIntVector> NextFront;
	while (Front.Num() > 0)
	{
		NextFront.Reset();
		for (const FIntVector& At : Front)
		{
			const FRoughSample From = Samples[At.Z * StrideZ + At.Y * StrideY + At.X];
			for (const FIntVector& Step : Steps)
			{
				const FIntVector To = At + Step;
				if (To.X < 0 || To.Y < 0 || To.Z < 0 || To.X >= Count.X || To.Y >= Count.Y || To.Z >= Count.Z)
				{
					continue;
				}
				FRoughSample& Sample = Samples[To.Z * StrideZ + To.Y * StrideY + To.X];
				if (Sample.bFixed)
				{
					continue;
				}
				const float Away = From.bPoint ? FVector3f::Distance(PositionOf(To.X, To.Y, To.Z), From.Point)
					: From.Distance + (FVector3f(Step) * Layout.Voxel).Size();
				const float Distance = FMath::Max(Away, Floor);
				if (Distance < Layout.Band && Distance < Sample.Distance * 0.9999f)
				{
					Sample.Distance = Distance;
					Sample.Point = From.Point;
					Sample.bPoint = From.bPoint;
					NextFront.Add(To);
				}
			}
		}
		Swap(Front, NextFront);
	}

	// Encoded as the engine does, and only the bricks that are not all past the band are kept. The side a sample is on is read next to the surface point it is nearest to, on the way to
	// the sample, where the finest mip's sign is good; and, as the engine does behind a wall, a sample deeper than half this mip's band counts as outside.
	const float NearSurface = 0.25f * Field.Layout.Band;
	TArray<uint8> Encoded;
	Encoded.SetNumUninitialized(Samples.Num());
	for (int32 Z = 0; Z < Count.Z; ++Z)
	{
		for (int32 Y = 0; Y < Count.Y; ++Y)
		{
			for (int32 X = 0; X < Count.X; ++X)
			{
				const int32 Index = Z * StrideZ + Y * StrideY + X;
				const FRoughSample& Sample = Samples[Index];
				bool bInside = Sample.bInside;
				if (Sample.Distance >= 0.5f * Layout.Band)
				{
					bInside = false;
				}
				else if (Sample.bPoint && Sample.Distance > NearSurface)
				{
					const FVector3f Beside = Sample.Point + (PositionOf(X, Y, Z) - Sample.Point) * (NearSurface / Sample.Distance);
					float Distance = 0.0f;
					FVector3f Gradient = FVector3f::ZeroVector;
					bInside = Field.Sample(FVector3f::Max(Field.Layout.Min, FVector3f::Min(FineMax, Beside)), Distance, Gradient) && Distance < 0.0f;
				}
				const float Distance = FMath::Min(Sample.Distance, Layout.Band) * (bInside ? -1.0f : 1.0f);
				Encoded[Index] = static_cast<uint8>(FMath::Clamp(FMath::FloorToInt((Distance + Layout.Band) / (2.0f * Layout.Band) * 255.0f + 0.5f), 0, 255));
			}
		}
	}
	const int32 Cells = Dimensions.X * Dimensions.Y * Dimensions.Z;
	const int32 IndexBytes = Cells * static_cast<int32>(sizeof(uint32));
	OutBytes.SetNumUninitialized(IndexBytes);
	int32 NumBricks = 0;
	uint8 Brick[BrickBytes];
	for (int32 Cell = 0; Cell < Cells; ++Cell)
	{
		const int32 BaseX = Cell % Dimensions.X * Unique;
		const int32 BaseY = Cell / Dimensions.X % Dimensions.Y * Unique;
		const int32 BaseZ = Cell / (Dimensions.X * Dimensions.Y) * Unique;
		uint8 Lowest = 255;
		uint8 Highest = 0;
		for (int32 Z = 0; Z < Side; ++Z)
		{
			for (int32 Y = 0; Y < Side; ++Y)
			{
				const uint8* const Row = Encoded.GetData() + (BaseZ + Z) * StrideZ + (BaseY + Y) * StrideY + BaseX;
				for (int32 X = 0; X < Side; ++X)
				{
					Lowest = FMath::Min(Lowest, Row[X]);
					Highest = FMath::Max(Highest, Row[X]);
				}
				FMemory::Memcpy(Brick + (Z * Side + Y) * Side, Row, Side);
			}
		}
		uint32 BrickIndex = DistanceField::InvalidBrickIndex;
		if (Lowest < 255 && Highest > 0)
		{
			BrickIndex = NumBricks++;
			OutBytes.Append(Brick, BrickBytes);
		}
		FMemory::Memcpy(OutBytes.GetData() + Cell * sizeof(uint32), &BrickIndex, sizeof(uint32));
	}
	SetMipNumbers(Bounds, Dimensions, OutMip);
	OutMip.NumDistanceFieldBricks = NumBricks;
	OutMip.BulkSize = OutBytes.Num();
	return true;
}
