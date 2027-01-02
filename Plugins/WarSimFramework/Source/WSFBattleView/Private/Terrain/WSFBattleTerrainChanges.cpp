// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFBattleTerrainChanges.h"

#include "Elements/WSFElementReactionMatrix.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainChunkGrid.h"

namespace WSFBattleTerrainChanges
{
	/**
	 * 只读连续的逻辑格，避开逐顶点的障碍查询、动态网格寻址和着色。
	 * 比较原始字节而非哈希，保留很小的水位变化，未变化行不复制。结构体填充位至多导致多刷新。
	 */
	template<typename T>
	static bool UpdateRows(TArray<uint8>& Previous, TConstArrayView<T> Source, int32 Stride, FIntRect Rect)
	{
		static constexpr uint8 Zero[WSFTerrainChunkGrid::Side * sizeof(T)] = {};
		const int32 RowBytes = Rect.Width() * sizeof(T);
		bool bChanged = false;
		for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
		{
			const int32 Index = Y * Stride + Rect.Min.X;
			const int32 Offset = (Y - Rect.Min.Y) * RowBytes;
			const uint8* Old = Previous.IsEmpty() ? Zero : Previous.GetData() + Offset;
			const uint8* Row = reinterpret_cast<const uint8*>(Source.GetData() + Index);
			if (FMemory::Memcmp(Old, Row, RowBytes) == 0) { continue; }
			if (Previous.IsEmpty()) { Previous.SetNumZeroed(RowBytes * Rect.Height()); }
			FMemory::Memcpy(Previous.GetData() + Offset, Row, RowBytes);
			bChanged = true;
		}
		return bChanged;
	}
}

bool FWSFBattleTerrainChanges::Collect(const FWSFBattleSimulation& Sim, TConstArrayView<uint8> Styles,
	bool bRefreshAll, bool bMaterialWaves)
{
	using namespace WSFTerrainChunkGrid;
	using WSFBattleTerrainChanges::UpdateRows;
	const auto& Field = Sim.GetBattleField();
	const auto& Env = Sim.GetEnvironment();
	const auto& Layers = Sim.GetEnvironmentSimulator();
	const auto Water = Layers.GetWaterDepthCells();
	const auto Elements = Layers.GetElementCells();
	const TConstArrayView<double> Ice = Layers.GetWaterSeason().IceCm;
	const bool bSized = Water.Num() == Field.GetNumCells() && Elements.Num() == Field.GetNumCells();
	// 外部重置场地时环境图层可能尚未同步。尺寸恢复的首轮也用安全的逐格读取重新确认活动性。
	const bool bResyncLayers = !bSized || (!bLayersComplete && !Blocks.IsEmpty());
	bLayersComplete = bSized;
	const bool bNew = Blocks.IsEmpty();
	Size = Count(Field);
	if (bNew) { Blocks.SetNum(Size.X * Size.Y); }

	// 气象和地貌分类影响全场。只重算坡度屏障不会改变格心实体，实际形状变化才保守重查。
	bReviewView = VisibilityRevision != Sim.GetVisibilityRevision();
	VisibilityRevision = Sim.GetVisibilityRevision();
	const uint64 Illumination = Layers.WeatherSystem.GetIlluminationRevision();
	const bool bReadLight = Env.IsNightBattle() && (bNew || !bNight || IlluminationRevision != Illumination);
	IlluminationRevision = Illumination;
	bRefreshAll |= bNew || !bSized || Wetness != Env.AmbientWetness || Coldness != Env.AmbientColdness
		|| bNight != Env.IsNightBattle() || bDawn != Env.IsDawnWindow() || bDusk != Env.IsDuskWindow()
		|| ObstacleRevision != Sim.GetObstacleField().GetShapeRevision()
		|| PreviousStyles.Num() != Styles.Num() || FMemory::Memcmp(PreviousStyles.GetData(), Styles.GetData(), Styles.Num()) != 0;
	Wetness = Env.AmbientWetness;
	Coldness = Env.AmbientColdness;
	bNight = Env.IsNightBattle();
	bDawn = Env.IsDawnWindow();
	bDusk = Env.IsDuskWindow();
	ObstacleRevision = Sim.GetObstacleField().GetShapeRevision();
	PreviousStyles.Reset(Styles.Num());
	PreviousStyles.Append(Styles.GetData(), Styles.Num());

	bFieldChanged = bNew;
	bHasWater = false;
	bool bDirty = false;
	for (int32 I = 0; I < Blocks.Num(); ++I)
	{
		auto& Block = Blocks[I];
		const bool bWasWet = Block.bWet;
		Block.GroundMoves = Block.WaterMoves = Block.WaterTints = FIntRect(0, 0, 0, 0);
		const FIntPoint Min(I % Size.X * Side, I / Size.X * Side);
		const FIntRect Rect(Min.X, Min.Y, FMath::Min(Min.X + Side, Field.GridWidth), FMath::Min(Min.Y + Side, Field.GridHeight));
		const bool bField = UpdateRows<FWSFBattleCell>(Block.Cells, Field.Cells, Field.GridWidth, Rect);
		bool bLocal = bResyncLayers;
		if (bSized)
		{
			bLocal |= UpdateRows(Block.Water, Water, Field.GridWidth, Rect);
			bLocal |= UpdateRows(Block.Elements, Elements, Field.GridWidth, Rect);
		}
		// 纯冰保持静止。仅旧图液态水和燃烧格需要按动画节奏持续刷新，材质波纹交给着色器。
		if (bLocal)
		{
			Block.bFire = Block.bAnimated = Block.bWet = false;
			for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
			{
				for (int32 X = Rect.Min.X; X < Rect.Max.X; ++X)
				{
					const int32 Index = Field.GetCellIndex(X, Y);
					const auto& Element = Layers.GetCellElement(Index);
					const bool bLiquid = !Element.bFrozenSurface && Layers.GetWaterDepth(Index) > WetDepthThresholdCm;
					Block.bWet |= bLiquid || Element.bFrozenSurface;
					Block.bFire |= Element.HasActiveElement() && Element.ElementIndex == uint8(EWSFBuiltinElementType::Fire);
					Block.bAnimated |= (!bMaterialWaves && bLiquid) || Block.bFire;
				}
			}
		}
		if (bReadLight)
		{
			// 火把移动只更新光照快照，未必同时改变元素或地形修订号。
			int32 Local = 0;
			for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
			{
				for (int32 X = Rect.Min.X; X < Rect.Max.X; ++X, ++Local)
				{
					const float Value = Sim.GetCellLight(Field.GetCellIndex(X, Y));
					if (Block.Light.IsEmpty() && Value == 0.f) { continue; }
					if (Block.Light.IsEmpty()) { Block.Light.SetNumZeroed(Rect.Area()); }
					bLocal |= Value != Block.Light[Local];
					Block.Light[Local] = Value;
				}
			}
		}
		bHasWater |= Block.bWet;
		// 波纹在材质内运动。干区的薄水变化无需生成网格，岸边干格的高程变化仍会改变外延和流向。
		// 只改冰厚时不必更新碰撞、地形或元素。仅有水的块保存比较副本。
		const bool bTrackIce = bMaterialWaves && Block.bWet && Ice.Num() == Water.Num() && bSized;
		bool bIce = false;
		if (bTrackIce)
		{
			int32 K = 0;
			for (int32 Row = Rect.Min.Y; Row < Rect.Max.Y; ++Row)
			{
				for (int32 Col = Rect.Min.X; Col < Rect.Max.X; ++Col, ++K)
				{
					const uint8 Visible = IceTenths(Ice[Field.GetCellIndex(Col, Row)]);
					if (!Visible && Block.Ice.IsEmpty()) { continue; }
					if (Block.Ice.IsEmpty()) { Block.Ice.SetNumZeroed(Rect.Area()); }
					bIce |= Block.Ice[K] != Visible;
					Block.Ice[K] = Visible;
				}
			}
		}
		else if (!Block.Ice.IsEmpty()) { Block.Ice.Empty(); bIce = true; }
		Block.bWaterDirty = bField || bIce || ((bWasWet || Block.bWet) && (bLocal || bRefreshAll));
		bFieldChanged |= bField;
		Block.bGeometry = bNew || bField;
		Block.bPatchLevels = Block.bGeometry;
		Block.bRippleOnly = Block.bAnimated && !Block.bFire && !bRefreshAll && !bField && !bLocal;
		Block.bDirty = bRefreshAll || bField || bLocal || Block.bAnimated;
		bDirty |= Block.bDirty || bIce;
	}
	// 邻格坡度、鞍点分级及干坡下沉都依赖跨块的高度。只扩展原始变化块，不能逐圈传播。
	if (bFieldChanged && !bNew)
	{
		for (int32 I = 0; I < Blocks.Num(); ++I)
		{
			if (!Blocks[I].bGeometry) { continue; }
			const int32 X = I % Size.X, Y = I / Size.X;
			for (int32 Row = FMath::Max(0, Y - 1); Row <= FMath::Min(Size.Y - 1, Y + 1); ++Row)
			{
				for (int32 Col = FMath::Max(0, X - 1); Col <= FMath::Min(Size.X - 1, X + 1); ++Col)
				{
					auto& Neighbor = Blocks[Row * Size.X + Col];
					Neighbor.bPatchLevels = Neighbor.bDirty = true;
					Neighbor.bRippleOnly = false;
				}
			}
		}
	}
	return bDirty;
}
