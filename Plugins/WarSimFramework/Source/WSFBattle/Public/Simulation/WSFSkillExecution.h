// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Misc/TVariant.h"
#include "Skills/WSFSkillDataAsset.h"

// 单次施放使用的关键帧副本、同步事件与运行中游标。施放者下标仅在当前战局有效。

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
