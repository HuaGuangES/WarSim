// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Battle/WSFBattleScenario.h"
#include "Data/WSFTroopTypes.h"
#include "Debug/WSFSandboxNavigation.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFMarchReadout.h
 * @brief 在一帧内只读场景当前军令、地表与通行参数，避免重开后保留旧地表、通行组或成员引用。
 */
namespace WSFMarchSandbox
{
	struct FReadout
	{
		const AWSFBattleScenario& Scenario;
		const UWSFBattleWorldSubsystem& Battle;
		const FWSFBattleField25D& Field;
		WSFSandboxNavigation::FFlowView Navigation;

		explicit FReadout(const AWSFBattleScenario& InScenario)
			: Scenario(InScenario)
			, Battle(*InScenario.GetBattle())
			, Field(Battle.GetSimulation().GetBattleField())
			, Navigation(Battle.GetSimulation(), InScenario.GetPrimarySquad())
		{
		}

		/** 兵种表的本地化名称优先，允许新建表行还未填写显示名。 */
		FString TroopLabel(FName Name) const
		{
			const auto* Table = Scenario.GetActivePreset()->TroopTable.Get();
			const auto* Row = Table ? Table->FindRow<FWSFTroopTableRow>(Name, TEXT("WSFMarchSandbox"), false) : nullptr;
			return Row && !Row->DisplayName.IsEmpty() ? Row->DisplayName.ToString() : Name.ToString();
		}

		float GroundCost(FIntPoint Cell) const
		{
			bool bPassable = false;
			return Navigation.Costs.EvaluateCellCost(Field, Field.GetCellIndex(Cell), bPassable);
		}

		FString TerrainName(int32 Index) const
		{
			const auto& Palette = Navigation.Simulation.GetTerrainPalette();
			return Palette.IsValidIndex(Index) && Palette[Index] ? Palette[Index]->DisplayName.ToString() : TEXT("未指定");
		}

		FString GroundName(FIntPoint Cell) const
		{
			return TerrainName(Field.GetCell(Cell).TerrainPaletteIndex);
		}

		float SlopeDegrees(FVector2f Point) const
		{
			return FMath::RadiansToDegrees(FMath::Atan(Field.SampleSlopeGradient(Point).Size()));
		}

		/** 判断采样点沿最陡格边能否爬坡。全程是否可达仍须查看实际路线，门体不影响地表读数。 */
		bool CanClimb(FVector2f Point) const
		{
			const FIntPoint Cell = Field.WorldToCell(Point);
			const FVector2f Gradient = Field.SampleSlopeGradient(Point);
			const FIntPoint Offset = FMath::Abs(Gradient.X) >= FMath::Abs(Gradient.Y)
				? FIntPoint(Gradient.X >= 0 ? 1 : -1, 0) : FIntPoint(0, Gradient.Y >= 0 ? 1 : -1);
			const FIntPoint Next = Field.IsValidCell(Cell + Offset) ? Cell + Offset : Cell - Offset;
			return Navigation.Costs.CanTraverseSlopeBetweenCells(Field, Cell.X, Cell.Y, Next.X, Next.Y,
				Navigation.Body.MaxClimbHeightDelta);
		}
	};
}
