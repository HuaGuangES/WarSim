// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

/**
 * @file WSFChecksum.h
 * @brief 高速确定性帧状态指纹累加器（基于 64-bit FNV-1a + SplitMix64 终态雪崩）。
 *
 * 设计目的：
 * 1. 用于战报回放（Replay）逐帧或关键帧一致性核验，以及自动化回归测试抓捕非确定性分叉（Desync）；
 * 2. 对浮点数自动规范化正负零（-0.0f -> +0.0f）与异常 NaN，对 FName / FGameplayTag 严格按不区分大小写的
 *    规范字符串字符流馈入（绝不哈希引擎运行时依赖加载次序的 FNameComparisonIndex！）。
 */
class WSFCORE_API FWSFChecksum
{
public:
	/** 64 位 FNV-1a 标准初始偏移基值。 */
	static constexpr uint64 OffsetBasis = 14695981039346656037ULL;

	/** 64 位 FNV-1a 标准质数乘数。 */
	static constexpr uint64 Prime = 1099511628211ULL;

public:
	constexpr FWSFChecksum() = default;

	/** 重置累加器回到初始基态。 */
	void Reset() { HashState = OffsetBasis; }

	/** 馈入原始字节流。 */
	void AddBytes(const void* Data, SIZE_T NumBytes);

	/** 馈入布尔值（规范化为单字节 0 或 1）。 */
	void AddBool(bool bValue)
	{
		const uint8 Byte = bValue ? 1u : 0u;
		AddBytes(&Byte, sizeof(uint8));
	}

	/** 馈入基础定宽整数（按小端字节序逐字节馈入，保证跨端字节序确定性）。 */
	void AddUInt8(uint8 Value) { AddBytes(&Value, sizeof(uint8)); }
	void AddUInt16(uint16 Value);
	void AddInt32(int32 Value) { AddUInt32(static_cast<uint32>(Value)); }
	void AddUInt32(uint32 Value);
	void AddInt64(int64 Value) { AddUInt64(static_cast<uint64>(Value)); }
	void AddUInt64(uint64 Value);

	/** 馈入规范化后的 IEEE-754 单精度浮点数原始比特。 */
	void AddFloat(float Value);

	/** 馈入二维与三维单精度向量。 */
	void AddVector2f(const FVector2f& Vec);
	void AddVector3f(const FVector3f& Vec);

	/**
	 * 馈入字符串、FName 或 FGameplayTag：
	 * 注意：严禁使用 GetTypeHash(FName)，因为 FName 内部索引随资产加载顺序变化！
	 * 此处统一将其转写为不区分大小写（ASCII 小写）的字符序列再执行确定性哈希。
	 */
	void AddStringCaseInsensitive(FStringView Str);
	void AddName(FName Name);
	void AddTag(const FGameplayTag& Tag);

	/** 获取当前原始 FNV-1a 内部滚动哈希值。 */
	constexpr uint64 GetRawState() const { return HashState; }

	/** 获取经过 SplitMix64 终态雪崩混淆后的 64 位最终状态指纹。 */
	uint64 Finalize() const;

private:
	uint64 HashState = OffsetBasis;
};
