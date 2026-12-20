// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFMarchTestScene.h"
#include "Tags/WSFUnitTags.h"
#include "UI/WSFMarchSandbox.h"
#include "Misc/AutomationTest.h"

/**
 * 直接装配 02 的军团、阵型与行为资产。所有位置和阵型变化均来自场景命令。
 * 进攻方始终沿同一路线接近。正、侧、背表示防守阵型在开战时的朝向，
 * 单兵看到来敌后仍可自行转身，不能用初始朝向推断命中时的伤害倍率。
 */
namespace WSFMarchTests::FormationAcceptance
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 复用场景配置重开。每次重开都重新拿取句柄，避免旧引用绕过会话检查。 */
	static bool Deploy(FTestScene& Lab, FName Troop, FVector2D Facing, bool bLate, bool bReinforce,
		UWSFFormationProfile*& FinalLayout)
	{
		auto& Scene = *Lab.Scene;
		auto Setup = Scene.Options;
		Setup.TroopRow = Troop;
		Setup.SquadTroops.Add(4, TEXT("Cavalry"));
		if (!Scene.RestartScenario(Setup))
		{
			return false;
		}
		const auto Line = Scene.GetSquadByNumber(1);
		FinalLayout = Scene.GetFormationProfile(Line);
		if (!FinalLayout)
		{
			return false;
		}
		if (bLate)
		{
			// 临敌组在散阵或楔阵中行进和待命，接近后才切回与提前组相同的队形。
			const auto* Choice = Scene.GetActivePreset()->FormationChoices.FindByPredicate([&](const auto& Candidate)
			{
				return Candidate && Candidate.Get() != FinalLayout
					&& (Candidate->Layout == EWSFSlotLayout::Loose || Candidate->Layout == EWSFSlotLayout::Wedge);
			});
			if (!Choice || !Scene.SetFormationProfile(Line, Choice->Get()))
			{
				return false;
			}
		}

		auto March = [&](FWSFSquadId Id, FVector2D Goal, FVector2D Direction)
		{
			if (!Scene.RequestFacingMarch({ Id }, Goal, Direction))
			{
				return false;
			}
			for (int32 Step = 0; Step < 1800; ++Step)
			{
				if (Scene.GetMarchProgress(Id).Status == EWSFMarchStatus::Arrived)
				{
					return true;
				}
				if (!Scene.StepOnce())
				{
					return false;
				}
			}
			return false;
		};
		if (!March(Line, FVector2D(3200, 0), Facing)
			|| (bReinforce && !March(Scene.GetSquadByNumber(2), FVector2D(2350, 950), FVector2D(1, 0))))
		{
			return false;
		}
		FString Feedback;
		return Scene.BeginCombat() && WSFMarchSandbox::RequestApproach(Scene, Line, Feedback);
	}

	/** 与 HUD 采用同一恢复口径。分别冻结双方第一轮冲击，避免第二次冲击覆盖第一次的恢复时刻。 */
	struct FFirstImpact
	{
		WSFMarchSandbox::FRecovery Status;
		int32 Member = INDEX_NONE;
		int32 PeakMember = INDEX_NONE;
		int32 PeakStep = INDEX_NONE;
		int32 Attacks = 0;
		int32 Braced = 0;

		void Sample(const WSFMarchSandbox::FTacticalView& View, int32 Step)
		{
			int32 Close = 0;
			int32 Hit = INDEX_NONE;
			float MaxDistance = 0;
			int32 Farthest = INDEX_NONE;
			for (const auto& Unit : View.Members)
			{
				Close += Unit.SlotDistance <= 100.0f;
				if (Unit.bStaggered && Hit == INDEX_NONE)
				{
					Hit = Unit.Member;
				}
				if (Unit.SlotDistance > MaxDistance)
				{
					MaxDistance = Unit.SlotDistance;
					Farthest = Unit.Member;
				}
				Attacks += Unit.ExecutedAttack == EWSFBehaviorAttack::Melee;
				Braced += Unit.ExecutedAttack == EWSFBehaviorAttack::Brace;
			}
			if (Status.Recovered != INDEX_NONE)
			{
				return;
			}
			if (Member == INDEX_NONE)
			{
				Member = Hit;
			}
			if (Member != INDEX_NONE && MaxDistance > Status.Peak)
			{
				PeakMember = Farthest;
				PeakStep = Step;
			}
			Status.Sample(Step, Hit != INDEX_NONE, Close, View.Members.Num(), MaxDistance);
		}

		FString Describe() const
		{
			if (Status.Hit == INDEX_NONE)
			{
				return TEXT("未发生硬直");
			}
			const auto Delay = Status.Recovered == INDEX_NONE ? FString(TEXT("观察期内未恢复"))
				: FString::Printf(TEXT("%lld 步恢复"), Status.Recovered - Status.Hit);
			return FString::Printf(TEXT("首次硬直 %lld 步成员 %d，离槽峰值 %.1f cm（步 %d 成员 %d），%s"),
				Status.Hit, Member, Status.Peak, PeakStep, PeakMember, *Delay);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImpactMatrix, "WarSim.M3.Formation.ImpactMatrix", Flags)

	bool FImpactMatrix::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		const FVector2D Directions[] = { { 1, 0 }, { 0, 1 }, { -1, 0 } };
		const TCHAR* Names[] = { TEXT("正面"), TEXT("侧面"), TEXT("背面") };
		for (const FName Troop : { FName(TEXT("Guard")), FName(TEXT("Infantry")) })
		{
			for (int32 Direction = 0; Direction < UE_ARRAY_COUNT(Directions); ++Direction)
			{
				for (bool bLate : { false, true })
				{
					const FString Label = FString::Printf(TEXT("%s %s %s"), *Troop.ToString(), Names[Direction],
						bLate ? TEXT("临敌结阵") : TEXT("提前结阵"));
					UWSFFormationProfile* Layout = nullptr;
					if (!Deploy(Lab, Troop, Directions[Direction], bLate, false, Layout))
					{
						AddError(Label + TEXT(" 布阵或前出失败，") + Scene.LastMessage);
						return false;
					}
					const auto Line = Scene.GetSquadByNumber(1);
					const auto Riders = Scene.GetSquadByNumber(4);
					const int64 Start = Lab.Frame();
					FFirstImpact Defense, Attack;
					int32 Samples = 0;
					// 从骑兵前出后的第一步记作 0，和已有 Approach 对照一致。
					// 侧后方来袭可能从第一排背后先碰到尾兵，故统一在最早冲击前切阵，并检查前置条件。
					constexpr int32 ReformStep = 56;
					for (; Samples < 360 && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive; ++Samples)
					{
						if (bLate && Samples == ReformStep)
						{
							if (!TestTrue(Label + TEXT(" 双方均未遭冲击就启动切阵"),
								Defense.Member == INDEX_NONE && Attack.Member == INDEX_NONE && Scene.GetFormationProfile(Line) != Layout
								&& Scene.SetFormationProfile(Line, Layout)))
							{
								AddError(Scene.LastMessage);
								return false;
							}
						}
						if (!Scene.StepOnce())
						{
							AddError(Label + TEXT(" 单步失败，") + Scene.LastMessage);
							return false;
						}
						Defense.Sample(WSFMarchSandbox::FTacticalView(Scene, INDEX_NONE, Line), Samples);
						Attack.Sample(WSFMarchSandbox::FTacticalView(Scene, INDEX_NONE, Riders), Samples);
					}
					AddInfo(FString::Printf(TEXT("阵型冲击 | %s | 前出帧 %lld | 观察 %d 步 | 守方 %s | 骑兵 %s | 架枪 %d 人帧 | 双方近战 %d/%d"),
						*Label, Start, Samples, *Defense.Describe(), *Attack.Describe(), Defense.Braced, Defense.Attacks, Attack.Attacks));
					TestTrue(Label + TEXT(" 实际列阵且发生有效对抗"), Samples > ReformStep && Scene.GetFormationProfile(Line) == Layout
						&& (Attack.Member != INDEX_NONE || Defense.Member != INDEX_NONE || Defense.Attacks + Attack.Attacks > 0));
					if (Troop == TEXT("Infantry"))
					{
						TestEqual(Label + TEXT(" 未获得架枪能力"), Defense.Braced, 0);
					}
					if (!bLate && Direction == 0)
					{
						TestTrue(Label + TEXT(" 正面基准冲击应造成硬直"), Troop == TEXT("Guard")
							? Attack.Member != INDEX_NONE : Defense.Member != INDEX_NONE);
					}
				}
			}
		}
		return true;
	}

	/** 长途行军就近补位后，成员号与槽号已经不同。换帅只能要求新帅占阵心，
	 * 其他人的总路程不应超过让新旧领袖互换槽位的可行解。全程不推进逻辑时间。
	 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLeaderSlots, "WarSim.M3.Formation.LeaderSlots", Flags)

	bool FLeaderSlots::RunTest(const FString&)
	{
		FTestScene Lab;
		UWSFFormationProfile* Layout = nullptr;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison"))
			|| !Deploy(Lab, TEXT("Infantry"), FVector2D(1, 0), false, false, Layout) || !Lab.Scene->StepOnce())
		{
			AddError(TEXT("未能进入已成阵的战斗场景"));
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto& Units = Lab.Sim().GetUnits();
		const auto Positions = Units.Pos2D;
		const auto Frame = Lab.Frame();
		const WSFMarchSandbox::FTacticalView Before(Scene);
		if (!TestTrue(TEXT("战斗开始，领袖在位且成员已经就近补位"), Before.Leader == 0
			&& Before.Members.Num() > 2 && Before.Members[0].Discipline.Limit > 0
			&& Before.Members.ContainsByPredicate([&](const auto& U)
			{
				return Units.SlotIndexInSquad[Before.Squad->MemberUnitIndices[U.Member]] != U.Member;
			}) && !Before.Members.ContainsByPredicate([](const auto& U) { return U.SlotDistance > 100.0f; })))
		{
			return false;
		}
		const auto Line = Scene.GetPrimarySquad();
		const auto Center = Before.Members[Before.Leader].CombatAnchor;
		// 暂停时先卸任再重新任命原领袖，最后轮换至下一名在场成员。与实机 L、K、K 输入顺序一致。
		if (!TestTrue(TEXT("已成阵时允许卸任"), Scene.SetLeader(Line, INDEX_NONE)))
		{
			return false;
		}
		for (int32 Next : { Before.Leader, Before.Leader + 1 })
		{
			if (!TestTrue(TEXT("暂停换帅不瞬移、不推进战局"), Scene.SetLeader(Line, Before.Members[Next].Member)
				&& Lab.Frame() == Frame && Positions == Units.Pos2D))
			{
				return false;
			}
			const WSFMarchSandbox::FTacticalView After(Scene);
			if (!TestTrue(TEXT("新领袖独占原战斗阵心"), After.Leader == Next && After.Members.Num() == Before.Members.Num()
				&& After.Members[Next].CombatAnchor.Equals(Center, 0.01) && After.Members[Next].Slot.Equals(Center, 0.01)))
			{
				return false;
			}
			double Bound = 0.0;
			double Total = 0.0;
			double Peak = 0.0;
			int32 Close = 0;
			int32 Retained = 0;
			for (int32 I = 0; I < Before.Members.Num(); ++I)
			{
				const auto& Unit = After.Members[I];
				const int32 Swap = I == Next ? Before.Leader : (I == Before.Leader ? Next : I);
				const FVector2D Position(Positions[Before.Squad->MemberUnitIndices[Unit.Member]]);
				Bound += (Before.Members[Swap].Slot - Position).Size();
				const double Distance = (Unit.Slot - Position).Size();
				Total += Distance;
				Peak = FMath::Max(Peak, Distance);
				Close += Distance <= 100.0;
				Retained += Unit.Slot.Equals(Before.Members[I].Slot, 0.01);
			}
			AddInfo(FString::Printf(TEXT("成阵换帅 | 帧 %lld | 领袖成员 %d | 保留原位 %d | 就位 %d/%d | 最大离槽 %.1f cm | 总路程 %.1f cm，互换上限 %.1f cm"),
				Frame, After.Members[Next].Member, Retained, Close, After.Members.Num(), Peak, Total, Bound));
			TestTrue(TEXT("保持八成就位且无需全队按名册重排"), Close * 5 >= After.Members.Num() * 4
				&& Retained >= After.Members.Num() - (Next == Before.Leader ? 0 : 2) && Total <= Bound + 0.1);
		}
		return true;
	}

	/** 把增减员和冲击分开观察。已完成远距离行军，敌军仍在前出。
	 * 同帧减一人再补一人，位置不变，可以直接量出重编造成的离槽，不混入推挤或硬直。
	 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrengthSlots, "WarSim.M3.Formation.StrengthSlots", Flags)

	bool FStrengthSlots::RunTest(const FString&)
	{
		using WSFMarchSandbox::FTacticalView;
		FTestScene Lab;
		UWSFFormationProfile* Layout = nullptr;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison"))
			|| !Deploy(Lab, TEXT("Infantry"), FVector2D(1, 0), false, false, Layout) || !Lab.Scene->StepOnce())
		{
			AddError(TEXT("未能进入已成阵的战斗场景"));
			return false;
		}
		auto& Scene = *Lab.Scene;
		const auto Line = Scene.GetPrimarySquad();
		const auto& Units = Lab.Sim().GetUnits();
		const auto Frame = Lab.Frame();
		const FTacticalView Before(Scene);
		const int32 Initial = Before.Members.Num();
		if (!TestTrue(TEXT("减员前全员已在槽位附近"), Initial > 2 && Before.Leader == 0
			&& !Before.Members.ContainsByPredicate([](const auto& U) { return U.SlotDistance > 100.0f || U.bStaggered; })))
		{
			return false;
		}
		const auto Positions = Units.Pos2D;
		for (int32 Count : { Initial - 1, Initial })
		{
			if (!TestTrue(TEXT("同帧减员与补员"), Scene.SetSquadSize(Line, Count) && Lab.Frame() == Frame))
			{
				return false;
			}
			const FTacticalView Now(Scene);
			TSet<int32> Slots;
			int32 Retained = 0;
			int32 Eligible = 0;
			int32 Close = 0;
			int32 Farthest = INDEX_NONE;
			double Peak = 0;
			for (const auto& Unit : Now.Members)
			{
				const int32 Index = Now.Squad->MemberUnitIndices[Unit.Member];
				const int32 Slot = Units.SlotIndexInSquad[Index];
				if (Slot < 0 || Slot >= Count || Slots.Contains(Slot) || Unit.Member == Initial - 1
					|| (Positions.IsValidIndex(Index) && Positions[Index] != Units.Pos2D[Index]))
				{
					AddError(TEXT("旧成员瞬移、死者复用或压紧槽号冲突"));
					return false;
				}
				Slots.Add(Slot);
				// 新援尚未归队，不计入原队的离槽峰值。只统计重编后几何位置依然存在的旧槽。
				if (Unit.Member < Initial)
				{
					const auto Original = Before.Members[Unit.Member].Slot;
					Eligible += Now.Members.ContainsByPredicate([&](const auto& U) { return U.Slot.Equals(Original, 0.01); });
					Retained += Unit.Slot.Equals(Original, 0.01);
					const double Distance = (Unit.Slot - FVector2D(Units.Pos2D[Index])).Size();
					Close += Distance <= 100;
					if (Distance > Peak)
					{
						Peak = Distance;
						Farthest = Unit.Member;
					}
				}
			}
			if (Count == Initial)
			{
				// 同帧只空出一个旧槽，补齐原阵形时最多一名旧随员因填缺而留在替代槽。
				TestTrue(TEXT("增减员后其余存活成员沿用原槽"), Retained >= Initial - 2);
			}
			TestTrue(TEXT("槽号连续，战斗阵心未随增减员移动"), Slots.Num() == Count && Now.Leader == 0
				&& Now.Members[0].CombatAnchor.Equals(Before.Members[0].CombatAnchor, 0.01));
			AddInfo(FString::Printf(TEXT("成阵增减员 | 帧 %lld | 在场 %d | 仍可使用的原位保留 %d/%d | 原队就位 %d/%d | 峰值 %.1f cm 成员 %d"),
				Frame, Count, Retained, Eligible, Close, Initial - 1, Peak, Farthest));
		}
		// 从补员后起计到来袭前，沿用 HUD 的八成就位且连续半秒稳定口径，不伪造首次硬直。
		int32 Stable = INDEX_NONE;
		int32 Recovered = INDEX_NONE;
		for (int32 Step = 1; Step <= 60; ++Step)
		{
			if (!Scene.StepOnce())
			{
				AddError(TEXT("补员后单步失败，") + Scene.LastMessage);
				return false;
			}
			const FTacticalView Now(Scene);
			int32 Close = 0;
			bool bStaggered = false;
			for (const auto& U : Now.Members)
			{
				Close += U.SlotDistance <= 100.0f;
				bStaggered |= U.bStaggered;
			}
			if (bStaggered || Close * 5 < Initial * 4)
			{
				Stable = INDEX_NONE;
			}
			else if (Stable == INDEX_NONE)
			{
				Stable = Step;
			}
			else if (Step - Stable >= 15)
			{
				Recovered = Step;
				break;
			}
		}
		AddInfo(FString::Printf(TEXT("成阵增减员 | 补员后含新援回稳步数 %d（-1 表示前 60 步未回稳）"), Recovered));
		return true;
	}

	/** 以实际支援成员的编号接任。旧任务即使仍有同名目标，也不得把新领袖继续算作支援者。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandHandoff, "WarSim.M3.Formation.CommandHandoff", Flags)

	bool FCommandHandoff::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		int64 First = INDEX_NONE;
		for (bool bReplace : { false, true })
		{
			UWSFFormationProfile* Layout = nullptr;
			if (!Deploy(Lab, TEXT("Infantry"), FVector2D(1, 0), false, true, Layout))
			{
				AddError(TEXT("前排与后援部署失败，") + Scene.LastMessage);
				return false;
			}
			const auto Front = Scene.GetSquadByNumber(1);
			const auto Rear = Scene.GetSquadByNumber(2);
			const auto EnemyId = Scene.GetSquadByNumber(4);
			const auto& Sim = Lab.Sim();
			const auto& Units = Sim.GetUnits();
			const auto* Enemy = Sim.GetSquads().FindByPredicate([EnemyId](const auto& Squad) { return Squad.SquadId == EnemyId; });
			if (!TestNotNull(TEXT("对手仍在场"), Enemy))
			{
				return false;
			}
			int32 Helper = INDEX_NONE;
			int32 Shots = 0;
			int32 After = 0;
			const auto ReadRear = [&]()
			{
				const WSFMarchSandbox::FTacticalView Team(Scene, INDEX_NONE, Rear);
				if (Team.Tactic.Strategy.IsNone() || Team.Members.IsEmpty() || Sim.GetSquadMarch(Rear))
				{
					return false;
				}
				for (const auto& Unit : Team.Members)
				{
					if (Unit.ExecutedAttack == EWSFBehaviorAttack::Ranged && Enemy->MemberUnitIndices.Contains(Unit.ExecutedTarget))
					{
						++Shots;
					}
					if (Unit.bMarchOrdered)
					{
						return false;
					}
				}
				return true;
			};
			for (int32 Step = 0; Step < 300 && Helper == INDEX_NONE; ++Step)
			{
				if (!TestTrue(TEXT("前排遇袭时后排独立决策"), Scene.StepOnce() && ReadRear()))
				{
					return false;
				}
				const WSFMarchSandbox::FTacticalView Team(Scene, INDEX_NONE, Front);
				for (const auto& Unit : Team.Members)
				{
					if (Unit.bSupporting && !Unit.bLeaderSelf && Unit.TargetUnit != INDEX_NONE)
					{
						Helper = Unit.Member;
						break;
					}
				}
			}
			const int64 Change = Lab.Frame();
			if (!bReplace)
			{
				First = Change;
			}
			const int32 Leader = bReplace ? Helper : INDEX_NONE;
			if (!TestTrue(TEXT("同一接战帧执行卸任或接替，暂停不偷帧"), Helper != INDEX_NONE && Change == First
				&& Scene.SetLeader(Front, Leader) && Lab.Frame() == Change))
			{
				return false;
			}
			const WSFMarchSandbox::FTacticalView Rebuilt(Scene, INDEX_NONE, Front);
			int32 Leaders = 0;
			int32 Assigned = 0;
			TSet<int32> Slots;
			for (const auto& Unit : Rebuilt.Members)
			{
				Leaders += Unit.bLeaderSelf;
				Assigned += Unit.bSupporting;
				const int32 Slot = Units.SlotIndexInSquad[Rebuilt.Squad->MemberUnitIndices[Unit.Member]];
				if (Unit.bLeaderSelf != (Unit.Member == Leader) || (Unit.bLeaderSelf && Unit.bSupporting)
					|| (!bReplace && Unit.Leader != EWSFLeaderState::Unassigned) || Slot < 0 || Slots.Contains(Slot))
				{
					AddError(FString::Printf(TEXT("帧 %lld 成员 %d 领袖身份、支援名额或槽位冲突"), Change, Unit.Member));
					return false;
				}
				Slots.Add(Slot);
			}
			TestTrue(TEXT("换帅后按在场成员重排，名额和实际响应一致"), Leaders == int32(bReplace)
				&& Rebuilt.Tactic.Facts.bLeaderActive == bReplace && !Rebuilt.Members.IsEmpty()
				&& Assigned == Rebuilt.Tactic.SupportCount && Assigned <= 3);
			// 同一名敌人可能也处于本地射程，不能只按目标编号是否重复判断旧支援任务残留。
			// 同帧暂停原支援者的索敌能力，检查旧目标与名额一起释放，再恢复其授权。
			FWSFTacticalStatus Unit;
			if (!TestTrue(TEXT("停用原支援者的索敌时释放目标和支援名额"),
				Scene.ChangeCapability(Front, Helper, WSFTags::Capability::Target, EWSFCapabilityChange::Disable)
				&& Scene.GetTacticalStatus(Front, Helper, Unit) && !Unit.bSupporting && Unit.TargetUnit == INDEX_NONE
				&& Scene.ChangeCapability(Front, Helper, WSFTags::Capability::Target, EWSFCapabilityChange::Enable)
				&& Lab.Frame() == Change))
			{
				return false;
			}
			// 仅调动前排。后援以自己的策略和射程出手，不允许将同阵营命令扩散至无关军团。
			if (!TestTrue(TEXT("前排单独撤向空地"), Scene.RequestFacingMarch({ Front }, FVector2D(1600, -1400), FVector2D(1, 0))))
			{
				AddError(Scene.LastMessage);
				return false;
			}
			const int32 Before = Shots;
			for (int32 Step = 0; Step < 120 && Sim.GetPhase() == EWSFBattlePhase::CombatActive; ++Step)
			{
				if (!TestTrue(TEXT("前排改令不接管后援"), Scene.StepOnce() && ReadRear()))
				{
					return false;
				}
				if (Step == 0)
				{
					const WSFMarchSandbox::FTacticalView Ordered(Scene, INDEX_NONE, Front);
					TestTrue(TEXT("行军挂起策略并释放全部支援任务"), Ordered.Tactic.Strategy.IsNone()
						&& Ordered.Tactic.SupportCount == 0 && !Ordered.Members.IsEmpty()
						&& !Ordered.Members.ContainsByPredicate([](const auto& U) { return U.bSupporting; })
						&& Ordered.Members.ContainsByPredicate([](const auto& U) { return U.bMarchOrdered; }));
				}
				++After;
			}
			AddInfo(FString::Printf(TEXT("指挥变化 | %s | 军令帧 %lld | 原支援成员 %d | 重排名额 %d | 后援发射 %d，改令后 %d | 观察 %d 步"),
				bReplace ? TEXT("换帅") : TEXT("卸任"), Change, Helper, Assigned, Shots, Shots - Before, After));
			TestTrue(TEXT("前排改令前后，后援都对来袭军团实际发射"), Before > 0 && Shots > Before);
			if (!TestTrue(TEXT("重开使前后军与对手旧句柄失效"), Scene.RestartScenario(Scene.Options) && Lab.Frame() == 0
				&& !Scene.GetTacticalStatus(Front, Helper, Unit) && !Scene.GetTacticalStatus(Rear, 0, Unit)
				&& !Scene.GetTacticalStatus(EnemyId, 0, Unit)))
			{
				return false;
			}
			const WSFMarchSandbox::FTacticalView Fresh(Scene);
			TestTrue(TEXT("重开清除激活任务、目标和旧军令"), Fresh.Leader == 0 && Fresh.Tactic.Strategy.IsNone()
				&& Fresh.Tactic.SupportCount == 0 && !Lab.March() && Lab.Sim().AreOpponentOrdersEnabled()
				&& !Fresh.Members.ContainsByPredicate([](const auto& U)
				{ return U.bSupporting || U.TargetUnit != INDEX_NONE || U.bMarchOrdered || U.AttacksExecuted != 0; }));
		}
		return true;
	}
}

#endif
