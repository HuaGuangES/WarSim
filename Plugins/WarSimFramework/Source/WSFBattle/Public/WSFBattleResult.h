// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "WSFBattleResult.generated.h"

// 供宿主与战略回写读取的结算值。持有快照副本不延长战局或运行时单位数组的寿命。

/**
 * 按军团汇总的人员去向。撤出战场的成员与阵亡者分别统计。
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFSquadBattleOutcome
{
	GENERATED_BODY()

	/** 对应入战快照中的军团句柄。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	FWSFSquadId SquadId;

	/** 结算时的幸存人数，包含已安全撤出的成员。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0"))
	int32 SurvivingCount = 0;

	/** 本军团阵亡人数，与杀敌数分开统计。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0"))
	int32 KilledCount = 0;

	/** 本军团被俘人数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0"))
	int32 CapturedCount = 0;

	/** 结算时该军团是否处于溃逃状态。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	bool bRouted = false;
};

/** 终局原因与胜方分别记录。双方同时失去战力不等于耗尽战斗时间。 */
UENUM(BlueprintType)
enum class EWSFBattleEndReason : uint8
{
	None,
	Timeout,
	MutualDefeat,
	Elimination,
	Rout,
	PursuitEnded
};

/** 交给战略层或宿主场景的最终结算快照。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBattleResult
{
	GENERATED_BODY()

	/** 获胜阵营句柄，无胜方时保持无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	FWSFFactionId WinnerFactionId;

	/** 兼容旧宿主的超时标记，其他终局原因见 EndReason。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	bool bIsDrawTimeout = false;

	/** 正式交战用时（秒），不计入追击阶段。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0.0"))
	float ElapsedBattleSeconds = 0.0f;

	/** 各参战军团的结算明细。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	TArray<FWSFSquadBattleOutcome> SquadOutcomes;

	/** 交由战略层后续判定的俘虏候选武将。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	TArray<FWSFHeroId> CapturedHeroCandidates;

	/** bIsDrawTimeout 仅为旧接口保留，只有 Timeout 会置位。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Battle|Result")
	EWSFBattleEndReason EndReason = EWSFBattleEndReason::None;
};
