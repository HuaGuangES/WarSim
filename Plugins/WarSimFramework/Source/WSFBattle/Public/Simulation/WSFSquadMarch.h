// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Navigation/WSFFlowField25D.h"

/**
 * @file WSFSquadMarch.h
 * @brief 整队定点行军的过程快照。外部只指定军团及目标锚点，路线和运动状态由战局维护。
 *        常规场景通过战局提交和查询。独立批次只允许在创建它的战局与部署版本内使用。
 */

/** 位置和速度取自本步推挤、裁剪后的战局快照。朝向使用角度，水平速度单位为厘米每秒。 */
struct FWSFMarchMember
{
	int32 UnitIndex = INDEX_NONE;
	FVector2f Position = FVector2f::ZeroVector;
	FVector2f Offset = FVector2f::ZeroVector;
	FWSFTacticalRoute25D Route;
	int32 Next = 0;
	float Facing = 0;
	float ActualSpeed = 0;
	bool bPushed = false;
	bool bMoving = false;

	bool IsArrived() const { return Route.IsSuccess() && Next == Route.Waypoints.Num(); }

	/** 静态路线无效或接触后持续一秒没有进展。动态受阻时仍保留原路线，通行后自动恢复。 */
	bool IsBlocked() const { return !Route.IsSuccess() || StalledTicks >= BlockedThreshold; }

private:
	friend class FWSFBattleSimulation;
	static constexpr int32 BlockedThreshold = 30;
	int32 StalledTicks = 0;
	FVector2f YieldOffset = FVector2f::ZeroVector;
};

/** 指令持有自己的集结点流场和槽位路径，正常推进时复用缓存，不跨帧持有通行组视图。 */
class WSFBATTLE_API FWSFSquadMarch
{
public:
	const TArray<FWSFMarchMember>& GetMembers() const { return Members; }
	const FWSFFlowField25D& GetFlow() const { return Directions; }
	FVector2f GetGoal() const { return Goal; }
	/** 终点阵型的世界偏航角（弧度）。仅描述槽位投影，不随单兵转身、让行或受击改变。 */
	float GetArrivalHeading() const { return ArrivalHeading; }
	bool IsCompact() const { return SlotScale < 1.0f; }

private:
	friend class FWSFBattleSimulation;
	FWSFSquadId SquadId;
	FVector2f Goal = FVector2f::ZeroVector;
	float ArrivalHeading = 0.0f;
	/** 联合指令的终点占地已经整组验证。单队改道不能自行旋转到其他军团的集结区域。 */
	bool bJoint = false;
	/** 显式朝向随军令保存。绕路或增减成员时仍按指定方向验证终点。 */
	bool bFixedFacing = false;
	/** 无领袖时没有编组转向过程，首次推进改向军令时按实际位置匹配一次终点槽位。 */
	bool bMatchArrival = false;
	/** 只收紧本次行军的终点。抵达后恢复原编队，不能污染兵种或阵型配置。 */
	float SlotScale = 1.0f;
	/** 受阻期间按成员路线通行。队尾脱离瓶颈后只重排一次，换令或重建路线时重新判断。 */
	bool bPassing = false;
	/** 仅在战中按固定步记录。进度以离终点最远者的历次最小误差衡量，挤压产生的往复位移不算前进。 */
	float BestRemaining = MAX_flt;
	int32 StaleFrames = 0;
	/** 连续确认的主敌与步数。非负值指军团，-2 起的负值指独立武将。目标不再满足条件时清空。 */
	int32 ApproachEnemy = INDEX_NONE;
	int32 ApproachFrames = 0;
	/** 只在允许就近集结且从射程外推进时启用。接敌后再次下令可强制通过火线。 */
	bool bStopOnContact = false;
	bool bReleaseToCombat = false;
	/** 代价变化后的战中分批重规划。成员按有序名册轮转，绝不依赖线程完成时间。 */
	int32 PendingSlices = 0;
	int32 NextSlice = 0;
	FWSFFlowField25D Directions;
	FWSFTacticalPathfinder25D Pathfinder;
	TArray<FWSFMarchMember> Members;
	/** 会话标识只用于身份校验，旧战局释放后也不能复用其军令。 */
	struct FSession {};
	TSharedPtr<FSession> Session;

	/** 同一军团换阵或重新部署会使旧槽位失效。地形、障碍及环境变化只需更新路线。 */
	uint64 DeploymentRevision = 0;
	uint64 GeometryRevision = 0;
	uint64 HazardCostRevision = 0;
	uint64 PaletteRevision = 0;
};
