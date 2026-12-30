// Copyright Joshua Eger. All Rights Reserved.
#include "MantleRuntimeStaticMeshBuilder.h"

#include "AI/Navigation/NavCollisionBase.h"
#include "DistanceFieldAtlas.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "MantleAssetStore.h"
#include "MantleDistanceFieldSource.h"
#include "MantleMeshCollisionSource.h"
#include "MantleMeshLumenData.h"
#include "MantleNaniteSideFile.h"
#include "MantleNanitePageSource.h"
#include "MeshDescription.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "Serialization/BulkData.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "MantleRuntime.h"
#include "MantleStaticMeshReader.h"
#include "MeshDescription.h"
#include "Misc/App.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/NaniteResources.h"
#include "RenderUtils.h"
#include "StaticMeshAttributes.h"
#include "MeshCardBuild.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

// The one place the game reaches into the engine's bulk data. A mesh the game builds at runtime has no package, and the streaming manager reads a streamed Nanite page with
// FBulkDataBatchRequest::FBatchBuilder::Read(StreamablePages, ...), which names the page by StreamablePages' chunk id (BulkChunkId) and its range in the data (BulkMeta's
// offset and size). Those two members are private and nothing public sets them, so FMantleNanitePageSource's chunk is named through Epic's own macro for reaching a private
// member (Misc/DefinePrivateMemberPtr.h, "at the user's own risk"). If the engine renames them this fails to compile, not in play; the files are read only by engine releases whose layouts
// have been compared (MantleEngineTag::Matches).
UE_DEFINE_PRIVATE_MEMBER_PTR(FIoChunkId, GMantleBulkDataChunkIdPtr, FBulkData, BulkChunkId);
UE_DEFINE_PRIVATE_MEMBER_PTR(UE::BulkData::Private::FBulkMetaData, GMantleBulkDataMetaPtr, FBulkData, BulkMeta);

// Named, not anonymous: MantleRuntime builds as a unity build.
namespace MantleRuntimeStaticMeshBuilderPrivate
{
	UStaticMesh* FailStaticMeshBuild(FString* OutError, const FString& Error)
	{
		UE_LOG(LogMantle, Warning, TEXT("MANTLE_STATICMESH FAIL %s"), *Error);
		if (OutError)
		{
			*OutError = Error;
		}
		return nullptr;
	}

	/** One of the engine's switches for the extra index buffers (StaticMesh.cpp's own console variables, which only their names reach). */
	bool IndexBufferSwitch(const TCHAR* Name)
	{
		const TConsoleVariableData<int32>* Variable = IConsoleManager::Get().FindTConsoleVariableDataInt(Name);
		return Variable && Variable->GetValueOnAnyThread() != 0;
	}

	/**
	 * One LOD's buffers and sections from its description: UStaticMesh::BuildFromMeshDescription's arrays (UE 5.8 StaticMesh.cpp), byte for byte
	 * (Mantle.Runtime.StaticMesh.FillMatchesEngine compares them), made without a UStaticMesh so that a worker can make them, and made once in their final shape: the engine
	 * always writes eight UV channels and CPU copies, which then had to be cut down on the game thread.
	 */
	void FillLOD(const FMeshDescription& Description, const TConstArrayView<FName> SlotNames, const int32 AuthoredChannels, const FMantleRenderFill& Fill,
		FStaticMeshLODResources& LOD)
	{
		const FStaticMeshConstAttributes Attributes(Description);
		const int32 NumInstances = Description.VertexInstances().GetArraySize();
		const int32 NumTriangles = Description.Triangles().Num();
		LOD.IndexBuffer.TrySetAllowCPUAccess(Fill.bIndexCPUAccess);
		LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(Fill.bFullPrecisionUVs);
		if (NumInstances == 0 || NumTriangles == 0)
		{
			return;
		}

		const TVertexAttributesConstRef<FVector3f> VertexPositions = Attributes.GetVertexPositions();
		const TVertexInstanceAttributesConstRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		const TVertexInstanceAttributesConstRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
		const TVertexInstanceAttributesConstRef<float> BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		const TVertexInstanceAttributesConstRef<FVector4f> VertexColors = Attributes.GetVertexInstanceColors();
		const TVertexInstanceAttributesConstRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();

		TArray<FVector3f> Positions;
		Positions.SetNumZeroed(NumInstances);
		TArray<FColor> Colors;
		Colors.Init(FColor::White, NumInstances);
		bool bHasVertexColors = false;

		FStaticMeshVertexBuffer& Buffer = LOD.VertexBuffers.StaticMeshVertexBuffer;
		const int32 Channels = FMath::Clamp(AuthoredChannels, 1, static_cast<int32>(MAX_STATIC_TEXCOORDS));
		const int32 DescribedChannels = UVs.GetNumChannels();
		Buffer.Init(NumInstances, Channels, Fill.bVertexCPUCopies);

		for (const FVertexInstanceID Instance : Description.VertexInstances().GetElementIDs())
		{
			const int32 Vertex = Instance.GetValue();
			Positions[Vertex] = VertexPositions[Description.GetVertexInstanceVertex(Instance)];
			const FVector3f Tangent = Tangents[Instance];
			const FVector3f Normal = Normals[Instance];
			Buffer.SetVertexTangents(Vertex, Tangent, FVector3f::CrossProduct(Normal, Tangent).GetSafeNormal() * BinormalSigns[Instance], Normal);
			for (int32 Channel = 0; Channel < Channels; ++Channel)
			{
				Buffer.SetVertexUV(Vertex, Channel, Channel < DescribedChannels ? UVs.Get(Instance, Channel) : FVector2f::ZeroVector, false);
			}
			if (VertexColors.IsValid())
			{
				const FLinearColor Color(VertexColors[Instance]);
				if (Color != FLinearColor::White)
				{
					bHasVertexColors = true;
					Colors[Vertex] = Color.ToFColor(true);
				}
			}
		}

		LOD.VertexBuffers.PositionVertexBuffer.Init(Positions, Fill.bVertexCPUCopies);
		const FColor White = FColor::White;
		LOD.VertexBuffers.ColorVertexBuffer.InitFromColorArray(bHasVertexColors ? Colors.GetData() : &White, NumInstances,
			bHasVertexColors ? static_cast<uint32>(sizeof(FColor)) : 0u, Fill.bVertexCPUCopies);

		const TPolygonGroupAttributesConstRef<FName> GroupSlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		TArray<uint32> Indices;
		Indices.SetNumZeroed(NumTriangles * 3);
		int32 Next = 0;
		EIndexBufferStride::Type Stride = EIndexBufferStride::Force16Bit;
		for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
		{
			// No section for an empty group.
			if (Description.GetNumPolygonGroupPolygons(Group) == 0)
			{
				continue;
			}
			FStaticMeshSection& Section = LOD.Sections.AddDefaulted_GetRef();
			Section.FirstIndex = Next;
			uint32 MinVertex = TNumericLimits<uint32>::Max();
			uint32 MaxVertex = 0;
			int32 Triangles = 0;
			for (const FTriangleID Triangle : Description.GetPolygonGroupTriangles(Group))
			{
				for (const FVertexInstanceID Corner : Description.GetTriangleVertexInstances(Triangle))
				{
					const uint32 Index = static_cast<uint32>(Corner.GetValue());
					MinVertex = FMath::Min(MinVertex, Index);
					MaxVertex = FMath::Max(MaxVertex, Index);
					Indices[Next++] = Index;
				}
				++Triangles;
			}
			Section.NumTriangles = Triangles;
			Section.MinVertexIndex = MinVertex;
			Section.MaxVertexIndex = MaxVertex;
			Section.MaterialIndex = SlotNames.IndexOfByKey(GroupSlotNames[Group]);
			Section.bEnableCollision = true;
			Section.bCastShadow = true;
			if (MaxVertex > TNumericLimits<uint16>::Max())
			{
				Stride = EIndexBufferStride::Force32Bit;
			}
		}
		check(Next == Indices.Num());

		LOD.IndexBuffer.SetIndices(Indices, Stride);
		LOD.bHasColorVertexData = true;

		const bool bDepthOnly = IndexBufferSwitch(TEXT("r.SupportDepthOnlyIndexBuffers"));
		TArray<uint32> DepthOnly(Indices);
		if (bDepthOnly)
		{
			// Every vertex instance of a vertex draws as its first one.
			for (uint32& Index : DepthOnly)
			{
				Index = Description.GetVertexVertexInstanceIDs(Description.GetVertexInstanceVertex(FVertexInstanceID(Index)))[0].GetValue();
			}
			LOD.bHasDepthOnlyIndices = true;
			LOD.DepthOnlyIndexBuffer.SetIndices(DepthOnly, Stride);
			LOD.DepthOnlyNumTriangles = DepthOnly.Num() / 3;
		}

		if (IndexBufferSwitch(TEXT("r.SupportReversedIndexBuffers")))
		{
			const auto Reverse = [](TArray<uint32>& Reversed)
			{
				for (int32 First = 0; First < Reversed.Num(); First += 3)
				{
					Swap(Reversed[First], Reversed[First + 2]);
				}
			};
			LOD.AdditionalIndexBuffers = new FAdditionalStaticMeshIndexBuffers();
			LOD.bHasReversedIndices = true;
			TArray<uint32> Reversed(Indices);
			Reverse(Reversed);
			LOD.AdditionalIndexBuffers->ReversedIndexBuffer.SetIndices(Reversed, Stride);
			if (bDepthOnly)
			{
				Reverse(DepthOnly);
				LOD.bHasReversedDepthOnlyIndices = true;
				LOD.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer.SetIndices(DepthOnly, Stride);
			}
		}
	}

	/** Whether the built mesh allows CPU access: asked for, or its collision cooks from its triangles (simple shapes that answer complex queries too need none). */
	bool MeshCPUAccess(const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params)
	{
		const bool bSimple = Params.bComplexCollision && Params.bUseSimpleCollision && Mesh.Collision.HasShapes();
		return Params.bAllowCPUAccess || (Params.bComplexCollision && !(bSimple && Mesh.Collision.bSimpleAsComplex));
	}

	/**
	 * Reads Params.NaniteFile (the inflated MND1) into the mesh's Nanite data (the engine's own FStaticMeshRenderData::NaniteResourcesPtr,
	 * which the scene proxy and Nanite's streaming manager read) and marks the mesh as a Nanite mesh with a fallback (the LODs built
	 * from the description are the fallback). False, with the reason logged, when the file is not this mesh's, this engine's, or in the published
	 * slot order; the mesh then stays as it is built (it draws plain).
	 */
	bool AttachNaniteSideFile(UStaticMesh& Mesh, FStaticMeshRenderData& RenderData, const int32 SlotCount, const FMantleStaticMeshBuildParams& Params)
	{
		const double Start = FPlatformTime::Seconds();
		Nanite::FResources Resources;
		TArray<int32> SlotToPublished;
		FMantleNaniteStreamedBlock Streamed;
		FString Reason;
		bool bTaken = false;
		if (Params.NaniteRead)
		{
			// Read on a worker: take its data (a move) instead of copying the file's bytes again here.
			bTaken = Params.NaniteRead->bDone && Params.NaniteRead->bRead && Params.NaniteRead->Resources.IsValid();
			if (bTaken)
			{
				Resources = MoveTemp(*Params.NaniteRead->Resources);
				SlotToPublished = MoveTemp(Params.NaniteRead->SlotToPublished);
				Streamed = Params.NaniteRead->Streamed;
			}
			else
			{
				Reason = Params.NaniteRead->bDone ? Params.NaniteRead->Reason : FString(TEXT("was not read yet"));
			}
		}
		if (!Params.NaniteRead && !Params.NaniteTable.IsValid())
		{
			Reason = TEXT("has no container table");
		}
		if (!(Params.NaniteRead ? bTaken
				: Params.NaniteTable.IsValid() && FMantleNaniteSideFile::Read(*Params.NaniteFile, Params.NaniteMeshTag, *Params.NaniteTable, FMantleNanitePageSource::MaxStreamedPageBytes(), Resources, SlotToPublished, &Reason, &Streamed))
			|| !FMantleNaniteSideFile::SlotsMatchPublished(SlotToPublished, SlotCount, &Reason))
		{
			UE_LOG(LogMantle, Log, TEXT("MANTLE_NANITE skipped %s: the file %s"), *Params.NaniteMeshTag, *Reason);
			return false;
		}
		const uint32 RootPages = Resources.NumRootPages;
		if (static_cast<int64>(RootPages) > Params.NaniteRootPagesLeft)
		{
			// Not "skipped": the file is fine, the process has as much Nanite data attached as it will take (the engine's root pool has a hard ceiling).
			UE_LOG(LogMantle, Log, TEXT("MANTLE_NANITE over the root page budget: %s needs %u root pages and %lld are left; it is drawn as its plain model"),
				*Params.NaniteMeshTag, RootPages, Params.NaniteRootPagesLeft);
			return false;
		}
		const uint32 SourceTriangles = Resources.NumInputTriangles;
		const int32 RootBytes = Resources.RootData.Num();
		const int32 Pages = Resources.PageStreamingStates.Num();
		FIoChunkId StreamedChunk = FIoChunkId::InvalidChunkId;
		if (Streamed.IsPresent())
		{
			// The pages past the root ones are read from the downloaded file when the engine asks (FMantleNanitePageSource, which pins the file while the mesh lives): the mesh's StreamablePages names that store.
			StreamedChunk = Params.NaniteAssetStore.IsValid() && Params.NaniteHash
				? FMantleNanitePageSource::Get().Register(Params.NanitePath, Params.NaniteTable.ToSharedRef(), &Mesh, Params.NaniteAssetStore, *Params.NaniteHash)
				: FMantleNanitePageSource::Get().Register(Params.NanitePath, Params.NaniteTable.ToSharedRef(), &Mesh);
			if (StreamedChunk == FIoChunkId::InvalidChunkId)
			{
				UE_LOG(LogMantle, Log, TEXT("MANTLE_NANITE skipped %s: its streamed pages could not be held"), *Params.NaniteMeshTag);
				return false;
			}
		}
		*RenderData.NaniteResourcesPtr = MoveTemp(Resources);
		if (Streamed.IsPresent())
		{
			FByteBulkData& Pages_ = RenderData.NaniteResourcesPtr->StreamablePages;
			Pages_.*GMantleBulkDataChunkIdPtr = StreamedChunk;
			UE::BulkData::Private::FBulkMetaData& Meta = Pages_.*GMantleBulkDataMetaPtr;
			Meta.SetSize(Streamed.Size);
			Meta.SetOffset(0);
			// The engine's request for a page goes through the I/O dispatcher by chunk id, not by a file name.
			Pages_.SetBulkDataFlags(BULKDATA_UsesIoDispatcher);
		}
		RenderData.bHasNaniteFallbackMesh = true;
		// With ray tracing on, Nanite's scene proxy asks FStaticMeshRenderData::GetFirstValidLODIdx for a usable fallback LOD. That skips every LOD
		// whose BuffersSize is 0, and only a serialized (cooked) mesh has it set; a mesh built from a description keeps 0, so the answer is -1 and
		// Nanite::FSceneProxy::GetFirstValidRaytracingGeometryLODIndex indexes its LOD array with it (the 7:45 pm crash, "-1 into an array of size 1").
		// Give the built LODs a size. Only the byte count is read, for streaming bookkeeping this mesh does not take part in.
		for (FStaticMeshLODResources& LOD : RenderData.LODResources)
		{
			if (LOD.BuffersSize == 0)
			{
				LOD.BuffersSize = FMath::Max<uint32>(1u, static_cast<uint32>(LOD.GetNumVertices()) * 32u + static_cast<uint32>(LOD.IndexBuffer.GetNumIndices()) * 4u);
			}
		}
#if WITH_EDITORONLY_DATA
		// Editor-only mirror of the asset setting (the editor UI and IsNaniteEnabled() read it). Packaged clients and servers have no such
		// field; there the Nanite proxy is chosen from the render data alone (FNaniteResourcesHelper::HasValidNaniteData: PageStreamingStates.Num() > 0).
		Mesh.GetNaniteSettings().bEnabled = true;
#endif
		UE_LOG(LogMantle, Log, TEXT("MANTLE_NANITE attached %s: %u triangles, %d pages (%u root), %d root bytes, %lld streamed bytes (%.1f ms)"),
			*Params.NaniteMeshTag, SourceTriangles, Pages, RootPages, RootBytes, Streamed.Size, (FPlatformTime::Seconds() - Start) * 1000.0);
		return true;
	}

	/**
	 * Fills every texture coordinate channel the engine's fast build may read (it fills MAX_STATIC_TEXCOORDS even for a one-channel description) from channel 0, and returns the channels the
	 * description authored. This mutates only our temporary description, never a source asset or the decoded mesh. Any thread.
	 */
	int32 FillUVChannels(FMeshDescription& Description)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_UVFill");
		FStaticMeshAttributes Attributes(Description);
		auto UVs = Attributes.GetVertexInstanceUVs();
		const int32 AuthoredChannels = FMath::Max(1, UVs.GetNumChannels());
		UVs.SetNumChannels(MAX_STATIC_TEXCOORDS);
		for (const FVertexInstanceID Instance : Description.VertexInstances().GetElementIDs())
		{
			for (int32 Channel = AuthoredChannels; Channel < MAX_STATIC_TEXCOORDS; ++Channel)
			{
				UVs.Set(Instance, Channel, UVs.Get(Instance, 0));
			}
		}
		return AuthoredChannels;
	}

	/** What a mesh's body setup holds when it collides: the creator's shapes (Simple, or null to collide with the triangles), and the trace flag. */
	void FillCollisionBody(UBodySetup& BodyToFill, const FMantleStaticMeshCollision* Simple)
	{
		UBodySetup* const Body = &BodyToFill;
		if (Simple)
		{
			// The creator's own shapes, as they are in the Unreal asset. Complex queries use the
			// triangles unless the upload asked the shapes to answer them too.
			Body->AggGeom.EmptyElements();
			for (const FMantleStaticMeshBox& Box : Simple->Boxes)
			{
				FKBoxElem Element(Box.Size.X, Box.Size.Y, Box.Size.Z);
				Element.Center = FVector(Box.Center);
				Element.Rotation = FRotator(FQuat(Box.Rotation));
				Body->AggGeom.BoxElems.Add(Element);
			}
			for (const FMantleStaticMeshSphere& Sphere : Simple->Spheres)
			{
				FKSphereElem Element(Sphere.Radius);
				Element.Center = FVector(Sphere.Center);
				Body->AggGeom.SphereElems.Add(Element);
			}
			for (const FMantleStaticMeshCapsule& Capsule : Simple->Capsules)
			{
				FKSphylElem Element(Capsule.Radius, Capsule.Length);
				Element.Center = FVector(Capsule.Center);
				Element.Rotation = FRotator(FQuat(Capsule.Rotation));
				Body->AggGeom.SphylElems.Add(Element);
			}
			for (const FMantleStaticMeshHull& Hull : Simple->Hulls)
			{
				FKConvexElem Element;
				Element.VertexData.Reserve(Hull.Vertices.Num());
				for (const FVector3f& Point : Hull.Vertices)
				{
					Element.VertexData.Add(FVector(Point));
				}
				Element.UpdateElemBox();
				Body->AggGeom.ConvexElems.Add(MoveTemp(Element));
			}
			// Explicit, never CTF_UseDefault, which would defer to the project's DefaultShapeComplexity.
			Body->CollisionTraceFlag = Simple->bSimpleAsComplex ? CTF_UseSimpleAsComplex : CTF_UseSimpleAndComplex;
		}
		else
		{
			// The render triangles are the collision, from either side: a place wall must block a
			// player who walks into its back face as well as its front.
			Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
		}
		// Any triangles cooked answer from either side, for the same reason.
		Body->bDoubleSidedGeometry = true;
		Body->InvalidatePhysicsData();
	}

	/** The navigation collision of a mesh that collides. */
	void EnsureNavCollision(UStaticMesh& Mesh)
	{
		// The engine makes a mesh's navigation collision when the mesh loads or is built in the editor, never for one built here. A static mesh component
		// exports its body to navigation without it, but an instanced one exports nothing without it (InstancedStaticMeshComponentHelper.h,
		// DoCustomNavigableGeometryExport): ground, walls and trees made of instances were no ground and no obstacle to a walking NPC. One that
		// gathers nothing (no Setup, which would copy the triangles) is enough: the export then reads the body setup itself.
		if (Mesh.bHasNavigationData && !Mesh.GetNavCollision())
		{
			// The engine binds a construct function that returns null until the NavigationSystem module replaces it; null leaves the mesh as it was.
			if (UNavCollisionBase* const NavCollision = UNavCollisionBase::ConstructNew(Mesh))
			{
				Mesh.SetNavCollision(NavCollision);
			}
		}
	}

	/**
	 * The tail of the build: the UStaticMesh, its slots, the prepared render data, the
	 * authored screen sizes and the collision.
	 */
	UStaticMesh* FinishStaticMeshBuild(const FMantleStaticMeshData& Source, FMantlePreparedStaticMesh& Prepared, const FMantleStaticMeshBuildParams& Params, FString* OutError)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_Finish");
		const FMantleStaticMeshSlots& Slots = Prepared.Slots;
		const TConstArrayView<float> ScreenSizes = Source.ScreenSizes;
		const FMantleStaticMeshCollision* Simple = &Source.Collision;
		const int32 LODCount = Prepared.RenderData->LODResources.Num();
		UObject* MeshOuter = Params.Outer ? Params.Outer : GetTransientPackage();
		const FName MeshName = Params.Name.IsNone() ? NAME_None : MakeUniqueObjectName(MeshOuter, UStaticMesh::StaticClass(), Params.Name);
		UStaticMesh* Built = NewObject<UStaticMesh>(MeshOuter, MeshName, RF_Transient);
		for (int32 SlotIndex = 0; SlotIndex < Slots.SlotNames.Num(); ++SlotIndex)
		{
			// UVChannelData starts uninitialized, and only the editor fills it (UStaticMesh::UpdateUVChannelData); UStaticMesh::GetUVChannelData ensures it is set.
			// #189: it is what the texture streamer sizes this slot's textures by, so it is the slot's measured density (ComputeSlotUVDensities).
			FStaticMaterial& Slot = Built->GetStaticMaterials().Add_GetRef(FStaticMaterial(Params.Material, Slots.SlotNames[SlotIndex]));
			Slot.UVChannelData = FMeshUVChannelInfo(1.0f);
			if (Slots.UVDensities.IsValidIndex(SlotIndex))
			{
				const FVector4f& Density = Slots.UVDensities[SlotIndex];
				for (int32 Channel = 0; Channel < TEXSTREAM_MAX_NUM_UVCHANNELS; ++Channel)
				{
					Slot.UVChannelData.LocalUVDensities[Channel] = Density[Channel];
				}
			}
		}

		// A non-editor build reads collision triangles back from the render data, and only from a mesh
		// flagged for CPU access (UStaticMesh::GetPhysicsTriMeshData). Simple collision that also answers
		// complex queries needs no triangles.
		const bool bSimpleCollision = Params.bComplexCollision && Params.bUseSimpleCollision && Simple->HasShapes();
		Built->bAllowCPUAccess = MeshCPUAccess(Source, Params);

		FStaticMeshRenderData* RenderData = nullptr;
		const bool bBuilt = FMantleRuntimeStaticMeshBuilder::BuildRenderData(*Built, MoveTemp(Prepared.RenderData), Params.bInitRenderResources,
			[&Built, &RenderData, &Slots, &Params](FStaticMeshRenderData& Data)
		{
			RenderData = &Data;
			// The full-detail Nanite data goes on before the render resources are initialized
			// (UStaticMesh::InitResources hands it to Nanite's streaming manager).
			if (Params.NaniteFile && Params.NaniteFile->Num() > 0)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_NaniteAttach");
				AttachNaniteSideFile(*Built, Data, Slots.SlotNames.Num(), Params);
			}
			// #149: what the editor's derived data would have put on LOD0. The proxy copies both pointers when it is made.
			if (FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(Params.bInitRenderResources)
				&& Params.Lumen && Params.Lumen->DistanceField && Params.Lumen->Cards)
			{
				Params.Lumen->DistanceField->AssetName = Built->GetFName();
				if (Params.Lumen->StreamedMips)
				{
					FMantleDistanceFieldSource::Get().Attach(*Params.Lumen->DistanceField, Params.Lumen->StreamedMips.ToSharedRef(), Built);
				}
				Data.LODResources[0].DistanceFieldData = Params.Lumen->DistanceField.Release();
				Data.LODResources[0].CardRepresentationData = Params.Lumen->Cards.Release();
			}
		});
		if (!bBuilt || !RenderData)
		{
			return FailStaticMeshBuild(OutError, TEXT("the engine could not build the mesh"));
		}
		if (UBodySetup* CreatedBody = Built->GetBodySetup())
		{
			// SetStaticMesh can ask the body setup for physics meshes even on a NoCollision component.
			// A render-only mesh has no retained collision indices and must never attempt that cook.
			CreatedBody->bNeverNeedsCookedCollisionData = !Params.bComplexCollision;
		}

		// Bind every render section to its material slot explicitly. The fast build derives a section's
		// MaterialIndex from its polygon group's slot name, which does not always match the slot the MRM2
		// section names; the slot, not the name lookup, is the contract (materials[i] is slot i).
		if (Slots.SlotByFirstIndex.Num() != LODCount)
		{
			return FailStaticMeshBuild(OutError, FString::Printf(TEXT("%d LODs built, slots for %d"), LODCount, Slots.SlotByFirstIndex.Num()));
		}
		for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
		{
			FStaticMeshSectionArray& Sections = RenderData->LODResources[LODIndex].Sections;
			const TMap<uint32, int32>& SlotByFirstIndex = Slots.SlotByFirstIndex[LODIndex];
			if (Sections.Num() != SlotByFirstIndex.Num())
			{
				return FailStaticMeshBuild(OutError, FString::Printf(TEXT("the engine built %d sections for LOD%d's %d material sections"),
					Sections.Num(), LODIndex, SlotByFirstIndex.Num()));
			}
			for (int32 Section = 0; Section < Sections.Num(); ++Section)
			{
				const int32* Slot = SlotByFirstIndex.Find(Sections[Section].FirstIndex);
				if (!Slot)
				{
					return FailStaticMeshBuild(OutError, FString::Printf(TEXT("the engine built a section of LOD%d at index %u, which no material section starts at"),
						LODIndex, Sections[Section].FirstIndex));
				}
				if (Sections[Section].MaterialIndex != *Slot)
				{
					UE_LOG(LogMantle, Verbose, TEXT("MANTLE_STATICMESH LOD%d section %d bound to slot %d (the engine chose %d)"),
						LODIndex, Section, *Slot, Sections[Section].MaterialIndex);
					Sections[Section].MaterialIndex = *Slot;
				}
				Sections[Section].bEnableCollision = Params.bComplexCollision;
#if WITH_EDITOR
				FMeshSectionInfo Info = Built->GetSectionInfoMap().Get(LODIndex, Section);
				Info.MaterialIndex = *Slot;
				Info.bEnableCollision = Params.bComplexCollision;
				Built->GetSectionInfoMap().Set(LODIndex, Section, Info);
#endif
			}
		}

		// The authored switch points. The fast build sets 0.75^LOD, which is nobody's choice.
		if (LODCount > 1 && ScreenSizes.Num() == LODCount)
		{
			for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
			{
				RenderData->ScreenSize[LODIndex].Default = ScreenSizes[LODIndex];
			}
		}

		if (Params.bComplexCollision)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_CollisionBody");
			UBodySetup* Body = Built->GetBodySetup();
			if (!Body)
			{
				return FailStaticMeshBuild(OutError, TEXT("the engine made no body setup for the mesh"));
			}
			FillCollisionBody(*Body, bSimpleCollision ? Simple : nullptr);
			if (Params.bCookCollisionNow)
			{
				Body->CreatePhysicsMeshes();
			}
			EnsureNavCollision(*Built);
		}
		return Built;
	}

	/** LOD0's sections name the slots: each of 0..count-1 exactly once, named for its material. */
	bool NameStaticSlots(const FMantleStaticMeshData& Mesh, TArray<FName>& OutSlotNames, FString& OutError)
	{
		const int32 SectionCount = Mesh.Sections.Num();
		OutSlotNames.Init(NAME_None, SectionCount);
		for (const FMantleSkinnedMeshSection& Section : Mesh.Sections)
		{
			if (Section.MaterialIndex < 0 || Section.MaterialIndex >= SectionCount || !OutSlotNames[Section.MaterialIndex].IsNone() || Section.MaterialName.IsNone())
			{
				OutError = FString::Printf(TEXT("section '%s' (slot %d, indices [%d, +%d)) is inconsistent"),
					*Section.MaterialName.ToString(), Section.MaterialIndex, Section.FirstIndex, Section.IndexCount);
				return false;
			}
			OutSlotNames[Section.MaterialIndex] = Section.MaterialName;
		}
		return true;
	}

	/** One LOD's arrays, indices and sections agree with each other and with the slots. */
	bool CheckStaticLOD(const FMantleStaticMeshLOD& LOD, const TArray<FName>& SlotNames, const FString& What, FString& OutError)
	{
		// The reader guarantees all of this; the builder checks again because it is public and a caller
		// could hand it anything.
		const int32 N = LOD.Positions.Num();
		if (N == 0 || LOD.Indices.Num() == 0 || LOD.Indices.Num() % 3 != 0 || LOD.Sections.Num() == 0)
		{
			OutError = FString::Printf(TEXT("%s has %d vertices, %d indices and %d sections"), *What, N, LOD.Indices.Num(), LOD.Sections.Num());
			return false;
		}
		if (LOD.Normals.Num() != N || LOD.Tangents.Num() != N || LOD.UVs.Num() != N || (LOD.UV1s.Num() != 0 && LOD.UV1s.Num() != N)
			|| (LOD.Colors.Num() != 0 && LOD.Colors.Num() != N))
		{
			OutError = FString::Printf(TEXT("%s has %d vertices but %d normals, %d tangents, %d UVs, %d second UVs and %d colors"),
				*What, N, LOD.Normals.Num(), LOD.Tangents.Num(), LOD.UVs.Num(), LOD.UV1s.Num(), LOD.Colors.Num());
			return false;
		}
		const bool bUV1 = LOD.UV1s.Num() == N;
		for (int32 Vertex = 0; Vertex < N; ++Vertex)
		{
			if (LOD.Positions[Vertex].ContainsNaN() || LOD.Normals[Vertex].ContainsNaN() || LOD.Tangents[Vertex].ContainsNaN() || LOD.UVs[Vertex].ContainsNaN()
				|| (bUV1 && LOD.UV1s[Vertex].ContainsNaN()))
			{
				OutError = FString::Printf(TEXT("%s's vertex %d is not finite"), *What, Vertex);
				return false;
			}
		}
		for (const uint32 Index : LOD.Indices)
		{
			if (Index >= static_cast<uint32>(N))
			{
				OutError = FString::Printf(TEXT("%s has an index of %u, out of range for %d vertices"), *What, Index, N);
				return false;
			}
		}
		TSet<int32> SlotsUsed;
		for (const FMantleSkinnedMeshSection& Section : LOD.Sections)
		{
			bool bRepeated = false;
			SlotsUsed.Add(Section.MaterialIndex, &bRepeated);
			if (bRepeated || !SlotNames.IsValidIndex(Section.MaterialIndex) || Section.MaterialName.IsNone()
				|| !SlotNames[Section.MaterialIndex].ToString().Equals(Section.MaterialName.ToString(), ESearchCase::CaseSensitive)
				|| Section.FirstIndex < 0 || Section.IndexCount <= 0 || Section.FirstIndex % 3 != 0 || Section.IndexCount % 3 != 0
				|| static_cast<int64>(Section.FirstIndex) + Section.IndexCount > LOD.Indices.Num())
			{
				OutError = FString::Printf(TEXT("%s's section '%s' (slot %d, indices [%d, +%d)) is inconsistent"),
					*What, *Section.MaterialName.ToString(), Section.MaterialIndex, Section.FirstIndex, Section.IndexCount);
				return false;
			}
		}
		return true;
	}

	/**
	 * One MRM2 LOD into Description: one vertex instance per vertex, created in order, so the fast build's
	 * render vertex i is the LOD's vertex i and its index buffer comes out as the file's; one polygon group
	 * per section in draw order, named for its slot. Slots.SlotNames are LOD0's; every section must be one
	 * of them under that name, none twice. What names the LOD in messages.
	 */
	bool DescribeStaticLOD(const FMantleStaticMeshLOD& LOD, const TArray<FName>& SlotNames, const FString& What, FMeshDescription& Description,
		TMap<uint32, int32>& OutSlotByFirstIndex, int32& OutDropped, FString& OutError)
	{
		if (!CheckStaticLOD(LOD, SlotNames, What, OutError))
		{
			return false;
		}
		const int32 N = LOD.Positions.Num();
		const bool bUV1 = LOD.UV1s.Num() == N;

		FStaticMeshAttributes Attributes(Description);
		Attributes.Register();
		Description.ReserveNewVertices(N);
		Description.ReserveNewVertexInstances(N);
		Description.ReserveNewTriangles(LOD.Indices.Num() / 3);
		Description.ReserveNewPolygons(LOD.Indices.Num() / 3);
		Description.ReserveNewPolygonGroups(LOD.Sections.Num());

		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
		TPolygonGroupAttributesRef<FName> GroupSlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		// UV1 is the render data's second texture coordinate channel (a material's TexCoord[1]).
		UVs.SetNumChannels(bUV1 ? 2 : 1);

		const bool bColors = LOD.Colors.Num() == N;
		TArray<FVertexInstanceID> Instances;
		Instances.Reserve(N);
		for (int32 Vertex = 0; Vertex < N; ++Vertex)
		{
			const FVertexID VertexID = Description.CreateVertex();
			Positions[VertexID] = LOD.Positions[Vertex];
			const FVertexInstanceID Instance = Description.CreateVertexInstance(VertexID);
			const FVector4f& Tangent = LOD.Tangents[Vertex];
			Normals[Instance] = LOD.Normals[Vertex];
			Tangents[Instance] = FVector3f(Tangent.X, Tangent.Y, Tangent.Z);
			BinormalSigns[Instance] = Tangent.W < 0.0f ? -1.0f : 1.0f;
			UVs.Set(Instance, 0, LOD.UVs[Vertex]);
			if (bUV1)
			{
				UVs.Set(Instance, 1, LOD.UV1s[Vertex]);
			}
			if (bColors)
			{
				// The fast build stores FLinearColor(attribute).ToFColor(true): the sRGB table here is its
				// inverse, so the vertex color buffer holds the cooked bytes.
				Colors[Instance] = FVector4f(FLinearColor(LOD.Colors[Vertex]));
			}
			Instances.Add(Instance);
		}

		for (const FMantleSkinnedMeshSection& Section : LOD.Sections)
		{
			const FPolygonGroupID Group = Description.CreatePolygonGroup();
			GroupSlotNames[Group] = SlotNames[Section.MaterialIndex];
			const int32 TrianglesBefore = Description.Triangles().Num();
			const int32 End = Section.FirstIndex + Section.IndexCount;
			for (int32 First = Section.FirstIndex; First + 2 < End; First += 3)
			{
				const uint32 A = LOD.Indices[First];
				const uint32 B = LOD.Indices[First + 1];
				const uint32 C = LOD.Indices[First + 2];
				if (A == B || B == C || A == C)
				{
					++OutDropped;
					continue;
				}
				const FVertexInstanceID Corners[3] = { Instances[A], Instances[B], Instances[C] };
				Description.CreateTriangle(Group, MakeArrayView(Corners));
			}
			// The fast build makes a render section only for a group that kept a triangle.
			if (Description.Triangles().Num() > TrianglesBefore)
			{
				OutSlotByFirstIndex.Add(static_cast<uint32>(TrianglesBefore) * 3, Section.MaterialIndex);
			}
		}
		if (Description.Triangles().Num() == 0)
		{
			OutError = FString::Printf(TEXT("no triangle of %s names three different vertices"), *What);
			return false;
		}
		return true;
	}
}

bool FMantleRuntimeStaticMeshBuilder::ShouldInitRenderResources(const bool bRequested)
{
	// The engine's own condition (the check in FStaticMeshRenderData::InitResources): a process that can render,
	// or an uncooked one (the editor, a commandlet), which may initialize render resources as it always has.
	return bRequested && FApp::CanEverRenderOrProduceRenderData();
}

FMantleRenderFill FMantleRuntimeStaticMeshBuilder::RenderFillFor(const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params)
{
	FMantleRenderFill Fill;
	Fill.bIndexCPUAccess = MantleRuntimeStaticMeshBuilderPrivate::MeshCPUAccess(Mesh, Params);
	Fill.bVertexCPUCopies = KeepsVertexCPUCopies(Fill.bIndexCPUAccess, Params.bInitRenderResources);
	return Fill;
}

TUniquePtr<FStaticMeshRenderData> FMantleRuntimeStaticMeshBuilder::MakeRenderData(const TConstArrayView<const FMeshDescription*> Descriptions,
	const TConstArrayView<int32> AuthoredChannels, const TConstArrayView<FName> SlotNames, const FMantleRenderFill& Fill)
{
	if (Descriptions.Num() < 1 || Descriptions.Num() > MAX_STATIC_MESH_LODS)
	{
		return nullptr;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_Fill");
	TUniquePtr<FStaticMeshRenderData> Data = MakeUnique<FStaticMeshRenderData>();
	Data->AllocateLODResources(Descriptions.Num());
	for (int32 LODIndex = 0; LODIndex < Descriptions.Num(); ++LODIndex)
	{
		MantleRuntimeStaticMeshBuilderPrivate::FillLOD(*Descriptions[LODIndex], SlotNames,
			AuthoredChannels.IsValidIndex(LODIndex) ? AuthoredChannels[LODIndex] : 1, Fill, Data->LODResources[LODIndex]);
	}
	Data->Bounds = Descriptions[0]->GetBounds();
	return Data;
}

bool FMantleRuntimeStaticMeshBuilder::BuildRenderData(UStaticMesh& Mesh, TUniquePtr<FStaticMeshRenderData>&& Data, const bool bInitRenderResources,
	const TFunctionRef<void(FStaticMeshRenderData&)> BeforeInit)
{
	check(IsInGameThread());
	if (!Data || Data->LODResources.Num() < 1 || Mesh.AreRenderingResourcesInitialized())
	{
		return false;
	}
	// What UStaticMesh::BuildFromMeshDescriptions' fast path sets (UE 5.8 StaticMesh.cpp, for a mesh with no render resources yet). No source
	// model is kept (a non-editor build has none to keep).
	Mesh.NeverStream = true;
	Mesh.bDoFastBuild = true;
	Mesh.SetRenderData(MoveTemp(Data));
	FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	const int32 LODCount = RenderData->LODResources.Num();
	BeforeInit(*RenderData);
	// A mesh built for collision alone (a dedicated server's) keeps its CPU buffers and gets no render
	// resources: UStaticMesh::InitResources asserts in a cooked run that can never render.
	if (ShouldInitRenderResources(bInitRenderResources))
	{
		bool bRayTracing = Mesh.bSupportRayTracing;
#if !WITH_EDITOR
		bRayTracing = bRayTracing && IsRayTracingAllowed();
#endif
		if (bRayTracing)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_RayTracingRepresentation");
			RenderData->InitializeRayTracingRepresentationFromRenderingLODs();
		}
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_InitResources");
		Mesh.InitResources();
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_Bounds");
		Mesh.CalculateExtendedBounds();
	}
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_BodySetup");
	for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
	{
		// The engine's own default; the caller replaces it with its own sizes.
		RenderData->ScreenSize[LODIndex].Default = FMath::Pow(0.75f, static_cast<float>(LODIndex));
	}
	Mesh.CreateBodySetup();
	if (!Mesh.GetBodySetup())
	{
		return false;
	}
	Mesh.GetBodySetup()->InvalidatePhysicsData();
#if WITH_EDITOR
	for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
	{
		const FStaticMeshSectionArray& Sections = RenderData->LODResources[LODIndex].Sections;
		for (int32 Section = 0; Section < Sections.Num(); ++Section)
		{
			FMeshSectionInfo Info;
			Info.MaterialIndex = Sections[Section].MaterialIndex;
			Info.bEnableCollision = Sections[Section].bEnableCollision;
			Info.bCastShadow = Sections[Section].bCastShadow;
			Mesh.GetSectionInfoMap().Set(LODIndex, Section, Info);
		}
	}
#endif
	return true;
}

bool FMantleRuntimeStaticMeshBuilder::KeepsVertexCPUCopies(const bool bMeshCPUAccess, const bool bInitRenderResources)
{
	// Without render resources nothing uploads the buffers, so there is no copy to give back: they are the mesh.
	return bMeshCPUAccess || !ShouldInitRenderResources(bInitRenderResources);
}

FMantlePreparedStaticMesh::FMantlePreparedStaticMesh() = default;
FMantlePreparedStaticMesh::~FMantlePreparedStaticMesh() = default;
FMantlePreparedStaticMesh::FMantlePreparedStaticMesh(FMantlePreparedStaticMesh&&) = default;
FMantlePreparedStaticMesh& FMantlePreparedStaticMesh::operator=(FMantlePreparedStaticMesh&&) = default;

FMantlePreparedNanite::FMantlePreparedNanite() = default;
FMantlePreparedNanite::~FMantlePreparedNanite() = default;

void FMantleRuntimeStaticMeshBuilder::GetNaniteAttached(const UStaticMesh& Mesh, int32& OutRootPages, int64& OutRootBytes)
{
	OutRootPages = 0;
	OutRootBytes = 0;
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	if (RenderData && RenderData->NaniteResourcesPtr.IsValid() && RenderData->NaniteResourcesPtr->PageStreamingStates.Num() > 0)
	{
		OutRootPages = static_cast<int32>(RenderData->NaniteResourcesPtr->NumRootPages);
		OutRootBytes = RenderData->NaniteResourcesPtr->RootData.Num();
	}
}

bool FMantleRuntimeStaticMeshBuilder::ShouldReadNaniteOffThread(const int64 FileBytes)
{
	return FileBytes >= NaniteReadOffThreadBytes;
}

void FMantleRuntimeStaticMeshBuilder::ReadNanite(const TArray<uint8>& Head, const FString& MeshTag, const FMantleNaniteTable& Table, FMantlePreparedNanite& Out)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_NaniteRead");
	Out.Resources = MakeUnique<Nanite::FResources>();
	Out.bRead = FMantleNaniteSideFile::Read(Head, MeshTag, Table, FMantleNanitePageSource::MaxStreamedPageBytes(), *Out.Resources, Out.SlotToPublished, &Out.Reason, &Out.Streamed);
	if (!Out.bRead)
	{
		Out.Resources.Reset();
	}
	// Last: the game thread reads the rest only after it sees this.
	Out.bDone = true;
}

int64 FMantlePreparedStaticMesh::GetAllocatedBytes() const
{
	if (!RenderData)
	{
		return 0;
	}
	const auto IndexBytes = [](const FRawStaticIndexBuffer& Indices)
	{
		return static_cast<int64>(Indices.GetNumIndices()) * (Indices.Is32Bit() ? 4 : 2);
	};
	int64 Bytes = 0;
	for (const FStaticMeshLODResources& LOD : RenderData->LODResources)
	{
		const FStaticMeshVertexBuffers& Buffers = LOD.VertexBuffers;
		Bytes += static_cast<int64>(Buffers.PositionVertexBuffer.GetNumVertices()) * sizeof(FVector3f)
			+ static_cast<int64>(Buffers.ColorVertexBuffer.GetNumVertices()) * sizeof(FColor)
			+ Buffers.StaticMeshVertexBuffer.GetTangentSize() + Buffers.StaticMeshVertexBuffer.GetTexCoordSize()
			+ IndexBytes(LOD.IndexBuffer) + IndexBytes(LOD.DepthOnlyIndexBuffer);
		if (LOD.AdditionalIndexBuffers)
		{
			Bytes += IndexBytes(LOD.AdditionalIndexBuffers->ReversedIndexBuffer) + IndexBytes(LOD.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer);
		}
	}
	return Bytes;
}

bool FMantleRuntimeStaticMeshBuilder::Describe(const FMantleStaticMeshData& Mesh, const bool bBuildLowerLODs, TArray<FMeshDescription>& OutDescriptions,
	FMantleStaticMeshSlots& OutSlots, TArray<int32>& OutAuthoredChannels, int32& OutDropped, FString* OutError)
{
	using namespace MantleRuntimeStaticMeshBuilderPrivate;

	OutDescriptions.Reset();
	OutSlots = FMantleStaticMeshSlots();
	OutAuthoredChannels.Reset();
	OutDropped = 0;
	FString SlotError;
	if (!NameStaticSlots(Mesh, OutSlots.SlotNames, SlotError))
	{
		FailStaticMeshBuild(OutError, SlotError);
		return false;
	}

	// The lower LODs when asked for and when their screen sizes are there to switch at.
	const int32 LODCount = bBuildLowerLODs && Mesh.ScreenSizes.Num() == Mesh.LODCount() ? Mesh.LODCount() : 1;
	OutDescriptions.SetNum(LODCount);
	for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
	{
		FString Error;
		const FString What = LODIndex == 0 ? FString(TEXT("the mesh")) : FString::Printf(TEXT("LOD%d"), LODIndex);
		if (!DescribeStaticLOD(Mesh.GetLOD(LODIndex), OutSlots.SlotNames, What, OutDescriptions[LODIndex], OutSlots.SlotByFirstIndex.AddDefaulted_GetRef(), OutDropped, Error))
		{
			FailStaticMeshBuild(OutError, Error);
			return false;
		}
		OutAuthoredChannels.Add(FillUVChannels(OutDescriptions[LODIndex]));
	}
	return true;
}

bool FMantleRuntimeStaticMeshBuilder::Prepare(const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params, FMantlePreparedStaticMesh& Out, FString* OutError)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_Prepare");

	Out = FMantlePreparedStaticMesh();
	TArray<FMeshDescription> Described;
	if (!Describe(Mesh, Params.bBuildLowerLODs, Described, Out.Slots, Out.AuthoredChannels, Out.Dropped, OutError))
	{
		return false;
	}
	TArray<const FMeshDescription*> Descriptions;
	for (const FMeshDescription& Description : Described)
	{
		Descriptions.Add(&Description);
		Out.Triangles += Description.Triangles().Num();
	}
	ComputeSlotUVDensities(Descriptions, Out.AuthoredChannels, Out.Slots.SlotNames, Out.Slots.UVDensities);
	Out.Fill = RenderFillFor(Mesh, Params);
	Out.RenderData = MakeRenderData(Descriptions, Out.AuthoredChannels, Out.Slots.SlotNames, Out.Fill);
	if (!Out.RenderData)
	{
		MantleRuntimeStaticMeshBuilderPrivate::FailStaticMeshBuild(OutError, FString::Printf(TEXT("%d LODs (1 to %d)"), Descriptions.Num(), MAX_STATIC_MESH_LODS));
		return false;
	}
	return true;
}

int64 FMantlePreparedCollision::GetAllocatedBytes() const
{
	int64 Bytes = Vertices.GetAllocatedSize() + Indices.GetAllocatedSize() + MaterialIndices.GetAllocatedSize()
		+ Simple.Boxes.GetAllocatedSize() + Simple.Spheres.GetAllocatedSize() + Simple.Capsules.GetAllocatedSize() + Simple.Hulls.GetAllocatedSize();
	for (const FMantleStaticMeshHull& Hull : Simple.Hulls)
	{
		Bytes += Hull.Vertices.GetAllocatedSize();
	}
	return Bytes;
}

bool FMantleRuntimeStaticMeshBuilder::PrepareCollision(const FMantleStaticMeshData& Mesh, FMantlePreparedCollision& Out, FString* OutError)
{
	using namespace MantleRuntimeStaticMeshBuilderPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_PrepareCollision");

	Out = FMantlePreparedCollision();
	TArray<FName> SlotNames;
	FString Error;
	if (!NameStaticSlots(Mesh, SlotNames, Error) || !CheckStaticLOD(Mesh, SlotNames, TEXT("the mesh"), Error))
	{
		FailStaticMeshBuild(OutError, Error);
		return false;
	}

	// Shapes that answer complex queries too leave no use for the triangles (FinishStaticMeshBuild's rule).
	const bool bTriangles = !(Mesh.Collision.HasShapes() && Mesh.Collision.bSimpleAsComplex);
	// The order is the engine's (UStaticMesh::GetPhysicsTriMeshDataCheckComplex): sections as they are in the file, vertices numbered by first use with one map across them.
	TArray<int32> Numbers;
	if (bTriangles)
	{
		Numbers.Init(INDEX_NONE, Mesh.Positions.Num());
		Out.Vertices.Reserve(Mesh.Positions.Num());
		Out.Indices.Reserve(Mesh.Indices.Num() / 3);
		Out.MaterialIndices.Reserve(Mesh.Indices.Num() / 3);
	}
	const auto Number = [&Mesh, &Numbers, &Out](const uint32 Vertex)
	{
		int32& Found = Numbers[Vertex];
		if (Found == INDEX_NONE)
		{
			Found = Out.Vertices.Add(Mesh.Positions[Vertex]);
		}
		return Found;
	};
	bool bAnyTriangle = false;
	for (const FMantleSkinnedMeshSection& Section : Mesh.Sections)
	{
		const int32 End = Section.FirstIndex + Section.IndexCount;
		for (int32 First = Section.FirstIndex; First + 2 < End; First += 3)
		{
			const uint32 A = Mesh.Indices[First];
			const uint32 B = Mesh.Indices[First + 1];
			const uint32 C = Mesh.Indices[First + 2];
			if (A == B || B == C || A == C)
			{
				continue;
			}
			bAnyTriangle = true;
			if (!bTriangles)
			{
				continue;
			}
			FTriIndices Triangle;
			Triangle.v0 = Number(A);
			Triangle.v1 = Number(B);
			Triangle.v2 = Number(C);
			Out.Indices.Add(Triangle);
			Out.MaterialIndices.Add(static_cast<uint16>(Section.MaterialIndex));
		}
	}
	if (!bAnyTriangle)
	{
		Out = FMantlePreparedCollision();
		FailStaticMeshBuild(OutError, TEXT("no triangle of the mesh names three different vertices"));
		return false;
	}
	Out.Simple = Mesh.Collision;
	return true;
}

UMantleMeshCollisionSource* FMantleRuntimeStaticMeshBuilder::MakeCollisionBody(FMantlePreparedCollision&& Prepared)
{
	using namespace MantleRuntimeStaticMeshBuilderPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_MakeCollisionBody");
	check(IsInGameThread());

	UMantleMeshCollisionSource* Source = NewObject<UMantleMeshCollisionSource>(GetTransientPackage());
	UBodySetup* Body = NewObject<UBodySetup>(Source);
	// As UStaticMesh::CreateBodySetup sets up a mesh's own.
	Body->DefaultInstance.SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Body->bSupportUVsAndFaceRemap = false;
	FillCollisionBody(*Body, Prepared.Simple.HasShapes() ? &Prepared.Simple : nullptr);
	Source->Body = Body;
	Source->SetTriangles(MoveTemp(Prepared.Vertices), MoveTemp(Prepared.Indices), MoveTemp(Prepared.MaterialIndices));
	Prepared = FMantlePreparedCollision();
	return Source;
}

void FMantleRuntimeStaticMeshBuilder::AttachCollisionBody(UStaticMesh& Mesh, UMantleMeshCollisionSource& Source)
{
	using namespace MantleRuntimeStaticMeshBuilderPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_AttachCollisionBody");
	check(IsInGameThread());
	check(Source.Body);

	Source.ReplacedBody = Mesh.GetBodySetup();
	Mesh.SetBodySetup(Source.Body);
	// A hit's face index is counted over the sections that collide (UStaticMeshComponent::GetMaterialFromCollisionFaceIndex).
	if (FStaticMeshRenderData* RenderData = Mesh.GetRenderData())
	{
		for (int32 LODIndex = 0; LODIndex < RenderData->LODResources.Num(); ++LODIndex)
		{
			FStaticMeshSectionArray& Sections = RenderData->LODResources[LODIndex].Sections;
			for (int32 Section = 0; Section < Sections.Num(); ++Section)
			{
				Sections[Section].bEnableCollision = true;
#if WITH_EDITOR
				FMeshSectionInfo Info = Mesh.GetSectionInfoMap().Get(LODIndex, Section);
				Info.bEnableCollision = true;
				Mesh.GetSectionInfoMap().Set(LODIndex, Section, Info);
#endif
			}
		}
	}
	EnsureNavCollision(Mesh);
}

void FMantleRuntimeStaticMeshBuilder::ComputeSlotUVDensities(const TConstArrayView<const FMeshDescription*> Descriptions, const TConstArrayView<int32> AuthoredChannels,
	const TArray<FName>& SlotNames, TArray<FVector4f>& OutDensities)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("MantleStaticMesh_UVDensity");
	constexpr int32 Channels = TEXSTREAM_MAX_NUM_UVCHANNELS;
	TArray<FVector4f> Weighted;
	TArray<FVector4f> Weights;
	Weighted.Init(FVector4f::Zero(), SlotNames.Num());
	Weights.Init(FVector4f::Zero(), SlotNames.Num());

	// One triangle's say: its weight sqrt(area) and its density sqrt(area / UV area) (UVChannelDensity.h, FUVDensityAccumulator::PushTriangle).
	struct FElement
	{
		float Weight;
		float Density;
	};
	TArray<FElement> Elements[Channels];
	for (int32 LODIndex = 0; LODIndex < Descriptions.Num(); ++LODIndex)
	{
		const FMeshDescription& Description = *Descriptions[LODIndex];
		FStaticMeshConstAttributes Attributes(Description);
		const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
		const TVertexInstanceAttributesConstRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		const TPolygonGroupAttributesConstRef<FName> GroupSlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		const int32 ChannelCount = FMath::Min3(Channels, UVs.GetNumChannels(), AuthoredChannels.IsValidIndex(LODIndex) ? AuthoredChannels[LODIndex] : 1);
		for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
		{
			const int32 Slot = SlotNames.IndexOfByKey(GroupSlotNames[Group]);
			if (Slot == INDEX_NONE)
			{
				continue;
			}
			for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
			{
				Elements[Channel].Reset();
			}
			for (const FTriangleID Triangle : Description.GetPolygonGroupTriangles(Group))
			{
				const TArrayView<const FVertexInstanceID> Corners = Description.GetTriangleVertexInstances(Triangle);
				const FVector3f P0 = Positions[Description.GetVertexInstanceVertex(Corners[0])];
				const FVector3f P1 = Positions[Description.GetVertexInstanceVertex(Corners[1])];
				const FVector3f P2 = Positions[Description.GetVertexInstanceVertex(Corners[2])];
				// Twice the areas, both (FUVDensityAccumulator::GetTriangleArea and GetUVChannelArea): the ratio is the same.
				const float Area = FVector3f::CrossProduct(P1 - P0, P2 - P0).Size();
				if (Area <= UE_SMALL_NUMBER)
				{
					continue;
				}
				for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
				{
					const FVector2f UV01 = UVs.Get(Corners[1], Channel) - UVs.Get(Corners[0], Channel);
					const FVector2f UV02 = UVs.Get(Corners[2], Channel) - UVs.Get(Corners[0], Channel);
					const float UVArea = FMath::Abs(UV01.X * UV02.Y - UV01.Y * UV02.X);
					if (UVArea > UE_SMALL_NUMBER)
					{
						Elements[Channel].Add(FElement{ FMath::Sqrt(Area), FMath::Sqrt(Area / UVArea) });
					}
				}
			}
			for (int32 Channel = 0; Channel < ChannelCount; ++Channel)
			{
				// The lowest and highest 10% by density are left out (FUVDensityAccumulator::AccumulateDensity): a few stretched triangles do not move the answer.
				TArray<FElement>& Sorted = Elements[Channel];
				Sorted.Sort([](const FElement& A, const FElement& B) { return A.Density < B.Density; });
				const int32 Threshold = FMath::FloorToInt(0.1f * static_cast<float>(Sorted.Num()));
				for (int32 Index = Threshold; Index < Sorted.Num() - Threshold; ++Index)
				{
					Weighted[Slot][Channel] += Sorted[Index].Density * Sorted[Index].Weight;
					Weights[Slot][Channel] += Sorted[Index].Weight;
				}
			}
		}
	}

	OutDensities.SetNum(SlotNames.Num());
	for (int32 Slot = 0; Slot < SlotNames.Num(); ++Slot)
	{
		for (int32 Channel = 0; Channel < Channels; ++Channel)
		{
			OutDensities[Slot][Channel] = Weights[Slot][Channel] > UE_SMALL_NUMBER ? Weighted[Slot][Channel] / Weights[Slot][Channel] : 0.0f;
		}
	}
}

UStaticMesh* FMantleRuntimeStaticMeshBuilder::Build(const FMantleStaticMeshData& Mesh, const FMantleStaticMeshBuildParams& Params, FString* OutError)
{
	if (!IsInGameThread())
	{
		return MantleRuntimeStaticMeshBuilderPrivate::FailStaticMeshBuild(OutError, TEXT("static meshes are built on the game thread"));
	}
	FMantlePreparedStaticMesh Prepared;
	if (!Prepare(Mesh, Params, Prepared, OutError))
	{
		return nullptr;
	}
	return BuildPrepared(Mesh, MoveTemp(Prepared), Params, OutError);
}

UStaticMesh* FMantleRuntimeStaticMeshBuilder::BuildPrepared(const FMantleStaticMeshData& Mesh, FMantlePreparedStaticMesh&& Prepared, const FMantleStaticMeshBuildParams& Params, FString* OutError)
{
	using namespace MantleRuntimeStaticMeshBuilderPrivate;

	if (!IsInGameThread())
	{
		return FailStaticMeshBuild(OutError, TEXT("static meshes are built on the game thread"));
	}
	if (!Prepared.RenderData || !(Prepared.Fill == RenderFillFor(Mesh, Params)))
	{
		return FailStaticMeshBuild(OutError, TEXT("the mesh was not prepared for these build settings"));
	}
	const int32 LODCount = Prepared.RenderData->LODResources.Num();
	UStaticMesh* Built = FinishStaticMeshBuild(Mesh, Prepared, Params, OutError);
	if (Built)
	{
		UE_LOG(LogMantle, Verbose, TEXT("MANTLE_STATICMESH built %s: %d vertices, %d triangles over %d LOD(s), %d sections, %d simple collision shape(s) (%d degenerate dropped)"),
			*Built->GetName(), Mesh.VertexCount(), Prepared.Triangles, LODCount, Mesh.Sections.Num(), Mesh.Collision.ShapeCount(), Prepared.Dropped);
	}
	return Built;
}
