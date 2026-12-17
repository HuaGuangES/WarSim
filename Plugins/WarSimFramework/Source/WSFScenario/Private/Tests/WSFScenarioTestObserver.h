// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Battle/WSFBattleScenario.h"
#include "WSFScenarioTestObserver.generated.h"

/**
 * @file WSFScenarioTestObserver.h
 * @brief 用反射函数接收蓝图动态委托，记录暂停期间的同步回调顺序。测试入口持有期间无需创建蓝图资产。
 */
UCLASS(Transient)
class UWSFScenarioTestObserver : public UObject
{
	GENERATED_BODY()

public:
	void Listen(AWSFBattleScenario& Entry)
	{
		Entry.OnMarchChanged.AddDynamic(this, &UWSFScenarioTestObserver::RecordMarch);
		Entry.OnRejected.AddDynamic(this, &UWSFScenarioTestObserver::RecordRejection);
		Entry.OnGateChanged.AddDynamic(this, &UWSFScenarioTestObserver::RecordGate);
		Entry.OnTacticsChanged.AddDynamic(this, &UWSFScenarioTestObserver::RecordTactic);
		Entry.OnLeaderStateChanged.AddDynamic(this, &UWSFScenarioTestObserver::RecordLeader);
	}

	UFUNCTION()
	void OrderOnReady()
	{
		auto* Entry = GetTypedOuter<AWSFBattleScenario>();
		bAccepted = Entry->RequestMarch(Entry->GetPrimarySquad(), FVector2D(700, 0));
	}

	UFUNCTION()
	void RecordMarch(FWSFSquadId Squad, EWSFMarchStatus Status)
	{
		Statuses.Add(Status);
		if (bReopen && Status == EWSFMarchStatus::Blocked)
		{
			bReopen = false;
			GetTypedOuter<AWSFBattleScenario>()->SetGateClosed(TEXT("Pass"), false);
		}
	}

	UFUNCTION()
	void RecordRejection(const FString& Reason)
	{
		Rejections.Add(Reason);
	}

	UFUNCTION()
	void RecordGate(FName Key, bool bClosed)
	{
		Gates.Add(bClosed);
	}

	UFUNCTION()
	void RecordTactic(FWSFSquadId Squad, EWSFScenarioTacticChange Change, int32 Member)
	{
		Tactics.Add(Change);
	}

	UFUNCTION()
	void RecordLeader(FWSFSquadId Squad, EWSFLeaderState State)
	{
		Leaders.Add(State);
	}

	TArray<EWSFScenarioTacticChange> Tactics;
	TArray<EWSFLeaderState> Leaders;
	bool bAccepted = false;
	bool bReopen = false;
	TArray<EWSFMarchStatus> Statuses;
	TArray<FString> Rejections;
	TArray<bool> Gates;
};
