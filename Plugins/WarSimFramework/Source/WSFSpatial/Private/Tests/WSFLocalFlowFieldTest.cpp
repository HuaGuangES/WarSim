// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Navigation/WSFFlowField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFLocalFlowFieldTest, "WarSim.M1.Spatial.LocalFlowField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFLocalFlowFieldTest::RunTest(const FString&)
{
	// 两轴尾块均不完整。格长和原点可精确表示，格心、格边和四格交点都能稳定落在指定位置。
	constexpr int32 Width = 83, Height = 69;
	constexpr float Size = 128.f;
	FWSFBattleField25D Field;
	Field.Initialize(Width, Height, Size, FVector2f(-3159.25f, -1201.5f));
	FWSFFlowFieldCostParams Params;
	FWSFFlowField25D Full;
	FWSFLocalFlowField25D Local;
	FVector2f Out;
	TestFalse(TEXT("尚未建场不能返回方向"), Local.TrySample(Field, Field.CellToWorldCenter(16, 16), Out));

	// 完整流场每轮重新生成。对照公开的连续采样结果，同时覆盖坡度筛选、不可达角和最近格回退。
	auto Check = [&](const TCHAR* Label, FVector2f Position)
	{
		const FVector2f Expected = Full.SampleFlowVector(Field, Position);
		FVector2f Actual(7.f, 9.f);
		const bool bSampled = Local.TrySample(Field, Position, Actual);
		if (!bSampled || FMemory::Memcmp(&Expected, &Actual, sizeof(FVector2f)) != 0)
		{
			AddError(FString::Printf(TEXT("%s，位置 (%.3f, %.3f)，采样成功 %d，完整方向位 %08x/%08x，局部方向位 %08x/%08x"),
				Label, Position.X, Position.Y, int32(bSampled), FMath::AsUInt(Expected.X), FMath::AsUInt(Expected.Y),
				FMath::AsUInt(Actual.X), FMath::AsUInt(Actual.Y)));
			return false;
		}
		return true;
	};
	auto Compare = [&](const TCHAR* Label, TConstArrayView<FIntPoint> Goals, FIntRect Region, bool bReuse)
	{
		Full.GenerateFlowField(Field, Goals, Params);
		Local.Build(Field, Goals, Params, Region, bReuse);
		// 每个插值方格都必须实际采到。只有地图末行、末列可借助地图边界钳制重复最外的格心。
		const int32 EndX = Region.Max.X == Width ? Width : Region.Max.X - 1;
		const int32 EndY = Region.Max.Y == Height ? Height : Region.Max.Y - 1;
		for (int32 Y = Region.Min.Y; Y < EndY; ++Y)
		{
			for (int32 X = Region.Min.X; X < EndX; ++X)
			{
				const FVector2f Center = Field.CellToWorldCenter(X, Y);
				if (!Check(Label, Center) || !Check(Label, Center + FVector2f(39.25f, 17.75f))) { return false; }
				if (X + 1 < Width && Y + 1 < Height
					&& (!Check(Label, Center + FVector2f(64.f, 64.f))
						|| !Check(Label, Center + FVector2f(107.f, 83.f)))) { return false; }
			}
		}
		return true;
	};

	const float Costs[] = {1.f, .75f, 0.f};
	const float Climb[] = {1.f, .25f, 0.f};
	TArray<float> Penalties;
	Penalties.SetNumZeroed(Field.GetNumCells());
	Params.TerrainCosts.PaletteTraversalCosts = Costs;
	Params.TerrainCosts.PaletteMaxClimbScales = Climb;
	Params.TerrainCosts.ExternalCellCostPenalties = Penalties;
	Params.TerrainCosts.DownhillSlopePenaltyScale = .5f;
	Params.MaxClimbHeightDelta = 8.f;
	for (int32 Y = 0; Y < Height; ++Y)
	{
		for (int32 X = 0; X < Width; ++X)
		{
			auto& Cell = Field.GetCellMutable(X, Y);
			Cell.BaseHeight = float(2 * FMath::Abs(X % 24 - 12) + FMath::Abs(Y % 18 - 9));
			Cell.TerrainPaletteIndex = X == 24 && Y < 25 ? 2 : (X + Y) % 7 == 0 ? 1 : 0;
			if ((3 * X + Y) % 17 == 0) { Penalties[Field.GetCellIndex(X, Y)] = 1.25f; }
		}
	}
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field, 0.f);
	Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
		Field, Field.CellToWorldCenter(31, 16), FVector2f(380.f, 4.f), .37f));
	Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Field.CellToWorldCenter(16, 31), 32.f));
	Params.ObstacleField = &Obstacles;
	Params.ObstacleProbeRadius = 18.f;
	const FIntRect Window(13, 11, 36, 35);
	const FIntPoint Near[] = {FIntPoint(15, 15), FIntPoint(32, 31), FIntPoint(15, 15), FIntPoint(-1, 0)};
	const FIntPoint Far[] = {FIntPoint(Width - 1, Height - 1)};
	const FIntPoint Invalid[] = {FIntPoint(24, 16), FIntPoint(Width, 0)};
	if (!Compare(TEXT("跨块坡面、多目标、重复种子和亚格障碍"), Near, Window, false)) { return false; }
	TestFalse(TEXT("采样点在窗口内但左侧插值角在外"),
		Local.TrySample(Field, Field.CellToWorldCenter(13, 16) - FVector2f(1.f, 0.f), Out));
	TestFalse(TEXT("右侧插值角越过半开上界"),
		Local.TrySample(Field, Field.CellToWorldCenter(35, 16) + FVector2f(1.f, 0.f), Out));
	TestFalse(TEXT("可通行的图内远点仍须回退完整流场"), Local.TrySample(Field, Field.CellToWorldCenter(70, 60), Out));
	if (!Compare(TEXT("目标移至尾块，沿用通行判定"), Far, Window, true)
		|| !Compare(TEXT("窗口移到尾块，搜索方向反转"), Near, FIntRect(62, 47, Width, Height), true)) { return false; }
	TestFalse(TEXT("不能从旧窗口读回上轮方向"), Local.TrySample(Field, Field.CellToWorldCenter(16, 16), Out));
	if (!Compare(TEXT("地图起始边缘"), Far, FIntRect(0, 0, 19, 18), true)
		|| !Check(TEXT("地图原点的插值角钳制"), Field.Origin2D)
		|| !Compare(TEXT("空目标清除旧方向"), {}, Window, true)
		|| !Compare(TEXT("种子均越界或禁行"), Invalid, Window, true)
		|| !Compare(TEXT("重新设置有效目标"), Near, Window, true)) { return false; }

	// 在第 31/32 列区块接缝处筑起纵贯全图的陡壁。目标只隔四格，唯一通道却远在第 67 行。
	// 采样窗口限制的是输出位置，不能裁剪反向搜索的路径。每次改变通行条件都显式作废缓存。
	Params.ObstacleField = nullptr;
	for (auto& Cell : Field.Cells) { Cell = FWSFBattleCell(); }
	for (float& Penalty : Penalties) { Penalty = 0.f; }
	// 单个孤立高台会剩下一个可站立却永远不会出堆的点。窗口边界闭合后应保持它不可达。
	Field.GetCellMutable(22, 20).BaseHeight = 256.f;
	if (!Compare(TEXT("孤岛与窗口边界"), Near, Window, false)) { return false; }
	Field.GetCellMutable(22, 20).BaseHeight = 0.f;
	for (int32 Y = 0; Y < Height; ++Y) { Field.GetCellMutable(32, Y).BaseHeight = 256.f; }
	const FIntRect Passage(27, 12, 38, 21);
	const FIntPoint Across[] = {FIntPoint(35, 16)};
	const FVector2f Start = Field.CellToWorldCenter(31, 16);
	auto CheckPassage = [&](const TCHAR* Label, bool bOpen)
	{
		if (!Compare(Label, Across, Passage, false)) { return false; }
		return TestTrue(Label, Full.IsCellReachable(31, 16) == bOpen && Local.TrySample(Field, Start, Out)
			&& (bOpen ? Out.Y > 0.f : Out.IsZero()));
	};
	if (!CheckPassage(TEXT("隔墙不可达，窗口内成功返回零方向"), false)) { return false; }
	Field.GetCellMutable(32, 67).BaseHeight = 0.f;
	if (!CheckPassage(TEXT("挖开远端通道，沿墙向远处绕行"), true)) { return false; }

	// 薄门只截断跨格连线，格心仍可站立。开门后沿用同一障碍对象，旧的有向跨格结果须失效。
	Obstacles.Reset();
	Obstacles.RebuildFromField(Field, 0.f);
	const auto Gate = Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
		Field, Field.CellToWorldCenter(31, 67) + FVector2f(64.f, 0.f), FVector2f(3.f, 64.f)));
	Params.ObstacleField = &Obstacles;
	if (!CheckPassage(TEXT("薄门封死唯一通道"), false)) { return false; }
	if (!TestTrue(TEXT("移除跨块薄门"), Obstacles.SetObstacleEnabled(Field, Gate, false))
		|| !CheckPassage(TEXT("开门恢复远端路线"), true)) { return false; }
	Penalties[Field.GetCellIndex(32, 67)] = -1.f;
	if (!CheckPassage(TEXT("原地改写外部代价后通道禁行"), false)) { return false; }

	// 百万格平地的存储上限按实际触达区域检查。空目标也要返回有效零方向，
	// 不能为通过旧完整场的尺寸检查而先分配百万个积分、方向或堆槽。
	Field.Initialize(1024, 1024, Size);
	Params = FWSFFlowFieldCostParams();
	const FIntRect Center(492, 496, 532, 528);
	const FIntPoint Goal[] = {FIntPoint(526, 512)};
	Local.Build(Field, {}, Params, Center);
	TestTrue(TEXT("空目标释放工作区且覆盖内返回零方向"), !Local.GetAllocatedSize()
		&& Local.TrySample(Field, Field.CellToWorldCenter(512, 512), Out) && Out.IsZero());
	Local.Build(Field, Goal, Params, Center, true);
	const SIZE_T SmallBytes = Local.GetAllocatedSize();
	TestTrue(TEXT("局部平地建场按触达块分配"), SmallBytes > 0 && SmallBytes < 2 * 1024 * 1024
		&& Local.TrySample(Field, Field.CellToWorldCenter(512, 512), Out) && Out.X > 0.f);
	Local.Build(Field, Goal, Params, Center, true);
	TestTrue(TEXT("同一窗口重复求解不扩容"), Local.GetAllocatedSize() == SmallBytes);
	// 连续移动窗口，确保缓存回收后坐标、堆槽和通行掩码仍能复用。
	for (int32 X = 64; X < 970; X += 48)
	{
		const FIntPoint Moving[] = {FIntPoint(X + 9, 512)};
		Local.Build(Field, Moving, Params, FIntRect(X - 10, 502, X + 11, 523), true);
		if (!TestTrue(TEXT("移动窗口复用后方向保持正确"), Local.TrySample(Field, Field.CellToWorldCenter(X, 512), Out)
			&& Out.X > 0.f && Local.GetAllocatedSize() < 3 * 1024 * 1024)) { return false; }
	}
	AddInfo(FString::Printf(TEXT("局部流场 1024²，40 × 32 单侧窗口，数组容量 %llu 字节"), uint64(SmallBytes)));
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
