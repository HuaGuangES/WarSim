// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFBattleScenario.h"

#include "GameFramework/PlayerController.h"
#include "Simulation/WSFSquadMarch.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFScenarioInteraction.cpp
 * @brief 场景动作沿用战局的阶段校验。只在逻辑步结束或显式编辑完成时取样，避免渲染帧率影响到达反馈。
 */

bool AWSFBattleScenario::RequestMarch(FWSFSquadId SquadId, FVector2D Goal)
{
	if (!IsReady() || !Preset->bAllowMarch || Goal.ContainsNaN())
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
	if (!Sim.RequestSquadMarch(SquadId, FVector2f(Goal), &Error))
	{
		return Reject(MoveTemp(Error));
	}
	++Revision;
	LastMessage = FString::Printf(TEXT("目标已改为 (%.0f, %.0f)"), Goal.X, Goal.Y);
	ObserveMarches(false);
	return true;
}

bool AWSFBattleScenario::CancelMarch(FWSFSquadId SquadId)
{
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
	if (!IsReady() || !GetBattle()->GetSimulation().SetSquadFormation(SquadId, Formation))
	{
		return Reject(TEXT("当前阶段或部署空间不允许调整队形"));
	}
	++Revision;
	LastMessage = TEXT("阵型已调整");
	ObserveMarches(false);
	return true;
}

bool AWSFBattleScenario::IssueCommand(FWSFFactionId Side, EWSFMacroCommandType Command)
{
	if (!IsReady() || !GetBattle()->GetSimulation().IssueMacroCommand(Side, Command))
	{
		return Reject(TEXT("请检查阵营、战局阶段和军令冷却"));
	}
	LastMessage = TEXT("军令已下达");
	return true;
}

bool AWSFBattleScenario::StepOnce()
{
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
			Result.Stranded += Member.Route.IsSuccess() ? 0 : 1;
			Result.bPushed |= Member.bPushed;
		}
		Result.Status = Result.Arrived == Result.Total ? EWSFMarchStatus::Arrived
			: Result.Stranded > 0 ? EWSFMarchStatus::Blocked : EWSFMarchStatus::Marching;
	}
	return Result;
}

void AWSFBattleScenario::HandleStep()
{
	ObserveMarches(true);
}

void AWSFBattleScenario::HandleFinish(const FWSFBattleResult& Result)
{
	if (IsReady())
	{
		OnFinished.Broadcast(Result);
	}
}

void AWSFBattleScenario::ObserveMarches(bool bCountFrame)
{
	if (!IsReady() || bDispatching)
	{
		return;
	}
	auto* Battle = GetBattle();
	const auto& Sim = Battle->GetSimulation();
	if (Sim.GetPhase() != EWSFBattlePhase::PreBattleDeployment && StatusBySquad.IsEmpty())
	{
		return;
	}

	// 先取得所有军团的同帧结果，再派发状态变化。回调不能在数组迭代中重开战局。
	TArray<TPair<FWSFSquadId, EWSFMarchStatus>, TInlineAllocator<8>> Changes;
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
			Changes.Emplace(Id, Progress.Status);
		}
	}
	if (bAny && bComplete && bNewArrival && Preset->bPauseOnArrival)
	{
		Battle->SetBattlePaused(true);
		LastMessage = TEXT("全员到达，可指定新目标");
	}
	TGuardValue<bool> Guard(bDispatching, true);
	for (const auto& Change : Changes)
	{
		OnMarchChanged.Broadcast(Change.Key, Change.Value);
	}
}

bool AWSFBattleScenario::PickGround(APlayerController* Player, FVector2D Screen, FVector2D& OutPoint) const
{
	FVector Start, Direction;
	if (!IsReady() || !IsValid(Player) || Player->GetWorld() != GetWorld() || Screen.ContainsNaN()
		|| !Player->DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Start, Direction)
		|| Direction.Z >= -KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const auto& Field = GetBattle()->GetSimulation().GetBattleField();
	// 在 XY 投影与场地的交段内查找首次穿过连续地表的位置。拾取不依赖装饰物碰撞。
	double Near = 0, Far = WORLD_MAX;
	for (int32 I = 0; I < 2; ++I)
	{
		const double Low = Field.Origin2D[I];
		const double High = Low + (I ? Field.GridHeight : Field.GridWidth) * Field.CellSize;
		if (FMath::IsNearlyZero(Direction[I]))
		{
			if (Start[I] < Low || Start[I] >= High)
			{
				return false;
			}
			continue;
		}
		const double A = (Low - Start[I]) / Direction[I];
		const double B = (High - Start[I]) / Direction[I];
		Near = FMath::Max(Near, FMath::Min(A, B));
		Far = FMath::Min(Far, FMath::Max(A, B));
	}
	if (Near >= Far)
	{
		return false;
	}
	auto Height = [&](double T)
	{
		const FVector Point = Start + Direction * T;
		return Point.Z - Field.SampleGroundHeight(FVector2f(Point.X, Point.Y));
	};
	if (Height(Near) < 0)
	{
		return false;
	}
	const double Stride = Field.CellSize * 0.5 / FMath::Max(1.e-8, Direction.Size2D());
	while (Near < Far)
	{
		const double Next = FMath::Min(Far, Near + Stride);
		if (Height(Next) <= 0)
		{
			Far = Next;
			for (int32 I = 0; I < 32; ++I)
			{
				const double Mid = (Near + Far) * 0.5;
				if (Height(Mid) > 0)
				{
					Near = Mid;
				}
				else
				{
					Far = Mid;
				}
			}
			OutPoint = FVector2D(Start + Direction * Far);
			return Field.IsValidCell(Field.WorldToCell(FVector2f(OutPoint)));
		}
		if (Next <= Near)
		{
			break;
		}
		Near = Next;
	}
	return false;
}
