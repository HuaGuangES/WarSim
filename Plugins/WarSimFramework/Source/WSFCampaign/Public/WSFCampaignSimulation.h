// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "WSFCampaignWater.h"

/** 战略层补充开工条件。空间原因沿用网格检查顺序，界面只负责翻译。 */
enum class EWSFBuildCheck : uint8 { Allowed, Invalid, Encounter, Materials, Bounds, Occupied, Terrain };

struct FWSFBattleInitContext;
struct FWSFBattleResult;

/**
 * @file WSFCampaignSimulation.h
 * @brief 战略时段管线。先结算生产与补给，再按道路事件推进。遭遇冻结时钟，战报通过校验后续行。
 */

/** 最近一次时段推进的只读轨迹，供视图沿实际经过的边插值。进度统一从道路 NodeA 起算。 */
struct FWSFCampaignLeg
{
	FWSFArmyId Army;
	int32 EdgeId = INDEX_NONE;
	float BeginTime = 0.0f;
	float EndTime = 0.0f;
	float BeginProgress = 0.0f;
	float EndProgress = 0.0f;
};

/** 只记录本时段真实发生的粮食转移。属于结算回执，不参与下次计算或正式存档。 */
struct FWSFSupplyReceipt
{
	FWSFSettlementId Source;
	int32 Amount = 0;
};

/** 上一结算时段的到账明细。建筑编号对应结算当时的实例，拆建后不回算。 */
struct FWSFCityReceipt
{
	struct FBonus
	{
		int32 Recipient;
		int32 Source;
		int32 Grain;
	};
	int64 Phase = INDEX_NONE;
	int32 BaseGrain = 0;
	int32 BonusGrain = 0;
	int32 Materials = 0;
	int32 Supplied = 0;
	TArray<FBonus> Bonuses;
};

class WSFCAMPAIGN_API FWSFCampaignSimulation
{
public:
	/** 仅在全量验证成功后替换现有战局。宿主可通过相同入口提供新剧本。 */
	bool Initialize(FWSFCampaignState Initial);
	const FWSFCampaignState& GetState() const { return State; }
	TConstArrayView<FWSFCampaignLeg> GetRecentLegs() const { return RecentLegs; }
	bool HasEncounter() const { return State.Encounter.Left.IsValid(); }

	const FWSFCampaignCity* FindCity(FWSFSettlementId Id) const;
	const FWSFCampaignArmy* FindArmy(FWSFArmyId Id) const;
	FVector2f GetMapPosition(const FWSFCampaignArmy& Army) const;

	/** 按实际秒数推进日历，返回已进入的时段数。暂停与遭遇均不累计欠帧。 */
	int32 Advance(float DeltaSeconds);
	void SetPaused(bool bPaused) { State.Clock.SetPaused(bPaused); }
	void SetTimeScale(float Scale);

	/** 暂停时跨到下一时段边界，仍然暂停。遭遇冻结期间拒绝所有地图命令。 */
	bool StepPhase();
	/** 指定本城下一次时段结算起使用的雨强和潜在蒸散率（毫米/小时），直到再次设置。
	 *  同一时段以最后一次有效设置为准。开启气象联动时按环境湿润度等修正，已校准的输入应关闭。
	 *  不重算历史水量，不改变战术天气倍率。遭遇冻结、未启用水文或参数无效时拒绝。 */
	bool SetCityWaterWeather(FWSFSettlementId City, float RainMmPerHour, float EvaporationMmPerHour, bool bUseBattleWeather);
	/** 同时设置雨雪、基准气温和蒸散需求。保留资产中的战术时间倍率，不改变既有水量。 */
	bool SetCityWaterWeather(FWSFSettlementId City, const FWSFWaterWeather& Weather);
	/** 修改指定设施的下期闸门开度或永久溃坝。只影响战略水利设施，不改场地原有的固定坝墙与战局副本。 */
	bool SetCityGateOpening(FWSFSettlementId City, int32 Id, float Opening);
	bool BreachCityDam(FWSFSettlementId City, int32 Id);
	/** 代价零表示封锁。占用中的路段保持入边条件，拒绝改动，后续路段到站重算。 */
	bool SetRoadCost(int32 EdgeId, float Cost);
	/** 无驻军节点可换控制方，INDEX_NONE 为中立。 */
	bool SetControl(FWSFSettlementId Site, int32 Group);
	/** 预览自下一节点至目标的路径，不影响正在通过的路段。 */
	bool PreviewRoute(FWSFArmyId Id, TArray<FWSFGraphNodeId>& Nodes) const;
	const FWSFSupplyReceipt* GetSupply(FWSFArmyId Id) const { return Supplies.Find(Id); }

	/** 仅允许驻扎集团军改令，拒绝不可达目标与过期句柄。 */
	bool March(FWSFArmyId Army, FWSFSettlementId Destination);

	/** 预检与提交使用相同的资源、地形、占地和尺寸约束。 */
	EWSFBuildCheck CheckBuild(FWSFSettlementId City, const FWSFConstructionSpec& Spec, FIntPoint Anchor, int32 Rotation) const;
	/** 仅为正在查看的城池记录回执。切换、读档即清空，不进入存档或影响结算。 */
	void ObserveCity(FWSFSettlementId Id) { ObservedCity = Id; Receipt = {}; }
	const FWSFCityReceipt& GetCityReceipt() const { return Receipt; }
	/** 水量变化与产粮不依赖观察对象。只读视图随下次时段结算或重新装配失效。 */
	const FWSFCityWaterReceipt* GetCityWaterReceipt(FWSFSettlementId Id) const { return WaterReceipts.Find(Id); }
	TConstArrayView<FWSFRiverReceipt> GetRiverReceipts() const { return RiverReceipts; }

	bool CanBuild(FWSFSettlementId City, const FWSFConstructionSpec& Spec, FIntPoint Anchor, int32 Rotation) const;
	int32 Build(FWSFSettlementId City, const FWSFConstructionSpec& Spec, FIntPoint Anchor, int32 Rotation);
	bool Demolish(FWSFSettlementId City, int32 BuildingId);

	/** 以遭遇快照覆盖双方阵营、参战者、战略时刻和随机种子（战略种子异或遭遇序号）。
	 *  默认部署锚点在世界 X 轴正负 600 厘米处。宿主可在成功返回后调整部署，再交给战斗层。
	 *  规则、技能映射和除时辰外的环境值保持原状。无遭遇时返回 false，不改写上下文。 */
	bool PrepareBattle(FWSFBattleInitContext& Context) const;

	/** 校验双方阵营、编制与战报人数守恒。旧序列号、缺项或重复项不改变战略状态。 */
	bool ResolveBattle(int64 Serial, const FWSFBattleResult& Result, const FWSFCityBattleChanges* Changes = nullptr);

	/** 含版本及校验值的内存存档。读取失败不覆盖现有战局。 */
	bool Save(TArray<uint8>& Bytes) const;
	bool Load(TConstArrayView<uint8> Bytes);

private:
	FWSFCampaignState State;
	FWSFSettlementId ObservedCity;
	FWSFCityReceipt Receipt;
	TMap<FWSFSettlementId, FWSFCityWaterReceipt> WaterReceipts;
	TArray<FWSFRiverReceipt> RiverReceipts;
	TArray<FWSFCampaignLeg> RecentLegs;
	TMap<FWSFArmyId, FWSFSupplyReceipt> Supplies;
	/** 同一补给阶段内，默认地形规则下的最近仓库下标。控制权和库存补入只会发生在阶段之外。 */
	TMap<FWSFSettlementId, int32> SupplySources;
	bool bInitialized = false;

	void BeginPhase();
	bool AdvanceCityWater();
	FWSFCityWater* FindEditableWater(FWSFSettlementId Id);
	static bool ValidateWaterRoutes(FWSFCampaignState& Initial);
	void ContinuePhase();
	void Produce(FWSFCampaignCity& City);
	void Supply(FWSFCampaignArmy& Army);
	void ChooseDestination(FWSFCampaignArmy& Army);
	bool EnterRoad(FWSFCampaignArmy& Army);
	bool CheckEncounter();
	void CaptureUndefended();
	void Retreat(FWSFCampaignArmy& Army);
};
