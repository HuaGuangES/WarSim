// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFMarchTestScene.h"
#include "Tags/WSFUnitTags.h"
#include "UI/WSFMarchSandbox.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Determinism/WSFFloatDeterminism.h"

/**
 * @file WSFMarchTacticsTest.cpp
 * @brief 从插件内的行军对照场读取编组。测试不直接修改仿真状态，确保调试面板不参与规则计算。
 */
namespace WSFMarchTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecoveryReadout, "WarSim.M3.Formation.Recovery",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FRecoveryReadout::RunTest(const FString&)
	{
		WSFMarchSandbox::FRecovery Data;
		Data.Sample(1, false, 0, 5, 700);
		TestEqual(TEXT("行军偏差不触发受击计时"), Data.Hit, int64(INDEX_NONE));
		Data.Sample(2, true, 4, 5, 120);
		Data.Sample(4, false, 4, 5, 210);
		Data.Sample(18, false, 3, 5, 300);
		Data.Sample(19, false, 4, 5, 80);
		Data.Sample(19, false, 4, 5, 80);
		Data.Sample(33, false, 4, 5, 70);
		TestTrue(TEXT("掉队打断稳定期，暂停不计时"), Data.Recovered == INDEX_NONE && Data.Peak == 300);
		Data.Sample(34, false, 4, 5, 60);
		TestEqual(TEXT("持续半秒后记录恢复帧"), Data.Recovered, int64(34));
		Data.Sample(40, true, 0, 4, 140);
		TestTrue(TEXT("后续冲击重新计时"), Data.Hit == 40 && Data.Peak == 140 && Data.Recovered == INDEX_NONE);
		return true;
	}

	/** 复用实际摆放。三支军团分别受令交叉行进，再合并选中穿过屏障，核对移动与重开隔离。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiSquadField, "WarSim.M3.Formation.Movement",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FMultiSquadField::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("装配多军团训练场"), Lab.Initialize(false, TEXT("WSF.FormationComparison"))))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto A = Scene.GetSquadByNumber(1);
		const auto B = Scene.GetSquadByNumber(2);
		const auto C = Scene.GetSquadByNumber(3);
		const auto Enemy = Scene.GetSquadByNumber(4);
		const auto& Sim = Lab.Sim();
		if (!TestTrue(TEXT("三支独立友军和一支对手，布阵时没有预置军令"), Sim.GetSquads().Num() == 4
			&& !Sim.GetSquadMarch(A) && !Sim.GetSquadMarch(B) && !Sim.GetSquadMarch(C)
			&& Scene.GetSquadTroop(A) == TEXT("Guard") && Scene.GetSquadTroop(B) == TEXT("Archer")
			&& Scene.GetSquadTroop(C) == TEXT("Cavalry") && Scene.GetGates().Num() == 2))
		{
			return false;
		}
		// 通过实际资产装配后的快照检查，避免只更新生成脚本而漏掉已交付的兵种表。
		const auto* Guard = Sim.GetSquads().FindByPredicate([A](const auto& Row) { return Row.SquadId == A; });
		const auto* Archer = Sim.GetSquads().FindByPredicate([B](const auto& Row) { return Row.SquadId == B; });
		TestTrue(TEXT("卫队和弓手使用各自的侧背防护，重甲受罚较轻"), Guard && Archer
			&& FMath::IsNearlyEqual(Guard->SoldierDefaults.FrontDefenseCos, 0.173648f, 0.00001f)
			&& FMath::IsNearlyEqual(Guard->SoldierDefaults.RearDefenseCos, 0.766044f, 0.00001f)
			&& FMath::IsNearlyEqual(Archer->SoldierDefaults.FrontDefenseCos, 0.707107f, 0.00001f)
			&& FMath::IsNearlyEqual(Archer->SoldierDefaults.RearDefenseCos, 0.342020f, 0.00001f)
			&& Guard->SoldierDefaults.FlankDamageMultiplier == 1.05f && Archer->SoldierDefaults.FlankDamageMultiplier == 1.2f
			&& Guard->SoldierDefaults.RearDamageMultiplier == 1.15f && Archer->SoldierDefaults.RearDamageMultiplier == 1.4f
			&& Guard->SoldierDefaults.FlankMoraleShockMultiplier == 1.2f && Archer->SoldierDefaults.FlankMoraleShockMultiplier == 1.8f
			&& Guard->SoldierDefaults.RearMoraleShockMultiplier == 1.6f && Archer->SoldierDefaults.RearMoraleShockMultiplier == 2.6f);
		const auto Arrived = [&](FWSFSquadId Id)
		{
			return Scene.GetMarchProgress(Id).Status == EWSFMarchStatus::Arrived;
		};
		if (!TestTrue(TEXT("互换上下侧行进方向，中央军团不受令"), Scene.RequestMarch(A, FVector2D(-1300, 1950))
			&& Scene.RequestMarch(C, FVector2D(-1300, -1950)) && !Sim.GetSquadMarch(B)))
		{
			AddError(Scene.LastMessage);
			return false;
		}
		for (int32 I = 0; I < 1500 && (!Arrived(A) || !Arrived(C)); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		TestTrue(TEXT("交叉后两队各自恢复阵型"), Arrived(A) && Arrived(C));
		TestFalse(TEXT("不能将敌方混入联合指令"), Scene.RequestSquadsMarch({A, Enemy}, FVector2D(2800, 0)));
		if (!TestTrue(TEXT("三队向对岸联合移动"), Scene.RequestSquadsMarch({A, B, C}, FVector2D(3200, 0))))
		{
			AddError(Scene.LastMessage);
			return false;
		}
		for (int32 I = 0; I < 2400 && (!Arrived(A) || !Arrived(B) || !Arrived(C)); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		for (const auto Id : { A, B, C })
		{
			const auto Progress = Scene.GetMarchProgress(Id);
			TestTrue(*FString::Printf(TEXT("军团 %d 过门后全员到达，实际 %d/%d"), Id.GetIndex(),
				Progress.Arrived, Progress.Total), Arrived(Id) && Progress.Goal.X > 900);
		}
		TestTrue(TEXT("任意军团同局补员"), Scene.SetSquadSize(B, 16) && Lab.Frame() > 0);
		// 穿门后重新部署，明确朝向优先于进场方向。错误的拖拽不能覆盖已经受理的军令。
		const FVector2D Point(3200, 0);
		TestTrue(TEXT("三队统一朝向负 Y"), Scene.RequestFacingMarch({ A, B, C }, Point, FVector2D(0, -1)));
		TestFalse(TEXT("拒绝零方向"), Scene.RequestFacingMarch({ A }, Point, FVector2D::ZeroVector));
		for (const auto Id : { A, B, C })
		{
			const auto* Order = Sim.GetSquadMarch(Id);
			TestTrue(TEXT("联合朝向保留"), Order && FMath::IsNearlyEqual(Order->GetArrivalHeading(), -UE_HALF_PI, 0.001f));
		}
		TestTrue(TEXT("单队改向不影响其他军团"), Scene.RequestFacingMarch({ A }, Point, FVector2D(0, 1))
			&& Sim.GetSquadMarch(A) && Sim.GetSquadMarch(A)->GetArrivalHeading() > 1.56f
			&& Sim.GetSquadMarch(B) && Sim.GetSquadMarch(B)->GetArrivalHeading() < -1.56f);
		TestTrue(TEXT("手动开战进入交战阶段"), Scene.BeginCombat() && Sim.GetPhase() == EWSFBattlePhase::CombatActive);
		TestTrue(TEXT("重试保留人数配置，清除旧军令"), Scene.RestartScenario(Scene.Options)
			&& Lab.Frame() == 0 && !Lab.March() && Lab.Sim().GetSquads()[1].AliveCount == 16);
		return true;
	}

	/** 只改变编制和指挥关系，避免把重开场景误当作战斗中的策略重置。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrategyRoster, "WarSim.M3.Formation.StrategyRoster",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FStrategyRoster::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Id = Scene.GetSquadByNumber(1);
		FWSFTacticStatus State;
		if (!TestTrue(TEXT("布阵时策略尚未启动"), Scene.GetSquadTactic(Id, State) && State.Strategy.IsNone()
			&& Scene.BeginCombat() && Scene.StepOnce()))
		{
			return false;
		}
		TestTrue(TEXT("在场编制包含领袖"), Scene.GetSquadTactic(Id, State) && State.Facts.bLeaderActive && State.Facts.Alive == 18);
		const int64 Start = State.SinceFrame;
		for (int32 Step = 0; Step < 5; ++Step)
		{
			Scene.StepOnce();
		}
		TestTrue(TEXT("解除领袖后以独立军团重新决策"), Scene.SetLeader(Id, INDEX_NONE) && Scene.GetSquadTactic(Id, State)
			&& !State.Facts.bLeaderActive && State.Strategy == TEXT("阵线防御") && State.SinceFrame > Start);
		TestTrue(TEXT("普通成员接任领袖"), Scene.SetLeader(Id, 2) && Scene.GetSquadTactic(Id, State) && State.Facts.bLeaderActive);
		TestTrue(TEXT("同局增援计入当前分母"), Scene.SetSquadSize(Id, 21) && Scene.StepOnce()
			&& Scene.GetSquadTactic(Id, State) && State.Facts.Alive == 21);
		TestTrue(TEXT("减员剔除已离场人员"), Scene.SetSquadSize(Id, 12) && Scene.StepOnce()
			&& Scene.GetSquadTactic(Id, State) && State.Facts.Alive == 12 && State.Facts.bLeaderActive);
		TestTrue(TEXT("重试不接受上一局的查询"), Scene.RestartScenario(Scene.Options)
			&& !Scene.GetSquadTactic(Id, State) && State.Strategy.IsNone() && State.Facts.Alive == 0);
		return true;
	}

	/** 这一落点使外排弓手跟随槽位时贴住中门墙角。静态裁剪不会产生来自友军的推挤。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArcherPassage, "WarSim.M3.Formation.ArcherPassage",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FArcherPassage::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Id = Scene.GetSquadByNumber(2);
		if (!TestTrue(TEXT("弓手穿过中门，在近侧朝右展开"), Scene.RequestFacingMarch({ Id }, FVector2D(3900, 0), FVector2D(1, 0))))
		{
			return false;
		}
		for (int32 Step = 0; Step < 1800 && Scene.GetMarchProgress(Id).Status != EWSFMarchStatus::Arrived; ++Step)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		const auto Progress = Scene.GetMarchProgress(Id);
		TestTrue(TEXT("无需重发军令，外排弓手也能绕过墙角就位"), Progress.Arrived == 15 && Progress.Total == 15
			&& Progress.Status == EWSFMarchStatus::Arrived);
		FWSFTacticStatus State;
		TestTrue(TEXT("开战后整队进入待射"), Scene.BeginCombat() && Scene.StepOnce() && Scene.GetSquadTactic(Id, State)
			&& State.Stage == TEXT("待射") && State.Facts.Alive == 15);
		return true;
	}

	/** 按暂停现场的七道军令逐步复演。检查个人安全距离、掩护射击与队伍策略，不依赖渲染帧率。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArcherEscape, "WarSim.M3.Formation.ArcherEscape",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FArcherEscape::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Id = Scene.GetSquadByNumber(2);
		struct FOrder
		{
			int32 Frame;
			FVector2D Goal;
		};
		const FOrder Orders[] = {
			{ 66, {-2400, -400} }, { 165, {3300, -100} }, { 185, {3600, -100} }, { 798, {3900, -100} },
			{ 826, {4100, -100} }, { 896, {4300, 0} }, { 972, {4700, -100} }
		};
		int32 Next = 0;
		int32 Escapes = 0;
		int32 Reversals = 0;
		int32 Cover = 0;
		bool bAvoiding = false;
		bool bSplit = false;
		FName Previous[15] = {};
		for (int32 Frame = 0; Frame <= 2501; ++Frame)
		{
			if (Next < UE_ARRAY_COUNT(Orders) && Orders[Next].Frame == Frame)
			{
				if (!Scene.RequestNearbyMarch(Id, Orders[Next++].Goal))
				{
					return false;
				}
			}
			if (Frame == 1208 && !Scene.BeginCombat())
			{
				return false;
			}
			if (Frame >= 1208)
			{
				FWSFTacticStatus Status;
				if (!Scene.GetSquadTactic(Id, Status))
				{
					return false;
				}
				const bool bEscape = Status.Strategy == TEXT("近敌退避");
				Escapes += bEscape && !bAvoiding;
				bAvoiding = bEscape;
				int32 Withdrawing = 0;
				for (int32 I = 0; I < 15; ++I)
				{
					FWSFTacticalStatus Unit;
					if (!Scene.GetTacticalStatus(Id, I, Unit) || !Unit.bAlive)
					{
						continue;
					}
					Withdrawing += Unit.Move == EWSFBehaviorMove::Withdraw;
					Cover += bEscape && Unit.Rule == TEXT("原地掩护") && Unit.ExecutedAttack == EWSFBehaviorAttack::Ranged;
					Reversals += Previous[I] == TEXT("后撤避敌") && Unit.Move == EWSFBehaviorMove::Slot;
					Previous[I] = Unit.Rule;
				}
				bSplit |= Withdrawing > 0 && Withdrawing < Status.Facts.Alive;
			}
			if (Frame < 2501 && !Scene.StepOnce())
			{
				return false;
			}
		}
		AddInfo(FString::Printf(TEXT("弓手复演 | 退避 %d 次 | 直接折返 %d 次 | 掩护射击 %d 次"), Escapes, Reversals, Cover));
		TestTrue(TEXT("局部退避时其他成员仍能实际出手"), bSplit && Cover > 0);
		TestTrue(TEXT("不再周期性全队起退或反复向敌归阵"), Escapes == 1 && Reversals == 0);
		return true;
	}

	/** 复演连续改令后队伍被拉到战场两端的记录。测量最远成员间距，不能用平均误差掩盖落单者。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDiscipline, "WarSim.M3.Formation.Discipline",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FDiscipline::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Id = Scene.GetSquadByNumber(2);
		const auto& Sim = Lab.Sim();
		const auto& Units = Sim.GetUnits();
		struct FOrder
		{
			int32 Frame;
			FVector2D Goal;
		};
		const FOrder Orders[] = {
			{ 65, {-2400, -100} }, { 98, {400, 500} }, { 156, {1800, 1200} }, { 227, {3600, 100} },
			{ 241, {2800, 100} }, { 1825, {1500, -2700} }, { 2339, {-500, -2500} }, { 2375, {-500, -2500} },
			{ 2418, {-600, -2100} }, { 2480, {1000, -2800} }
		};
		int32 Next = 0;
		float Spread[2] = {};
		bool bRetreated = false;
		int32 PeakPressure = 0;
		bool bLimited = false;
		bool bOrdered = false;
		int32 Shots = 0;
		int32 IdleDrift = 0;
		for (int32 Frame = 0; Frame <= 8527; ++Frame)
		{
			if (Next < UE_ARRAY_COUNT(Orders) && Orders[Next].Frame == Frame)
			{
				const auto Goal = Orders[Next++].Goal;
				const bool bAccepted = Frame == 2418
					? Scene.RequestFacingMarch({ Id }, Goal, FVector2D(-55.079, 76.009))
					: Scene.RequestNearbyMarch(Id, Goal);
				if (!bAccepted)
				{
					return false;
				}
			}
			if (Frame == 124 && !Scene.BeginCombat())
			{
				return false;
			}
			if (Frame >= 124)
			{
				FWSFTacticStatus Decision;
				if (!Scene.GetSquadTactic(Id, Decision))
				{
					return false;
				}
				PeakPressure = FMath::Max(PeakPressure, Decision.Facts.Avoiding);
				for (int32 Team = 0; Team < 2; ++Team)
				{
					const auto& Squad = Sim.GetSquads()[Team ? 3 : 1];
					for (int32 I = 0; I < Squad.MemberUnitIndices.Num(); ++I)
					{
						const int32 Unit = Squad.MemberUnitIndices[I];
						if (!Units.bAlive[Unit])
						{
							continue;
						}
						FWSFTacticalStatus Status;
						if (!Scene.GetTacticalStatus(Squad.SquadId, I, Status))
						{
							return false;
						}
						Shots += Status.ExecutedAttack == EWSFBehaviorAttack::Ranged;
						bRetreated |= Status.bFallingBack;
						bLimited |= Status.bLimited;
						// 最后一次改令已使弓手离开索敌范围。无目标者不能再随默认推进方向反复离阵。
						IdleDrift += Team == 1 && Frame > 4000 && Status.TargetUnit == INDEX_NONE
							&& Status.bMoving && Status.ExecutedMove == EWSFBehaviorMove::Default;
						if (Status.bMarchOrdered)
						{
							bOrdered |= Frame > 1825 && Team == 0 && Status.Discipline.Limit == 0;
							continue;
						}
						for (int32 J = 0; J < I; ++J)
						{
							const int32 Other = Squad.MemberUnitIndices[J];
							if (Units.bAlive[Other])
							{
								Spread[Team] = FMath::Max(Spread[Team],
									FVector2f::DistSquared(Units.Pos2D[Unit], Units.Pos2D[Other]));
							}
						}
					}
				}
			}
			if (Frame == 8527 || Sim.GetPhase() == EWSFBattlePhase::Settlement)
			{
				break;
			}
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		AddInfo(FString::Printf(TEXT("纪律复演 | 弓手 %.1f | 对手 %.1f | 射击 %d | 受压峰值 %d"),
			FMath::Sqrt(Spread[0]), FMath::Sqrt(Spread[1]), Shots, PeakPressure));
		// 从射程外推进时会提前展开，改令前不一定形成密集接触。另一组复演单独覆盖越过阈值的情况。
		TestTrue(TEXT("存在局部压力，只有达到整体后撤门槛时才移动阵心"), PeakPressure > 0 && bRetreated == (PeakPressure >= 5));
		TestTrue(TEXT("出现过离阵受限"), bLimited);
		TestTrue(TEXT("交战期间仍能射击"), Shots > 0);
		TestEqual(TEXT("解围后不再恢复默认追赶"), IdleDrift, 0);
		TestTrue(TEXT("新军令接管移动"), bOrdered && Next == UE_ARRAY_COUNT(Orders));
		TestTrue(TEXT("弓手与无领袖对手均未横跨战场"), Spread[0] < 2500.0f * 2500 && Spread[1] < 2600.0f * 2600);
		return true;
	}

	/** 两次实机输入使用同一口径。按实际发射对象的中心距离统计，不把发射当成命中。 */
	struct FReplayOrder { int32 Frame; FVector2D Goal; };
	static const FReplayOrder HandoffOrders[] = {
		{91, {-1900, -2000}}, {117, {-300, -600}}, {227, {2600, -200}}, {265, {2800, 400}},
		{350, {-4500, -2300}}, {418, {2300, 1000}}, {442, {3500, 300}}, {490, {3700, 100}},
		{517, {4000, 0}}, {678, {2500, -300}}, {1321, {300, -100}}, {1747, {800, 0}},
		{2474, {-600, 0}}, {2637, {1300, -100}}
	};
	static const FReplayOrder PressureOrders[] = {
		{110, {-600, 0}}, {209, {3600, -2700}}, {252, {2000, -1100}}, {345, {1900, -2800}},
		{380, {1500, -3400}}, {433, {1500, -3000}}, {480, {1700, -3300}}, {569, {1800, -3000}},
		{647, {2000, -2600}}, {688, {2600, -2400}}, {741, {2200, -1900}}, {1582, {900, -3300}},
		{1949, {2100, -3300}}, {1996, {2200, -3300}}, {2171, {3300, -3200}}, {2201, {3300, -2800}},
		{2277, {4100, -2400}}, {2362, {4200, -2400}}, {2401, {4500, -2200}}, {2453, {4700, -1900}},
		{2801, {4300, -500}}, {2882, {3200, -1100}}
	};

	/** 复演场的个人观察器。换目标不清空个人的无进展时长，停滞与重新选敌分别报告。
	 *  只读仿真快照，默认不输出逐帧文件。直线路径仅证明地形净空，不假定能穿过人群。 */
	struct FMemberProgress
	{
		int32 Target = INDEX_NONE;
		int32 Dry = 0;
		FVector2f Direction = FVector2f::ZeroVector;

		void Observe(const FWSFTacticalStatus& U, bool bCanAct, const FVector2f& Delta, const FVector2f& Step)
		{
			const bool bRetreat = U.Move == EWSFBehaviorMove::Withdraw;
			const bool bPursue = U.Move == EWSFBehaviorMove::Approach && U.TargetDistance > U.AttackRange;
			const bool bExpected = bCanAct && (bRetreat || bPursue)
				&& !U.bRouting && !U.bStaggered && !U.bRegrouping && !U.bMarchOrdered;
			const float Gain = FVector2f::DotProduct(Step, Delta.GetSafeNormal()) * (bRetreat ? -1.0f : 1.0f);
			const bool bProgress = Gain >= 0.5f || U.ExecutedAttack == EWSFBehaviorAttack::Melee
				|| U.ExecutedAttack == EWSFBehaviorAttack::Ranged;
			Dry = bExpected && !bProgress ? Dry + 1 : 0;
		}
	};

	/** 单独核对读数口径。真实障碍开闭与通行能力另由 BodyClearance 和 EscapeOpening 验证。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPersonalProgress, "WarSim.M3.Formation.PersonalProgress",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FPersonalProgress::RunTest(const FString&)
	{
		FMemberProgress Members[3];
		FWSFTacticalStatus U;
		U.Move = EWSFBehaviorMove::Approach;
		U.AttackRange = 100;
		U.TargetDistance = 500;
		const FVector2f Forward(1, 0);
		for (int32 Frame = 0; Frame < 20; ++Frame)
		{
			U.TargetUnit = 3 + Frame % 2;
			Members[0].Observe(U, true, Forward, Forward);
			Members[1].Observe(U, true, Forward, FVector2f::ZeroVector);
			Members[2].Observe(U, true, Forward, -Forward);
		}
		TestTrue(TEXT("一人前进不掩盖另两人的原地与倒退，连续换靶不清零"),
			Members[0].Dry == 0 && Members[1].Dry == 20 && Members[2].Dry == 20);
		U.Move = EWSFBehaviorMove::Hold;
		for (auto& Member : Members)
		{
			Member.Observe(U, true, Forward, FVector2f::ZeroVector);
			TestEqual(TEXT("奉命驻守排除在观察之外"), Member.Dry, 0);
		}
		U.Move = EWSFBehaviorMove::Approach;
		Members[0].Observe(U, true, Forward, FVector2f::ZeroVector);
		TestEqual(TEXT("封路时记录无进展，须另核对通行条件"), Members[0].Dry, 1);
		Members[0].Observe(U, true, Forward, Forward);
		TestEqual(TEXT("开门后向前推进结束观察段"), Members[0].Dry, 0);
		U.Move = EWSFBehaviorMove::Withdraw;
		Members[1].Observe(U, true, Forward, -Forward);
		TestEqual(TEXT("后退摆脱也是进展"), Members[1].Dry, 0);
		return true;
	}

	struct FEngagementStudy
	{
		TArray<FMemberProgress> Members;
		FString Data;
		bool bExport = FParse::Param(FCommandLine::Get(), TEXT("WSFStudy"));
		int32 Worst = 0;
		int32 WorstFrame = 0;
		int32 WorstUnit = INDEX_NONE;

		void Track(const FWSFBattleSimulation& Sim, const FWSFTacticalStatus& U, int32 SquadIndex, int32 I, int32 Frame)
		{
			const auto& Units = Sim.GetUnits();
			const auto& Squad = Sim.GetSquads()[SquadIndex];
			const int32 Unit = Squad.MemberUnitIndices[I];
			if (Members.Num() < Units.NumUnits)
			{
				Members.SetNum(Units.NumUnits);
			}
			auto& Member = Members[Unit];
			const auto Origin = Units.Pos2D[Unit];
			const auto Step = Origin - Units.PrevPos2D[Unit];
			const bool bTarget = Units.bAlive.IsValidIndex(U.TargetUnit) && Units.bAlive[U.TargetUnit];
			const auto Delta = bTarget ? Units.Pos2D[U.TargetUnit] - Origin : FVector2f::ZeroVector;
			const bool bHold = Sim.GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::HoldAndBrace;
			Member.Observe(U, bTarget && !bHold && Sim.IsCapabilityEnabled(Squad.SquadId, I, WSFTags::Capability::Move), Delta, Step);
			if (Member.Dry > Worst)
			{
				Worst = Member.Dry;
				WorstFrame = Frame;
				WorstUnit = Unit;
			}
			if (!bExport)
			{
				return;
			}
			if (Data.IsEmpty())
			{
				Data = TEXT("frame,squad,member,index,x,y,ax,ay,slotx,sloty,target,distance,move,attack,shot,hit,order,stagger,cooldown,prepare,regroup,limited,still,stall,dry,switch,reverse,seen,clear,reach,arc,ready,alternate,pressure,rule,hold,stopped,reform,cover,support\n");
				Data.Reserve(13000000);
			}
			const bool bSwitch = bTarget && Member.Target != INDEX_NONE && Member.Target != U.TargetUnit;
			const auto Dir = Step.SizeSquared() >= 0.25f ? Step.GetSafeNormal() : FVector2f::ZeroVector;
			const bool bReverse = FVector2f::DotProduct(Dir, Member.Direction) < -0.5f;
			Member.Direction = Dir;
			Member.Target = U.TargetUnit;
			// 对固定复演中的普通近战，按真实位置枚举全部可见敌人，检查是否存在可替换的合法打击对象。
			// 远程只记录动作和受压事实，不能从几何距离反推精确弹道或发射机会。
			bool bSeen = false, bClear = false, bReach = false, bArc = false, bAlternate = false;
			const bool bMelee = Squad.TrajectoryType == EWSFProjectileTrajectory::None && !Squad.bUnarmed;
			if (bMelee)
			{
				FVector2f Facing;
				WSFFloatMath::SinCosRad(Units.FacingRad[Unit], Facing.Y, Facing.X);
				FWSFNavTerrainCostProfile Costs;
				const auto Body = Sim.GetMovementBody(Unit, Costs);
				for (const auto& Other : Sim.GetSquads())
				{
					if (!Other.bVisibleToEnemy || Other.FactionId == Squad.FactionId)
					{
						continue;
					}
					for (const int32 Enemy : Other.MemberUnitIndices)
					{
						if (!Units.bAlive[Enemy])
						{
							continue;
						}
						bSeen = true;
						const auto Offset = Units.Pos2D[Enemy] - Origin;
						const float Contact = Units.Radius[Unit] + Units.Radius[Enemy] + Units.AttackRange[Unit];
						if (Offset.SizeSquared() <= FMath::Square(Contact))
						{
							if (Sim.GetObstacleField().CanInteractLocally(Sim.GetBattleField(), Origin, Units.Pos2D[Enemy]))
							{
								bClear = bReach = true;
								const bool bFacing = FVector2f::DotProduct(Facing, Offset.GetSafeNormal()) + 0.000001f >= Units.AttackArcCos[Unit];
								bArc |= bFacing;
								bAlternate |= bFacing && Enemy != U.TargetUnit;
							}
						}
						else if (!bClear)
						{
							const auto Goal = Units.Pos2D[Enemy] - Offset.GetSafeNormal() * Contact;
							bClear = Sim.GetObstacleField().IsCorridorClear(Sim.GetBattleField(), Origin, Goal, Body)
								&& Sim.GetObstacleField().CanInteractLocally(Sim.GetBattleField(), Goal, Units.Pos2D[Enemy]);
						}
					}
				}
			}
			const bool bHit = U.ExecutedAttack == EWSFBehaviorAttack::Melee;
			const bool bReady = bHit || (bArc && !U.bRouting && !U.bStaggered && U.AttackCooldown <= 0 && U.SwitchRemaining == 0
				&& U.PreparingFrames == 0 && (U.Attack == EWSFBehaviorAttack::Auto || U.Attack == EWSFBehaviorAttack::Melee)
				&& Sim.IsCapabilityEnabled(Squad.SquadId, I, WSFTags::Capability::Melee)
				&& Sim.IsCapabilityEnabled(Squad.SquadId, I, WSFTags::Capability::Target));
			const auto& Stats = Sim.TestProbe;
			Data.Appendf(TEXT("%d,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%d,%.2f,%d,%d,%d,%d,"),
				Frame, Squad.SquadId.Value, I, Unit, Origin.X, Origin.Y, U.CombatAnchor.X, U.CombatAnchor.Y, U.Slot.X, U.Slot.Y,
				U.TargetUnit, U.TargetDistance, int32(U.Move), int32(U.Attack), int32(U.ExecutedAttack == EWSFBehaviorAttack::Ranged), int32(bHit));
			Data.Appendf(TEXT("%d,%d,%.3f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%s,%d,%d,%lld,%lld,%lld\n"),
				int32(U.bMarchOrdered), int32(U.bStaggered), U.AttackCooldown, U.PreparingFrames, int32(U.bRegrouping),
				int32(U.bLimited), int32(Step.SizeSquared() < 0.25f), U.StalledFrames, Member.Dry, int32(bSwitch), int32(bReverse),
				int32(bSeen), int32(bClear), int32(bReach), int32(bArc), int32(bReady), int32(bAlternate), int32(U.bUnderMeleePressure),
				*U.Rule.ToString(), int32(bHold), int32(Sim.WasStoppedByDiscipline(Unit)),
				Stats.ReformSteps, Stats.CoverAssignments, Stats.SupportAssignments);
		}

		bool Report(FAutomationTestBase& Test, const FWSFBattleSimulation& Sim, int32 EndFrame, const TCHAR* Variant) const
		{
			const auto& P = Sim.TestProbe;
			Test.AddInfo(FString::Printf(TEXT("机会观察 %d %s | 再推进 %lld 掩护 %lld 分援 %lld | 最长无正向位移 %d 帧，单位 %d，结束帧 %d"),
				EndFrame, Variant, P.ReformSteps, P.CoverAssignments, P.SupportAssignments, Worst, WorstUnit, WorstFrame));
			if (bExport && !FFileHelper::SaveStringToFile(Data, *(FPaths::ProjectSavedDir() /
				FString::Printf(TEXT("Engagement_%d_%s.csv"), EndFrame, Variant)), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				Test.AddError(TEXT("战斗机会样本写入失败"));
				return false;
			}
			return true;
		}
	};

	struct FEngagementProbe
	{
		FEngagementStudy Study;
		int32 Shots = 0, CloseShots = 0, Strikes = 0;
		int32 Still = 0, Longest = 0, Limited = 0;
		int32 Quiet = 0, LongestQuiet = 0, StartShots = 0, StartStrikes = 0;
		int32 EndStill = 0, StationaryShots = 0, StationaryStrikes = 0;
		int32 Elapsed = 0, LastMelee = 0, Stalled = 0;
		TMap<int32, int32> Attacks;
		bool bCountsMatch = true;

		void Sample(const FWSFBattleSimulation& Sim)
		{
			++Elapsed;
			const auto& Units = Sim.GetUnits();
			bool bMoving = false;
			bool bContact = false;
			const int32 PreviousShots = Shots, PreviousStrikes = Strikes;
			for (const int32 SquadIndex : {1, 3})
			{
				const auto& Squad = Sim.GetSquads()[SquadIndex];
				for (int32 I = 0; I < Squad.MemberUnitIndices.Num(); ++I)
				{
					FWSFTacticalStatus U;
					if (!Sim.GetTacticalStatus(Squad.SquadId, I, U) || !U.bAlive)
					{
						continue;
					}
					const int32 Index = Squad.MemberUnitIndices[I];
					Study.Track(Sim, U, SquadIndex, I, Elapsed - 1);
					int32& Observed = Attacks.FindOrAdd(Index);
					Observed += U.ExecutedAttack == EWSFBehaviorAttack::Melee || U.ExecutedAttack == EWSFBehaviorAttack::Ranged;
					bCountsMatch &= Observed == U.AttacksExecuted;
					bMoving |= Units.Vel2D[Index].SizeSquared() > 36.0f;
					bContact |= SquadIndex == 1 && U.TargetDistance >= 0 && U.TargetDistance <= 200;
					Limited += U.bLimited;
					if (U.ExecutedAttack == EWSFBehaviorAttack::Melee)
					{
						LastMelee = Elapsed - 1;
						++Strikes;
					}
					Stalled += U.StalledFrames >= 15;
					if (U.ExecutedAttack == EWSFBehaviorAttack::Ranged)
					{
						++Shots;
						CloseShots += Units.Pos2D.IsValidIndex(U.ExecutedTarget)
							&& FVector2f::DistSquared(Units.Pos2D[Index], Units.Pos2D[U.ExecutedTarget]) <= 40000.0f;
					}
				}
			}
			// 同时保留旧的纯位移口径和双方均无出手的口径，识别持续互击但阵线没有移动的片段。
			if (Still == 0)
			{
				StartShots = PreviousShots;
				StartStrikes = PreviousStrikes;
			}
			Still = bContact && !bMoving ? Still + 1 : 0;
			Quiet = Still && PreviousShots == Shots && PreviousStrikes == Strikes ? Quiet + 1 : 0;
			LongestQuiet = FMath::Max(LongestQuiet, Quiet);
			if (Still > Longest)
			{
				Longest = Still;
				EndStill = Elapsed - 1;
				StationaryShots = Shots - StartShots;
				StationaryStrikes = Strikes - StartStrikes;
			}
		}

		FString Describe(int32 Frame) const
		{
			return FString::Printf(TEXT("复演统计 %d | 远射 %d | 两米内 %d | 近战 %d | 接触静止最长 %d 帧 | 受限 %d 人帧 | 最后近战 %d | 停滞 %d 人帧"),
				Frame, Shots, CloseShots, Strikes, Longest, Limited, LastMelee, Stalled);
		}
	};

	/** 仅在显式要求导出诊断时复演发生过的机制。正式回归始终保持默认开关和原有断言。 */
	static bool CompareDecisions(FAutomationTestBase& Test, const FTestScene& Original, const FEngagementProbe& Base,
		TConstArrayView<FReplayOrder> Orders, int32 Start, int32 End)
	{
		if (!Base.Study.Report(Test, Original.Sim(), End, TEXT("Base")) || !Base.Study.bExport)
		{
			return !Test.HasAnyErrors();
		}
		const auto& P = Original.Sim().TestProbe;
		for (const int32 Variant : {0, 1, 2})
		{
			if (!(Variant == 0 ? P.ReformSteps : Variant == 1 ? P.CoverAssignments : P.SupportAssignments))
			{
				continue;
			}
			FTestScene Lab;
			if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
			{
				Test.AddError(TEXT("无法建立单项对照场景"));
				return false;
			}
			auto& Switches = Lab.Sim().TestProbe;
			Switches.bSkipReform = Variant == 0;
			Switches.bSkipCover = Variant == 1;
			Switches.bSkipSupport = Variant == 2;
			const TCHAR* Label = Variant == 0 ? TEXT("NoReform") : Variant == 1 ? TEXT("NoCover") : TEXT("NoSupport");
			auto& Scene = *Lab.Scene;
			int32 Next = 0;
			FEngagementProbe Probe;
			for (int32 Frame = 0; Frame <= End; ++Frame)
			{
				if ((Frame == Start && !Scene.BeginCombat()) || (Next < Orders.Num() && Frame == Orders[Next].Frame
					&& !Scene.RequestNearbyMarch(Scene.GetSquadByNumber(End == 3342 && Frame < 379 ? 1 : 2), Orders[Next++].Goal)))
				{
					Test.AddError(Scene.LastMessage);
					return false;
				}
				Probe.Sample(Lab.Sim());
				if (Frame < End && !Scene.StepOnce())
				{
					Test.AddError(TEXT("对照复演步进失败"));
					return false;
				}
			}
			Test.AddInfo(FString(Label) + TEXT(" ") + Probe.Describe(End));
			if (!Probe.Study.Report(Test, Lab.Sim(), End, Label) || !Probe.bCountsMatch)
			{
				return false;
			}
		}
		return true;
	}

	/** 第二局包含沿边界连续改令和两段没有新军令的接战。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatPressure, "WarSim.M3.Formation.CombatPressure",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCombatPressure::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		const auto& Orders = PressureOrders;
		FEngagementProbe Probe;
		int32 Next = 0;
		auto& Scene = *Lab.Scene;
		for (int32 Frame = 0; Frame <= 3407; ++Frame)
		{
			if (Frame == 151 && !Scene.BeginCombat())
			{
				return false;
			}
			if (Next < UE_ARRAY_COUNT(Orders) && Frame == Orders[Next].Frame
				&& !Scene.RequestNearbyMarch(Scene.GetSquadByNumber(2), Orders[Next++].Goal))
			{
				AddError(Scene.LastMessage);
				return false;
			}
			Probe.Sample(Lab.Sim());
			if (Frame < 3407 && !Scene.StepOnce())
			{
				return false;
			}
		}
		AddInfo(Probe.Describe(3407));
		TestTrue(TEXT("第二局单项对照"), CompareDecisions(*this, Lab, Probe, Orders, 151, 3407));
		TestTrue(TEXT("逐帧出手与跨采样的执行记录一致"), Probe.bCountsMatch);
		TestTrue(TEXT("完整改令后双方均实际接战"), Next == UE_ARRAY_COUNT(Orders) && Probe.Shots && Probe.Strikes);
		TestTrue(TEXT("侧移后仍能重新组织接战"), Probe.LastMelee > 2801);
		TestTrue(TEXT("最后一次改令后仍能接敌，个人无进展不再持续三秒"), Probe.LastMelee > Orders[UE_ARRAY_COUNT(Orders) - 1].Frame
			&& Probe.Study.Worst < 90);
		// 无法追上时应在一秒内重新组织，不能只靠换敌清空个人停滞计数。
		TestTrue(TEXT("追击受限后恢复移动或重新投入交战"), Probe.Study.Worst < 30 && Probe.Stalled < 15);
		TestTrue(TEXT("贴身压力打断正常发射，双方不再长时间原地互打"), Probe.CloseShots == 0 && Probe.Longest < 240);
		return true;
	}

	/** 复演战中推进、穿门改令和末段收紧阵型。只提交现场输入，不注入目标、取消令或强制站位。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatHandoff, "WarSim.M3.Formation.CombatHandoff",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCombatHandoff::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Guard = Scene.GetSquadByNumber(1);
		const auto Ranged = Scene.GetSquadByNumber(2);
		const auto Enemy = Scene.GetSquadByNumber(4);
		const auto& Orders = HandoffOrders;
		int32 Next = 0;
		int32 FirstVolley = INDEX_NONE;
		int32 FirstMelee = INDEX_NONE;
		int32 LastOrder = INDEX_NONE;
		int32 Shots = 0;
		int32 Strikes = 0;
		int32 MiddleStrikes = 0;
		int32 TailShots = 0;
		bool bFellBack = false;
		bool bAdvanced = false;
		TOptional<FVector2D> Engagement;
		TSet<int32> Shooters;
		bool bWithdrawing = false;
		bool bAccepted = false;
		FEngagementProbe Probe;
		for (int32 Frame = 0; Frame <= 3342; ++Frame)
		{
			if (Frame == 148 && !Scene.BeginCombat())
			{
				return false;
			}
			if (Next < UE_ARRAY_COUNT(Orders) && Frame == Orders[Next].Frame
				&& !Scene.RequestNearbyMarch(Frame < 379 ? Guard : Ranged, Orders[Next++].Goal))
			{
				AddError(Scene.LastMessage);
				return false;
			}
			Probe.Sample(Lab.Sim());
			if (Frame > 148)
			{
				for (const auto Id : { Ranged, Enemy })
				{
					const auto& Squad = Lab.Sim().GetSquads()[Id == Ranged ? 1 : 3];
					for (int32 I = 0; I < Squad.MemberUnitIndices.Num(); ++I)
					{
						FWSFTacticalStatus Unit;
						if (!Scene.GetTacticalStatus(Id, I, Unit) || !Unit.bAlive)
						{
							continue;
						}
						if (Id == Ranged)
						{
							bFellBack |= Unit.bFallingBack;
							if (Unit.bMarchOrdered)
							{
								LastOrder = Frame;
								bAccepted |= Frame == 2638;
							}
							bWithdrawing |= Frame == 2475 && Unit.bMarchOrdered;
							if (Unit.ExecutedAttack == EWSFBehaviorAttack::Ranged)
							{
								++Shots;
								if (!Unit.bMarchOrdered && FirstVolley == INDEX_NONE)
								{
									FirstVolley = Frame;
								}
								if (Frame > 2843)
								{
									++TailShots;
									Shooters.Add(I);
								}
							}
						}
						else if (Unit.ExecutedAttack == EWSFBehaviorAttack::Melee)
						{
							if (!Engagement.IsSet())
							{
								Engagement = Unit.CombatAnchor;
							}
							bAdvanced |= FVector2D::Distance(Unit.CombatAnchor, Engagement.GetValue()) > Unit.Discipline.FreeRadius;
							++Strikes;
							MiddleStrikes += Frame >= 1928 && Frame <= 2474;
							if (FirstMelee == INDEX_NONE)
							{
								FirstMelee = Frame;
							}
						}
					}
				}
			}
			if (Frame < 3342 && !Scene.StepOnce())
			{
				return false;
			}
		}
		AddInfo(FString::Printf(TEXT("战中交接 | 首次自主射击 %d | 首次近战 %d | 末次行军 %d | 射击 %d | 近战 %d | 中段近战 %d | 末段 %d 人 %d 箭"),
			FirstVolley, FirstMelee, LastOrder, Shots, Strikes, MiddleStrikes, Shooters.Num(), TailShots));
		AddInfo(Probe.Describe(3342));
		AddInfo(FString::Printf(TEXT("接触观察 %d 至 %d 帧，远射 %d 近战 %d，整局接触无位移也未出手最长 %d 帧"),
			Probe.EndStill - Probe.Longest + 1, Probe.EndStill, Probe.StationaryShots, Probe.StationaryStrikes, Probe.LongestQuiet));
		TestTrue(TEXT("第一局单项对照"), CompareDecisions(*this, Lab, Probe, Orders, 148, 3342));
		TestTrue(TEXT("远射准备有操作空间，接触后不会长期僵住"), Probe.CloseShots == 0 && Probe.Longest < 240);
		TestTrue(TEXT("跨越多次军令仍完整累计出手"), Probe.bCountsMatch);
		TestTrue(TEXT("撤离及再次推进均先服从新令"), bWithdrawing && bAccepted && Next == UE_ARRAY_COUNT(Orders));
		TestTrue(TEXT("推进途中先自主开火，对方仍能贴近接战"), FirstVolley > 678 && FirstVolley < FirstMelee);
		TestTrue(TEXT("密集受压时有整体后撤"), bFellBack);
		TestTrue(TEXT("近战军团成队跟进，中段仍能接战"), bAdvanced && MiddleStrikes > 0);
		TestTrue(TEXT("末段行军不再持续占用全队"), LastOrder < 3000 && !Lab.Sim().GetSquadMarch(Ranged));
		TestTrue(TEXT("末段多数成员具备实际出手机会"), Shooters.Num() > 7 && TailShots > 51);
		return true;
	}

	/** 只有发现目标时不应开启射击窗口。禁用跟随后仍能按独立军令行进。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchPermissions, "WarSim.M3.Formation.MarchPermissions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FMarchPermissions::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Id = Scene.GetSquadByNumber(2);
		const auto Horse = Scene.GetSquadByNumber(3);
		if (!Scene.RequestFacingMarch({ Id }, FVector2D(3100, 0), FVector2D(1, 0)))
		{
			return false;
		}
		for (int32 I = 0; I < 1800 && Scene.GetMarchProgress(Id).Status != EWSFMarchStatus::Arrived; ++I)
		{
			Scene.StepOnce();
		}
		// 主动推进现在能把原本超距的队伍带进射程。单独锁住射手移动，保持 120 步全员超距的试验条件。
		if (!Scene.BeginCombat() || !Scene.ChangeCapability(Id, INDEX_NONE, WSFTags::Capability::Move,
			EWSFCapabilityChange::Disable) || !Scene.ChangeCapability(Horse, INDEX_NONE, WSFTags::Capability::Follow,
			EWSFCapabilityChange::Disable) || !Scene.RequestMarch(Horse, FVector2D(-2100, 2050)))
		{
			return false;
		}
		bool bFound = false;
		bool bMoved = false;
		for (int32 I = 0; I < 120 && Scene.StepOnce(); ++I)
		{
			FWSFTacticStatus Team;
			FWSFTacticalStatus Member;
			Scene.GetSquadTactic(Id, Team);
			Scene.GetTacticalStatus(Horse, 1, Member);
			bFound |= Team.Facts.Targets > 0;
			bMoved |= Member.bMoving;
			if (Team.Stage != TEXT("待射") || Team.Facts.Shooters || Member.ExecutedMove == EWSFBehaviorMove::Slot)
			{
				AddError(FString::Printf(TEXT("全员超距或跟随授权异常，帧 %d 阶段 %s 可射 %d 距离 %.1f 阵位 %d 行为 %d"),
					I, *Team.Stage.ToString(), Team.Facts.Shooters, Team.Facts.Situation.Distance, Team.Facts.Situation.Coverage,
					static_cast<int32>(Member.ExecutedMove)));
				return false;
			}
		}
		return bFound && bMoved;
	}

	/** 不调用伤害接口。先交给齐射阶段开火，再以正常行军把近战对手送到弓手身边。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVolley, "WarSim.M3.Formation.Volley",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FVolley::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Archers = Scene.GetSquadByNumber(2);
		const auto Riders = Scene.GetSquadByNumber(3);
		const auto Enemy = Scene.GetSquadByNumber(4);
		if (!TestTrue(TEXT("弓手向右布阵"), Scene.RequestFacingMarch({ Archers }, FVector2D(3550, 0), FVector2D(1, 0))))
		{
			return false;
		}
		for (int32 I = 0; I < 1800 && Scene.GetMarchProgress(Archers).Status != EWSFMarchStatus::Arrived; ++I)
		{
			Scene.StepOnce();
		}
		const auto Progress = Scene.GetMarchProgress(Archers);
		AddInfo(FString::Printf(TEXT("弓手到位 %d/%d，受阻 %d，领袖位置 %.0f"), Progress.Arrived,
			Progress.Total, Progress.Stranded, Lab.Sim().GetUnits().Pos2D[Lab.Sim().GetSquads()[1].MemberUnitIndices[0]].X));
		if (!TestTrue(TEXT("弓手到位开战"), Scene.GetMarchProgress(Archers).Status == EWSFMarchStatus::Arrived
			&& Scene.BeginCombat() && Scene.StepOnce()))
		{
			return false;
		}
		FWSFTacticStatus State;
		TestTrue(TEXT("同时使用不同策略"), Scene.GetSquadTactic(Riders, State) && State.Strategy == TEXT("冲击脱离"));
		TestTrue(TEXT("暂停冲锋授权立即转为近战突击"), Scene.ChangeCapability(Riders, INDEX_NONE,
			WSFTags::Capability::Charge, EWSFCapabilityChange::Disable)
			&& Scene.GetSquadTactic(Riders, State) && State.Strategy == TEXT("近战突击"));
		TestTrue(TEXT("恢复冲锋授权从集结开始"), Scene.ChangeCapability(Riders, INDEX_NONE,
			WSFTags::Capability::Charge, EWSFCapabilityChange::Enable)
			&& Scene.GetSquadTactic(Riders, State) && State.Stage == TEXT("集结"));
		TestTrue(TEXT("弓手按原时钟待射"), Scene.GetSquadTactic(Archers, State) && State.Stage == TEXT("待射")
			&& Lab.Sim().GetProjectiles().IsEmpty());

		bool bVolley = false;
		bool bReady = false;
		for (int32 I = 0; I < 90 && Scene.StepOnce(); ++I)
		{
			// 另一支军团持续刷新不能推迟本队放箭时钟。
			if (!Scene.ChangeCapability(Riders, 0, WSFTags::Capability::Charge,
				I % 2 ? EWSFCapabilityChange::Enable : EWSFCapabilityChange::Disable))
			{
				return false;
			}
			Scene.GetSquadTactic(Archers, State);
			if (!bVolley && !Lab.Sim().GetProjectiles().IsEmpty())
			{
				TestTrue(TEXT("待射阶段结束后才发射"), State.Stage == TEXT("放箭"));
			}
			bVolley |= State.Stage == TEXT("放箭") && Lab.Sim().GetProjectiles().Num() > 1;
			bReady |= bVolley && State.Stage == TEXT("待射");
		}
		TestTrue(TEXT("实际多箭齐发且返回待射"), bVolley && bReady);
		TestTrue(TEXT("派遣近战对手进入弓手阵中"), Scene.RequestMarch(Enemy, FVector2D(3550, 0)));
		bool bEscape = false;
		for (int32 I = 0; I < 360 && !bEscape && Scene.StepOnce(); ++I)
		{
			const WSFMarchSandbox::FTacticalView View(Scene, INDEX_NONE, Archers);
			bEscape = View.Tactic.Strategy == TEXT("近敌退避") && !View.TacticReason().IsEmpty()
				&& View.Members.ContainsByPredicate([](const auto& Unit) { return Unit.Move == EWSFBehaviorMove::Withdraw; });
		}
		TestTrue(TEXT("接触后改用退避，面板能解释触发依据"), bEscape);
		TestTrue(TEXT("玩家军令清除退避策略和任务"), Scene.RequestMarch(Archers, FVector2D(2300, 0))
			&& Scene.StepOnce() && Scene.GetSquadTactic(Archers, State) && State.Strategy.IsNone() && !State.SupportCount);
		return true;
	}

	/** 两次从实际地图部署同一场冲击，不改单位位置或强制写入行为。重试后须重新取得本局句柄。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCavalryApproach, "WarSim.M3.Formation.Approach",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCavalryApproach::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		if (!TestTrue(TEXT("训练对手换成骑兵"), Scene.SetSquadTroop(Scene.GetSquadByNumber(4), TEXT("Cavalry"))))
		{
			return false;
		}
		int32 FirstHit = INDEX_NONE;
		for (int32 Trial = 0; Trial < 5; ++Trial)
		{
			if (Trial == 2 && !Scene.SetSquadTroop(Scene.GetSquadByNumber(1), TEXT("Infantry")))
			{
				return false;
			}
			if ((Trial % 2 || Trial == 4) && !Scene.RestartScenario(Scene.Options))
			{
				return false;
			}
			TestTrue(TEXT("重开恢复对手自动指挥"), Lab.Sim().AreOpponentOrdersEnabled());
			const auto Guard = Scene.GetSquadByNumber(1);
			const auto Riders = Scene.GetSquadByNumber(4);
			if (!TestTrue(TEXT("对手保留兵种，防守方向右列阵"), Scene.GetSquadTroop(Riders) == TEXT("Cavalry")
				&& Scene.RequestFacingMarch({ Guard }, FVector2D(3200, 0), FVector2D(1, 0))))
			{
				return false;
			}
			for (int32 Step = 0; Step < 1800 && !Lab.Arrived(); ++Step)
			{
				if (!Scene.StepOnce())
				{
					return false;
				}
			}
			FString Feedback;
			TestFalse(TEXT("布阵阶段不提前接敌"), WSFMarchSandbox::RequestApproach(Scene, Guard, Feedback));
			if (!TestTrue(TEXT("到位后开战，令骑兵前出到索敌范围"), Lab.Arrived() && Scene.BeginCombat()
				&& WSFMarchSandbox::RequestApproach(Scene, Guard, Feedback)))
			{
				return false;
			}
			const auto& Sim = Lab.Sim();
			const auto& Units = Sim.GetUnits();
			TestFalse(TEXT("指定来袭接管对手指挥"), Sim.AreOpponentOrdersEnabled());
			const auto& Line = Sim.GetSquads()[0];
			// 前四轮保留同一部署的时间对照。第五轮在互援中收回个人转向能力，再下达驻守。
			if (Trial == 4)
			{
				int32 Reassigned = INDEX_NONE;
				for (int32 Step = 0; Step < 300 && Reassigned == INDEX_NONE && Scene.StepOnce(); ++Step)
				{
					FWSFTacticStatus Team;
					Scene.GetSquadTactic(Guard, Team);
					if (Team.SupportCount != 3)
					{
						continue;
					}
					for (int32 I = 0; I < Line.MemberUnitIndices.Num(); ++I)
					{
						FWSFTacticalStatus Unit;
						if (Scene.GetTacticalStatus(Guard, I, Unit) && Unit.bSupporting)
						{
							Reassigned = I;
							break;
						}
					}
				}
				FWSFTacticalStatus Unit;
				FWSFTacticStatus Team;
				TestTrue(TEXT("不能转向的支援者当场让出名额，其他队员替补"), Reassigned != INDEX_NONE
					&& Scene.ChangeCapability(Guard, Reassigned, WSFTags::Capability::Turn, EWSFCapabilityChange::Disable)
					&& Scene.GetTacticalStatus(Guard, Reassigned, Unit) && !Unit.bSupporting
					&& Scene.GetSquadTactic(Guard, Team) && Team.SupportCount == 3);
				TestTrue(TEXT("驻守时停止离阵派员"), Scene.IssueCommand(Line.FactionId, EWSFMacroCommandType::HoldAndBrace)
					&& Scene.StepOnce() && Scene.GetSquadTactic(Guard, Team) && Team.SupportCount == 0
					&& Team.Strategy == TEXT("阵线防御"));
				continue;
			}
			const auto& Horse = Sim.GetSquads()[3];
			const auto Front = [&]()
			{
				float X = MAX_flt;
				for (const int32 Unit : Horse.MemberUnitIndices)
				{
					X = FMath::Min(X, Units.Pos2D[Unit].X);
				}
				return X;
			};
			const float Start = Front();
			const bool bGuard = Trial < 2;
			int32 Contact = INDEX_NONE;
			int32 Peak = 0;
			bool bBrace = false;
			bool bCharge = false;
			bool bRun = false;
			bool bLeave = false;
			bool bRegroup = false;
			bool bSupport = false;
			FName Previous;
			FString Stages;
			float Advance = 0.0f;
			for (int32 Step = 0; Step < 300 && Scene.StepOnce(); ++Step)
			{
				FWSFTacticStatus Defense, Attack;
				Scene.GetSquadTactic(Guard, Defense);
				Scene.GetSquadTactic(Riders, Attack);
				if (Previous != Attack.Stage)
				{
					Stages += FString::Printf(TEXT(" %d %s(%d)"), Step, *Attack.Stage.ToString(), Horse.AliveCount);
					Previous = Attack.Stage;
				}
				Advance = FMath::Max(Advance, Start - Front());
				// 接敌按双方武器触及范围统计。面对长兵器，进入接战时仍可能在助跑，稍后才达到冲击速度。
				bCharge |= Attack.Stage == TEXT("冲锋");
				bRun |= bCharge && Attack.Facts.Charging > 0;
				bLeave |= bCharge && Attack.Stage == TEXT("脱离");
				bRegroup |= bLeave && Attack.Stage == TEXT("集结");
				Peak = FMath::Max(Peak, Defense.SupportCount);
				if (Defense.Strategy == TEXT("反冲锋") || Defense.SupportCount > 0)
				{
					int32 Assigned = 0;
					for (int32 I = 0; I < Line.MemberUnitIndices.Num(); ++I)
					{
						FWSFTacticalStatus Status;
						if (!Scene.GetTacticalStatus(Guard, I, Status) || !Status.bAlive)
						{
							continue;
						}
						bBrace |= Defense.Stage == TEXT("架枪") && Status.Attack == EWSFBehaviorAttack::Brace;
						if (Status.bSupporting)
						{
							++Assigned;
							bSupport |= !Status.bLeaderSelf && Status.Rule == TEXT("邻近增援");
						}
					}
					if (Assigned != Defense.SupportCount || Assigned > 3)
					{
						AddError(TEXT("实际支援人数与军团名额不符"));
						return false;
					}
				}
				// 反冲锋命中时硬直落在进攻者身上。未装备长枪的对照组仍须被冲击命中。
				const auto& Victims = bGuard ? Horse : Line;
				if (Contact == INDEX_NONE && Victims.MemberUnitIndices.ContainsByPredicate([&](int32 Unit)
					{ return Units.StaggerTimer[Unit] > 0.0f; }))
				{
					Contact = Step;
				}
			}
			AddInfo(FString::Printf(TEXT("防守方 %s，骑兵前进 %.0f 厘米，首次硬直第 %d 步，最多支援 %d 人"),
				*Scene.GetSquadTroop(Guard).ToString(), Advance, Contact, Peak));
			AddInfo(Stages);
			TestTrue(TEXT("战术阶段确实驱动冲锋、脱离和再次集结"), bCharge && bRun && bLeave && bRegroup);
			TestEqual(TEXT("只有授权架枪的卫队执行反冲锋"), bBrace, bGuard);
			TestTrue(TEXT("仅派出少量成员补防"), bSupport && Peak > 0 && Peak <= 3);
			TestTrue(TEXT("骑兵实际推进并发生预期方向的冲击"), Advance > 300 && Contact != INDEX_NONE);
			if (Trial % 2)
			{
				TestEqual(TEXT("同部署重试的冲击时刻一致"), Contact, FirstHit);
			}
			FirstHit = Contact;
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchTacticsTest, "WarSim.M3.Navigation.TacticalOverlay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchTacticsTest::RunTest(const FString& Parameters)
	{
		using WSFMarchSandbox::FTacticalView;
		FTestScene Lab;
		if (!TestTrue(TEXT("行军默认装配领袖与调试读数"), Lab.Initialize() && FTacticalView(*Lab.Scene).Focus()
			&& Lab.Sim().GetSquads().Num() == 2))
		{
			return false;
		}

		FWSFScenarioOptions Setup;
		auto ReadTrace = [&](bool bObserve, TArray<FVector2f>& Trace)
		{
			if (!Lab.Scene->RestartScenario(Setup))
			{
				return false;
			}
			const auto Id = Lab.Scene->GetPrimarySquad();
			for (int32 Step = 0; Step < 60; ++Step)
			{
				if ((Step == 20 && !Lab.Scene->SetLeader(Id, 1)) || (Step == 40 && !Lab.Scene->SetLeader(Id, INDEX_NONE))
					|| !Lab.Scene->StepOnce())
				{
					return false;
				}
				if (bObserve)
				{
					const FTacticalView View(*Lab.Scene);
					const int32 Expected = Step < 20 ? 0 : Step < 40 ? 1 : INDEX_NONE;
					if (!View.Focus() || View.Members.Num() != 6 || View.Leader != Expected
						|| View.NextLeader() != Expected + 1 || View.Focus()->bLeaderSelf
						|| View.IntentLabel().IsEmpty() || View.LeaderLabel().IsEmpty()
						|| View.ConditionLabel().IsEmpty() || View.ExecutionLabel().IsEmpty()
						|| View.Focus()->RuleIndex == INDEX_NONE || View.Focus()->DecisionFrame < View.Focus()->SinceFrame)
					{
						return false;
					}
				}
				Trace.Append(Lab.Sim().GetUnits().Pos2D);
			}
			return true;
		};
		TArray<FVector2f> Plain, Observed;
		TestTrue(TEXT("行军途中支持换帅和卸任"), ReadTrace(false, Plain));
		TestTrue(TEXT("面板随主军团的领袖和观察对象切换"), ReadTrace(true, Observed));
		TestTrue(TEXT("连续读取面板不改变任何单位的轨迹"), !Plain.IsEmpty() && Plain == Observed);
		TestTrue(TEXT("重开后恢复原有编队"), Lab.Scene->RestartScenario({}) && FTacticalView(*Lab.Scene).Leader == 0);
		return true;
	}
	/** 按实图指定远端集结点。检测成员过门后的真实入槽和能力差异，避免只检查规则名或标记颜色。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchTacticsFieldTest, "WarSim.M3.Navigation.TacticalField",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchTacticsFieldTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}
		// 本例只比较通行性，用运行时副本关闭自动接敌，避免行军被另一项实验的交战阶段打断。
		Lab.Scene->Preset = DuplicateObject(Lab.Scene->Preset.Get(), Lab.Scene);
		Lab.Scene->Preset->TacticalContactDistance = 0.0f;
		const FVector2D Far = Lab.Scene->GetMarchProgress(Lab.Scene->GetPrimarySquad()).Goal;
		FWSFScenarioOptions Setup;
		for (const auto& Troop : Lab.Troops)
		{
			Setup.TroopRow = Troop;
			if (!TestTrue(TEXT("四种兵种均可使用同一份编组"), Lab.Scene->RestartScenario(Setup)))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			const auto Squad = Lab.Scene->GetPrimarySquad();
			if (!TestTrue(TEXT("原远端目标仍可指定"), Lab.Scene->RequestMarch(Squad, Far)))
			{
				return false;
			}
			for (int32 I = 0; I < 2400 && Lab.Scene->GetMarchProgress(Squad).Status != EWSFMarchStatus::Arrived; ++I)
			{
				if (!Lab.Scene->StepOnce())
				{
					return false;
				}
			}
			const auto Progress = Lab.Scene->GetMarchProgress(Squad);
			if (!TestTrue(*FString::Printf(TEXT("%s 通过门后按环阵全员入槽，实际 %d/%d"), *Troop.ToString(),
				Progress.Arrived, Progress.Total), Progress.Arrived == 6))
			{
				const auto* March = Lab.Sim().GetSquadMarch(Squad);
				for (const auto& Member : March->GetMembers())
				{
					AddInfo(FString::Printf(TEXT("单位 %d 在 %s，目标 %s，路点 %d/%d"), Member.UnitIndex,
						*Member.Position.ToString(), *(March->GetGoal() + Member.Offset).ToString(), Member.Next, Member.Route.Waypoints.Num()));
				}
			}
		}
		return true;
	}
	/** 兵种行固定行为。全部通过正式场景入口开战，避免只验证资产存在。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchTacticsCombatTest, "WarSim.M3.Navigation.TacticalCombat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchTacticsCombatTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}
		FWSFScenarioOptions Setup;
		for (int32 Type = 0; Type < 4; ++Type)
		{
			Setup.TroopRow = Lab.Troops[Type];
			if (!Lab.Scene->RestartScenario(Setup))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			const auto Squad = Lab.Scene->GetPrimarySquad();
			const auto* Row = Lab.Scene->GetActivePreset()->TroopTable->FindRow<FWSFTroopTableRow>(Setup.TroopRow, TEXT("TacticalCombat"));
			TestTrue(TEXT("行为来自当前兵种，队伍不可覆盖"), Row && Row->BehaviorProfile
				&& Lab.Scene->GetBehaviorProfile(Squad) == Row->BehaviorProfile.Get());
			if (!TestTrue(TEXT("编组自动行军，尚未接敌"), !Lab.Scene->GetBattle()->IsBattlePaused()
				&& Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment))
			{
				return false;
			}
			for (int32 I = 0; I < 2400 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
			{
				if (!Lab.Scene->StepOnce())
				{
					return false;
				}
			}
			if (!TestTrue(TEXT("单步接敌自动开战并保持手动暂停"), Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive
				&& Lab.Scene->GetBattle()->IsBattlePaused() && !Lab.March()))
			{
				return false;
			}
			const int64 ContactFrame = Lab.Frame();
			bool bUsed = false;
			for (int32 I = 0; I < 90 && !bUsed; ++I)
			{
				for (int32 Member = 1; Member < 6; ++Member)
				{
					FWSFTacticalStatus Status;
					if (!Lab.Scene->GetTacticalStatus(Squad, Member, Status) || Status.TargetUnit == INDEX_NONE)
					{
						continue;
					}
					switch (Type)
					{
					case 0: bUsed |= Status.Attack == EWSFBehaviorAttack::Shield; break;
					case 1: bUsed |= Status.Move == EWSFBehaviorMove::Charge; break;
					case 2: bUsed |= Status.Attack == EWSFBehaviorAttack::Brace; break;
					case 3: bUsed |= Status.Attack == EWSFBehaviorAttack::Ranged && !Lab.Sim().GetProjectiles().IsEmpty(); break;
					}
				}
				if (!bUsed && !Lab.Scene->StepOnce())
				{
					break;
				}
			}
			TestTrue(*FString::Printf(TEXT("%s 的固有行为触发对应特有能力"), *Setup.TroopRow.ToString()), bUsed);

			// 不操作、正常倍率下留出看规则与下第二道军令的时间。既检查双方还在交战，
			// 也检查实际伤害，避免用暂停、无敌或不接战来满足观察时长。
			auto* Battle = Lab.Scene->GetBattle();
			Battle->SetBattlePaused(false);
			const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
			const auto& Units = Lab.Sim().GetUnits();
			const auto& Squads = Lab.Sim().GetSquads();
			if (!TestTrue(TEXT("对手为独立的高体力、低攻击测试兵种"), Squads.Num() == 2
				&& Squads[1].TroopRowName == TEXT("WoodenDummy") && !Squads[1].MemberUnitIndices.IsEmpty()
				&& Units.MaxHealth[Squads[1].MemberUnitIndices[0]] >= 1000.0f
				&& Units.AttackDamage[Squads[1].MemberUnitIndices[0]] <= 1.0f))
			{
				return false;
			}
			int32 CombatFrames = 0;
			const int32 ObservationFrames = FMath::RoundToInt(15.0f / Dt);
			while (CombatFrames < ObservationFrames && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive)
			{
				Battle->Tick(Dt);
				++CombatFrames;
			}
			TestTrue(*FString::Printf(TEXT("%s 接敌后可连续观察至少 15 秒"), *Setup.TroopRow.ToString()),
				Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive && !Battle->IsBattlePaused()
				&& Squads.Num() == 2 && Squads[0].AliveCount >= 5 && Units.bAlive[Squads[0].MemberUnitIndices[0]]
				&& !Squads[0].bIsRouting && Squads[1].AliveCount > 0 && !Squads[1].bIsRouting);
			bool bDamaged = false;
			for (int32 Unit = 0; Unit < Units.NumUnits; ++Unit)
			{
				bDamaged |= Units.Health[Unit] < Units.MaxHealth[Unit];
			}
			TestTrue(TEXT("观察期间发生真实交手"), bDamaged);
			// 只记录整段交战的持续时间，不将某一帧的胜负固化为兵种平衡约定。
			const int32 Limit = FMath::CeilToInt(Lab.Sim().GetRuleConfig()->MaxBattleDurationSeconds / Dt);
			while (CombatFrames < Limit && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive)
			{
				Battle->Tick(Dt);
				++CombatFrames;
			}
			AddInfo(FString::Printf(TEXT("%s 接敌后交战 %.1f 秒，双方在场 %d / %d"), *Setup.TroopRow.ToString(),
				(Lab.Frame() - ContactFrame) * Dt, Squads[0].AliveCount, Squads[1].AliveCount));
		}
		return true;
	}

	/** 在同一局里反复增减人数。军令、地图交互和已发生的伤亡均应保留，暂停时也能立即查看新编制。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFLiveRosterTest, "WarSim.M3.Navigation.LiveRoster",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFLiveRosterTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize() || !Lab.March() || !Lab.ToggleGate(0))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		auto* Battle = Scene.GetBattle();
		const auto Session = Battle->GetSessionRevision();
		const auto Id = Scene.GetPrimarySquad();
		const auto Goal = Lab.March()->GetGoal();
		const auto& Units = Lab.Sim().GetUnits();
		const auto& Squad = Lab.Sim().GetSquads()[0];
		const int32 FirstNew = Units.NumUnits;
		const int32 Initial = Squad.AliveCount;
		for (int32 I = 0; I < 60; ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		Battle->SetBattlePaused(true);
		const auto Frame = Lab.Frame();
		const auto Position = Units.Pos2D[0];
		if (!TestTrue(TEXT("行军途中补入五名同兵种成员"), Scene.SetPrimarySquadSize(Initial + 5)))
		{
			AddError(Scene.LastMessage);
			return false;
		}
		TestTrue(TEXT("原军令不丢失，暂停期间路径已包含新兵"), Lab.March() && Lab.March()->GetGoal() == Goal
			&& Lab.Members().Num() == Initial + 5 && Lab.Members().Last().UnitIndex == FirstNew + 4);
		TestTrue(TEXT("不重开、不推进时钟、不改变门和原成员位置"), Battle->GetSessionRevision() == Session
			&& Scene.GetPrimarySquad() == Id && Battle->IsBattlePaused() && Lab.Frame() == Frame
			&& Scene.GetGates()[0].bClosed && Units.Pos2D[0] == Position);
		TestTrue(TEXT("恢复摆放人数按原军团减员，保留阵亡记录"), Scene.SetPrimarySquadSize(INDEX_NONE)
			&& Scene.Options.PrimarySquadSize == INDEX_NONE && Lab.Members().Num() == Initial && !Units.bAlive[FirstNew]);
		TestTrue(TEXT("继续单步后仍在同一条路线上"), Scene.StepOnce() && Lab.Frame() == Frame + 1
			&& Lab.March() && Lab.March()->GetGoal() == Goal && Units.Pos2D[0] != Position);

		for (int32 I = 0; I < 2000 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		const int64 CombatFrame = Lab.Frame();
		if (!TestTrue(TEXT("接敌后下达后撤令"), Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive
			&& Scene.RequestMarch(Id, FVector2D(1800, 0))))
		{
			return false;
		}
		Battle->SetBattlePaused(false);
		const auto Health = Units.Health;
		const int32 NewIndex = Units.NumUnits;
		if (!TestTrue(TEXT("战中减员并补回"), Scene.SetPrimarySquadSize(Initial - 1) && Scene.SetPrimarySquadSize(Initial)))
		{
			AddError(Scene.LastMessage);
			return false;
		}
		TestTrue(TEXT("战中原位替补不复活死者，也不治疗其他队员或木傀儡"), !Units.bAlive[Initial - 1]
			&& Units.Health[0] == Health[0] && Units.Health[Initial] == Health[Initial]
			&& Squad.MemberUnitIndices.Last() == NewIndex && Units.bAlive[NewIndex]);
		TestTrue(TEXT("交战、运行状态和战中军令均保留"), Battle->GetSessionRevision() == Session && Lab.Frame() == CombatFrame
			&& !Battle->IsBattlePaused() && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive
			&& Lab.March() && Lab.March()->GetGoal() == FVector2f(1800, 0)
			&& Lab.Members().Num() == Initial && Lab.Members().Last().UnitIndex == NewIndex);
		Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
		FWSFTacticalStatus Status;
		TestTrue(TEXT("新兵在下一步立即执行原军令"), Lab.Frame() > CombatFrame
			&& Scene.GetTacticalStatus(Id, Squad.MemberUnitIndices.Num() - 1, Status) && Status.bAlive && Status.bMarchOrdered);
		return true;
	}

	/** 通过正式重开入口改变主军团的编制。验证成员、动态槽位和调试列表都读取同一份编制。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchRosterTest, "WarSim.M3.Navigation.Roster",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchRosterTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize() || Lab.Sim().GetSquads().Num() != 2)
		{
			return false;
		}
		const int32 DefaultCount = Lab.Sim().GetSquads()[0].InitialCount;
		const int32 Opponents = Lab.Sim().GetSquads()[1].InitialCount;
		const auto* Profile = Lab.Scene->GetBehaviorProfile(Lab.Scene->GetPrimarySquad());
		FWSFScenarioOptions Setup;
		for (const int32 Count : { 1, 3, 7, 12, 18 })
		{
			Setup.PrimarySquadSize = Count;
			if (!TestTrue(*FString::Printf(TEXT("部署 %d 人队伍"), Count), Lab.Scene->RestartScenario(Setup)))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			const auto Id = Lab.Scene->GetPrimarySquad();
			const auto& Squads = Lab.Sim().GetSquads();
			const WSFMarchSandbox::FTacticalView View(*Lab.Scene, Count - 1);
			TestTrue(TEXT("领袖包含在人数内，末名成员可观察"), View.Leader == 0 && View.Members.Num() == Count
				&& View.Focus() && View.Focus()->Member == Count - 1 && View.Profile == Profile);
			TestTrue(TEXT("人数只影响主军团，不改变对手或兵种"), Squads.Num() == 2 && Squads[0].InitialCount == Count
				&& Squads[1].InitialCount == Opponents && Lab.Members().Num() == Count);
			auto* Battle = Lab.Scene->GetBattle();
			const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
			for (int32 I = 0; I < 2400 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
			{
				Battle->Tick(Dt);
			}
			TestTrue(*FString::Printf(TEXT("%d 人编制可穿门接敌"), Count), Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive);
			TestTrue(TEXT("末名成员可以接任领袖"), Lab.Scene->SetLeader(Id, Count - 1)
				&& WSFMarchSandbox::FTacticalView(*Lab.Scene).Leader == Count - 1);
		}

		const uint64 Session = Lab.Scene->GetBattle()->GetSessionRevision();
		for (int32 Invalid : { 0, -2, MAX_int32 })
		{
			Setup.PrimarySquadSize = Invalid;
			TestTrue(TEXT("无效或放不下的编制保留原战局"), !Lab.Scene->RestartScenario(Setup) && Lab.Scene->IsReady()
				&& Session == Lab.Scene->GetBattle()->GetSessionRevision() && Lab.Scene->Options.PrimarySquadSize == 18);
		}
		TestTrue(TEXT("清空覆盖恢复原始摆放人数"), Lab.Scene->RestartScenario({})
			&& WSFMarchSandbox::ActiveMemberCount(*Lab.Scene) == DefaultCount);
		return true;
	}

	/** 重放 35 人纵队因阵型纵深过大而无法切换的目标。暂停时路线也必须和界面同帧更新。 */
	/** 复现大编制从门侧集结后穿门。按门轴投影测量实际位移，允许推挤产生少量回摆。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchPassageTest, "WarSim.M3.Navigation.LargeSquadPassage",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FMarchPassageTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Archer");
		Setup.PrimarySquadSize = 50;
		if (!TestTrue(TEXT("建立五十人弓兵队伍"), Lab.Initialize(true) && Lab.Scene->RestartScenario(Setup)))
		{
			return false;
		}

		auto& Scene = *Lab.Scene;
		const auto Squad = Scene.GetPrimarySquad();
		const auto Gate = Scene.GetGates()[0];
		const FVector2D Axis = Gate.Axis;
		FVector2D Forward(Axis.Y, -Axis.X);
		const FVector2D Start(Lab.Members()[0].Position);
		if (FVector2D::DotProduct(Start - Gate.Center, Forward) > 0.0)
		{
			Forward *= -1.0;
		}
		const auto Goal = Gate.Center + Forward * 2400.0;
		if (!TestTrue(TEXT("先在入口侧方集结"), Scene.RequestNearbyMarch(Squad,
			Gate.Center - Forward * 500.0 + Axis * 400.0)))
		{
			return false;
		}
		for (int32 I = 0; I < 1200 && !Lab.Arrived(); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		if (!TestTrue(TEXT("集结完成并指定门后目标"), Lab.Arrived() && Scene.RequestNearbyMarch(Squad, Goal)))
		{
			return false;
		}

		// 记录每人到达过的最前位置。离开出口后允许为恢复正式槽位转向，但不应再次穿回入口。
		TArray<double> Peak;
		Peak.Init(-TNumericLimits<double>::Max(), Lab.Sim().GetUnits().NumUnits);
		double Retreat = 0.0;
		int32 Parallel = 0;
		for (int32 I = 0; I < 1800 && !Lab.Arrived(); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
			int32 Inside = 0;
			for (const auto& Row : Lab.Members())
			{
				const auto Delta = FVector2D(Row.Position) - Gate.Center;
				const double Progress = FVector2D::DotProduct(Delta, Forward);
				double& Best = Peak[Row.UnitIndex];
				Best = FMath::Max(Best, Progress);
				if (Best <= 90.0 || Progress < -90.0)
				{
					Retreat = FMath::Max(Retreat, Best - Progress);
				}
				if (FMath::Abs(Progress) < 35.0 && FMath::Abs(FVector2D::DotProduct(Delta, Axis)) < Gate.Width * 0.5)
				{
					++Inside;
				}
			}
			Parallel = FMath::Max(Parallel, Inside);
		}
		TestTrue(*FString::Printf(TEXT("入口最大回摆 %.1f 厘米，不向队尾折返"), Retreat), Retreat < 100.0);
		TestTrue(TEXT("门宽足够时有多名成员并排通过"), Parallel >= 2);
		TestTrue(TEXT("穿门后全员恢复正式槽位"), Lab.Arrived() && Lab.Progress().Arrived == 50);

		// 队首进入门内、队尾尚未通过时反向改令。新军令可以主动折返，不能继承上一方向的等待状态。
		if (!Scene.RequestNearbyMarch(Squad, Gate.Center - Forward * 1800.0))
		{
			return false;
		}
		bool bReversed = false;
		for (int32 I = 0; I < 1800 && !Lab.Arrived(); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
			if (!bReversed && Lab.Members().ContainsByPredicate([&](const auto& Row)
			{
				return FVector2D::DotProduct(FVector2D(Row.Position) - Gate.Center, Forward) < -90.0;
			}))
			{
				bReversed = Scene.RequestNearbyMarch(Squad, Goal);
			}
		}
		TestTrue(TEXT("穿门途中可以反向改令并重新集结"), bReversed && Lab.Arrived() && Lab.Progress().Arrived == 50);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFFormationChangeTest, "WarSim.M3.Navigation.FormationChange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFFormationChangeTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}
		for (const FName Troop : Lab.Troops)
		{
			FWSFScenarioOptions Setup;
			Setup.PrimarySquadSize = 35;
			Setup.TroopRow = Troop;
			if (!Lab.Scene->RestartScenario(Setup))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			auto* Battle = Lab.Scene->GetBattle();
			const auto Squad = Lab.Scene->GetPrimarySquad();
			const auto& Choices = Lab.Scene->GetActivePreset()->FormationChoices;
			if (Choices.Num() != 3)
			{
				return false;
			}
			Battle->SetBattlePaused(true);
			for (int32 Stage = 0; Stage < 2; ++Stage)
			{
				if (Stage == 1 && (!Lab.Scene->BeginCombat() || !Lab.Scene->RequestNearbyMarch(Squad, FVector2D(-2700, 0))))
				{
					AddError(Lab.Scene->LastMessage);
					return false;
				}
				Battle->SetBattlePaused(true);
				const auto Positions = Lab.Sim().GetUnits().Pos2D;
				// 原记录中步兵在地图西侧切纵队被拒绝。这里保留同一点击点，检查后排不会伸出场外。
				if (Stage == 0 && Troop == TEXT("Infantry")
					&& !Lab.Scene->RequestNearbyMarch(Squad, FVector2D(-4400, -1600)))
				{
					AddError(Lab.Scene->LastMessage);
					return false;
				}
				const auto Frame = Lab.Frame();
				for (int32 I : {1, 2, 0})
				{
					const int32 Revision = Lab.Scene->Revision;
					if (!Lab.Scene->SetFormationProfile(Squad, Choices[I]) || Lab.Scene->Revision != Revision + 1
						|| Lab.Scene->GetFormationProfile(Squad) != Choices[I] || !Lab.March()
						|| Lab.Members().Num() != 35 || Lab.Sim().GetUnits().Pos2D != Positions || Lab.Frame() != Frame)
					{
						AddError(FString::Printf(TEXT("%s 阶段 %d 阵型 %d 切换失败，%s"), *Troop.ToString(), Stage, I, *Lab.Scene->LastMessage));
						return false;
					}
					for (const auto& Member : Lab.Members())
					{
						if (Member.Offset.Size() > 1500.0f || !Member.Route.Goal2D.Equals(Lab.March()->GetGoal() + Member.Offset, 0.01f))
						{
							AddError(TEXT("切阵后仍在沿用旧路线或队伍过长"));
							return false;
						}
					}
				}
			}
		}
		return true;
	}

	/** 按实际输入帧复演步兵增援、连续改令和原战斗时限之后的操作。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFRapidOrdersTest, "WarSim.M3.Navigation.RapidOrders",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFRapidOrdersTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("打开行军场景"), Lab.Initialize()))
		{
			return false;
		}

		// 复演连续补员至二十四人后快速更换目标的记录，包含被拒绝的落点。
		const int32 AddFrames[] = {382, 417, 444, 469, 504, 516, 530, 543, 557, 572, 611, 644, 660, 671, 684, 696, 708, 721};
		struct FOrder
		{
			int32 Frame;
			FVector2D Goal;
			bool bAccepted;
		};
		const FOrder Orders[] = {
			{908, {-600, 0}, false}, {978, {2200, -1500}, true}, {993, {2200, -1500}, true},
			{1027, {-1100, -600}, false}, {1046, {-1900, -700}, false}, {1077, {-2100, -500}, true},
			{1149, {-1100, -200}, false}, {1171, {-1400, 700}, false}, {1198, {-2200, 500}, true},
			{1229, {-3800, 0}, true}, {1252, {-3800, -1700}, false}, {1277, {-3000, -1000}, true},
			{1293, {-2800, -1600}, false}, {1308, {-3000, -2100}, false}, {1329, {-3600, -1400}, true},
			{1345, {-3700, -1400}, true}, {1361, {-3000, -1000}, true}, {1380, {-2800, 0}, true},
			{1395, {-2000, 100}, true}, {1408, {-1900, -700}, false}, {1422, {-2800, -2100}, false},
			{1433, {-2800, -2100}, false}, {1448, {-3200, -1900}, false}, {1459, {-3500, -1500}, true},
			{1474, {-2900, -800}, true}, {1487, {-2100, -700}, true}, {1501, {-2000, -300}, true},
			{1513, {-3400, -300}, true}, {1529, {-3900, -1200}, true}, {1555, {-2200, -2300}, false},
			{1570, {-1900, -700}, false}, {1583, {-2000, -300}, true}, {1597, {-2300, -100}, true},
			{1609, {-3100, -100}, true}, {1623, {-3600, -500}, true}, {1637, {-3600, -600}, true},
			{1652, {-2200, -700}, true}, {1665, {-2100, -500}, true}, {1679, {-2300, 100}, true},
			{1693, {-2600, 300}, true}, {1706, {-3200, 300}, true}, {1720, {-3700, 0}, true},
			{1734, {-4000, -1500}, false}, {1748, {-3300, -1800}, false}, {1760, {-2500, -1800}, false},
			{1776, {-2200, -1600}, false}, {1789, {-2000, -1600}, false}, {1803, {-2700, -2000}, false},
			{1817, {-3100, -2000}, false}, {1831, {-3400, -1800}, false}, {1845, {-3800, -2000}, false},
			{1858, {-4100, -2100}, false}, {1875, {-4100, -1800}, false}, {1889, {-4200, -1400}, false},
			{1902, {-4200, -1300}, false}, {1917, {-4000, -1200}, false}, {1934, {-3900, -800}, true},
			{1979, {-3900, 200}, true}, {2025, {3200, 100}, true}, {2041, {1000, 800}, false},
			{2054, {1000, 900}, false}, {2068, {800, 1100}, false}, {2082, {800, 1300}, false},
			{2095, {0, 1400}, false}, {2109, {-1600, 1300}, false}, {2122, {-1800, 1200}, true},
			{2136, {-2800, 1400}, true}, {2148, {-2800, 1400}, true}, {2163, {-3500, 1100}, true},
			{2175, {-4000, 200}, false}, {2190, {-3900, -400}, true}, {2204, {-3700, -800}, true},
			{2217, {-3500, -800}, true}, {2230, {-3200, 0}, true}, {2245, {-3000, 500}, true},
			{2284, {-3200, -200}, true}, {2311, {-4000, 0}, false}, {2337, {-2900, 600}, true},
			{2374, {-1900, 1000}, true}, {2433, {2700, -2200}, false}, {2455, {3400, -1300}, true},
			{2469, {3000, -700}, true}, {2483, {2000, -300}, true}, {2500, {1600, -300}, true},
			{2539, {3300, -2100}, false}, {2553, {3200, -2000}, false}, {2569, {3200, -2000}, false},
			{2581, {3200, -2000}, false}, {2597, {3200, -2000}, false}, {2611, {3200, -1700}, false},
			{2625, {3200, -1400}, true}, {2639, {3200, -1200}, true}, {2652, {3200, -1000}, true},
			{2666, {3300, -600}, true}, {2679, {3200, -300}, true}, {2692, {3100, 200}, true},
			{2704, {3000, 500}, true}, {2719, {2900, 800}, true}, {2733, {2900, 1100}, true},
			{2748, {2800, 1300}, true}, {2760, {2800, 1400}, true}, {2776, {2400, 1600}, false},
			{2791, {2100, 1200}, true}, {2802, {2000, 1000}, false}, {2817, {1700, 600}, false},
			{2831, {1700, 100}, true}, {2845, {1800, -300}, true}, {2861, {2000, -600}, false},
			{2875, {2400, -900}, true}, {2888, {2900, -800}, true}, {2901, {3100, -600}, true},
			{2914, {2700, 0}, true}, {2929, {2100, 400}, true}, {2942, {1100, 500}, false},
			{2955, {400, 700}, false}, {2971, {-1500, 200}, true}, {2985, {-2000, 200}, true},
			{2998, {-2100, 100}, true}
		};
		auto* Battle = Lab.Scene->GetBattle();
		const auto Squad = Lab.Scene->GetPrimarySquad();
		int32 Next = 0;
		int32 Added = 0;
		int32 Accepted = 0;
		int32 Snapped = 0;
		int32 Compact = 0;
		TArray<double> Durations;
		FWSFTacticalPathfinder25D Reference;
		FWSFTacticalRoute25D Single;
		// 记录中的布尔值是精确落点旧结果。交互入口可挽回原本无空间的军令，不能牺牲合法落点。
		for (int32 Frame = 0; Frame < 4000; ++Frame)
		{
			if (Added < UE_ARRAY_COUNT(AddFrames) && Frame == AddFrames[Added])
			{
				if (!Lab.Scene->SetPrimarySquadSize(7 + Added))
				{
					AddError(TEXT("补员失败"));
					return false;
				}
				++Added;
			}
			while (Next < UE_ARRAY_COUNT(Orders) && Orders[Next].Frame == Frame)
			{
				const FOrder& Order = Orders[Next++];
				const int32 Revision = Lab.Scene->Revision;
				const auto OldGoal = Lab.Progress().Goal;
				if (Next == 1 && (Lab.Scene->RequestMarch(Squad, Lab.Scene->GetGates()[0].Center
					+ Lab.Scene->GetGates()[0].Axis * Lab.Scene->GetGates()[0].Width) || Lab.Scene->Revision != Revision))
				{
					AddError(TEXT("精确军令不允许自动移位或缩阵"));
					return false;
				}
				const double Start = FPlatformTime::Seconds();
				if (!Lab.Scene->RequestNearbyMarch(Squad, Order.Goal))
				{
					if (Order.bAccepted || Lab.Scene->Revision != Revision || Lab.Progress().Goal != OldGoal)
					{
						AddError(FString::Printf(TEXT("第 %d 帧丢失原有军令"), Frame));
						return false;
					}
					continue;
				}
				Durations.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				const auto* March = Lab.March();
				if (!March || Lab.Scene->Revision != Revision + 1
					|| FVector2D::Distance(Order.Goal, FVector2D(March->GetGoal())) > 2 * Lab.Field().CellSize)
				{
					AddError(TEXT("改令应只生效一次，落点不得超过两格"));
					return false;
				}
				const WSFMarchSandbox::FReadout View(*Lab.Scene);
				for (const auto& Member : March->GetMembers())
				{
					if (!Lab.Sim().GetObstacleField().IsFree(Lab.Field(), March->GetGoal() + Member.Offset, View.Navigation.Body))
					{
						AddError(TEXT("实际槽位不得进入障碍"));
						return false;
					}
					// 定期逐兵独立重算，确认批次缓存没有改变最短路径、代价和失败类型。
					if (Accepted % 10 == 0)
					{
						FWSFTacticalPathParams Params;
						Params.BodySpec = Lab.Sim().GetSquadMovementBody(Squad, Params.TerrainCosts);
						Reference.PlanRoute(Lab.Field(), Lab.Sim().GetObstacleField(), Member.Position,
							March->GetGoal() + Member.Offset, Params, Single);
						if (Single.Outcome != Member.Route.Outcome || Single.TotalCost != Member.Route.TotalCost
							|| Single.Waypoints != Member.Route.Waypoints)
						{
							AddError(FString::Printf(TEXT("第 %d 帧批量与独立寻路不一致"), Frame));
							return false;
						}
					}
				}
				++Accepted;
				Snapped += FVector2D(March->GetGoal()) != Order.Goal;
				Compact += March->IsCompact();
			}
			Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
		}
		// 墙钟采样只用于定位慢指令，不给不同机器设置统一的毫秒门槛。
		if (!Durations.IsEmpty())
		{
			Durations.Sort();
			AddInfo(FString::Printf(TEXT("受理耗时中位 %.2f ms，最长 %.2f ms"), Durations[Durations.Num() / 2], Durations.Last()));
		}
		AddInfo(FString::Printf(TEXT("连续改令 %d 次，受理 %d 次，就近集结 %d 次，收紧阵型 %d 次"), Next, Accepted, Snapped, Compact));
		TestTrue(TEXT("补员和改令全部复演，收紧或吸附改善受理结果"), Added == 18 && Next == 118 && Accepted > 69 && Snapped > 0 && Compact > 0);
		TestTrue(TEXT("交战超过原时限仍能改令"), Lab.Frame() == 4000 && Lab.Sim().GetElapsedCombatSeconds() > 90
			&& Lab.Sim().GetRemainingCombatSeconds() < 0 && Lab.Scene->RequestNearbyMarch(Squad, FVector2D(-2100, 100)));
		return true;
	}

	/** 复演一次穿门、接敌、撤回后重新冲锋的操作。输入帧取自行军日志，测试本身不读取本地文件。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFChargeReplayTest, "WarSim.M3.Navigation.ChargeReplay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFChargeReplayTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Cavalry");
		Setup.PrimarySquadSize = 11;
		if (!TestTrue(TEXT("建立十一人骑兵对照场"), Lab.Initialize() && Lab.Scene->RestartScenario(Setup)))
		{
			return false;
		}

		struct FOrder
		{
			int32 Frame;
			FVector2D Goal;
			bool bAccepted;
		};
		const FOrder Orders[] = {
			{63, {1500, -100}, false}, {70, {1500, -100}, false}, {139, {1200, 100}, false},
			{169, {1600, -100}, false}, {371, {2100, -1100}, true}, {546, {2100, -1100}, true},
			{615, {2400, 0}, true}, {712, {2900, -100}, true}, {735, {2300, 300}, true},
			{855, {3400, 0}, true}, {876, {3600, 200}, true}, {940, {4200, -100}, true},
			{1079, {2900, -300}, true}, {1114, {2400, -100}, true}, {1158, {2200, -600}, true},
			{1178, {1700, -200}, true}, {1196, {1800, 0}, true}, {1221, {1600, 700}, false}
		};

		// 分别跟踪同一军令内的转移和对同一目标的冲锋。换敌、接令或被击退时允许改变方向。
		struct FTrack
		{
			int32 Target = INDEX_NONE;
			FVector2f Delta = FVector2f::ZeroVector;
			int32 Reversals = 0;
		};
		const auto Squad = Lab.Scene->GetPrimarySquad();
		const auto& Units = Lab.Sim().GetUnits();
		const auto* Primary = Lab.Sim().GetSquads().FindByPredicate([Squad](const auto& Item) { return Item.SquadId == Squad; });
		if (!TestTrue(TEXT("主军团编制完整"), Primary && Primary->MemberUnitIndices.Num() == Setup.PrimarySquadSize))
		{
			return false;
		}
		const auto& Members = Primary->MemberUnitIndices;
		TArray<FTrack> Tracks;
		Tracks.SetNum(Members.Num());
		auto* Battle = Lab.Scene->GetBattle();
		const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
		int32 Next = 0;
		bool bReturned = false;
		bool bCharged = false;
		bool bAttacked = false;
		for (int32 Frame = 0; Frame < 2041; ++Frame)
		{
			if (Next < UE_ARRAY_COUNT(Orders) && Frame == Orders[Next].Frame)
			{
				const FOrder& Order = Orders[Next++];
				if (Lab.Frame() != Frame || Lab.Scene->RequestMarch(Squad, Order.Goal) != Order.bAccepted)
				{
					AddError(FString::Printf(TEXT("第 %d 帧的时钟或军令受理结果与记录不符"), Frame));
					return false;
				}
				if (Order.bAccepted)
				{
					Tracks.Init(FTrack{}, Members.Num());
				}
			}
			Battle->Tick(Dt);
			for (int32 Member = 0; Member < Members.Num(); ++Member)
			{
				FWSFTacticalStatus Status;
				if (!Lab.Scene->GetTacticalStatus(Squad, Member, Status))
				{
					return false;
				}
				FTrack& Track = Tracks[Member];
				const int32 Unit = Members[Member];
				bReturned |= Next == UE_ARRAY_COUNT(Orders) && Status.bLeaderSelf
					&& Units.Pos2D[Unit].Equals(FVector2f(1800, 0), 0.1f);
				bAttacked |= bCharged && Status.ExecutedAttack == EWSFBehaviorAttack::Melee;
				const bool bCharge = Status.ExecutedMove == EWSFBehaviorMove::Charge && Status.TargetUnit != INDEX_NONE;
				if (Lab.Sim().GetPhase() != EWSFBattlePhase::CombatActive || Status.bStaggered
					|| (!Status.bMarchOrdered && !bCharge))
				{
					Track = {};
					continue;
				}

				const int32 Target = Status.bMarchOrdered ? INDEX_NONE : Status.TargetUnit;
				const FVector2f Delta = Units.Pos2D[Unit] - Units.PrevPos2D[Unit];
				bCharged |= bReturned && bCharge && Delta.SizeSquared() > 100.0f;
				// 忽略厘米以内的挤压修正和正常转弯。连续四步近乎原路折返才判为振荡。
				const bool bReverse = Track.Target == Target && Track.Delta.SizeSquared() > 1.0f
					&& Delta.SizeSquared() > 1.0f && FVector2f::DotProduct(Track.Delta.GetSafeNormal(), Delta.GetSafeNormal()) < -0.8f;
				Track.Reversals = bReverse ? Track.Reversals + 1 : 0;
				if (Track.Reversals >= 4)
				{
					AddError(FString::Printf(TEXT("第 %lld 帧，%d 号%s时连续四步反向"),
						Lab.Frame(), Member + 1, Status.bMarchOrdered ? TEXT("行军") : TEXT("冲锋")));
					return false;
				}
				Track.Target = Target;
				Track.Delta = Delta;
			}
		}
		TestTrue(TEXT("全部军令按时复演"), Next == UE_ARRAY_COUNT(Orders) && Lab.Frame() == 2041);
		TestTrue(TEXT("领袖抵达最后一次受理的撤回点"), bReturned);
		TestTrue(TEXT("归还自主行动权后重新冲锋并实际近战"), bCharged && bAttacked);
		return true;
	}

	/** 按真实关卡从行军推进到接战。选取独行、常规编制和大队，检查个人动作及整队的参与情况。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorContinuityTest, "WarSim.M3.Navigation.BehaviorContinuity",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFBehaviorContinuityTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}

		struct FMemberTrace
		{
			FVector2f Delta = FVector2f::ZeroVector;
			int32 Target = INDEX_NONE;
			int32 Switches = 0;
			int32 Reversals = 0;
			bool bAttacked = false;
		};

		for (const FName Troop : Lab.Troops)
		{
			for (const int32 Count : { 1, 3, 6, 11, 18 })
			{
				FWSFScenarioOptions Setup;
				Setup.TroopRow = Troop;
				Setup.PrimarySquadSize = Count;
				const FString Case = FString::Printf(TEXT("%s %d 人"), *Troop.ToString(), Count);
				if (!TestTrue(Case + TEXT("部署"), Lab.Scene->RestartScenario(Setup)))
				{
					return false;
				}

				const auto& Allies = Lab.Sim().GetSquads()[0];
				const auto& Units = Lab.Sim().GetUnits();
				auto* Battle = Lab.Scene->GetBattle();
				const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
				TArray<FMemberTrace> Members;
				Members.SetNum(Count);
				if (!TestEqual(Case + TEXT("编制完整"), Allies.MemberUnitIndices.Num(), Count))
				{
					return false;
				}
				int32 CombatFrames = 0;
				int32 MaxSwitches = 0;
				int32 MaxReversals = 0;
				for (int32 Step = 0; Step < 3000 && CombatFrames < 900; ++Step)
				{
					Battle->Tick(Dt);
					if (Lab.Sim().GetPhase() != EWSFBattlePhase::CombatActive)
					{
						continue;
					}
					++CombatFrames;
					for (int32 I = 0; I < Count; ++I)
					{
						FWSFTacticalStatus Status;
						if (!Lab.Scene->GetTacticalStatus(Allies.SquadId, I, Status))
						{
							return false;
						}

						// 只观察战斗持续一段时间后的实际出手。第一次冲锋或第一轮齐射不能掩盖随后的停摆。
						auto& Member = Members[I];
						Member.bAttacked |= CombatFrames > 240 && (Status.ExecutedAttack == EWSFBehaviorAttack::Melee
							|| Status.ExecutedAttack == EWSFBehaviorAttack::Ranged);
						if (Member.Target != INDEX_NONE && Status.TargetUnit != INDEX_NONE && Member.Target != Status.TargetUnit)
						{
							MaxSwitches = FMath::Max(MaxSwitches, ++Member.Switches);
						}
						Member.Target = Status.TargetUnit;

						// 包含换敌和归队时的反向动作。允许避让和一次转身，忽略厘米以内的推挤修正。
						const int32 Unit = Allies.MemberUnitIndices[I];
						const FVector2f Delta = Units.Pos2D[Unit] - Units.PrevPos2D[Unit];
						const bool bReverse = Member.Delta.SizeSquared() > 1.0f && Delta.SizeSquared() > 1.0f
							&& FVector2f::DotProduct(Delta.GetSafeNormal(), Member.Delta.GetSafeNormal()) < -0.8f;
						Member.Reversals = bReverse ? Member.Reversals + 1 : 0;
						MaxReversals = FMath::Max(MaxReversals, Member.Reversals);
						Member.Delta = Delta;
					}
				}

				int32 Attacking = 0;
				for (const auto& Member : Members)
				{
					Attacking += Member.bAttacked ? 1 : 0;
				}
				TestTrue(Case + TEXT("持续接战"), CombatFrames >= 450);
				TestTrue(Case + TEXT("没有持续往返急转"), MaxReversals < 4);
				TestTrue(Case + TEXT("不会每次决策都切换目标"), MaxSwitches < 30);
				TestTrue(FString::Printf(TEXT("%s 持续参与战斗（%d/%d）"), *Case, Attacking, Count),
					Attacking * 4 >= Count * 3);
			}
		}
		return true;
	}

	/** 复演四十骑贴边接敌。军令结束后仍持续观察，防止首轮冲锋掩盖随后向场外槽位折返的问题。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeBoundaryTest, "WarSim.M3.Navigation.ChargeBoundary",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FChargeBoundaryTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Cavalry");
		Setup.PrimarySquadSize = 40;
		if (!TestTrue(TEXT("建立四十骑边界对照场"), Lab.Initialize() && Lab.Scene->RestartScenario(Setup)))
		{
			return false;
		}

		auto& Scene = *Lab.Scene;
		const auto Squad = Scene.GetPrimarySquad();
		auto* Battle = Scene.GetBattle();
		const auto& Units = Lab.Sim().GetUnits();
		const auto& Members = Lab.Sim().GetSquads()[0].MemberUnitIndices;
		FWSFNavTerrainCostProfile Costs;
		const auto Body = Lab.Sim().GetSquadMovementBody(Squad, Costs);
		bool bCharged = false;
		bool bContact = false;
		int32 MaxCompressed = 0;
		int32 Stranded = 0;
		// 原记录的第 38 名成员首次接敌后曾被拉回近三十米。只统计首次冲锋以后的纵向回退，
		// 允许推挤、让位和追击移动中的目标，不允许退回远离接触面的临时队尾。
		constexpr int32 Witness = 37;
		TOptional<double> Front;
		double Retreat = 0.0;
		for (int32 Frame = 0; Frame <= 1543; ++Frame)
		{
			// 旧记录中第一处点击按固定朝向无法容纳全队。沿末段旋转后，附近一格内已有可用位置。
			// 逐一核对四十个落点，避免扩大调整范围或忽略墙体也能通过这次复演。
			if (Frame == 164)
			{
				const FVector2f Click(1800, -700);
				if (!Scene.RequestNearbyMarch(Squad, FVector2D(Click)))
				{
					AddError(TEXT("沿进场方向应能在点击附近集结"));
					return false;
				}
				const auto* Order = Lab.Sim().GetSquadMarch(Squad);
				if (!Order || Order->GetMembers().Num() != 40 || (Order->GetGoal() - Click).Size() > Lab.Field().CellSize
					|| Order->GetMembers().ContainsByPredicate([&](const auto& Member)
					{
						return !Lab.Sim().GetObstacleField().IsFree(Lab.Field(), Order->GetGoal() + Member.Offset, Body);
					}))
				{
					AddError(TEXT("调整后的集结位置偏移过大或有成员落在障碍内"));
					return false;
				}
			}
			if ((Frame == 195 && !Scene.RequestNearbyMarch(Squad, FVector2D(2400, 600)))
				|| (Frame == 319 && !Scene.RequestNearbyMarch(Squad, FVector2D(4000, 0)))
				|| (Frame == 347 && !Scene.RequestNearbyMarch(Squad, FVector2D(3300, 0))))
			{
				AddError(FString::Printf(TEXT("第 %d 帧军令受理结果与记录不符"), Frame));
				return false;
			}
			if (Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive)
			{
				int32 Compressed = 0;
				for (int32 I = 1; I < Members.Num(); ++I)
				{
					FWSFTacticalStatus Status;
					if (!Scene.GetTacticalStatus(Squad, I, Status))
					{
						return false;
					}
					bCharged |= Status.ExecutedMove == EWSFBehaviorMove::Charge;
					const auto Position = FVector2D(Units.Pos2D[Members[I]]);
					if (I == Witness && (Status.ExecutedMove == EWSFBehaviorMove::Charge || Front.IsSet()))
					{
						Front = FMath::Max(Front.Get(Position.X), Position.X);
						Retreat = FMath::Max(Retreat, Front.GetValue() - Position.X);
					}
					if (Frame == 1543 && Status.TargetUnit == INDEX_NONE
						&& (Position - Status.LeaderPosition).Size() > 1500.0)
					{
						++Stranded;
					}
					if (!Status.bCompressed || Status.bMarchOrdered)
					{
						continue;
					}
					++Compressed;
					bContact |= Status.ExecutedAttack == EWSFBehaviorAttack::Melee;
					if ((Status.Slot - Status.LeaderPosition).Size() > 1500.0 + Body.Radius
						|| !Lab.Sim().GetObstacleField().IsFree(Lab.Field(), FVector2f(Status.Slot), Body))
					{
						AddError(FString::Printf(TEXT("第 %d 帧成员 %d 补位越界或离队过远"), Frame, I + 1));
						return false;
					}
				}
				MaxCompressed = FMath::Max(MaxCompressed, Compressed);
			}
			if (Frame < 1543)
			{
				Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
			}
		}
		TestTrue(TEXT("原操作推进到暂停帧，曾出现大批贴边补位"), Lab.Frame() == 1543 && MaxCompressed >= 10);
		TestTrue(TEXT("骑兵发起冲锋，临时补位期间仍可近战"), bCharged && bContact);
		TestTrue(*FString::Printf(TEXT("第 38 名骑兵冲锋后最大回退 %.1f 厘米"), Retreat),
			Front.IsSet() && Retreat < 1100.0);
		TestEqual(TEXT("无人滞留在远离领袖的临时队尾"), Stranded, 0);

		// 保留原暂停帧的断言，再让战斗自然结束。结算后收起调试面板仍会读取场景消息，
		// 不应显示开战时的旧反馈。重试时新场景也不能沿用上一局的结算提示。
		for (int32 I = 0; I < 3600 && Lab.Sim().GetPhase() != EWSFBattlePhase::Settlement; ++I)
		{
			Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
		}
		TestTrue(TEXT("结算覆盖接敌反馈"), Lab.Sim().GetPhase() == EWSFBattlePhase::Settlement
			&& Scene.LastMessage == TEXT("战斗结束"));
		TestTrue(TEXT("重试清除结算反馈"), Scene.RestartScenario(Setup) && Scene.LastMessage != TEXT("战斗结束"));
		return true;
	}

	/** 六骑自动接敌。连续追击同一目标时，检查两骑的连线能否一直绕转，以及对手能否脱离硬直。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFChargeSurroundTest, "WarSim.M3.Navigation.ChargeSurround",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFChargeSurroundTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Cavalry");
		constexpr int32 Count = 6;
		Setup.PrimarySquadSize = Count;
		if (!TestTrue(TEXT("启动六人骑兵自动行军"), Lab.Initialize() && Lab.Scene->RestartScenario(Setup)
			&& Lab.Sim().GetSquads().Num() == 2))
		{
			return false;
		}

		const auto& Allies = Lab.Sim().GetSquads()[0];
		const auto& Opponents = Lab.Sim().GetSquads()[1];
		const auto& Units = Lab.Sim().GetUnits();
		if (Allies.MemberUnitIndices.Num() != Count || Opponents.MemberUnitIndices.IsEmpty())
		{
			return false;
		}

		auto* Battle = Lab.Scene->GetBattle();
		const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
		TArray<int32> StaggerFrames;
		StaggerFrames.Init(0, Units.NumUnits);
		int32 LongestStagger = 0;
		float Rotation[Count][Count] = {};
		float MaxRotation = 0.0f;
		int32 Previous[Count];
		bool bSurrounded = false;
		bool bMelee = false;
		for (int32& Target : Previous)
		{
			Target = INDEX_NONE;
		}
		for (int32 Frame = 0; Frame < 1500; ++Frame)
		{
			Battle->Tick(Dt);
			if (Lab.Sim().GetPhase() != EWSFBattlePhase::CombatActive)
			{
				continue;
			}
			for (int32 Enemy : Opponents.MemberUnitIndices)
			{
				int32& Duration = StaggerFrames[Enemy];
				Duration = Units.StaggerTimer[Enemy] > 0.0f ? Duration + 1 : 0;
				LongestStagger = FMath::Max(LongestStagger, Duration);
			}

			// 只累计同一对骑兵贴近同一敌人的有向转角。左右避让互相抵消，换敌或分开时重新计数。
			int32 Targets[Count];
			for (int32 I = 0; I < Count; ++I)
			{
				FWSFTacticalStatus Status;
				if (!Lab.Scene->GetTacticalStatus(Allies.SquadId, I, Status))
				{
					return false;
				}
				bMelee |= Status.ExecutedAttack == EWSFBehaviorAttack::Melee;
				Targets[I] = Status.bAlive && Status.TargetDistance <= Status.AttackRange ? Status.TargetUnit : INDEX_NONE;
				for (int32 J = 0; J < I; ++J)
				{
					float& Angle = Rotation[I][J];
					if (Targets[I] == INDEX_NONE || Targets[I] != Targets[J]
						|| Targets[I] != Previous[I] || Targets[J] != Previous[J])
					{
						Angle = 0.0f;
						continue;
					}
					bSurrounded = true;
					const int32 A = Allies.MemberUnitIndices[I];
					const int32 B = Allies.MemberUnitIndices[J];
					const FVector2f Before = Units.PrevPos2D[A] - Units.PrevPos2D[B];
					const FVector2f After = Units.Pos2D[A] - Units.Pos2D[B];
					Angle += FMath::Atan2(FVector2f::CrossProduct(Before, After), FVector2f::DotProduct(Before, After));
					MaxRotation = FMath::Max(MaxRotation, FMath::Abs(Angle));
				}
			}
			FMemory::Memcpy(Previous, Targets, sizeof(Previous));
		}
		TestTrue(TEXT("多名骑兵实际进入同一目标的近战范围并出手"), bSurrounded && bMelee);
		TestTrue(TEXT("围攻同一目标时不持续绕转一整圈"), MaxRotation < 2.0f * UE_PI);
		TestTrue(TEXT("同一目标不能被反复冲击而连续硬直三秒"), LongestStagger * Dt < 3.0f);
		return true;
	}

	/** 交战时对整队连续改令，验证真正的位移、其他军团的自主行动与到位后的控制权交还。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatMoveTest, "WarSim.M3.Navigation.CombatMove",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFCombatMoveTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		if (!Lab.Initialize() || !Lab.Scene->RestartScenario(Setup))
		{
			return false;
		}
		auto* Battle = Lab.Scene->GetBattle();
		const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
		const auto Squad = Lab.Scene->GetPrimarySquad();
		for (int32 I = 0; I < 2400 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
		{
			Battle->Tick(Dt);
		}
		if (!TestTrue(TEXT("接敌无需按键且未自动暂停"), !Battle->IsBattlePaused()
			&& Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive && Lab.Sim().GetSquads().Num() > 1))
		{
			return false;
		}
		const auto& Units = Lab.Sim().GetUnits();
		const auto& Allies = Lab.Sim().GetSquads()[0].MemberUnitIndices;
		const int32 Enemy = Lab.Sim().GetSquads()[1].MemberUnitIndices[0];
		const auto Start = Units.Pos2D;
		const FVector2D First = FVector2D(Start[Allies[0]]) + FVector2D(0, 900);
		const FVector2D Second = FVector2D(Start[Allies[0]]) - FVector2D(1100, 0);
		TestTrue(TEXT("交战时整队移动"), Lab.Scene->RequestMarch(Squad, First));
		Battle->Tick(Dt);
		TestTrue(TEXT("中途后撤取代旧令"), Lab.Scene->RequestMarch(Squad, Second));
		TestTrue(TEXT("无效目标不替换既有路线"), !Lab.Scene->RequestMarch(Squad, FVector2D(Lab.Field().Origin2D))
			&& Lab.Progress().Goal.Equals(Second, 0.01));
		for (int32 I = 0; I < 30; ++I)
		{
			Battle->Tick(Dt);
		}
		FWSFTacticalStatus Leader, Follower;
		TestTrue(TEXT("执行快照区分领袖按令移动和下属入槽"), Lab.Scene->GetTacticalStatus(Squad, 0, Leader)
			&& Lab.Scene->GetTacticalStatus(Squad, 1, Follower) && Leader.bMarchOrdered && Follower.bMarchOrdered
			&& Leader.ExecutedMove == EWSFBehaviorMove::Default && Follower.ExecutedMove == EWSFBehaviorMove::Slot
			&& Leader.bMoving && Follower.bMoving);
		TestTrue(TEXT("领袖和下属一起后撤"), !Allies.ContainsByPredicate([&](int32 Index)
		{
			return Units.Pos2D[Index].X >= Start[Index].X - 30;
		}));
		TestTrue(TEXT("未受令敌军仍在行动"), !Units.Pos2D[Enemy].Equals(Start[Enemy], 20)
			&& Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive);

		// 将对手引向另一处，隔离持续碰撞对精确入槽的干扰，验证两个军团同时持有独立军令。
		TestTrue(TEXT("对手独立机动"), Lab.Scene->RequestMarch(Lab.Sim().GetSquads()[1].SquadId, FVector2D(3600, -1600)));
		for (int32 I = 0; I < 600 && Lab.March() && !Lab.Arrived(); ++I)
		{
			Battle->Tick(Dt);
		}
		TestTrue(TEXT("战中实际到位并继续计时"), Lab.Arrived() && !Battle->IsBattlePaused()
			&& Lab.Members().Num() == Allies.Num() && !Lab.Members().ContainsByPredicate([&](const FWSFMarchMember& Member)
			{
				return !Units.Pos2D[Member.UnitIndex].Equals(FVector2f(Second) + Member.Offset, 0.1f);
			}));
		Battle->Tick(Dt);
		TestTrue(TEXT("到位后交回自主行为"), !Lab.March() && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive);
		TestTrue(TEXT("无领袖也可下达整队军令"), Lab.Scene->SetLeader(Squad, INDEX_NONE)
			&& Lab.Scene->RequestMarch(Squad, First));
		Battle->Tick(Dt);
		TestTrue(TEXT("交战中可取消新令"), Lab.Scene->CancelMarch(Squad) && !Lab.March());
		return true;
	}
}

#endif
