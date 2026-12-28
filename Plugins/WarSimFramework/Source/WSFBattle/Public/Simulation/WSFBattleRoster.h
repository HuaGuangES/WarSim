// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFCapabilities.h"
#include "Data/WSFTroopTypes.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Types/WSFTagValueMap.h"
#include "WSFBattleOrders.h"
#include "WSFBattleRoster.generated.h"

class UWSFBehaviorProfile;
class UWSFSkillDataAsset;

// 同一会话内的单位、军团和武将状态。重开会复用数组下标，跨局关联使用领域句柄。

/**
 * 单位动作状态。数值直接提供给实例渲染与武将表现，新增状态时须保持既有编号稳定。
 */
UENUM(BlueprintType)
enum class EWSFUnitAnimState : uint8
{
	Idle    = 0,
	March   = 1,
	Charge  = 2,
	Brace   = 3,
	Attack  = 4,
	Stagger = 5,
	Routing = 6,
	Dead    = 7
};

/**
 * 士兵和武将共享的分列存储。各列按同一单位索引访问，移动、战斗与表现只读取所需属性。
 *
 * 单局内只追加槽位。阵亡或撤出时保留索引，避免军团成员表、投射物和结算记录指向其他单位。
 */
struct WSFBATTLE_API FWSFUnitSoA
{
	/** 已分配的单位槽位数，包含阵亡与撤出单位。 */
	int32 NumUnits = 0;

	/** 上一步结束时的平面位置（厘米），供表现层插值。 */
	TArray<FVector2f> PrevPos2D;

	/** 本步解算后的平面位置（厘米）。 */
	TArray<FVector2f> Pos2D;

	/** 平面速度（厘米/秒）。 */
	TArray<FVector2f> Vel2D;

	/** 当前朝向（弧度）。 */
	TArray<float> FacingRad;

	/** 本步有符号转角（弧度）。表现层可跨过 ±π 插值，不需要对两帧绝对朝向做差。 */
	TArray<float> TurnDeltaRad;

	/** 当前有符号角速度、转速上限与角加速度上限。配置表使用度，进入战局后统一使用弧度和秒。 */
	TArray<float> AngularVelocity;
	TArray<float> MaxAngularSpeed;
	TArray<float> AngularAcceleration;

	/** 普通攻击半开角的余弦。扇区包含两条边界，整圆不限制出手方向。 */
	TArray<float> AttackArcCos;

	/** 平面碰撞圆半径（厘米）。 */
	TArray<float> Radius;

	/** 未计入架阵修正的基础质量。 */
	TArray<float> BaseMass;

	/** 架阵时抵抗推挤的质量倍率。 */
	TArray<float> BracingMassMult;

	/** 冲锋状态下的动量修正倍率。 */
	TArray<float> ChargeBonusMult;

	/** 地形和包围修正前的移动速度（厘米/秒）。 */
	TArray<float> MoveSpeed;

	/** 当前生命值。 */
	TArray<float> Health;

	/** 生命值上限。 */
	TArray<float> MaxHealth;

	/** 结算攻防修正前的基础伤害。 */
	TArray<float> AttackDamage;

	/** 承受攻击时使用的护甲值。 */
	TArray<float> Armor;

	/** 基础攻击距离（厘米）。 */
	TArray<float> AttackRange;

	/** 相邻两次普通攻击的间隔（秒）。 */
	TArray<float> AttackInterval;

	/** 距离下次允许攻击的剩余时间（秒）。 */
	TArray<float> AttackCooldown;

	/** 受击闪烁的剩余表现时间（秒）。 */
	TArray<float> HitFlashTimer;

	/** 硬直剩余时间（秒）。 */
	TArray<float> StaggerTimer;

	/** 所属军团在 Squads 中的索引，无编制时为 INDEX_NONE。 */
	TArray<int32> SquadIndex;

	/** 军团内的阵型槽位索引，与全局单位索引分开维护。 */
	TArray<int32> SlotIndexInSquad;

	/** 武将在 Heroes 中的索引，普通士兵为 INDEX_NONE。 */
	TArray<int32> HeroRuntimeIndex;

	/** 上次索敌选中的单位索引，使用前需重新确认目标仍在场。 */
	TArray<int32> LastTargetUnitIndex;

	/** 所属阵营句柄，用于区分友军与敌军。 */
	TArray<FWSFFactionId> FactionId;

	/** 供表现层读取的当前动作状态。 */
	TArray<EWSFUnitAnimState> AnimState;

	/** 在场且存活的单位参与索敌、碰撞和绘制。撤出与阵亡均离场，结算时单独统计撤出者。 */
	TArray<uint8> bAlive;

	/** 是否已撤出战场。结算时据此区分撤出与阵亡。 */
	TArray<uint8> bWithdrawn;

	/** 是否使用独立的武将运行时数据。 */
	TArray<uint8> bIsHero;

	/** 是否携带随单位移动的夜间光源。 */
	TArray<uint8> bCarriesTorch;

	/** 清空所有列并按预计单位数预留空间。 */
	void Reset(int32 ExpectedCapacity = 2048);

	/** 为所有列追加同一槽位并返回其索引，调用方负责填入兵种或武将属性。 */
	int32 AllocateUnit();

	/** 在相邻逻辑帧的位置间插值，表现层传入 [0, 1] 范围内的权重。 */
	FORCEINLINE FVector2f GetInterpolatedPos2D(int32 Index, float Alpha) const
	{
		return FMath::Lerp(PrevPos2D[Index], Pos2D[Index], Alpha);
	}

	/** 与位置使用同一渲染权重。结果允许相差整圈，避免跨越正负半圈时沿反方向转动。 */
	FORCEINLINE float GetInterpolatedFacingRad(int32 Index, float Alpha) const
	{
		return FacingRad[Index] - (1.0f - Alpha) * TurnDeltaRad[Index];
	}
};

/**
 * 军团在当前战局中的战术状态。行军阶段更新成员重心，阵型槽位相对目标锚点展开。
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFSquadRuntime
{
	GENERATED_BODY()

	/** 用于下令与结算的稳定军团句柄。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FWSFSquadId SquadId;

	/** 所属阵营句柄。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FWSFFactionId FactionId;

	/** 生成军团时使用的兵种表行名。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FName TroopRowName;

	/** 供军团铭牌和战报使用的名称。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FText DisplayName;

	/** 兵种分类，用于匹配克制关系。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FGameplayTag TroopCategoryTag;

	/** 移动类别，用于查询地形通行代价。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FGameplayTag MovementTypeTag;

	/** 仿真内部索引，指向同移动类型、同坡度上限共享的导航数据。 */
	int32 NavigationGroup = 0;

	/** 当前阵型，切换后需重建局部槽位。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	EWSFFormationType Formation = EWSFFormationType::CloseLine;

	/** 普通攻击的弹道类型，None 表示无投射物。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	EWSFProjectileTrajectory TrajectoryType = EWSFProjectileTrajectory::None;

	/** 投射物初速度参数（厘米/秒）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float ProjectileSpeed = 1800.0f;

	/** 是否采用骑兵冲锋与地表减速规则。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsMountedCavalry = false;

	/** 是否具备重型攻城单位的物理特性。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsHeavySiege = false;

	/** 由在场成员位置求得的军团中心（厘米）。 */
	UPROPERTY(VisibleAnywhere, Category = "WSF|Squad")
	FVector2f AnchorPos2D = FVector2f::ZeroVector;

	/** 军令给出的目标锚点（厘米），驻守时保持独立以避免随推挤漂移。 */
	UPROPERTY(VisibleAnywhere, Category = "WSF|Squad")
	FVector2f TargetAnchorPos2D = FVector2f::ZeroVector;

	/** 实际遭受敌方远射的最近逻辑帧。只用于重新组织推进，不记录隐蔽射手的位置。 */
	int64 LastFireFrame = -1000;

	/** 阵型局部坐标转向战场坐标时使用的偏航角（弧度）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float FacingRad = 0.0f;

	/** 当前士气，跌至规则阈值时触发溃逃。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float CurrentMorale = 100.0f;

	/** 士气恢复上限。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float MaxMorale = 100.0f;

	/** 是否正在向己方边界溃逃。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsRouting = false;

	/** 是否处于架阵抵抗推挤状态。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsBracing = false;

	/** 本轮视野更新后敌方能否发现该军团。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bVisibleToEnemy = true;

	/** 累计入场人数，含原编制与后续增援。减员不扣减，供士气归一化与战后伤亡统计。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 InitialCount = 0;

	/** 最近一次统计的在场存活人数。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 AliveCount = 0;

	/** 本军团累计击杀数。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 KillCount = 0;

	/** 当前敌方军团索引，无有效目标时为 INDEX_NONE。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 TargetEnemySquadIndex = INDEX_NONE;

	/** 阵型调整前的基础槽位间距（厘米）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float BaseSlotSpacing = 110.0f;

	/** 天气修正前的夜间近身视距（厘米）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float NightVisionRadius = 800.0f;

	/** 普通攻击可获得克制加成的目标类别。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FGameplayTagContainer CounterBonusTargets;

	/** 军团建立即锁定新兵的基础数值。增援不复制伤员的体力、冷却、硬直或个人能力修饰。 */
	struct FSoldierDefaults
	{
		float Radius = 0.0f;
		float Mass = 0.0f;
		float BraceMultiplier = 0.0f;
		float ChargeMultiplier = 0.0f;
		float MoveSpeed = 0.0f;
		float MaxAngularSpeed = 0.0f;
		float AngularAcceleration = 0.0f;
		float AttackArcCos = 0.0f;
		float MaxHealth = 0.0f;
		float AttackDamage = 0.0f;
		float Armor = 0.0f;

		/** 各防区半角的余弦。超过 1 表示该防区关闭，避免把恰在轴线上的攻击算入零宽防区。 */
		float FrontDefenseCos = 0.5f;
		float RearDefenseCos = 0.5f;

		/** 防区参数属于受击方兵种。保留继承标记，使战斗规则的局内调整仍对未覆盖的项目生效。 */
		float FlankDamageMultiplier = -1.0f;
		float RearDamageMultiplier = -1.0f;
		float FlankMoraleShockMultiplier = -1.0f;
		float RearMoraleShockMultiplier = -1.0f;

		float AttackRange = 0.0f;
		float AttackInterval = 0.0f;
		bool bCarriesTorch = false;
	};
	FSoldierDefaults SoldierDefaults;

	/** 兵种方式只在军团缓存一次。主方式同时保留在默认参数中，供整队评估战线。 */
	TArray<FWSFAttackMode> AttackModes;
	/** 索敌覆盖尚未切入的方式。实际出手仍按本人的当前方式复核。 */
	float MaxWeaponRange = 0;
	bool bUnarmed = false;

	/** 同兵种共享固有能力。临时授权只为实际发生变化的成员分配副本。 */
	FWSFCapabilitySet BaseCapabilities;

	/** 在军团创建时从兵种行锁定。编组只提供阵型与领袖，不能覆盖该引用。 */
	TObjectPtr<UWSFBehaviorProfile> BehaviorProfile;

	/** 显式覆盖的兵种表即使未组队也须遵守武器授权。旧表未开启此项时保留原有军令行为。 */
	bool bExplicitCapabilities = false;

	/** 战术编组在本局数组中的下标。沿用传统军令的军团不分配行为状态。 */
	int32 TacticalGroup = INDEX_NONE;

	/** 成员在单位数组中的全局索引，离场后仍保留结算关联。 */
	TArray<int32> MemberUnitIndices;

	/** 各槽位相对于阵型锚点的局部偏移（厘米）。 */
	TArray<FVector2f> LocalSlotOffsets;

	/** 成功改变部署后递增，避免等人数、不同阵型的快照误用旧槽位。 */
	uint64 DeploymentRevision = 0;

	/** 根据编制、基础间距与阵型重建局部槽位，世界坐标由行军阶段投影。 */
	void RebuildFormationSlots();
};

/**
 * 武将独立维护资源、包围状态和技能槽位，通过 UnitSoAIndex 与普通士兵共用运动和战斗解算。
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFHeroBattleRuntime
{
	GENERATED_BODY()

	/** 跨战局关联的武将句柄。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FWSFHeroId HeroId;

	/** 武将所属阵营。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FWSFFactionId FactionId;

	/** 武将基础配置行名。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FName HeroRowName;

	/** 供武将铭牌与技能提示使用的名称。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FText DisplayName;

	/** 对应的单位槽位，位置与生命值统一存放在单位数组中。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	int32 UnitSoAIndex = INDEX_NONE;

	/** 与军团共用同一轮视野快照，避免流场继续追踪消失的武将。 */
	bool bVisibleToEnemy = false;

	/** 武将独立于所属军团行军，按自身碰撞半径选择流场。 */
	int32 NavigationGroup = 0;

	/** 当前可用于施法的法力值。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float CurrentMana = 100.0f;

	/** 法力恢复上限。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float MaxMana = 100.0f;

	/** 当前战斗怒气。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float CurrentRage = 0.0f;

	/** 怒气累积上限。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float MaxRage = 100.0f;

	/** 开始计算包围惩罚的敌人数阈值。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	int32 SurroundPenaltyThreshold = 8;

	/** 本轮近邻查询得到的包围人数。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	int32 SurroundingEnemyCount = 0;

	/** 受围后的移动速度比例，1 表示未减速。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float CurrentSurroundSpeedRatio = 1.0f;

	/** 按入战时的大地图时刻求值的属性快照。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FWSFAttributeSetData EvaluatedAttributes;

	/** 本局解析出的技能资产，以下两个数组沿用相同槽位顺序。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	TArray<TObjectPtr<UWSFSkillDataAsset>> Skills;

	/** 各技能距离下次可用的剩余时间（秒）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	TArray<float> SkillCooldownRemaining;

	/** 各技能本局已成功施放的次数。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	TArray<int32> SkillUsesCount;

	/** 局内技能增益的独立层。到期逐层扣除，平时不写入成长属性。 */
	TArray<FWSFAttributeModifier> SkillModifiers;
	FWSFTagCountLedger SkillStatuses;
};
