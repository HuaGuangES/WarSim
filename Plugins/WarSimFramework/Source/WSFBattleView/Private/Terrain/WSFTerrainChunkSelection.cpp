// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Components/DynamicMeshComponent.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainRenderCache.h"

namespace WSFTerrainChunkGrid
{
	constexpr float PixelTolerance = 2.f;

	/** 默认材质把权重烘到顶点色。显著的权重过渡要保留格心，避免整条窄路恰好落在两个采样点之间。 */
	static bool HasPaintBoundary(const FWSFTerrainLayers& Layers, const FWSFBattleField25D& Field, FIntRect Tile)
	{
		if (Layers.MaskWidth <= 0 || Layers.MaskHeight <= 0) { return false; }
		auto Pixel = [](int32 Coord, int32 Cells, int32 Size)
		{
			return FMath::Clamp(int32(int64(Coord) * Size / Cells), 0, Size - 1);
		};
		const int32 X0 = Pixel(Tile.Min.X - 1, Field.GridWidth, Layers.MaskWidth);
		const int32 X1 = Pixel(Tile.Max.X, Field.GridWidth, Layers.MaskWidth);
		const int32 Y0 = Pixel(Tile.Min.Y - 1, Field.GridHeight, Layers.MaskHeight);
		const int32 Y1 = Pixel(Tile.Max.Y, Field.GridHeight, Layers.MaskHeight);
		auto Varies = [&](const TArray<FColor>& Pixels)
		{
			if (Pixels.IsEmpty() || Pixels.Num() != int64(Layers.MaskWidth) * Layers.MaskHeight) { return false; }
			const FColor Ref = Pixels[Y0 * Layers.MaskWidth + X0];
			for (int32 Y = Y0; Y <= Y1; ++Y)
			{
				for (int32 X = X0; X <= X1; ++X)
				{
					const FColor C = Pixels[Y * Layers.MaskWidth + X];
					if (FMath::Abs(C.R - Ref.R) > 64 || FMath::Abs(C.G - Ref.G) > 64
						|| FMath::Abs(C.B - Ref.B) > 64 || FMath::Abs(C.A - Ref.A) > 64) { return true; }
				}
			}
			return false;
		};
		return Varies(Layers.Weights0) || Varies(Layers.Weights1);
	}
}

void AWSFDynamicBattleTerrainActor::MeasureChunk(const FWSFBattleField25D& Field,
	const FWSFBattleSimulation* Simulation, FIntRect Tile, int32 Index)
{
	using namespace WSFTerrainChunkGrid;
	auto& Info = DisplayTiles[Index];
	Info.Low = MAX_flt;
	Info.High = -MAX_flt;
	Info.Coarsest = LastLevel;
	const auto* Base = Simulation ? GroundMeshComponent->GetMesh() : nullptr;
	const int32 W = Tile.Width(), H = Tile.Height();
	const int32 Stride = W + 1;
	// 首尾区间各可能多一个端点。借一块栈内缓存，各档复用相同的格心采样。
	float Z[(Side + 2) * (Side + 2)];
	float Xs[Side + 2], Ys[Side + 2];
	for (int32 X = 0; X <= W; ++X) { Xs[X] = GridCoord(Tile.Min.X + X, Field.GridWidth); }
	for (int32 Y = 0; Y <= H; ++Y) { Ys[Y] = GridCoord(Tile.Min.Y + Y, Field.GridHeight); }
	uint8 FirstSlot = 0;
	for (int32 Y = 0; Y <= H; ++Y)
	{
		const int32 CY = FMath::Clamp(Tile.Min.Y + Y - 1, 0, Field.GridHeight - 1);
		for (int32 X = 0; X <= W; ++X)
		{
			const int32 CX = FMath::Clamp(Tile.Min.X + X - 1, 0, Field.GridWidth - 1);
			const auto& Cell = Field.GetCell(CX, CY);
			const float Value = Base ? float(Base->GetVertex((CY + 1) * (Field.GridWidth + 2) + CX + 1).Z) : Cell.BaseHeight;
			Z[Y * Stride + X] = Value;
			Info.Low = FMath::Min(Info.Low, Value);
			Info.High = FMath::Max(Info.High, Value);
			const uint8 BaseSlot = bLogicalSurfacePreview ? Cell.TerrainPaletteIndex : Cell.VisualBase();
			if (X == 0 && Y == 0) { FirstSlot = BaseSlot; }
			if (BaseSlot != FirstSlot || Value != Cell.BaseHeight
				|| (Simulation && WetDetailCells.Num() == Field.GetNumCells() && WetDetailCells[Field.GetCellIndex(CX, CY)]))
			{
				Info.Coarsest = 1;
			}
		}
	}
	if (HasPaintBoundary(TerrainLayers, Field, Tile)) { Info.Coarsest = 1; }

	// 一格的双线性曲面与两个三角形之差在对角线中点达到最大，恰好是近景的采样点。
	float Saddle = 0.f;
	if (Info.Low != Info.High)
	{
		for (int32 Y = 0; Y < H; ++Y)
		{
			for (int32 X = 0; X < W; ++X)
			{
				const int32 A = Y * Stride + X;
				Saddle = FMath::Max(Saddle, FMath::Abs((Z[A] - Z[A + 1]) + (Z[A + Stride + 1] - Z[A + Stride])));
			}
		}
	}
	Info.ErrorCm[1] = .25f * Saddle;
	for (int32 L = 2; L <= LastLevel; ++L)
	{
		// 粗格和细格双线性曲面之差在每个细格内仍是双线性函数，绝对最大值必在格心端点。
		// 再计入粗格和近景各自三角化的鞍点误差，避免不等长尾段的对角线错位漏算。
		const int32 D = 1 << (L - 1);
		float MaxError = 0.f;
		for (int32 Y = 0; Y < H && Info.High != Info.Low; Y += D)
		{
			const int32 EndY = FMath::Min(Y + D, H);
			const float InvY = 1.f / (Ys[EndY] - Ys[Y]);
			for (int32 X = 0; X < W; X += D)
			{
				const int32 EndX = FMath::Min(X + D, W);
				const float InvX = 1.f / (Xs[EndX] - Xs[X]);
				const float A = Z[Y * Stride + X], B = Z[Y * Stride + EndX];
				const float C = Z[EndY * Stride + X], E = Z[EndY * Stride + EndX];
				const float CoarseSaddle = .25f * FMath::Abs((A - B) + (E - C));
				for (int32 Row = Y; Row <= EndY; ++Row)
				{
					const float V = (Ys[Row] - Ys[Y]) * InvY;
					for (int32 Col = X; Col <= EndX; ++Col)
					{
						const float U = (Xs[Col] - Xs[X]) * InvX;
						const float Height = FMath::BiLerp(A, B, C, E, U, V);
						MaxError = FMath::Max(MaxError, CoarseSaddle + FMath::Abs(Height - Z[Row * Stride + Col]));
					}
				}
			}
		}
		Info.ErrorCm[L] = FMath::Max(Info.ErrorCm[L - 1], MaxError + .25f * Info.ErrorCm[1]);
	}
	// 旧图按覆盖区域的残差极差估计附加误差。留出双线性采样边界，常量图不会假增误差。
	if (int64(TerrainLayers.DetailWidth) * TerrainLayers.DetailHeight == TerrainLayers.DetailCm.Num()
		&& !TerrainLayers.DetailCm.IsEmpty() && TerrainLayers.DetailWidth > 0)
	{
		const int32 Width = TerrainLayers.DetailWidth, Height = TerrainLayers.DetailHeight;
		const int32 X0 = FMath::Max(0, FMath::FloorToInt(Xs[0] / Field.GridWidth * Width - .5f));
		const int32 Y0 = FMath::Max(0, FMath::FloorToInt(Ys[0] / Field.GridHeight * Height - .5f));
		const int32 X1 = FMath::Min(Width - 1, FMath::CeilToInt(Xs[W] / Field.GridWidth * Width - .5f));
		const int32 Y1 = FMath::Min(Height - 1, FMath::CeilToInt(Ys[H] / Field.GridHeight * Height - .5f));
		float Min = MAX_flt, Max = -MAX_flt;
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			for (int32 X = X0; X <= X1; ++X)
			{
				const float Raw = TerrainLayers.DetailCm[Y * Width + X];
				const float Offset = FMath::Clamp(Raw, -TerrainLayers.DetailLimitCm, TerrainLayers.DetailLimitCm);
				Min = FMath::Min(Min, Offset);
				Max = FMath::Max(Max, Offset);
			}
		}
		if (Simulation && !WetDetailCells.IsEmpty()) { Min = FMath::Min(Min, WetLiftCm - SurfaceGapCm); }
		Info.Low += Min;
		Info.High += Max;
		Info.Coarsest = 1;
		for (int32 L = 1; L <= LastLevel; ++L) { Info.ErrorCm[L] += Max - Min; }
	}
	// 阈值只依赖格长和地面误差，移镜时复用，包括视锥外的保底块。
	// 屏幕尺寸与地形误差都能阻止降档。若相邻误差阈值几乎重合，直接沿用会在一次
	// 切换后立即跨向下一档，造成山脊跳变。仅向保留更多精度的方向分开阈值。
	for (int32 Next = 1; Next <= LastLevel; ++Next)
	{
		const float Scale = FMath::Max(Field.CellSize * (1 << (Next - 1)) / 12.f, Info.ErrorCm[Next] / PixelTolerance);
		// 1.4 略高于迟滞区间比 1.15 / 0.85，为两次过渡留下间隔，同时避免连续放大山峰的误差上限。
		Info.MergeScale[Next] = FMath::Max(Scale, 1.4f * Info.MergeScale[Next - 1]);
	}
}

TArray<uint8> AWSFDynamicBattleTerrainActor::SelectChunkLevels(const FWSFBattleField25D& Field,
	const FWSFBattleSimulation* Simulation, const FIntRect* Dirty, bool bAll)
{
	using namespace WSFTerrainChunkGrid;
	const FIntPoint Size = Count(Field);
	const int32 Num = DisplayTiles.Num();
	TArray<uint8> Desired;
	TArray<float> Priority;
	TArray<uint8> Coarsest;
	Coarsest.SetNumUninitialized(Num);
	Desired.SetNumUninitialized(Num);
	Priority.SetNumZeroed(Num);
	if (Simulation)
	{
		const auto& Units = Simulation->GetUnits();
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			if (!Units.bAlive[I]) { continue; }
			const FVector2f P = (Units.Pos2D[I] - Field.Origin2D) / Field.CellSize;
			const int32 Col = FMath::Clamp(int32(P.X + .5f) / Side, 0, Size.X - 1);
			const int32 Row = FMath::Clamp(int32(P.Y + .5f) / Side, 0, Size.Y - 1);
			Priority[Row * Size.X + Col] = 4.f;
		}
	}
	const FVector Forward = ChunkView.Forward.GetSafeNormal();
	const bool bOrtho = ChunkView.OrthoPixelsPerCm > 0.f;
	const bool bWaterGrid = Simulation && WaterMeshComponent->IsVisible();
	TerrainStats.Outside = TerrainStats.Deferred = TerrainStats.Predicted = 0;
	// 以最近两次镜头位移估计未来四步。瞬移直接使用新视野，旧方向的预测不应挤占新位置的数据。
	FVector Ahead = FVector::ZeroVector;
	bool bTeleport = true;
	const double SideCm = Side * double(Field.CellSize);
	{
		const FVector Travel = ChunkCamera - RenderCache->PreviousEye;
		if (RenderCache->bLastEye && Travel.SizeSquared() < .25 * SideCm * SideCm)
		{
			Ahead = Travel.GetClampedToMaxSize(.125 * SideCm) * 4.;
			bTeleport = false;
		}
		RenderCache->PreviousEye = ChunkCamera;
		RenderCache->bLastEye = true;
	}
#if WITH_DEV_AUTOMATION_TESTS
	TArray<float> PixelScales;
	PixelScales.Reserve(Num);
#endif
	for (int32 I = 0; I < Num; ++I)
	{
		const FIntRect Tile = WSFTerrainChunkGrid::Bounds(Field, Size, I);
		const bool bEdited = Dirty && Dirty->Intersect(Tile);
		auto& Info = DisplayTiles[I];
		if (bAll || bEdited || Info.bMeasure) { MeasureChunk(Field, Simulation, Tile, I); }
		auto WorldPoint = [&](FIntPoint P, float Z)
		{
			return FVector(Field.Origin2D.X + double(GridCoord(P.X, Field.GridWidth)) * Field.CellSize,
				Field.Origin2D.Y + double(GridCoord(P.Y, Field.GridHeight)) * Field.CellSize, Z);
		};
		const FBox Box(WorldPoint(Tile.Min, Info.Low), WorldPoint(Tile.Max, Info.High));
		const FVector Delta = Box.GetCenter() - ChunkCamera;
		const FVector Extent = Box.GetExtent();
		const double Distance = FMath::Sqrt(Box.ComputeSquaredDistanceToPoint(ChunkCamera));
		const double CenterZ = Delta.Dot(Forward);
		const double RadiusZ = Extent.Dot(Forward.GetAbs());
		const double Nearest = CenterZ - RadiusZ;
		// 明确处于视锥外时仍保留一圈低精度缓冲，避免转动相机就丢失整个块。
		const double ScreenRadius = ChunkView.HalfDiagonalPixels * (bOrtho ? 1. / ChunkView.OrthoPixelsPerCm
			: FMath::Max(0., CenterZ + RadiusZ) / ChunkView.FocalPixels);
		// 从视锥外移入时提前准备，移出时多保留一条缓冲带。极小的摇镜不会反复重建边缘块。
		const double Pad = Info.bOutside ? .04 : .20;
		const bool bOutside = !Forward.IsNearlyZero() && ChunkView.HalfDiagonalPixels > 0.f
			&& ((!bOrtho && CenterZ + RadiusZ < -Pad * Extent.Size())
				|| (Delta - CenterZ * Forward).Size() > (ScreenRadius + Extent.Size()) * (1. + Pad));
		Info.bOutside = bOutside;
		Info.bPredicted = false;
		Info.bDeferred = false;
		TerrainStats.Outside += bOutside;
		if (bOutside && !Ahead.IsNearlyZero() && Size.X * Size.Y > 1)
		{
			const FVector Next = Delta - Ahead;
			const double NextZ = Next.Dot(Forward);
			const double Range = ChunkView.HalfDiagonalPixels * (bOrtho ? 1. / ChunkView.OrthoPixelsPerCm
				: FMath::Max(0., NextZ + RadiusZ) / ChunkView.FocalPixels);
			Info.bPredicted = (bOrtho || NextZ + RadiusZ >= 0.)
				&& (Next - NextZ * Forward).Size() <= (Range + Extent.Size()) * 1.04;
			TerrainStats.Predicted += Info.bPredicted;
		}
		const double Depth = Forward.IsNearlyZero() ? Distance : FMath::Max(Nearest, Distance * .35);
		const float Pixels = bOutside && !Info.bPredicted ? 0.f : bOrtho ? ChunkView.OrthoPixelsPerCm
			: float(ChunkView.FocalPixels / FMath::Max(1., Depth));
		const float CellPixels = Pixels * Field.CellSize;
		// 可见水网会铺满整块地图。远处干坡的误差也不能超过水网预留下沉量。
		// 保护档是预算回退的起点，不能为了近处 L0 挤掉岸线、道路或旧图必需的格心。
		Coarsest[I] = Info.Coarsest;
		while (bWaterGrid && Coarsest[I] > 1 && Info.ErrorCm[Coarsest[I]] > -DryOffsetCm - SurfaceGapCm)
		{
			--Coarsest[I];
		}
		// 未命中预测的离屏块直接从保护档开始。邻块约束、真实编辑和预算仍由同一轮协调。
		uint8 L = Pixels > 0.f ? 0 : Coarsest[I];
		for (uint8 Next = L + 1; Next <= Coarsest[I]; ++Next)
		{
			// 迟滞仅作用于已提交档位。初次建图用中心阈值，拉远须更小，拉近须更大。
			const float Factor = ChunkLevels.IsEmpty() ? 1.f : ChunkLevels[I] < Next ? .85f : 1.15f;
			if (Pixels * Info.MergeScale[Next] > Factor) { break; }
			L = Next;
		}
		Info.PixelsPerCm = Pixels;
		Info.AllowedLevel = Coarsest[I];
		// 刚出屏的块可继续沿用已经提交的网格。只延后近邻缓冲带内的纯视图降档；
		// 不积压高度、笔刷、碰撞或地表变更。离开缓冲带、跳转、预算不足时允许立即降级。
		if (!bTeleport && bOutside && !Info.bPredicted && Num > 1 && !bAll && !bEdited
			&& !ChangedChunks[I] && ChunkLevels.IsValidIndex(I) && L > ChunkLevels[I]
			&& Distance < 2.25 * SideCm && CenterZ + RadiusZ > -.5 * SideCm
			&& (Delta - CenterZ * Forward).Size() < ScreenRadius + Extent.Size() + .5 * SideCm)
		{
			Info.bDeferred = true;
			++TerrainStats.Deferred;
			L = ChunkLevels[I];
		}
		Desired[I] = L;
		// 同等屏幕误差时优先正在编辑和有单位落脚的分块，视锥外保底块最后分配。
		Priority[I] += (bEdited ? 8.f : 0.f) + (bOutside ? (Info.bPredicted ? 6.f : 0.f) : 16.f)
			+ FMath::Min(3.f, .1f * CellPixels + .25f * Pixels * Info.ErrorCm[LastLevel])
			+ float(Field.CellSize / (Distance + Field.CellSize));
#if WITH_DEV_AUTOMATION_TESTS
		PixelScales.Add(Pixels);
#endif
	}
	auto Levels = FitLevels(Field, Desired, Priority, WSFBattleGroundPatch::MeshTriangleBudget, Coarsest);
#if WITH_DEV_AUTOMATION_TESTS
	DisplayOverTargetCount = 0;
	for (int32 I = 0; I < Levels.Num(); ++I)
	{
		DisplayBudgetRejects += Levels[I] > Desired[I];
		DisplayOverTargetCount += PixelScales[I] * DisplayTiles[I].ErrorCm[Levels[I]] > PixelTolerance;
	}
#endif
	return Levels;
}
