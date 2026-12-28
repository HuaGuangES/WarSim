// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AI/WSFBattleAIDirector.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Navigation/WSFFlowField25D.h"
#include "Misc/TVariant.h"
#include "Organization/WSFGroupDefinition.h"
#include "Simulation/WSFSquadMarch.h"
#include "Skills/WSFSkillDataAsset.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "Templates/UniquePtr.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectKey.h"
#include "WSFBattleContracts.h"
#include "WSFEnvironmentSimulator.h"
#include "WSFEnvironmentTypes.h"
#include "WSFBattleSimulation.generated.h"

/**
 * @file WSFBattleSimulation.h
 * @brief 战术单局的单位数据、技能执行快照与固定步长仿真入口。
 */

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

/**
 * 在途投射物的独立状态。平射与抛射共用空间坐标和命中记录，发射者离场后仍能追溯来源。
 */
struct WSFBATTLE_API FWSFProjectileInstance
{
	/** 上一步的空间位置（厘米），与当前位置共同确定本步扫掠线段。 */
	FVector3f PrevPos3D = FVector3f::ZeroVector;

	/** 当前空间位置（厘米）。 */
	FVector3f Pos3D = FVector3f::ZeroVector;

	/** 当前空间速度（厘米/秒）。 */
	FVector3f Vel3D = FVector3f::ZeroVector;

	/** 发射时记录的阵营，用于命中时判断敌我。 */
	FWSFFactionId SourceFactionId;

	/** 发射者的单位索引，用于伤害归属。 */
	int32 SourceUnitIndex = INDEX_NONE;

	/** 决定每个逻辑步的位置与速度更新方式。 */
	EWSFProjectileTrajectory TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;

	/** 命中时结算的基础伤害。 */
	float Damage = 15.0f;

	/** 命中时施加的击退冲量。 */
	float KnockbackImpulse = 0.0f;

	/** 落点范围效果半径（厘米）。 */
	float SplashRadius = 0.0f;

	/** 落点附加的内置地表元素索引，零表示不附加。 */
	uint8 ApplyElementIndex = 0;

	/** 本次命中是否具有破冰效果。 */
	bool bBreaksFrozenIce = false;

	/** 剩余飞行时间（秒），耗尽后停止更新。 */
	float RemainingLifetime = 4.0f;

	/** 是否仍参与本帧飞行与命中判定。 */
	bool bActive = true;

	/** 非零时关联单个观察样本。与伤害、目标选择、随机数及回放校验无关。 */
	uint32 Observation = 0;
};

/** 观察最近一次普通攻击。路径为每个实际逻辑步末端，末点在碰撞时截断，不按瞄准点预测。
 *  直接接触的对象、溅射的首个受害者与原始目标分开记录，避免把擦地后的范围伤害解释为直击。 */
struct WSFBATTLE_API FWSFCombatTrace
{
	enum class ESide : uint8 { Unknown, Front, Flank, Rear };
	/** 本步普通攻击停在哪个检查点。与最近一次出手的在途、命中结果分开保留。 */
	enum class ECheck : uint8
	{
		Pending, Inactive, Routing, Unarmed, Switching, Orders, WithoutGrant, Stationary, Stagger,
		Cooling, NoTarget, Space, Turning, Preparing, Released
	};
	ECheck Check = ECheck::Pending;
	int32 Source = INDEX_NONE;
	int32 Target = INDEX_NONE;
	int32 HitUnit = INDEX_NONE;
	int32 Victim = INDEX_NONE;
	FWSFObstacleId Obstacle;
	uint32 Serial = 0;
	int64 Launch = -1;
	int64 End = -1;
	EWSFProjectileTrajectory Trajectory = EWSFProjectileTrajectory::None;
	ESide Direction = ESide::Unknown;
	float Multiplier = 1;
	float Damage = 0;
	float MoraleLoss = 0;
	bool bExpired = false;
	TArray<FVector3f> Path;

	void Begin(int32 InTarget, int64 Frame, uint32 InSerial)
	{
		const int32 Index = Source;
		auto Reuse = MoveTemp(Path);
		*this = {};
		Path = MoveTemp(Reuse);
		Path.Reset(160);
		Source = Index;
		Target = InTarget;
		Launch = Frame;
		Serial = InSerial;
	}
};

/** 施放时只复制有效关键帧。后续编辑资产或重新排序不能改变已经排队的效果。 */
struct FWSFSkillKeySnapshot
{
	using FValue = TVariant<
		FWSFSkillFeelTrackKey,
		FWSFSkillEnvironmentTrackKey,
		FWSFSkillHitboxTrackKey,
		FWSFSkillAnimTrackKey>;

	/** 相对施放起点的触发时间（秒）。 */
	float TimeSeconds;

	/** 保留原轨道类型的关键帧副本。 */
	FValue Value;

	template <typename TKey>
	explicit FWSFSkillKeySnapshot(const TKey& Key)
		: TimeSeconds(Key.TimeSeconds), Value(TInPlaceType<TKey>(), Key)
	{
	}
};

/** 同步只读的技能观测点。每个命中键只发送一次汇总，回调不得推进或重建战局。 */
enum class EWSFSkillMoment : uint8 { Cast, Animation, Hit, Environment, Granted, Expired };

struct FWSFSkillMoment
{
	int64 Frame = 0;
	FWSFHeroId Hero;
	EWSFSkillMoment Kind = EWSFSkillMoment::Cast;
	/** 施法、命中与环境记录为技能名，动作为段落名，状态为来源标签。 */
	FName Name;
	/** 命中人数或变更后剩余层数。 */
	int32 Count = 0;
};

/** 单次施放持有独立游标。相邻逻辑步不重复扫描已执行的关键帧。 */
struct WSFBATTLE_API FWSFActiveSkillExecution
{
	/** 本次施放引用的技能资产，由战局统一上报垃圾回收器。 */
	TObjectPtr<const UWSFSkillDataAsset> SkillAsset = nullptr;

	/** 施法者在武将数组中的索引。 */
	int32 CasterHeroRuntimeIndex = INDEX_NONE;

	/** 施放时记录的阵营。 */
	FWSFFactionId CasterFactionId;

	/** 施放起点的平面坐标（厘米）。 */
	FVector2f OriginPos2D = FVector2f::ZeroVector;

	/** 施放时确定的目标坐标（厘米）。 */
	FVector2f TargetPos2D = FVector2f::ZeroVector;

	/** 施放时确定的平面瞄准方向。 */
	FVector2f AimDir2D = FVector2f(1.0f, 0.0f);

	/** 按触发顺序合并的各轨道关键帧。 */
	TArray<FWSFSkillKeySnapshot, TInlineAllocator<4>> OrderedKeys;

	/** 首个尚未消费的关键帧索引。 */
	int32 NextKey = 0;

	/** 本次施放的时间轴总长（秒）。 */
	float Duration = 0.0f;

	/** 连续等长逻辑步按帧计数。切换步长时保留前一段时间，支持宿主调整固定步长。 */
	int64 ElapsedSteps = 0;

	/** 当前连续计数段的逻辑步长（秒）。 */
	float StepSeconds = 0.0f;

	/** 当前计数段开始前已累计的时间（秒）。 */
	double SegmentStartSeconds = 0.0;

	/** 时间轴当前播放位置（秒）。 */
	float ElapsedTimeSeconds = 0.0f;

	/** 是否已结束并可从活动列表移除。 */
	bool bFinished = false;
};

/**
 * 瞬时表现反馈。由逻辑事件写入，表现层按未缩放时间衰减，避免变速延长提示与镜头效果。
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBattleFeelFeedback
{
	GENERATED_BODY()

	/** 顿帧剩余时间（秒）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float HitStopRemainingSeconds = 0.0f;

	/** 环境压暗效果的混合权重。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float EnvironmentDimmingWeight = 0.0f;

	/** 技能演出叠加的镜头缩放偏移。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float CameraZoomDelta = 0.0f;

	/** 当前镜头震动强度。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float CameraShakeIntensity = 0.0f;

	/** 最近一次横幅公告的本地化文本。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	FText LastBannerAnnouncement;

	/** 当前公告的剩余展示时间（秒）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float BannerAnnouncementRemainingSeconds = 0.0f;
};

/**
 * 战术单局的固定步长仿真入口，默认每秒推进 30 个逻辑帧。
 * 每步先保存插值起点，再按阶段推进技能、环境、军团决策、移动与战斗，最后判定终局。
 * 仿真独立于世界帧运行。规则、地表和技能资产通过 FGCObject 保持引用，直至战局释放。
 */
class WSFBATTLE_API FWSFBattleSimulation : public FGCObject
{
public:
#if WITH_DEV_AUTOMATION_TESTS
	/** 仅供自动化对照串并行路径和观测工作量。每个实例独立，正式构建没有开关、计数或测试分支。 */
	struct FTestProbe
	{
		bool bForceSerialFlow = false;
		int64 NeighborVisits = 0;
		int64 PathRebuilds = 0;
		int64 ScratchGrowth = 0;
		int64 FlowPairs = 0;
		int64 FlowDirections = 0;
		// 仅测试侧累计游戏线程的墙钟时间，绝不作为仿真输入。
		double LastWorldStepMs = 0;
		double FollowSeconds = 0, FlowSeconds = 0, MarchSeconds = 0, EscapeSeconds = 0, PushSeconds = 0, CombatSeconds = 0;
		int64 CoverAssignments = 0;
	};
	mutable FTestProbe TestProbe;
	/** 供逐步指纹区分初始默认态与显式下达的同名军令。 */
	uint8 GetIssuedCommandMask() const { return uint8(bLeftCommandIssued) | (uint8(bRightCommandIssued) << 1); }
#endif
	FWSFBattleSimulation();
	virtual ~FWSFBattleSimulation() override = default;

	FWSFBattleSimulation(const FWSFBattleSimulation&) = delete;
	FWSFBattleSimulation& operator=(const FWSFBattleSimulation&) = delete;

	// 向垃圾回收器上报纯 C++ 战局持有的资产，避免长局中途失效。
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FWSFBattleSimulation"); }

	/** 阵营非法或显式句柄重复时拒绝整次初始化，保留原战局。无参战者的空场景可用于环境预览。 */
	bool InitializeBattle(
		const FWSFBattleInitContext& InContext,
		const FWSFBattleField25D& InField,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable,
		const UWSFElementReactionMatrix* InReactionMatrix = nullptr);

	/** 替换对手的决策策略，传入空指针可关闭自动指挥。 */
	void SetOpponentAIDirector(TUniquePtr<IWSFBattleAIDirector> InAIDirector);

	/** 本局临时接管对手的全军指令，不替换项目安装的决策器，也不暂停单兵索敌与行为。 */
	void SetOpponentOrdersEnabled(bool bEnabled) { bOpponentOrdersEnabled = bEnabled; }
	bool AreOpponentOrdersEnabled() const { return bOpponentOrdersEnabled; }

	/** 请求从布阵切换到交战阶段，返回是否成功切换。 */
	bool StartCombat();

	/** 独立仿真推进一个逻辑步，接受有限正秒数，单次至多 60 秒。受管实例只接受世界时钟或暂停单步。 */
	void StepFixedTick(float FixedDt);

	/** 按未缩放的真实时间衰减顿帧、公告与受击闪烁。 */
	void TickPresentationDecay(float RealUnscaledDt);

	/** 环境准备或布阵时移动军团，整队通过部署校验后才提交。 */
	bool SetSquadDeploymentPosition(FWSFSquadId SquadId, FVector2f NewWorldPos2D);

	/** 布阵与交战均可整队移动。默认精确校验全队落点。显式允许调整时才就近集结，交战到位后交还自主决策。 */
	// Facing 为可选的世界偏航弧度，范围 [-π, π]。指定时不允许退回原方向。
	bool RequestSquadMarch(FWSFSquadId Id, FVector2f Goal, FString* OutFailReason = nullptr, bool bAllowAdjustment = false, TOptional<float> Facing = {});

	/** 多支同阵营独立军团围绕同一位置集结。按实际阵型宽度分配终点，任一军团无法落位则保留全部旧令。 */
	bool RequestSquadsMarch(TConstArrayView<FWSFSquadId> Ids, FVector2f Goal, FString* OutFailReason = nullptr, TOptional<float> Facing = {});

	/** 布阵时保留到达快照，战时到达快照仅保留到下一步。返回值仅供即时读取，重新下令、换阵或切换阶段后需重新查询。 */
	const FWSFSquadMarch* GetSquadMarch(FWSFSquadId Id) const;

	/** 场景在没有行军状态变化时可直接跳过逐队采样。 */
	bool HasMarchOrders() const { return !MarchOrders.IsEmpty(); }

	/** 无当前军令或通行条件变化后，调试层应等待重规划完成再展示行军流场。 */
	bool IsSquadMarchDirty(FWSFSquadId Id) const;

	/** 取消军令。布阵时在当前重心停下，交战时下一步恢复自主行动。 */
	bool CancelSquadMarch(FWSFSquadId Id);

	/** 布阵编辑完成后即时同步导航和视野，适用于暂停期间的一批地形或障碍变更。不消耗逻辑帧。 */
	bool RefreshDeploymentMarches();

	/** 查询指定军团是否有在场成员接近可见敌军。隔墙或隔崖不算接敌，距离单位为厘米。 */
	bool HasEnemyContact(FWSFSquadId Id, float Distance);

	/** 仅按指定障碍的物理通道和高度区间检查占用。周围地形或其他障碍不会导致误判。 */
	bool IsDeploymentObstacleOccupied(FWSFObstacleId ObstacleId) const;

	/** 布阵或交战时在逻辑步之间切换阻挡。bEnabled 为真表示启用阻挡，占用时拒绝启用。
	 *  重复设置当前值视为成功。实际切换后立即刷新路线与视野，固定步和技能派发期间拒绝请求。 */
	bool SetDeploymentObstacleEnabled(FWSFObstacleId ObstacleId, bool bEnabled, FString* OutFailReason = nullptr);

	/** 先同步通行数据，再构造独立预览。成功不代表已下令，失败保留原批次。 */
	bool PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March);

	/** 只读调用无法重建脏缓存，通行条件有变化时拒绝使用旧快照。 */
	bool PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March) const;

	/**
	 * 同一逻辑帧的行军军团一并提交，未下令单位仍参与碰撞。世界托管或战局持令期间拒绝手动步进。
	 * 复用交战阶段的地表、坡度、速度、几何裁剪及推挤，不触发索敌、冲撞伤害或战斗计时。
	 */
	bool StepDeploymentMarch(TArrayView<FWSFSquadMarch> Marches, float FixedDt);

	/** 切换军团阵型，布阵阶段同时校验新槽位能否容纳所有成员。 */
	bool SetSquadFormation(FWSFSquadId SquadId, EWSFFormationType NewFormation);

	/** 向指定阵营下达军令，bIgnoreCooldown 允许调用方跳过冷却检查。 */
	bool IssueMacroCommand(FWSFFactionId FactionId, EWSFMacroCommandType Command, bool bIgnoreCooldown = false);

	/** 仅查询阶段和类别，供沙盒筛选按钮。资源、冷却及次数在 CanCastHeroSkill 中另行判断。 */
	bool IsSkillAllowedInPhase(const UWSFSkillDataAsset& Skill, EWSFBattlePhase Phase) const;

	/** 动画通知只携带表现数据，按逻辑帧同步派发，不参与仿真判定。 */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FSkillAnimation, FWSFHeroId, const FWSFSkillAnimTrackKey&);
	FSkillAnimation OnSkillAnimation;

	DECLARE_MULTICAST_DELEGATE_OneParam(FSkillMomentSignal, const FWSFSkillMoment&);
	FSkillMomentSignal OnSkillMoment;

	/** 处理器由宿主在开战前按结构类型注册。每次成功施放按载荷数组顺序调用一次，禁止递归施放。 */
	using FPayloadHandler = void (*)(FWSFBattleSimulation&, FWSFHeroId, FVector2f, const FInstancedStruct&);

	/** 按载荷结构类型登记技能扩展处理器。 */
	void RegisterSkillPayloadHandler(const UScriptStruct* Type, FPayloadHandler Handler);

	/** 检查指定技能槽位能否施放，可选返回失败原因。 */
	bool CanCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FString* OutFailReason = nullptr) const;

	/** 向指定世界坐标施放技能，返回本次请求是否成功。 */
	bool TryCastHeroSkill(
		FWSFHeroId HeroId,
		int32 SkillSlotIndex,
		FVector2f TargetWorldPos2D,
		FString* OutFailReason = nullptr);

	/** 在旧场中为受影响单位预留合法退出点。任一单位无路可退时整次放置不生效。 */
	bool TryPlaceObstacle(const FWSFObstacleShape25D& Candidate);

	/** 调试时修改归一化时刻，常规战局沿用入战时刻。 */
	void SandboxSetTimeOfDayNormalized(float NewTimeOfDayNormalized);

	/** 更新天气标签、风向、风力及湿冷参数。 */
	void SandboxSetWeatherAndWind(
		FGameplayTag WeatherTag,
		FVector2f WindDir,
		float WindStrength,
		float Wetness,
		float Coldness);

	/** 按快照追加军团，失败时返回无效句柄。 */
	FWSFSquadId SpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& TroopRow);

	/**
	 * 在两个逻辑步之间调整原军团的在场人数。正数从队员身边增援，负数从编制末尾依次结算无击杀归属的阵亡。
	 * 保留现任领袖和至少一名在场成员。整批增援需通过阵型、行军目标及入场净空检查，失败时不消耗随机数。
	 */
	bool ChangeSquadStrength(FWSFSquadId Id, int32 Delta, FString& OutError);

	/** 在圆形区域施加地表元素，持续时间以环境更新步数计。 */
	void ApplySurfaceElementCircle(FVector2f Center2D, float Radius, EWSFBuiltinElementType Element, int32 DurationTicks,
		FGameplayTag SourceTag = FGameplayTag());

	/** 按圆形范围修改地表高度，半径与高差均以厘米计。 */
	void DeformTerrainCircle(FVector2f Center2D, float Radius, float HeightDelta);

	/** 连续施加同一形变笔刷，按输入顺序累加高度，整批只更新一次坡度屏障与表现版本。 */
	bool DeformTerrainCircles(TConstArrayView<FVector2f> Centers, float Radius, float HeightDelta);

	/** 在战斗逻辑步之间施加无攻击者的局部重击。共用弹丸破冰与落水判定，死亡归为环境伤亡。 */
	bool ShatterIceCircle(FVector2f Center, float Radius);

	/** 处理世界坐标矩形内可被移除的障碍。 */
	void BreachObstacleRect(FVector2f WorldMin, FVector2f WorldMax);

	// 兼容已有宿主的沙盒入口。正式仿真、技能与新版调试面板统一调用上方的领域接口。
	FWSFSquadId SandboxSpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& Row)
	{
		return SpawnSquad(Snapshot, Row);
	}

	void SandboxApplySurfaceElementCircle(FVector2f Center, float Radius, EWSFBuiltinElementType Element, int32 Ticks)
	{
		ApplySurfaceElementCircle(Center, Radius, Element, Ticks);
	}

	void SandboxDeformTerrainCircle(FVector2f Center, float Radius, float Delta)
	{
		DeformTerrainCircle(Center, Radius, Delta);
	}

	void SandboxBreachObstacleRect(FVector2f Min, FVector2f Max)
	{
		BreachObstacleRect(Min, Max);
	}

	/** 读取当前战局阶段，供宿主选择可用操作。 */
	EWSFBattlePhase GetPhase() const { return CurrentPhase; }

	/** 读取正式交战用时（秒），不含布阵与追击。 */
	float GetElapsedCombatSeconds() const { return static_cast<float>(ElapsedCombatSeconds); }

	/** 交战与追击分别返回本阶段剩余秒数，不限时返回 -1，结算后返回零。 */
	float GetRemainingCombatSeconds() const;

	/** 只读访问当前高度场，不触发地形刷新。 */
	const FWSFBattleField25D& GetBattleField() const { return BattleField; }

	/** 获取可写高度场时提前标记地形表现与导航流场需要刷新。 */
	FWSFBattleField25D& GetBattleFieldMutable()
	{
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		bDeploymentTerrainDirty = true;
		return BattleField;
	}

	/** 只读访问当前障碍场，不改变流场状态。 */
	const FWSFObstacleField25D& GetObstacleField() const { return ObstacleField; }

	/** 获取可写障碍场时同步使地形表现与流场缓存失效。 */
	FWSFObstacleField25D& GetObstacleFieldMutable()
	{
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		return ObstacleField;
	}

	/** 返回地形表现修订号，供宿主判断是否需要更新网格。 */
	uint32 GetTerrainRenderRevision() const { return TerrainRenderRevision; }

	/** 表现缓存用的可见性快照序号。暂停中修改照明也会递增，不参与战斗规则或复演校验。 */
	uint64 GetVisibilityRevision() const { return VisibilityRevision; }

	/** 读取本局昼夜、风场及能见度快照。 */
	const FWSFBattleEnvironmentState& GetEnvironment() const { return Environment; }

	/** 访问本局环境求解器，供宿主配置求解参数。 */
	FWSFEnvironmentSimulator& GetEnvironmentSimulator() { return EnvironmentSimulator; }

	/** 查询环境求解结果，保持求解器状态不变。 */
	const FWSFEnvironmentSimulator& GetEnvironmentSimulator() const { return EnvironmentSimulator; }

	/** 按世界平面坐标采样当前表面高度（厘米）。 */
	FORCEINLINE float SampleSurfaceHeight(FVector2f WorldPos2D) const
	{
		return EnvironmentSimulator.SampleSurfaceHeight(BattleField, WorldPos2D);
	}

	/** 查询指定格对地面移动的阻挡状态。 */
	bool IsCellBlockedForGround(int32 CellX, int32 CellY) const;

	/** 按格坐标读取地表元素，越界时交由环境层处理无效索引。 */
	FORCEINLINE const FWSFCellElementState& GetCellElement(int32 CellX, int32 CellY) const
	{
		return EnvironmentSimulator.GetCellElement(
			BattleField.IsValidCell(CellX, CellY) ? BattleField.GetCellIndex(CellX, CellY) : INDEX_NONE);
	}

	/** 使用二维格坐标读取同一份地表状态。 */
	FORCEINLINE const FWSFCellElementState& GetCellElement(FIntPoint CellCoord) const
	{
		return GetCellElement(CellCoord.X, CellCoord.Y);
	}

	/** 取得指定格的可写元素状态，越界时沿用环境求解器的无效格约定。 */
	FORCEINLINE FWSFCellElementState& GetCellElementMutable(int32 CellX, int32 CellY)
	{
		return EnvironmentSimulator.GetCellElementMutable(
			BattleField.IsValidCell(CellX, CellY) ? BattleField.GetCellIndex(CellX, CellY) : INDEX_NONE);
	}

	/** 夜战固定光源按格计算，移动火把按世界厘米计算。战斗、地表和调试层读取同一份光照。 */
	static constexpr float StaticLightRadiusCells = 6.0f;
	static constexpr float TorchRadiusCm = 520.0f;

	/** 按格索引查询光照强度，越界返回零。 */
	float GetCellLight(int32 CellIndex) const
	{
		return CellLight.IsValidIndex(CellIndex) ? CellLight[CellIndex] : 0.0f;
	}

	/** 判断指定位置是否受光，固定光源的搜索半径以格计。 */
	bool IsWorldPosIlluminated(FVector2f WorldPos2D, float LightSourceRadiusCells = StaticLightRadiusCells) const;

	/** 阵营共享视野供军团决策、模型和铭牌使用。单兵发射时还要检查自身的视距与烟雾。 */
	bool IsPositionVisibleToFaction(FVector2f Position, FWSFFactionId Observer) const;

	/** 两个存活单位间的个人视线。传入本局单位数组下标，布阵与交战均可查询。
	 *  只考虑光照、天气、浓烟和视野障碍，武器射程、发射扇区与弹道碰撞独立判定。 */
	bool HasUnitSight(int32 Observer, int32 Target) const;

	/** 白昼光照与能见度分开计算。晴天不设上限，雾天按规则表缩短视距。 */
	bool IsDayVisionLimited() const { return !Environment.IsNightBattle() && Environment.GlobalVisionMultiplier < 1.0f; }

	/** 返回受天气修正的白昼视距（厘米），仅在白昼视野受限时使用。 */
	float GetDayVisionRadius() const
	{
		const float Base = ActiveRuleConfig ? ActiveRuleConfig->DayVisionRadius : 3000.0f;
		return FMath::Max(1.0f, Base) * FMath::Clamp(Environment.GlobalVisionMultiplier, 0.05f, 1.0f);
	}

	/** 无军团编制的主将保留独立近身夜视，但不向周围发光。 */
	float GetHeroNightVisionRadius() const { return 900.0f * FMath::Max(0.1f, Environment.GlobalVisionMultiplier); }

	/** 按军团基础夜视范围和当前天气计算近身视距（厘米）。 */
	float GetNightVisionRadius(const FWSFSquadRuntime& Squad) const
	{
		return Squad.NightVisionRadius * FMath::Max(0.1f, Environment.GlobalVisionMultiplier);
	}

	/** 读取与地形格索引对应的配置表。 */
	const TArray<TObjectPtr<UWSFTerrainProfile>>& GetTerrainPalette() const { return TerrainPalette; }

	/** 读取本局规则，未配置时可能为空。 */
	const UWSFBattleRuleConfig* GetRuleConfig() const { return ActiveRuleConfig; }

	/** 供宿主调整当前规则资产，返回值与只读接口指向同一对象。 */
	UWSFBattleRuleConfig* GetRuleConfigMutable() { return ActiveRuleConfig; }

	/** 读取全部已分配槽位，遍历在场单位时须检查 bAlive。 */
	const FWSFUnitSoA& GetUnits() const { return Units; }

	/** 读取军团状态，顺序与单位的 SquadIndex 对应。 */
	const TArray<FWSFSquadRuntime>& GetSquads() const { return Squads; }

	/** 读取武将状态，顺序与单位的 HeroRuntimeIndex 对应。 */
	const TArray<FWSFHeroBattleRuntime>& GetHeroes() const { return Heroes; }

	/** 读取投射物位置快照，供表现层插值。 */
	const TArray<FWSFProjectileInstance>& GetProjectiles() const { return Projectiles; }

	/** 只保留一名观察对象最近一次出手。切人或关闭时清空，重开后编号与记录同时失效。 */
	void ObserveCombat(int32 Index)
	{
		if (CombatTrace.Source != Index)
		{
			CombatTrace = {};
			CombatTrace.Source = Units.bAlive.IsValidIndex(Index) ? Index : INDEX_NONE;
		}
	}
	const FWSFCombatTrace& GetCombatTrace() const { return CombatTrace; }

	/** 查看当前实际装备的武器。近战按身体边缘量距，投射物按中心量距。 */
	EWSFProjectileTrajectory GetUnitTrajectory(int32 Unit) const
	{
		return Units.bAlive.IsValidIndex(Unit) ? UnitTrajectory(Unit) : EWSFProjectileTrajectory::None;
	}
	float GetMinimumRange(int32 Unit) const
	{
		const auto* Mode = Units.bAlive.IsValidIndex(Unit) ? ActiveWeapon(Unit) : nullptr;
		return Mode ? Mode->MinimumRange : 0.0f;
	}

	/** 读取技能执行进度，调用方不持有跨帧的数组元素引用。 */
	const TArray<FWSFActiveSkillExecution>& GetActiveSkills() const { return ActiveSkills; }

	/** 地形、障碍或可见目标变化后，旧流场在下次重建前不能作为当前路径依据。 */
	bool AreFlowFieldsDirty() const { return bFlowFieldsDirty || bReviewFlowGoals; }

	/** 调试层按所选军团读取实际通行组，未选中时展示左侧默认流场。 */
	const FWSFFlowField25D& GetSquadFlowField(FWSFSquadId Id) const;

	/** 返回军团的移动体与通行代价视图。Costs 须比返回值存活更久，通行组刷新后应重新查询。 */
	FWSFMovementBodySpec GetSquadMovementBody(FWSFSquadId Id, FWSFNavTerrainCostProfile& Costs) const;

	/** 按单位选择通行参数。无效编号返回空移动体，通行组刷新后应重新取得 Costs 及其视图。 */
	FWSFMovementBodySpec GetMovementBody(int32 UnitIdx, FWSFNavTerrainCostProfile& Costs) const;

	/** 指定目标方向上的攻击距离（厘米）。仅远程计入相对高差和顺风修正，不含视野与遮挡判定。 */
	float GetAttackRangeAgainst(int32 UnitIndex, int32 TargetIndex) const;

	/** 读取默认通行组从左向右的调试流场。 */
	const FWSFFlowField25D& GetLeftToRightFlowField() const { return NavigationGroups[0].ToRight; }

	/** 读取默认通行组从右向左的调试流场。 */
	const FWSFFlowField25D& GetRightToLeftFlowField() const { return NavigationGroups[0].ToLeft; }

	/** 获取当前顿帧、镜头与公告反馈。 */
	const FWSFBattleFeelFeedback& GetFeelFeedback() const { return FeelFeedback; }

	/** 读取战局结果，完整人员明细在结算阶段生成。 */
	const FWSFBattleResult& GetSettlementResult() const { return FinalResult; }

	/** 读取本局左侧阵营句柄。 */
	FWSFFactionId GetLeftFactionId() const { return LeftFactionId; }

	/** 读取本局右侧阵营句柄。 */
	FWSFFactionId GetRightFactionId() const { return RightFactionId; }

	/** 查询指定阵营当前执行的宏观军令。 */
	EWSFMacroCommandType GetFactionMacroCommand(FWSFFactionId FactionId) const;

	/** 查询指定阵营距离下次允许下令的剩余时间（秒）。 */
	float GetFactionCommandCooldown(FWSFFactionId FactionId) const;

	/** 初始快照中相交的单位对数。允许宿主诊断旧场景，不静默移动预设单位。 */
	int32 GetInitialOverlapCount() const { return InitialOverlapCount; }

	/** 统计指定阵营在场与已撤出的存活士兵总数，不含武将。 */
	int32 GetTotalAliveSoldiers(FWSFFactionId FactionId) const;

	/** 开局将资产编号解析到本局。所有军团和候选槽位通过检查后才提交整个编组。 */
	bool ConfigureGroup(const UWSFGroupDefinition& Definition, FString& OutError);

	/** 只在逻辑步之间交接。Member 为原编制下标，INDEX_NONE 主动解除领袖。 */
	bool SetGroupLeader(FWSFSquadId Squad, int32 Member);
	bool SetGroupHero(FWSFSquadId Squad, FWSFHeroId Hero);
	/** 校验新阵型和原军令，失败时保留原槽位、路线和行为状态。 */
	bool SetSquadLayout(FWSFSquadId Squad, UWSFFormationProfile* Formation, FString* OutError = nullptr);
	UWSFBehaviorProfile* GetSquadBehavior(FWSFSquadId Squad) const;
	UWSFFormationProfile* GetSquadLayout(FWSFSquadId Squad) const;

	/** 一次全队授权按原编制逐人检查。任一成员不能撤销时整条请求失败，不留下半队变更。 */
	bool ChangeCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability, EWSFCapabilityChange Change);
	bool IsCapabilityEnabled(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const;
	bool HasCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const;

	/** 返回编制成员的最新决策快照，不触发寻路、决策或缓存更新。 */
	bool GetTacticalStatus(FWSFSquadId Squad, int32 Member, FWSFTacticalStatus& Out) const;

	/** 读取该军团最近一次决策。未启用策略或受军令接管时策略名称为空。 */
	bool GetSquadTactic(FWSFSquadId Squad, FWSFTacticStatus& Out) const;

	/** 扩展表由仿真实例持有，跨该实例的会话复用。项目卸载处理器前须显式注销。 */
	FWSFBehaviorExtensions& GetBehaviorExtensions() { return BehaviorExtensions; }

	/** 更新表现层公告及其显示时长（秒）。 */
	void AnnounceBanner(const FText& Message, float DurationSeconds = 2.8f);

private:
	friend class UWSFBattleWorldSubsystem;

	/** 上层槽位与军团一一对应，所有索引在本局有效。资产引用通过 AddReferencedObjects 上报。 */
	struct FTacticalSquad
	{
		int32 Index = INDEX_NONE;
		FVector2f Offset = FVector2f::ZeroVector;
		TObjectPtr<UWSFFormationProfile> Formation;

		/** 同组的每支军团独立保存策略进度。领袖交接不改变其他编组的记忆。 */
		FWSFTacticStatus Tactic;

		/** 首次接敌后阵心不跟随个别追兵。集体推进和退避各自累计距离，策略切换不返还额度。 */
		FVector2f CombatAnchor = FVector2f::ZeroVector;
		FVector2f EscapeDirection = FVector2f::ZeroVector;
		float Advanced = 0.0f;
		int64 LastReformFrame = -1;
		/** 重整后正向哪个可见军团恢复推进。只维持本段推进，不跨目标或军令继承。 */
		int32 ReformTarget = INDEX_NONE;
		/** 最后进入攻击范围的敌军团，用于区分歼灭原目标与原目标暂时脱离。 */
		int32 EngagedSquad = INDEX_NONE;
		/** 主敌只能由整队采样提交。换目标的时间按逻辑步计算，重开、改令、换帅后不继承。 */
		int64 PrimarySince = -1;
		float Retreated = 0.0f;
		bool bAnchored = false;
		bool bEngaged = false;
		bool bFallingBack = false;
		int32 Focus = INDEX_NONE;
		/** 零步长刷新可以重采事实，但不能挤掉下次固定步的阶段判定。 */
		int64 LastDecisionFrame = -3;
		int32 LastLeader = INDEX_NONE;
		bool bSuspended = true;
	};

	struct FTacticalGroup
	{
		/** 按上次采样的近战接触共享火力需求。固定候选数，避免全组成员两两匹配。 */
		struct FFireRequest
		{
			int32 Enemy = INDEX_NONE;
			int32 Weight = 0;
			int32 Reserved = 0;
		};
		TArray<FFireRequest, TInlineAllocator<4>> FireRequests;
		TArray<FTacticalSquad> Members;
		int32 Leader = INDEX_NONE;
		float Heading = 0.0f;

		/** 累积可见转角后才重排，消除领袖细微转向造成的反复换位。停转时再按最终朝向匹配。 */
		float LastSlotHeading = 0.0f;
		bool bMatchSlots = false;
		bool bTurning = false;
		float SeparationDistance = 0.0f;
		float RegroupDistance = 0.0f;
		float GuardRadius = 0.0f;
		int32 Threat = INDEX_NONE;

		/** 由全组共用的一次威胁采样确定，避免每名护卫分别向领袖做净空查询。 */
		bool bLeaderInMelee = false;
		bool bWait = false;
	};

	/** 移动与战斗各自在实际采用动作的位置写入。新逻辑步清零，暂停时修改配置不重复产生攻击。 */
	struct FTacticalExecution
	{
		int32 Target = INDEX_NONE;
		EWSFBehaviorMove Move = EWSFBehaviorMove::Hold;
		EWSFBehaviorAttack Attack = EWSFBehaviorAttack::None;
		bool bOrdered = false;
		bool bStaggered = false;
	};

	/** 内部状态按单位索引直取。跨帧保留的目标仅在原会话内使用，离场后不复用下标。 */
	struct FTacticalUnit
	{
		FWSFBehaviorMemory Memory;
		FWSFBehaviorIntent Intent;

		/** 先采集个人目标，再按统一快照分配响应者。不可用支援目标反写个人索敌历史。 */
		int32 LocalTarget = INDEX_NONE;
		/** 主敌裁决后，本次决策实际采用的目标。保留 LocalTarget 供下一轮独立报告。 */
		int32 LineTarget = INDEX_NONE;
		/** 主任务只改动有权接管的通道。局部反击、援护和强制行军不继承旧的主攻限制。 */
		int32 AssignedEnemy = INDEX_NONE;
		FVector2f LineDirection = FVector2f::ZeroVector;
		bool bContact = false;
		bool bIncoming = false;
		bool bAvoiding = false;
		/** 同一次感知中对所有局部威胁选出的可通行退路。连续脱离失败时允许原地自卫。 */
		FVector2f EscapeDirection = FVector2f::ZeroVector;
		float BestClearance = 0.0f;
		int64 LastEscapeProgress = 0;
		bool bPinned = false;
		int64 RetryEscapeFrame = 0;
		/** 可感知且能实际威胁自己的近战敌人。与我方能否够到敌人分开。 */
		int32 PressingEnemy = INDEX_NONE;
		int32 PressureCount = 0;
		int32 SupportTarget = INDEX_NONE;
		int32 CoverTarget = INDEX_NONE;
		/** 纪律只约束本步主动运动，保留原始意图供调试与攻击裁决。 */
		FWSFCombatDiscipline Discipline;
		bool bRegrouping = false;
		/** 本步军团已抵达追击边界，超出个人可达范围的目标只能观察。 */
		bool bPursuitSpent = false;
		bool bLimited = false;
		bool bFallingBack = false;
		bool bSupporting = false;
		FTacticalExecution Execution;
		/** 执行后逐步累计。跨越三帧一次的决策采样，避免漏掉中间帧的攻击与移动受限。 */
		int32 AttacksExecuted = 0;
		int32 StalledFrames = 0;
		int32 LimitedFrames = 0;

		/** 求值与移动不一定同帧。记录当时参与比较的距离，避免用新位置解释上一次决策。 */
		int64 DecisionFrame = 0;
		float TargetDistance = -1.0f;
		float AttackRange = 0.0f;
		float SlotDistance = 0.0f;
		FVector2f Slot = FVector2f::ZeroVector;

		/** 阵型槽位的世界朝向。临时避让和索敌都不修改这份归位参考。 */
		float SlotFacing = 0.0f;

		/** 仅缓存寻路成功后得到的路点。失败时仍保留下次规划帧，惯性和推挤不会生成反向目标。 */
		TOptional<FVector2f> Approach;
		int64 NextPlan = 0;
		EWSFLeaderState Leader = EWSFLeaderState::Unassigned;
		int32 Target = INDEX_NONE;
		float Pace = 1.0f;
		bool bDirty = true;
		bool bCompressed = false;
		bool bCombat = false;
	};

	/** 每名单位独立记录助跑和上次接触的敌人。按实际位移蓄势，切换索敌目标不会刷新冲击资格。 */
	struct FChargeRun
	{
		enum class EPhase : uint8
		{
			Ready,
			RunUp,
			Charging,
			Melee
		};

		EPhase Phase = EPhase::Ready;
		float Distance = 0.0f;
		int32 Opponent = INDEX_NONE;

		/** 双方第一次相碰即结束本次助跑。同一逻辑步后续碰撞和二次推挤不能重复结算。 */
		void Engage(int32 Other)
		{
			Phase = EPhase::Melee;
			Distance = 0.0f;
			Opponent = Other;
		}
	};

	/** 接敌点只在当前步内使用。以目标索引为表头、进攻者索引为链节，避免为每个目标另建容器。 */
	struct FMeleeContact
	{
		int32 First = INDEX_NONE;
		int32 Next = INDEX_NONE;
		FVector2f Point = FVector2f::ZeroVector;
	};

	TArray<FChargeRun> ChargeRuns;
	TArray<FMeleeContact> MeleeContacts;
	void PrepareMeleeContacts();
	void ReserveMeleeContact(int32 Index, int32 Target, FVector2f Point);
	bool IsMeleeContactFree(int32 Index, int32 Target, FVector2f Point) const;

	TArray<FTacticalGroup> TacticalGroups;
	TArray<FTacticalUnit> TacticalUnits;
	TMap<int32, FWSFCapabilitySet> CapabilityOverrides;
	FWSFBehaviorExtensions BehaviorExtensions;
	int64 TacticalFrame = 0;
	/** 仅装配可选攻击方式的战局分配时钟。准备要求同一目标连续合法，切换不刷新攻击冷却。 */
	struct FWeaponClock
	{
		int32 Mode = 0;
		int32 PreparingFor = INDEX_NONE;
		int32 Prepared = 0;
		int64 LastAttempt = -1;
		int64 ReadyAt = 0;
	};
	TArray<FWeaponClock> WeaponClocks;
	/** 先读同一份武器快照再批量切换，避免后决策者看到本帧前人的换装结果。 */
	TArray<TPair<int32, int32>> PendingSwitches;
	int64 WeaponFrame = 0;
	void UpdateWeapons();
	const FWSFAttackMode* ActiveWeapon(int32 Unit) const;
	EWSFProjectileTrajectory UnitTrajectory(int32 Unit) const;
	bool FinishPreparation(int32 Unit, int32 Target, const FWSFAttackMode* Mode);

	void ResetTactics();
	bool CanChangeTactics() const;
	int32 FindTacticalSquad(FWSFSquadId Id) const;
	const FTacticalSquad* FindGroupMember(FWSFSquadId Id) const;
	const FWSFCapabilitySet& UnitCapabilities(int32 Index) const;
	float MeleeReach(int32 Unit) const;
	bool InMeleeRange(int32 Unit, int32 Other, float DistanceSq, float Reach) const;
	float MaxMeleeReach() const;
	bool HasFiringSpace(int32 Unit, float MaxReach, const FWSFAttackMode* Mode);
	float EffectiveWeaponRange(int32 UnitIndex, int32 TargetIndex, float BaseRange, EWSFProjectileTrajectory Trajectory) const;
	bool ApplyGroup(FTacticalGroup Candidate, int32 GroupIndex, FString& OutError, bool bChangeLayout = false);
	bool BuildGroupSlots(const FTacticalGroup& Candidate, TArray<TArray<FVector2f>>& Pending, FString& OutError,
		int32 ReinforcedSquad = INDEX_NONE, int32 ExtraCount = 0, bool bRefit = false) const;
	/** 不为每名士兵常驻一张寻路网格。直达受阻时共享一次搜索的工作区，仅保留下一路点。 */
	FWSFTacticalRouteBatch25D FollowPlanner;
	int32 FollowGroup = INDEX_NONE;
	float FollowRadius = 0;
	int32 MovementGroup(int32 UnitIdx) const;
	FWSFTacticalRoute25D FollowRoute;
	void RebuildTacticalSlots(FWSFSquadRuntime& Squad);
	/** 正式槽号始终由阵型维护。这里只为受阻成员生成本步的局部归队目标。 */
	void ResolveBlockedSlots(const FWSFSquadRuntime& Squad, const FTacticalGroup& Group, FVector2f Center,
		float Cos, float Sin, float Scale, const FWSFMovementBodySpec& Body, bool bAutonomous);
	void MatchTacticalSlots(FWSFSquadRuntime& Squad, int32 Leader, FVector2f Center,
		float Cos, float Sin, FWSFSquadMarch* March);
	/** 按本帧圆盘净空分流，返回是否已允许整队恢复正式槽位。 */
	bool UpdateMarchPassage(FWSFSquadMarch& March, const FWSFMovementBodySpec& Body);
	FVector2f FollowWaypoint(int32 Unit, FVector2f Goal, FVector2f Fallback, float Contact = 0.0f);
	void UpdateTacticalOrders(float FixedDt, bool bCombat, TArrayView<FWSFSquadMarch> Marches = {});

	/** 先冻结编组朝向，再逐军团生成槽位、采样决策并更新执行状态。 */
	struct FTacticalGroupFrame;
	struct FTacticalSlotFrame;
	void UpdateMemberOrders(FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
		TArrayView<FWSFSquadMarch> Marches, float& Pace);
	void PublishTacticalSlots(FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
		FTacticalSlotFrame& Slots, const FWSFMovementBodySpec& Body);
	void ApplyMemberOrders(FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
		const FTacticalSlotFrame& Slots, const FWSFMovementBodySpec& Body, float& Pace);
	/** 槽位更新后、单兵求值前统一采集。只在正式逻辑步推进阶段。 */
	void UpdateSquadDecision(FTacticalSquad& Member, FTacticalGroup& Group, bool bAdvance, bool bActive);

	/** 接触点只在本轮采样和支援分配间借用，不跨固定步缓存。 */
	struct FSquadContactSample;
	void SampleSquadContacts(FTacticalSquad& Member, FTacticalGroup& Group,
		bool bAdvance, bool bReset, FSquadContactSample& Sample);
	void AssignSquadSupport(FTacticalSquad& Member, TConstArrayView<int32> Contacts,
		bool bStationary, bool bResetMemory, bool bKeep);
	/** 非负值为军团，-1 表示未指定，独立武将的序号从 -2 向下编码，增援不改变已有键。 */
	int32 TacticalEnemyKey(int32 Target) const
	{
		return Units.SquadIndex[Target] != INDEX_NONE ? Units.SquadIndex[Target] : -2 - Units.HeroRuntimeIndex[Target];
	}

	/** 复用每个成员已经完成的邻域查询。按军团下标归并，独立武将另占一项，清理只遍历本轮观测到的项。 */
	struct FEnemyObservation
	{
		int32 Witnesses = 0;
		int32 Contacts = 0;
		int32 Front = 0;
		int32 Unit = INDEX_NONE;
		float DistanceSq = MAX_flt;
	};
	TArray<FEnemyObservation> ObservationScratch;
	TArray<int32> ObservedEnemies;
	void ResolveSquadSight(FTacticalSquad& Member, FVector2f Forward, const FWSFSquadSituation& Previous);
	/** 主敌确定后按实际武器统计稳定作战机会，再为全队提交唯一的接战状态。 */
	void ResolveEngagement(FTacticalSquad& Member, const FWSFSquadSituation& Previous);
	void CollectFireRequests(FTacticalGroup& Group);
	void UpdateEscapeRoute(int32 Unit, FVector2f Away, float Clearance, bool bContinue, bool bAdvance);
	void AdvanceCombatAnchor(FTacticalSquad& Member, const FWSFCombatDiscipline& Rules,
		const FWSFMovementBodySpec& Body, float FixedDt, bool bActiveLeader);

	void EvaluateTactics(int32 Index, const FTacticalSquad& Member, const FTacticalGroup& Group, bool bCombat);
	int32 FindTacticalTarget(int32 Index, FVector2f Origin, float Range, int32 Protect, bool bCheckContact = false,
		int32 Previous = INDEX_NONE, bool bTargetOnly = false);
	void ConstrainTacticalMovement(int32 Index, FVector2f& Direction, float& Speed);
	void ApplyTacticalMovement(int32 Index, FVector2f& Direction, float& Speed, bool& bBrace);
	bool IsTacticalUnit(int32 Index) const;
	bool IsUnitBracing(int32 Index) const;
	bool IsUnitShielding(int32 Index) const;
	bool CanCharge(int32 Index) const;
	bool CanUnitAttack(int32 Index, FWSFCombatTrace::ECheck* Reason = nullptr) const;

	/** 固定步按整数帧推进，从起始秒数重算读数，避免累减浮点误差让整帧冷却多等一帧。
	 *  计时器只拥有用于换算的内部状态。技能、军令和单位状态仍通过现有秒数字段重置或延长冷却。 */
	struct FCombatCountdown
	{
		float StartSeconds = 0;
		float LastSeconds = 0;
		int32 ElapsedSteps = 0;
		void Advance(float& Seconds, float Dt);
	};
	struct FUnitCountdowns
	{
		FCombatCountdown Attack;
		FCombatCountdown Stagger;
	};
	TArray<FUnitCountdowns> UnitCountdowns;
	TArray<TArray<FCombatCountdown>> SkillCountdowns;
	FCombatCountdown LeftCommandClock;
	FCombatCountdown RightCommandClock;

	/** 世界统一调度战局时，不允许其他调用者单独推进正在执行的军令。 */
	void AdvanceFixedTick(float FixedDt);

	/** 结束会话后主动释放战局对资源和指令的引用，原有表现层监听器可继续等待下一局。 */
	void ReleaseSession();

	/** 仅在释放或成功替换战局时清空观测。局内切换观察对象时仍须区分尚在飞行的弹丸。 */
	void ResetSessionObservations();

	/** 预检通过后才允许替换旧局。准备数据只在开局调用栈内有效。 */
	struct FInitialDeployment;
	void BeginBattleSession(const FWSFBattleInitContext& InContext, const FWSFBattleField25D& InField,
		const UWSFElementReactionMatrix* InReactionMatrix, int32 ExpectedTotalUnits);
	void DeployInitialSquads(const FWSFBattleInitContext& InContext,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable, FInitialDeployment& Plan);
	void DeployInitialHeroes(const FWSFBattleInitContext& InContext,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable, const FInitialDeployment& Plan);
	FVector2f FindInitialHeroPosition(FWSFHeroBattleRuntime& HeroRuntime, bool bIsLeftHero, int32 OrdinalOnSide, float HeroRadius);
	void IndexInitialUnits(int32 ExpectedTotalUnits);

	/** 同一兵种使用相同碰撞半径，整队提交前还须检查候选槽位之间的距离。 */
	static bool HasSlotOverlap(const TArray<FVector2f>& Positions, float Radius);

	/** 严格部署在替换旧局前检查入场边界，成功后直接复用同一批局部槽位。 */
	static bool PrepareInitialSlots(const FWSFBattleField25D& Field, const FWSFSquadSpawnSnapshot& Snapshot,
		const FWSFTroopTableRow& Row, TArray<FVector2f>& OutOffsets);

	/** 未提供预检槽位时，按兼容快照或战中增援的规则生成。 */
	FWSFSquadId SpawnPreparedSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& Row,
		TArray<FVector2f> PreparedOffsets);

	/** 战前减员后按编制顺序压紧存活者的槽号，不移动成员的实际位置。 */
	void RefreshDeploymentSlots(FWSFSquadRuntime& Squad);

	/** 检查候选槽位是否可用，整队重新部署时排除本队原位置。 */
	bool CanOccupySlot(FVector2f Position, const FWSFMovementBodySpec& Body, int32 MovingSquad = INDEX_NONE);

	/** 统计参与武将包围判定的附近敌军数。 */
	int32 CountSurroundingEnemies(int32 HeroUnitIndex);

	/** 先计算所有候选槽位，再统一提交锚点、阵型与成员位置。 */
	bool TryDeploySquad(FWSFSquadRuntime& Squad, FVector2f Anchor, EWSFFormationType Formation);

	/** 以环境步长推进地表、天气与水文求解。 */
	void StepEnvironmentAutomata(float EnvDt);

	/** 将环境反应按格关联到受影响的在场单位。 */
	void ResolveReactionEvents();

	/** 初次部署、整队召唤和原队补员共用的入场初始化。槽号只在存活成员之间连续。 */
	void SpawnSoldier(int32 SquadIndex, int32 Slot, FVector2f Position);
	bool FindReinforcementPositions(const FWSFSquadRuntime& Squad, int32 Count, TArray<FVector2f>& Positions);

	/** 按当前存活名单逐将增加怒气。来源负责按实际扣血量换算，并在提交阵亡前调用。 */
	void GrantCombatRage(FWSFFactionId Faction, float RageAmount);

	/** 同一单位只提交一次阵亡。来源指定应记击杀的军团下标，默认不记击杀。 */
	void ResolveUnitDeath(int32 UnitIdx, float MoraleShockMult, int32 CreditedSquadIndex = INDEX_NONE);

	/** 向单位及所在军团结算环境伤害与士气损失。 */
	void ApplyEnvironmentImpact(int32 UnitIdx, float Damage, float MoraleLoss);

	uint64 VisibilityRevision = 0;
	/** 复用未变化的光照缓存，更新双方对军团和武将的可见性。 */
	void RefreshVisibility(bool bForce = false);

	/** 首次结算包含零时刻，后续只消费上次终点之后尚未执行的关键帧。 */
	void AdvanceSkillTimeline(FWSFActiveSkillExecution& Exec, float DeltaSeconds);

	/** 推进活动时间轴并清理已结束的施放记录。 */
	void StepActiveSkillTimelines(float FixedDt);

	/** 按命中范围结算单位效果和军团士气。 */
	void ExecuteSkillHitboxKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillHitboxTrackKey& Key);

	/** 将环境关键帧投影到地表与障碍场。 */
	void ExecuteSkillEnvironmentKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillEnvironmentTrackKey& Key);

	/** 为各通行组重建面向双方目标的流场。 */
	void RebuildSideFlowFields();

	/** 重算军团重心与士气，再按军令确定目标锚点。 */
	void StepSquadTacticsAndMorale(float FixedDt);
	struct FSquadMovementStep;
	void UpdateSquadAnchor(int32 SquadIdx, const FSquadMovementStep& Step);
	void ApplySquadManeuver(int32 SquadIdx, const FSquadMovementStep& Step, float FriendlyRetreatX,
		FVector2f EnemyGoalPos, float BestDistSq, bool bConfirmed, const FTacticalSquad* Commanded);

	/** 先按阵型和地形裁剪主动位移，再处理接触分离与二次裁剪。 */
	void StepUnitMovementAndSC2Collision(float FixedDt, TConstArrayView<FVector2f> MarchOffsets = {});

	/** 单步准备军团旋转和槽位重心。单兵依次更新运动意图、速度与身体朝向，暂不写入新坐标。 */
	struct FMovementStep;
	struct FUnitMotion;
	void UpdateUnitVelocities(float FixedDt, bool bDeployment, TConstArrayView<FVector2f> MarchOffsets);
	void PrepareCombatMovement(FMovementStep& Step);
	bool BeginUnitMovement(int32 UnitIdx, float FixedDt, bool bDeployment);
	void SelectHeroMovement(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion) const;
	void SelectSoldierMovement(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion);
	void ApplyMovementOrders(int32 UnitIdx, FUnitMotion& Motion);
	void CommitUnitVelocity(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion);
	void UpdateUnitFacing(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion);

	/** 首次裁剪从上一步末端起算。地表突变时先脱困，推挤结束后只复核额外位移。 */
	FVector2f ClipDisplacement(int32 Index, FVector2f Start, FVector2f Delta, const FWSFMovementBodySpec& Body);
	void ClipActiveMovement(float FixedDt, TArray<int32, TInlineAllocator<32>>& Stranded);
	void EscapeStrandedUnits(float FixedDt, TConstArrayView<int32> Stranded);
	void ClipPushedMovement();

	/** 按稳定顺序处理每对接触。友军只让行，敌军先分离，首轮再按冲势结算反制或践踏。 */
	struct FUnitContact;
	void ResolveUnitContacts(bool bDeployment);
	float ComputeUnitEffectiveMass(int32 Idx, float GlobalBracingScale, bool& bOutBracing, float& OutEffectiveChargeMult) const;
	void SeparateFriendlyUnits(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, bool bDeployment);
	void SeparateEnemyUnits(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, bool bResolveImpact);
	void ResolveEnemyImpact(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, float EnemyYieldI, float EnemyYieldJ);
	void ApplyCollisionImpactDamage(int32 AttackerIdx, int32 VictimIdx, float RawDamage);

	/** 依据锚点进场路线求终点朝向，布阵预览和正式军令共用。 */
	float ResolveMarchHeading(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFTacticalPathfinder25D& Pathfinder) const;
	bool PlanMarchArrival(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFSquadMarch& March, bool bAdjust, FString* OutFailReason, TOptional<float> Facing = {}) const;

	/** 新目标严格校验整队终点。通行变化导致的重规划仍保留旧令，直至阻挡解除或调用者取消。 */
	bool BuildSquadMarch(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFSquadMarch& March,
		bool bCheckGoal, FString* OutFailReason = nullptr, float SlotScale = 1.0f) const;

	/** 就近调整单军团的临时集结位置。多军团保持共享锚点，由原校验统一裁决。 */
	float AdjustMarchGoal(const FWSFSquadRuntime& Squad, FVector2f& Goal) const;

	/** 合并同帧地形和水文修改，只在输入有变时重建屏障与代价。 */
	void PrepareMarchNavigation();
	bool IsMarchPaletteCurrent() const;
	bool IsMarchRouteDirty(const FWSFSquadMarch& March) const;
	void UpdateMarchRoutes(TArrayView<FWSFSquadMarch> Marches);
	void UpdateOwnedMarches();
	/** 两个阶段共用寻路和到达判定。战时只替换受令单位的移动输入，其余单位继续自主行动。 */
	void AdvanceMarches(TArrayView<FWSFSquadMarch> Marches, float FixedDt);
	int32 GetMarchFireTarget(const FWSFSquadMarch& Order, const FWSFSquadRuntime& Squad, bool bOnRequest);
	void CheckCombatArrival(FWSFSquadMarch& Order, const FWSFSquadRuntime& Squad);

	/** 只在对向接触持续抵消位移时检查侧向净空，下一步仍由共用运动学求解。 */
	FVector2f FindMarchYieldOffset(int32 UnitIndex);

	/** 每次成功启动生成独立标识，区分重复使用同一军团编号的不同战局。 */
	TSharedPtr<FWSFSquadMarch::FSession> MarchSession;
	TArray<FWSFSquadMarch> MarchOrders;
	uint64 PaletteRevision = 0;
	bool bDeploymentTerrainDirty = false;
	bool bManagedByWorld = false;

	/** 仅用于通知世界子系统处理暂停期间的结束请求，独立仿真不绑定。 */
	FSimpleDelegate OnSkillDispatchComplete;
	bool bMovedDuringDeployment = false;

	/** 按单位索引复用行军剩余位移，零向量表示本步无主动移动。 */
	TArray<FVector2f> MarchScratch;

	/** 本步受战时军令约束的成员，含跟随领袖的侧翼。零位移也可能是等待入槽，不能用方向推断。 */
	TBitArray<> CombatMarchUnits;
	bool IsCombatMarching(int32 Index) const { return CombatMarchUnits.IsValidIndex(Index) && CombatMarchUnits[Index]; }

	/** 使用移动后的空间索引结算普通攻击与在途投射物。 */
	void StepUnitCombatAndProjectiles(float FixedDt);

	/** 每步只读一次规则和风。每名攻击者按原单位顺序完成索敌、命中或发射。 */
	struct FCombatStep;
	struct FAttackSource;
	void StepUnitAttack(int32 UnitIdx, const FCombatStep& Step);
	void TryMeleeAttack(const FAttackSource& Source, const FCombatStep& Step);
	void TryRangedAttack(const FAttackSource& Source, const FCombatStep& Step);
	void FireAtTarget(const FAttackSource& Source, const FCombatStep& Step, int32 ChosenTarget, float ChosenRange);
	void ApplyCombatDamageToUnit(const FCombatStep& Step, int32 AttackerIdx, FWSFFactionId AttackerFaction,
		FVector2f AttackSourcePos, int32 TargetIdx, float RawDamage, bool bIsRangedHit, bool bObservedImpact = false);

	/** 发射结束后再按弹丸数组顺序遍历，包括本步刚发射的弹丸。 */
	void StepProjectiles(const FCombatStep& Step);
	void AdvanceProjectile(FWSFProjectileInstance& Proj, const FCombatStep& Step, FVector2f FieldMin, FVector2f FieldMax);
	int32 SweepProjectileUnits(const FWSFProjectileInstance& Proj, const FWSFSpatialRayHit3D& RayHit, float& FirstFraction);
	bool IsProjectileMarginBlocked(int32 Unit, const FVector3f& Point) const;
	void ResolveProjectileHit(const FWSFProjectileInstance& Proj, const FCombatStep& Step,
		int32 HitEnemyIdx, bool bObservedImpact);
	bool ResolveIceImpact(FVector2f ImpactXY, float ShatterRadius, TFunctionRef<void(int32, float)> OnFall);

	/** 在本步伤亡落定后判定胜负、追击与超时。 */
	void EvaluatePhaseTransitions(float FixedDt);

	/** 按阵营与终局原因生成交给宿主的结算快照。 */
	void BuildSettlementResult(FWSFFactionId WinnerId, EWSFBattleEndReason Reason);

private:
	/** 当前战局阶段，决定可接受的指令和本步需要执行的子系统。 */
	EWSFBattlePhase CurrentPhase = EWSFBattlePhase::None;

	/** 战场左侧阵营句柄。 */
	FWSFFactionId LeftFactionId;

	/** 战场右侧阵营句柄。 */
	FWSFFactionId RightFactionId;

	/** 战斗判定使用的随机流，与环境演进分离。 */
	FWSFDeterministicRng RandomStream;

	/** 火势蔓延单独取样，避免战斗索敌次数改变天气演进的随机序列。 */
	FWSFDeterministicRng EnvironmentRandomStream;

	/** 本局独立的可变高度场。 */
	FWSFBattleField25D BattleField;

	/** 与当前高度场配套的连续障碍场。 */
	FWSFObstacleField25D ObstacleField;

	/** 本局时刻、天气和能见度参数。 */
	FWSFBattleEnvironmentState Environment;

	/** 按环境步长推进的地表与水文状态。 */
	FWSFEnvironmentSimulator EnvironmentSimulator;

	/** 按战场格索引的光照快照，跨逻辑帧复用。 */
	TArray<float> CellLight;

	/** 上次生成光照时的在场持炬单位位置（厘米）。 */
	TArray<FVector2f> TorchPositions;

	/** 生成光照时使用的地形修订号。 */
	uint32 LightTerrainRevision = 0;

	/** 生成光照时使用的地表光源修订号。 */
	uint32 CachedLightSourceRevision = 0;

	/** 同一批次每格最多一条即时反应，沿用地表遍历顺序，按格号二分查找。 */
	TArray<FWSFElementReactionEvent> ReactionEvents;

	/** 缓存的光照网格是否按夜战规则生成。 */
	bool bLightGridAtNight = false;

	/** 固定步执行期间拒绝重入，避免同一步重复推进。 */
	bool bInFixedTick = false;

	/** 对手决策策略，允许为空。 */
	TUniquePtr<IWSFBattleAIDirector> OpponentAIDirector;
	bool bOpponentOrdersEnabled = true;

	/** 当前战局的可调规则资产。 */
	TObjectPtr<UWSFBattleRuleConfig> ActiveRuleConfig = nullptr;

	/** 用于解析地表元素相互作用的反应矩阵。 */
	TObjectPtr<const UWSFElementReactionMatrix> ReactionMatrix = nullptr;

	/** 格子按索引引用的地表配置。 */
	TArray<TObjectPtr<UWSFTerrainProfile>> TerrainPalette;

	/** 士兵和武将共用的分列单位数据。 */
	FWSFUnitSoA Units;

	/** 按军团索引访问的战术状态。 */
	TArray<FWSFSquadRuntime> Squads;

	/** 按武将运行时索引访问的资源和技能状态。 */
	TArray<FWSFHeroBattleRuntime> Heroes;

	/** 当前战局的投射物实例。 */
	TArray<FWSFProjectileInstance> Projectiles;
	FWSFCombatTrace CombatTrace;
	uint32 ObservationSerial = 0;
	int64 ObservationFrame = 0;
	bool bDisableScatter = false;

	/** 按载荷结构类型查找的宿主扩展处理器。 */
	TMap<FObjectKey, FPayloadHandler> PayloadHandlers;

	/** 派发技能效果时阻止递归施放。 */
	bool bDispatchingSkill = false;

	/** 尚待推进的技能时间轴。 */
	TArray<FWSFActiveSkillExecution> ActiveSkills;

	/** 按单位位置与半径重建的近邻查询索引。 */
	FWSFSpatialHash2D SpatialHash;

	/** 完成入场部署时记录的重叠单位对数。 */
	int32 InitialOverlapCount = 0;

	/** 按首次出现顺序分组。只持有数组，查询时才构造视图，避免重建后留下悬垂引用。 */
	struct FNavigationGroup
	{
		/** 用于地形代价查询的移动类型。 */
		FGameplayTag MoveType;

		/** 本组允许跨越的基础高差（厘米）。 */
		float MaxClimb = 150.0f;

		/** 与实体最终写入的半径完全一致。零半径仅用于默认调试流场。 */
		float Radius = 0.0f;

		/** 按地表配置索引排列的通行代价。 */
		TArray<float> PaletteCosts;

		/** 左侧阵营面向右侧目标的流场。 */
		FWSFFlowField25D ToRight;

		/** 右侧阵营面向左侧目标的流场。 */
		FWSFFlowField25D ToLeft;

		/** 周期刷新只重算种子变化的一侧。任一通行条件变化都必须使双向缓存失效。 */
		TArray<FIntPoint> RightSeeds;
		TArray<FIntPoint> LeftSeeds;
		uint64 GeometryRevision = MAX_uint64;
		uint64 HazardRevision = MAX_uint64;
		uint64 PaletteRevision = MAX_uint64;

		/** 根据出发阵营选取行军方向。 */
		const FWSFFlowField25D& Flow(bool bLeft) const { return bLeft ? ToRight : ToLeft; }
	};

	/** 按移动类型、可跨高差和半径共享的导航数据。 */
	TArray<FNavigationGroup> NavigationGroups;

	/** 按地表索引排列的攀爬能力倍率。 */
	TArray<float> PaletteClimbScales;

	/** 复用参数相同的通行组，返回稳定的组索引。 */
	int32 RegisterNavigationGroup(FGameplayTag MoveType, float MaxClimb, float Radius);

	/** 按当前地表配置更新各组的通行代价。 */
	void RefreshNavigationCosts(bool bReserveFlowFields = true);

	/** 构造引用当前数组的通行视图，重建后必须重新获取。 */
	FWSFNavTerrainCostProfile GetNavigationCosts(int32 GroupIndex) const;

	/** 近邻查询共用的临时索引数组，下一次查询会覆盖结果。 */
	TArray<int32> QueryNeighborScratch;
	/** 只在同一轮军团感知中共享近战触及距离，武器、能力或军令更新后不得沿用。 */
	TArray<float> DecisionMeleeReach;
	/** 首次破冰后按战局复用，不为无破冰弹体的帧分配内存。 */
	TArray<FIntPoint> ShatteredIceCellsScratch;

	/** 本帧主动位移裁剪后的圆心，只有被推挤改变的单位才需要再次扫掠。 */
	TArray<FVector2f> BeforePushPositions;

	/** 左侧当前生效的军令。 */
	EWSFMacroCommandType LeftMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;

	/** 右侧当前生效的军令。 */
	EWSFMacroCommandType RightMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;

	/** 初始推进仅为默认行军方向。收到显式军令后，移动纪律才可覆盖战术阶段的待命规则。 */
	bool bLeftCommandIssued = false;
	bool bRightCommandIssued = false;

	/** 左侧军令剩余冷却时间（秒）。 */
	float LeftCommandCooldown = 0.0f;

	/** 右侧军令剩余冷却时间（秒）。 */
	float RightCommandCooldown = 0.0f;

	/** 正式交战用时（秒）。双精度累积避免默认 30 Hz 下第 2700 步仍未达到 90 秒。 */
	double ElapsedCombatSeconds = 0.0;

	/** 仅当前场次免除交战倒计时。 */
	bool bUnlimitedCombat = false;

	/** 追击阶段单独累计的用时（秒）。 */
	double PursuitElapsedSeconds = 0.0;

	/** 尚未凑够一个环境步长的余量（秒）。 */
	float EnvironmentStepAccumulator = 0.0f;

	/** 距上次重建流场的累计时间（秒）。 */
	float FlowFieldRefreshAccumulator = 0.0f;

	/** 地形或障碍变化后提前触发流场重建。 */
	bool bFlowFieldsDirty = true;
	/** 视野变化只要求立即重查双方目标。几何、地表代价等变更仍按全部通行组失效处理。 */
	bool bReviewFlowGoals = false;

	/** 供表现层识别地形与障碍变更的修订号。 */
	uint32 TerrainRenderRevision = 1;

	/** 动态生成军团句柄时使用的下一候选序号。 */
	int32 NextDynamicSquadSerial = 1000;

	/** 由表现层读取的瞬时反馈。 */
	FWSFBattleFeelFeedback FeelFeedback;

	/** 追击时记录胜方，终局时补全各军团结算结果。 */
	FWSFBattleResult FinalResult;
};
