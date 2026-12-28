// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFBattleScenario.h"
#include "Camera/WSFBattleTerrainPicking.h"
#include "Determinism/WSFFloatDeterminism.h"

#include "GameFramework/PlayerController.h"
#include "Simulation/WSFSquadMarch.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFScenarioModule.h"

/**
 * @file WSFScenarioInteraction.cpp
 * @brief 场景动作沿用战局的阶段校验。只在逻辑步结束或显式编辑完成时取样，避免渲染帧率影响到达反馈。
 */

bool AWSFBattleScenario::RequestMarch(FWSFSquadId SquadId, FVector2D Goal)
{
	return SubmitMarch(SquadId, Goal, false);
}

bool AWSFBattleScenario::RequestNearbyMarch(FWSFSquadId SquadId, FVector2D Goal)
{
	return SubmitMarch(SquadId, Goal, true);
}

bool AWSFBattleScenario::SubmitMarch(FWSFSquadId SquadId, FVector2D Goal, bool bAllowAdjustment)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !ActivePreset->bAllowMarch || Goal.ContainsNaN())
	{
		return Reject(TEXT("当前场景不允许行军或目标坐标无效"));
	}
	auto& Sim = GetBattle()->GetSimulation();
	const auto& Field = Sim.GetBattleField();
	const FVector2D Local = Goal - FVector2D(Field.Origin2D);
	if (Local.X < 0 || Local.Y < 0 || Local.X >= Field.GridWidth * Field.CellSize || Local.Y >= Field.GridHeight * Field.CellSize)
	{
		return Reject(TEXT("目标位于场地外"));
	}
	FString Error;
	if (!Sim.RequestSquadMarch(SquadId, FVector2f(Goal), &Error, bAllowAdjustment))
	{
		return Reject(MoveTemp(Error));
	}
	++Revision;
	const auto* March = Sim.GetSquadMarch(SquadId);
	const FVector2f Target = March->GetGoal();
	const TCHAR* Action = March->IsCompact() ? TEXT("收紧阵型") :
		(Target == FVector2f(Goal) ? TEXT("目标已改为") : TEXT("就近集结"));
	LastMessage = FString::Printf(TEXT("%s (%.0f, %.0f)"), Action, Target.X, Target.Y);
	ObserveMarches(false);
	return true;
}

bool AWSFBattleScenario::RequestSquadsMarch(const TArray<FWSFSquadId>& Squads, FVector2D Goal)
{
	if (Squads.Num() == 1)
	{
		return RequestNearbyMarch(Squads[0], Goal);
	}
	return SubmitSquadsMarch(Squads, Goal, {});
}

bool AWSFBattleScenario::RequestFacingMarch(const TArray<FWSFSquadId>& Squads, FVector2D Goal, FVector2D Forward)
{
	const FVector2f Direction(Forward);
	if (Direction.ContainsNaN() || Direction.IsNearlyZero())
	{
		return Reject(TEXT("请指定有效的行军朝向"));
	}
	return SubmitSquadsMarch(Squads, Goal, WSFFloatMath::Atan2Rad(Direction.Y, Direction.X));
}

bool AWSFBattleScenario::SubmitSquadsMarch(const TArray<FWSFSquadId>& Squads, FVector2D Goal, TOptional<float> Facing)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !ActivePreset->bAllowMarch || Goal.ContainsNaN())
	{
		return Reject(TEXT("当前场景不允许行军或目标坐标无效"));
	}

	FString Error;
	if (!GetBattle()->GetSimulation().RequestSquadsMarch(Squads, FVector2f(Goal), &Error, Facing))
	{
		return Reject(MoveTemp(Error));
	}
	// 整批仅增加一次修订号。观察者收到第一条通知时即可查到其余军团的新目标。
	++Revision;
	LastMessage = FString::Printf(TEXT("%d 支军团在 (%.0f, %.0f) 附近集结"), Squads.Num(), Goal.X, Goal.Y);
	ObserveMarches(false);
	return true;
}

bool AWSFBattleScenario::CancelMarch(FWSFSquadId SquadId)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !GetBattle()->GetSimulation().CancelSquadMarch(SquadId))
	{
		return Reject(TEXT("未找到可取消的行军指令"));
	}
	++Revision;
	LastMessage = TEXT("已取消行军");
	ObserveMarches(false);
	return true;
}

bool AWSFBattleScenario::SetFormation(FWSFSquadId SquadId, EWSFFormationType Formation)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !GetBattle()->GetSimulation().SetSquadFormation(SquadId, Formation))
	{
		return Reject(TEXT("当前阶段或部署空间不允许调整队形"));
	}
	++Revision;
	LastMessage = TEXT("阵型已调整");
	ObserveMarches(false);
	return true;
}

bool AWSFBattleScenario::SetOpponentManualControl(bool bManual)
{
	if (!CanApplyCommand() || !IsReady())
	{
		return false;
	}
	auto& Sim = GetBattle()->GetSimulation();
	const auto Side = Sim.GetRightFactionId();
	if (bManual && Sim.GetFactionMacroCommand(Side) == EWSFMacroCommandType::HoldAndBrace
		&& !Sim.IssueMacroCommand(Side, EWSFMacroCommandType::AdvanceAndEngage, true))
	{
		return Reject(TEXT("当前无法解除对手驻守"));
	}
	Sim.SetOpponentOrdersEnabled(!bManual);
	return true;
}

bool AWSFBattleScenario::IssueCommand(FWSFFactionId Side, EWSFMacroCommandType Command)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !GetBattle()->GetSimulation().IssueMacroCommand(Side, Command))
	{
		return Reject(TEXT("请检查阵营、战局阶段和军令冷却"));
	}
	++Revision;
	LastMessage = TEXT("军令已下达");
	// 撤退会立即取消本方行军。暂停时也要同步状态，回调只能看到已提交的军令与修订号。
	ObserveMarches(false);
	return true;
}

bool AWSFBattleScenario::StepOnce()
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady())
	{
		return Reject(TEXT("尚未启动场景"));
	}
	auto* Battle = GetBattle();
	Battle->SetBattlePaused(true);
	return Battle->StepPausedBattle() || Reject(TEXT("战局当前无法单步推进"));
}

FWSFMarchProgress AWSFBattleScenario::GetMarchProgress(FWSFSquadId SquadId) const
{
	FWSFMarchProgress Result;
	if (const auto* March = IsReady() ? GetBattle()->GetSimulation().GetSquadMarch(SquadId) : nullptr)
	{
		Result.Goal = FVector2D(March->GetGoal());
		Result.Total = March->GetMembers().Num();
		for (const auto& Member : March->GetMembers())
		{
			Result.Arrived += Member.IsArrived() ? 1 : 0;
			Result.Stranded += Member.IsBlocked() ? 1 : 0;
			Result.bPushed |= Member.bPushed;
		}
		Result.Status = Result.Arrived == Result.Total ? EWSFMarchStatus::Arrived
			: Result.Stranded > 0 ? EWSFMarchStatus::Blocked : EWSFMarchStatus::Marching;
	}
	return Result;
}

void AWSFBattleScenario::HandleStep()
{
	// 使用推挤、视野更新完成后的同一帧坐标。即使途中改令，也按真实接触判定，不依赖预设终点。
	if (IsReady() && UsesAutomaticContact())
	{
		auto& Sim = GetBattle()->GetSimulation();
		if (Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment
			&& Sim.HasEnemyContact(PrimarySquad, ActivePreset->TacticalContactDistance))
		{
			StartScenarioCombat(false);
			return;
		}
	}
	ObserveMarches(true);
}

void AWSFBattleScenario::HandleFinish(const FWSFBattleResult& Result)
{
	if (IsReady())
	{
		// 在通知前更新场景反馈。仅切换调试显示时，界面也能读到结算状态，避免沿用接敌提示。
		LastMessage = TEXT("战斗结束");
		UE_LOG(LogWSFScenario, Display, TEXT("战局结束 | 帧 %lld | 原因 %s | 交战 %.2f 秒"),
			GetBattle()->GetStepAccumulator().CurrentTickIndex,
			*UEnum::GetValueAsString(Result.EndReason), Result.ElapsedBattleSeconds);
		OnFinished.Broadcast(Result);
	}
}

void AWSFBattleScenario::ObserveMarches(bool bCountFrame)
{
	if (!IsReady())
	{
		return;
	}
	auto* Battle = GetBattle();
	const auto& Sim = Battle->GetSimulation();
	ObserveLeaders();
	if (Sim.GetPhase() != EWSFBattlePhase::PreBattleDeployment && StatusBySquad.IsEmpty() && !Sim.HasMarchOrders())
	{
		DispatchNotifications();
		return;
	}

	// 先取得所有军团的同帧结果，再派发状态变化。回调不能在数组迭代中重开战局。
	bool bAny = false;
	bool bComplete = true;
	bool bNewArrival = false;
	for (const auto& Squad : Sim.GetSquads())
	{
		const auto Id = Squad.SquadId;
		const auto Progress = GetMarchProgress(Id);
		if (Progress.Status != EWSFMarchStatus::Idle)
		{
			bAny = true;
			bComplete &= Progress.Status == EWSFMarchStatus::Arrived;
		}
		if (bCountFrame && Id == PrimarySquad && Progress.bPushed)
		{
			++PushFrames;
		}
		if (StatusBySquad.FindRef(Id) != Progress.Status)
		{
			bNewArrival |= Progress.Status == EWSFMarchStatus::Arrived;
			if (Progress.Status == EWSFMarchStatus::Idle)
			{
				StatusBySquad.Remove(Id);
			}
			else
			{
				StatusBySquad.Add(Id, Progress.Status);
			}
			auto& Event = EnqueueNotification(ENotification::March);
			Event.Squad = Id;
			Event.Status = Progress.Status;
		}
	}
	if (bAny && bComplete && bNewArrival)
	{
		if (ActivePreset->bPauseOnArrival)
		{
			Battle->SetBattlePaused(true);
		}
		LastMessage = Sim.GetPhase() == EWSFBattlePhase::CombatActive
			? TEXT("全员到达，恢复自主交战") : TEXT("全员到达，可指定新目标");
	}
	DispatchNotifications();
}

bool AWSFBattleScenario::PickGround(APlayerController* Player, FVector2D Screen, FVector2D& OutPoint) const
{
	FVector Start, Direction, Hit;
	if (!IsReady() || !IsValid(Player) || Player->GetWorld() != GetWorld() || Screen.ContainsNaN()
		|| !Player->DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Start, Direction)
		|| !WSFBattleGroundPicking::IntersectHeightField(GetBattle()->GetSimulation().GetBattleField(), Start, Direction, Hit))
	{
		return false;
	}
	OutPoint = FVector2D(Hit);
	return true;
}
