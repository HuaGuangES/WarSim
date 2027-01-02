// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Containers/ArrayView.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Hydrology/WSFWaterCycle.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Weather/WSFWeatherSystem.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFEnvironmentSimulator.generated.h"

/**
 * 同一场地内反复回退的只读水情。只允许从已装配环境生成，创建时校验账本并预计算活动块。
 * 不参与序列化，外部存档仍须经 RestoreWaterState 逐项校验。空对象不能用于恢复。
 */
class WSFENVIRONMENT_API FWSFWaterCheckpoint
{
public:
	const FWSFWaterState& GetState() const { return State; }

private:
	friend class FWSFEnvironmentSimulator;
	FWSFWaterState State;
	TArray<uint8> Blocks;
};

/**
 * 按子域控制天气切换、地形形变、水文与元素演算。
 * 关闭某个子域时保留已有状态。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFEnvironmentSolverToggles
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableWeather = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableTerrainDeform = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableHydrology = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableElements = true;
};

/**
 * 环境步的变化通知，供上层按需刷新表现和导航。
 * 表现改动与通行变化分开记录，避免轻微水波触发整场重算。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFEnvironmentStepResult
{
	GENERATED_BODY()

	/** 水面、冰面、焦土或地表元素的表现需要刷新。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Environment")
	bool bVisualChanged = false;

	/** 通行状态、危险区域或显著涉水代价发生变化，需要刷新导航。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Environment")
	bool bTopologyChanged = false;
};

/**
 * 统一“外合内分”自然物理与环境协调器：
 * 全面托管平行连续 SoA 图层（WaterDepthCells 水深、ElementCells 元素/冰封/篝火/水坝/浓烟、CellHazardCosts 派生寻路代价），
 * 使 WSFSpatial::FWSFBattleField25D 保持 100% 纯空间 8 字节高度场，零环境概念污染。
 */
class WSFENVIRONMENT_API FWSFEnvironmentSimulator
{
public:
	/** 环境子域运行开关。 */
	FWSFEnvironmentSolverToggles Toggles;

	/** 水文与冰面相变参数。 */
	FWSFHydrologyStepConfig HydrologyConfig;

	/** 地表元素演算参数。 */
	FWSFElementalStepParams ElementalParams;

	/** 活跃地表元素的附加寻路代价。 */
	float ActiveElementPathHazardPenalty = 10.0f;

	/** 默认判定为深水禁行的液态水深阈值（单位 cm，汇总至 CellHazardCosts 时标记为 -1.0f 禁行）。 */
	float DefaultDeepWaterThreshold = 120.0f;

	/** 默认液态浅水涉水减速附加寻路代价倍率（汇总至 CellHazardCosts）。 */
	float DefaultLiquidWadingCostScale = 1.0f;

	/** 各子域独立持有可复用的工作缓冲。 */
	FWSFTerrainDeformSolver TerrainDeformSolver;
	FWSFHydrologySolver HydrologySolver;
	FWSFWeatherSystem WeatherSystem;
	FWSFElementalSurfaceSolver ElementalSolver;

private:
	friend struct FWSFMapWaterWork;
#if WITH_DEV_AUTOMATION_TESTS
	/** 让对照用例仅放宽候选区域，不改变格内状态、求解规则或随机流。 */
	friend struct FWSFEnvironmentActivityProbe;
#endif

	/** 固定光源可独立于地形变动。版本只供照明缓存比对。 */
	uint32 LightSourceRevision = 0;

	/** 批量写入水深或元素时只标记待刷新。合并整批修改，派生代价确实变化后再使旧路线失效。 */
	bool bHazardCostsDirty = false;
	/** 与逐格通行代价同批派生。仅用于证明全场无烟，不能代替一条射线的逐格检测。 */
	bool bHasSmoke = false;
	uint64 HazardCostRevision = 0;

	/** 默认参数允许在布阵期直接调整。记录生成代价表时的参数，兼容一次性显式刷新使用的覆盖值。 */
	float CachedDeepWaterThreshold = DefaultDeepWaterThreshold;
	float CachedWadingCostScale = DefaultLiquidWadingCostScale;
	float CachedElementPenalty = ActiveElementPathHazardPenalty;

	void RecordHazardSettings()
	{
		CachedDeepWaterThreshold = DefaultDeepWaterThreshold;
		CachedWadingCostScale = DefaultLiquidWadingCostScale;
		CachedElementPenalty = ActiveElementPathHazardPenalty;
		bHazardCostsDirty = false;
	}

	/** 旧引用接口的越界写入只落到本实例的临时空格，不进入仿真图层或校验指纹。 */
	FWSFCellElementState DiscardedCell;

	/** 矩形按左闭右开裁剪。退化为线或点的轴使用所在格，兼容单格编辑。 */
	bool SetHydraulicRect(const FWSFBattleField25D& Field, FVector2f A, FVector2f B, bool bEnabled, bool bDam);

	/** SoA 单格积水/流水深度数组（单位 cm，与 FWSFBattleField25D::Cells 等长）。 */
	TArray<float> WaterDepthCells;

	/** 同质段中每一格的通量相同。保留双精度单格值，汇总时严格逐格相加。 */
	struct FWeatherFlux
	{
		double Removed, Loss, Soil, Retained, Remainder;
		int32 Count, FirstCell;
	};
	struct FWeatherLedger
	{
		TArray<FWeatherFlux> Runs;
		FWSFEnvironmentStepResult Changes;
		bool bWake = false;
		int32 Cells = 0;
	};
	/** 有界批次周转复用，既不复制环境图层，也不将整图通量常驻。 */
	TArray<FWeatherLedger> WeatherLedgers;
	TOptional<bool> WaterParallelOverride;
	FWSFWaterWorkStats WaterWorkStats;

	/** 每个天气任务独写自己负责的线性块。记录实际改变的存量，雨后跨帧同步也能跳过未变的图层。 */
	enum ELandChange : uint8
	{
		SoilChanged = 1,
		RetentionChanged = 2,
		RemainderChanged = 4,
		MudChanged = 8
	};
	TArray<uint8> LandChanges;
	/** 保留最近一次土壤或截留变化。其后只改余量或明水时，尚未显示的脏块依然有效。 */
	TArray<uint8> LastTintChanges;
	uint64 LandRevision = 0;
	void InvalidateLandChanges();

	/** 运行时明水与冰面仍以环境原图层为准，仅导出快照时填充 WaterCycle.DepthCm 和 Frozen。 */
	FWSFWaterState WaterCycle;
	/** 只统计已暴露、未冻结的泥地。河水覆盖时土壤档位保留，退水后自然恢复。 */
	TBitArray<> ExposedMud;
	int32 MuddyCells = 0;
	/** 静止只暂停明水扩散。每刻仍检查气象、边界、土层和坝体变化。 */
	bool bWaterSleeping = false;
	/** 活动行的精确快照。休眠期间两个环境只读共享，重新记录前先分离，保留裸地形校验。 */
	struct FRestingWater
	{
		TArray<FWSFBattleCell> Ground;
		TArray<FWSFCellElementState> Elements;
	};
	TSharedPtr<FRestingWater, ESPMode::ThreadSafe> Resting;
	float RestingColdness = 0.0f;
	FWSFHydrologyStepConfig RestingHydrology;
	void RunWaterStep(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& EnvState,
		double Seconds, bool bStrategic, FWSFEnvironmentStepResult& Result);
	/** 同步与分帧共用同一套操作。气象核算结束后才允许入流，出流结算后才派生通行。 */
	void BeginWaterStep(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& EnvState,
		double Seconds, bool bStrategic, FWSFEnvironmentStepResult& Result);
	void ResolveWaterSurface(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& EnvState,
		double Seconds, FWSFEnvironmentStepResult& Result);
	void ApplyWaterSupply(const FWSFBattleField25D& Field, double Seconds, double Hours,
		TConstArrayView<double> DrainByZoneM3, FWSFEnvironmentStepResult& Result, double DemandMm);
	void ApplyWaterWeather(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& EnvState,
		double Seconds, bool bStrategic, FWSFEnvironmentStepResult& Result);
	void ApplyBoundaries(const FWSFBattleField25D& Field, double Seconds, bool bOutlets, FWSFEnvironmentStepResult& Result);
	bool CheckWaterRest(const FWSFBattleField25D& Field, const FWSFEnvironmentRows& Rows, bool bSave);
	/** 只修改本格与所在活动块。返回是否需要调用方在任务汇合时唤醒明水。 */
	bool WriteCycleDepth(int32 Index, float Value, FWSFEnvironmentStepResult& Result);
	void TrackExternalWater(int32 Index, float NewValue);
	void ClearWaterCycle();
	static void BuildWaterRestoreBlocks(const FWSFWaterState& State, TArray<uint8>& Out);
	void ApplyWaterRestore(const FWSFBattleField25D& Field, const FWSFWaterState& State, TConstArrayView<uint8> Blocks);

	/** SoA 单格地表元素、冰封、浓烟、固定篝火与水工屏障状态数组。 */
	TArray<FWSFCellElementState> ElementCells;

	/** 可选的开局覆盖数据，缺省没有额外格数组，燃尽状态由元素层统一决定。 */
	TArray<FWSFCellGroundCover> GroundCover;
	uint32 GroundCoverRevision = 0;

	/** 派生单格寻路外部代价数组（喂给 FWSFNavTerrainCostProfile::ExternalCellCostPenalties：< 0 禁行，> 0 附加代价）。 */
	TArray<float> CellHazardCosts;

	/**
	 * 每 64 个连续格共用一字节。用线性格号记录，换成同格数不同宽高的场地时按新行宽重建范围。
	 * 水、冰和定时元素分别启动求解，纯坝墙只更新代价。候选区允许多算，不能漏掉刚被清空的格子。
	 * 所有标记都是计算缓存，不参与战局指纹或存档。
	 */
	static constexpr int32 ActivityBlockSize = 64;
	enum EActivity : uint8
	{
		WaterOrIce = 1,
		ElementOrTimer = 2,
		CheckHazard = 4,
		WritableElement = 8,
		CheckLight = 16,
		/** 雨停后仍可能有截留水入渗或过量土壤水深排。独立于明水，不能据此扩大漫灌范围。 */
		LandTransfer = 32
	};
	TArray<uint8> Activity;
	/** 单刻内先后复用水文与元素的逐行区间，空场地不分配。 */
	TArray<FIntPoint> ActiveSpans;

	/** 旧接口会把可写内存交给调用方，直到重新初始化都不能靠一次性脏标记推断后续写入。 */
	bool bWaterViewExposed = false;
	bool bElementViewExposed = false;
	bool bElementRefExposed = false;
	/** 光源变化需要跨过代价刷新保留到更新视野时。只在夜战并且存在候选光源时分配。 */
	bool bReviewLight = false;
	TArray<uint16> PreviousEmitters;
	static uint8 ClassifyElement(const FWSFCellElementState& Cell);
	void MarkElementDisc(const FWSFBattleField25D& Field, FVector2f Center, float Radius, bool bIceOnly = false);
	void InspectWritableCells();
	void UpdateHazardCosts(float DeepWaterThreshold, float LiquidWadingCostScale, bool bAllowDeepWater);
	void GatherActiveRows(struct FWSFEnvironmentRows& Rows, EActivity Domain, int32 Margin);

public:
	/** 实例诊断开关。空值跟随 wsf.Water.Parallel，串行和并行均在逻辑步返回前完成。 */
	void SetWaterParallelOverride(TOptional<bool> Override) { WaterParallelOverride = Override; }
	bool IsWaterParallelEnabled() const;
	const FWSFWaterWorkStats& GetWaterWorkStats() const { return WaterWorkStats; }

	/** 预分配并清零 WaterDepthCells、ElementCells、CellHazardCosts 及子求解器工作缓冲。 */
	void ReserveBuffers(int32 NumCells);

	/** 确保所有平行环境图层数组长度等于 NumCells（已有数据时保留原内容）。 */
	void EnsureSized(int32 NumCells);

	/** 在开局水区和坝墙装配后配置，雨量统计从此时起算。后续修改天气或边界不会清空库存。 */
	bool ConfigureWaterCycle(const FWSFBattleField25D& Field, const FWSFWaterCycleConfig& Config, FString& Error);
	bool SetGateOpening(int32 Id, float Opening);
	bool BreachDam(int32 Id);
	bool BreachDams(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax);
	double GetGroundwaterLevelCm(int32 Zone) const;
	const FWSFWaterSupplyState& GetWaterSupply() const { return WaterCycle.Supply; }
	const FWSFWaterSeasonState& GetWaterSeason() const { return WaterCycle.Season; }
	/** 在当前水情上开始季节积分，已有冰位按阈值初始化。不能用禁用开关丢弃已有积雪。 */
	bool EnableWaterSeason(const FWSFBattleField25D& Field, FString& Error);
	bool SetWaterWeather(const FWSFWaterWeather& Weather);
	bool SetWaterBoundaries(const FWSFBattleField25D& Field, const TArray<FWSFWaterBoundary>& Boundaries);
	const FWSFWaterCycleConfig& GetWaterCycleConfig() const { return WaterCycle.Config; }
	const FWSFWaterBudget& GetWaterBudget() const { return WaterCycle.Budget; }
	TConstArrayView<uint8> GetMudMask() const { return WaterCycle.Muddy; }
	TConstArrayView<float> GetSoilMm() const { return WaterCycle.SoilMm; }
	TConstArrayView<float> GetRetainedMm() const { return WaterCycle.RetainedMm; }
	/**
	 * 同一环境、同一配置下只允许从相邻修订增量更新。每 64 个连续格对应一个字节，
	 * 低两位分别标记土壤和截留变化。空视图、切换来源、跨修订或重建时必须全量读取。
	 * 返回视图仅在下次环境写入前有效。修订及候选范围不参与水量、存档或仿真指纹。
	 */
	static constexpr int32 WaterLandBlockSize = ActivityBlockSize;
	static constexpr uint8 WaterTintMask = SoilChanged | RetentionChanged | MudChanged;
	TConstArrayView<uint8> GetWaterLandChanges() const { return LastTintChanges; }
	uint64 GetWaterLandRevision() const { return LandRevision; }
	float GetSoilSaturation(int32 CellIndex) const;
	bool IsMuddy(int32 CellIndex) const;
	int32 GetMuddyCellCount() const { return MuddyCells; }
	bool IsWaterSleeping() const { return bWaterSleeping; }
	void WakeWaterCycle() { bWaterSleeping = false; }
	void AppendWaterCycleChecksum(FWSFChecksum& Sum) const;
	bool CaptureWaterState(FWSFWaterState& Out) const;
	bool RestoreWaterState(const FWSFBattleField25D& Field, const FWSFWaterState& State, FString& Error);
	bool CaptureWaterCheckpoint(const FWSFBattleField25D& Field, FWSFWaterCheckpoint& Out, FString& Error) const;
	bool RestoreWaterCheckpoint(const FWSFBattleField25D& Field, const FWSFWaterCheckpoint& Checkpoint, FString& Error);

	/** 依线性格号升序访问可能含有明水或冰的半开区间。仅供只读统计和显示，退干格须由调用方自行擦除。 */
	void VisitWaterCellRanges(TFunctionRef<void(int32 Begin, int32 End)> Visit) const;
	/** 已按天气和边界变化切分的战略时段。按实际秒积分一次，不套用战术时间倍率。 */
	bool AdvanceWaterPeriod(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& Environment,
		float Seconds, FString& Error);

	/** 复制已烘焙的区域覆盖，空输入清除。尺寸不匹配时不覆盖原值。 */
	bool SetGroundCover(TConstArrayView<FWSFCellGroundCover> InCover);
	TConstArrayView<FWSFCellGroundCover> GetGroundCoverCells() const { return GroundCover; }

	/** 返回当前仍然生效的覆盖，越界或已经烧成焦土时返回零值。 */
	FWSFCellGroundCover GetGroundCover(int32 CellIndex) const
	{
		return GroundCover.IsValidIndex(CellIndex) && !ElementCells[CellIndex].bScorchedInert
			? GroundCover[CellIndex] : FWSFCellGroundCover{};
	}
	uint64 GetGroundCoverRevision() const
	{
		return (uint64(GroundCoverRevision) << 32) | ElementalSolver.GetScorchRevision();
	}
	/** 与元素格当前状态分别记录。旧地图没有区域数据时不追加任何字节。 */
	void AppendGroundCoverChecksum(FWSFChecksum& Sum) const;

	/** 根据当前水深、冰封、水坝/岸壁与活跃元素刷新派生寻路代价表 CellHazardCosts。 */
	void RefreshHazardCosts(
		const FWSFBattleField25D& Field,
		float DeepWaterThreshold = -1.0f,
		float LiquidWadingCostScale = -1.0f,
		bool bAllowDeepWater = false);

	TConstArrayView<float> GetWaterDepthCells() const { return WaterDepthCells; }
	TArrayView<float> GetWaterDepthCellsMutable()
	{
		WakeWaterCycle();
		bWaterViewExposed = true;
		bHazardCostsDirty = true;
		return WaterDepthCells;
	}
	TConstArrayView<FWSFCellElementState> GetElementCells() const { return ElementCells; }

	/** 按值提交单格反应，不将内部地址交给调用方。可在一批编辑后统一刷新代价。 */
	void SetCellElement(int32 CellIndex, const FWSFCellElementState& Value);

	/** 局部写入只标记受影响的格块。调用方先按事件顺序结算影响，再统一同步导航。 */
	bool ApplySurfaceElementCircle(const FWSFBattleField25D& Field, FVector2f Center, float Radius,
		EWSFBuiltinElementType Element, int32 DurationTicks, const UWSFElementReactionMatrix* Matrix,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette, const FWSFElementalStepParams& Params,
		TArray<FWSFElementReactionEvent>* OutEvents, FGameplayTag SourceTag);

	/** 即使没有达到落水伤害深度，实际破冰的范围也要纳入本轮代价计算。 */
	bool ShatterFrozenIceCircle(const FWSFBattleField25D& Field, FVector2f Center, float Radius,
		float MinDepth, TArray<FIntPoint>& OutShatteredCells);

	/** 取出可写元素视图后，新烟幕可能尚未计入上次扫描，此时直接走精确检测。 */
	bool MayHaveSmoke() const { return bHasSmoke || bHazardCostsDirty; }

	TArrayView<FWSFCellElementState> GetElementCellsMutable()
	{
		bElementViewExposed = true;
		bHazardCostsDirty = true;
		return ElementCells;
	}

	/** 可写视图仅在本批修改中有效，刷新后继续编辑需要重新获取。 */
	bool AreHazardCostsDirty() const
	{
		return bHazardCostsDirty || CachedDeepWaterThreshold != DefaultDeepWaterThreshold
			|| CachedWadingCostScale != DefaultLiquidWadingCostScale || CachedElementPenalty != ActiveElementPathHazardPenalty;
	}

	uint64 GetHazardCostRevision() const { return HazardCostRevision; }

	TConstArrayView<float> GetCellHazardCosts() const { return CellHazardCosts; }

	FORCEINLINE float GetWaterDepth(int32 CellIndex) const
	{
		return WaterDepthCells.IsValidIndex(CellIndex) ? WaterDepthCells[CellIndex] : 0.0f;
	}

	FORCEINLINE float GetWaterDepth(const FWSFBattleField25D& Field, int32 CellX, int32 CellY) const
	{
		return Field.IsValidCell(CellX, CellY) ? GetWaterDepth(Field.GetCellIndex(CellX, CellY)) : 0.0f;
	}

	/** 格号只寻址已有图层。初始化请使用 ReserveBuffers 或带战场参数的重载，避免错误格号撑大整张图。 */
	FORCEINLINE void SetWaterDepth(int32 CellIndex, float DepthCm)
	{
		if (WaterDepthCells.IsValidIndex(CellIndex))
		{
			const float Depth = FMath::Max(0.0f, DepthCm);
			if (WaterDepthCells[CellIndex] != Depth)
			{
				if (WaterCycle.Config.bEnabled) { TrackExternalWater(CellIndex, Depth); }
				bHazardCostsDirty = true;
				Activity[CellIndex / ActivityBlockSize] |= WaterOrIce;
			}
			WaterDepthCells[CellIndex] = Depth;
		}
	}

	FORCEINLINE void SetWaterDepth(const FWSFBattleField25D& Field, int32 CellX, int32 CellY, float DepthCm)
	{
		if (Field.IsValidCell(CellX, CellY))
		{
			EnsureSized(Field.GetNumCells());
			SetWaterDepth(Field.GetCellIndex(CellX, CellY), DepthCm);
		}
	}

	FORCEINLINE bool HasWater(int32 CellIndex) const
	{
		return GetWaterDepth(CellIndex) > KINDA_SMALL_NUMBER;
	}

	/** 是否为未结冰液态水体（水深 > 0 且 bFrozenSurface == 0）。 */
	FORCEINLINE bool HasLiquidWater(int32 CellIndex) const
	{
		return HasWater(CellIndex) && (GetCellElement(CellIndex).bFrozenSurface == 0);
	}

	FORCEINLINE bool IsCellDeepLiquidWater(int32 CellIndex, float DeepWaterThresholdCm = -1.0f) const
	{
		const float Threshold = DeepWaterThresholdCm >= 0.0f ? DeepWaterThresholdCm : DefaultDeepWaterThreshold;
		return HasLiquidWater(CellIndex) && GetWaterDepth(CellIndex) >= Threshold;
	}

	FORCEINLINE const FWSFCellElementState& GetCellElement(int32 CellIndex) const
	{
		static const FWSFCellElementState DefaultEmptyState;
		return ElementCells.IsValidIndex(CellIndex) ? ElementCells[CellIndex] : DefaultEmptyState;
	}

	/** 输入来自外部时优先使用此入口，越界返回空指针，不改变任何图层的长度。 */
	FORCEINLINE FWSFCellElementState* TryGetCellElementMutable(int32 CellIndex)
	{
		if (!ElementCells.IsValidIndex(CellIndex))
		{
			return nullptr;
		}
		bElementRefExposed = true;
		Activity[CellIndex / ActivityBlockSize] |= WritableElement;
		bHazardCostsDirty = true;
		return &ElementCells[CellIndex];
	}

	/** 保留引用式编辑接口。越界结果只用于丢弃本次写入，不能跨调用保留引用。 */
	FORCEINLINE FWSFCellElementState& GetCellElementMutable(int32 CellIndex)
	{
		if (FWSFCellElementState* Cell = TryGetCellElementMutable(CellIndex))
		{
			return *Cell;
		}
		DiscardedCell = FWSFCellElementState();
		return DiscardedCell;
	}

	/** 结合高度场 BaseHeight 与环境层 WaterDepth 双线性采样总表面高程（地表 + 水柱厚度）。 */
	float SampleSurfaceHeight(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const;

	/** 批量设置或清除矩形区域内的可摧毁蓄水坝位（决堤时置 bIntact = false 触发下游洪水漫灌）。 */
	bool SetWaterDamRect(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax, bool bIntact);

	/** 批量设置或清除矩形区域内的永久水文岸壁位（防止河道蓄水向外渗漏）。 */
	bool SetHydraulicWallRect(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax, bool bWall);

	uint32 GetLightSourceRevision() const { return LightSourceRevision; }

	/** 消费光源变更并复核外部仍可写的格子。返回是否需要重铺静态光照，水位和普通烟幕不影响它。 */
	bool ReviewLightSources();

	/** 在指定格点设置或取消固定篝火/烽火台夜战光源。 */
	void SetStaticLightSource(const FWSFBattleField25D& Field, int32 CellX, int32 CellY, bool bEnabled);

	/** 即时点火和周期演算共用水文灭火线及元素配置中的蒸汽时长。 */
	FWSFElementalStepParams GetElementalStepParams() const
	{
		FWSFElementalStepParams Params = ElementalParams;
		Params.FireQuenchWaterDepth = HydrologyConfig.FireQuenchWaterDepth;
		Params.MaxFreezableDepth = HydrologyConfig.MaxFreezableDepth;
		return Params;
	}

	/** 按水文、元素、导航代价的顺序推进一刻（5Hz）。 */
	FWSFEnvironmentStepResult Step5Hz(
		const FWSFBattleField25D& Field,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
		FWSFDeterministicRng& RandomStream,
		float DownwindFireSpreadBoost = 2.5f);
};
