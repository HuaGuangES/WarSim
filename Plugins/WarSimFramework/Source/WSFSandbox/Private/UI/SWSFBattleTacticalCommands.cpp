// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Camera/WSFBattlePlayerController.h"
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

FReply SWSFBattleTacticalOverlay::OnClickSetFormation(EWSFFormationType FormationType)
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (Sub && PC && PC->GetSelectedSquadId().IsValid())
	{
		Sub->GetSimulation().SetSquadFormation(PC->GetSelectedSquadId(), FormationType);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickStartCombat()
{
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		if (PC->IsSkillAiming())
		{
			PC->CancelSkillAiming();
		}
	}
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		Sub->BeginCombatPhase();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickMacroCommand(EWSFMacroCommandType CommandType)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (Sub->IsBattleActive())
		{
			FWSFBattleSimulation& Sim = Sub->GetSimulation();
			Sim.IssueMacroCommand(Sim.GetLeftFactionId(), CommandType, /*bIgnoreCooldown=*/false);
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
