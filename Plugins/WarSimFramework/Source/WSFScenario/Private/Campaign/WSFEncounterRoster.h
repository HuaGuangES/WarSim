// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "WSFBattleResult.h"
#include "WSFEncounterRoster.generated.h"

struct FWSFBattleInitContext;

/** 每条记录描述从指定战略兵种中分出的一个战术军团。按数组顺序分配，阵位相对本方锚点。 */
USTRUCT()
struct FWSFEncounterDetachment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FName Source;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FName Troop;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (ClampMin = "1"))
	int32 Weight = 1;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FVector2f Offset = FVector2f::ZeroVector;
};

/** 仅在交接边界展开和合并。战略层仍按原军团身份及总兵力结算。 */
struct FWSFEncounterRoster
{
	struct FPart
	{
		FWSFSquadId Owner;
		int32 Count;
	};
	TMap<FWSFSquadId, FPart> Parts;
	TArray<FWSFSquadId> Owners;
	/** 任一侧实际采用了分队配置，整套相对阵位便由宿主指定。未匹配的配置不影响默认部署。 */
	bool bHasExplicitLayout = false;

	/** 接收战略层按左右顺序生成的两军临时快照。玩家参战时先按其视角排阵，再展开分队。
	 *  不改战略会话，失败时调用方丢弃本次计划。 */
	bool Expand(FWSFBattleInitContext& Context, const TArray<FWSFEncounterDetachment>& Layout, FWSFFactionId Player);
	bool Merge(const FWSFBattleResult& Report, FWSFBattleResult& Out) const;
};
