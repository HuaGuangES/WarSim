// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFDeterministicRng.generated.h"

/**
 * @file WSFDeterministicRng.h
 * @brief 纯整数位运算内核的跨编译器确定性随机数流（基于 PCG32 + SplitMix64）。
 *
 * 设计目的：
 * 1. 取代引擎内置且依赖具体浮点转换细节的 FRandomStream / 全局 FMath::Rand()；
 * 2. 支持由单一开局主种子（MasterSeed）通过 SplitMix64 派生出多条互不干扰的子通道随机流
 *    （如：战斗伤害判定流、环境风火物理流、AI 战术决策流、以及完全隔离的纯客户端表现特效流）；
 * 3. 状态仅占 16 字节（State + StreamInc），支持 UPROPERTY 存档序列化与战报录像（Replay）快照恢复。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFDeterministicRng
{
	GENERATED_BODY()

public:
	/** PCG32 内部 64 位线性同余状态字。 */
	UPROPERTY(SaveGame)
	uint64 State = 0x853C49E6748FEA9BULL;

	/** PCG32 流选择增量（最低位恒为奇数 1，保证满周期 2^64 且不同流序列正交独立）。 */
	UPROPERTY(SaveGame)
	uint64 StreamInc = 0xDA3E39CB94B95BDBULL;

public:
	/** 默认构造：使用固定标准初始状态，确保未显式播种时亦 100% 确定。 */
	constexpr FWSFDeterministicRng() = default;

	/**
	 * 使用指定种子与可选流通道号构造确定性随机流。
	 * @param InSeed       主种子（例如战局种子或关卡种子）
	 * @param InStreamId   流通道编号（不同子系统传入不同编号即可获得完全正交的随机序列）
	 */
	explicit FWSFDeterministicRng(uint64 InSeed, uint64 InStreamId = 1ULL)
	{
		Initialize(InSeed, InStreamId);
	}

	/**
	 * 重新播种初始化随机流（内部经由 SplitMix64 充分雪崩扩散，即使传入 0、1、2 等相邻小整数种子亦具备极佳初始散列度）。
	 * @param InSeed       主种子
	 * @param InStreamId   流通道编号
	 */
	void Initialize(uint64 InSeed, uint64 InStreamId = 1ULL);

	/**
	 * 从当前随机流派生出一条全新的独立子随机流（推进自身一次状态并混入通道盐值）。
	 * 适用于为主帅技能、独立子求解器或分帧任务创建隔离的随机源。
	 * @param ChannelSalt  子通道标识盐值
	 */
	FWSFDeterministicRng ForkStream(uint64 ChannelSalt) const;

	/** 生成均匀分布的 32 位无符号随机整数 [0, 2^32 - 1]（核心 PCG-XSH-RR 步进原语）。 */
	uint32 NextUInt32();

	/** 生成均匀分布的 64 位无符号随机整数 [0, 2^64 - 1]。 */
	uint64 NextUInt64();

	/**
	 * 生成闭区间 [MinInclusive, MaxInclusive] 内无取模偏差（Unbiased）的 32 位有符号整数。
	 * 若 MinInclusive > MaxInclusive，内部自动交换上下界。
	 */
	int32 RandRangeInt32(int32 MinInclusive, int32 MaxInclusive);

	/**
	 * 纯整数千分比概率检定（避免任何浮点概率比较）：
	 * @param PermilleChance 千分比阈值 [0..1000]；<=0 必败，>=1000 必中。
	 */
	bool RollPermille(int32 PermilleChance);

	/**
	 * 生成左闭右开区间 [0.0f, 1.0f) 内均匀分布的 IEEE-754 单精度浮点数。
	 * 采用高 24 位随机整数乘精确 2^-24（1.0f / 16777216.0f），在所有 IEEE-754 平台上比特级完全一致。
	 */
	float NextFloat01();

	/** 生成区间 [MinValue, MaxValue] 内均匀分布的确定性单精度浮点数。 */
	float RandRangeFloat(float MinValue, float MaxValue);

	/**
	 * 生成二维平面上的确定性单位方向向量（采用单位圆内拒绝采样归一化，彻底规避不同标准库 sin/cos 超越函数尾数差异！）。
	 */
	FVector2f NextUnitVector2f();

	/** 对给定整数或句柄数组的下标顺序执行确定性 Fisher-Yates 洗牌。 */
	template <typename TElement, typename TAllocator>
	void ShuffleArray(TArray<TElement, TAllocator>& InOutArray)
	{
		const int32 Count = InOutArray.Num();
		for (int32 Index = Count - 1; Index > 0; --Index)
		{
			const int32 SwapIdx = RandRangeInt32(0, Index);
			if (SwapIdx != Index)
			{
				InOutArray.SwapMemory(Index, SwapIdx);
			}
		}
	}

	/** 工具函数：SplitMix64 单步无状态 64 位整数雪崩哈希。 */
	static uint64 SplitMix64(uint64 Value);
};
