// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Behavior/WSFTactic.h"

#include "Data/WSFTroopTypes.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Organization/WSFChargeThreat.h"
#include "Misc/AutomationTest.h"
#include "Tags/WSFUnitTags.h"

/**
 * @file WSFTacticTest.cpp
 * @brief 直接以固定帧驱动策略与阶段，核对资产边界、保持时间和独立的运行状态。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFTacticTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 两套策略共享同一兵种与能力集，只有应援策略带有阶段和分工。 */
	struct FPlan
	{
		UWSFBehaviorProfile* Profile = NewObject<UWSFBehaviorProfile>();
		UWSFTactic* Stand = NewObject<UWSFTactic>();
		UWSFTactic* Aid = NewObject<UWSFTactic>();

		FPlan()
		{
			Profile->SetupEscort();
			Profile->Tactics = { Stand, Aid };
			Stand->Name = TEXT("警戒");
			Stand->MinimumFrames = 60;
			auto& Idle = Stand->Stages.AddDefaulted_GetRef();
			Idle.Name = TEXT("待命");
			auto& Hold = Idle.Rules.AddDefaulted_GetRef();
			Hold.Name = TEXT("守位");
			Hold.Move = EWSFBehaviorMove::Hold;

			Aid->Name = TEXT("支援");
			Aid->MinimumFrames = 9;
			Aid->Priority = 10;
			Aid->RequiredCapabilities.AddTag(WSFTags::Capability::Melee);
			auto& Enter = Aid->Enter.All.AddDefaulted_GetRef();
			Enter.Fact = EWSFTacticFact::ContactRatio;
			Enter.Threshold = 0.5f;
			Aid->Enter.Any.AddDefaulted_GetRef().Fact = EWSFTacticFact::LeftContacts;
			Aid->Enter.Any.AddDefaulted_GetRef().Fact = EWSFTacticFact::RightContacts;
			Aid->Sustain.All.AddDefaulted_GetRef().Fact = EWSFTacticFact::Contacts;
			Aid->Stages = { Idle, Idle };
			auto& Send = Aid->Stages[1];
			Send.Name = TEXT("派员");
			Send.SupportLimit = 2;
			auto& Move = Send.Rules.AddDefaulted_GetRef();
			Move.Name = TEXT("补位");
			Move.Priority = 20;
			Move.Enter.All.AddDefaulted_GetRef().Test = EWSFBehaviorTest::Supporting;
			Move.Move = EWSFBehaviorMove::Approach;
			auto& Edge = Aid->Stages[0].Transitions.AddDefaulted_GetRef();
			Edge.Next = Send.Name;
			Edge.MinimumFrames = 3;
			auto& Calm = Edge.When.All.AddDefaulted_GetRef();
			Calm.Fact = EWSFTacticFact::Staggered;
			Calm.bBelow = true;
			Send.Transitions.AddDefaulted_GetRef().Next = Idle.Name;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIntercept, "WarSim.M2.Battle.Tactics.Interception", Flags)

	bool FIntercept::RunTest(const FString&)
	{
		const FVector2f Velocity(-100.0f, 0.0f);
		const auto Impact = [&](float X, float Y)
		{
			return WSFChargeThreat::TimeToContact(FVector2f(X, Y), Velocity, 50.0f);
		};
		TestEqual(TEXT("直冲取首次接触时间"), Impact(250, 0), 2.0f);
		TestEqual(TEXT("相切时仍需迎击"), Impact(250, 50), 2.5f);
		TestEqual(TEXT("侧向掠过时即使距离缩短也不架枪"), Impact(250, 51), MAX_flt);
		TestEqual(TEXT("冲过后解除预警"), Impact(-250, 0), MAX_flt);
		TestTrue(TEXT("正面骑兵可比更近的侧翼骑兵先撞到"), Impact(250, 0) < Impact(230, 50));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBinding, "WarSim.M2.Battle.Tactics.StrategyBinding", Flags)

	bool FBinding::RunTest(const FString&)
	{
		FPlan Plan;
		FWSFTroopTableRow Row;
		FString Error;
		const auto Valid = [&]() { return Plan.Profile->ValidateForTroop(Row, Error); };
		TestTrue(TEXT("同兵种绑定多套可用策略"), Valid());
		auto& Required = Plan.Aid->Stages[1].SupportCapabilities;
		Required.AddTag(WSFTags::Capability::Ranged);
		TestFalse(TEXT("支援任务不能要求近战兵种远射"), Valid());
		Required.Reset();
		Plan.Profile->SafeDistance = 700.0f;
		TestFalse(TEXT("不能只填写解除距离"), Valid());
		Plan.Profile->SafeDistance = 0.0f;
		Plan.Profile->AvoidDistance = 300.0f;
		TestFalse(TEXT("安全距离不得小于退避距离"), Valid());
		Plan.Profile->SafeDistance = 700.0f;
		TestTrue(TEXT("安全距离大于起退距离"), Valid());
		auto& Range = Plan.Aid->Discipline;
		Range.FreeRadius = 300;
		Range.Limit = 600;
		Range.ReleaseRadius = 200;
		TestFalse(TEXT("策略覆盖必须先启用基础纪律"), Valid());
		Plan.Profile->Discipline = Range;
		TestTrue(TEXT("基础纪律和策略覆盖可共用"), Valid());
		Range.ReleaseRadius = 300;
		TestFalse(TEXT("归队解除距离必须小于自由半径"), Valid());
		Range.ReleaseRadius = 200;
		Range.RetreatRatio = 0.4f;
		TestFalse(TEXT("整体后撤须限制累计距离"), Valid());
		Range.RetreatDistance = 600;
		TestTrue(TEXT("完整的整体后撤配置"), Valid());
		Plan.Profile->Tactics.Add(Plan.Aid);
		TestFalse(TEXT("拒绝重复策略"), Valid());
		Plan.Profile->Tactics.Pop();
		auto& Edge = Plan.Aid->Stages[0].Transitions[0];
		Edge.Next = TEXT("不存在");
		TestFalse(TEXT("拒绝悬空出口"), Valid());
		Edge.Next = Plan.Aid->Stages[1].Name;
		Plan.Aid->Enter.All[0].Threshold = 1.1f;
		TestFalse(TEXT("比例必须在零到一之间"), Valid());
		Plan.Aid->Enter.All[0].Threshold = 1.0f;
		TestTrue(TEXT("修正错误后重新校验"), Valid());
		Plan.Aid->RequiredCapabilities.AddTag(WSFTags::Capability::Ranged);
		TestFalse(TEXT("策略不能给近战兵种授权远射"), Valid());
		Plan.Aid->RequiredCapabilities.Reset();
		Plan.Aid->Stages[0].Rules[0].Attack = EWSFBehaviorAttack::Ranged;
		TestFalse(TEXT("即使未声明授权也不能接受完全不可执行的阶段"), Valid());
		Plan.Profile->Tactics.Reset();
		TestTrue(TEXT("旧表使用原规则"), Valid() && &Plan.Profile->RulesFor(0, 0) == &Plan.Profile->Rules);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSelection, "WarSim.M2.Battle.Tactics.StrategySelection", Flags)

	bool FSelection::RunTest(const FString&)
	{
		FPlan Plan;
		FWSFCapabilitySet Grants;
		Grants.Initialize(FWSFTroopTableRow{});
		FWSFTacticStatus A, B;
		A.Facts.Alive = B.Facts.Alive = 4;
		const auto Step = [&](int64 Frame, bool bAdvance = true)
		{
			return A.Update(*Plan.Profile, Grants, Frame, bAdvance);
		};
		TestTrue(TEXT("第一帧进入常规策略"), Step(0) && A.Strategy == Plan.Stand->Name);
		A.Facts.Contacts = 2;
		TestFalse(TEXT("仅符合必选条件时不触发"), Step(1));
		A.Facts.RightContacts = 2;
		TestTrue(TEXT("满足任一侧接敌即可打断低优先级保持期"), Step(2) && A.Strategy == Plan.Aid->Name);
		TestTrue(TEXT("共享资产的另一支军团仍在警戒"), B.Update(*Plan.Profile, Grants, 2) && B.Strategy == Plan.Stand->Name);
		TestFalse(TEXT("未到阶段最短帧数"), Step(4));
		A.Facts.Staggered = 1;
		TestFalse(TEXT("反向比较不含阈值"), Step(5));
		A.Facts.Staggered = 0;
		TestFalse(TEXT("暂停刷新不跳阶段"), Step(5, false));
		TestTrue(TEXT("一次只走一条边"), Step(6) && A.StageIndex == 1 && A.SinceFrame == 2 && A.StageFrame == 6);

		// 同一阶段的成员只在任务指派上不同，最终移动意图必须不同。
		FWSFBehaviorContext Context;
		Context.StrategyIndex = A.StrategyIndex;
		Context.StageIndex = A.StageIndex;
		Context.bTarget = true;
		Context.bCombat = true;
		FWSFBehaviorMemory Memory;
		TestTrue(TEXT("非支援者守位"), Plan.Profile->Evaluate(Context, Grants, Memory).Move == EWSFBehaviorMove::Hold);
		Context.bSupporting = true;
		TestTrue(TEXT("支援者补位"), Plan.Profile->Evaluate(Context, Grants, Memory).Move == EWSFBehaviorMove::Approach);

		A.Facts.Contacts = 0;
		TestTrue(TEXT("短暂失去目标仍保持策略"), Step(7) && A.Strategy == Plan.Aid->Name && A.StageIndex == 0);
		A.Facts.Contacts = 1;
		Step(12);
		TestTrue(TEXT("退出门槛和进入门槛分离"), A.Strategy == Plan.Aid->Name && A.EntryFacts.Contacts == 2);
		A.Facts.Contacts = 0;
		TestTrue(TEXT("维持条件失效后退出"), Step(13) && A.Strategy == Plan.Stand->Name);
		A.Facts.Contacts = 2;
		TestTrue(TEXT("重新进入从第一阶段开始"), Step(14) && A.StageIndex == 0 && A.Strategy == Plan.Aid->Name);
		Grants.Disable(WSFTags::Capability::Melee);
		TestTrue(TEXT("失去授权打断最短保持期"), Step(15) && A.Strategy == Plan.Stand->Name);
		Grants.Enable(WSFTags::Capability::Melee);
		Plan.Aid->Priority = 0;
		TestTrue(TEXT("同优先级按绑定顺序裁决"), !Step(100) && A.Strategy == Plan.Stand->Name);
		A.Facts.Alive = 0;
		TestTrue(TEXT("无存活成员时清除策略与阶段"), Step(101) && A.Strategy.IsNone() && A.Stage.IsNone());
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
