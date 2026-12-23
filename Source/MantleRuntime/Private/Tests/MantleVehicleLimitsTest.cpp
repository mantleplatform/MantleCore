// Copyright Joshua Eger. All Rights Reserved.
#include "MantleVehicleAsset.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

// The game types limits.json's vehicle numbers by hand; a number changed there and not here would refuse cars the publish step takes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMantleVehicleLimitsParityTest,
	"Mantle.Vehicle.Limits.MatchTheContract",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMantleVehicleLimitsParityTest::RunTest(const FString&)
{
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("../schema/avatar/limits.json")));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("limits.json loads"), FFileHelper::LoadFileToString(Text, *Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid()))
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Vehicle = Root->GetObjectField(TEXT("placeAssets"))->GetObjectField(TEXT("vehicle"));
	const TSharedPtr<FJsonObject> Body = Vehicle->GetObjectField(TEXT("body"));

	using L = FMantleVehicleLimits;
	const TPair<const TCHAR*, double> Sizes[] = {
		{ TEXT("minWheels"), L::MinWheels }, { TEXT("maxWheels"), L::MaxWheels }, { TEXT("maxTorqueCurvePoints"), L::MaxTorqueCurvePoints },
		{ TEXT("maxLightBeams"), L::MaxLightBeams }, { TEXT("maxGears"), L::MaxGears }, { TEXT("maxCollisionBoxes"), L::MaxCollisionBoxes },
		{ TEXT("wheelMinVertices"), L::WheelMinVertices }, { TEXT("maxLinkageRules"), L::MaxLinkageRules }, { TEXT("maxParts"), L::MaxParts },
		{ TEXT("maxSeatExits"), L::MaxSeatExits }, { TEXT("contactReach"), L::ContactReach }, { TEXT("wheelHandTolerance"), L::WheelHandTolerance },
		{ TEXT("maxAerofoils"), L::MaxAerofoils }, { TEXT("maxThrusters"), L::MaxThrusters }, { TEXT("maxSpinBones"), L::MaxSpinBones },
		{ TEXT("maxRotors"), L::MaxRotors }, { TEXT("minHoverPads"), L::MinHoverPads }, { TEXT("maxHoverPads"), L::MaxHoverPads },
		{ TEXT("maxSteeringCurvePoints"), L::MaxSteeringCurvePoints },
		{ TEXT("maxTrackedWheels"), L::MaxTrackedWheels }, { TEXT("minTrackRoadWheelsPerSide"), L::MinTrackRoadWheelsPerSide },
		{ TEXT("maxTrackRoadWheelsPerSide"), L::MaxTrackRoadWheelsPerSide }, { TEXT("maxTrackRollers"), L::MaxTrackRollers },
	};
	TSet<FString> Known;
	for (const TPair<const TCHAR*, double>& Size : Sizes)
	{
		Known.Add(Size.Key);
		double Value = 0.0;
		TestTrue(FString::Printf(TEXT("%s is in limits.json"), Size.Key), Vehicle->TryGetNumberField(Size.Key, Value));
		TestEqual(FString::Printf(TEXT("%s"), Size.Key), Size.Value, Value);
	}
	for (const auto& Pair : Vehicle->Values)
	{
		if (Pair.Value->Type == EJson::Number)
		{
			const FString Key(Pair.Key.ToView());
			TestTrue(FString::Printf(TEXT("the game checks limits.json's %s"), *Key), Known.Contains(Key));
		}
	}
	TestEqual(TEXT("body.maxTriangles"), static_cast<double>(L::MaxTriangles), Body->GetNumberField(TEXT("maxTriangles")));
	TestEqual(TEXT("body.maxSections"), static_cast<double>(L::MaxSections), Body->GetNumberField(TEXT("maxSections")));
	TestEqual(TEXT("body.maxBones"), static_cast<double>(L::MaxBones), Body->GetNumberField(TEXT("maxBones")));
	TestEqual(TEXT("body.maxInfluencesPerVertex"), static_cast<double>(L::MaxInfluences), Body->GetNumberField(TEXT("maxInfluencesPerVertex")));

	const TSharedPtr<FJsonObject> Ranges = Vehicle->GetObjectField(TEXT("ranges"));
	for (const auto& Pair : Ranges->Values)
	{
		const FString Key(Pair.Key.ToView());
		const TArray<TSharedPtr<FJsonValue>>& Bounds = Pair.Value->AsArray();
		double Min = 0.0, Max = 0.0;
		if (TestTrue(FString::Printf(TEXT("the game has a range for %s"), *Key), L::GetRange(Key, Min, Max)) && Bounds.Num() == 2)
		{
			TestEqual(FString::Printf(TEXT("%s minimum"), *Key), Min, Bounds[0]->AsNumber());
			TestEqual(FString::Printf(TEXT("%s maximum"), *Key), Max, Bounds[1]->AsNumber());
		}
	}
	for (const FString& Range : L::GetRangePaths())
	{
		TestTrue(FString::Printf(TEXT("limits.json has the game's range %s"), *Range), Ranges->HasField(Range));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
