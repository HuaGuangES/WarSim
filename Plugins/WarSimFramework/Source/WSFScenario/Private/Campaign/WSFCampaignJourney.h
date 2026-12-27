// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "WSFCampaignSimulation.h"
#include "WSFCampaignJourney.generated.h"

/** 单机世界交接。仅跨图期间持有仿真和试验槽，绝不保存旧世界、控制器或战场表现。 */
UCLASS()
class UWSFCampaignJourney final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void CheckArrival(UWorld* World);

	struct FTransfer
	{
		TSharedPtr<FWSFCampaignSimulation> Simulation;
		FWSFFactionId Player;
		FString Target;
		FString Origin;
		FString Message;
		TArray<uint8> Checkpoint;
		FWSFArmyId Selection;
		FWSFSettlementId City;
		bool bOutbound = false;
	};

	uint64 Revision = 0;
	FTransfer Pending;
};
