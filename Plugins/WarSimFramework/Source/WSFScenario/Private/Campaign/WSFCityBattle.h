// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Campaign/WSFCampaignScenario.h"

class UWSFBattleScenarioAsset;
struct FWSFScenarioPlan;

namespace WSFEncounterDeployment
{
	bool FitDefaultArmies(FWSFScenarioPlan& Plan, const FWSFBattleField25D& Field);
}

/** 城建与战斗只使用这一套坐标和建筑包围盒。底图只读，临时副本由场景计划保活。 */
struct FWSFCityBattle
{
	static bool Bind(FWSFCampaignCity& City, const FWSFScenarioSettlement& Site, FString& Error);
	static const FWSFCampaignCity* Encounter(const FWSFCampaignSimulation& Campaign);
	static const FWSFScenarioSettlement* Find(const FWSFCampaignScenarioSettings& Settings, FWSFSettlementId Id);
	static bool DeployFromRoads(const FWSFCampaignSimulation& Campaign, FWSFScenarioPlan& Plan, const FWSFBattleField25D& Field);

	FVector2f Origin = FVector2f::ZeroVector;
	float Pitch = 0;
	UWSFBattleScenarioAsset* Preset = nullptr;

	/** 准备整张城市，不裁剪相机外的通行空间。仅开战需要复制水情，城建直接读取战略快照。 */
	bool Prepare(const FWSFCampaignCity& City, const FWSFScenarioSettlement& Site, FWSFScenarioPlan& Plan,
		FString& Error, ULevel* LoadedLevel = nullptr, bool bForBattle = true);
	AActor* SpawnBuildings(UWorld& World) const;

private:
	struct FBuilding
	{
		UStaticMesh* Mesh = nullptr;
		FTransform Transform;
	};
	TArray<FBuilding> Buildings;
};
