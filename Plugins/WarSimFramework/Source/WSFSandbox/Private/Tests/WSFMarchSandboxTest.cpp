// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFMarchTestScene.h"

#include "EngineUtils.h"
#include "Misc/AutomationTest.h"

/**
 * @file WSFMarchSandboxTest.cpp
 * @brief 通过场景入口和真实战局时钟运行导航对照。场景决定兵种顺序、摆放与观察点，
 *        断言覆盖输入、空间结果与状态同步，单步和正常时间推进不各自实现仿真。
 */
namespace WSFMarchTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationGateTest, "WarSim.M3.Navigation.Gates", Flags)

	bool FWSFNavigationGateTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("读取通用模式、预设和多门场景"), Lab.Initialize(true)))
		{
			return false;
		}
		auto* Battle = Lab.Scene->GetBattle();
		Battle->Tick(0.5f);
		TestTrue(TEXT("初始暂停"), Battle->IsBattlePaused() && Lab.Frame() == 0);
		TestTrue(TEXT("默认经主门到达"), Lab.FinishMarch(0));
		const int64 Baseline = Lab.Frame();
		TestTrue(TEXT("同条件重开"), Lab.Scene->RestartScenario({}));
		Battle->SetBattlePaused(false);
		for (int32 I = 0; I < 16; ++I)
		{
			Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
		}
		TestTrue(TEXT("由世界子系统唯一推进"), Lab.Frame() == 16);
		TestTrue(TEXT("中途关主门"), Lab.ToggleGate(0));
		TestTrue(TEXT("改道次门全员到达"), Lab.FinishMarch(1));
		TestTrue(TEXT("绕行比直达耗时长"), Lab.Frame() > Baseline);
		AddInfo(FString::Printf(TEXT("初始直达 %lld 帧，途中关主门 %lld 帧"), Baseline, Lab.Frame()));

		Lab.Scene->RestartScenario({});
		const FVector2f Start = Lab.Members()[0].Position;
		Lab.ToggleGate(0);
		Lab.ToggleGate(1);
		const auto Count = Lab.Members().Num();
		{
			const WSFMarchSandbox::FReadout Readout(*Lab.Scene);
			TestFalse(TEXT("两门全闭，起点流场不可达"), Readout.Navigation.Flow.IsWorldPosReachable(Lab.Field(), Start));
			TestTrue(TEXT("F3 使用实时集结流场"), Readout.Navigation.March && !Readout.Navigation.bPending
				&& &Readout.Navigation.Flow == &Lab.March()->GetFlow());
		}
		TestEqual(TEXT("所有成员均报告无路"), Lab.Progress().Stranded, Count);
		for (int32 I = 0; I < 90; ++I)
		{
			Lab.Scene->StepOnce();
		}
		// 开局从部署队列收拢到领袖周围，成员间的真实推挤允许领袖小幅让位。
		// 成阵后再逐帧检查全员，避免只看领袖的起终点而漏掉跟随者原地来回抖动。
		const auto Settled = Lab.Sim().GetUnits().Pos2D;
		TestTrue(TEXT("无路时全队留在起点附近"), !Lab.Members().ContainsByPredicate([&](const FWSFMarchMember& Member)
		{
			return !Member.Position.Equals(Start, 400.0f);
		}));
		for (int32 I = 0; I < 60; ++I)
		{
			Lab.Scene->StepOnce();
			if (!TestTrue(TEXT("关门等待期间全员保持稳定"), Lab.Progress().Stranded == Count
				&& !Lab.Members().ContainsByPredicate([&](const FWSFMarchMember& Member)
				{
					return !Member.Position.Equals(Settled[Member.UnitIndex], 0.1f);
				})))
			{
				return false;
			}
		}
		TestTrue(TEXT("重开主门"), Lab.ToggleGate(0));
		TestTrue(TEXT("无需重发目标即可继续"), Lab.FinishMarch(0));
		Lab.Scene->RestartScenario({});
		for (int32 I = 0; I < 10; ++I)
		{
			Lab.ToggleGate(0);
		}
		TestTrue(TEXT("连续开关后没有遗留障碍"), Lab.FinishMarch(0));
		TestEqual(TEXT("相同起点和终点复现原到达帧"), Lab.Frame(), Baseline);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationBodyTest, "WarSim.M3.Navigation.Clearance", Flags)

	bool FWSFNavigationBodyTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize(true))
		{
			return false;
		}
		FWSFScenarioOptions Setup;
		Setup.GateWidth = Lab.Mode->ComparisonGateWidth;
		if (!TestTrue(TEXT("窄门部署"), Lab.Scene->RestartScenario(Setup)))
		{
			return false;
		}
		Lab.ToggleGate(1);
		TestTrue(TEXT("标准体型通过窄门"), Lab.FinishMarch(0));
		Setup.CollisionRadius = Lab.Mode->ComparisonRadius;
		TestTrue(TEXT("宽体重新部署"), Lab.Scene->RestartScenario(Setup));
		Lab.ToggleGate(1);
		TestEqual(TEXT("相同窄门无法容纳宽体"), Lab.Progress().Stranded, Lab.Members().Num());
		Lab.ToggleGate(1);
		TestTrue(TEXT("扩大半径后走次门"), Lab.FinishMarch(1));

		Setup = {};
		Setup.MaxSlopeDegrees = Lab.Mode->ComparisonSlope;
		TestTrue(TEXT("降低爬坡能力后绕行"), Lab.Scene->RestartScenario(Setup) && Lab.FinishMarch(1));
		Setup = {};
		Setup.TerrainCost = Lab.Mode->ComparisonCost;
		if (!Lab.Scene->RestartScenario(Setup))
		{
			return false;
		}
		{
			const WSFMarchSandbox::FReadout Readout(*Lab.Scene);
			const auto& Costs = Readout.Navigation.Costs.PaletteTraversalCosts;
			const int32 Index = Lab.Scene->Preset->CostPaletteIndex;
			TestTrue(TEXT("地表代价传到通行组"), Costs.IsValidIndex(Index) && Costs[Index] == Setup.TerrainCost);
			TestTrue(TEXT("高代价的主门仍可站立"), Lab.Sim().GetObstacleField().IsFree(Lab.Field(),
				FVector2f(Lab.Scene->GetGates()[0].Center), Readout.Navigation.Body));
		}
		TestTrue(TEXT("代价变更影响路径选择"), Lab.FinishMarch(1));

		Setup = {};
		Setup.TroopRow = Lab.Troops[1];
		TestTrue(TEXT("骑兵使用表中通行能力绕坡"), Lab.Scene->RestartScenario(Setup) && Lab.FinishMarch(1));
		Setup.TroopRow = Lab.Troops[2];
		TestTrue(TEXT("卫队按自身坡度能力通过高地"), Lab.Scene->RestartScenario(Setup)
			&& WSFMarchSandbox::FReadout(*Lab.Scene).CanClimb(FVector2f(Lab.Scene->Preset->SlopeSamples[0])) && Lab.FinishMarch(0));
		const int64 GuardFrames = Lab.Frame();
		Setup.TroopRow = Lab.Troops[3];
		TestTrue(TEXT("弓手通过高地，行军快于卫队"),
			Lab.Scene->RestartScenario(Setup) && Lab.FinishMarch(0) && Lab.Frame() < GuardFrames);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationInputTest, "WarSim.M3.Navigation.Input", Flags)

	bool FWSFNavigationInputTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("地图使用通用模式并正确装配"), Lab.Initialize(true)))
		{
			return false;
		}
		const auto Squad = Lab.Scene->GetPrimarySquad();
		const auto Gate = Lab.Scene->GetGates()[0];
		const int32 Revision = Lab.Scene->Revision;
		TestFalse(TEXT("拒绝越界目标"), Lab.Scene->RequestMarch(Squad, FVector2D(Lab.Field().Origin2D) - FVector2D(1, 1)));
		TestFalse(TEXT("拒绝墙内目标"), Lab.Scene->RequestMarch(Squad, Gate.Center + Gate.Axis * Gate.Width));
		TestEqual(TEXT("拒绝操作不重算"), Lab.Scene->Revision, Revision);
		bool bOccupied = false;
		bool bSplit = false;
		for (int32 I = 0; I < 600; ++I)
		{
			Lab.Scene->StepOnce();
			if (Lab.Scene->IsGateOccupied(Gate.Key))
			{
				bOccupied = true;
				const auto Before = Lab.Members()[0].Position;
				if (Lab.ToggleGate(0) || Lab.Scene->GetGates()[0].bClosed || Before != Lab.Members()[0].Position)
				{
					AddError(TEXT("占门时必须拒绝关门且不移动成员"));
					return false;
				}
			}
			// 转向后最后一名编制成员不一定在队尾，必须按实际位置判定队伍分居门两侧。
			else if (Lab.Members().ContainsByPredicate([&](const auto& M) { return M.Position.X > Gate.Center.X; })
				&& Lab.Members().ContainsByPredicate([&](const auto& M) { return M.Position.X < Gate.Center.X; }))
			{
				bSplit = Lab.ToggleGate(0);
				break;
			}
		}
		TestTrue(TEXT("实际验证了占门拒绝"), bOccupied);
		TestTrue(TEXT("跨门期间能在空隙关门"), bSplit);
		TestTrue(TEXT("已过门的继续前进，未过门的改走次门"), Lab.FinishMarch(1));
		TestTrue(TEXT("允许反向改目标"), Lab.Scene->RequestMarch(Squad, Gate.Center + FVector2D(-1600, -500)));
		TestTrue(TEXT("反向到达"), Lab.FinishMarch(1));

		TestTrue(TEXT("手动取消布阵行军"), Lab.Scene->CancelMarch(Squad));
		const WSFSandboxNavigation::FFlowView View(Lab.Sim(), Squad);
		TestTrue(TEXT("撤令后 F3 不缓存旧路径"), !View.March && !View.Representative()
			&& &View.Flow == &Lab.Sim().GetSquadFlowField(Squad));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationTerrainTest, "WarSim.M3.Navigation.Terrain", Flags)

	bool FWSFNavigationTerrainTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize(true))
		{
			return false;
		}
		const auto& Field = Lab.Field();
		const auto& Preset = *Lab.Scene->Preset;
		const FVector2f Center(Lab.Scene->GetGates()[0].Center);
		const FVector2f Slope(Preset.SlopeSamples[0]);
		const FIntPoint Forest = Field.WorldToCell(FVector2f(Preset.TerrainSamples[0]));
		const FIntPoint Water = Field.WorldToCell(FVector2f(Preset.TerrainSamples[1]));
		if (!Field.IsValidCell(Forest) || !Field.IsValidCell(Water))
		{
			AddError(TEXT("地表观察点越界"));
			return false;
		}
		{
			const WSFMarchSandbox::FReadout Readout(*Lab.Scene);
			TestEqual(TEXT("坡顶六米"), Field.SampleGroundHeight(Center), 600.0f);
			TestEqual(TEXT("主坡约三十一度"), FMath::RoundToInt(Readout.SlopeDegrees(Slope)), 31);
			TestEqual(TEXT("缓坡约十七度"), FMath::RoundToInt(Readout.SlopeDegrees(FVector2f(Preset.SlopeSamples[1]))), 17);
			TestEqual(TEXT("步兵林地代价"), Readout.GroundCost(Forest), 1.3f);
			TestEqual(TEXT("步兵浅滩代价"), Readout.GroundCost(Water), 1.6f);
			TestEqual(TEXT("浅滩保留湿滑抓地力"),
				Readout.Navigation.Costs.GetPaletteClimbScale(Field.GetCell(Water).TerrainPaletteIndex), 0.7f);
		}

		// 仅比较无推挤且处于相同地表区间的速度。用坡面采样点与门心的水平距离选取左右两段。
		const float SampleDistance = FMath::Abs(Slope.X - Center.X);
		float Plain = 0, Up = 0, Down = 0;
		for (int32 I = 0; I < 1200 && !Lab.Arrived(); ++I)
		{
			Lab.Scene->StepOnce();
			const auto& First = Lab.Members()[0];
			if (!First.bPushed)
			{
				const float X = First.Position.X - Center.X;
				if (X < -2.5f * SampleDistance) { Plain = FMath::Max(Plain, First.ActualSpeed); }
				if (FMath::Abs(X + SampleDistance) < Field.CellSize) { Up = FMath::Max(Up, First.ActualSpeed); }
				if (FMath::Abs(X - SampleDistance) < Field.CellSize) { Down = FMath::Max(Down, First.ActualSpeed); }
			}
		}
		TestTrue(TEXT("实际上坡减速且下坡快于上坡"), Up > 0 && Up < Plain && Down > Up);
		AddInfo(FString::Printf(TEXT("步兵实测水平速度，草原 %.1f，上坡 %.1f，下坡 %.1f cm/s"), Plain, Up, Down));

		FWSFScenarioOptions Setup;
		Setup.TroopRow = Lab.Troops[1];
		if (!Lab.Scene->RestartScenario(Setup))
		{
			return false;
		}
		{
			const WSFMarchSandbox::FReadout Readout(*Lab.Scene);
			TestEqual(TEXT("骑兵林地代价"), Readout.GroundCost(Forest), 2.1f);
			TestEqual(TEXT("骑兵浅滩代价"), Readout.GroundCost(Water), 1.9f);
			TestFalse(TEXT("骑兵无法翻越主坡"), Readout.CanClimb(Slope));
		}
		Lab.ToggleGate(0);
		TestTrue(TEXT("骑兵穿过林地与浅滩"), Lab.FinishMarch(1));
		const int64 Weighted = Lab.Frame();
		Setup.bUniformCost = true;
		Setup.TerrainCost = 1;
		TestTrue(TEXT("统一代价后仍走同一通道"), Lab.Scene->RestartScenario(Setup) && Lab.ToggleGate(0) && Lab.FinishMarch(1));
		TestTrue(TEXT("林地与浅滩阻力实际延长行军时间"), Lab.Frame() < Weighted);
		AddInfo(FString::Printf(TEXT("骑兵绕行计时，地表代价 %lld 帧，统一代价 %lld 帧"), Weighted, Lab.Frame()));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationPushTest, "WarSim.M3.Navigation.Push", Flags)

	bool FWSFNavigationPushTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize(true))
		{
			return false;
		}
		FWSFScenarioOptions Setup;
		Setup.GateWidth = Lab.Mode->ComparisonGateWidth;
		if (!Lab.Scene->RestartScenario(Setup) || !Lab.ToggleGate(1))
		{
			return false;
		}
		const float Radius = WSFMarchSandbox::FReadout(*Lab.Scene).Navigation.Body.Radius;
		float MinDistance = MAX_flt;
		int32 MaxCompressionFrames = 0;
		int32 CompressionFrames = 0;
		for (int32 I = 0; I < 1500 && !Lab.Arrived(); ++I)
		{
			Lab.Scene->StepOnce();
			const auto& Members = Lab.Members();
			float Nearest = MAX_flt;
			for (int32 A = 0; A < Members.Num(); ++A)
			{
				for (int32 B = 0; B < A; ++B)
				{
					Nearest = FMath::Min(Nearest, FVector2f::Distance(Members[A].Position, Members[B].Position));
				}
			}
			MinDistance = FMath::Min(MinDistance, Nearest);
			CompressionFrames = Nearest < Radius * 1.8f ? CompressionFrames + 1 : 0;
			MaxCompressionFrames = FMath::Max(CompressionFrames, MaxCompressionFrames);
		}
		AddInfo(FString::Printf(TEXT("窄门推挤 %d 帧，最小中心距 %.2f cm，连续压缩超过直径一成的最长时间 %d 帧"),
			Lab.Scene->PushFrames, MinDistance, MaxCompressionFrames));
		TestTrue(TEXT("门前发生真实推挤"), Lab.Scene->PushFrames > 0);
		TestTrue(TEXT("不出现圆心重合或长时间深度交叠"), MinDistance >= Radius * 1.5f && MaxCompressionFrames < 10);
		TestTrue(TEXT("狭道疏通后全员归位"), Lab.Arrived());
		for (const auto& Member : Lab.Members())
		{
			TestTrue(TEXT("推挤后回到实际槽位"), Member.Position.Equals(Lab.March()->GetGoal() + Member.Offset, 0.1f));
		}
		TestTrue(TEXT("重开清空推挤状态"), Lab.Scene->RestartScenario(Setup) && Lab.Scene->PushFrames == 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchOverlayTest, "WarSim.M3.Navigation.Overlay", Flags)

	bool FWSFMarchOverlayTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("读取行军对照场"), Lab.Initialize(true)))
		{
			return false;
		}

		// 对比同一输入序列的逐帧位置。透视只读，不可重算仿真路径或改变任何成员的运动。
		auto Record = [&](bool bInspect, TArray<FVector2f>& Trace)
		{
			for (int32 I = 0; I < 90; ++I)
			{
				if ((I == 16 && !Lab.ToggleGate(0)) || !Lab.Scene->StepOnce())
				{
					return false;
				}
				if (bInspect)
				{
					const WSFSandboxNavigation::FFlowView View(Lab.Sim(), Lab.Scene->GetPrimarySquad());
					const auto* Member = View.Representative();
					if (!Member || Member->Route.Waypoints.IsEmpty())
					{
						return false;
					}
					FVector2f Last = Member->Position;
					bool bContinuous = true;
					View.VisitRoute([&](FVector2f A, FVector2f B)
					{
						bContinuous &= A == Last && FVector2f::Distance(A, B) <= Lab.Field().CellSize + 0.01f;
						Last = B;
					});
					if (!bContinuous || Last != Member->Route.Waypoints.Last())
					{
						return false;
					}
				}
				for (const auto& Member : Lab.Members())
				{
					Trace.Add(Member.Position);
				}
			}
			return true;
		};
		TArray<FVector2f> Reference, Visible;
		TestTrue(TEXT("记录未开启透视的轨迹"), Record(false, Reference));
		TestTrue(TEXT("槽位线随地面连续采样并抵达当前末路点"), Lab.Scene->RestartScenario({}) && Record(true, Visible));
		TestTrue(TEXT("检查透视路线不改变任何一帧的位置"), !Reference.IsEmpty() && Reference == Visible);

		auto& Sim = Lab.Scene->GetBattle()->GetSimulation();
		Sim.GetBattleFieldMutable();
		{
			const WSFSandboxNavigation::FFlowView View(Sim, Lab.Scene->GetPrimarySquad());
			TestTrue(TEXT("地表变动后隐藏旧的槽位线"), View.bPending && !View.Representative());
		}
		TestTrue(TEXT("刷新后恢复实时路线"), Sim.RefreshDeploymentMarches()
			&& WSFSandboxNavigation::FFlowView(Sim, Lab.Scene->GetPrimarySquad()).Representative() != nullptr);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationVariantTest, "WarSim.M3.Navigation.Variant", Flags)

	bool FWSFNavigationVariantTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("读取行军对照场"), Lab.Initialize(true)))
		{
			return false;
		}

		// 模拟作者派生一套内容。所有写入只针对临时世界中的对象与资产副本。
		auto* Original = Lab.Scene->Preset.Get();
		const auto* Base = Original->TroopTable->FindRow<FWSFTroopTableRow>(Lab.Troops[0], TEXT("MarchVariant"));
		const FVector2f Sample(Original->SlopeSamples[0]);
		const float OldSlope = WSFMarchSandbox::FReadout(*Lab.Scene).SlopeDegrees(Sample);
		const auto OriginalGate = Lab.Scene->GetGates()[0];
		TActorIterator<AWSFScenarioBarrier> It(Lab.World);
		auto* Wall = It ? *It : nullptr;
		if (!TestTrue(TEXT("原场景使用两扇门的墙体和有效兵种"), Base && Wall && Wall->Gates.Num() == 2))
		{
			return false;
		}
		const float Offset = Wall->Gates[0].Offset;
		const float Separation = Offset - Wall->Gates[1].Offset;
		const float Step = Lab.Field().CellSize;
		// 第三门摆在次门关于主门的对称位置。再将主门沿墙身向新门移动一格。
		FWSFScenarioGate Extra = Wall->Gates[1];
		Extra.Key = TEXT("ExtraGate");
		Extra.Label = FText::FromString(TEXT("增设门"));
		Extra.Offset = Offset + Separation;
		Wall->Gates[0].Offset += FMath::Sign(Separation) * Step;
		Wall->Gates.Add(Extra);

		auto* Variant = DuplicateObject(Original, Lab.Scene);
		Variant->RandomSeed ^= 0x1357;
		Variant->TroopTable = DuplicateObject(Original->TroopTable.Get(), Variant);
		Variant->FieldAsset = DuplicateObject(Original->FieldAsset.Get(), Variant);
		const FName NewName(TEXT("VariantTroop"));
		auto NewTroop = *Base;
		NewTroop.DisplayName = FText::FromString(TEXT("新编部队"));
		NewTroop.MoveSpeed *= 1.25f;
		Variant->TroopTable->AddRow(NewName, NewTroop);
		Variant->TroopChoices.Insert(NewName, 0);
		auto& Terrain = Variant->FieldAsset->Field;
		for (auto& Cell : Terrain.Cells)
		{
			Cell.BaseHeight *= 0.5f;
		}
		Lab.Scene->Preset = Variant;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = NewName;
		if (!TestTrue(TEXT("从派生预设重新装配"), Lab.Scene->RestartScenario(Setup))
			|| !TestTrue(TEXT("新门和成员已装配"), Lab.Scene->GetGates().Num() == 3 && !Lab.Members().IsEmpty()))
		{
			return false;
		}

		{
			const WSFMarchSandbox::FReadout Readout(*Lab.Scene);
			const auto& Gates = Lab.Scene->GetGates();
			TestTrue(TEXT("界面按派生预设显示新增兵种"), Lab.Scene->GetTroopNames().IndexOfByKey(NewName) == 0
				&& Readout.TroopLabel(Lab.Scene->GetTroopName()) == NewTroop.DisplayName.ToString());
			TestEqual(TEXT("仿真使用新表行速度"),
				Lab.Sim().GetUnits().MoveSpeed[Lab.Members()[0].UnitIndex], NewTroop.MoveSpeed);
			TestTrue(TEXT("地表坡度读数随高度场同步变化"), Readout.SlopeDegrees(Sample) < OldSlope);
			TestTrue(TEXT("主门坐标随摆放改变"), Gates[0].Center.Equals(OriginalGate.Center
				+ OriginalGate.Axis * (FMath::Sign(Separation) * Step), 0.01));
			TestTrue(TEXT("新门键与标签按摆放顺序装配"), Gates[2].Key == Extra.Key && Gates[2].Label.EqualTo(Extra.Label));
		}

		TestTrue(TEXT("关闭全部门后无路可走"), Lab.ToggleGate(0) && Lab.ToggleGate(1) && Lab.ToggleGate(2)
			&& Lab.Progress().Stranded == Lab.Members().Num());
		TestTrue(TEXT("只开新增门，队伍重算并通过"), Lab.ToggleGate(2) && Lab.FinishMarch(2));
		TestFalse(TEXT("原兵种表保留原样"), Original->TroopTable->GetRowMap().Contains(NewName));
		TestTrue(TEXT("原场地和预设保留原样"), !Original->TroopChoices.Contains(NewName)
			&& Original->RandomSeed != Variant->RandomSeed
			&& Original->FieldAsset->Field.SampleGroundHeight(Sample) > Terrain.SampleGroundHeight(Sample));
		return true;
	}
}

#endif
