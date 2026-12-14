// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"

/**
 * @file WSFNavCostProfile.h
 * @brief 流场寻路（FWSFFlowField25D）、微观战术 A*（FWSFTacticalPathfinder25D）与亚格几何约束场（FWSFObstacleField25D）共享的纯空间地形通行代价契约。
 *
 * 架构边界：
 * - 本结构彻底不含水文（涉水/深水/冰面）、火海、浓烟等任何环境业务概念；
 * - 静态不可通行地形（如岩壁/深渊）与地形移速差异由 PaletteTraversalCosts 唯一表达（<= 0.0f 即禁行）；
 * - 一切上层动态环境因素（深水禁行、浅水涉水减速、冰面畅通、火海绕行、泥沼减速）均由 WSFEnvironment 汇总为通用的
 *   ExternalCellCostPenalties 单格数值数组注入（< 0.0f 临时禁行，> 0.0f 附加绕行代价）。
 */
struct WSFSPATIAL_API FWSFNavTerrainCostProfile
{
	/** 不可通行格的统一哨兵代价。 */
	static constexpr float UnreachableCost = 1.0e30f;

	/**
	 * 按 FWSFBattleCell::TerrainPaletteIndex 索引的静态地形通行代价倍率表：
	 * - `<= 0.0f`：该兵种在此地形上【禁止通行】（如山体岩壁、深渊，或战车禁入密林/沼泽）；
	 * - `< 1.0f`（如 0.7f）：官道/石板路加速偏好；
	 * - `1.0f`：标准平地代价；
	 * - `> 1.0f`（如 2.2f）：崎岖山地/灌木减速绕行偏好。
	 */
	TConstArrayView<float> PaletteTraversalCosts;

	/** 当 PaletteTraversalCosts 为空或索引超出视图范围时的默认基础地形倍率（<= 0 视为禁行）。 */
	float DefaultTerrainCostMultiplier = 1.0f;

	/** 上坡攀爬附加代价缩放系数（按 Rise / Run 坡度比线性叠加）。 */
	float UphillSlopePenaltyScale = 2.0f;

	/** 下坡陡降附加代价缩放系数（默认 0.0；重型攻城车等可配置 > 0 以规避陡坡俯冲）。 */
	float DownhillSlopePenaltyScale = 0.0f;

	/**
	 * 外部动态单格附加代价表（长度 == Field.GetNumCells()，由 WSFEnvironment 或玩法层按需注入）：
	 * - `< 0.0f`：动态将该格标记为【临时不可通行】（如未结冰深水、未决堤蓄水坝、烈焰封路）；
	 * - `== 0.0f`：无额外环境惩罚（如常地或严寒冰封桥面）；
	 * - `> 0.0f`：叠加动态危险/减速绕行代价（如浅水涉水阻力、火海、泥沼）。
	 */
	TConstArrayView<float> ExternalCellCostPenalties;

	/**
	 * 统一单格通行性与行动代价倍率求值（供流场、战术 A*、几何约束三方共用，杜绝重复实现）。
	 */
	FORCEINLINE float EvaluateCellCost(
		const FWSFBattleField25D& Field,
		int32 CellIndex,
		bool& bOutPassable) const
	{
		if (!Field.Cells.IsValidIndex(CellIndex))
		{
			bOutPassable = false;
			return UnreachableCost;
		}

		const FWSFBattleCell& Cell = Field.Cells[CellIndex];
		float CostMultiplier = DefaultTerrainCostMultiplier;
		const int32 PaletteIdx = static_cast<int32>(Cell.TerrainPaletteIndex);
		if (!PaletteTraversalCosts.IsEmpty() && PaletteIdx < PaletteTraversalCosts.Num())
		{
			CostMultiplier = PaletteTraversalCosts[PaletteIdx];
		}

		if (CostMultiplier <= 0.0f)
		{
			bOutPassable = false;
			return UnreachableCost;
		}

		if (CellIndex < ExternalCellCostPenalties.Num())
		{
			const float ExtraPenalty = ExternalCellCostPenalties[CellIndex];
			if (ExtraPenalty < 0.0f)
			{
				bOutPassable = false;
				return UnreachableCost;
			}
			if (ExtraPenalty > 0.0f)
			{
				CostMultiplier += ExtraPenalty;
			}
		}

		bOutPassable = true;
		return CostMultiplier;
	}

	/** 快捷判定指定网格在当前地形配表与外部环境代价下是否允许通行。 */
	FORCEINLINE bool IsCellPassable(const FWSFBattleField25D& Field, int32 CellIndex) const
	{
		bool bPassable = false;
		EvaluateCellCost(Field, CellIndex, bPassable);
		return bPassable;
	}
};
