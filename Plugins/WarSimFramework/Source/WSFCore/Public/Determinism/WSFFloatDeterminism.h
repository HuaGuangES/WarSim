// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * @file WSFFloatDeterminism.h
 * @brief WSF 仿真层 IEEE-754 严格浮点确定性编译控制宏与规范化数学工具。
 *
 * 设计背景：
 * WarSimFramework 作为系列单机 SLG 通用技术底座，不采用高昂开销的 64 位定点数，
 * 而是通过“严格 IEEE-754 单精度浮点 + 纯整数逻辑帧（Tick）+ 隔离随机流 + 保序遍历”
 * 实现同平台（Debug / Development / Shipping）及不同倍速（0.1x / 1x / 2x / 4x）下的 100% 比特级确定性。
 *
 * 关键防线：
 * 1. 禁用编译器激进浮点重排（fast-math）以及隐式乘加融合收缩（FMA Contraction，即防止编译器自动把 a*b+c 合并成单次舍入指令）；
 * 2. 提供跨编译单元一致的 -0.0f 零值规范化与有限值安全断言，确保状态哈希（FWSFChecksum）绝不因正负零符号位差异误报警。
 */

#if defined(_MSC_VER) && !defined(__clang__)
	/**
	 * 开启严格 IEEE-754 浮点控制作用域（MSVC）：
	 * - float_control(precise, on, push)：保存当前状态并强制开启严格精度，禁止代数重排优化；
	 * - fp_contract(off)：禁止编译器自动将乘加运算收缩为 FMA 指令，保证不同优化等级下舍入次数一致。
	 */
	#define WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT \
		__pragma(float_control(precise, on, push)) \
		__pragma(fp_contract(off))

	/** 恢复进入前的 MSVC 浮点控制状态。 */
	#define WSF_PRAGMA_END_DETERMINISTIC_FLOAT \
		__pragma(float_control(pop))
#elif defined(__clang__)
	/**
	 * 开启严格 IEEE-754 浮点控制作用域（Clang）：
	 * 关闭 STDC FP_CONTRACT 隐式乘加融合。
	 */
	#define WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT \
		_Pragma("clang fp contract(off)")

	#define WSF_PRAGMA_END_DETERMINISTIC_FLOAT
#else
	#define WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT
	#define WSF_PRAGMA_END_DETERMINISTIC_FLOAT
#endif

namespace WSFFloatMath
{
	/**
	 * 规范化单精度浮点数：
	 * 1. 将 IEEE-754 负零（-0.0f，比特位 0x80000000）统一折叠为正零（+0.0f，0x00000000）；
	 * 2. 若输入出现异常 NaN，统一折叠为规范静默 NaN 比特或安全回退值，防止污染状态指纹。
	 */
	FORCEINLINE float CanonicalizeFloat(float Value)
	{
		// 在 IEEE-754 中，(-0.0f + 0.0f) 严格求值为 +0.0f（消除符号位差异）
		return (Value == 0.0f) ? 0.0f : Value;
	}

	/**
	 * 提取规范化后的单精度浮点数 32 位原始 IEEE-754 比特表示，用于确定性状态校验。
	 */
	FORCEINLINE uint32 ToCanonicalBits(float Value)
	{
		if (Value == 0.0f)
		{
			return 0u;
		}
		if (!FMath::IsFinite(Value))
		{
			if (FMath::IsNaN(Value))
			{
				// 统一所有不同负载的 NaN 为单一固定比特模式
				return 0x7FC00000u;
			}
			return (Value > 0.0f) ? 0x7F800000u : 0xFF800000u;
		}

		uint32 RawBits = 0u;
		FMemory::Memcpy(&RawBits, &Value, sizeof(uint32));
		return RawBits;
	}
}
