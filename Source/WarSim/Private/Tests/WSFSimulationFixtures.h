// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Elements/WSFElementReactionMatrix.h"

/** 测试仅使用临时表与规则。每个用例独立创建，不加载地图、动画、资产包或宿主游戏模式。 */
namespace WarSimFixtures
{
	inline const FName Heavy(TEXT("Heavy"));
	inline const FName Shield(TEXT("Shield"));
	inline const FName Charge(TEXT("Charge"));
	inline const FName Direct(TEXT("Direct"));
	inline const FName Arc(TEXT("Arc"));
	void BuildTroops(TMap<FName, FWSFTroopTableRow>& Rows);
	void BuildPalette(TArray<TObjectPtr<UWSFTerrainProfile>>& Palette);

	/** 两支静态小队夹一条短水道。施法与解算均由正式战局执行。 */
	struct FWaterTest
	{
		enum : int32 { Caster = 1, Freeze = 0, Wind, Oil, Breach };
		static constexpr int32 X = 16, DamY = 10;
		FWSFBattleInitContext InitContext;
		FWSFBattleField25D BattleField;
		TMap<FName, FWSFTroopTableRow> TroopTable;
		TMap<FName, FWSFHeroTableRow> HeroTable;
		FVector2f WaterTarget, DamTarget;
		FWaterTest();
		static void FillChannel(FWSFBattleSimulation& Sim);
	};
}
#endif
