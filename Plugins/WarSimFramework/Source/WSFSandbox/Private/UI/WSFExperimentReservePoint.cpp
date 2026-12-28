// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFExperimentReservePoint.h"

#include "Components/ArrowComponent.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFBattleContracts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFExperimentReservePoint)

AWSFExperimentReservePoint::AWSFExperimentReservePoint()
{
	auto* Facing = CreateDefaultSubobject<UArrowComponent>(TEXT("Facing"));
	SetRootComponent(Facing);
	Facing->SetHiddenInGame(true);
}

FWSFSquadSpawnSnapshot AWSFExperimentReservePoint::Describe(const FWSFBattleSimulation& Sim) const
{
	const auto Location = GetActorLocation();
	return {FWSFSquadId(), bRightSide ? Sim.GetRightFactionId() : Sim.GetLeftFactionId(),
		TroopRow, Count, FVector2f(float(Location.X), float(Location.Y)), float(GetActorRotation().Yaw), Formation};
}
