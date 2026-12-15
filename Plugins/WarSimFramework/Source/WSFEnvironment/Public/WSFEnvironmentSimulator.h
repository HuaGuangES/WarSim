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
 * Per-domain solver toggles allowing downstream games to disable hydrology, elements,
 * terrain deformation, or weather transitions cleanly at zero runtime cost.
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
 * Change flags returned by a 5Hz environment simulation step to drive terrain mesh/overlay refreshes
 * and lazy 2.5D flow-field invalidation.
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFEnvironmentStepResult
{
	GENERATED_BODY()

	/** True when water levels, ice, scorched state, or surface element visuals changed. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Environment")
	bool bVisualChanged = false;

	/** True when traversal costs, blocked flags, water passability, or hazard zones changed. */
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
	/** Runtime toggles controlling which environmental sub-domains execute. */
	FWSFEnvironmentSolverToggles Toggles;

	/** Default configuration for the 5Hz hydrology & ice phase sub-solver. */
	FWSFHydrologyStepConfig HydrologyConfig;

	/** Default configuration for the 5Hz elemental surface automata sub-solver. */
	FWSFElementalStepParams ElementalParams;

	/** Default pathing hazard penalty for cells with an active surface element (e.g. Fire / MudBog). */
	float ActiveElementPathHazardPenalty = 10.0f;

	/** 默认判定为深水禁行的液态水深阈值（单位 cm，汇总至 CellHazardCosts 时标记为 -1.0f 禁行）。 */
	float DefaultDeepWaterThreshold = 120.0f;

	/** 默认液态浅水涉水减速附加寻路代价倍率（汇总至 CellHazardCosts）。 */
	float DefaultLiquidWadingCostScale = 1.0f;

	/** Decoupled internal sub-solvers. */
	FWSFTerrainDeformSolver TerrainDeformSolver;
	FWSFHydrologySolver HydrologySolver;
	FWSFWeatherSystem WeatherSystem;
	FWSFElementalSurfaceSolver ElementalSolver;

private:
	/** SoA 单格积水/流水深度数组（单位 cm，与 FWSFBattleField25D::Cells 等长）。 */
	TArray<float> WaterDepthCells;

	/** SoA 单格地表元素、冰封、浓烟、固定篝火与水工屏障状态数组。 */
	TArray<FWSFCellElementState> ElementCells;

	/** 派生单格寻路外部代价数组（喂给 FWSFNavTerrainCostProfile::ExternalCellCostPenalties：< 0 禁行，> 0 附加代价）。 */
	TArray<float> CellHazardCosts;

public:
	/** 预分配并清零 WaterDepthCells、ElementCells、CellHazardCosts 及子求解器工作缓冲。 */
	void ReserveBuffers(int32 NumCells);

	/** 确保所有平行环境图层数组长度等于 NumCells（已有数据时保留原内容）。 */
	void EnsureSized(int32 NumCells);

	/** 根据当前水深、冰封、水坝/岸壁与活跃元素刷新派生寻路代价表 CellHazardCosts。 */
	void RefreshHazardCosts(
		const FWSFBattleField25D& Field,
		float DeepWaterThreshold = -1.0f,
		float LiquidWadingCostScale = -1.0f,
		bool bAllowDeepWater = false);

	TConstArrayView<float> GetWaterDepthCells() const { return WaterDepthCells; }
	TArrayView<float> GetWaterDepthCellsMutable() { return WaterDepthCells; }
	TConstArrayView<FWSFCellElementState> GetElementCells() const { return ElementCells; }
	TArrayView<FWSFCellElementState> GetElementCellsMutable() { return ElementCells; }
	TConstArrayView<float> GetCellHazardCosts() const { return CellHazardCosts; }

	FORCEINLINE float GetWaterDepth(int32 CellIndex) const
	{
		return WaterDepthCells.IsValidIndex(CellIndex) ? WaterDepthCells[CellIndex] : 0.0f;
	}

	FORCEINLINE float GetWaterDepth(const FWSFBattleField25D& Field, int32 CellX, int32 CellY) const
	{
		return Field.IsValidCell(CellX, CellY) ? GetWaterDepth(Field.GetCellIndex(CellX, CellY)) : 0.0f;
	}

	FORCEINLINE void SetWaterDepth(int32 CellIndex, float DepthCm)
	{
		if (CellIndex >= 0)
		{
			if (CellIndex >= WaterDepthCells.Num())
			{
				EnsureSized(CellIndex + 1);
			}
			WaterDepthCells[CellIndex] = FMath::Max(0.0f, DepthCm);
		}
	}

	FORCEINLINE void SetWaterDepth(const FWSFBattleField25D& Field, int32 CellX, int32 CellY, float DepthCm)
	{
		if (Field.IsValidCell(CellX, CellY))
		{
			EnsureSized(Field.GetNumCells());
			WaterDepthCells[Field.GetCellIndex(CellX, CellY)] = FMath::Max(0.0f, DepthCm);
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

	FORCEINLINE bool IsCellDeepLiquidWater(int32 CellIndex, float DeepWaterThresholdCm = 120.0f) const
	{
		return HasLiquidWater(CellIndex) && (GetWaterDepth(CellIndex) >= DeepWaterThresholdCm);
	}

	FORCEINLINE const FWSFCellElementState& GetCellElement(int32 CellIndex) const
	{
		static const FWSFCellElementState DefaultEmptyState;
		return ElementCells.IsValidIndex(CellIndex) ? ElementCells[CellIndex] : DefaultEmptyState;
	}

	FORCEINLINE FWSFCellElementState& GetCellElementMutable(int32 CellIndex)
	{
		if (CellIndex >= ElementCells.Num() && CellIndex >= 0)
		{
			EnsureSized(CellIndex + 1);
		}
		return ElementCells[CellIndex];
	}

	/** 结合高度场 BaseHeight 与环境层 WaterDepth 双线性采样总表面高程（地表 + 水柱厚度）。 */
	float SampleSurfaceHeight(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const;

	/** 批量设置或清除矩形区域内的可摧毁蓄水坝位（决堤时置 bIntact = false 触发下游洪水漫灌）。 */
	bool SetWaterDamRect(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax, bool bIntact);

	/** 批量设置或清除矩形区域内的永久水文岸壁位（防止河道蓄水向外渗漏）。 */
	bool SetHydraulicWallRect(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax, bool bWall);

	/** 在指定格点设置或取消固定篝火/烽火台夜战光源。 */
	void SetStaticLightSource(const FWSFBattleField25D& Field, int32 CellX, int32 CellY, bool bEnabled);

	/**
	 * Executes one deterministic 5Hz natural physics & elemental automata tick across enabled sub-solvers.
	 */
	FWSFEnvironmentStepResult Step5Hz(
		const FWSFBattleField25D& Field,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
		FWSFDeterministicRng& RandomStream,
		float DownwindFireSpreadBoost = 2.5f);
};
