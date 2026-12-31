// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFHeroTypes.h"
#include "Grid/WSFCityGrid2D.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFCampaignTypes.h"
#include "WSFCampaignState.generated.h"

/**
 * @file WSFCampaignState.h
 * @brief 战略层可持久化的权威状态。图节点维护唯一归属，城建与行军均通过完整句柄引用节点。
 */

/** 城建项目的成本和产出快照，入队后不依赖外部配置对象。 */
USTRUCT()
struct WSFCAMPAIGN_API FWSFConstructionSpec
{
	GENERATED_BODY()

	/** 建筑模板标识。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FName Type;

	/** 未旋转占地，单位为格。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FIntPoint Size = FIntPoint(1, 1);

	/** 开工时从据点一次扣除的建设资源。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Cost = 0;

	/** 占用施工队的时段数。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Phases = 1;

	/** 完工后的每时段粮食产出。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Grain = 0;

	/** 完工后的每时段建设资源产出。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Materials = 0;

	/** 每个四向相邻的已完工建筑带来的额外粮食。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 NeighborBonus = 0;
};

/** 建筑实例。施工中与已完工项目均保留占地。 */
USTRUCT()
struct WSFCAMPAIGN_API FWSFConstruction
{
	GENERATED_BODY()

	/** 据点内唯一编号，关联空间网格占地。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Id = INDEX_NONE;

	/** 开工时的参数快照。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFConstructionSpec Spec;

	/** 剩余施工时段，零表示已完工。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Remaining = 0;
};

/** 仅保存按城变化的数据。原始场地由场景模块按签名重新绑定。 */
USTRUCT()
struct WSFCAMPAIGN_API FWSFCityGround
{
	GENERATED_BODY()

	/** 城市底图和建设网格的版本签名。空串表示沿用普通战略据点。 */
	UPROPERTY(SaveGame)
	FString Layout;

	/** 每个建设格的原始平均高度。开工时将整个旋转足迹改为同一高度，拆除保留地基。 */
	UPROPERTY(SaveGame)
	TArray<float> Levels;

	/** 与 Levels 同序，已施工的格同时永久清除植被。 */
	UPROPERTY(SaveGame)
	TArray<uint8> Cleared;

	/** 正常战报确认的砍伐、焚毁实例。只记录有稳定标识的实体，升序且不重复。 */
	UPROPERTY(SaveGame)
	TArray<uint64> Removed;

	bool IsBound() const { return !Layout.IsEmpty(); }
};

/** 战斗结算只允许追加本城变更，不替换根资产、其他城市或施工数据。 */
struct WSFCAMPAIGN_API FWSFCityBattleChanges
{
	FWSFSettlementId City;
	FString Layout;
	TArray<uint64> Removed;
};

/** 据点经济与城建状态。 */
USTRUCT()
struct WSFCAMPAIGN_API FWSFCampaignCity
{
	GENERATED_BODY()

	/** 与战略图节点对应的据点。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFSettlementId Id;

	/** 占地与地表掩码。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFCityGrid2D Grid;

	/** 可供友军沿粮道领取的粮食。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Grain = 0;

	/** 可用建设资源。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Materials = 0;

	/** 单调递增，拆除不复用旧编号。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 NextBuildingId = 1;

	/** 按开工顺序排列的施工队列与完工建筑。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	TArray<FWSFConstruction> Buildings;

	UPROPERTY(SaveGame)
	FWSFCityGround Ground;
};

/** 集团军行军状态。路段上的进度始终从出发节点向下一节点递增。 */
USTRUCT()
struct WSFCAMPAIGN_API FWSFCampaignArmy
{
	GENERATED_BODY()

	/** 稳定身份，同时用于决定同刻事件的处理次序。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFArmyId Id;

	/** 所属阵营，Value 对应图节点的 OwnerGroupId。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFFactionId Faction;

	/** 入战兵种表行名。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FName TroopRow;

	/** 可参战人数，零表示已解散。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Soldiers = 60;

	/** 随军武将与成长状态。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	TArray<FWSFHeroInstance> Heroes;

	/** 驻扎据点或当前路段的出发据点。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFSettlementId Station;

	/** 仅在抵达绑定城池的本时段保留。挂起遭遇读档后仍可沿原路部署。 */
	UPROPERTY(SaveGame)
	FWSFSettlementId ArrivalFrom;

	/** 最终目的地，无效表示待命。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFSettlementId Destination;

	/** 当前道路的终点。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFSettlementId Next;

	/** 当前道路，驻扎时无效。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 EdgeId = INDEX_NONE;

	/** 沿当前道路的归一化进度。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	float Progress = 0.0f;

	/** 每时段可消耗的加权路径代价。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	float Speed = 100.0f;

	/** 按道路地形覆盖行军倍率，非正数禁行。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	TArray<FWSFGraphTerrainCostEntry> TerrainCosts;

	/** 随军粮食。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Grain = 0;

	/** 随军粮食上限。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 GrainCapacity = 100;

	/** 每个行军时段消耗的粮食。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Rations = 1;

	/** 当期是否已领取足额口粮，跨战斗续行不重复扣粮。 */
	UPROPERTY(SaveGame)
	bool bSupplied = true;

	/** 空闲时自动寻找代价最低的可达敌方据点。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	bool bAutoMarch = false;
};

/** 等待宿主处理的遭遇。序列号避免旧战报重复写回。 */
USTRUCT()
struct WSFCAMPAIGN_API FWSFCampaignEncounter
{
	GENERATED_BODY()

	/** 本次战局标识，随战略档持久化。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int64 Serial = 0;

	/** 左方集团军。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFArmyId Left;

	/** 右方集团军。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFArmyId Right;
};

/** 完整战略快照。不持有视图、UObject 或宿主世界。 */
USTRUCT()
struct WSFCAMPAIGN_API FWSFCampaignState
{
	GENERATED_BODY()

	/** 日历、倍速及未消费的时段余量。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFCampaignClock Clock;

	/** 拓扑、通行设置与据点归属。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFCampaignGraph Graph;

	/** 按据点句柄排序的内政状态。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	TArray<FWSFCampaignCity> Cities;

	/** 按集团军句柄排序的队列。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	TArray<FWSFCampaignArmy> Armies;

	/** 尚未结算的战局，双方句柄无效表示无遭遇。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	FWSFCampaignEncounter Encounter;

	/** 遭遇中断后尚未完成的本时段行军比例。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	float RemainingPhase = 0.0f;

	/** 断粮时行军速度倍率，限制在 (0, 1]，避免断粮后永久困在道路中。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	float ForageSpeedScale = 0.5f;

	/** 参战武将每战获得的经验。零表示由宿主另行结算。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 BattleExperience = 0;

	/** 每次升级所需经验，零表示只累计经验。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 ExperiencePerLevel = 0;

	/** 生成战局种子的战略初值。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Campaign")
	int32 Seed = 12345;
};
