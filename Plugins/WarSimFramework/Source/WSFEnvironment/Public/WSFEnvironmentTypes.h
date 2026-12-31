// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFEnvironmentTypes.generated.h"

/** 可选的环境区域掩护。只在场地提供时分配，覆盖和散射概率各按 0～255 存储。 */
struct WSFENVIRONMENT_API FWSFCellGroundCover
{
	uint8 Coverage = 0;
	uint8 Evasion = 0;
	uint16 FuelTicks = 0;
};

/**
 * @file WSFEnvironmentTypes.h
 * @brief 战场环境物理层（WSFEnvironment）专属的单格地表元素、水工屏障与夜战光源紧凑状态结构（8 字节 SoA 并行图层元素）。
 *
 * 架构说明：
 * 本结构体与 WaterDepthCells 均托管于 WSFEnvironment 模块，彻底剥离出 WSFSpatial::FWSFBattleField25D：
 * 1. WSFSpatial 保持 100% 纯空间几何与通用导航算法，零水文、零元素、零光源、零浓烟污染；
 * 2. 5Hz 水文与元素元胞自动机扫描时，CPU 缓存行内全为高密度紧凑状态，零冗余同步胶水。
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

	/** “演义写实克制”焦土惰性标志位：燃尽后退化为焦土，本局剩余时间不再无休止复燃。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bScorchedInert : 1;

	/** 浅水表面冰封标志位（1 = 已结冰，骑兵可踏冰渡河，遇落石或烈火破冰坠河）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bFrozenSurface : 1;

	/** 浓烟/水蒸气视线遮蔽标志位（1 = 阻断跨格直线远程索敌视野）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bObscuredBySmoke : 1;

	/** 活跃元素自发光标志位（1 = 在子夜夜战中作为动态光源照亮周边视野，例如烈火）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bEmitsLight : 1;

	/** 固定环境光源标志位（1 = 战场固定篝火/烽火台，归由 WSFEnvironment 照明场采集）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bStaticLightSource : 1;

	/** 可摧毁蓄水水坝标志位（1 = 拦截上游蓄水，决堤清除后触发下游洪水漫灌）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bWaterDamBarrier : 1;

	/** 永久水文岸壁拦截位（1 = 河道堤岸/山体岩壁，防止水体向外渗漏且标记为不可通行边界）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	uint8 bHydraulicWall : 1;

	/** 仅在矩阵明确禁止燃尽焦土时置位。默认零值保留自然火焰的燃尽规则。 */
	UPROPERTY(SaveGame)
	uint8 bSuppressScorch : 1;

	/** 仅产生烟幕的反应独立计时，保留原有地表元素及其剩余寿命。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Environment")
	uint16 SmokeOverlayTicks = 0;

	/** 未填写规则时长时沿用施加者的持续时间，重复施加时不缩短已有烟幕。 */
	void ApplySmokeOverlay(int32 RuleTicks, int32 FallbackTicks)
	{
		const int32 Ticks = RuleTicks > 0 ? RuleTicks : (FallbackTicks > 0 ? FallbackTicks : 50);
		SmokeOverlayTicks = FMath::Max(SmokeOverlayTicks, static_cast<uint16>(FMath::Clamp(Ticks, 1, 65535)));
	}

	FORCEINLINE bool IsSmokeObscured() const
	{
		return bObscuredBySmoke || SmokeOverlayTicks > 0;
	}

	FWSFCellElementState()
		: bScorchedInert(0)
		, bFrozenSurface(0)
		, bObscuredBySmoke(0)
		, bEmitsLight(0)
		, bStaticLightSource(0)
		, bWaterDamBarrier(0)
		, bHydraulicWall(0)
		, bSuppressScorch(0)
	{
	}

	/** 当前格是否存在尚未燃尽/消散的活跃地表元素。 */
	FORCEINLINE bool HasActiveElement() const { return ElementIndex != 0 && RemainingTicks > 0; }

	/** 当前格在子夜照明场中是否发出火光（固定篝火或燃烧中的烈火）。 */
	FORCEINLINE bool IsLuminous() const
	{
		return (bStaticLightSource != 0) || (HasActiveElement() && bEmitsLight != 0);
	}

	/** 当前格是否在水文模拟中阻断液态水流（冰面、水坝或岸壁）。 */
	FORCEINLINE bool BlocksLiquidFlow() const
	{
		return (bFrozenSurface != 0) || (bWaterDamBarrier != 0) || (bHydraulicWall != 0);
	}

	/** 当前格是否受水工结构硬阻挡（水坝或岸壁）。 */
	FORCEINLINE bool HasHydraulicStructure() const
	{
		return (bWaterDamBarrier != 0) || (bHydraulicWall != 0);
	}

	/** 清除活跃地表元素（保留焦土记忆位、冰面位、固定篝火与水工结构等持久物理状态）。 */
	void ClearActiveElement()
	{
		ElementIndex = 0;
		bObscuredBySmoke = 0;
		bSuppressScorch = 0;
		Intensity = 0;
		RemainingTicks = 0;
		bEmitsLight = 0;
	}

	/** 将单格环境物理状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const
	{
		Checksum.AddUInt8(ElementIndex);
		Checksum.AddUInt8(Intensity);
		Checksum.AddUInt16(RemainingTicks);
		Checksum.AddUInt16(SmokeOverlayTicks);
		Checksum.AddUInt8(ReactionCooldownTicks);
		const uint8 PackedBits =
			static_cast<uint8>((bScorchedInert ? 1u : 0u)
			| ((bFrozenSurface ? 1u : 0u) << 1u)
			| ((bObscuredBySmoke ? 1u : 0u) << 2u)
			| ((bEmitsLight ? 1u : 0u) << 3u)
			| ((bStaticLightSource ? 1u : 0u) << 4u)
			| ((bWaterDamBarrier ? 1u : 0u) << 5u)
			| ((bHydraulicWall ? 1u : 0u) << 6u)
			| ((bSuppressScorch ? 1u : 0u) << 7u));
		Checksum.AddUInt8(PackedBits);
	}
};
