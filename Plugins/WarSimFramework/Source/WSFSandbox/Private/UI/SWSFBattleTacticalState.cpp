// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Simulation/WSFBattleRoster.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFEnvironmentTags.h"
#include "UI/WSFTacticalOverlayColors.h"
#include "WSFBattleContracts.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file SWSFBattleTacticalState.cpp
 * @brief 从当前会话读取阶段、天气、命令、调试开关与规则读数。无战局时提供占位文本和禁用状态。
 */

FText SWSFBattleTacticalOverlay::GetPhaseTitleText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("待机"));
	}

	switch (Sub->GetSimulation().GetPhase())
	{
	case EWSFBattlePhase::PreBattleDeployment: return FText::FromString(TEXT("【战前布阵】"));
	case EWSFBattlePhase::CombatActive:        return FText::FromString(TEXT("【两军交锋】"));
	case EWSFBattlePhase::Pursuit:
	{
		const FWSFBattleSimulation& Sim = Sub->GetSimulation();
		return Sim.GetSettlementResult().WinnerFactionId == Sim.GetLeftFactionId()
			? FText::FromString(TEXT("【乘胜追击】"))
			: FText::FromString(TEXT("【败退撤离】"));
	}
	case EWSFBattlePhase::Settlement:          return FText::FromString(TEXT("【战役结算】"));
	default:                                   return FText::FromString(TEXT("【战场筹备】"));
	}
}

FText SWSFBattleTacticalOverlay::GetCountdownText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("90.0s"));
	}

	const float Remaining = Sub->GetSimulation().GetRemainingCombatSeconds();
	if (Remaining < 0.0f)
	{
		return FText::FromString(TEXT("不限时"));
	}
	return FText::FromString(FString::Printf(TEXT("%04.1fs"), Remaining));
}

FSlateColor SWSFBattleTacticalOverlay::GetCountdownColor() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && FMath::IsWithinInclusive(Sub->GetSimulation().GetRemainingCombatSeconds(), 0.0f, 15.0f))
	{
		return FSlateColor(FLinearColor(1.0f, 0.30f, 0.22f, 1.0f));
	}
	return FSlateColor(WSFSandboxUIColors::TextParchment);
}

FText SWSFBattleTacticalOverlay::GetEnvironmentSummaryText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::GetEmpty();
	}

	const FWSFBattleEnvironmentState& Env = Sub->GetSimulation().GetEnvironment();

	const TCHAR* TimeStr = TEXT("白昼");
	if (Env.IsNightBattle())
	{
		TimeStr = TEXT("子夜");
	}
	else if (Env.IsDawnWindow())
	{
		TimeStr = TEXT("破晓");
	}
	else if (Env.IsDuskWindow())
	{
		TimeStr = TEXT("黄昏");
	}

	// 自定义天气由环境层解释。面板只读取实际温湿度和原生标签，避免根据宿主命名猜测效果。
	const TCHAR* WeatherStr = TEXT("晴朗");
	if (Env.AmbientColdness >= 0.6f || Env.WeatherTag.MatchesTag(WSFTags::Weather::FreezingSnow))
	{
		WeatherStr = TEXT("严寒冰封");
	}
	else if (Env.AmbientWetness >= 0.5f || Env.WeatherTag.MatchesTag(WSFTags::Weather::HeavyRain))
	{
		WeatherStr = TEXT("暴雨泥泞");
	}
	else if (Env.WeatherTag.MatchesTag(WSFTags::Weather::DenseFog))
	{
		WeatherStr = TEXT("浓雾遮蔽");
	}
	else if (Env.WindStrength >= 0.75f || Env.WeatherTag.MatchesTag(WSFTags::Weather::EastGale))
	{
		WeatherStr = TEXT("烈风");
	}

	const int32 WindPct = FMath::RoundToInt(Env.WindStrength * 100.0f);
	return FText::FromString(FString::Printf(TEXT("天时:%s(%s) | 天象:%s | 风力:%d%%"), TimeStr, *Env.Format24HourClock(), WeatherStr, WindPct));
}

FText SWSFBattleTacticalOverlay::GetBulletTimeButtonText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const float BulletScale = Sub ? Sub->GetAimingBulletTimeScale() : 0.1f;
	return FText::FromString(FString::Printf(TEXT("%.2gx子弹时间"), BulletScale));
}

FSlateColor SWSFBattleTacticalOverlay::GetPauseButtonTint() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattlePaused())
	{
		return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FSlateColor SWSFBattleTacticalOverlay::GetBulletTimeButtonTint() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsSlowMoActive())
	{
		return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FSlateColor SWSFBattleTacticalOverlay::GetTimeScaleButtonTint(float TargetScale) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && !Sub->IsBattlePaused() && !Sub->IsSlowMoActive()
		&& FMath::IsNearlyEqual(Sub->GetEffectiveBattleTimeScale(), TargetScale, 0.02f))
	{
		return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

EVisibility SWSFBattleTacticalOverlay::GetPreBattleDeckVisibility() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().GetPhase() == EWSFBattlePhase::PreBattleDeployment)
	{
		return EVisibility::Visible;
	}
	return EVisibility::Collapsed;
}

EVisibility SWSFBattleTacticalOverlay::GetCombatDeckVisibility() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive())
	{
		const EWSFBattlePhase Phase = Sub->GetSimulation().GetPhase();
		if (Phase == EWSFBattlePhase::CombatActive)
		{
			return EVisibility::Visible;
		}
	}
	return EVisibility::Collapsed;
}

EVisibility SWSFBattleTacticalOverlay::GetSettlementVisibility() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().GetPhase() == EWSFBattlePhase::Settlement)
	{
		return EVisibility::Visible;
	}
	return EVisibility::Collapsed;
}

EVisibility SWSFBattleTacticalOverlay::GetSandboxDrawerBodyVisibility() const
{
	return bSandboxDrawerExpanded ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SWSFBattleTacticalOverlay::GetSandboxDrawerToggleLabel() const
{
	return bSandboxDrawerExpanded
		? FText::FromString(TEXT("【玩法打磨沙盒 Sandbox】 [收起 ▲]"))
		: FText::FromString(TEXT("【玩法打磨沙盒 Sandbox】 [展开 ▼]"));
}

FText SWSFBattleTacticalOverlay::GetSelectedSquadLabel() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (!Sub || !Sub->IsBattleActive() || !PC)
	{
		return FText::FromString(TEXT("等待战局就绪"));
	}

	if (PC->IsSkillAiming())
	{
		return FText::FromString(TEXT("军师技瞄准中　左键施放 · 右键取消"));
	}
	const TCHAR* Hint = PC->IsDeploymentMarchEnabled()
		? TEXT("左键选军 · 右键行军 · 右键拖动镜头")
		: TEXT("左键选军 · 左键点击我方阵地调整站位");
	const FWSFSquadId SelId = PC->GetSelectedSquadId();
	for (const FWSFSquadRuntime& Squad : Sub->GetSimulation().GetSquads())
	{
		if (Squad.SquadId == SelId)
		{
			const FString NameStr = Squad.DisplayName.IsEmpty() ? Squad.TroopRowName.ToString() : Squad.DisplayName.ToString();
			return FText::FromString(FString::Printf(TEXT("已选【%s】%d 人　%s"), *NameStr, Squad.AliveCount, Hint));
		}
	}
	return FText::FromString(Hint);
}

FSlateColor SWSFBattleTacticalOverlay::GetFormationButtonTint(EWSFFormationType FormationType) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (Sub && Sub->IsBattleActive() && PC && PC->GetSelectedSquadId().IsValid())
	{
		for (const FWSFSquadRuntime& Squad : Sub->GetSimulation().GetSquads())
		{
			if (Squad.SquadId == PC->GetSelectedSquadId() && Squad.Formation == FormationType)
			{
				return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
			}
		}
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FText SWSFBattleTacticalOverlay::GetDrumCooldownText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("主帅战鼓"));
	}

	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const float Cd = Sim.GetFactionCommandCooldown(Sim.GetLeftFactionId());
	if (Cd > 0.05f)
	{
		return FText::FromString(FString::Printf(TEXT("战鼓冷却 %.1fs"), Cd));
	}
	return FText::FromString(TEXT("主帅战鼓【就绪】"));
}

FSlateColor SWSFBattleTacticalOverlay::GetMacroCommandButtonTint(EWSFMacroCommandType CommandType) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive())
	{
		const FWSFBattleSimulation& Sim = Sub->GetSimulation();
		const FWSFFactionId LeftId = Sim.GetLeftFactionId();
		if (Sim.GetFactionMacroCommand(LeftId) == CommandType)
		{
			return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
		}
		if (Sim.GetFactionCommandCooldown(LeftId) > 0.05f)
		{
			return FSlateColor(WSFSandboxUIColors::BtnSkillCooldown);
		}
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FSlateColor SWSFBattleTacticalOverlay::GetDebugLayerButtonTint(EWSFBattleDebugLayerFlags LayerFlag) const
{
	const AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (PC && PC->IsDebugLayerEnabled(LayerFlag))
	{
		return FSlateColor(WSFSandboxUIColors::BtnDebugActiveEmeraldGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FText SWSFBattleTacticalOverlay::GetFireBoostRuleValueText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	return FText::FromString(FString::Printf(TEXT("%.2fx"), Cfg ? Cfg->DownwindFireSpreadBoost : 2.5f));
}

FText SWSFBattleTacticalOverlay::GetHighGroundRuleValueText(bool bRange) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	float Bonus = bRange ? 0.15f : 0.12f;
	if (Cfg)
	{
		Bonus = bRange ? Cfg->HighGroundRangeBonusPerCliff : Cfg->HighGroundDamageBonusPerCliff;
	}
	const int32 BonusPct = FMath::RoundToInt(Bonus * 100.0f);
	return FText::FromString(FString::Printf(TEXT("+%d%%"), BonusPct));
}

FText SWSFBattleTacticalOverlay::GetBraceRuleValueText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	const float MassScale = Cfg ? Cfg->GlobalBracingMassScale : 1.0f;
	return FText::FromString(FString::Printf(TEXT("%.2fx"), MassScale));
}
