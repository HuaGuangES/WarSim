// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFEnvironmentTypes.generated.h"

/**
 * @file WSFEnvironmentTypes.h
 * @brief 供空间栅格层（WSFSpatial::FWSFBattleField25D）连续内存内嵌使用的最小 8 字节单格地表元素紧凑状态。
 *
 * 架构边界说明：
 * - 单格紧凑 POD 状态（FWSFCellElementState）保留在 WSFCore，使 WSFSpatial 无需反向依赖 WSFEnvironment 即可将
 *   栅格内存打包在单张高缓存局部性的 FWSFBattleCell 数组中；
 * - 战场全局气象、风场与昼夜视野状态（FWSFBattleEnvironmentState）已归位至 WSFEnvironment 模块（WSFBattleEnvironmentState.h）。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFCellElementState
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

	/** 浅水表面冰封标志位（1 = 已结冰，重骑兵可直接踏冰渡河，但遭受落石重击或烈火炙烤会破冰坠河）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bFrozenSurface : 1;

	/** 浓烟/水蒸气遮蔽标志位（1 = 阻断跨格直线远程索敌视野，如洪水浇灭大火产生的漫天白烟）。 */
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
