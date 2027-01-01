// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Terrain/WSFTerrainRenderCache.h"

/** 与 Tools/Tests/CheckTerrainLOD.py 使用相同的固定布局，按实际提交给 GPU 的顶点和索引逐块验证。 */
namespace WSFFixedTerrainLODTests
{
	namespace Grid = WSFTerrainChunkGrid;
	static constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 用八分之一格表示投影坐标，半格边和扇心均可精确表示。独立计算采样序列，不调用建网的坐标函数。 */
	static TArray<int32> Axis(int32 Start, int32 End, int32 Cells, uint8 Level)
	{
		TArray<int32> Result;
		for (int32 Tick = 2 * Start; Tick < 2 * End; Tick += 1 << Level)
		{
			Result.Add(Tick < 2 ? 2 * Tick : (Tick > 2 * Cells ? 8 * Cells - 2 : 4 * Tick - 4));
		}
		Result.Add(End == Cells + 1 ? 8 * Cells : 8 * End - 4);
		return Result;
	}

	static bool CheckLayout(FAutomationTestBase& Test, const FWSFBattleField25D& Field, const TArray<uint8>& Levels,
		const FString& Label, int64 Expected = INDEX_NONE)
	{
		const auto Size = Grid::Count(Field);
		const int32 Width = 8 * Field.GridWidth, Height = 8 * Field.GridHeight;
		auto Fail = [&](const TCHAR* Reason, int32 Tile = INDEX_NONE, int32 Item = INDEX_NONE)
		{
			Test.AddError(FString::Printf(TEXT("%s [%d×%d] 块 %d，编号 %d，%s"),
				*Label, Field.GridWidth, Field.GridHeight, Tile, Item, Reason));
			return false;
		};
		if (Levels.Num() != Size.X * Size.Y) { return Fail(TEXT("选档数量与分块数不符")); }
		for (int32 I = 0; I < Levels.Num(); ++I)
		{
			if (Levels[I] > 4 || (I % Size.X && FMath::Abs(Levels[I] - Levels[I - 1]) > 1)
				|| (I >= Size.X && FMath::Abs(Levels[I] - Levels[I - Size.X]) > 1))
			{
				return Fail(TEXT("无效档位或邻块跨档"), I);
			}
		}

		// 将每个端点编码为全图唯一的整数。在坐标空间核对有向边，跨组件的不同顶点编号也能配对。
		TSet<FIntPoint> Open;
		auto Match = [&](FIntPoint From, FIntPoint To)
		{
			const int32 A = From.Y * (Width + 1) + From.X;
			const int32 B = To.Y * (Width + 1) + To.X;
			if (Open.Remove(FIntPoint(B, A))) { return true; }
			bool bRepeated = false;
			Open.Add(FIntPoint(A, B), &bRepeated);
			return !bRepeated;
		};
		FWSFTerrainRenderCache Cache;
		const FIntPoint Cells(Field.GridWidth, Field.GridHeight);
		int64 Total = 0, TwiceArea = 0;
		for (int32 I = 0; I < Levels.Num(); ++I)
		{
			const auto Tile = Grid::Bounds(Field, Size, I);
			const auto& Draw = *Cache.FindGrid(Field, Tile, Levels[I], Grid::FEdges(Levels, Size, I));
			TArray<uint16> Ids, Indices;
			Draw.Compact(Ids, Indices);
			const auto Xs = Axis(Tile.Min.X, Tile.Max.X, Field.GridWidth, Levels[I]);
			const auto Ys = Axis(Tile.Min.Y, Tile.Max.Y, Field.GridHeight, Levels[I]);
			const int32 Regular = Xs.Num() * Ys.Num();
			if (Ids.Num() < Regular || Ids.Num() != Draw.VertexCount || Indices.Num() != Draw.NumIndices
				|| Indices.Num() % 3 != 0 || Draw.Mask != Grid::FEdges(Levels, Size, I).Mask() || Draw.Level != Levels[I])
			{
				return Fail(TEXT("共享网格的绘制区间、拓扑尺寸或档位错误"), I);
			}
			TArray<int32> Uses;
			Uses.Init(0, Ids.Num());
			for (int32 Index = 0; Index < Indices.Num(); ++Index)
			{
				const int32 Id = Indices[Index];
				if (!Ids.IsValidIndex(Id) || Ids[Id] != Draw.Family->Indices[Draw.FirstIndex + Index])
				{
					return Fail(TEXT("绘制区间无法还原到共享缓冲"), I, Index);
				}
				++Uses[Id];
			}
			TMap<int32, int32> Fans;
			TArray<FIntPoint> Points;
			Points.Reserve(Ids.Num());
			for (int32 Id = 0; Id < Ids.Num(); ++Id)
			{
				if (!Uses[Id] || Ids[Id] >= FWSFTerrainGrid::MasterCount) { return Fail(TEXT("未使用或非法的顶点编号"), I, Id); }
				auto Point = Cache.Decode(Draw, Tile.Min, Cells, Ids[Id]);
				if (Ids[Id] >= FWSFTerrainGrid::MasterPlane)
				{
					const int32 Local = Ids[Id] - FWSFTerrainGrid::MasterPlane;
					const int32 C = (Local % FWSFTerrainGrid::MasterStride) >> Draw.Level;
					const int32 R = (Local / FWSFTerrainGrid::MasterStride) >> Draw.Level;
					const int32 A = C + R * Xs.Num();
					if (Fans.Contains(A) || Point.FanMask == 0.f) { return Fail(TEXT("扇心重复或缺少细边"), I, Id); }
					Fans.Add(A, Id);
				}
				const auto P = Point.XY;
				const double X = double(P.X) * 8.;
				const double Y = double(P.Y) * 8.;
				if (P.ContainsNaN() || X < Xs[0] || X > Xs.Last() || Y < Ys[0] || Y > Ys.Last()
					|| X != FMath::RoundToInt(X) || Y != FMath::RoundToInt(Y))
				{
					return Fail(TEXT("顶点越过块边界或偏离采样坐标"), I, Id);
				}
				const FIntPoint Q{int32(X), int32(Y)};
				if (Id < Regular && (Q.X != Xs[Id % Xs.Num()] || Q.Y != Ys[Id / Xs.Num()]))
				{
					return Fail(TEXT("规则顶点序列错误，检查外框半格及尾段终点"), I, Id);
				}
				// 全图 UV 由实际格坐标归一化，验证世界原点偏移和非整数格距的往返不会引入错位。
				const FVector2f World = Field.Origin2D + P * Field.CellSize;
				const FVector2f UV = (World - Field.Origin2D) / (Field.CellSize * FVector2f(float(Cells.X), float(Cells.Y)));
				if (!UV.Equals(FVector2f(float(X / Width), float(Y / Height)), 1.e-6f))
				{
					return Fail(TEXT("全图 UV 与顶点位置不一致"), I, Id);
				}
				Points.Add(Q);
			}
			// 每个粗边角格只允许有一个扇心。共享编号能直接反解扇心所属格。
			// 四边形引入扇心增加两面，加入一个边界采样点增加一面；两项相减得到实际扇心数。
			const int32 ExtraFaces = Indices.Num() / 3 - 2 * (Xs.Num() - 1) * (Ys.Num() - 1);
			if (ExtraFaces - (Ids.Num() - Regular) != Fans.Num()) { return Fail(TEXT("扇心索引数量不符"), I); }
			for (const auto& Fan : Fans)
			{
				const int32 First = Fan.Key;
				const int32 Last = First + Xs.Num() + 1;
				if (First < 0 || Last >= Regular || First % Xs.Num() == Xs.Num() - 1
					|| Fan.Value < Regular || !Points.IsValidIndex(Fan.Value))
				{
					return Fail(TEXT("扇心索引不属于对应格"), I, First);
				}
				const auto Center = Points[Fan.Value];
				if (Center.X <= Points[First].X || Center.Y <= Points[First].Y
					|| Center.X >= Points[Last].X || Center.Y >= Points[Last].Y
					|| Uses[Fan.Value] < 5)
				{
					return Fail(TEXT("扇心偏出格子或尾段多余补点"), I, First);
				}
			}
			for (int32 Id = 0; Id < Indices.Num(); Id += 3)
			{
				const int32 I0 = Indices[Id], I1 = Indices[Id + 1], I2 = Indices[Id + 2];
				const int32 High = FMath::Max3(I0, I1, I2);
				if (High < Regular && High - FMath::Min3(I0, I1, I2) != Xs.Num() + 1)
				{
					return Fail(TEXT("常规格未沿左下到右上剖分"), I, Id);
				}
				const auto A = Points[I0], B = Points[I1], C = Points[I2];
				const int64 Area = int64(B.Y - A.Y) * (C.X - A.X) - int64(B.X - A.X) * (C.Y - A.Y);
				if (Area <= 0) { return Fail(TEXT("投影翻面或退化"), I, Id); }
				if (!Match(A, B) || !Match(B, C) || !Match(C, A)) { return Fail(TEXT("重复的同向边"), I, Id); }
				TwiceArea += Area;
				++Total;
			}
		}
		int64 Length = 0;
		for (const auto& Edge : Open)
		{
			const int32 X = Edge.X % (Width + 1), Y = Edge.X / (Width + 1);
			const int32 U = Edge.Y % (Width + 1), V = Edge.Y / (Width + 1);
			if (!(X == U && (X == 0 || X == Width)) && !(Y == V && (Y == 0 || Y == Height)))
			{
				return Fail(TEXT("内部有未配对边，存在裂缝或 T 形接点"), INDEX_NONE, Edge.X);
			}
			Length += FMath::Abs(U - X) + FMath::Abs(V - Y);
		}
		if (Length != 2 * (Width + Height) || TwiceArea != 2LL * Width * Height)
		{
			return Fail(TEXT("投影未完整覆盖场地，或外框重复"));
		}
		const int64 Estimate = Grid::CountTriangles(Field, Levels);
		if (Total != Estimate || (Expected != INDEX_NONE && Total != Expected))
		{
			Test.AddError(FString::Printf(TEXT("%s 实建 %lld 面，预算计数 %lld 面，离线基准 %lld 面"),
				*Label, Total, Estimate, Expected));
			return false;
		}
		return true;
	}

	/** 单焦点只向中心请求 L0，周围需要联动的邻块全部交给预算器推导。 */
	static TArray<uint8> Focus(const FWSFBattleField25D& Field, int32 Index, int64 Budget)
	{
		const auto Size = Grid::Count(Field);
		TArray<uint8> Desired;
		Desired.Init(4, Size.X * Size.Y);
		Desired[Index] = 0;
		TArray<float> Priority;
		Priority.Init(0.f, Desired.Num());
		Priority[Index] = 1.f;
		return Grid::FitLevels(Field, Desired, Priority, Budget);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFFixedTerrainLODLayouts, "WarSim.M2.BattleView.TerrainLOD.FixedLayouts",
	WSFFixedTerrainLODTests::Flags)

bool FWSFFixedTerrainLODLayouts::RunTest(const FString&)
{
	using namespace WSFFixedTerrainLODTests;
	FWSFBattleField25D Field;
	// 中央块四边分别设为相同或细一档。右上角的窄尾块还会同时收到两条细边。
	Field.Initialize(130, 130, 82.5f, FVector2f(-717.25f, 119.75f));
	const int32 Neighbors[] = { 3, 7, 5, 1 };
	for (uint8 Level = 1; Level <= 4; ++Level)
	{
		for (int32 Mask = 0; Mask < 16; ++Mask)
		{
			TArray<uint8> Levels;
			Levels.Init(Level, 9);
			for (int32 Side = 0; Side < 4; ++Side)
			{
				if (Mask & (1 << Side)) { --Levels[Neighbors[Side]]; }
			}
			const auto Label = FString::Printf(TEXT("四边组合 L%d，掩码 %d"), Level, Mask);
			if (!CheckLayout(*this, Field, Levels, Label)) { return false; }
		}
	}

	// 末段分别覆盖不足半步、恰好半步和大于半步。每张图从两个对角出发，避免只测单一拼接方向。
	const FIntPoint Shapes[] = { {1, 1}, {2, 129}, {63, 64}, {65, 67}, {128, 128}, {129, 130}, {176, 112}, {257, 193} };
	for (const auto& Shape : Shapes)
	{
		Field.Initialize(Shape.X, Shape.Y, 100.f, FVector2f(-500.f, -700.f));
		const auto Size = Grid::Count(Field);
		for (const int32 Target : { 0, Size.X * Size.Y - 1 })
		{
			const auto Levels = Focus(Field, Target, 300000);
			const auto Label = FString::Printf(TEXT("首尾块焦点 %d"), Target);
			if (!CheckLayout(*this, Field, Levels, Label) || !TestEqual(Label, int32(Levels[Target]), 0)) { return false; }
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFFixedTerrainLODBudget, "WarSim.M2.BattleView.TerrainLOD.Budget",
	WSFFixedTerrainLODTests::Flags)

bool FWSFFixedTerrainLODBudget::RunTest(const FString&)
{
	using namespace WSFFixedTerrainLODTests;
	FWSFBattleField25D Field;
	Field.Initialize(1024, 1024);
	const auto Size = Grid::Count(Field);
	if (!TestTrue(TEXT("1024² 场地按 16×16 分块"), Size == FIntPoint(16, 16))) { return false; }
	// 统一档位只查计费，避免为超预算的 L0 一次生成八百多万面。后面的两组混档均逐面核实。
	const int64 Uniform[] = { 8405000, 2101250, 526338, 132098, 33282 };
	TArray<uint8> Desired;
	for (uint8 Level = 0; Level <= 4; ++Level)
	{
		Desired.Init(Level, 256);
		TestEqual(*FString::Printf(TEXT("L%d 离线面数"), Level), Grid::CountTriangles(Field, Desired), Uniform[Level]);
	}
	constexpr int32 Target = 8 * 16 + 8;
	const auto Full = Focus(Field, Target, 3000000);
	const auto Limited = Focus(Field, Target, 121649);
	if (!CheckLayout(*this, Field, Full, TEXT("单焦点联动细化"), 121650)
		|| !CheckLayout(*this, Field, Limited, TEXT("少一面整组回退"), 53514)) { return false; }
	for (int32 I = 0; I < Full.Num(); ++I)
	{
		// 逐块核对比只比较各级块数更强，可捕捉回退时残留的非对称升档。
		const int32 Distance = FMath::Abs(I % 16 - 8) + FMath::Abs(I / 16 - 8);
		if (Full[I] != FMath::Min(4, Distance) || Limited[I] != FMath::Min(4, Distance + 1))
		{
			AddError(FString::Printf(TEXT("第 %d 块升档或回退不完整"), I));
			return false;
		}
	}
	TestTrue(TEXT("预算低于最粗档时显式拒绝"), Focus(Field, Target, Uniform[4] - 1).IsEmpty());

	// 两个焦点到外框的距离都足够，完整升档的费用相等。预算刚够一组，后编号的高优先级块先获得预算。
	constexpr int32 Other = 7 * 16 + 7;
	Desired.Init(4, 256);
	Desired[Target] = Desired[Other] = 0;
	TArray<float> Priority;
	Priority.Init(0.f, 256);
	Priority[Target] = 2.f;
	Priority[Other] = 1.f;
	TestTrue(TEXT("精确计入接缝，按优先级分配最后一面"), Grid::FitLevels(Field, Desired, Priority, 121650) == Full);
	Swap(Priority[Target], Priority[Other]);
	TestTrue(TEXT("交换优先级后对称换档"), Grid::FitLevels(Field, Desired, Priority, 121650) == Focus(Field, Other, 121650));

	// 冰水可见时，远端干脊的最粗档可能被限制到 L1。相机只请求 L4 时也应保留这圈几何。
	TArray<uint8> Coarsest;
	Coarsest.Init(4, 256);
	Coarsest[Target] = 1;
	Desired.Init(4, 256);
	Priority.Init(0.f, 256);
	TestTrue(TEXT("预算充足也遵守视距以外的强制档位"),
		Grid::FitLevels(Field, Desired, Priority, 3000000, Coarsest) == Limited);
	TestTrue(TEXT("强制档连同过渡带少一面即拒绝"),
		Grid::FitLevels(Field, Desired, Priority, 53513, Coarsest).IsEmpty());

	// 左下角高优先级目标单独足以升至 L0，保护中心以后必须退让，且不能改变远端承诺的 L1。
	Desired[0] = 0;
	Priority[0] = 1000.f;
	const auto Corner = Focus(Field, 0, 3000000);
	const int64 Budget = Grid::CountTriangles(Field, Corner);
	const auto Protected = Grid::FitLevels(Field, Desired, Priority, Budget, Coarsest);
	if (!CheckLayout(*this, Field, Protected, TEXT("近景不得挤占干坡保护预算"))) { return false; }
	TestTrue(TEXT("保护远端并将剩余面数分给高优先级块"),
		Protected[Target] == 1 && Protected[0] > 0 && Protected[0] < 4
		&& Grid::CountTriangles(Field, Protected) <= Budget);
	TestTrue(TEXT("预算仅够强制布局时完全撤销额外升档"),
		Grid::FitLevels(Field, Desired, Priority, 53514, Coarsest) == Limited);
	return true;
}

#endif
