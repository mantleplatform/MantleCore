// Copyright Joshua Eger. All Rights Reserved.
#include "MantlePlaceLimits.h"
#include "MantlePlaceSettingsActor.h"
#include "MantlePlaceValidator.h"

#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

// Check names an actor whose position or scale, or a gravity, is past what a place file takes, before a publish is refused for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantlePlaceLimitsCheckTest,
	"Mantle.Editor.Check.PositionScaleAndGravityLimits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantlePlaceLimitsCheckTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/ false, TEXT("MantlePlaceLimitsCheckTestWorld"));
	if (!TestNotNull(TEXT("a world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		if (World->IsRooted())
		{
			World->RemoveFromRoot();
		}
	};
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
	AMantlePlaceSettingsActor* Settings = World->SpawnActor<AMantlePlaceSettingsActor>();
	if (!TestNotNull(TEXT("the engine cube"), Cube) || !TestNotNull(TEXT("a cube actor"), Actor) || !TestNotNull(TEXT("place settings"), Settings))
	{
		return false;
	}
	Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Actor->SetActorLabel(TEXT("Lost Rock"));

	const auto HasError = [World](const TCHAR* Text)
	{
		return FMantlePlaceValidator::Validate(World).Issues.ContainsByPredicate([Text](const FMantleValidationIssue& Issue)
		{
			return Issue.Severity == EMantleIssueSeverity::Error && Issue.Problem.Contains(Text);
		});
	};

	Actor->SetActorLocation(FVector(FMantlePlaceLimits::MaxWorldCoordinate, 0.0, 0.0));
	Actor->SetActorScale3D(FVector(FMantlePlaceLimits::MaxTransformScale));
	Settings->Gravity = -FMantlePlaceLimits::MaxSettingsGravity;
	TestFalse(TEXT("a position at the limit passes"), HasError(TEXT("too far out")));
	TestFalse(TEXT("so does a scale"), HasError(TEXT("publishes scales up to")));
	TestFalse(TEXT("and a gravity"), HasError(TEXT("has a Gravity of")));

	Actor->SetActorLocation(FVector(0.0, -FMantlePlaceLimits::MaxWorldCoordinate * 2.0, 0.0));
	TestTrue(TEXT("a position past it is named"), HasError(TEXT("too far out")));
	Actor->SetActorLocation(FVector::ZeroVector);
	Actor->SetActorScale3D(FVector(1.0, FMantlePlaceLimits::MaxTransformScale * 2.0, 1.0));
	TestTrue(TEXT("a scale past it is named"), HasError(TEXT("publishes scales up to")));
	Settings->Gravity = FMantlePlaceLimits::MaxSettingsGravity * 2.0;
	TestTrue(TEXT("a gravity past it is named"), HasError(TEXT("has a Gravity of")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
