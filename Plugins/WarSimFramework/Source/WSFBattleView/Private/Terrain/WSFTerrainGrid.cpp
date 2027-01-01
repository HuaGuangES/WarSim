// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainRenderCache.h"

/**
 * 规则拓扑以整数半区间刻度描述，不依赖块号、原点、高度和首尾半格。
 * 两层共享编号分别表示网格点、扇心。索引生成和单点贴地使用同一套格内剖分规则。
 */
namespace WSFTerrainGridImpl
{
	using FGrid = FWSFTerrainGrid;
	static_assert(2 * (WSFTerrainChunkGrid::Side + 1) + 1 == FGrid::MasterStride);

	static uint16 Id(int32 X, int32 Y, bool bCenter = false)
	{
		return uint16(X + FGrid::MasterStride * Y + (bCenter ? FGrid::MasterPlane : 0));
	}

	/** 只有半步落在本段内部时才补点。长度不足一整步的尾段也按真实端点判定。 */
	static uint8 SplitMask(const FGrid& Grid, int32 X, int32 Y, int32 Step)
	{
		if (!Grid.Mask) { return 0; }
		const int32 EndX = 2 * Grid.Size.X, EndY = 2 * Grid.Size.Y;
		const int32 SplitY = Y + Step / 2 < EndY ? ((X == 0 ? 1 : 0) | (X + Step >= EndX ? 2 : 0)) : 0;
		const int32 SplitX = X + Step / 2 < EndX ? ((Y == 0 ? 4 : 0) | (Y + Step >= EndY ? 8 : 0)) : 0;
		return uint8(Grid.Mask & (SplitX | SplitY));
	}

	/** 一个格子至多八面。多条边同时细化时仍共用一个扇心，窄末块的相对两边也适用。 */
	template<typename FEmit>
	static int32 EmitCell(const FGrid& Grid, int32 X, int32 Y, int32 Step, FEmit Emit)
	{
		const int32 NextX = FMath::Min(X + Step, 2 * Grid.Size.X);
		const int32 NextY = FMath::Min(Y + Step, 2 * Grid.Size.Y);
		const uint16 A = Id(X, Y), B = Id(X, NextY), C = Id(NextX, NextY), D = Id(NextX, Y);
		const uint8 Split = SplitMask(Grid, X, Y, Step);
		if (!Split)
		{
			Emit(A, B, C);
			Emit(A, C, D);
			return 0;
		}
		const uint16 Center = Id(X, Y, true);
		int32 Extra = 1;
		auto Side = [&](uint16 First, uint16 Last, int32 Bit, int32 MX, int32 MY)
		{
			if (Split & Bit)
			{
				const uint16 Mid = Id(MX, MY);
				Emit(First, Mid, Center);
				First = Mid;
				++Extra;
			}
			Emit(First, Last, Center);
		};
		Side(A, B, 1, X, Y + Step / 2);
		Side(B, C, 8, X + Step / 2, NextY);
		Side(C, D, 2, NextX, Y + Step / 2);
		Side(D, A, 4, X + Step / 2, Y);
		return Extra;
	}

	static void AppendIndices(FGrid& Grid, TArray<uint16>& Out)
	{
		const int32 Step = 1 << Grid.Level;
		const int32 W = WSFTerrainChunkGrid::Segments(Grid.Size.X, Step);
		const int32 H = WSFTerrainChunkGrid::Segments(Grid.Size.Y, Step);
		Grid.FirstIndex = Out.Num();
		Grid.VertexCount = (W + 1) * (H + 1);
		auto Append = [&](uint16 A, uint16 B, uint16 C)
		{
			Out.Add(A);
			Out.Add(B);
			Out.Add(C);
		};
		for (int32 Y = 0; Y < 2 * Grid.Size.Y; Y += Step)
		{
			for (int32 X = 0; X < 2 * Grid.Size.X; X += Step)
			{
				Grid.VertexCount += EmitCell(Grid, X, Y, Step, Append);
			}
		}
		Grid.NumIndices = Out.Num() - Grid.FirstIndex;
	}
}

TArray<FVector3f> WSFTerrainChunkGrid::MakeVertices()
{
	TArray<FVector3f> Result;
	Result.Reserve(FWSFTerrainGrid::MasterCount);
	for (int32 Layer = 0; Layer < 2; ++Layer)
	{
		for (int32 Y = 0; Y < FWSFTerrainGrid::MasterStride; ++Y)
		{
			for (int32 X = 0; X < FWSFTerrainGrid::MasterStride; ++X)
			{
				Result.Emplace(float(X), float(Y), float(Layer));
			}
		}
	}
	return Result;
}

TSharedPtr<const FWSFTerrainGrid, ESPMode::ThreadSafe> FWSFTerrainRenderCache::FindGrid(
	const FWSFBattleField25D& Field, FIntRect Rect, uint8 Level, WSFTerrainChunkGrid::FEdges Edges)
{
	using namespace WSFTerrainChunkGrid;
	check(Rect.Min.X >= 0 && Rect.Min.Y >= 0 && Rect.Max.X <= Field.GridWidth + 1 && Rect.Max.Y <= Field.GridHeight + 1);
	check(Rect.Width() > 0 && Rect.Height() > 0 && Rect.Width() <= Side + 1 && Rect.Height() <= Side + 1);
	check(Level <= LastLevel && (Level > 0 || Edges.IsPlain()));
	const uint32 Dimensions = uint32(Rect.Width()) | (uint32(Rect.Height()) << 7);
	auto Key = [Dimensions](uint8 L, uint8 Mask) { return Dimensions | (uint32(L) << 14) | (uint32(Mask) << 17); };
	const uint32 Wanted = Key(Level, Edges.Mask());
	if (const auto* Found = Grids.Find(Wanted)) { return *Found; }

	// L0 没有更细邻块。L1 至 L4 都预先拼入 16 种边界组合，换档无需新增索引资源。
	// 预留上限为常规格两面，每个细侧边段额外三面。两边共用的扇心只会减少实际占用。
	int32 Capacity = 0;
	for (int32 L = 0; L <= LastLevel; ++L)
	{
		const int32 W = Segments(Rect.Width(), 1 << L), H = Segments(Rect.Height(), 1 << L);
		Capacity += L ? 16 * 6 * W * H + 8 * 18 * (W + H) : 6 * W * H;
	}
	auto Family = MakeShared<FWSFTerrainGridFamily, ESPMode::ThreadSafe>();
	Family->Indices.Reserve(Capacity);
	for (uint8 L = 0; L <= LastLevel; ++L)
	{
		const int32 Count = L ? 16 : 1;
		for (uint8 Mask = 0; Mask < Count; ++Mask)
		{
			auto Grid = MakeShared<FWSFTerrainGrid, ESPMode::ThreadSafe>();
			Grid->Size = Rect.Size();
			Grid->Level = L;
			Grid->Mask = Mask;
			Grid->Family = Family;
			WSFTerrainGridImpl::AppendIndices(*Grid, Family->Indices);
			Grids.Add(Key(L, Mask), MoveTemp(Grid));
		}
	}
	return Grids.FindChecked(Wanted);
}

#if WITH_DEV_AUTOMATION_TESTS
void FWSFTerrainGrid::Compact(TArray<uint16>& OutIds, TArray<uint16>& OutIndices) const
{
	TArray<int32> Dense;
	Dense.Init(INDEX_NONE, MasterCount);
	OutIds.Reset(VertexCount);
	OutIndices.Reset(NumIndices);
	const int32 Step = 1 << Level;
	for (int32 Y = 0; Y <= WSFTerrainChunkGrid::Segments(Size.Y, Step); ++Y)
	{
		for (int32 X = 0; X <= WSFTerrainChunkGrid::Segments(Size.X, Step); ++X)
		{
			const uint16 Index = WSFTerrainGridImpl::Id(FMath::Min(X * Step, 2 * Size.X), FMath::Min(Y * Step, 2 * Size.Y));
			Dense[Index] = OutIds.Add(Index);
		}
	}
	for (int32 I = FirstIndex; I < FirstIndex + NumIndices; ++I)
	{
		const uint16 Index = Family->Indices[I];
		if (Dense[Index] == INDEX_NONE) { Dense[Index] = OutIds.Add(Index); }
		OutIndices.Add(uint16(Dense[Index]));
	}
}
#endif

FWSFTerrainGridPoint FWSFTerrainRenderCache::Decode(const FWSFTerrainGrid& Grid, FIntPoint Start, FIntPoint Cells, uint16 Vertex)
{
	using namespace WSFTerrainChunkGrid;
	const int32 Local = Vertex % FWSFTerrainGrid::MasterPlane;
	const int32 X = Local % FWSFTerrainGrid::MasterStride;
	const int32 Y = Local / FWSFTerrainGrid::MasterStride;
	const int32 Step = 1 << Grid.Level;
	auto Point = [&](int32 TX, int32 TY)
	{
		return FVector2f(Axis(Start.X, Grid.Size.X, TX, Cells.X), Axis(Start.Y, Grid.Size.Y, TY, Cells.Y));
	};
	if (Vertex >= FWSFTerrainGrid::MasterPlane)
	{
		// 扇心是当前物理格的中心。邻块降档时移向本格原对角线，角格取各细边共同允许的过渡量。
		const auto A = Point(X, Y), B = Point(X + Step, Y + Step);
		return { .5f * (A + B), A, B, 0.f, float(WSFTerrainGridImpl::SplitMask(Grid, X, Y, Step)) };
	}
	const int32 Group = !X ? 1 : X == 2 * Grid.Size.X ? 2 : !Y ? 3 : Y == 2 * Grid.Size.Y ? 4 : 0;
	// 细邻边的新增顶点只收拢到本档。右/上端点用最后一个非空父格，避免零宽区间。
	const int32 Span = Group && (Grid.Mask & (1 << (Group - 1))) ? Step : 2 * Step;
	const int32 X0 = FMath::Min(X, 2 * Grid.Size.X - 1) / Span * Span;
	const int32 Y0 = FMath::Min(Y, 2 * Grid.Size.Y - 1) / Span * Span;
	return { Point(X, Y), Point(X0, Y0), Point(X0 + Span, Y0 + Span), float(Group) };
}

FVector2f FWSFTerrainRenderCache::SamplePair(const FWSFTerrainGridPoint& Point, TFunctionRef<float(float, float)> Read)
{
	const FVector2f P = Point.XY, Lo = Point.MinXY, Hi = Point.MaxXY;
	const float Z = Read(P.X, P.Y);
	if ((P.X == Lo.X || P.X == Hi.X) && (P.Y == Lo.Y || P.Y == Hi.Y)) { return {Z, Z}; }
	const float U = (P.X - Lo.X) / (Hi.X - Lo.X);
	const float V = (P.Y - Lo.Y) / (Hi.Y - Lo.Y);
	const float Target = Read(Lo.X, Lo.Y) * (1.f - FMath::Max(U, V)) + Read(Hi.X, Hi.Y) * FMath::Min(U, V)
		+ (U > V ? Read(Hi.X, Lo.Y) : Read(Lo.X, Hi.Y)) * FMath::Abs(U - V);
	return {Z, Target};
}

float FWSFTerrainRenderCache::Sample(const FTile& Tile, FIntPoint Start, FIntPoint Cells, FVector2f XY,
	TFunctionRef<float(float, float)> Read)
{
	using namespace WSFTerrainChunkGrid;
	using namespace WSFTerrainGridImpl;
	const FWSFTerrainGrid& Grid = *Tile.Grid;
	const int32 Step = 1 << Grid.Level;
	auto Locate = [&](float Value, int32 Origin, int32 Length, int32 N)
	{
		const int32 Tick = FMath::Clamp(int32((Interval(Value, N) - Origin) * 2.f), 0, 2 * Length - 1);
		return Tick / Step * Step;
	};
	const int32 X = Locate(XY.X, Start.X, Grid.Size.X, Cells.X);
	const int32 Y = Locate(XY.Y, Start.Y, Grid.Size.Y, Cells.Y);
	const int32 Right = FMath::Min(X + Step, 2 * Grid.Size.X);
	const int32 Top = FMath::Min(Y + Step, 2 * Grid.Size.Y);
	const FVector2f Lo(Axis(Start.X, Grid.Size.X, X, Cells.X), Axis(Start.Y, Grid.Size.Y, Y, Cells.Y));
	const FVector2f Hi(Axis(Start.X, Grid.Size.X, Right, Cells.X), Axis(Start.Y, Grid.Size.Y, Top, Cells.Y));
	XY.X = FMath::Clamp(XY.X, Lo.X, Hi.X);
	XY.Y = FMath::Clamp(XY.Y, Lo.Y, Hi.Y);
	auto Z = [&](const FWSFTerrainGridPoint& Point)
	{
		const float Alpha = Tile.Blend.At(Point);
		if (Alpha == 0.f) { return Read(Point.XY.X, Point.XY.Y); }
		const FVector2f Pair = SamplePair(Point, Read);
		return FMath::Lerp(Pair.X, Pair.Y, Alpha);
	};
	if (!SplitMask(Grid, X, Y, Step))
	{
		// 普通格只解码被查询的三个顶点。绝大多数步兵处于无过渡区域，直接读格心采样。
		const float U = (XY.X - Lo.X) / (Hi.X - Lo.X), V = (XY.Y - Lo.Y) / (Hi.Y - Lo.Y);
		if (Tile.Blend.Alpha == 0.f && Tile.Blend.Edge == FVector4f(0, 0, 0, 0))
		{
			return Read(Lo.X, Lo.Y) * (1.f - FMath::Max(U, V)) + Read(Hi.X, Hi.Y) * FMath::Min(U, V)
				+ (U > V ? Read(Hi.X, Lo.Y) : Read(Lo.X, Hi.Y)) * FMath::Abs(U - V);
		}
		const uint16 OffDiagonal = U > V ? Id(Right, Y) : Id(X, Top);
		return Z(Decode(Grid, Start, Cells, Id(X, Y))) * (1.f - FMath::Max(U, V))
			+ Z(Decode(Grid, Start, Cells, Id(Right, Top))) * FMath::Min(U, V)
			+ Z(Decode(Grid, Start, Cells, OffDiagonal)) * FMath::Abs(U - V);
	}

	// 只在粗边补点格遍历本格三角形。使用实际物理跨度做重心插值，确保扇心和半格末段不漂移。
	bool bHit = false;
	float Result = 0.f;
	EmitCell(Grid, X, Y, Step, [&](uint16 A, uint16 B, uint16 C)
	{
		if (bHit) { return; }
		const auto P = Decode(Grid, Start, Cells, A), Q = Decode(Grid, Start, Cells, B), R = Decode(Grid, Start, Cells, C);
		const FVector2d U(Q.XY - P.XY), V(R.XY - P.XY), W(XY - P.XY);
		const double Inverse = 1.0 / FVector2d::CrossProduct(U, V);
		const double S = FVector2d::CrossProduct(W, V) * Inverse;
		const double T = FVector2d::CrossProduct(U, W) * Inverse;
		if (S >= -1.e-7 && T >= -1.e-7 && S + T <= 1.0000001)
		{
			Result = float(Z(P) * (1. - S - T) + Z(Q) * S + Z(R) * T);
			bHit = true;
		}
	});
	return ensure(bHit) ? Result : Read(XY.X, XY.Y);
}
