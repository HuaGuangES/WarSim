// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"

/**
 * @file WSFHandleTypes.h
 * @brief WSF 零业务耦合的强类型 64 位世代句柄（Generational Handle）代码生成宏。
 *
 * 架构设计契约：
 * 1. 纯净底座：WSFCore 绝不声明任何具体业务实体句柄（如武将、部队、城池、障碍物），避免上层业务演进反向污染核心层；
 *    各业务模块与下游具体 SLG 游戏只需引入本头文件，在各自领域头文件中通过宏一键展开强类型句柄；
 * 2. 类型隔离：不同结构体生成的句柄在编译期互不隐式转换，杜绝将 HeroId 误传给 SquadId / GraphNodeId 接口；
 * 3. 防 ABA 悬垂引用：每个句柄由「32 位有符号槽位下标 Value（Index）+ 32 位有符号世代序列号 Generation」组成（契合 UE 5.9 蓝图反射规范）。
 *    配合 TWSFGenerationalArena 对象池使用时，槽位销毁与复用会自动递增 Generation，旧句柄立即失配失效；
 * 4. 向后兼容静态配表：单参数构造函数默认 Generation = 0，无缝支持配表或测试代码中直填固定整数序号。
 */

/** 句柄通用方法体宏（供 USTRUCT 反射版与纯 C++ 轻量版共同复用）。 */
#define WSF_IMPLEMENT_HANDLE_METHODS_BODY(HandleType) \
	constexpr HandleType() = default; \
	constexpr explicit HandleType(int32 InValue, int32 InGeneration = 0) : Value(InValue), Generation(InGeneration) {} \
	/** 获取槽位索引（语义化别名，等价于 Value）。 */ \
	constexpr int32 GetIndex() const { return Value; } \
	/** 获取槽位世代序列号。 */ \
	constexpr int32 GetGeneration() const { return Generation; } \
	/** 判断句柄是否处于合法有效态。 */ \
	constexpr bool IsValid() const { return Value != INDEX_NONE && Value >= 0 && Generation >= 0; } \
	/** 将句柄重置为无效态。 */ \
	void Invalidate() { Value = INDEX_NONE; Generation = 0; } \
	/** 返回一个标准无效句柄常量。 */ \
	static constexpr HandleType Invalid() { return HandleType(INDEX_NONE, 0); } \
	/** 打包为单一 64 位无符号整数（高 32 位为 Generation，低 32 位为 Value），便于紧凑排序或底层网络/录像序列化。 */ \
	constexpr uint64 PackUInt64() const \
	{ \
		return (static_cast<uint64>(static_cast<uint32>(Generation)) << 32ULL) | static_cast<uint64>(static_cast<uint32>(Value)); \
	} \
	constexpr bool operator==(const HandleType& Other) const { return Value == Other.Value && Generation == Other.Generation; } \
	constexpr bool operator!=(const HandleType& Other) const { return !(*this == Other); } \
	/** 严格全序比较：先按槽位下标升序，同槽位再按世代号升序，确保排序遍历 100% 确定。 */ \
	constexpr bool operator<(const HandleType& Other) const \
	{ \
		return (Value != Other.Value) ? (Value < Other.Value) : (Generation < Other.Generation); \
	} \
	friend uint32 GetTypeHash(const HandleType& Handle) \
	{ \
		return HashCombineFast(::GetTypeHash(Handle.Value), ::GetTypeHash(Handle.Generation)); \
	} \
	/** 将句柄状态写入确定性校验指纹。 */ \
	void AppendChecksum(FWSFChecksum& Checksum) const \
	{ \
		Checksum.AddInt32(Value); \
		Checksum.AddInt32(Generation); \
	} \
	FString ToString() const \
	{ \
		return (Generation == 0) \
			? FString::Printf(TEXT("%s(%d)"), TEXT(#HandleType), Value) \
			: FString::Printf(TEXT("%s(%d:v%d)"), TEXT(#HandleType), Value, Generation); \
	}

/**
 * 面向 USTRUCT(BlueprintType) 反射结构体的强类型句柄生成宏（自带 EditAnywhere / BlueprintReadWrite / SaveGame UPROPERTY）。
 * 用法示例：
 * USTRUCT(BlueprintType)
 * struct WSFUNIT_API FWSFHeroId
 * {
 *     GENERATED_BODY()
 *     WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFHeroId)
 * };
 */
#define WSF_IMPLEMENT_ID_HANDLE_BODY(HandleType) \
	/** 实体槽位下标（或静态分配的唯一序号），INDEX_NONE (-1) 表示无效。 */ \
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID") \
	int32 Value = INDEX_NONE; \
	/** 槽位世代序列号（防 ABA 复用冲突；静态直填 ID 默认为 0，动态对象池从 1 起步并在每次释放时自增）。 */ \
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID") \
	int32 Generation = 0; \
	WSF_IMPLEMENT_HANDLE_METHODS_BODY(HandleType)

/**
 * 面向纯 C++ 非反射结构体（如模块内部私有句柄、单元测试桩句柄）的强类型世代句柄生成宏。
 * 注意：因宏内包含内联 friend GetTypeHash 定义，按 C++ 标准须声明在全局/命名空间或类作用域，不可声明在函数体局部 struct 内。
 */
#define WSF_IMPLEMENT_RAW_ID_HANDLE_BODY(HandleType) \
	int32 Value = INDEX_NONE; \
	int32 Generation = 0; \
	WSF_IMPLEMENT_HANDLE_METHODS_BODY(HandleType)
