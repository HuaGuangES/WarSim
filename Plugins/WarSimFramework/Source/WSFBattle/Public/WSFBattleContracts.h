// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFBattleOrders.h"
#include "WSFBattleResult.h"
#include "WSFBattleContracts.generated.h"

/**
 * @file WSFBattleContracts.h
 * @brief 战斗规则与开局输入。继续汇总命令、阵型和战报，已有宿主可保留原包含路径。
 */

/**
 * 单局可调规则。宿主按场景指定战斗时限、军令节奏、地形修正和士气阈值。
 * 技能类别按阶段分别配置，施放者的资源与冷却由技能执行器另行校验。
 */
UCLASS(BlueprintType)
class WSFBATTLE_API UWSFBattleRuleConfig : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 正式交战的时限（秒），追击阶段单独计时。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "1.0"))
	float MaxBattleDurationSeconds = 90.0f;

	/** 胜负确定后允许继续追击的时长（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "0.0"))
	float PursuitPhaseDurationSeconds = 10.0f;

	/** 同一阵营连续下达军令的最短间隔（秒）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "0.0"))
	float MacroCommandGlobalCooldown = 3.0f;

	/** 武将技瞄准期间的时间倍率，默认以正常速度的十分之一推进。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float AimingBulletTimeScale = 0.1f;

	/** 每个基准高差对应的射程加成比例，按连续高差折算。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Elevation")
	float HighGroundRangeBonusPerCliff = 0.15f;

	/** 每个基准高差对应的伤害加成比例。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Elevation")
	float HighGroundDamageBonusPerCliff = 0.12f;

	/** 低处向高处攻击时的命中惩罚系数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Elevation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LowToHighAccuracyPenalty = 0.25f;

	/** 武将受围时保留的最低移动速度比例。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Surround", meta = (ClampMin = "0.05", ClampMax = "1.0"))
	float SurroundMoveSpeedMinRatio = 0.35f;

	/** 包围程度达到上限时的硬直易伤倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Surround", meta = (ClampMin = "1.0"))
	float SurroundStaggerVulnerabilityMax = 1.75f;

	/** 主动举盾时兵种正面防区内的普通攻击伤害倍率。盾牌不提供架枪反冲或额外质量。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Defense", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ShieldFrontDamageScale = 0.6f;

	/** 兵种正面与背面防区以外的普通攻击伤害倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Defense", meta = (ClampMin = "1.0"))
	float FlankDamageMultiplier = 1.12f;

	/** 兵种背面防区内的普通攻击伤害倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Defense", meta = (ClampMin = "1.0"))
	float RearDamageMultiplier = 1.25f;

	/** 侧面受击时的士气冲击倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float FlankMoraleShockMultiplier = 1.5f;

	/** 背面受击时的士气冲击倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float RearMoraleShockMultiplier = 2.2f;

	/** 己方武将阵亡时全军承受的士气冲击量。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float HeroFallenArmyMoraleShock = 24.0f;

	/** 军团进入溃逃状态的士气判定阈值。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float RoutingMoraleThreshold = 15.0f;

	/** 顺风方向的火势蔓延增益系数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Environment", meta = (ClampMin = "1.0"))
	float DownwindFireSpreadBoost = 2.5f;

	/** 白昼能见度受限时的基础视距（厘米）。天气倍率达到 1 时恢复全场视野。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Environment", meta = (ClampMin = "1.0"))
	float DayVisionRadius = 3000.0f;

	/** 顺风抛射时的射程加成比例。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Environment", meta = (ClampMin = "0.0"))
	float DownwindArcRangeBonus = 0.15f;

	/** 全局架阵质量倍率，与单位自身的架阵倍率共同作用。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Bracing", meta = (ClampMin = "0.25"))
	float GlobalBracingMassScale = 1.0f;

	/** 布阵阶段允许施放的技能类别，如军师技。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Skills")
	FGameplayTagContainer PreBattleAllowedSkillCategories;

	/** 正式交战阶段允许施放的技能类别。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Skills")
	FGameplayTagContainer CombatAllowedSkillCategories;

public:
	/** 按当前阶段匹配类别标签。无效标签及未开放施法的阶段均返回 false。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Rules|Skills")
	bool IsSkillCategoryAllowedInPhase(EWSFBattlePhase Phase, const FGameplayTag& SkillCategoryTag) const;
};

/**
 * 军团入场快照。兵种基础属性由行名解析，编制与部署位置由场景或战略层指定。
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFSquadSpawnSnapshot
{
	GENERATED_BODY()

	/** 本局军团句柄，用于结算时关联原编制。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	FWSFSquadId SquadId;

	/** 军团所属的参战阵营。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	FWSFFactionId FactionId;

	/** 用于查询兵种配置的行名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	FName TroopRowName;

	/** 入场时的士兵人数，不含独立武将。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup", meta = (ClampMin = "1"))
	int32 InitialSoldierCount = 60;

	/** 布阵锚点在战场中的平面坐标（厘米）。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Battle|Setup")
	FVector2f DeployOffset2D = FVector2f::ZeroVector;

	/** 部署时的初始偏航角（度），入场时转换为弧度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	float InitialFacingYaw = 0.0f;

	/** 首次落位前确定阵型，未指定时沿用旧快照的严整方阵。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	EWSFFormationType InitialFormation = EWSFFormationType::CloseLine;
};

/** 战场世界轴上的撤离边。未配置时沿用左右阵营各自的横轴撤退规则。 */
UENUM(BlueprintType)
enum class EWSFRetreatEdge : uint8
{
	Default,
	NegativeX,
	PositiveX,
	NegativeY,
	PositiveY
};

/** 阵营的撤离出口。由宿主将来路换算为战场边和场内坐标，仿真层无需持有战略图或地图资产。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFRetreatExit
{
	GENERATED_BODY()

	/** 决定离场方向和判定使用的场地边界。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	EWSFRetreatEdge Edge = EWSFRetreatEdge::Default;

	/** 场内的出口点（世界厘米）。沿边坐标决定出口中心，垂直于边的坐标会限制在场内撤离带。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Battle|Setup")
	FVector2f Point2D = FVector2f::ZeroVector;
};

/**
 * 战局初始化快照。复现同一战局时需保持随机种子、参战顺序及外部配置一致。
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBattleInitContext
{
	GENERATED_BODY()

	/** 本局确定性随机序列的初始种子。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	int32 RandomSeed = 12345;

	/** 从战场左侧入场的阵营。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFFactionId LeftSideFactionId;

	/** 从战场右侧入场的阵营。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFFactionId RightSideFactionId;

	/** 入战时的昼夜、天气与风场。常规战斗期间不随大地图时钟推进。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFBattleEnvironmentState Environment;

	/** 参战武将的属性与装备快照。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TArray<FWSFHeroInstance> ParticipatingHeroes;

	/** 按部署顺序排列的军团快照。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TArray<FWSFSquadSpawnSnapshot> ParticipatingSquads;

	/** 本局规则覆盖项。留空时使用默认规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TObjectPtr<UWSFBattleRuleConfig> RuleConfigOverride = nullptr;

	/** 地表配置表。格子只保存字节索引，战局内须保持表项顺序稳定。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TArray<TObjectPtr<UWSFTerrainProfile>> TerrainPalette;

	/** 入战时的大地图累计时段数。武将属性在此刻取快照，不与战斗逻辑帧混算。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init", meta = (ClampMin = "0"))
	int64 CampaignTick = 0;

	/** 宿主在入战前解析装备技能。独立仿真也可直接传入内存资产，无需依赖资产管理器。 */
	UPROPERTY(Transient)
	TMap<FPrimaryAssetId, TObjectPtr<UWSFSkillDataAsset>> ResolvedSkills;

	/** 军团按原始锚点检查槽位边界，禁止逐兵内缩。自动生成的武将若与单位重叠，
	 *  可在附近另选空位。场景障碍和水区装配后仍须检查通行与重叠。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	bool bStrictDeployment = false;

	/** 持续演练可关闭交战时限。全灭、溃败和追击仍使用常规结算。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	bool bUnlimitedCombat = false;

	/** 关闭本局远程武器的随机散布，风偏和提前量仍按物理规则生效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle")
	bool bDisableScatter = false;

	/** 左侧阵营可选的鸣金与溃逃出口，独立于右侧阵营设置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFRetreatExit LeftRetreatExit;

	/** 右侧阵营可选的鸣金与溃逃出口。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFRetreatExit RightRetreatExit;
};
