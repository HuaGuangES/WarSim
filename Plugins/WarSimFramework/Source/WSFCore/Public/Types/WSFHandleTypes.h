// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFHandleTypes.generated.h"

/**
 * @file WSFHandleTypes.h
 * @brief WSF 跨模块强类型带世代号（Generational）64 位实体句柄体系。
 *
 * 设计目的：
 * 1. 类型隔离：防止把 FWSFHeroId 误传给需要 FWSFSquadId 或 FWSFArmyId 的接口；
 * 2. 防 ABA 悬垂引用：每个句柄由「32 位槽位下标 Value（Index）+ 32 位世代序列号 Generation」组成。
 *    当动态实体（如拒马障碍、水坝、军团、投射物）在 TWSFGenerationalArena 对象池中被销毁且槽位被新实体复用时，
 *    槽位 Generation 递增，任何旧缓存持有的同下标旧句柄将立即失配失效，根除张冠李戴的悬垂指针/下标 Bug；
 * 3. 零破坏向后兼容：单参数构造函数默认 Generation = 0，完美兼容静态配表与测试中直填的固定整数 ID。
 */
#define WSF_IMPLEMENT_ID_HANDLE_BODY(HandleType) \
	/** 实体槽位下标（或静态分配的唯一序号），INDEX_NONE (-1) 表示无效。 */ \
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID") \
	int32 Value = INDEX_NONE; \
	/** 槽位世代序列号（防 ABA 复用冲突；静态直填 ID 默认为 0，动态对象池从 1 起步并在每次释放时自增）。 */ \
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID") \
	int32 Generation = 0; \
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

/** 势力/阵营唯一标识（适用于战略大地图政权或单局交战阵营）。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFFactionId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFFactionId)
};

/** 武将/主帅/军师运行时实例唯一标识。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFHeroId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFHeroId)
};

/** 战略大地图点线拓扑图上行军编制的集团军唯一标识。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFArmyId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFArmyId)
};

/** 单局战术战场或集团军配伍中的作战部队/方阵唯一标识。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFSquadId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFSquadId)
};

/** 战略大地图拓扑节点（城池、关隘、渡口、据点）唯一标识。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFSettlementId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFSettlementId)
};

/** 战术战场上动态可交互/可摧毁地形障碍（城门、水坝、拒马、鹿角）唯一标识。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFObstacleId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFObstacleId)
};

#undef WSF_IMPLEMENT_ID_HANDLE_BODY
