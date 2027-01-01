// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainChunkGrid.h"

namespace WSFTerrainChunkGrid
{
	/** 一条边每补一点多一面，每个受影响的格另加两面。角格和只有一排的窄块均只算一次扇心。 */
	static int32 Cost(const FWSFBattleField25D& Field, FIntPoint Size, const TArray<uint8>& Levels, int32 I)
	{
		const FIntRect Tile = Bounds(Field, Size, I);
		const int32 Step = 1 << Levels[I];
		const int32 W = Segments(Tile.Width(), Step);
		const int32 H = Segments(Tile.Height(), Step);
		const FEdges E(Levels, Size, I);
		const int32 Base = 2 * W * H;
		if (E.IsPlain()) { return Base; }
		// 细边的段数减去粗边段数，恰为内部补点数。短尾格不满足补点条件时自动扣除。
		const int32 DX = Segments(Tile.Width(), Step / 2) - W;
		const int32 DY = Segments(Tile.Height(), Step / 2) - H;
		const int32 Added = DX * (E.South + E.North) + DY * (E.West + E.East);
		auto Lines = [](bool Low, bool High, int32 N, int32 Split)
		{
			return int32(Low && Split > 0) + int32(High && Split == N && (N > 1 || !Low));
		};
		const int32 Columns = Lines(E.West, E.East, W, W);
		const int32 Rows = Lines(E.South, E.North, H, H);
		const int32 Corners = Lines(E.West, E.East, W, DX) * Lines(E.South, E.North, H, DY);
		return Base + Added + 2 * (Columns * DY + Rows * DX - Corners);
	}

	int64 CountTriangles(const FWSFBattleField25D& Field, const TArray<uint8>& Levels)
	{
		const FIntPoint Size = Count(Field);
		int64 Total = 0;
		for (int32 I = 0; I < Levels.Num(); ++I) { Total += Cost(Field, Size, Levels, I); }
		return Total;
	}

	/** 同时向右上、左下传递相邻上限，得到满足所有目标的最粗布局。 */
	static void Relax(FIntPoint Size, TArray<uint8>& Levels)
	{
		for (int32 I = 0; I < Levels.Num(); ++I)
		{
			if (I % Size.X) { Levels[I] = FMath::Min<int32>(Levels[I], 1 + Levels[I - 1]); }
			if (I >= Size.X) { Levels[I] = FMath::Min<int32>(Levels[I], 1 + Levels[I - Size.X]); }
		}
		for (int32 I = Levels.Num() - 1; I >= 0; --I)
		{
			if (I % Size.X + 1 < Size.X) { Levels[I] = FMath::Min<int32>(Levels[I], 1 + Levels[I + 1]); }
			if (I + Size.X < Levels.Num()) { Levels[I] = FMath::Min<int32>(Levels[I], 1 + Levels[I + Size.X]); }
		}
	}

	TArray<uint8> FitLevels(const FWSFBattleField25D& Field, const TArray<uint8>& Desired,
		const TArray<float>& Priority, int64 Budget, const TArray<uint8>& Coarsest)
	{
		const FIntPoint Size = Count(Field);
		check(Desired.Num() == Size.X * Size.Y && Desired.Num() == Priority.Num());
		TArray<uint8> Levels = Desired;
		if (!Coarsest.IsEmpty())
		{
			// 相机可能只要求粗档。即使全部目标都能放进预算，也先落实水面等独立于视距的约束。
			if (Coarsest.Num() != Levels.Num()) { return {}; }
			for (int32 I = 0; I < Levels.Num(); ++I)
			{
				if (Coarsest[I] > LastLevel) { return {}; }
				Levels[I] = FMath::Min(Levels[I], Coarsest[I]);
			}
		}
		Relax(Size, Levels);
		if (CountTriangles(Field, Levels) <= Budget) { return Levels; }

		// 超支时先为强制块及其整圈过渡带留足面数。后续试排只能细化，回滚时恢复的是已保护的布局。
		if (Coarsest.IsEmpty()) { Levels.Init(LastLevel, Desired.Num()); }
		else
		{
			Levels = Coarsest;
			Relax(Size, Levels);
		}
		int64 Total = CountTriangles(Field, Levels);
		if (Total > Budget) { return {}; }
		TArray<int32> Order;
		for (int32 I = 0; I < Levels.Num(); ++I)
		{
			if (Desired[I] < Levels[I]) { Order.Add(I); }
		}
		Order.Sort([&](int32 A, int32 B)
		{
			return Priority[A] == Priority[B] ? A < B : Priority[A] > Priority[B];
		});

		// 只会影响曼哈顿距离小于档差的块，另含恰好等于档差的一圈接缝。
		// 五档最多涉及 41 块。先完整试排，再按实际增量接受或撤销，避免局部回退留下裂缝。
		struct FCandidate { int32 Index; uint8 Old, Level; };
		for (int32 Focus : Order)
		{
			for (int32 L = Desired[Focus]; L < Levels[Focus]; ++L)
			{
				TArray<FCandidate, TInlineAllocator<41>> Group;
				const int32 Radius = LastLevel - L;
				const int32 CX = Focus % Size.X, CY = Focus / Size.X;
				int64 Proposed = Total;
				for (int32 Y = FMath::Max(0, CY - Radius); Y <= FMath::Min(CY + Radius, Size.Y - 1); ++Y)
				{
					const int32 R = Radius - FMath::Abs(Y - CY);
					for (int32 X = FMath::Max(0, CX - R); X <= FMath::Min(CX + R, Size.X - 1); ++X)
					{
						const int32 I = X + Y * Size.X;
						const uint8 MaxLevel = uint8(LastLevel - R + FMath::Abs(X - CX));
						Group.Add({ I, Levels[I], FMath::Min(Levels[I], MaxLevel) });
						Proposed -= Cost(Field, Size, Levels, I);
					}
				}
				for (const auto& C : Group) { Levels[C.Index] = C.Level; }
				for (const auto& C : Group) { Proposed += Cost(Field, Size, Levels, C.Index); }
				if (Proposed <= Budget) { Total = Proposed; break; }
				for (const auto& C : Group) { Levels[C.Index] = C.Old; }
			}
		}
		return Levels;
	}
}
