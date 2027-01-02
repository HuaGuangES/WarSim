// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Async/ParallelFor.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Tags/WSFUnitTags.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBattleLocalNavigationTest, "WarSim.M2.Battle.Navigation.LocalFlow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBattleLocalNavigationTest::RunTest(const FString&)
{
	// 采用非整块地图，同时验证完整调试视图的惰性构建与内部寻路互不干扰。
	FWSFBattleField25D Field;
	Field.Initialize(267, 257, 100.f, FVector2f(-13350.f, -12850.f));
	// 采样区外的孤立高点，初始 150 厘米可跨越，热改抓地力后不可跨越。
	Field.Cells[Field.GetCellIndex(28, 22)].BaseHeight = 90.f;
	FWSFBattleInitContext Context;
	auto* Surface = NewObject<UWSFTerrainProfile>();
	Context.TerrainPalette.Add(Surface);
	FWSFTroopTableRow Row;
	Row.MovementTypeTag = WSFTags::MoveType::Infantry;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Line"), 25, FVector2f(-1500, 100), 0.f});
	Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("Line"), 25, FVector2f(1500, -100), 180.f});
	FWSFBattleSimulation Local, Reference;
	for (auto* Sim : { &Local, &Reference })
	{
		if (!TestTrue(TEXT("建立同图对照"), Sim->InitializeBattle(Context, Field, {{ TEXT("Line"), Row }}, {})
			&& Sim->StartCombat())) { return false; }
	}
	Reference.TestProbe.bForceFullFlow = true;
	const int32 GroupIndex = Local.Squads[0].NavigationGroup;
	if (!TestTrue(TEXT("两军共用实体通行组"), GroupIndex > 0 && GroupIndex == Local.Squads[1].NavigationGroup
		&& GroupIndex == Reference.Squads[0].NavigationGroup)) { return false; }
	const auto& Group = Local.NavigationGroups[GroupIndex];
	const auto& Default = Local.NavigationGroups[0];
	auto OnlyLocal = [](const auto& Direction)
	{
		return Direction.bFullPending && Direction.Coverage.Width() > 0
			&& Direction.Local.GetAllocatedSize() > 0 && !Direction.Full.GetAllocatedSize();
	};
	auto OnlyFull = [](const auto& Direction)
	{
		return !Direction.bFullPending && !Direction.Coverage.Width()
			&& !Direction.Local.GetAllocatedSize() && Direction.Full.GetAllocatedSize() > 0;
	};
	for (int32 Tick = 1; Tick <= 65; ++Tick)
	{
		if (Tick == 8)
		{
			// 模拟交战中修改地表后行军重规划。索敌尚未复评，越界补全必须沿用全部旧输入。
			Surface->TraversalCostByMoveType.Add(Row.MovementTypeTag, 2.f);
			Surface->MaxClimbScale = .25f;
			const int32 Wet = Field.GetCellIndex(24, 21);
			for (auto* Sim : { &Local, &Reference })
			{
				auto& Env = Sim->GetEnvironmentSimulator();
				Env.SetWaterDepth(Wet, 40.f);
				Sim->PrepareMarchNavigation();
			}
			const auto Current = Local.GetNavigationCosts(GroupIndex);
			const auto Frozen = Local.GetSideFlowParams(Group).TerrainCosts;
			if (!TestTrue(TEXT("行军已热更，局部场仍持有原配表、抓地力及危险代价"),
				Current.PaletteTraversalCosts[0] == 2.f && Frozen.PaletteTraversalCosts[0] == 1.f
				&& Current.PaletteMaxClimbScales[0] == .25f && Frozen.PaletteMaxClimbScales[0] == 1.f
				&& Current.PaletteClimbHash != Frozen.PaletteClimbHash
				&& Current.ExternalCellCostPenalties[Wet] != Frozen.ExternalCellCostPenalties[Wet]
				&& OnlyLocal(Group.ToRight))) { return false; }
			// 不改动真实队列。远端虚拟单位越过四格余量，与仍在局部区内的读取并发。
			const FVector2f Far = Field.CellToWorldCenter(38, 29);
			const FVector2f Near = Local.GetUnits().Pos2D[0];
			FVector2f Unused;
			if (!TestTrue(TEXT("虚拟位置确实落在局部解之外"),
				!Group.ToRight.Local.TrySample(Field, Far, Unused)
				&& Group.ToRight.Local.TrySample(Field, Near, Unused))) { return false; }
			FVector2f Samples[32];
			ParallelFor(32, [&](int32 I)
			{
				Samples[I] = Local.SampleSideFlow(GroupIndex, true, I % 2 ? Near : Far);
			});
			const auto& Expected = Reference.GetSquadFlowField(FWSFSquadId(1));
			for (int32 I = 0; I < 32; ++I)
			{
				if (!TestTrue(TEXT("越界与区内并发采样均严格匹配旧整图解"),
					Samples[I] == Expected.SampleFlowVector(Field, I % 2 ? Near : Far))) { return false; }
			}
			if (!TestTrue(TEXT("只补全越界方向并释放局部块，另一侧仍为局部解"),
				!Samples[0].IsNearlyZero() && OnlyFull(Group.ToRight) && OnlyLocal(Group.ToLeft)
				&& Group.ToRight.Full.IsCellReachable(28, 22)
				&& Group.ToRight.Full.IntegrationCost == Expected.IntegrationCost)) { return false; }
		}
		if (Tick == 22 || Tick == 45)
		{
			// 在两次定时复评之间升起再抹平一道山脊，旧有向边缓存须同步失效。
			for (auto* Sim : { &Local, &Reference })
			{
				Sim->DeformTerrainCircle(FVector2f(0, 100), 490.f, Tick == 22 ? 1300.f : -1300.f);
			}
		}
		Local.StepFixedTick(1.f / 30.f);
		Reference.StepFixedTick(1.f / 30.f);
		if (Tick == 1)
		{
			if (!TestTrue(TEXT("无人引用的默认组两侧均不建场，实体两侧使用局部解"),
				!Default.ToRight.Full.GetAllocatedSize() && !Default.ToRight.Local.GetAllocatedSize()
				&& !Default.ToLeft.Full.GetAllocatedSize() && !Default.ToLeft.Local.GetAllocatedSize()
				&& OnlyLocal(Group.ToRight) && OnlyLocal(Group.ToLeft))) { return false; }
			const auto& Debug = Local.GetSquadFlowField(FWSFSquadId::Invalid());
			TestTrue(TEXT("未选中军团时 F3 只补全默认组单侧"),
				Debug.IsValidForField(Field) && &Debug == &Local.GetLeftToRightFlowField()
				&& OnlyFull(Default.ToRight) && !Default.ToLeft.Full.GetAllocatedSize());
			TestTrue(TEXT("无效组不触发索引或误用默认方向"),
				!Local.CompleteSideFlow(INDEX_NONE, true).IsValidForField(Field)
				&& Local.SampleSideFlow(Local.NavigationGroups.Num(), true, {}).IsZero());
		}
		if (Tick == 18)
		{
			const auto Published = Local.GetSideFlowParams(Group).TerrainCosts;
			TestTrue(TEXT("复评发布新快照并释放旧整图，高点现已不可达"),
				Published.PaletteTraversalCosts[0] == 2.f && Published.PaletteMaxClimbScales[0] == .25f
				&& Published.PaletteClimbHash == Local.PaletteClimbHash && OnlyLocal(Group.ToRight)
				&& !Reference.GetSquadFlowField(FWSFSquadId(1)).IsCellReachable(28, 22));
		}
		const auto& A = Local.GetUnits();
		const auto& B = Reference.GetUnits();
		if (A.NumUnits != B.NumUnits
			|| FMemory::Memcmp(A.Pos2D.GetData(), B.Pos2D.GetData(), A.NumUnits * sizeof(FVector2f))
			|| FMemory::Memcmp(A.Vel2D.GetData(), B.Vel2D.GetData(), A.NumUnits * sizeof(FVector2f)))
		{
			AddError(FString::Printf(TEXT("第 %d 步单兵位置或速度与完整流场不一致"), Tick));
			return false;
		}
		if (Tick == 8 || Tick == 30 || Tick == 65)
		{
			for (const auto Id : { FWSFSquadId(1), FWSFSquadId(2) })
			{
				const auto& Actual = Local.GetSquadFlowField(Id);
				const auto& Expected = Reference.GetSquadFlowField(Id);
				if (!TestTrue(TEXT("按需读取的两侧完整场与全图解一致"), Actual.IsValidForField(Field)
					&& Actual.IntegrationCost == Expected.IntegrationCost && Actual.FlowVectors == Expected.FlowVectors))
				{
					return false;
				}
			}
		}
	}
	Local.ReleaseSession();
	TestTrue(TEXT("释放会话清理代价快照，默认组查询保持安全"),
		!Local.SideFlowHazards.GetAllocatedSize() && !Local.SideFlowClimbScales.GetAllocatedSize()
		&& !Local.GetLeftToRightFlowField().IsValidForField(Field));
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
