// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "UI/WSFMarchSandbox.h"

#include "AssetCompilingManager.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

/**
 * @file WSFCombatOrdersPlayTest.cpp
 * @brief 重放 2026-12-21 两次 PIE 的五段开战输入。仅保存场地格、拖动朝向和控制器动作，
 *        不注入军团目标、站位、伤害或行军结果。用单步还原逻辑帧，略去暂停、倍速和显示开关。
 */
namespace WSFMarchTests
{
	class FPlayCombatOrders final : public IAutomationLatentCommand
	{
		using EAction = WSFMarchSandbox::EAction;

		/** 日志中的目标为格心，拖动向量按原始三位小数保留。其余操作走控制器的按钮分发入口。 */
		struct FInput
		{
			int32 Frame;
			TOptional<EAction> Action;
			int32 Index = INDEX_NONE;
			FVector2D Goal = FVector2D::ZeroVector;
			FVector2D Facing = FVector2D::ZeroVector;

			FInput(int32 At, int32 X, int32 Y, double DX = 0, double DY = 0)
				: Frame(At), Goal(X, Y), Facing(DX, DY) {}
			FInput(int32 At, EAction Button, int32 Parameter = INDEX_NONE)
				: Frame(At), Action(Button), Index(Parameter) {}
		};

	public:
		explicit FPlayCombatOrders(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			if (++RenderFrame == 1)
			{
				FAssetCompilingManager::Get().FinishAllCompilation();
			}
			if (RenderFrame < 12)
			{
				return false;
			}
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Entry = Player ? Player->GetScenario() : nullptr;
			if (!Entry || !Entry->IsReady() || !Entry->GetActivePreset()->bCombatInspection
				|| Entry->GetActivePreset()->RandomSeed != 103 || Entry->GetTroopName() != TEXT("Archer"))
			{
				Test.AddError(TEXT("现场复演要求加载种子 103 的弹道靶场及其默认兵种"));
				return true;
			}

			const auto Initial = Entry->Options;
			auto& Battle = *Entry->GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto Choose = [&](FName Name)
			{
				const int32 Choice = Entry->GetTroopNames().IndexOfByKey(Name);
				if (Choice == INDEX_NONE)
				{
					return false;
				}
				const uint64 Session = Battle.GetSessionRevision();
				Player->ExecuteAction(EAction::ChooseTroop, Choice);
				return Battle.GetSessionRevision() != Session && Entry->GetTroopName() == Name;
			};
			const auto Reset = [&](int32 Size)
			{
				const uint64 Session = Battle.GetSessionRevision();
				const FName Name = Entry->GetTroopName();
				Player->ExecuteAction(EAction::Reset);
				return Battle.GetSessionRevision() != Session && Battle.GetStepAccumulator().CurrentTickIndex == 0
					&& Battle.IsBattlePaused() && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment
					&& Entry->GetTroopName() == Name && Sim.GetSquads().Num() == 2 && Sim.GetSquads()[0].AliveCount == Size;
			};

			// 第一次进入靶场，先按原帧号增员，后续换兵保留 18 人和场地开关。每段终点取下一次重开输入帧。
			const FInput First[] = {
				{79, 0, -200}, {102, 500, 300}, {131, 700, 500}, {144, 700, 800, -12.148, 35.619},
				{163, 700, 800}, {241, -2000, 0}, {254, -1100, 0}, {294, -2100, 100}, {312, -1900, -300},
				{353, EAction::MoreMembers}, {360, EAction::MoreMembers}, {366, EAction::MoreMembers},
				{372, EAction::MoreMembers}, {379, EAction::MoreMembers}, {384, EAction::MoreMembers},
				{391, EAction::MoreMembers}, {397, EAction::MoreMembers}, {404, EAction::MoreMembers},
				{410, EAction::MoreMembers}, {417, EAction::MoreMembers}, {423, EAction::MoreMembers},
				{430, EAction::MoreMembers}, {437, EAction::MoreMembers}, {443, EAction::MoreMembers},
				{449, EAction::MoreMembers}, {455, EAction::MoreMembers},
				{472, -600, -600}, {520, -900, 100, 143.164, 6.835}, {542, -600, 0, 70.532, 0},
				{567, -400, 200}, {607, -200, 100, 163.513, 0}, {731, EAction::Combat},
				{731, 0, 100}, {748, 0, 100}, {798, 100, 0}, {860, 200, 100},
				{1149, EAction::ToggleGate, 0}, {1548, EAction::ToggleGate, 1},
				{1679, 200, 0}, {1697, 400, 0}, {1730, 500, -1000}, {1791, 1000, -1000},
				{1832, -1300, 100}, {1848, -1700, 0}, {1885, -1900, 0}, {1905, -1400, 200},
				{1925, -2000, 100}, {1960, EAction::ToggleGate, 1}, {2027, -1500, -300}, {2041, -1500, 100},
				{2051, -1700, 100}, {2061, -1900, 100}, {2069, -1900, 100}, {2101, -2100, -400}, {2108, -2100, -400}
			};
			const FInput Second[] = {
				{0, -800, 300}, {13, -1500, 400}, {32, 1200, 300}, {48, 1000, 100}, {289, EAction::Combat},
				{289, 400, -400}, {314, 500, -300}, {371, 800, 100}, {384, 700, -100}, {395, 500, -300},
				{412, 700, -100}, {421, 800, 0}, {428, 800, 0}
			};
			const FInput Third[] = {
				{0, 300, 200}, {52, 500, -100}, {75, 600, 0}, {142, EAction::Combat}, {142, 600, 100},
				{320, 1200, -200}, {336, 1000, -500}, {353, 1100, -400}, {371, 500, 400},
				{384, 600, 500}, {396, 700, 700, -23.741, 77.819}, {409, 800, 800}
			};
			if (!Replay(*Player, *Entry, 1, First, 18, 2682) || !Test.TestTrue(TEXT("从弓兵换为步兵"), Choose(TEXT("Infantry")))
				|| !Replay(*Player, *Entry, 2, Second, 18, 472) || !Test.TestTrue(TEXT("从步兵换为卫队"), Choose(TEXT("Guard")))
				|| !Replay(*Player, *Entry, 3, Third, 18, 702))
			{
				return true;
			}
			for (int32 I = 0; I < 4; ++I)
			{
				Player->ExecuteAction(EAction::Trajectory);
			}
			if (!Test.TestTrue(TEXT("两次重置均保留 18 人"), Reset(18) && Reset(18)))
			{
				return true;
			}

			// 原版三次换骑兵被拒后沿用卫队。修复后原样输入，自然进入骑兵战局，禁止强行写回卫队。
			int32 Changed = 0;
			for (int32 I = 0; I < 3; ++I)
			{
				Changed += Choose(TEXT("Cavalry"));
			}
			const FInput Fourth[] = {
				{0, 0, -700}, {38, 300, -800}, {78, 1000, -900}, {121, 1100, -200},
				{529, EAction::ToggleGate, 0}, {559, -200, 200}, {591, EAction::Combat}, {591, -500, 0},
				{621, -900, -100}, {808, EAction::Capability, 5}, {878, EAction::Smoke},
				{943, EAction::ToggleGate, 2}, {1013, EAction::ToggleGate, 2}, {1027, EAction::ToggleGate, 3},
				{1045, EAction::ToggleGate, 3}, {1084, EAction::ToggleGate, 4}, {1104, EAction::ToggleGate, 4},
				{1153, -800, 200}, {1169, -1300, 300}
			};
			if (!Replay(*Player, *Entry, 4, Fourth, 18, 1206))
			{
				return true;
			}
			const bool bReset18 = Reset(18);
			Changed += Choose(TEXT("Cavalry"));

			// 第二次 PIE 从原始单人配置重新进入。末次原令在 235 帧，额外观察至 450 帧后追加一次 R 验证。
			if (!Test.TestTrue(TEXT("恢复初始剧本"), Entry->RestartScenario(Initial)))
			{
				return true;
			}
			Player->SelectSquad(Entry->GetPrimarySquad(), false);
			if (!Test.TestTrue(TEXT("单人时切换骑兵"), Choose(TEXT("Cavalry"))))
			{
				return true;
			}
			for (int32 I = 1; I < 11; ++I)
			{
				Player->ExecuteAction(EAction::MoreMembers);
			}
			const FInput Fifth[] = {
				{0, 0, 300}, {37, EAction::Combat}, {37, 1000, 0}, {78, 500, 0}, {96, -2000, 100}, {235, 1000, -200}
			};
			if (!Replay(*Player, *Entry, 5, Fifth, 11, 450))
			{
				return true;
			}
			const bool bReset11 = Reset(11);
			Test.AddInfo(FString::Printf(TEXT("靶场复演 | 换骑 %d/4 | 重开 18 人 %d 11 人 %d | 有效移动 %d/5"),
				Changed, int32(bReset18), int32(bReset11), MovingSegments));
			Test.TestEqual(TEXT("四次 18 人切换成功"), Changed, 4);
			Test.TestTrue(TEXT("两种规模均能原编制重开"), bReset18 && bReset11);
			Test.TestEqual(TEXT("五段接令后都有主动位移"), MovingSegments, 5);
			return true;
		}

	private:
		bool Replay(AWSFMarchSandboxController& Player, AWSFBattleScenario& Entry, int32 Segment,
			TConstArrayView<FInput> Inputs, int32 Size, int32 End)
		{
			auto& Battle = *Entry.GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto& Units = Sim.GetUnits();
			const auto Tick = [&]() { return Battle.GetStepAccumulator().CurrentTickIndex; };
			if (!Test.TestTrue(TEXT("每段从同一初始时刻开始"), Tick() == 0 && Sim.GetSquads().Num() == 2
				&& Sim.GetSquads()[1].MemberUnitIndices.Num() == 1 && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment))
			{
				return false;
			}
			const int32 Target = Sim.GetSquads()[1].MemberUnitIndices[0];
			const float Health = Units.Health[Target];
			TArray<FVector2f> Start;
			int32 Open = INDEX_NONE, Orders = 0, Accepted = 0, Active = 0, Attacks = 0;
			float Peak = 0;
			const auto Report = [&]()
			{
				Test.AddInfo(FString::Printf(TEXT("靶场复演 | 段 %d %s %d 人 | 开战 %d 至 %lld | 定位 %d | 受理 %d/%d | 奉令移动 %d 人帧 | 最远 %.2f cm | 出手 %d | 扣血 %.2f"),
					Segment, *Entry.GetTroopName().ToString(), Size, Open, Tick(), int32(Player.FixedDeployment()),
					Accepted, Orders, Active, Peak, Attacks, Health - Units.Health[Target]));
			};
			const auto Advance = [&](int32 To)
			{
				while (Tick() < To)
				{
					// 新规则可能在最后一条输入之后、原操作重开之前已经全灭结算。记录真实结束帧，
					// 不空跑剩余时间，也不允许借此跳过尚未复演的军令。
					if (To == End && Sim.GetPhase() == EWSFBattlePhase::Settlement && !Units.bAlive[Target])
					{
						return true;
					}
					const int64 Before = Tick();
					if (!Entry.StepOnce() || Tick() != Before + 1)
					{
						Test.AddError(FString::Printf(TEXT("靶场复演段 %d 无法推进第 %lld 帧，%s"), Segment, Before, *Entry.LastMessage));
						return false;
					}
					if (Open == INDEX_NONE)
					{
						continue;
					}
					// 只计实际执行主动移动且坐标发生变化的奉令人帧，排除原地被推。位移另取自开战点的历史峰值。
					for (int32 I = 0; I < Size; ++I)
					{
						FWSFTacticalStatus Status;
						if (!Entry.GetTacticalStatus(Entry.GetPrimarySquad(), I, Status))
						{
							Test.AddError(TEXT("无法读取复演成员执行记录"));
							return false;
						}
						Active += Status.bMarchOrdered && Status.bMoving && Status.ExecutedMove != EWSFBehaviorMove::Hold;
						Attacks += Status.ExecutedAttack == EWSFBehaviorAttack::Melee || Status.ExecutedAttack == EWSFBehaviorAttack::Ranged;
						const int32 Unit = Sim.GetSquads()[0].MemberUnitIndices[I];
						Peak = FMath::Max(Peak, FVector2f::Distance(Start[Unit], Units.Pos2D[Unit]));
					}
				}
				return Test.TestTrue(TEXT("严格按输入帧提交"), Tick() == To);
			};
			for (const auto& Input : Inputs)
			{
				if (!Advance(Input.Frame))
				{
					return false;
				}
				if (Input.Action.IsSet())
				{
					Player.ExecuteAction(Input.Action.GetValue(), Input.Index);
					if (Input.Action.GetValue() == EAction::Combat)
					{
						if (!Test.TestTrue(TEXT("以日志编制开战并暂停"), Sim.GetPhase() == EWSFBattlePhase::CombatActive
							&& Battle.IsBattlePaused() && Sim.GetSquads()[0].MemberUnitIndices.Num() == Size))
						{
							return false;
						}
						Open = Input.Frame;
						Start = Units.Pos2D;
					}
					continue;
				}

				bool bAccepted = false;
				if (!Input.Facing.IsZero())
				{
					// 日志已经记录了地表拾取后的世界向量。不再把它投回像素再反投影，
					// 否则同一条短拖动会随 PIE 分辨率改变方向，导致跨宿主复演分叉。
					// 拖动仍走场景原有的编队、落点和朝向校验，鼠标交互及定位拒令由 CombatLive 独立覆盖。
					bAccepted = Entry.RequestFacingMarch(Player.GetSelection(), Input.Goal, Input.Facing);
					if (!Test.TestTrue(FString::Printf(TEXT("第 %d 段第 %d 帧按原朝向下令"), Segment, int32(Input.Frame)), bAccepted))
					{
						return false;
					}
					Battle.SetBattlePaused(false);
					Test.AddInfo(FString::Printf(TEXT("复演朝向 | 段 %d | 帧 %d | 向量 (%.3f, %.3f)"),
						Segment, int32(Input.Frame), Input.Facing.X, Input.Facing.Y));
				}
				else
				{
					// 点击只接受原格。仍从实际视口发令并回读格心，防止把相邻格的合法受理记为成功。
					const float Z = Sim.GetBattleField().SampleGroundHeight(FVector2f(Input.Goal));
					FVector2D Screen;
					if (!Test.TestTrue(TEXT("投影原始行军目标"),
						Player.ProjectWorldLocationToScreen(FVector(Input.Goal.X, Input.Goal.Y, Z), Screen, false)))
					{
						return false;
					}
					Player.PickDestination(Screen);
					FVector2f Point;
					if (!Test.TestTrue(FString::Printf(TEXT("第 %d 段第 %d 帧回读原点击格"), Segment, int32(Input.Frame)),
						Player.GetClickFeedback(Point, bAccepted) && Point.Equals(FVector2f(Input.Goal), 0.1f)))
					{
						return false;
					}
				}
				if (Open != INDEX_NONE)
				{
					++Orders;
					Accepted += bAccepted;
					if (Segment == 5 && Input.Frame == 235)
					{
						Report();
					}
				}
			}
			if (!Advance(End))
			{
				return false;
			}
			Report();
			MovingSegments += !Player.FixedDeployment() && Active > 0 && Peak > 100.0f;
			if (Segment == 5)
			{
				Test.TestTrue(TEXT("末局四令全部受理，骑兵接近并实际攻击目标"), Accepted == 4 && Attacks > 0 && Units.Health[Target] < Health);
			}
			return true;
		}

		FAutomationTestBase& Test;
		int32 RenderFrame = 0;
		int32 MovingSegments = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatOrdersPlayTest, "WarSim.Interactive.CombatOrders",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWSFCombatOrdersPlayTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.CombatComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			AddError(TEXT("无法打开军令复演靶场"));
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayCombatOrders>(*this));
		return true;
	}
}

#endif
