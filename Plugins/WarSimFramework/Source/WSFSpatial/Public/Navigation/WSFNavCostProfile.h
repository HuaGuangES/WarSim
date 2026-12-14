// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFFloatDeterminism.h"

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
	 * 可选：按 FWSFBattleCell::TerrainPaletteIndex 索引的静态地表爬坡抓地力缩放系数表（默认空 = 全部 1.0f）：
	 * - `1.0f`：标准抓地力（不改变兵种自身的最大爬坡角）；
	 * - `> 1.0f`（如 1.3f）：石阶/铺装官道，允许更陡的攀爬；
	 * - `(0.0f, 1.0f)`（如 0.6f）：湿滑泥坡/碎石滑坡/光滑冰坡，按比例折减有效可攀爬高差；
	 * - `<= 0.0f`：该地表仅允许绝对平地（高差 == 0）通行，任何坡度皆禁行。
	 */
	TConstArrayView<float> PaletteMaxClimbScales;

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

	/**
	 * 将策划直观配置的最大可攀爬坡度角（单位：度，范围 [0°, 85°]）确定性地换算为单格最大允许高差（单位 cm）。
	 * 使用纯多项式 WSFFloatMath::SinCosRad 计算 tan(θ) = sin(θ) / cos(θ)，保证跨架构 100% 比特级一致。
	 */
	static FORCEINLINE float SlopeDegreesToMaxClimbHeight(float MaxWalkableSlopeDegrees, float CellSizeCm = 100.0f)
	{
		if (MaxWalkableSlopeDegrees <= 0.0f || CellSizeCm <= 0.0f)
		{
			return 0.0f;
		}
		const float ClampedDeg = FMath::Clamp(MaxWalkableSlopeDegrees, 0.0f, 85.0f);
		const float Radians = ClampedDeg * (WSFFloatMath::Pi / 180.0f);
		float SinVal = 0.0f;
		float CosVal = 1.0f;
		WSFFloatMath::SinCosRad(Radians, SinVal, CosVal);
		return (CosVal > 1.0e-5f) ? (CellSizeCm * (SinVal / CosVal)) : (CellSizeCm * 100.0f);
	}

	/** 查询指定地形调色板对应的爬坡抓地力缩放系数（未配置时默认返回 1.0f）。 */
	FORCEINLINE float GetPaletteClimbScale(uint8 TerrainPaletteIndex) const
	{
		const int32 Idx = static_cast<int32>(TerrainPaletteIndex);
		if (!PaletteMaxClimbScales.IsEmpty() && Idx < PaletteMaxClimbScales.Num())
		{
			return FMath::Max(0.0f, PaletteMaxClimbScales[Idx]);
		}
		return 1.0f;
	}

	/**
	 * 计算跨越两格（调色板 PaletteA <-> PaletteB）时的有效最大允许高差：
	 * EffectiveMaxClimb = BaseMaxClimbHeightDelta * Min(Scale(PaletteA), Scale(PaletteB))。
	 * - 取两端 Min 保证双向通行完全对称；
	 * - 当 BaseMaxClimbHeightDelta < 0 时保持负值语义（不限连续坡度）。
	 */
	FORCEINLINE float ComputeEffectiveMaxClimb(
		float BaseMaxClimbHeightDelta,
		uint8 PaletteA,
		uint8 PaletteB) const
	{
		if (BaseMaxClimbHeightDelta < 0.0f || PaletteMaxClimbScales.IsEmpty())
		{
			return BaseMaxClimbHeightDelta;
		}
		const float MinScale = FMath::Min(GetPaletteClimbScale(PaletteA), GetPaletteClimbScale(PaletteB));
		return BaseMaxClimbHeightDelta * MinScale;
	}

	/** 统一判定相邻两格在当前兵种爬坡极限与地表缩放系数下是否满足连续坡度连通条件。 */
	FORCEINLINE bool CanTraverseSlopeBetweenCells(
		const FWSFBattleField25D& Field,
		int32 FromX,
		int32 FromY,
		int32 ToX,
		int32 ToY,
		float BaseMaxClimbHeightDelta) const
	{
		if (!Field.IsValidGrid() || !Field.IsValidCell(FromX, FromY) || !Field.IsValidCell(ToX, ToY))
		{
			return false;
		}
		const FWSFBattleCell& FromCell = Field.GetCell(FromX, FromY);
		const FWSFBattleCell& ToCell = Field.GetCell(ToX, ToY);
		const float EffectiveMaxClimb = ComputeEffectiveMaxClimb(
			BaseMaxClimbHeightDelta,
			FromCell.TerrainPaletteIndex,
			ToCell.TerrainPaletteIndex);
		return Field.CanTraverseBetweenAdjacentCells(FromX, FromY, ToX, ToY, EffectiveMaxClimb);
	}
};
