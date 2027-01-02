// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Hydrology/WSFMapWaterWork.h"
#include "Tasks/Task.h"

class UWSFTerrainSurfaceComponent;
struct FWSFTerrainSoilWork;

/**
 * 空场景 5 Hz 时钟的预计算。只在下一个逻辑时刻提交，在途任务只读发布态和不可变地床。
 * 所属会话保证本对象先于发布态析构。阶段任务不捕获世界、Actor 或任何配置资产。
 */
class FWSFMapWaterPipeline
{
public:
	~FWSFMapWaterPipeline();
	/** 编译完成的私有地床按共享对象身份识别版本。裸数组调用者始终保留独立副本和逐字节核对。 */
	using FGroundVersion = TSharedPtr<const FWSFBattleField25D, ESPMode::ThreadSafe>;
	void Prime(FWSFEnvironmentSimulator& Source, const FWSFBattleField25D& Grid,
		const FWSFBattleEnvironmentState& Climate, double Elapsed, const FGroundVersion& Version = {},
		UWSFTerrainSurfaceComponent* Surface = nullptr);
	bool Commit(FWSFEnvironmentSimulator& Published, const FWSFBattleField25D& Grid,
		float Wetness, FWSFEnvironmentStepResult& Changes);
	/** 显式改写、切换时钟或取消时停止使用这次预测。外借可写指针后一直同步运行。 */
	void Cancel(bool bMutableEscape = false);
	/** 长期停用时归还全部独占资源。短暂停顿或换指令仍可复用原分配。 */
	void Release();
	bool HasStorage() const { return Work.IsValid(); }
	void ChangeForcing();
	bool IsPending() const { return bStarted; }
	bool IsEscaped() const { return bEscaped; }

private:
	using EStage = FWSFMapWaterWork::EStage;
	void AdvanceTo(const FWSFEnvironmentSimulator& Source, EStage End);
	bool Matches(const FWSFBattleField25D& Grid) const;

	TUniquePtr<FWSFMapWaterWork> Work;
	FGroundVersion Ground;
	TSharedPtr<FWSFTerrainSoilWork, ESPMode::ThreadSafe> SoilWork;
	FWSFBattleEnvironmentState Climate;
	UE::Tasks::FTask Task;
	double Milliseconds[4] = {};
	double ScheduleMs = 0.;
	double SoilMs = 0.;
	int32 Batches = 0;
	bool bStarted = false;
	bool bEscaped = false;
	bool bSharedGround = false;
};
