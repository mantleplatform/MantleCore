// Copyright Joshua Eger. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

/** For tests of what follows the local player's view (terrain grass, Scatter cells, shadow distances): a game world with a local player to move. */
namespace MantleTestView
{
	/**
	 * A game world with one local player and no camera, so the view is where the controller stands (APlayerController::GetPlayerViewPoint). The
	 * code under test finds it the way it does in a game, through UEngine::GetFirstLocalPlayerController.
	 */
	class FViewWorld
	{
	public:
		UWorld* World = nullptr;
		APlayerController* Controller = nullptr;

		FViewWorld()
		{
			World = GEngine ? UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false) : nullptr;
			if (!World)
			{
				return;
			}
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			// Never started: it is only what the engine asks for the world's local player.
			Context.OwningGameInstance = NewObject<UGameInstance>(GEngine);
			Controller = World->SpawnActor<APlayerController>();
			if (Controller)
			{
				Controller->Player = NewObject<ULocalPlayer>(GEngine);
				// A world that is not playing does not list the controllers spawned in it.
				World->AddController(Controller);
			}
		}

		~FViewWorld()
		{
			if (Controller)
			{
				Controller->Player = nullptr;
			}
			if (World)
			{
				GEngine->DestroyWorldContext(World);
				World->DestroyWorld(false);
			}
			GFrameCounter = Frame;
		}

		FViewWorld(const FViewWorld&) = delete;
		FViewWorld& operator=(const FViewWorld&) = delete;

		/** Whether the engine finds the player, so what is under test has a view. */
		bool HasView() const
		{
			return Controller && GEngine->GetFirstLocalPlayerController(World) == Controller;
		}

		void MoveView(const FVector& Location) const
		{
			// A controller hides SetActorLocation; this is the public way to stand it somewhere.
			Controller->SetInitialLocationAndRotation(Location, FRotator::ZeroRotator);
		}

		/** An actor with a movable root, at the origin. */
		AActor* SpawnOwner(const FVector& Scale = FVector::OneVector) const
		{
			AActor* Owner = World->SpawnActor<AActor>();
			if (Owner)
			{
				USceneComponent* Root = NewObject<USceneComponent>(Owner);
				Root->SetMobility(EComponentMobility::Movable);
				Owner->SetRootComponent(Root);
				Root->RegisterComponent();
				Owner->SetActorScale3D(Scale);
			}
			return Owner;
		}

	private:
		/** Put back at the end: Tick counts frames, since the components' budgets are per frame. */
		uint64 Frame = GFrameCounter;
	};

	/** Sets a console variable for one test and puts it back. */
	class FConsoleValue
	{
	public:
		FConsoleValue(const TCHAR* Name, const int32 Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Variable)
			{
				Saved = Variable->GetString();
				Set(Value);
			}
		}

		~FConsoleValue()
		{
			if (Variable)
			{
				Variable->Set(*Saved, ECVF_SetByCode);
			}
		}

		FConsoleValue(const FConsoleValue&) = delete;
		FConsoleValue& operator=(const FConsoleValue&) = delete;

		void Set(const int32 Value) const
		{
			if (Variable)
			{
				Variable->Set(Value, ECVF_SetByCode);
			}
		}

		bool IsValid() const { return Variable != nullptr; }

	private:
		IConsoleVariable* Variable = nullptr;
		FString Saved;
	};

	/**
	 * A row of square cells along X, each standing as one instanced mesh component whose relative location is the cell's corner, as terrain grass
	 * and Scatter cells build them. Distances are from the view's X to the cell, as theirs are when the view is over the row.
	 */
	struct FCellRow
	{
		AActor* Owner = nullptr;
		double Origin = 0.0;
		double Side = 1.0;
		/** The instances each cell holds when it stands. */
		TArray<int32> Counts;

		double Middle(const int32 Cell) const { return Origin + (Cell + 0.5) * Side; }

		double Distance(const double ViewX, const int32 Cell) const
		{
			const double Low = Origin + Cell * Side;
			return FMath::Max3(Low - ViewX, 0.0, ViewX - (Low + Side));
		}

		/** The numbers of the cells that stand, in order. */
		TArray<int32> Standing() const
		{
			TArray<int32> Out;
			for (UActorComponent* Component : Owner->GetInstanceComponents())
			{
				if (const UInstancedStaticMeshComponent* Ism = Cast<UInstancedStaticMeshComponent>(Component))
				{
					Out.Add(FMath::RoundToInt32((Ism->GetRelativeLocation().X - Origin) / Side));
				}
			}
			Out.Sort();
			return Out;
		}

		int64 StandingInstances() const
		{
			int64 Total = 0;
			for (UActorComponent* Component : Owner->GetInstanceComponents())
			{
				if (const UInstancedStaticMeshComponent* Ism = Cast<UInstancedStaticMeshComponent>(Component))
				{
					Total += Ism->GetInstanceCount();
				}
			}
			return Total;
		}

		/** The cells within Reach of ViewX that hold anything. */
		TArray<int32> Within(const double ViewX, const double Reach) const
		{
			TArray<int32> Out;
			for (int32 Cell = 0; Cell < Counts.Num(); ++Cell)
			{
				if (Counts[Cell] > 0 && Distance(ViewX, Cell) <= Reach)
				{
					Out.Add(Cell);
				}
			}
			return Out;
		}
	};

	inline bool HasAll(const TArray<int32>& Cells, const TArray<int32>& Wanted)
	{
		return !Wanted.ContainsByPredicate([&Cells](const int32 Cell) { return !Cells.Contains(Cell); });
	}

	inline FString CellList(const TArray<int32>& Cells)
	{
		return FString::JoinBy(Cells, TEXT(" "), [](const int32 Cell) { return FString::FromInt(Cell); });
	}

	/**
	 * Ticks Component frame by frame until every cell of Wanted stands and nothing has changed for longer than a few of its looks at the view (each
	 * 0.2 s), then gives the cells that stand. Gives up after 20 s and gives what stands then, for the caller's checks to fail on.
	 */
	inline TArray<int32> Settle(UActorComponent& Component, const FCellRow& Row, const TArray<int32>& Wanted)
	{
		constexpr double QuietSeconds = 0.7;
		constexpr double GiveUpSeconds = 20.0;
		const double Start = FPlatformTime::Seconds();
		double LastChange = Start;
		TArray<int32> Last = Row.Standing();
		for (;;)
		{
			++GFrameCounter;
			Component.TickComponent(0.005f, LEVELTICK_All, nullptr);
			TArray<int32> Now = Row.Standing();
			const double Seconds = FPlatformTime::Seconds();
			if (Now != Last)
			{
				Last = MoveTemp(Now);
				LastChange = Seconds;
			}
			if ((Seconds - LastChange > QuietSeconds && HasAll(Last, Wanted)) || Seconds - Start > GiveUpSeconds)
			{
				return Last;
			}
			FPlatformProcess::Sleep(0.005f);
		}
	}

	/**
	 * The rule a full limit follows, checked from outside: no more than Cap instances stand, and a cell within Reach is only missing when taking down
	 * every standing cell more than one cell farther away would still not make room for it.
	 */
	inline void CheckNearestStand(FAutomationTestBase& Test, const TCHAR* When, const FCellRow& Row, const TArray<int32>& Standing, const double ViewX,
		const double Reach, const int64 Cap)
	{
		const int64 Total = Row.StandingInstances();
		Test.TestTrue(*FString::Printf(TEXT("%s: %lld instances stand, at most the limit of %lld"), When, static_cast<long long>(Total), static_cast<long long>(Cap)), Total <= Cap);
		for (const int32 Cell : Row.Within(ViewX, Reach))
		{
			if (Standing.Contains(Cell))
			{
				continue;
			}
			int64 Farther = 0;
			for (const int32 Other : Standing)
			{
				if (Row.Counts.IsValidIndex(Other) && Row.Distance(ViewX, Other) > Row.Distance(ViewX, Cell) + Row.Side * 1.01)
				{
					Farther += Row.Counts[Other];
				}
			}
			Test.TestTrue(*FString::Printf(TEXT("%s: cell %d is only missing because no farther cells could make way for it (standing: %s)"), When, Cell, *CellList(Standing)),
				Total + Row.Counts[Cell] - Farther > Cap);
		}
	}

	/** Walks the view along Row under a limit of five and a half cells, then lifts the limit. Component's reach is Reach, at least eight cells. */
	inline void WalkUnderALimit(FAutomationTestBase& Test, const FViewWorld& View, UActorComponent& Component, const FCellRow& Row, const double ViewY,
		const double Reach, const int64 Cap, const FConsoleValue& Limit)
	{
		auto MoveTo = [&View, &Row, ViewY](const int32 Cell) { View.MoveView(FVector(Row.Middle(Cell), ViewY, 200.0)); };

		MoveTo(2);
		TArray<int32> Standing = Settle(Component, Row, { 1, 2, 3 });
		Test.TestTrue(*FString::Printf(TEXT("the cells around the view stand (%s)"), *CellList(Standing)), HasAll(Standing, { 1, 2, 3 }));
		CheckNearestStand(Test, TEXT("at the start"), Row, Standing, Row.Middle(2), Reach, Cap);

		// Six cells on, still within reach of where it began: what stood there has to make way.
		MoveTo(8);
		Standing = Settle(Component, Row, { 7, 8, 9 });
		Test.TestTrue(*FString::Printf(TEXT("the cells ahead stand after the walk (%s)"), *CellList(Standing)), HasAll(Standing, { 7, 8, 9 }));
		Test.TestTrue(TEXT("the farthest cell left behind is still in reach"), Row.Distance(Row.Middle(8), 0) <= Reach);
		Test.TestFalse(TEXT("and made way for them"), Standing.Contains(0));
		CheckNearestStand(Test, TEXT("after the walk"), Row, Standing, Row.Middle(8), Reach, Cap);

		// Back again: a cell that made way stands once more.
		MoveTo(2);
		Standing = Settle(Component, Row, { 1, 2, 3 });
		Test.TestTrue(*FString::Printf(TEXT("the first cells stand again on the way back (%s)"), *CellList(Standing)), HasAll(Standing, { 1, 2, 3 }));
		CheckNearestStand(Test, TEXT("on the way back"), Row, Standing, Row.Middle(2), Reach, Cap);

		// Room for all: every cell the limit turned away comes back without the view moving.
		Limit.Set(1000000);
		const TArray<int32> InReach = Row.Within(Row.Middle(2), Reach);
		Standing = Settle(Component, Row, InReach);
		Test.TestTrue(*FString::Printf(TEXT("with room, every cell in reach stands (%s of %s)"), *CellList(Standing), *CellList(InReach)), HasAll(Standing, InReach));
		for (const int32 Cell : Standing)
		{
			Test.TestTrue(*FString::Printf(TEXT("cell %d is within reach and a cell's width"), Cell), Row.Distance(Row.Middle(2), Cell) <= Reach + Row.Side);
		}
		int64 Expected = 0;
		for (const int32 Cell : Standing)
		{
			Expected += Row.Counts.IsValidIndex(Cell) ? Row.Counts[Cell] : 0;
		}
		Test.TestEqual(TEXT("each cell stands once, with all its instances"), Row.StandingInstances(), Expected);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
