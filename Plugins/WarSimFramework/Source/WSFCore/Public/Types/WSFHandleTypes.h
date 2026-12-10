// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFHandleTypes.generated.h"

/**
 * Macro helper defining body methods for strong-typed 32-bit integer ID handles.
 * Keeps handles POD-like, save-game serializable, TMap-hashable, and type-safe across APIs.
 */
#define WSF_IMPLEMENT_ID_HANDLE_BODY(HandleType) \
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ID") \
	int32 Value = INDEX_NONE; \
	constexpr HandleType() = default; \
	constexpr explicit HandleType(int32 InValue) : Value(InValue) {} \
	constexpr bool IsValid() const { return Value != INDEX_NONE && Value >= 0; } \
	void Invalidate() { Value = INDEX_NONE; } \
	static constexpr HandleType Invalid() { return HandleType(INDEX_NONE); } \
	constexpr bool operator==(const HandleType& Other) const { return Value == Other.Value; } \
	constexpr bool operator!=(const HandleType& Other) const { return Value != Other.Value; } \
	constexpr bool operator<(const HandleType& Other) const { return Value < Other.Value; } \
	friend uint32 GetTypeHash(const HandleType& Handle) { return ::GetTypeHash(Handle.Value); } \
	FString ToString() const { return FString::Printf(TEXT("%s(%d)"), TEXT(#HandleType), Value); }

/** Unique identifier for a faction/force in campaign or single battle. */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFFactionId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFFactionId)
};

/** Unique identifier for a hero/commander instance. */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFHeroId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFHeroId)
};

/** Unique identifier for a strategic army group marching on the campaign graph. */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFArmyId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFArmyId)
};

/** Unique identifier for a tactical troop squad/formation in battle or army composition. */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFSquadId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFSquadId)
};

/** Unique identifier for a strategic map node (city, pass, port, stronghold). */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFSettlementId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFSettlementId)
};

/** Unique identifier for a dynamic tactical obstacle on the battlefield (gate, dam, barricade). */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFObstacleId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFObstacleId)
};

#undef WSF_IMPLEMENT_ID_HANDLE_BODY
