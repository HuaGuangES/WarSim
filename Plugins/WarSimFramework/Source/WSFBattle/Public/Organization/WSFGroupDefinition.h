// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Behavior/WSFBehaviorProfile.h"
#include "Behavior/WSFTactic.h"
#include "Data/WSFCapabilities.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Engine/DataAsset.h"
#include "WSFGroupDefinition.generated.h"

/**
 * @file WSFGroupDefinition.h
 * @brief 可选的战术编组。上层编制给出军团相对领袖的位置，军团内部选择阵型，行为固定来自兵种行。
 *        单位仍归原军团或武将名册所有。更换领袖不会复制单位、挪动结算编号或改变兵种。
 */

/** 局部坐标以 +X 为前方、+Y 为侧方，阵型旋转由仿真统一完成。 */
UENUM(BlueprintType)
enum class EWSFSlotLayout : uint8
{
	Ring   UMETA(DisplayName = "环阵"),
	Column UMETA(DisplayName = "纵队"),
	Wedge  UMETA(DisplayName = "楔阵"),
	Line   UMETA(DisplayName = "横阵"),
	Loose  UMETA(DisplayName = "散阵"),
	Custom UMETA(DisplayName = "自定义")
};

/** 每种授权和封禁独立计数。移除自身的一次授予，不影响兵种固有能力和其他来源。 */
UENUM(BlueprintType)
enum class EWSFCapabilityChange : uint8
{
	Grant,
	Revoke,
	Disable,
	Enable
};

/** 槽位给出期望位置和待命朝向。推挤、地表阻力以及战斗规则仍在单位运动和结算阶段生效。 */
UCLASS(BlueprintType)
class WSFBATTLE_API UWSFFormationProfile : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation")
	FText DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation")
	EWSFSlotLayout Layout = EWSFSlotLayout::Ring;

	/** 相邻成员的横向间距。环阵同时用作最小半径和最小弦长，单位厘米。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation", meta = (ClampMin = "1"))
	float Spacing = 210.0f;

	/** 纵向排距，启用体径适配的环阵用作中心留空半径，单位厘米。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation", meta = (ClampMin = "1"))
	float RowSpacing = 210.0f;

	/** 启用后自动阵型至少保留一个体径和 8 厘米余隙。自定义槽位仍严格使用作者坐标。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation")
	bool bFitUnitRadius = false;

	/** 横阵与散阵每排最多容纳的人数，末排居中。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation", meta = (ClampMin = "1"))
	int32 Columns = 3;

	/** 自定义位置按编制顺序依次分配。已在本军团中担任领袖的单位固定占据原点，不消耗此列表。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation")
	TArray<FVector2D> CustomSlots;

	/** 环阵默认沿半径向外警戒。中心领袖、其他自动阵型及取消警戒的环阵统一朝前。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation")
	bool bRingFacesOutward = true;

	/** 自定义阵型每个槽位相对前方的偏角（度），与 CustomSlots 同序。空数组表示全部朝前。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation")
	TArray<float> CustomFacingDegrees;

	/** 阵型随锚点方向转动的响应速率。过门过程中朝向变化仍然受固定步长约束。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation", meta = (ClampMin = "0.1"))
	float TurnRate = 5.0f;

	/** 允许受阻时沿成员路线收拢通行。出口按当前位置重新匹配常规阵型，自定义阵型保留指定槽号。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Formation")
	bool bCompressAtObstacles = true;

	bool Validate(FString& OutError) const;

	/** 仅在部署、换阵、领袖交接或减员时生成。输出按存活顺序排列，可用于静态预览。 */
	bool BuildSlots(int32 Count, int32 LeaderSlot, TArray<FVector2f>& OutSlots, float UnitRadius = 0.0f) const;
};

/** 一个军团占据一处上层槽位。实际领袖所在军团以领袖为原点，其他军团使用 Offset。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFGroupMember
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Group")
	int32 SquadNumber = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Group")
	FVector2D Offset = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Group")
	TObjectPtr<UWSFFormationProfile> Formation;
};

/** 剧本以摆放编号绑定军团，运行时解析为当前会话中的完整句柄。领袖来源至多指定一项。 */
UCLASS(BlueprintType)
class WSFBATTLE_API UWSFGroupDefinition : public UDataAsset
{
	GENERATED_BODY()

public:
	/** 零表示未指定普通单位。未指定任何领袖时仍可使用独立行为模式。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Group", meta = (ClampMin = "0"))
	int32 LeaderSquadNumber = 0;

	/** 原始编制顺序，从零开始。减员补位只改变槽号，不改变此编号。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Group", meta = (ClampMin = "0"))
	int32 LeaderMember = 0;

	/** 允许独立武将统领一个或多个军团，沿用其既有战斗身份。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Group")
	FWSFHeroId LeaderHero;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Group")
	TArray<FWSFGroupMember> Squads;

	/** 以成员偏离自己槽位的距离判断脱队，避免把长纵队的后排误判为掉队。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Discipline")
	float SeparationDistance = 1500.0f;

	/** 回到较小的内圈后才允许再次离阵，抑制边缘来回切换。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Discipline")
	float RegroupDistance = 700.0f;

	/** 敌人进入领袖周围此范围或正在攻击领袖时成为优先拦截候选。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Discipline")
	float GuardRadius = 850.0f;

	/** 布阵期领袖主动减速等待落后的护卫。受阻时保留军令，仍允许领袖先穿过瓶颈。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Discipline")
	bool bWaitForFollowers = true;

	bool Validate(FString& OutError) const;
};

/** 只读的本步决策快照。目标索引供叠加绘制使用，跨局操作须重新取得军团句柄。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFTacticalStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	FWSFSquadId Squad;

	/** 只标记本成员实际承担的任务。整队策略通过 GetSquadTactic 单独读取一次。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bSupporting = false;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 Member = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	EWSFLeaderState Leader = EWSFLeaderState::Unassigned;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bLeaderSelf = false;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bAlive = false;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	FVector2D Slot = FVector2D::ZeroVector;

	/** 当前槽位朝向、身体朝向及有符号角速度，单位为度和度每秒。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	float SlotFacingDegrees = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	float FacingDegrees = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	float AngularSpeedDegrees = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	FVector2D LeaderPosition = FVector2D::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 TargetUnit = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	FName Rule;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	EWSFBehaviorMove Move = EWSFBehaviorMove::Default;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	EWSFBehaviorAttack Attack = EWSFBehaviorAttack::None;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bReturning = false;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bCompressed = false;

	/** 行为资产内命中规则的下标。无有效规则时为 INDEX_NONE。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 RuleIndex = INDEX_NONE;

	/** 通过的第一个 Any 条件。未使用候选列表时为 INDEX_NONE，读取端不得重跑项目条件。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 MatchedAny = INDEX_NONE;

	/** 本次实际检查的是持续条件。持续列表为空时仍使用进入条件。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bUsedSustain = false;

	/** 最近一次规则求值的编组逻辑帧，暂停查看不会推进。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int64 DecisionFrame = 0;

	/** 当前规则开始生效的逻辑帧，重新求值后继续命中不重置。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int64 SinceFrame = 0;

	/** 规则要求面向目标。转身仍受能力和硬直约束。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bFaceTarget = false;

	/** 本次规则使用领袖威胁作为目标。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bPreferThreat = false;

	/** 决策时命中目标的距离，厘米。近战按圆盘边缘计算，无目标为负。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	float TargetDistance = -1.0f;

	/** 决策时针对该目标的有效射程，单位为厘米。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	float AttackRange = 0.0f;

	/** 本次求值时到分配槽位的距离，单位为厘米。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	float SlotDistance = 0.0f;

	/** 战斗阵心和实际生效的活动范围。外圈为零表示军令接管或未启用。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	FVector2D CombatAnchor = FVector2D::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	FWSFCombatDiscipline Discipline;

	/** 区分个人受限、归队锁定和军团整体后撤。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bLimited = false;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bRegrouping = false;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bFallingBack = false;

	/** 当前攻击冷却剩余秒数，不从动作动画推断是否已经出手。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	float AttackCooldown = 0.0f;

	/** 最近完成的逻辑步是否收到定点军令，含随领袖转移的侧翼。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bMarchOrdered = false;

	/** 当前军团是否已溃逃。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bRouting = false;

	/** 本步是否因硬直跳过移动，或本步结束时仍在硬直。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bStaggered = false;

	/** 推挤、扫掠完成后的实际位置发生了变化。被动位移也会改变此值。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bMoving = false;

	/** 经过军令、硬直和能力限制后本步采用的主动移动。停止主动移动时为 Hold。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	EWSFBehaviorMove ExecutedMove = EWSFBehaviorMove::Hold;

	/** 本步实际出手或执行的驻定防御，不沿用冷却中的上一次攻击。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	EWSFBehaviorAttack ExecutedAttack = EWSFBehaviorAttack::None;

	/** 本次近战主目标或已发射弹丸的目标。该索引在本局内有效，即使命中后目标已经死亡。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 ExecutedTarget = INDEX_NONE;

	/** 本次编组以来的普通攻击出手总数，投射物离手即计数。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 AttacksExecuted = 0;

	/** 连续要求自主接近或撤离却未产生有效位移的帧数。守位、硬直和已进入攻击范围的接近不计。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 StalledFrames = 0;

	/** 持续受到离阵纪律限制的帧数，与地形阻挡分开统计。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 LimitedFrames = 0;

	/** 上次战术采样存在可达本人的敌方近战攻击。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	bool bUnderMeleePressure = false;

	/** 显式攻击方式下标，旧表和无攻击者为 INDEX_NONE。 */
	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 AttackMode = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 SwitchRemaining = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Tactics")
	int32 PreparingFrames = 0;
};
