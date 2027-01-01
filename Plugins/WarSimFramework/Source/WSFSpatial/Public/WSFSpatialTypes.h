// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "WSFSpatialTypes.generated.h"

/**
 * @file WSFSpatialTypes.h
 * @brief WSFSpatial 模块共享基础空间契约（正交物理碰撞通道、纯空间地形通行代价与坡度换算、移动实体三维通行体型规格）。
 *
 * 架构边界与单向依赖契约：
 * - 本文件仅依赖 WSFBattleField25D.h 与 WSFFloatDeterminism.h，由 BattleField/（WSFObstacleField25D）与
 *   Navigation/（WSFFlowField25D、WSFTacticalPathfinder25D）共同单向引用，彻底消除子目录间交叉依赖；
 * - 彻底不含水文（涉水/深水/冰面）、火海、浓烟或具体历史题材业务概念；
 * - 静态不可通行地形与移速差异由 PaletteTraversalCosts 表达，地表抓地力由可选一维 PaletteMaxClimbScales 缩放，
 *   一切上层动态环境因素由外部注入通用单格数组 ExternalCellCostPenalties（< 0 临时禁行，> 0 附加绕行代价）。
 */

/**
 * 亚格三维形状纯物理碰撞通道位掩码（题材无关，对齐 PhysX / UE Collision Channel 正交思路）：
 * - Bit 0~2 为标准物理交互通道（实体移动 / 弹道射线 / 视线探测），可任意按位或组合；
 *   例如：城墙/落石堆 = Movement | Projectile | Vision；多孔铁栅栏 = Movement；透明防箭盾 = Projectile；
 * - Bit 3~7（Custom0~Custom4）预留给具体游戏/上层模块自由语义映射（例如：轻型可碾压障碍、可破障标记、反特定兵种屏障等）。
 */
UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EWSFObstacleCollisionLayer : uint8
{
	None       = 0 UMETA(Hidden),
	/** 实体移动阻挡通道（常规地面/步行/车辆等实体运动裁剪与寻路阻挡）。 */
	Movement   = 1 << 0,
	/** 弹道射线阻挡通道（平射/抛射三维射线求交）。 */
	Projectile = 1 << 1,
	/** 视线探测阻挡通道（LOS 视觉遮蔽检测）。 */
	Vision     = 1 << 2,
	/** 题材/玩法自定义物理通道 0（由上层业务模块自由定义语义）。 */
	Custom0    = 1 << 3,
	/** 题材/玩法自定义物理通道 1（由上层业务模块自由定义语义）。 */
	Custom1    = 1 << 4,
	/** 题材/玩法自定义物理通道 2（由上层业务模块自由定义语义）。 */
	Custom2    = 1 << 5,
	/** 题材/玩法自定义物理通道 3（由上层业务模块自由定义语义）。 */
	Custom3    = 1 << 6,
	/** 题材/玩法自定义物理通道 4（由上层业务模块自由定义语义）。 */
	Custom4    = 1 << 7
};
ENUM_CLASS_FLAGS(EWSFObstacleCollisionLayer);

/** 将 EWSFObstacleCollisionLayer 枚举或其按位或组合转为 uint8 位掩码。 */
FORCEINLINE constexpr uint8 WSFToObstacleMask(EWSFObstacleCollisionLayer Layers)
{
	return static_cast<uint8>(Layers);
}

/** 默认全阻挡刚体障碍所属通道掩码（同时阻挡实体移动、弹道与视线）。 */
inline constexpr uint8 WSFDefaultFullObstacleLayers = WSFToObstacleMask(
	EWSFObstacleCollisionLayer::Movement
	| EWSFObstacleCollisionLayer::Projectile
	| EWSFObstacleCollisionLayer::Vision);

/**
 * 流场寻路（FWSFFlowField25D）、微观战术 A*（FWSFTacticalPathfinder25D）与亚格几何约束场（FWSFObstacleField25D）
 * 共享的纯空间地形通行代价、地表抓地力与坡度换算契约。
 */
struct WSFSPATIAL_API FWSFNavTerrainCostProfile
{
	/** 不可通行格的统一哨兵代价。 */
	static constexpr float UnreachableCost = 1.0e30f;

	/**
	 * 按 FWSFBattleField25D::SurfaceKey 索引的静态地形通行代价倍率表，只有主地表表项时按主编号回退：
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
	 * 可选：按 FWSFBattleField25D::SurfaceKey 索引的静态地表爬坡抓地力缩放系数表（默认空 = 全部 1.0f）：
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
	 * 不可变视图可携带抓地力表指纹，避免净空查询重复扫描所有混合项。
	 * 更换表或改写内容后必须重新取视图。临时调用者保留 0，查询时按实际内容计算。
	 */
	uint64 PaletteClimbHash = 0;

	static uint64 ComputeClimbHash(TConstArrayView<float> Scales)
	{
		if (Scales.IsEmpty()) { return 0; }
		FWSFChecksum Hash;
		for (float Scale : Scales) { Hash.AddFloat(Scale); }
		return Hash.Finalize();
	}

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

		float CostMultiplier = DefaultTerrainCostMultiplier;
		const int32 PaletteIdx = Field.SurfaceKeyForTable(CellIndex, PaletteTraversalCosts.Num());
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
	FORCEINLINE float GetPaletteClimbScale(uint16 TerrainPaletteIndex) const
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
		uint16 PaletteA,
		uint16 PaletteB) const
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
		const float EffectiveMaxClimb = ComputeEffectiveMaxClimb(BaseMaxClimbHeightDelta,
			Field.SurfaceKeyForTable(Field.GetCellIndex(FromX, FromY), PaletteMaxClimbScales.Num()),
			Field.SurfaceKeyForTable(Field.GetCellIndex(ToX, ToY), PaletteMaxClimbScales.Num()));
		return Field.CanTraverseBetweenAdjacentCells(FromX, FromY, ToX, ToY, EffectiveMaxClimb);
	}
};

/**
 * 移动实体的三维物理碰撞与通行能力规格（供障碍约束场、流场与战术 A* 共同消费的纯空间值对象）。
 */
struct WSFSPATIAL_API FWSFMovementBodySpec
{
	/** 单位在水平 XY 平面上的圆形碰撞净空半径（单位 cm，0 表示点查询）。 */
	float Radius = 35.0f;

	/** 单位顶部相对于脚下地表的身高（单位 cm，<= 0 表示无限高，与任意高度障碍相交）。 */
	float BodyHeight = 180.0f;

	/** 单位底部相对于脚下地表的离地净空（单位 cm，默认 0）。 */
	float BottomClearance = 0.0f;

	/** 判定为硬阻挡的 EWSFObstacleCollisionLayer 位掩码（默认 Movement）。 */
	uint8 BlockingLayerMask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement);

	/** 相邻格步进允许的最大地表高程阶跃差（单位 cm，< 0 表示不限制连续坡度高差）。 */
	float MaxClimbHeightDelta = 150.0f;

	/**
	 * 可选绑定的地形通行代价契约：
	 * 若非空，几何约束与寻路将同步校验单位圆盘/扫掠走廊是否踏入静态/动态禁行格，
	 * 并结合 PaletteMaxClimbScales 按地表抓地力动态缩放有效可攀爬高差。
	 */
	const FWSFNavTerrainCostProfile* TerrainCostProfile = nullptr;

	/** 按策划直观坡度角（度）设置 MaxClimbHeightDelta（使用确定性纯多项式 tan 换算）。 */
	FORCEINLINE void SetMaxWalkableSlopeDegrees(float MaxWalkableSlopeDegrees, float CellSizeCm = 100.0f)
	{
		MaxClimbHeightDelta = FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(MaxWalkableSlopeDegrees, CellSizeCm);
	}
};
