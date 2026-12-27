// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Behavior/WSFBehaviorProfile.h"
#include "Engine/DataAsset.h"
#include "WSFTactic.generated.h"

/**
 * @file WSFTactic.h
 * @brief 军团共用一份策略和阶段。资产只描述选择条件与阶段内可执行的单兵规则，
 *        运行中的计时、成员分工与观测值按战局保存，不写回配置。
 */

/** 按在场成员计数，每人每项至多贡献一次。左右以阵型正面为准，与成员转身无关。 */
UENUM(BlueprintType)
enum class EWSFTacticFact : uint8
{
	/** 人数按成员去重。接触统计不受转身和攻击冷却影响。 */
	Alive,
	Targets,
	Contacts,
	LeftContacts,
	RightContacts,
	Incoming,
	Charging,
	Staggered,

	/** 人数比例以在场人数为分母，士气比例按当前士气上限折算。 */
	TargetRatio,
	ContactRatio,
	FormedRatio,
	ReadyRatio,
	MoraleRatio,

	/** 领袖状态取自编组，可由同一领袖统领的不同军团共用。 */
	LeaderActive,
	LeaderInMelee,

	/** 同时满足射击条件的人数，以及仍未脱离危险区的人数。 */
	Shooters,
	Avoiding,
	Outside,
	OutsideRatio
};

/** 比较军团快照中的一项事实。比例取 0 到 1，领袖状态用 0 或 1。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFTacticCondition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	EWSFTacticFact Fact = EWSFTacticFact::Targets;

	/** 默认判断是否至少达到指定值。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic", meta = (ClampMin = "0"))
	float Threshold = 1.0f;

	/** 反向比较使用严格小于，使相邻区间不重叠。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	bool bBelow = false;
};

/** 所有必选条件均须满足。候选条件非空时还须至少命中一项。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFTacticFilter
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	TArray<FWSFTacticCondition> All;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	TArray<FWSFTacticCondition> Any;

	bool IsEmpty() const { return All.IsEmpty() && Any.IsEmpty(); }
};

/** 按列表顺序尝试，首个满足条件的出口生效。一个逻辑步最多转换一次。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFTacticTransition
{
	GENERATED_BODY()

	/** 同一策略中的目标阶段名。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FName Next;

	/** 从进入本阶段开始计时。无附加条件时可用于超时退出。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic", meta = (ClampMin = "0"))
	int32 MinimumFrames = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FWSFTacticFilter When;
};

/** 阶段共享时序，行为仍由每名成员分别按条件、优先级与能力裁决。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFTacticStage
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FName Name;

	/** 支援任务额外需要的能力。空列表沿用默认近战互援。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FGameplayTagContainer SupportCapabilities;

	/** 最多抽调多少名未接战的非领袖成员支援接触点。零表示不派员。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic", meta = (ClampMin = "0"))
	int32 SupportLimit = 0;

	/** 沿用普通行为规则，允许未派出的成员使用不同的守位动作。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic", meta = (TitleProperty = "Name"))
	TArray<FWSFBehaviorRule> Rules;

	/** 单阶段策略可留空。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic", meta = (TitleProperty = "Next"))
	TArray<FWSFTacticTransition> Transitions;
};

/** 可跨兵种引用的战术策略。首阶段是入口，策略退出时释放阶段和临时任务。 */
UCLASS(BlueprintType)
class WSFBATTLE_API UWSFTactic : public UDataAsset
{
	GENERATED_BODY()

public:
	/** 模式内唯一的策略名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FName Name;

	/** 兵种已启用纪律时可覆盖半径和后撤条件。全零继承基础配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FWSFCombatDiscipline Discipline;

	/** 数值较大者优先，同级按绑定次序裁决。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	int32 Priority = 0;

	/** 驻守军令期间暂停需要主动机动的策略。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	bool bRequiresMovement = false;

	/** 绑定时检查兵种原有授权。运行时失去整队授权时跳过该策略。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FGameplayTagContainer RequiredCapabilities;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FWSFTacticFilter Enter;

	/** 留空时沿用进入条件。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic")
	FWSFTacticFilter Sustain;

	/** 最短保持帧数。紧急的高优先级策略、失去必要授权和强制军令仍可打断。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic", meta = (ClampMin = "0"))
	int32 MinimumFrames = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Tactic", meta = (TitleProperty = "Name"))
	TArray<FWSFTacticStage> Stages;

	/** 独立检查阶段图和行为规则。兵种绑定时再检查具体武器与授权。 */
	bool Validate(FString& OutError) const;
};

/** 军团当前最重要的行动。阶段负责具体战术，不能改变强制军令和物理限制。 */
UENUM(BlueprintType)
enum class EWSFSquadAction : uint8
{
	March, Watch, Close, Deploy, Engage, Withdraw, Pursue, Regroup
};

/** 本队直接观察到的威胁。主敌与具体射击目标分开，方向人数按报告者计，不能解释为敌军人数。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFSquadSituation
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	EWSFSquadAction Action = EWSFSquadAction::March;

	/** 可使用当前攻击手段的人数与稳定覆盖人数。后者允许等待冷却和转身，不代表本帧可出手。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Available = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Coverage = 0;

	/** 当前主敌方向上有效武器的平均理想距离区间。近战是圆盘净距，远程是中心距。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float NearDistance = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float FarDistance = 0;

	/** 本轮实际可以从当前站位投入主攻的近战和远程分开计数。 */
	int32 Melee = 0;
	int32 Ranged = 0;
	int32 InBand = 0;
	int32 InsideMinimum = 0;
	/** 阵心沿主攻方向走过的路程和本段上限。槽位内的走位不占用阵心预算。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float Advanced = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float PursuitLimit = 0;
	bool bFireLine = false;

	/** 运行时军团索引。独立武将只设置观察对象，不虚构军团。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 EnemySquad = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 ObservedUnit = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Observers = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Front = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Left = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Right = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Rear = 0;

	/** 与主敌最近一次实际观察到的距离。-1 表示没有本队目视。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float Distance = -1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float DetectionDistance = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float EngagementDistance = 0.0f;

	/** 仅记录上次采样已确认的位置。失去目视后不沿用敌方实时坐标。 */
	FVector2f Position = FVector2f::ZeroVector;
};

/** 同一次观测得到的军团事实。没有存活成员时不再选择策略。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFTacticFacts
{
	GENERATED_BODY()

	/** 实际在场人数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Alive = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	FWSFSquadSituation Situation;

	/** 拥有可见目标的人数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Targets = 0;

	/** 可直接近战接触的人数，不要求冷却已经结束。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Contacts = 0;

	/** 接触来向位于左半侧的人数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 LeftContacts = 0;

	/** 接触来向位于右半侧的人数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 RightContacts = 0;

	/** 受到敌方冲锋威胁的成员数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Incoming = 0;

	/** 已完成助跑的成员数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Charging = 0;

	/** 正在硬直的成员数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Staggered = 0;

	/** 距离本步有效槽位一米以内的人数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Formed = 0;

	/** 未硬直且普通攻击冷却结束的人数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Ready = 0;

	/** 有目标且具备本轮射击机会的成员数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Shooters = 0;

	/** 仍在危险区的成员数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Avoiding = 0;

	/** 超出自由圈的存活成员数。沿用上一次执行时的纪律，避免策略选择依赖自身结果。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 Outside = 0;

	/** 当前军团士气比例。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	float MoraleRatio = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	bool bLeaderActive = false;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	bool bLeaderInMelee = false;

	float Read(EWSFTacticFact Fact) const;
};

/** 主决策只读快照。阶段内单兵选中的规则另见成员战术状态。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFTacticStatus
{
	GENERATED_BODY()

	/** 当前策略名称。空表示沿用原行为模式。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	FName Strategy;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	FName Stage;

	/** 模式中的策略下标，仅用于定位本次决策。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 StrategyIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 StageIndex = INDEX_NONE;

	/** 驻守时禁止选择必须离阵的策略。 */
	bool bStationary = false;

	/** 策略进入帧。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int64 SinceFrame = 0;

	/** 阶段进入帧。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int64 StageFrame = 0;

	/** 战术事实采样帧。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int64 SampleFrame = 0;

	/** 本次派出的支援人数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	int32 SupportCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	FWSFTacticFacts Facts;

	/** 进入时的依据与当前观测分开，避免维持期内敌人已离开却无法解释选中原因。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactic")
	FWSFTacticFacts EntryFacts;

	/** 仅使用已采样的事实推进。返回值表示需要清除上一阶段的单兵规则记忆。 */
	bool Update(const UWSFBehaviorProfile& Profile, const FWSFCapabilitySet& Capabilities, int64 Frame, bool bAdvance = true);
};
