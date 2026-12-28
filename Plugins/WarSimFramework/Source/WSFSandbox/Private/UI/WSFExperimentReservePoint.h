// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WSFBattleOrders.h"
#include "WSFExperimentReservePoint.generated.h"

class FWSFBattleSimulation;
struct FWSFSquadSpawnSnapshot;

/** 沙盒专用增援起点。位置和朝向取自关卡摆放，兵种与表现取自本局剧本表。
 *  放置后只列出这些起点，不影响正式场景的初始军团和战斗模拟。
 */
UCLASS()
class AWSFExperimentReservePoint : public AActor
{
	GENERATED_BODY()

public:
	AWSFExperimentReservePoint();

	UPROPERTY(EditAnywhere, Category = "WSF|Reinforcements")
	FName TroopRow;

	UPROPERTY(EditAnywhere, Category = "WSF|Reinforcements", meta = (ClampMin = "1"))
	int32 Count = 1;

	UPROPERTY(EditAnywhere, Category = "WSF|Reinforcements")
	bool bRightSide = false;

	UPROPERTY(EditAnywhere, Category = "WSF|Reinforcements")
	EWSFFormationType Formation = EWSFFormationType::CloseLine;

	FWSFSquadSpawnSnapshot Describe(const FWSFBattleSimulation& Sim) const;
};
