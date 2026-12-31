// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Containers/ArrayView.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Weather/WSFWeatherSystem.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFEnvironmentSimulator.generated.h"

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

	/** SoA 单格地表元素、冰封、浓烟、固定篝火与水工屏障状态数组。 */
	TArray<FWSFCellElementState> ElementCells;

	/** 可选的开局覆盖数据，缺省没有额外格数组，燃尽状态由元素层统一决定。 */
	TArray<FWSFCellGroundCover> GroundCover;
	uint32 GroundCoverRevision = 0;

	/** 派生单格寻路外部代价数组（喂给 FWSFNavTerrainCostProfile::ExternalCellCostPenalties：< 0 禁行，> 0 附加代价）。 */
	TArray<float> CellHazardCosts;

public:
	/** 预分配并清零 WaterDepthCells、ElementCells、CellHazardCosts 及子求解器工作缓冲。 */
	void ReserveBuffers(int32 NumCells);

	/** 确保所有平行环境图层数组长度等于 NumCells（已有数据时保留原内容）。 */
	void EnsureSized(int32 NumCells);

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
		bHazardCostsDirty = true;
		return WaterDepthCells;
	}
	TConstArrayView<FWSFCellElementState> GetElementCells() const { return ElementCells; }
	/** 取出可写元素视图后，新烟幕可能尚未计入上次扫描，此时直接走精确检测。 */
	bool MayHaveSmoke() const { return bHasSmoke || bHazardCostsDirty; }

	TArrayView<FWSFCellElementState> GetElementCellsMutable()
	{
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
			bHazardCostsDirty |= WaterDepthCells[CellIndex] != Depth;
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
