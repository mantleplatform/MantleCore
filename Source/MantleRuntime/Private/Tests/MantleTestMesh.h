// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MantleCookedPacking.h"
#include "MantleStaticMeshReader.h"
#include "Serialization/MemoryWriter.h"

#if WITH_DEV_AUTOMATION_TESTS

// Small meshes for the tests, in memory and as the MRM4 file the cook writes.
namespace MantleTestMesh
{
	/** Positions and triangles as a mesh of one material, "Material": every normal up, UVs from X and Y. */
	inline FMantleStaticMeshData MakeMesh(const TArray<FVector3f>& Positions, const TArray<uint32>& Indices)
	{
		FMantleStaticMeshData Mesh;
		Mesh.Positions = Positions;
		Mesh.Indices = Indices;
		Mesh.Normals.Init(FVector3f(0.0f, 0.0f, 1.0f), Positions.Num());
		Mesh.Tangents.Init(FVector4f(1.0f, 0.0f, 0.0f, 1.0f), Positions.Num());
		for (const FVector3f& Position : Positions)
		{
			Mesh.UVs.Add(FVector2f(Position.X / 100.0f + 0.5f, Position.Y / 100.0f + 0.5f));
		}
		Mesh.Bounds = FBox3f(Positions.GetData(), Positions.Num());
		FMantleSkinnedMeshSection& Section = Mesh.Sections.AddDefaulted_GetRef();
		Section.IndexCount = Indices.Num();
		Section.MaterialName = TEXT("Material");
		return Mesh;
	}

	/** A box of 8 shared vertices and 12 triangles, its corners at +-Half cm. */
	inline FMantleStaticMeshData MakeBox(const float Half)
	{
		TArray<FVector3f> Positions;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Positions.Add(FVector3f((Corner & 1) ? Half : -Half, (Corner & 2) ? Half : -Half, (Corner & 4) ? Half : -Half));
		}
		return MakeMesh(Positions, {
			0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
			2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5 });
	}

	/** The mesh's first LOD as the cook stores it, MRM4: an MRM2 (no colors, no extension blocks) in its envelope. */
	inline TArray<uint8> Pack(FMantleStaticMeshData Mesh)
	{
		TArray<uint8> Inner;
		FMemoryWriter Ar(Inner, true);
		uint8 InnerMagic[4] = { 'M', 'R', 'M', '2' };
		Ar.Serialize(InnerMagic, 4);
		uint32 Version = FMantleStaticMeshReader::SupportedVersion, Flags = 0;
		uint32 Vertices = static_cast<uint32>(Mesh.Positions.Num()), Indices = static_cast<uint32>(Mesh.Indices.Num());
		Ar << Version << Flags << Vertices << Indices;
		const FBox3f Box(Mesh.Positions.GetData(), Mesh.Positions.Num());
		float Bounds[6] = { Box.Min.X, Box.Min.Y, Box.Min.Z, Box.Max.X, Box.Max.Y, Box.Max.Z };
		for (float& Value : Bounds)
		{
			Ar << Value;
		}
		uint32 SectionCount = static_cast<uint32>(Mesh.Sections.Num());
		Ar << SectionCount;
		for (const FMantleSkinnedMeshSection& Section : Mesh.Sections)
		{
			uint32 Slot = static_cast<uint32>(Section.MaterialIndex), First = static_cast<uint32>(Section.FirstIndex), Count = static_cast<uint32>(Section.IndexCount);
			Ar << Slot << First << Count;
			const FTCHARToUTF8 Name(*Section.MaterialName.ToString());
			uint16 Length = static_cast<uint16>(Name.Length());
			Ar << Length;
			Ar.Serialize(const_cast<ANSICHAR*>(reinterpret_cast<const ANSICHAR*>(Name.Get())), Length);
		}
		Ar.Serialize(Mesh.Positions.GetData(), Mesh.Positions.Num() * sizeof(FVector3f));
		Ar.Serialize(Mesh.Normals.GetData(), Mesh.Normals.Num() * sizeof(FVector3f));
		Ar.Serialize(Mesh.Tangents.GetData(), Mesh.Tangents.Num() * sizeof(FVector4f));
		Ar.Serialize(Mesh.UVs.GetData(), Mesh.UVs.Num() * sizeof(FVector2f));
		Ar.Serialize(Mesh.Indices.GetData(), Mesh.Indices.Num() * sizeof(uint32));
		uint32 Extensions = 0;
		Ar << Extensions;

		const TArray<uint8> Stream = MantleCookedPacking::PackStream(Inner);
		check(!Stream.IsEmpty());
		TArray<uint8> Bytes;
		FMemoryWriter Envelope(Bytes, true);
		uint8 Magic[4] = { 'M', 'R', 'M', '4' };
		Envelope.Serialize(Magic, 4);
		uint32 RawBytes = static_cast<uint32>(Inner.Num());
		Envelope << RawBytes;
		Bytes.Append(Stream);
		return Bytes;
	}

	/** MakeBox as an MRM4 file: another Half is other bytes, so one box's build never stands in for another's. */
	inline TArray<uint8> PackBox(const float Half)
	{
		return Pack(MakeBox(Half));
	}

	/** A complete file of the first cooked mesh format (MRM1: one triangle, no normals or UVs), which no build reads any more. */
	inline TArray<uint8> MakeMrm1File()
	{
		TArray<uint8> Bytes;
		FMemoryWriter Ar(Bytes, true);
		uint8 Magic[4] = { 'M', 'R', 'M', '1' };
		Ar.Serialize(Magic, 4);
		uint32 Version = 1, Flags = 0, Vertices = 3, Indices = 3;
		Ar << Version << Flags << Vertices << Indices;
		float Values[15] = { 0.0f, 0.0f, 0.0f, 100.0f, 100.0f, 0.0f, /* positions */ 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f };
		for (float& Value : Values)
		{
			Ar << Value;
		}
		uint32 Triangle[3] = { 0, 1, 2 };
		for (uint32& Index : Triangle)
		{
			Ar << Index;
		}
		return Bytes;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
