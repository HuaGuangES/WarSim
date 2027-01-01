// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Terrain/WSFTerrainRenderCache.h"

namespace WSFTerrainRenderCacheTests
{
	namespace Grid = WSFTerrainChunkGrid;
	static constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 用沿边坐标和最终高程记录西、东、南、北四条折线，四角各进入两条边。 */
	struct FEdges
	{
		TArray<FVector2f> Samples[4];
	};

	static bool CheckLayout(FAutomationTestBase& Test, FWSFTerrainRenderCache& Cache,
		const FWSFBattleField25D& Field, const TArray<uint8>& Levels, const TArray<float>& Alphas, int32& ChangedEdges)
	{
		const FIntPoint Size = Grid::Count(Field);
		const FIntPoint Cells(Field.GridWidth, Field.GridHeight);
		auto Height = [&](float X, float Y)
		{
			return Field.SampleGroundHeight(Field.Origin2D + FVector2f(X, Y) * Field.CellSize);
		};
		TArray<FEdges> Seams;
		Seams.SetNum(Levels.Num());
		for (int32 I = 0; I < Levels.Num(); ++I)
		{
			auto Fail = [&](const TCHAR* Why, int32 Id)
			{
				Test.AddError(FString::Printf(TEXT("%d×%d 块 %d L%d，编号 %d，%s"),
					Field.GridWidth, Field.GridHeight, I, Levels[I], Id, Why));
				return false;
			};
			const FIntRect Tile = Grid::Bounds(Field, Size, I);
			const auto Shape = Cache.FindGrid(Field, Tile, Levels[I], Grid::FEdges(Levels, Size, I));
			const auto Blend = Cache.BlendFor(Size, I, Levels, Alphas);
			TArray<uint16> Ids, Indices;
			Shape->Compact(Ids, Indices);
			if (Blend.Alpha != Alphas[I] || Ids.Num() != Shape->VertexCount
				|| Indices.Num() != Shape->NumIndices || Indices.Num() % 3 != 0)
			{
				return Fail(TEXT("内部系数或顶点、索引数量错误"), INDEX_NONE);
			}
			// 将共享编号平移到当前块后再采样，防止错误复用第一个块的高程或边框。
			const FVector2f Base(Tile.Min.X ? Tile.Min.X - .5f : 0.f, Tile.Min.Y ? Tile.Min.Y - .5f : 0.f);
			const FVector2f End(FMath::Min(Tile.Max.X - .5f, float(Field.GridWidth)),
				FMath::Min(Tile.Max.Y - .5f, float(Field.GridHeight)));
			TArray<FVector3f> Surface;
			Surface.Reserve(Ids.Num());
			for (int32 Id = 0; Id < Ids.Num(); ++Id)
			{
				const auto Point = Cache.Decode(*Shape, Tile.Min, Cells, Ids[Id]);
				const auto P = Point.XY, Lo = Point.MinXY, Hi = Point.MaxXY;
				if (Lo.X < Base.X || Lo.Y < Base.Y || Hi.X > End.X || Hi.Y > End.Y || Lo.X >= Hi.X || Lo.Y >= Hi.Y
					|| P.X < Lo.X || P.Y < Lo.Y || P.X > Hi.X || P.Y > Hi.Y || Point.Group < 0 || Point.Group > 4)
				{
					return Fail(TEXT("父格范围无效"), Id);
				}
				const FVector2f Pair = Cache.SamplePair(Point, Height);
				// 独立按父格两片三角形的平面斜率求目标 Z，覆盖半格、扇心及不等长尾段。
				const float U = (P.X - Lo.X) / (Hi.X - Lo.X);
				const float V = (P.Y - Lo.Y) / (Hi.Y - Lo.Y);
				const float A = Height(Lo.X, Lo.Y), D = Height(Hi.X, Hi.Y);
				const float B = U >= V ? Height(Hi.X, Lo.Y) : Height(Lo.X, Hi.Y);
				const float Expected = A + FMath::Max(U, V) * (B - A) + FMath::Min(U, V) * (D - B);
				if (!Pair.Equals(FVector2f(Height(P.X, P.Y), Expected), .001f)) { return Fail(TEXT("原始或目标高程错误"), Id); }

				const float Alpha = Blend.At(Point);
				const float Z = FMath::Lerp(Pair.X, Pair.Y, Alpha);
				Surface.Emplace(P.X, P.Y, Z);
				if (P.X == Base.X) { Seams[I].Samples[0].Emplace(P.Y, Z); }
				if (P.X == End.X)  { Seams[I].Samples[1].Emplace(P.Y, Z); }
				if (P.Y == Base.Y) { Seams[I].Samples[2].Emplace(P.X, Z); }
				if (P.Y == End.Y)  { Seams[I].Samples[3].Emplace(P.X, Z); }
			}

			// 独立遍历绘制索引。每个面取不对称内点，直接由三个顶点的最终高度求期望值。
			// 单点查询反算所处格和三角形，尤其要覆盖一格窄尾块上相对两条细边共用的扇心。
			const FWSFTerrainRenderCache::FTile State{Shape, Blend};
			for (int32 J = 0; J < Indices.Num(); J += 3)
			{
				const auto A = Surface[Indices[J]], B = Surface[Indices[J + 1]], C = Surface[Indices[J + 2]];
				const auto Probe = .25f * A + .375f * B + .375f * C;
				const float Actual = Cache.Sample(State, Tile.Min, Cells, FVector2f(Probe.X, Probe.Y), Height);
				if (!FMath::IsNearlyEqual(Actual, Probe.Z, .001f))
				{
					return Fail(TEXT("按需贴地与提交给 GPU 的面片不一致"), J / 3);
				}
			}

			// 排序后逐点比较，防止出现同端点但中间缺一段、错一档或使用邻块内部系数的情况。
			auto Match = [&](int32 Side, int32 Neighbor, int32 Length)
			{
				auto& Here = Seams[I].Samples[Side];
				auto& There = Seams[Neighbor].Samples[Side + 1];
				const auto Other = Cache.BlendFor(Size, Neighbor, Levels, Alphas);
				const float Shared = Levels[I] == Levels[Neighbor] ? FMath::Min(Alphas[I], Alphas[Neighbor])
					: Levels[I] < Levels[Neighbor] ? Alphas[I] : Alphas[Neighbor];
				if (Blend.Edge[Side] != Shared || Other.Edge[Side + 1] != Shared) { return Fail(TEXT("共边系数不同"), Side); }
				const int32 Step = 1 << FMath::Min(Levels[I], Levels[Neighbor]);
				if (Here.Num() != There.Num() || Here.Num() != 1 + FMath::DivideAndRoundUp(2 * Length, Step))
				{
					return Fail(TEXT("共边采样数不符"), Side);
				}
				auto Less = [](FVector2f A, FVector2f B) { return A.X < B.X; };
				Here.Sort(Less);
				There.Sort(Less);
				for (int32 K = 0; K < Here.Num(); ++K)
				{
					if (!Here[K].Equals(There[K], .001f) || (K && Here[K].X <= Here[K - 1].X))
					{
						return Fail(TEXT("渐变后有裂缝或重复点"), K);
					}
					const float Original = Side == 0 ? Height(Base.X, Here[K].X) : Height(Here[K].X, Base.Y);
					if (Shared > 0.f && Shared < 1.f && FMath::Abs(Here[K].Y - Original) > .01f) { ++ChangedEdges; }
				}
				return true;
			};
			if (I % Size.X && !Match(0, I - 1, Tile.Height())) { return false; }
			if (I >= Size.X && !Match(2, I - Size.X, Tile.Width())) { return false; }
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainTemplateSharingTest, "WarSim.M2.BattleView.TerrainLOD.TemplateSharing",
	WSFTerrainRenderCacheTests::Flags)

bool FWSFTerrainTemplateSharingTest::RunTest(const FString&)
{
	namespace Grid = WSFTerrainChunkGrid;
	FWSFBattleField25D Field;
	// 255 格刚好有 256 个格心区间。首末半格和内块共享索引，仅在顶点解码时换算实际位置。
	Field.Initialize(255, 255, 64.f, FVector2f(-900, 55));
	FWSFTerrainRenderCache Cache;
	const FIntPoint Size = Grid::Count(Field);
	TArray<uint8> Levels;
	Levels.Init(2, Size.X * Size.Y);
	auto Get = [&](int32 I)
	{
		return Cache.FindGrid(Field, Grid::Bounds(Field, Size, I), Levels[I], Grid::FEdges(Levels, Size, I));
	};
	const auto Center = Get(5);
	TestTrue(TEXT("内块复用同一绘制区间"), Center == Get(6) && Center == Get(9));
	TestTrue(TEXT("横向首尾半格复用内部拓扑"), Center == Get(4) && Center == Get(7));
	TestTrue(TEXT("纵向首尾半格复用内部拓扑"), Center == Get(1) && Center == Get(13));
	TestEqual(TEXT("首次遇到尺寸即预备 L0 和四档全部接缝"), Cache.Grids.Num(), 65);
	const auto& Family = Center->Family;
	const auto* Address = Family->Indices.GetData();
	const auto Vertices = Grid::MakeVertices();
	if (!TestEqual(TEXT("全图两层共享编号"), Vertices.Num(), FWSFTerrainGrid::MasterCount)) { return false; }
	for (int32 I = 0; I < Vertices.Num(); ++I)
	{
		const int32 Local = I % FWSFTerrainGrid::MasterPlane;
		if (Vertices[I] != FVector3f(float(Local % 131), float(Local / 131), float(I / FWSFTerrainGrid::MasterPlane)))
		{
			AddError(FString::Printf(TEXT("共享顶点 %d 的刻度或扇心标识错误"), I));
			return false;
		}
	}

	// 不同档位和四边组合的每段索引必须恰好覆盖唯一的共享缓冲，不相交也不遗漏。
	TArray<FIntPoint> Ranges;
	for (const auto& Entry : Cache.Grids)
	{
		const auto& Draw = *Entry.Value;
		if (!TestTrue(TEXT("同规格只有一份索引"), Draw.Family == Family && Draw.NumIndices > 0)) { return false; }
		Ranges.Emplace(Draw.FirstIndex, Draw.NumIndices);
	}
	Ranges.Sort([](FIntPoint A, FIntPoint B) { return A.X < B.X; });
	int32 Cursor = 0;
	for (const auto& Range : Ranges)
	{
		if (!TestEqual(TEXT("绘制区间连续"), Range.X, Cursor)) { return false; }
		Cursor += Range.Y;
	}
	TestEqual(TEXT("索引无遗漏"), Family->Indices.Num(), Cursor);
	Levels[4] = 1;
	const auto West = Get(5);
	Levels[4] = 2;
	Levels[6] = 1;
	TestTrue(TEXT("接缝方向进入网格缓存键"), Center != West && West != Get(5));
	Levels[6] = 2;
	TestTrue(TEXT("撤回邻块升档后复用原始绘制区间"), Center == Get(5));
	Levels.Init(3, Size.X * Size.Y);
	TestTrue(TEXT("切换档位只切索引区间"), Center != Get(5) && Center->FirstIndex != Get(5)->FirstIndex
		&& Family->Indices.GetData() == Address && Family == Get(5)->Family && Family == West->Family);
	TestEqual(TEXT("镜头和邻块换档都不产生新网格"), Cache.Grids.Num(), 65);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainMorphSeamsTest, "WarSim.M2.BattleView.TerrainLOD.MorphSeams",
	WSFTerrainRenderCacheTests::Flags)

bool FWSFTerrainMorphSeamsTest::RunTest(const FString&)
{
	int32 ChangedEdges = 0;
	for (const FIntPoint Shape : { FIntPoint(129, 141), FIntPoint(176, 112), FIntPoint(2, 129), FIntPoint(131, 1) })
	{
		FWSFBattleField25D Field;
		Field.Initialize(Shape.X, Shape.Y, 64.f, FVector2f(-400.f, 150.f));
		for (int32 Y = 0; Y < Shape.Y; ++Y)
		{
			for (int32 X = 0; X < Shape.X; ++X)
			{
				Field.GetCellMutable(X, Y).BaseHeight = float((X * X + Y * 17 + X * Y * 3 + 5 * Y * Y) % 193 - 96);
			}
		}
		const FIntPoint Size = WSFTerrainChunkGrid::Count(Field);
		FWSFTerrainRenderCache Cache;
		for (int32 L = 1; L <= 4; ++L)
		{
			// 棋盘格与反相棋盘格让中心块分别接四条细边和粗边，竖条布局再补同档混合。
			for (int32 Pattern = 0; Pattern < 3; ++Pattern)
			{
				TArray<float> Alphas;
				TArray<uint8> Levels;
				for (int32 I = 0; I < Size.X * Size.Y; ++I)
				{
					const int32 Row = Pattern == 2 ? 0 : I / Size.X + Pattern;
					Levels.Add(uint8(L - ((I % Size.X + Row) % 2)));
					Alphas.Add(float((I * 5 + Pattern * 3) % 9) / 8.f);
				}
				if (!WSFTerrainRenderCacheTests::CheckLayout(*this, Cache, Field, Levels, Alphas, ChangedEdges)) { return false; }
			}
		}
	}
	return TestTrue(TEXT("非平地的过渡区实际改变了共边高程"), ChangedEdges > 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainSparseHeightTest, "WarSim.M2.BattleView.TerrainLOD.SparseHeight",
	WSFTerrainRenderCacheTests::Flags)

bool FWSFTerrainSparseHeightTest::RunTest(const FString&)
{
	FWSFTerrainRenderCache Cache;
	Cache.MarkCell(0, 0);
	Cache.MarkCell(1023, 1023);
	Cache.MarkCell(0, 0);
	const auto Corners = Cache.TakeHeightRects();
	TestTrue(TEXT("角落两处形变只提交两个格心，重复标记不重复上传"), Corners.Num() == 2
		&& Corners.Contains(FIntRect(0, 0, 1, 1)) && Corners.Contains(FIntRect(1023, 1023, 1024, 1024)));
	Cache.MarkCell(63, 32);
	Cache.MarkCell(64, 32);
	const auto Across = Cache.TakeHeightRects();
	TestTrue(TEXT("紧邻的跨块形变合为一次上传"), Across.Num() == 1 && Across[0] == FIntRect(63, 32, 65, 33));
	return TestTrue(TEXT("相机移动不重复上次写入"), Cache.TakeHeightRects().IsEmpty());
}

#endif
