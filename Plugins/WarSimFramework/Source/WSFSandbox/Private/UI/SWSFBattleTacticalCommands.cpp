// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Battle/WSFBattleScenario.h"
#include "Camera/WSFBattlePlayerController.h"
#include "EngineUtils.h"
#include "Simulation/WSFBattleSimulation.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file SWSFBattleTacticalCommands.cpp
 * @brief 转发时钟、战前部署、军令和技能操作。调试层与重开入口在结算后仍可使用。
 */

FReply SWSFBattleTacticalOverlay::OnClickTogglePause()
{
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->TogglePauseBattle();
	}
	else if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		Sub->ToggleBattlePaused();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickTimeScale(float TargetScale)
{
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->ApplyBattleTimeScale(TargetScale);
	}
	else if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		Sub->SetBattleTimeScale(TargetScale, /*bAutoUnpause=*/true);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickBulletTimeToggle()
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		// 瞄准时沿用取消操作，普通切换不写入玩家倍率，也不解除暂停。
		if (AWSFBattlePlayerController* PC = GetBattlePlayerController(); PC && PC->IsSkillAiming())
		{
			PC->CancelSkillAiming();
		}
		else
		{
			Sub->SetManualSlowMo(!Sub->IsSlowMoActive());
		}
	}
	return FReply::Handled();
}

UWSFBattleWorldSubsystem* SWSFBattleTacticalOverlay::ResolveCommandTarget(AWSFBattleScenario*& OutScenario) const
{
	OutScenario = nullptr;
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
	{
		return nullptr;
	}

	// 场景查找接口在没有入口或有多个入口时都返回空。只在点击时区分两者，
	// 防止重复入口、装配中的场景或旧局遗留的入口被误判为允许直调的独立战局。
	TActorIterator<AWSFBattleScenario> It(Sub->GetWorld());
	if (!It)
	{
		return Sub;
	}
	AWSFBattleScenario* Scenario = *It;
	++It;
	if (It || !Scenario->IsReady())
	{
		return nullptr;
	}
	OutScenario = Scenario;
	return Sub;
}

FReply SWSFBattleTacticalOverlay::OnClickSetFormation(EWSFFormationType FormationType)
{
	const auto* PC = GetBattlePlayerController();
	if (!PC || !PC->GetSelectedSquadId().IsValid())
	{
		return FReply::Handled();
	}
	const FWSFSquadId Squad = PC->GetSelectedSquadId();
	AWSFBattleScenario* Scenario;
	if (auto* Sub = ResolveCommandTarget(Scenario))
	{
		if (Scenario)
		{
			Scenario->SetFormation(Squad, FormationType);
		}
		else
		{
			Sub->GetSimulation().SetSquadFormation(Squad, FormationType);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickStartCombat()
{
	AWSFBattleScenario* Scenario;
	if (auto* Sub = ResolveCommandTarget(Scenario))
	{
		// 交战阶段通知会让控制器退出瞄准。场景只在原局仍有效时解除暂停。
		// 通知期间可能已重开，即使返回失败也不能再次向子系统提交或修改新局状态。
		if (Scenario)
		{
			Scenario->BeginCombat();
		}
		else
		{
			Sub->BeginCombatPhase();
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickMacroCommand(EWSFMacroCommandType CommandType)
{
	AWSFBattleScenario* Scenario;
	if (auto* Sub = ResolveCommandTarget(Scenario))
	{
		auto& Sim = Sub->GetSimulation();
		const FWSFFactionId Side = Sim.GetLeftFactionId();
		if (Scenario)
		{
			Scenario->IssueCommand(Side, CommandType);
		}
		else
		{
			Sim.IssueMacroCommand(Side, CommandType);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex)
{
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->ArmSkillAiming(HeroId, SkillSlotIndex);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickRestartScenario()
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->RequestRestartScenario();
	}
	else if (OwningHUD.IsValid())
	{
		OwningHUD->OnRequestRestartScenario.Broadcast();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickToggleSandboxDrawer()
{
	bSandboxDrawerExpanded = !bSandboxDrawerExpanded;
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickToggleDebugLayer(EWSFBattleDebugLayerFlags LayerFlag)
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->ToggleDebugLayer(LayerFlag);
	}
	return FReply::Handled();
}
