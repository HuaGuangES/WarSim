// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Determinism/WSFChecksum.h"
#include "WSFEnvironmentTypes.generated.h"

/**
 * @file WSFEnvironmentTypes.h
 * @brief 战场环境物理层（WSFEnvironment）专属的单格地表元素紧凑状态结构（SoA 并行图层元素）。
 *
 * 架构说明：
 * 本结构体已从 WSFCore / WSFSpatial::FWSFBattleCell 中彻底解耦剥离至 WSFEnvironment 模块，
 * 由 FWSFEnvironmentSimulator 以与地形网格（GridWidth * GridHeight）等大的平行连续数组 TArray<FWSFCellElementState> 托管：
 * 1. WSFCore 与 WSFSpatial 保持 100% 纯空间几何与通用核心算法，零环境元素耦合；
 * 2. 5Hz 元素反应元胞自动机扫描时，CPU 缓存行内全为高密度的 8 字节元素状态，无需跨过地形高程浮点字段，缓存局部性更优；
 * 3. 若衍生 SLG 项目关闭元素系统，空间底图无需承担任何多余字节开销。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFCellElementState
{
	GENERATED_BODY()

	/** 当前单格附着的地表元素调色板索引（0 = 无活跃元素 / 常态地表）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 ElementIndex = 0;

	/** 归一化元素强度 [0..255]（控制火焰持续灼烧伤害、士气惩罚或顺风热传导速率）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 Intensity = 0;

	/**
	 * 剩余燃料/持续时间（纯整数 5Hz 环境步 Tick 数；255 Ticks 约等于 51 秒）。
	 * 注意：UE 5.9 UHT 规范要求 uint16 属性不得标记 BlueprintReadWrite / BlueprintReadOnly。
	 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Environment")
	uint16 RemainingTicks = 0;

	/** 反应冷却保护帧数（防止水火泥冰在同一格内发生无限高频乒乓链式反应）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 ReactionCooldownTicks = 0;

	/**
	 * “演义写实克制”焦土惰性标志位：
	 * 一旦草木或火油燃尽，该格即退化为焦土（bScorchedInert = 1），在本场 90 秒单局剩余时间内不再无休止复燃。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bScorchedInert : 1;

	/** 浅水表面冰封标志位（1 = 已结冰，同步映射至空间格 SolidSurfaceBridge 位使骑兵可踏冰渡河，遇落石或烈火破冰坠河）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bFrozenSurface : 1;

	/** 浓烟/水蒸气遮蔽标志位（1 = 阻断跨格直线远程索敌视野，同步映射至空间格 VisionObscured 位）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bObscuredBySmoke : 1;

	/** 自发光标志位（1 = 在子夜夜战中作为动态光源照亮周边视野，例如烈火发光，而泥沼/浓烟不发光）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bEmitsLight : 1;

	FWSFCellElementState()
		: bScorchedInert(0)
		, bFrozenSurface(0)
		, bObscuredBySmoke(0)
		, bEmitsLight(0)
	{
	}

	/** 当前格是否存在尚未燃尽/消散的活跃地表元素。 */
	bool HasActiveElement() const { return ElementIndex != 0 && RemainingTicks > 0; }

	/** 清除活跃地表元素（保留焦土记忆位 bScorchedInert 与冰面位 bFrozenSurface 等持久物理痕迹）。 */
	void ClearActiveElement()
	{
		ElementIndex = 0;
		Intensity = 0;
		RemainingTicks = 0;
		bEmitsLight = 0;
	}

	/** 将单格元素物理状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const
	{
		Checksum.AddUInt8(ElementIndex);
		Checksum.AddUInt8(Intensity);
		Checksum.AddUInt16(RemainingTicks);
		Checksum.AddUInt8(ReactionCooldownTicks);
		const uint8 PackedBits =
			static_cast<uint8>((bScorchedInert ? 1u : 0u)
			| ((bFrozenSurface ? 1u : 0u) << 1u)
			| ((bObscuredBySmoke ? 1u : 0u) << 2u)
			| ((bEmitsLight ? 1u : 0u) << 3u));
		Checksum.AddUInt8(PackedBits);
	}
};

namespace WSFEnvironmentSpatialSync
{
	/** 将单格环境元素状态中的固态冰封承载面与浓烟视线遮挡同步映射至纯空间栅格单元标志位。 */
	FORCEINLINE void SyncElementToBattleCellFlags(FWSFBattleCell& Cell, const FWSFCellElementState& Elem)
	{
		constexpr uint8 ClearMask = static_cast<uint8>(~(static_cast<uint8>(EWSFCellObstacleFlags::SolidSurfaceBridge)
			| static_cast<uint8>(EWSFCellObstacleFlags::VisionObscured)));

		uint8 SetFlags = 0u;
		if (Elem.bFrozenSurface != 0)
		{
			SetFlags |= static_cast<uint8>(EWSFCellObstacleFlags::SolidSurfaceBridge);
		}
		if (Elem.bObscuredBySmoke != 0)
		{
			SetFlags |= static_cast<uint8>(EWSFCellObstacleFlags::VisionObscured);
		}

		Cell.ObstacleFlags = static_cast<uint8>((Cell.ObstacleFlags & ClearMask) | SetFlags);
	}
}
