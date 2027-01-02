// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "WSFEnvironmentSimulator.h"

/**
 * 空场景的一步暂存区。调用方独占发布态的写权限，重配、切图或切换控制权前须等当前阶段退出。
 * 仅在不可变地床、无元素反应、无外借可写视图的水循环上使用。战局与战略时钟仍走同步入口。
 * 工作只持有纯数值，阶段之间不持有地图、材质、Actor 或发布态引用。
 */
struct WSFENVIRONMENT_API FWSFMapWaterWork
{
	enum class EStage : uint8 { Mirror, Weather, Surface, Costs, Ready };
	static bool Supports(const FWSFEnvironmentSimulator& Published);
	EStage GetStage() const { return Stage; }

	/** 启动任务前由发布线程移交通量账本的空容量。外部可读取的水深、差分和收支不变。 */
	void AcquireScratch(FWSFEnvironmentSimulator& Published);
	/** 代价阶段完成后供表现层读取尚未发布的存量。取消或提交后不可再保留任何视图。 */
	const FWSFEnvironmentSimulator& GetPendingEnvironment() const
	{
		check(Stage == EStage::Ready);
		return Pending;
	}

	/** 每次完成一个有序阶段。首步或撤销后完整同步，其余步只补齐上次可变的图层和格段。 */
	void Advance(const FWSFEnvironmentSimulator& Published, const FWSFBattleField25D& Field,
		const FWSFBattleEnvironmentState& Climate);
	/** 发布只交换两份环境的所有权，旧发布态成为下一步的工作区。 */
	FWSFEnvironmentStepResult Publish(FWSFEnvironmentSimulator& Published);
	/** 丢弃未发布的工作。下一步不能再假定两份数据恰好只相差一个逻辑步。 */
	void Invalidate();
	uint64 GetMirroredBytes() const { return MirroredBytes; }
	/** 最近气象阶段使用的通量账本容量。发布后回到权威环境，不能重复计为工作区增量。 */
	uint64 GetLedgerBytes() const { return LedgerBytes; }
	/** 暂存求解器的差分与上次写入区间。公开差分保留在发布态，不能跨线程借写。 */
	uint64 GetSolverBytes() const;
	/** 工作区实际持有的数组容量，含求解器。不计共享地床、共用休眠快照、对象头及任务调度器。 */
	uint64 GetBufferBytes() const;

private:
	void Mirror(const FWSFEnvironmentSimulator& Published);
	uint64 MeasureArrays(bool bCapacity) const;
	FWSFEnvironmentSimulator Pending;
	/** 上一次代价刷新前的候选标记。刷新会清掉退干河床和退出泥泞的块，不能只看结果。 */
	TArray<uint8> PreviousCostBlocks;
	FWSFEnvironmentStepResult Changes;
	uint64 MirroredBytes = 0;
	uint64 LedgerBytes = 0;
	EStage Stage = EStage::Mirror;
	bool bAdjacent = false;
};
