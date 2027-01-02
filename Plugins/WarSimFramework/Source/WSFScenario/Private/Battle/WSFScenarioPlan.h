// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Battle/WSFBattleScenario.h"
#include "Terrain/WSFTerrainLayers.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetationBattle.h"
#include "UObject/StrongObjectPtr.h"
#include "WSFBattleContracts.h"

/**
 * 只在装配期间保留的有序描述。编辑器预检与运行时都按同一顺序放置障碍、校验阵型和下令。
 * 不缓存上一次运行的槽位、格子视图或障碍句柄。
 */
struct FWSFScenarioPlan
{
	struct FDeployment
	{
		FWSFSquadId Squad;
		TOptional<FVector2f> Goal;
		/** 仅供局内重开的预检使用。剧本原始编制与原始兵种的摆放始终严格验收。 */
		bool bRosterChanged = false;
	};

	struct FBarrier
	{
		AWSFScenarioBarrier* Source = nullptr;
		TArray<FWSFObstacleShape25D> Shapes;
		TArray<int32> GateIndices;
		TArray<FWSFObstacleId> Handles;
	};

	/** 软引用解析结果和临时地表需跨过旧局退出与新局阶段回调，直到仿真与表现分别接管引用。 */
	void Retain(UObject* Asset)
	{
		if (Asset)
		{
			RetainedAssets.Emplace(Asset);
		}
	}

	TArray<TStrongObjectPtr<UObject>> RetainedAssets;
	/** 普通战术入口一次装配只解析一次关卡地形。预检、重开和会话快照共同读取这份临时剧本。 */
	TStrongObjectPtr<UWSFBattleScenarioAsset> MapPreset;
	FWSFBattleInitContext Context;
	TMap<FName, FWSFTroopTableRow> Troops;
	TMap<FName, FWSFHeroTableRow> Heroes;
	TArray<FDeployment> Deployments;
	TArray<UWSFGroupDefinition*> Groups;

	/** 只有关卡摆放能确定主军团是否入组，供预检判断其全部候选兵种是否都需要行为资产。 */
	bool bPrimaryGrouped = false;

	/** 各军团原本的摆放人数，独立于本次启动选项。 */
	TMap<int32, int32> SpawnCounts;
	TArray<FWSFScenarioWaterRegion> WaterRegions;
	/** 来路检查、部署、预览和城建统一读取此快照。摆放物只在装配时参与一次。 */
	FWSFWaterCycleConfig WaterCycle;
	TOptional<FWSFWaterState> WaterState;
	UMaterialInterface* WaterMaterial = nullptr;
	bool BindWater(const UWSFBattleFieldAsset& Asset, ULevel* Source, FString& Error);
	bool bWaterBound = false;
	TArray<FBarrier> Walls;
	/** 同城开战的施工、完工建筑。由城建网格统一解算，和场景墙体分开管理。 */
	TArray<FWSFObstacleShape25D> CityStructures;
	TArray<FWSFScenarioGateState> Gates;
	TArray<FWSFObstacleId> GateHandles;

	/** 场地外观只供本次生成地面使用。材质与各通道贴图由 RetainedAssets 保活，颜色与仿真调色板同步取样。 */
	UMaterialInterface* GroundMaterial = nullptr;
	TArray<FWSFTerrainLayerMaterial> GroundLayerMaterials;
	TArray<FLinearColor> PaletteColors;
	FWSFTerrainLayers GroundLayers;

	/** 仅在需要从权重推导或清理旧缓存时复制。来路试排、战前预检和正式战局共用同一配方索引。 */
	TUniquePtr<FWSFBattleField25D> SurfaceField;
	const FWSFBattleField25D& PreparedField(const FWSFBattleField25D& Source) const
	{
		return SurfaceField ? *SurfaceField : Source;
	}
	/** 本次校验的植被来源，由 RetainedAssets 持有，供静态与动态地面交接时使用。 */
	UWSFBattleFieldAsset* VegetationField = nullptr;
	FWSFVegetationBake VegetationBake;
	/** 由 Deploy 在本局生成。表现通过稳定标识查询动态句柄，破障或烧尽后旧句柄失效。 */
	TMap<uint64, FWSFObstacleId> VegetationHandles;

	/** 战术场景和战略遭遇在首次生成网格之前统一应用场地外观。 */
	AWSFDynamicBattleTerrainActor* SpawnTerrain(UWorld& World) const;

	/** 读取正式场地输入，不读取摆放对象、剧本参战名单或调试字段。 */
	bool BindField(const UWSFBattleScenarioAsset& Preset, FString& Error, bool bEncounter = false);
	/** 必须在收集完当前入口提供的障碍之后检查。没有门的入口不能静默生成永久拦水坝。 */
	bool ValidateDamGates(FString& Error) const;
	/** 保留战略名单、句柄、种子和时辰。空预设表示调用方已选择默认平原，仍须按实际阵型严格部署。 */
	bool PrepareEncounterField(const UWSFBattleScenarioAsset* Preset, FString& Error);

	/** 地图预设与战略交接共用装备技能校验和软引用保活。 */
	bool ResolveHeroes(const UWSFBattleScenarioAsset* Preset, FString& Error);
	/** 按已展开的战略编制解析独立兵种表。预设只提供场地约束和表现策略，失败时不发布部分兵种。 */
	bool ResolveEncounterTroops(UDataTable* SourceTable, const UWSFBattleScenarioAsset* Preset, FString& Error);
	/** 关卡战斗、城建和战略遭遇共用同一组墙体及编号顺序，不读取其他已加载地图的摆放。 */
	bool AddBarriers(ULevel& Source, const FWSFBattleField25D& Field, FString& Error, float FirstWidth = -1.f);
	bool AddBarrier(AWSFScenarioBarrier& Actor, const FWSFBattleField25D& Field, float FirstWidth, FString& Error);
	/** 来路试排和正式部署使用相同的水区覆盖顺序及禁行代价。 */
	bool ApplyInitialWater(const FWSFBattleField25D& Grid, class FWSFEnvironmentSimulator& Env, FString* Error = nullptr) const;
	bool Deploy(FWSFBattleSimulation& Sim, FString& Error, int32* BlockedUnit = nullptr);
	bool Preview(const UWSFBattleScenarioAsset& Preset, FString& Error, bool bFitRoster = false);
};
