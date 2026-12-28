// Copyright WarSim Team. All Rights Reserved.

#include "Navigation/WSFFlowField25D.h"

#include "BattleField/WSFObstacleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Navigation/WSFFlowFieldInternal.h"
#include "HAL/UnrealMemory.h"
#include "Navigation/WSFIndexedCellHeap.h"

/** 以当前高度场和单位通行参数生成积分和方向。查询阶段只读取生成结果。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/**
 * 仅在一次 GenerateFlowField 内借用流场缓冲。代价、邻接和方向生成沿用同一份地表配置与形状索引。
 * 数组仍由流场持有，工作区只保留本次查询需要的视图，不能跨帧复用。
 */
struct FWSFFlowField25D::FGeneration
{
	FWSFFlowField25D& Result;
	const FWSFBattleField25D& Field;
	const FWSFFlowFieldCostParams& CostParams;
	WSFNavigation::FFlowCellHeap& OpenSet;
	float* CostData;
	const FWSFBattleCell* CellData = Field.Cells.GetData();
	const int32 Width = Field.GridWidth;
	const int32 Height = Field.GridHeight;
	const int32 NumCells = Width * Height;
	const int32 ClearanceK = Result.ActiveClearanceCells;
	const int32 MaxAnchorX = Width - ClearanceK;
	const int32 MaxAnchorY = Height - ClearanceK;
	static constexpr float ReachableThreshold = UnreachableCost * 0.5f;
	const float* ActiveFootprintCosts = nullptr;
	const uint8* NearShape = nullptr;
	bool bHasShapes = false;

	// 前四项为正交邻居。代价传播和方向生成必须保持相同的邻居次序，最陡下降率相等时取先遇到的方向。
	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	static constexpr float NeighborStepDist[8] =
	{
		1.0f, 1.0f, 1.0f, 1.0f,
		1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f
	};

	// 检查大足迹内部的格边，以及平移时每个成员格实际跨越的边。先判坡度，再按原通道检测形状。
	bool CanCrossCellEdge(int32 FromX, int32 FromY, int32 ToX, int32 ToY) const
	{
		if (!CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(
			Field, FromX, FromY, ToX, ToY, CostParams.MaxClimbHeightDelta))
		{
			return false;
		}
		return !CostParams.ObstacleField || !CostParams.ObstacleField->IsCellStepBlockedByShapes(
			Field, FromX, FromY, ToX, ToY, CostParams.ObstacleProbeRadius,
			CostParams.UnitBottomClearance, CostParams.UnitBodyHeight, CostParams.ObstacleBlockingLayerMask);
	}

	void BuildFootprintCosts()
	{
		float* RESTRICT SingleCosts = Result.ScratchSingleCellCosts.GetData();
		// 单格代价只算一次，反向扩展和足迹聚合共用结果。
		for (int32 CY = 0; CY < Height; ++CY)
		{
			const int32 RowOffset = CY * Width;
			for (int32 CX = 0; CX < Width; ++CX)
			{
				bool bPassable = false;
				SingleCosts[RowOffset + CX] = EvaluateCellBaseCostMultiplier(Field, CX, CY, CostParams, bPassable);
			}
		}

		// 多格足迹取最慢格的代价。任何一条内部格边不连通，整个锚点都不可达。
		ActiveFootprintCosts = SingleCosts;
		if (ClearanceK == 1)
		{
			return;
		}
		Result.ScratchFootprintCosts.SetNumUninitialized(NumCells, EAllowShrinking::No);
		float* RESTRICT FootCosts = Result.ScratchFootprintCosts.GetData();

		for (int32 FY = 0; FY < Height; ++FY)
		{
			const int32 RowOffset = FY * Width;
			for (int32 FX = 0; FX < Width; ++FX)
			{
				const int32 AnchorIdx = RowOffset + FX;
				if (FX + ClearanceK > Width || FY + ClearanceK > Height)
				{
					FootCosts[AnchorIdx] = UnreachableCost;
					continue;
				}

				bool bFootprintValid = true;
				float MaxSubCellCost = 0.0f;

				for (int32 SubY = 0; SubY < ClearanceK && bFootprintValid; ++SubY)
				{
					const int32 CY = FY + SubY;
					for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
					{
						const int32 CX = FX + SubX;
						const float SubCost = SingleCosts[CY * Width + CX];
						if (SubCost >= ReachableThreshold)
						{
							bFootprintValid = false;
							break;
						}
						if ((SubX > 0 && !CanCrossCellEdge(CX - 1, CY, CX, CY))
							|| (SubY > 0 && !CanCrossCellEdge(CX, CY - 1, CX, CY)))
						{
							bFootprintValid = false;
							break;
						}
						MaxSubCellCost = FMath::Max(MaxSubCellCost, SubCost);
					}
				}

				FootCosts[AnchorIdx] = bFootprintValid ? MaxSubCellCost : UnreachableCost;
			}
		}

		ActiveFootprintCosts = FootCosts;
	}

	void PrepareShapeQueries()
	{
		bHasShapes = CostParams.ObstacleField && CostParams.ObstacleField->HasActiveShapeLayers(CostParams.ObstacleBlockingLayerMask);
		// 半径不超过半格时，相邻格心间任意直线的形状查询最多覆盖起点周围九格。
		// 逐行桶偏移单调，相等即整段为空。只排除空桶，绝不由格心可站立推断跨格可达。
		// 大体型、复合足迹和未同步的场继续使用完整扫掠。
		if (bHasShapes && ClearanceK == 1 && CostParams.ObstacleField->IsSynchronizedWithField(Field)
			&& CostParams.ObstacleProbeRadius <= 0.5f * CostParams.ObstacleField->CellSize)
		{
			const int32* Offsets = CostParams.ObstacleField->ShapeCellOffsets.GetData();
			Result.ScratchShapeNeighbors.SetNumUninitialized(NumCells, EAllowShrinking::No);
			for (int32 Y = 0; Y < Height; ++Y)
			{
				const int32 Row = Y * Width;
				const int32 Above = FMath::Max(0, Row - Width);
				const int32 Below = FMath::Min(NumCells - Width, Row + Width);
				for (int32 X = 0; X < Width; ++X)
				{
					const int32 L = FMath::Max(0, X - 1);
					const int32 R = FMath::Min(Width, X + 2);
					Result.ScratchShapeNeighbors[Row + X] = Offsets[Row + L] != Offsets[Row + R]
						|| Offsets[Above + L] != Offsets[Above + R] || Offsets[Below + L] != Offsets[Below + R];
				}
			}
			NearShape = Result.ScratchShapeNeighbors.GetData();
		}
	}

	// 验证从一个足迹锚点移至另一个锚点时的坡度与扫掠。此处的方向是单位实际移动方向。
	bool CanStepFootprint(int32 FromFX, int32 FromFY, int32 ToFX, int32 ToFY) const
	{
		if (ClearanceK == 1)
		{
			// 调用处已经筛过边界和单格代价。同高相邻格必然通过坡度检查，无需为每条边重复解算抓地力。
			if (CellData[FromFY * Width + FromFX].BaseHeight != CellData[ToFY * Width + ToFX].BaseHeight
				&& !CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, FromFX, FromFY, ToFX, ToFY, CostParams.MaxClimbHeightDelta))
			{
				return false;
			}
			if (bHasShapes && (!NearShape || NearShape[FromFY * Width + FromFX])
				&& CostParams.ObstacleField->IsCellStepBlockedByShapes(
					Field,
					FromFX,
					FromFY,
					ToFX,
					ToFY,
					CostParams.ObstacleProbeRadius,
					CostParams.UnitBottomClearance,
					CostParams.UnitBodyHeight,
					CostParams.ObstacleBlockingLayerMask))
			{
				return false;
			}
			return true;
		}

		for (int32 SubY = 0; SubY < ClearanceK; ++SubY)
		{
			for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
			{
				if (!CanCrossCellEdge(FromFX + SubX, FromFY + SubY, ToFX + SubX, ToFY + SubY))
				{
					return false;
				}
			}
		}
		return true;
	}

	float SampleFootprintMeanHeight(int32 FX, int32 FY) const
	{
		if (ClearanceK == 1)
		{
			return CellData[FY * Width + FX].BaseHeight;
		}
		float SumH = 0.0f;
		for (int32 SubY = 0; SubY < ClearanceK; ++SubY)
		{
			const int32 RowOff = (FY + SubY) * Width;
			for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
			{
				SumH += CellData[RowOff + FX + SubX].BaseHeight;
			}
		}
		return SumH / static_cast<float>(ClearanceK * ClearanceK);
	}

	// 优先使用覆盖目标中心的足迹。中心锚点受阻时，按行枚举能覆盖目标格的合法锚点。
	void SeedGoals(TConstArrayView<FIntPoint> GoalCells)
	{
		auto TrySeedAnchor = [&](int32 FX, int32 FY) -> bool
		{
			if (FX < 0 || FX + ClearanceK > Width || FY < 0 || FY + ClearanceK > Height)
			{
				return false;
			}
			const int32 AnchorIndex = FY * Width + FX;
			if (ActiveFootprintCosts[AnchorIndex] >= ReachableThreshold)
			{
				return false;
			}
			if (CostData[AnchorIndex] > 0.0f)
			{
				CostData[AnchorIndex] = 0.0f;
				OpenSet.PushOrDecrease(AnchorIndex);
			}
			return true;
		};

		for (const FIntPoint& GoalCoord : GoalCells)
		{
			if (!Field.IsValidCell(GoalCoord))
			{
				continue;
			}

			if (ClearanceK == 1)
			{
				TrySeedAnchor(GoalCoord.X, GoalCoord.Y);
			}
			else
			{
				const int32 HalfOffset = (ClearanceK - 1) / 2;
				if (!TrySeedAnchor(GoalCoord.X - HalfOffset, GoalCoord.Y - HalfOffset))
				{
					for (int32 FY = GoalCoord.Y - ClearanceK + 1; FY <= GoalCoord.Y; ++FY)
					{
						for (int32 FX = GoalCoord.X - ClearanceK + 1; FX <= GoalCoord.X; ++FX)
						{
							TrySeedAnchor(FX, FY);
						}
					}
				}
			}
		}
	}

	// 从目标向外做反向 Dijkstra，积分写回邻居，通行判定和上、下坡代价按邻居通往当前格的方向计算。
	void PropagateCosts()
	{
		const float InvCellSize = 1.0f / Field.CellSize;
		while (!OpenSet.IsEmpty())
		{
			const int32 CurrIndex = OpenSet.PopMin();

			const float CurrCost = CostData[CurrIndex];
			const int32 CurrX = CurrIndex % Width;
			const int32 CurrY = CurrIndex / Width;
			const float CurrBaseMultiplier = ActiveFootprintCosts[CurrIndex];
			const float CurrElevation = SampleFootprintMeanHeight(CurrX, CurrY);

			for (int32 Dir = 0; Dir < 8; ++Dir)
			{
				const int32 DX = NeighborDX[Dir];
				const int32 DY = NeighborDY[Dir];
				const int32 NX = CurrX + DX;
				const int32 NY = CurrY + DY;

				if (NX < 0 || NX > MaxAnchorX || NY < 0 || NY > MaxAnchorY)
				{
					continue;
				}

				const int32 NeighborIndex = NY * Width + NX;
				if (OpenSet.IsClosed(NeighborIndex))
				{
					continue;
				}

				const float NeighborBaseMultiplier = ActiveFootprintCosts[NeighborIndex];
				if (NeighborBaseMultiplier >= ReachableThreshold)
				{
					continue;
				}

				// 单位实际行进方向：从 Neighbor (NX, NY) 走向 Curr (CurrX, CurrY)
				if (!CanStepFootprint(NX, NY, CurrX, CurrY))
				{
					continue;
				}

				// 防止切角。沿实际前进方向，经任一侧翼正交绕行都必须可达。
				if (Dir >= 4)
				{
					const int32 FlankAX = CurrX + DX;
					const int32 FlankAY = CurrY;
					const int32 FlankBX = CurrX;
					const int32 FlankBY = CurrY + DY;

					const int32 FlankAIdx = FlankAY * Width + FlankAX;
					const int32 FlankBIdx = FlankBY * Width + FlankBX;

					if (ActiveFootprintCosts[FlankAIdx] >= ReachableThreshold
						|| ActiveFootprintCosts[FlankBIdx] >= ReachableThreshold
						|| !CanStepFootprint(NX, NY, FlankAX, FlankAY)
						|| !CanStepFootprint(FlankAX, FlankAY, CurrX, CurrY)
						|| !CanStepFootprint(NX, NY, FlankBX, FlankBY)
						|| !CanStepFootprint(FlankBX, FlankBY, CurrX, CurrY))
					{
						continue;
					}
				}

				const float StepCellsDist = NeighborStepDist[Dir];
				const float NeighborElevation = SampleFootprintMeanHeight(NX, NY);
				const float HeightGain = CurrElevation - NeighborElevation;

				float SlopePenalty = 0.0f;
				if (HeightGain > 0.0f && CostParams.TerrainCosts.UphillSlopePenaltyScale > 0.0f)
				{
					const float SlopeRiseOverRun = (HeightGain * InvCellSize) / StepCellsDist;
					SlopePenalty = SlopeRiseOverRun * CostParams.TerrainCosts.UphillSlopePenaltyScale;
				}
				else if (HeightGain < 0.0f && CostParams.TerrainCosts.DownhillSlopePenaltyScale > 0.0f)
				{
					const float SlopeDropOverRun = ((-HeightGain) * InvCellSize) / StepCellsDist;
					SlopePenalty = SlopeDropOverRun * CostParams.TerrainCosts.DownhillSlopePenaltyScale;
				}

				const float StepCost = StepCellsDist * (0.5f * (CurrBaseMultiplier + NeighborBaseMultiplier) + SlopePenalty);
				const float CandidateCost = CurrCost + StepCost;

				if (CandidateCost < CostData[NeighborIndex])
				{
					CostData[NeighborIndex] = CandidateCost;
					OpenSet.PushOrDecrease(NeighborIndex);
				}
			}
		}
	}

	// 正交方向和 45° 对角方向已由邻接检测覆盖。其余角度的梯度可能恰好扫过两条
	// 合法连线之间的细障碍，按足迹逐格检查到主轴下一格中心线为止的实际扫掠。
	bool IsSteeringCorridorClear(int32 FX, int32 FY, FVector2f Steering) const
	{
		const float AbsX = FMath::Abs(Steering.X);
		const float AbsY = FMath::Abs(Steering.Y);
		if (!CostParams.ObstacleField || CostParams.ObstacleField->GetNumObstacles() == 0
			|| AbsX == 0.0f || AbsY == 0.0f || AbsX == AbsY)
		{
			return true;
		}

		const FWSFMovementBodySpec Probe = WSFFlowFieldInternal::MakeFlowProbe(CostParams);
		const FVector2f Step = Steering * (Field.CellSize / FMath::Max(AbsX, AbsY));
		for (int32 SubY = 0; SubY < ClearanceK; ++SubY)
		{
			for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
			{
				const FVector2f Start = Field.CellToWorldCenter(FX + SubX, FY + SubY);
				if (!CostParams.ObstacleField->IsCorridorClear(Field, Start, Start + Step, Probe))
				{
					return false;
				}
			}
		}
		return true;
	}

	// 积分全部稳定后才生成方向，避免读取仍会被降权的邻格。
	void BuildDirections() const
	{
		FVector2f* RESTRICT FlowData = Result.FlowVectors.GetData();
		for (int32 Y = 0; Y <= MaxAnchorY; ++Y)
		{
			const int32 RowOffset = Y * Width;
			for (int32 X = 0; X <= MaxAnchorX; ++X)
			{
				const int32 CenterIndex = RowOffset + X;
				const float CenterCost = CostData[CenterIndex];

				if (CenterCost <= 0.0f || CenterCost >= ReachableThreshold)
				{
					FlowData[CenterIndex] = FVector2f::ZeroVector;
					continue;
				}

				auto EvalOrthoNeighbor = [&](int32 OrthoX, int32 OrthoY, bool& bOutTraversable) -> float
				{
					if (OrthoX < 0 || OrthoX > MaxAnchorX || OrthoY < 0 || OrthoY > MaxAnchorY)
					{
						bOutTraversable = false;
						return CenterCost;
					}
					const int32 OrthoIndex = OrthoY * Width + OrthoX;
					const float OrthoCost = CostData[OrthoIndex];
					if (OrthoCost >= ReachableThreshold || !CanStepFootprint(X, Y, OrthoX, OrthoY))
					{
						bOutTraversable = false;
						return CenterCost;
					}
					bOutTraversable = true;
					return OrthoCost;
				};

				bool bCanRight = false;
				bool bCanLeft = false;
				bool bCanUp = false;
				bool bCanDown = false;

				const float RightCost = EvalOrthoNeighbor(X + 1, Y, bCanRight);
				const float LeftCost = EvalOrthoNeighbor(X - 1, Y, bCanLeft);
				const float UpCost = EvalOrthoNeighbor(X, Y + 1, bCanUp);
				const float DownCost = EvalOrthoNeighbor(X, Y - 1, bCanDown);

				float GradX = LeftCost - RightCost;
				float GradY = DownCost - UpCost;

				// 防贴墙方向钳制：严禁中心差分分量推向不可通行的正交墙壁/悬崖方向
				if (!bCanRight && GradX > 0.0f) { GradX = 0.0f; }
				if (!bCanLeft  && GradX < 0.0f) { GradX = 0.0f; }
				if (!bCanUp    && GradY > 0.0f) { GradY = 0.0f; }
				if (!bCanDown  && GradY < 0.0f) { GradY = 0.0f; }

				// 同步检索 8 邻域最速合法下降方向（处理仅对角出口或局部鞍点）
				float BestDescentDelta = 0.0f;
				FVector2f BestNeighborDir = FVector2f::ZeroVector;
				// 两条正交边均可走，不代表其合成方向可走。复用下方通过侧翼和步进
				// 校验的下降邻居，只有对应象限的对角边也合法时才接纳双轴梯度。
				bool bSteeringAllowed = GradX == 0.0f || GradY == 0.0f;

				for (int32 Dir = 0; Dir < 8; ++Dir)
				{
					const int32 DX = NeighborDX[Dir];
					const int32 DY = NeighborDY[Dir];
					const int32 NX = X + DX;
					const int32 NY = Y + DY;
					if (NX < 0 || NX > MaxAnchorX || NY < 0 || NY > MaxAnchorY)
					{
						continue;
					}

					const int32 NeighborIndex = NY * Width + NX;
					const float NeighborCost = CostData[NeighborIndex];
					if (NeighborCost >= CenterCost || !CanStepFootprint(X, Y, NX, NY))
					{
						continue;
					}

					if (Dir >= 4)
					{
						const int32 FlankAX = X + DX;
						const int32 FlankAY = Y;
						const int32 FlankBX = X;
						const int32 FlankBY = Y + DY;
						const int32 FlankAIndex = FlankAY * Width + FlankAX;
						const int32 FlankBIndex = FlankBY * Width + FlankBX;

						if (CostData[FlankAIndex] >= ReachableThreshold || CostData[FlankBIndex] >= ReachableThreshold
							|| !CanStepFootprint(X, Y, FlankAX, FlankAY)
							|| !CanStepFootprint(FlankAX, FlankAY, NX, NY)
							|| !CanStepFootprint(X, Y, FlankBX, FlankBY)
							|| !CanStepFootprint(FlankBX, FlankBY, NX, NY))
						{
							continue;
						}
						if (GradX * DX > 0.0f && GradY * DY > 0.0f)
						{
							bSteeringAllowed = true;
						}
					}

					const float InvDist = 1.0f / NeighborStepDist[Dir];
					const float DescentRate = (CenterCost - NeighborCost) * InvDist;
					if (DescentRate > BestDescentDelta)
					{
						BestDescentDelta = DescentRate;
						BestNeighborDir = FVector2f(static_cast<float>(DX) * InvDist, static_cast<float>(DY) * InvDist);
					}
				}

				const FVector2f Steering(GradX, GradY);
				const float SteeringLenSq = Steering.SizeSquared();
				if (bSteeringAllowed && SteeringLenSq > KINDA_SMALL_NUMBER
					&& FVector2f::DotProduct(Steering, BestNeighborDir) > 0.0f
					&& IsSteeringCorridorClear(X, Y, Steering))
				{
					FlowData[CenterIndex] = WSFFlowFieldInternal::NormalizeDeterministic2D(Steering);
				}
				else
				{
					FlowData[CenterIndex] = BestNeighborDir;
				}
			}
		}
	}
};

void FWSFFlowField25D::GenerateFlowField(
	const FWSFBattleField25D& Field,
	TConstArrayView<FIntPoint> GoalCells,
	const FWSFFlowFieldCostParams& CostParams)
{
	if (!Field.IsValidGrid())
	{
		Reset();
		return;
	}

	GridWidth = Field.GridWidth;
	GridHeight = Field.GridHeight;
	ActiveClearanceCells = FMath::Clamp(CostParams.RequiredClearanceCells, 1, FMath::Max(1, FMath::Min(GridWidth, GridHeight)));
	ActiveMaxClimbHeightDelta = CostParams.MaxClimbHeightDelta;
	if (!CostParams.TerrainCosts.PaletteMaxClimbScales.IsEmpty())
	{
		const int32 NumScales = CostParams.TerrainCosts.PaletteMaxClimbScales.Num();
		ActivePaletteClimbScales.SetNumUninitialized(NumScales, EAllowShrinking::No);
		FMemory::Memcpy(ActivePaletteClimbScales.GetData(), CostParams.TerrainCosts.PaletteMaxClimbScales.GetData(), sizeof(float) * static_cast<SIZE_T>(NumScales));
	}
	else
	{
		ActivePaletteClimbScales.Reset();
	}
	const int32 NumCells = GridWidth * GridHeight;

	IntegrationCost.SetNumUninitialized(NumCells, EAllowShrinking::No);
	FlowVectors.SetNumUninitialized(NumCells, EAllowShrinking::No);
	ScratchSingleCellCosts.SetNumUninitialized(NumCells, EAllowShrinking::No);
	FMemory::Memzero(FlowVectors.GetData(), sizeof(FVector2f) * static_cast<SIZE_T>(NumCells));

	float* RESTRICT CostData = IntegrationCost.GetData();
	WSFNavigation::FFlowCellHeap OpenSet(OpenHeapCellIndices, CellHeapPositions, NumCells, {CostData});
	for (int32 Index = 0; Index < NumCells; ++Index)
	{
		CostData[Index] = UnreachableCost;
	}

	if (GoalCells.IsEmpty())
	{
		return;
	}

	FGeneration Generation{*this, Field, CostParams, OpenSet, CostData};
	Generation.BuildFootprintCosts();
	Generation.PrepareShapeQueries();
	Generation.SeedGoals(GoalCells);
	Generation.PropagateCosts();
	Generation.BuildDirections();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
