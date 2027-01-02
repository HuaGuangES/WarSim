// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFHydrologySolver.generated.h"

/**
 * 最近一次水循环各阶段的工作量。按实际分派的批数统计，单批可能在调用线程执行。
 * 仅读取已完成的逻辑步，调度参数和采样值均不进入快照、存档或校验指纹。
 */
struct FWSFWaterWorkStats
{
	bool bGlobalExchange = false;
	int32 WeatherCells = 0;
	int32 WeatherRuns = 0;
	int32 WeatherJobs = 0;
	int32 FloodCells = 0;
	int32 FloodBands = 0;
	int32 FloodSubSteps = 0;
	/** 本步按有效设施格边展开的临时内存。全部子步共用，漫灌结束后释放，不计入长期工作区。 */
	SIZE_T FacilityBytes = 0;
	int32 HazardBlocks = 0;
	int32 HazardJobs = 0;
	/** 空场景中元素层只有冻结位能在水文步中改变。 */
	bool bIceChanged = false;
	/** 休眠检查通过时既未重算明水，也未更新冰面。与零扩散子步仍允许冻融的情形分开。 */
	bool bSurfaceResolved = false;
};

/** 水文与冰面相变配置，按每秒 5 次环境步推进。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFHydrologyStepConfig
{
	GENERATED_BODY()

	/** 每刻的守恒扩散子步数。子步越多，单刻内水体传播越远。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0", ClampMax = "16"))
	int32 FloodSubSteps = 4;

	/** 每个子步的水面均衡系数，求解时限制在 [0, 0.40]。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0", ClampMax = "0.4"))
	float JacobiFlowRate = 0.36f;

	/** 达到该寒冷度后，无活跃热源的浅水可结冰。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FreezingColdThreshold = 0.60f;

	/** 允许结冰的水深上限（厘米），达到该深度时不再形成新冰。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0"))
	float MaxFreezableDepth = 140.0f;

	/** 自然降温、技能和反应矩阵共用开区间，水膜和深水均不生成新冰。 */
	static bool CanFreezeDepth(float Depth, float UpperLimit)
	{
		return Depth > 5.0f && Depth < UpperLimit;
	}

	/** 水深严格超过此值（厘米）时灭火并生成蒸汽，即时点火和漫灌共用。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0"))
	float FireQuenchWaterDepth = 25.0f;

	/** 破冰后上报落水风险的最小水深（厘米）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0"))
	float IceShatterMinWaterDepth = 40.0f;
};

/**
 * 水文求解器只读战场高程，水深和冰面状态分别保存在环境图层中。
 * 复用水量差分数组，固定规模下各子步不产生额外堆分配。
 */
class WSFENVIRONMENT_API FWSFHydrologySolver
{
public:
	/** 预分配水量差分缓冲，供全部水文子步复用。 */
	void ReserveBuffers(int32 NumCells);

	/** 对四邻域内连通的液态水做一次守恒扩散，统一提交水量差分。 */
	static void StepWaterFloodAutomata(
		const FWSFBattleField25D& Field,
		TArrayView<float> WaterDepthCells,
		TConstArrayView<FWSFCellElementState> ElementCells,
		TArray<float>& ScratchWaterDeltaBuffer,
		float FlowRate = 0.25f);

	/** 先漫灌再结冰或融冰。禁行线与寻路代价表共用同一水深阈值（厘米）。 */
	void StepHydrology(
		const FWSFBattleField25D& Field,
		TArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		const FWSFHydrologyStepConfig& Config,
		bool& bOutVisualChanged,
		bool& bOutTopologyChanged,
		float DeepWaterThreshold = 120.0f);

	/**
	 * 清除圆内冰面，输出达到指定水深的破冰格。
	 * 返回值表示冰面是否发生变化。浅水也能破冰，此时风险格列表可为空。
	 */
	static bool ShatterFrozenIceCircle(
		const FWSFBattleField25D& Field,
		TConstArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		FVector2f Center2D,
		float Radius,
		float MinWaterDepth,
		TArray<FIntPoint>& OutShatteredCells);

	const TArray<float>& GetScratchWaterDeltaBuffer() const { return ScratchWaterDeltaBuffer; }

private:
	friend class FWSFEnvironmentSimulator;
	friend struct FWSFMapWaterWork;
	/** 由协调器保证逐行范围已经包含本刻所有可能的流入格和冰面。 */
	void StepActiveRows(
		const struct FWSFEnvironmentRows& Rows,
		const FWSFBattleField25D& Field,
		TArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		const FWSFHydrologyStepConfig& Config,
		bool& bOutVisualChanged,
		bool& bOutTopologyChanged,
		float DeepWaterThreshold,
		bool bAllowParallel = false,
		FWSFWaterWorkStats* Stats = nullptr,
		const struct FWSFWaterWorks* Works = nullptr,
		double Seconds = 0.2,
		bool bSkipIce = false);

	/** 上次实际子步写过的线性半开区间。尺寸或行宽改变时仍按旧格号清除，避免公开视图留下旧差分。 */
	TArray<FIntPoint> LastDeltaRanges;

	/** 按格号累加流入与流出的净水量，每个子步开始前清零。 */
	TArray<float> ScratchWaterDeltaBuffer;
};
