// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFCapabilities.h"
#include "Data/WSFTroopTypes.h"
#include "WSFBehaviorProfile.generated.h"

/**
 * @file WSFBehaviorProfile.h
 * @brief 战术行为按当前快照和能力选取规则。规则只给出意图，不持有单位指针，也不直接修改位置与战斗结果。
 */

/** 从未编入领袖队伍、暂时失联和确认阵亡是三种不同的条件。 */
UENUM(BlueprintType)
enum class EWSFLeaderState : uint8
{
	Unassigned,
	Active,
	Separated,
	Fallen
};

/** Default 沿用战场军令和通常行军。Slot 指向本帧阵型分配的槽位。 */
UENUM(BlueprintType)
enum class EWSFBehaviorMove : uint8
{
	Default,
	Slot,
	Hold,
	Approach,
	Withdraw,
	KeepDistance,
	Charge
};

/** 一次只允许一种进攻或驻定防御动作。Auto 按本次交战的实际弹道检查授权。 */
UENUM(BlueprintType)
enum class EWSFBehaviorAttack : uint8
{
	None,
	Auto,
	Melee,
	Ranged,
	Brace,
	Shield
};

class UWSFTactic;
struct FWSFBehaviorExtensions;

/** 单次决策所见的只读快照。距离均以厘米计，Frame 为仿真逻辑帧号。 */
struct WSFBATTLE_API FWSFBehaviorContext
{
	int64 Frame = 0;
	EWSFLeaderState Leader = EWSFLeaderState::Unassigned;
	bool bLeaderSelf = false;
	bool bRouting = false;
	bool bCombat = false;
	bool bTarget = false;
	bool bThreat = false;
	bool bReady = false;
	bool bRanged = false;
	/** 最近敌人与正在威胁领袖的敌人可以是两个不同单位。各自的冲锋状态与有效射程独立采样。 */
	bool bTargetCharging = false;
	bool bThreatCharging = false;

	/** 由战场采样接战关系和后退净空，行为资产决定是否支援或改为原地还击。 */
	bool bLeaderInMelee = false;
	bool bRetreatBlocked = false;

	/** 来自同一军团快照。支援只改变目标来源，最终仍按自身的射程和能力判定。 */
	bool bSupporting = false;
	bool bInContact = false;
	bool bSquadInContact = false;
	bool bIncoming = false;
	bool bAvoiding = false;
	int32 StrategyIndex = INDEX_NONE;
	int32 StageIndex = INDEX_NONE;
	float HealthRatio = 1.0f;
	float MoraleRatio = 1.0f;
	float SlotDistance = 0.0f;
	float LeaderDistance = 0.0f;
	float TargetDistance = MAX_flt;
	float MinimumRange = 0.0f;
	float ThreatDistance = MAX_flt;
	float AttackRange = 0.0f;

	/** 负值表示两目标沿用同一射程。存在风场或高差时，远射应按各自的方向和位置分别计算。 */
	float ThreatRange = -1.0f;
	FGameplayTagContainer Tags;

	/** 项目扩展随仿真实例持有，仅本次调用有效。 */
	const FWSFBehaviorExtensions* Extensions = nullptr;
};

/** 同一条规则可同时给出移动、朝向、目标和战斗意图，任一必需能力缺失时整条规则降级。 */
struct WSFBATTLE_API FWSFBehaviorIntent
{
	FName Rule;
	EWSFBehaviorMove Move = EWSFBehaviorMove::Default;
	EWSFBehaviorAttack Attack = EWSFBehaviorAttack::None;
	bool bFaceTarget = false;
	bool bPreferThreat = false;
	float Distance = 0.0f;
};

/** 每名单位记录最近一次被实际采用的规则。调试显示按索引读取条件，不重新执行项目回调。 */
struct WSFBATTLE_API FWSFBehaviorMemory
{
	int32 RuleIndex = INDEX_NONE;
	int64 SinceFrame = 0;

	/** 仅在本次决策使用了非空的维持条件时置位。沿用进入条件的规则仍显示 Enter。 */
	bool bUsedSustain = false;

	/** 已命中过滤器的 All 全部成立。Any 按资产原序只记录首个成立项，没有候选或没有命中规则时为 INDEX_NONE。 */
	int32 MatchedAny = INDEX_NONE;
};

/** 项目自定义原子条件和行为通过显式注册接入。处理器只读本帧，返回 false 时继续尝试其他规则。 */
struct WSFBATTLE_API FWSFBehaviorExtensions
{
	using FCondition = bool (*)(const FWSFBehaviorContext&, const FWSFCapabilitySet&, float);
	using FAction = bool (*)(const FWSFBehaviorContext&, const FWSFCapabilitySet&, FWSFBehaviorIntent&);

	/** 传入空指针注销。自定义行为始终额外检查注册时声明的能力，输出仍需通过内置通道的能力校验。 */
	bool RegisterCondition(FGameplayTag Tag, FCondition Handler);
	bool RegisterAction(FGameplayTag Tag, FGameplayTag RequiredCapability, FAction Handler);

private:
	friend class UWSFBehaviorProfile;
	struct FBinding
	{
		FGameplayTag Capability;
		FAction Handler = nullptr;
	};
	TMap<FGameplayTag, FCondition> Conditions;
	TMap<FGameplayTag, FBinding> Actions;
};

UENUM(BlueprintType)
enum class EWSFBehaviorTest : uint8
{
	Combat,
	Routing,
	LeaderSelf,
	LeaderActive,
	LeaderSeparated,
	LeaderFallen,
	LeaderUnassigned,
	Target,
	Threat,
	TargetCharging,
	Ready,
	InRange,
	HealthBelow,
	MoraleBelow,
	SlotBeyond,
	LeaderBeyond,
	TargetWithin,
	ThreatWithin,
	HasTag,
	HasCapability,
	Enabled,
	Custom,

	/** 领袖身边的威胁已进入近战接触范围，护卫需要上前支援。 */
	LeaderInMelee,

	/** 沿远离当前目标的方向已没有一个身位的退路。 */
	RetreatBlocked,

	/** 当前成员承担支援、自身近战接触、同军团有人接战、敌方冲锋指向自身。 */
	Supporting,
	InContact,
	SquadInContact,
	IncomingCharge,

	/** 已进入危险距离且尚未脱离安全边界。 */
	Avoiding
};

/** 条件按精确标签或固定阈值比较。反选仅翻转有效查询，未注册的项目条件不能靠反选变成真。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBehaviorCondition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	EWSFBehaviorTest Test = EWSFBehaviorTest::Combat;

	/** 距离用厘米，生命与士气用比例。项目条件自行约定参数含义。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	float Threshold = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	bool bNegate = false;
};

/** 同时满足全部必选项和至少一个候选项。任一数组留空即不限制对应部分。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBehaviorFilter
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	TArray<FWSFBehaviorCondition> All;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	TArray<FWSFBehaviorCondition> Any;

	bool IsEmpty() const { return All.IsEmpty() && Any.IsEmpty(); }
};

USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBehaviorRule
{
	GENERATED_BODY()

	/** 模式内唯一名称，供调试界面解释当前决策。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	FName Name;

	/** 数值大者优先，同优先级按资产中配置的先后次序决定。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	int32 Priority = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	FWSFBehaviorFilter Enter;

	/** 留空时继续检查 Enter。可为离阵与归队配置不同阈值，避免在临界点反复切换。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	FWSFBehaviorFilter Sustain;

	/** 持续条件和能力始终有效时才保持。高优先级规则可按下项约定提前打断。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior", meta = (ClampMin = "0"))
	int32 MinimumFrames = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	bool bInterruptible = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	EWSFBehaviorMove Move = EWSFBehaviorMove::Default;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	EWSFBehaviorAttack Attack = EWSFBehaviorAttack::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	bool bFaceTarget = false;

	/** 选中威胁领袖的目标。该目标消失后必须重新决策。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	bool bPreferThreat = false;

	/** 保持的距离（厘米）。零让已绑定策略的成员按有效武器区间维距，无策略时沿用当前射程。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior", meta = (ClampMin = "0"))
	float Distance = 0.0f;

	/** 项目动作按配置顺序修订候选意图。任一动作失败时整条候选作废。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Behavior")
	TArray<FGameplayTag> CustomActions;
};

/** 战斗中相对个人槽位的活动半径，单位厘米。全零沿用既有行为，由兵种选择是否启用。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFCombatDiscipline
{
	GENERATED_BODY()

	/** 内圈内不干预自主移动，超过后逐渐削减向外速度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Discipline")
	float FreeRadius = 0.0f;

	/** 外圈限制自主追击和退避，不裁剪冲量、碰撞与军令。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Discipline")
	float Limit = 0.0f;

	/** 回到此距离才解除归队锁定。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Discipline")
	float ReleaseRadius = 0.0f;

	/** 受压比例达到此值时允许阵心后移。零关闭整体后撤。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Discipline")
	float RetreatRatio = 0.0f;

	/** 同一道军令下累计后撤距离上限，防止切换策略重置额度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Discipline")
	float RetreatDistance = 0.0f;

	bool Validate(FString& OutError) const;
};

/** 同一资产可供多个兵种共用。没有可执行的规则时只保留军令，禁止擅自发起攻击。 */
UCLASS(BlueprintType)
class WSFBATTLE_API UWSFBehaviorProfile : public UWSFTroopBehaviorAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior")
	FText DisplayName;

	/** 基础纪律也适用于未绑定策略的军团。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior")
	FWSFCombatDiscipline Discipline;

	/** 队员确认敌情的最大中心距（厘米）。零按武器组和安全距离推导。独立于阵营情报与近身反击。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Engagement", meta = (ClampMin = "0"))
	float DetectionDistance = 0.0f;

	/** 允许本队主动接战的距离。零沿用感知上限。防御和强制行军仍按原军令执行。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Engagement", meta = (ClampMin = "0"))
	float EngagementDistance = 0.0f;

	/** 接战后整队随同一目标跟进的累计上限（厘米）。零沿用当前离阵上限。短暂遮蔽、切换武器不返还距离。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Engagement", meta = (ClampMin = "0"))
	float PursuitDistance = 0.0f;

	/** 理想距离取有效武器区间的相对位置。近端用于判别过近，不强迫稳定射击中的队伍反复后撤。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Engagement", meta = (ClampMin = "0", ClampMax = "1"))
	float NearRatio = 0.6f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Engagement", meta = (ClampMin = "0", ClampMax = "1"))
	float FarRatio = 0.85f;

	/** 主攻方向预期覆盖达到此比例才组织整队驻射，局部还击不要求达到门槛。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Engagement", meta = (ClampMin = "0", ClampMax = "1"))
	float FormedFireRatio = 0.5f;

	/** 兵种绑定时须全部具备的基础能力。可选的架枪、举盾等动作按单条规则检查，运行时失去授权可降级。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior")
	FGameplayTagContainer RequiredCapabilities;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior", meta = (TitleProperty = "Name"))
	TArray<FWSFBehaviorRule> Rules;

	/** 以圆心距离判断个人退避，单位厘米。零表示不启用距离预警。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior", meta = (ClampMin = "0"))
	float AvoidDistance = 0.0f;

	/** 已退避者拉开至此距离才解除警戒，避免贴着进入边界来回掉头。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior", meta = (ClampMin = "0"))
	float SafeDistance = 0.0f;

	/** 要求操作空间的武器在敌方近战能触及时不能正常发射。仅对开启距离退避的行为生效。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior")
	bool bNeedsFiringSpace = true;

	/** 留空沿用单兵决策。多个兵种可以复用同一策略，军团之间不共享运行状态。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Behavior")
	TArray<TObjectPtr<UWSFTactic>> Tactics;

	/** 调试和执行使用同一份规则表。未激活策略时下标指向旧规则表。 */
	const TArray<FWSFBehaviorRule>& RulesFor(int32 StrategyIndex, int32 StageIndex) const;

	bool Validate(FString& OutError) const;

	/** 基础行为和各阶段使用相同的条件、动作与重名检查。 */
	static bool ValidateRules(const TArray<FWSFBehaviorRule>& Entries, FString& OutError);

	/** 使用与开局一致的能力推导，额外检查兵种自身的武器弹道和可执行规则。 */
	bool ValidateForTroop(const FWSFTroopTableRow& Row, FString& OutError) const;

	FWSFBehaviorIntent Evaluate(const FWSFBehaviorContext& Context, const FWSFCapabilitySet& Capabilities,
		FWSFBehaviorMemory& Memory) const;

	/** 生成可继续编辑的初始规则。运行时判断只读取规则，与模板类型、兵种名无关。 */
	void SetupEscort();
	void SetupRanged();
	void SetupAssault();

private:
	bool Matches(const FWSFBehaviorFilter& Filter, const FWSFBehaviorContext& Context,
		const FWSFCapabilitySet& Capabilities, bool bPreferThreat, int32& OutMatchedAny) const;
	bool TryCompose(const FWSFBehaviorRule& Rule, const FWSFBehaviorContext& Context,
		const FWSFCapabilitySet& Capabilities, FWSFBehaviorIntent& OutIntent) const;
};
