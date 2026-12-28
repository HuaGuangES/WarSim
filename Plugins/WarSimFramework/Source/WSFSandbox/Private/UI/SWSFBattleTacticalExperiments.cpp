// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "BattleField/WSFBattleField25D.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFEnvironmentTags.h"
#include "WSFBattleContracts.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFEnvironmentSimulator.h"

/**
 * @file SWSFBattleTacticalExperiments.cpp
 * @brief 仅供沙盒调试的昼夜、天气、地表与规则干预。执行时重新核对战局和各环境求解器的开关。
 */

FReply SWSFBattleTacticalOverlay::OnClickSandboxTimeOfDay(float NewTimeOfDayNormalized)
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	Sim.SandboxSetTimeOfDayNormalized(NewTimeOfDayNormalized);
	const FWSFBattleEnvironmentState& Env = Sim.GetEnvironment();

	// 切换昼夜不会清除雨雪或浓雾。以切换后的实际视野规则决定提示。
	const TCHAR* Period = TEXT("白昼");
	const TCHAR* Vision = Sim.IsDayVisionLimited() ? TEXT("视野受限") : TEXT("视野全开");
	if (Env.IsNightBattle())
	{
		Period = TEXT("子夜夜战");
		Vision = TEXT("火光即视野");
	}
	else if (Env.IsDuskWindow())
	{
		Period = TEXT("日暮黄昏");
	}
	else if (Env.IsDawnWindow())
	{
		Period = TEXT("破晓晨光");
	}
	Sim.AnnounceBanner(FText::FromString(FString::Printf(TEXT("%s · %s"), Period, Vision)), 2.2f);
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset(int32 PresetIndex)
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	FWSFBattleField25D& MutableField = Sim.GetBattleFieldMutable();
	const FVector2f FieldCenter = MutableField.IsValidGrid()
		? (MutableField.Origin2D + FVector2f(MutableField.GridWidth, MutableField.GridHeight) * (MutableField.CellSize * 0.5f))
		: FVector2f::ZeroVector;

	switch (PresetIndex)
	{
	case 0: // 晴朗东风
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::Clear,
			FVector2f(-1.0f, 0.12f).GetSafeNormal(),
			0.45f,
			0.0f,
			0.0f);
		Sim.AnnounceBanner(FText::FromString(TEXT("天朗气清 · 东风渐起")), 2.0f);
		break;

	case 1: // 狂风助火
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::EastGale,
			FVector2f(1.0f, 0.08f).GetSafeNormal(),
			1.0f,
			0.0f,
			0.0f);
		Sim.AnnounceBanner(FText::FromString(TEXT("烈风怒号 · 顺风火势暴涨！")), 2.4f);
		break;

	case 2: // 暴雨灭火化泥
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::HeavyRain,
			FVector2f(0.35f, 0.94f).GetSafeNormal(),
			0.55f,
			1.0f,
			0.0f);
		// 显式切换天气不要求元素演算开启。关闭元素时保留既有火焰、烟雾与光源。
		if (!Sim.GetEnvironmentSimulator().Toggles.bEnableElements)
		{
			Sim.AnnounceBanner(FText::FromString(TEXT("已切换暴雨，元素演算关闭，地表保持不变")), 2.5f);
			break;
		}
		Sim.GetEnvironmentSimulator().EnsureSized(MutableField.GetNumCells());
		for (FWSFCellElementState& Elem : Sim.GetEnvironmentSimulator().GetElementCellsMutable())
		{
			if (Elem.HasActiveElement()
				&& Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
				Elem.RemainingTicks = 30;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 1;
			}
		}
		Sim.GetEnvironmentSimulator().RefreshHazardCosts(MutableField);
		Sim.ApplySurfaceElementCircle(FieldCenter, 650.0f, EWSFBuiltinElementType::MudBog, 140);
		Sim.AnnounceBanner(FText::FromString(TEXT("暴雨倾盆 · 烈火熄灭、低地化泥！")), 2.5f);
		break;

	case 3: // 严寒冰封河道
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::FreezingSnow,
			FVector2f(0.0f, 1.0f),
			0.50f,
			0.05f,
			1.0f);
		// 即时寒潮与自然结冰共用深度开区间。关闭水文时仍可切换天气，但不写入冰面。
		if (FWSFEnvironmentSimulator& Env = Sim.GetEnvironmentSimulator(); Env.Toggles.bEnableHydrology)
		{
			Env.EnsureSized(MutableField.GetNumCells());
			const auto Depths = Env.GetWaterDepthCells();
			auto Cells = Env.GetElementCellsMutable();
			for (int32 Index = 0; Index < Depths.Num(); ++Index)
			{
				Cells[Index].bFrozenSurface = FWSFHydrologyStepConfig::CanFreezeDepth(
					Depths[Index], Env.HydrologyConfig.MaxFreezableDepth);
			}
			Env.RefreshHazardCosts(MutableField);
		}
		Sim.AnnounceBanner(FText::FromString(TEXT("朔风凛冽 · 寒潮来袭")), 2.5f);
		break;

	default:
		break;
	}

	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxBreachDamFlood()
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	FWSFBattleField25D& MutableField = Sim.GetBattleFieldMutable();
	if (!MutableField.IsValidGrid())
	{
		return FReply::Handled();
	}

	FWSFEnvironmentSimulator& Env = Sim.GetEnvironmentSimulator();
	if (!Env.Toggles.bEnableHydrology || !Env.Toggles.bEnableTerrainDeform)
	{
		Sim.AnnounceBanner(FText::FromString(TEXT("决堤需要启用水文和地形形变")), 2.0f);
		return FReply::Handled();
	}

	// 每行只合并相邻坝格。用格心界定破障区，不让两段坝之间的障碍被大矩形一并清除。
	// 涌水范围额外扩展三格，相邻段重叠时按最低水位合并，不累加水深。
	bool bFoundDam = false;
	for (int32 Y = 0; Y < MutableField.GridHeight; ++Y)
	{
		for (int32 X = 0; X < MutableField.GridWidth; ++X)
		{
			if (!Sim.GetCellElement(X, Y).bWaterDamBarrier)
			{
				continue;
			}
			bFoundDam = true;
			const int32 First = X;
			while (X + 1 < MutableField.GridWidth && Sim.GetCellElement(X + 1, Y).bWaterDamBarrier)
			{
				++X;
			}
			Sim.BreachObstacleRect(MutableField.CellToWorldCenter(First, Y), MutableField.CellToWorldCenter(X, Y));
			for (int32 Row = FMath::Max(0, Y - 3); Row <= FMath::Min(MutableField.GridHeight - 1, Y + 3); ++Row)
			{
				for (int32 Col = FMath::Max(0, First - 3); Col <= FMath::Min(MutableField.GridWidth - 1, X + 3); ++Col)
				{
					if (!Sim.GetCellElement(Col, Row).HasHydraulicStructure())
					{
						Sim.GetCellElementMutable(Col, Row).bFrozenSurface = 0;
						Env.SetWaterDepth(MutableField, Col, Row, FMath::Max(Env.GetWaterDepth(MutableField, Col, Row), 210.0f));
					}
				}
			}
		}
	}

	if (!bFoundDam)
	{
		// 无预设堤坝时保留上游注水入口，避开不可淹没的水工设施。
		const int32 MidX = MutableField.GridWidth / 2;
		for (int32 Y = 0; Y < FMath::Min(MutableField.GridHeight, 10); ++Y)
		{
			for (int32 X = FMath::Max(0, MidX - 6); X <= FMath::Min(MutableField.GridWidth - 1, MidX + 6); ++X)
			{
				if (!Sim.GetCellElement(X, Y).HasHydraulicStructure())
				{
					Sim.GetCellElementMutable(X, Y).bFrozenSurface = 0;
					Env.SetWaterDepth(MutableField, X, Y, Env.GetWaterDepth(MutableField, X, Y) + 240.0f);
				}
			}
		}
	}
	Env.RefreshHazardCosts(MutableField);

	Sim.AnnounceBanner(FText::FromString(TEXT("决堤放水 · 浊浪排空淹没低地！")), 2.8f);
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxCenterFire()
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	if (!Field.IsValidGrid())
	{
		return FReply::Handled();
	}
	const FVector2f Center2D = Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * (Field.CellSize * 0.5f);
	constexpr float FireRadius = 520.0f;
	if (!Sim.GetEnvironmentSimulator().Toggles.bEnableElements)
	{
		Sim.AnnounceBanner(FText::FromString(TEXT("点火需要启用元素演算")), 2.0f);
		return FReply::Handled();
	}
	const FVector2f DownwindDir = Sim.GetEnvironment().WindDirection.GetSafeNormal();
	Sim.ApplySurfaceElementCircle(Center2D + DownwindDir * 500.0f, 620.0f, EWSFBuiltinElementType::FlammableOil, 160);
	Sim.ApplySurfaceElementCircle(Center2D, FireRadius, EWSFBuiltinElementType::Fire, 110);
	// 地表反应可能立即熄火。只检查本次施加范围，避免其他区域的火焰造成误报。
	bool bBurning = false;
	const FIntPoint CenterCell = Field.WorldToCell(Center2D);
	const int32 Reach = FMath::CeilToInt(FireRadius / Field.CellSize);
	const int32 MaxY = FMath::Min(Field.GridHeight - 1, CenterCell.Y + Reach);
	const int32 MaxX = FMath::Min(Field.GridWidth - 1, CenterCell.X + Reach);
	for (int32 Y = FMath::Max(0, CenterCell.Y - Reach); Y <= MaxY && !bBurning; ++Y)
	{
		for (int32 X = FMath::Max(0, CenterCell.X - Reach); X <= MaxX; ++X)
		{
			const FWSFCellElementState& Cell = Sim.GetCellElement(X, Y);
			if (Cell.HasActiveElement() && Cell.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire)
				&& FVector2f::DistSquared(Field.CellToWorldCenter(X, Y), Center2D) <= FMath::Square(FireRadius))
			{
				bBurning = true;
				break;
			}
		}
	}
	Sim.AnnounceBanner(FText::FromString(bBurning ? TEXT("中路火起") : TEXT("中路未形成火势")), 2.6f);
	return FReply::Handled();
}

// 每个调节器只改对应读数，不代发军令，也不隐式联动其他规则。
FReply SWSFBattleTacticalOverlay::OnClickAdjustFireSpreadBoost(float Delta)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
		{
			Cfg->DownwindFireSpreadBoost = FMath::Clamp(Cfg->DownwindFireSpreadBoost + Delta, 1.0f, 6.0f);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus(float Delta, bool bRange)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
		{
			float& Bonus = bRange ? Cfg->HighGroundRangeBonusPerCliff : Cfg->HighGroundDamageBonusPerCliff;
			Bonus = FMath::Clamp(Bonus + Delta, 0.0f, bRange ? 0.85f : 0.75f);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickAdjustBraceResistance(float Delta)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
		{
			Cfg->GlobalBracingMassScale = FMath::Clamp(Cfg->GlobalBracingMassScale + Delta, 0.25f, 3.50f);
		}
	}
	return FReply::Handled();
}
