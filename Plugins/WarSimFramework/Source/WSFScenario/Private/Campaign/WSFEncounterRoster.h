// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFBattleContracts.h"
#include "WSFEncounterRoster.generated.h"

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
	bool Expand(FWSFBattleInitContext& Context, const TArray<FWSFEncounterDetachment>& Layout);
	bool Merge(const FWSFBattleResult& Report, FWSFBattleResult& Out) const;
};
