// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceFreezePlan.h"

FMantlePlaceFreezePlan FMantlePlaceFreezePlan::Make(const FMantlePlace& Place)
{
	FMantlePlaceFreezePlan Plan;
	const TArray<FMantleEntity>& Entities = Place.Entities;
	const int32 Count = Entities.Num();
	TMap<FString, int32> IndexById;
	IndexById.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		IndexById.Add(Entities[Index].Id, Index);
	}

	// Every entity's parent, and whether its chain is broken there (the parent it names is not in the place, or the chain comes back to itself; the parser refuses both).
	TArray<int32> ParentOf;
	ParentOf.Init(INDEX_NONE, Count);
	TBitArray<> Broken(false, Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Entities[Index].Parent.IsEmpty())
		{
			continue;
		}
		if (const int32* Parent = IndexById.Find(Entities[Index].Parent))
		{
			ParentOf[Index] = *Parent;
		}
		else
		{
			Broken[Index] = true;
		}
	}

	// Parents before children, each entity walked once: what an entity needs from above it is then worked out from its parent's answer. A walk to the root for each
	// entity would take a deep chain's length squared, and freeze every server and client that loads it.
	enum class EWalk : uint8 { None, OnWalk, Done };
	TArray<EWalk> WalkState;
	WalkState.Init(EWalk::None, Count);
	TArray<int32> Order;
	Order.Reserve(Count);
	TArray<int32> Walk;
	for (int32 Start = 0; Start < Count; ++Start)
	{
		Walk.Reset();
		int32 Current = Start;
		while (Current != INDEX_NONE && WalkState[Current] == EWalk::None)
		{
			WalkState[Current] = EWalk::OnWalk;
			Walk.Add(Current);
			Current = ParentOf[Current];
		}
		if (Current != INDEX_NONE && WalkState[Current] == EWalk::OnWalk)
		{
			// A loop: cut where it closes.
			ParentOf[Walk.Last()] = INDEX_NONE;
			Broken[Walk.Last()] = true;
		}
		for (int32 At = Walk.Num() - 1; At >= 0; --At)
		{
			WalkState[Walk[At]] = EWalk::Done;
			Order.Add(Walk[At]);
		}
	}

	// Where each entity stands: its own transform, then each ancestor's, innermost first. Past ExactDepth ancestors the rest is taken from the next one's own answer, so a
	// deep chain costs no more than a shallow one. (Not from the parent's straight away: with turned and unevenly scaled Groups the order of multiplying shows.)
	constexpr int32 ExactDepth = 64;
	TArray<FTransform> World;
	World.SetNum(Count);
	// A Group that is not dynamic, under nothing but such Groups.
	TBitArray<> StaticGroup(false, Count);
	for (const int32 Index : Order)
	{
		const FMantleEntity& Entity = Entities[Index];
		FTransform Composed = Entity.Transform;
		int32 Ancestor = ParentOf[Index];
		for (int32 Depth = 0; Depth < ExactDepth && Ancestor != INDEX_NONE; ++Depth)
		{
			Composed = Composed * Entities[Ancestor].Transform;
			Ancestor = ParentOf[Ancestor];
		}
		if (Ancestor != INDEX_NONE)
		{
			Composed = Composed * World[Ancestor];
		}
		World[Index] = Composed;
		const int32 Parent = ParentOf[Index];
		StaticGroup[Index] = Entity.Type == EMantleEntityType::Group && !Entity.bDynamic && !Broken[Index]
			&& (Parent == INDEX_NONE || StaticGroup[Parent]);
	}
	Plan.AllWorld.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Plan.AllWorld.Add(Entities[Index].Id, World[Index]);
	}

	TBitArray<> GroupListed(false, Count);
	TArray<int32> Groups;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FMantleEntity& Entity = Entities[Index];
		const bool bMesh = Entity.Type == EMantleEntityType::StaticMesh || Entity.Type == EMantleEntityType::InstancedMesh;
		const bool bTerrain = Entity.Type == EMantleEntityType::Terrain;
		const bool bScatter = Entity.Type == EMantleEntityType::Scatter;
		const FMantleStaticMeshProps* Props = bMesh ? MantleMeshPropsOf(Entity) : nullptr;
		const bool bBlocking = bTerrain || bScatter || (Props && Props->Collision == EMantleCollision::Blocking);
		if (!bBlocking || Entity.bDynamic)
		{
			continue;
		}
		// Every ancestor must be a Group that isn't dynamic.
		const int32 Parent = ParentOf[Index];
		if (Broken[Index] || (Parent != INDEX_NONE && !StaticGroup[Parent]))
		{
			continue;
		}
		Plan.GeometryIds.Add(Entity.Id);
		Plan.StaticWorld.Add(Entity.Id, World[Index]);
		// The Groups above it that are not listed yet, outermost first. All of a listed Group's own ancestors are listed, so the climb ends there and every Group comes
		// after all of its own ancestors.
		Walk.Reset();
		for (int32 Ancestor = Parent; Ancestor != INDEX_NONE && !GroupListed[Ancestor]; Ancestor = ParentOf[Ancestor])
		{
			GroupListed[Ancestor] = true;
			Walk.Add(Ancestor);
		}
		for (int32 At = Walk.Num() - 1; At >= 0; --At)
		{
			Groups.Add(Walk[At]);
		}
	}
	for (const int32 Group : Groups)
	{
		Plan.GroupIds.Add(Entities[Group].Id);
		Plan.StaticWorld.Add(Entities[Group].Id, World[Group]);
	}
	return Plan;
}
