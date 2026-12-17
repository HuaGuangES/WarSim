// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Behavior/WSFBehaviorProfile.h"

#include "Data/WSFTroopTypes.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 兵种只提供静态授权。动态来源必须严格配对，不能通过撤销临时能力影响基础授权。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCapabilitySetTest, "WarSim.M2.Unit.CapabilitySet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCapabilitySetTest::RunTest(const FString& Parameters)
{
	using namespace WSFTags::Capability;
	FWSFTroopTableRow Row;
	FWSFCapabilitySet Set;
	Row.TroopCategoryTag = WSFTags::Troop::Spear;
	Row.Capabilities.AddTag(Shield);
	Set.Initialize(Row);
	TestTrue(TEXT("旧表补充共有、近战、架枪和额外授权"), Set.CanUseAll(EWSFCapability::Move | EWSFCapability::Follow
		| EWSFCapability::Target | EWSFCapability::Turn | EWSFCapability::Melee | EWSFCapability::Brace | EWSFCapability::Shield));
	TestFalse(TEXT("没有远程武器不能自行射击"), Set.Has(Ranged));
	TestFalse(TEXT("空标签不能授予能力"), Set.Grant(FGameplayTag()));
	TestFalse(TEXT("直接撤销不得剥夺基础授权"), Set.Revoke(Shield));
	TestTrue(TEXT("撤销额外来源后保留原来的盾牌"), Set.Grant(Shield) && Set.Revoke(Shield) && Set.IsEnabled(Shield));
	TestTrue(TEXT("先封禁后授予仍然不可用"), Set.Disable(Charge) && Set.Grant(Charge)
		&& Set.Has(Charge) && !Set.IsEnabled(Charge));
	TestTrue(TEXT("多来源封禁持续到最后一层"), Set.Disable(Charge) && Set.Enable(Charge)
		&& !Set.IsEnabled(Charge) && Set.Enable(Charge) && Set.IsEnabled(Charge) && !Set.Enable(Charge));
	TestTrue(TEXT("多来源授予持续到最后一层"), Set.Grant(Charge) && Set.Revoke(Charge) && Set.Has(Charge)
		&& Set.Revoke(Charge) && !Set.Has(Charge));

	// 复用已有标签模拟项目定义的能力，验证位集以外的扩展路径。
	const FGameplayTag ProjectTag = WSFTags::Skill::Category::HeroActive;
	Row.Capabilities.AddTag(ProjectTag);
	Row.bOverrideCapabilities = true;
	Set.Initialize(Row);
	TestTrue(TEXT("显式授权替换推导、保留共有能力"), Set.IsEnabled(WSFTags::Capability::Move) && Set.IsEnabled(Shield)
		&& !Set.Has(Melee) && !Set.Has(Brace));
	TestTrue(TEXT("项目标签与内置能力使用相同的来源语义"), Set.Has(ProjectTag) && Set.Grant(ProjectTag)
		&& Set.Disable(ProjectTag) && !Set.IsEnabled(ProjectTag) && Set.Revoke(ProjectTag)
		&& Set.Enable(ProjectTag) && Set.IsEnabled(ProjectTag));

	Row.bOverrideCapabilities = false;
	Row.Capabilities.Reset();
	Row.TroopCategoryTag = WSFTags::Troop::Ranged;
	Row.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
	Row.bIsMountedCavalry = true;
	Set.Disable(Ranged);
	Set.Initialize(Row);
	TestTrue(TEXT("换兵种清理旧来源，骑乘与远程不自动授予移动射击"), Set.IsEnabled(Ranged)
		&& Set.IsEnabled(Charge) && !Set.Has(Melee) && !Set.Has(MovingFire) && !Set.Has(ProjectTag));
	return true;
}

/** 同一行为可供多行复用。绑定只检查必要授权，运行中按单条规则决定是否使用兵种特有动作。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorTroopBindingTest, "WarSim.M2.Battle.Behavior.TroopBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBehaviorTroopBindingTest::RunTest(const FString& Parameters)
{
	auto* Profile = NewObject<UWSFBehaviorProfile>();
	FWSFTroopTableRow Row;
	Row.BehaviorProfile = Profile;
	TestTrue(TEXT("兵种表通过单位层抽象引用保存战斗行为"), Cast<UWSFBehaviorProfile>(Row.BehaviorProfile) == Profile);
	FString Reason;
	TestFalse(TEXT("绑定时同时预检行为资产本身"), Profile->ValidateForTroop(Row, Reason));

	Profile->SetupEscort();
	TestTrue(TEXT("旧表默认近战可使用护卫型，架枪与盾牌均可选"), Profile->ValidateForTroop(Row, Reason));
	Row.TroopCategoryTag = WSFTags::Troop::Spear;
	TestTrue(TEXT("长枪护卫可复用相同模式"), Profile->ValidateForTroop(Row, Reason));
	Row.bOverrideCapabilities = true;
	TestFalse(TEXT("显式替换后只有共有能力不能接战"), Profile->ValidateForTroop(Row, Reason));
	Row.Capabilities.AddTag(WSFTags::Capability::Melee);
	TestTrue(TEXT("显式授予近战恢复护卫资格"), Profile->ValidateForTroop(Row, Reason));
	Row.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
	TestFalse(TEXT("近战授权不能抵消远程弹道"), Profile->ValidateForTroop(Row, Reason));

	Profile->SetupRanged();
	TestFalse(TEXT("远程弹道仍需要射击授权"), Profile->ValidateForTroop(Row, Reason));
	Row.Capabilities.AddTag(WSFTags::Capability::Ranged);
	TestTrue(TEXT("远程型不强制要求移动射击"), Profile->ValidateForTroop(Row, Reason));
	Row.TrajectoryType = EWSFProjectileTrajectory::None;
	TestFalse(TEXT("显式射击授权不能替代武器弹道"), Profile->ValidateForTroop(Row, Reason));

	Profile->SetupAssault();
	TestFalse(TEXT("具备近战但不能冲锋时拒绝突击型"), Profile->ValidateForTroop(Row, Reason));
	Row.Capabilities.AddTag(WSFTags::Capability::Charge);
	TestTrue(TEXT("突击型按能力校验，不检查兵种名称"), Profile->ValidateForTroop(Row, Reason));
	Profile->RequiredCapabilities.AddTag(WSFTags::Capability::Ranged);
	TestFalse(TEXT("资产不能同时要求互斥武器"), Profile->Validate(Reason));

	Profile->RequiredCapabilities.Reset();
	Profile->Rules.Reset();
	auto& Shoot = Profile->Rules.AddDefaulted_GetRef();
	Shoot.Name = TEXT("Shot");
	Shoot.Attack = EWSFBehaviorAttack::Ranged;
	Shoot.Move = EWSFBehaviorMove::Approach;
	TestFalse(TEXT("未声明必需能力时仍不能给近战兵指定纯射击组合"), Profile->ValidateForTroop(Row, Reason));
	Row.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
	TestFalse(TEXT("只配置移动射击时不能缺失相关授权"), Profile->ValidateForTroop(Row, Reason));
	Shoot.Move = EWSFBehaviorMove::Hold;
	TestTrue(TEXT("可执行的自定义射击组合"), Profile->ValidateForTroop(Row, Reason));
	TestTrue(TEXT("重新成功后清空旧失败原因"), Reason.IsEmpty());

	// 自定义资产可同时配置互为备选的武器规则，而无需为每个兵种复制一份资产。
	auto& Strike = Profile->Rules.AddDefaulted_GetRef();
	Strike.Name = TEXT("Strike");
	Strike.Attack = EWSFBehaviorAttack::Melee;
	FWSFBehaviorContext Context;
	Context.bRanged = true;
	FWSFCapabilitySet Capabilities;
	Capabilities.Initialize(Row);
	FWSFBehaviorMemory Memory;
	TestTrue(TEXT("自定义模板在远程兵种上采用射击"), Profile->ValidateForTroop(Row, Reason)
		&& Profile->Evaluate(Context, Capabilities, Memory).Attack == EWSFBehaviorAttack::Ranged);
	Row.TrajectoryType = EWSFProjectileTrajectory::None;
	Context.bRanged = false;
	Capabilities.Initialize(Row);
	Memory = {};
	TestTrue(TEXT("同一模板在近战兵种上跳过射击"), Profile->ValidateForTroop(Row, Reason)
		&& Profile->Evaluate(Context, Capabilities, Memory).Attack == EWSFBehaviorAttack::Melee);
	return true;
}

/** 同一护卫配置用不同授权得出不同意图。只改变领袖状态时也应能切换行军和接敌行为。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorEscortTest, "WarSim.M2.Battle.Behavior.Escort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBehaviorEscortTest::RunTest(const FString& Parameters)
{
	using EMove = EWSFBehaviorMove;
	using EAttack = EWSFBehaviorAttack;
	auto* Profile = NewObject<UWSFBehaviorProfile>();
	Profile->SetupEscort();
	FString Reason;
	TestTrue(TEXT("内置护卫模板可直接使用"), Profile->Validate(Reason));
	FWSFBehaviorMemory Memory;
	FWSFBehaviorContext Context;
	FWSFCapabilitySet Capabilities;
	Capabilities.Initialize(FWSFTroopTableRow());
	const auto Decide = [&]()
	{
		Context.Frame += 3;
		return Profile->Evaluate(Context, Capabilities, Memory);
	};
	TestTrue(TEXT("未指定领袖时按军令行军"), Decide().Move == EMove::Default);
	Capabilities.Disable(WSFTags::Capability::Move);
	TestTrue(TEXT("暂禁共有移动能力后不能继续执行行军军令"), Decide().Move == EMove::Hold);
	Capabilities.Enable(WSFTags::Capability::Move);
	Context.Leader = EWSFLeaderState::Active;
	TestTrue(TEXT("有领袖时跟随动态槽位"), Decide().Move == EMove::Slot);
	Context.bLeaderSelf = true;
	TestTrue(TEXT("领袖不追逐自己的槽位"), Decide().Move == EMove::Default);
	Context.bLeaderSelf = false;
	Context.bCombat = true;
	Context.bThreat = true;
	Context.bTarget = true;
	Context.TargetDistance = 450;
	Context.ThreatDistance = 400;
	Context.AttackRange = 180;
	const auto Intercept = Decide();
	TestTrue(TEXT("没有防御授权则拦截，冷却中仍可接敌"), Intercept.bPreferThreat && Intercept.bFaceTarget
		&& Intercept.Move == EMove::Approach && Intercept.Attack == EAttack::Melee);
	Capabilities.Grant(WSFTags::Capability::Charge);
	TestTrue(TEXT("同一护卫规则可触发冲锋"), Decide().Move == EMove::Charge);
	Capabilities.Grant(WSFTags::Capability::Shield);
	TestTrue(TEXT("有盾牌时近距保护领袖"), Decide().Attack == EAttack::Shield);
	Capabilities.Grant(WSFTags::Capability::Brace);
	Context.bTargetCharging = true;
	TestTrue(TEXT("身边敌人冲锋不替代威胁领袖一方的冲锋状态"), Decide().Attack == EAttack::Shield);
	Context.bTargetCharging = false;
	Context.bThreatCharging = true;
	TestTrue(TEXT("威胁领袖的敌人冲锋时优先架枪"), Decide().Attack == EAttack::Brace);
	Context.bLeaderInMelee = true;
	TestTrue(TEXT("同伴支援不能覆盖对冲锋的架枪反制"), Decide().Attack == EAttack::Brace);
	Context.bThreatCharging = false;
	const auto Support = Decide();
	TestTrue(TEXT("领袖已被缠住时，外围队员解除防御并接敌"), Support.Move == EMove::Approach
		&& Support.Attack == EAttack::Melee && !Support.bPreferThreat);
	Context.bLeaderInMelee = false;
	Context.bThreatCharging = true;
	Context.TargetDistance = 120;
	TestTrue(TEXT("身旁已接敌时能还击，防止在原地永久防御"), Decide().Attack == EAttack::Melee);
	Context.TargetDistance = 450;
	Context.SlotDistance = 1200;
	TestTrue(TEXT("超过脱阵上限即使有威胁也要归队"), Decide().Move == EMove::Slot);
	Context.SlotDistance = 800;
	TestTrue(TEXT("触发后采用较小的归队阈值"), Decide().Move == EMove::Slot);
	Context.SlotDistance = 200;
	TestTrue(TEXT("进入安全范围才重新接敌"), Decide().Attack == EAttack::Brace);
	Context.Leader = EWSFLeaderState::Separated;
	TestTrue(TEXT("失联后尝试重新集结"), Decide().Move == EMove::Slot);
	Context.Leader = EWSFLeaderState::Fallen;
	const auto Independent = Decide();
	TestTrue(TEXT("领袖阵亡后独立接敌并解除威胁偏好"), Independent.Move == EMove::Approach && !Independent.bPreferThreat);
	return true;
}

/** 绑定时验证兵种的基础授权，战斗中还要响应临时授予和封禁。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorRangedTest, "WarSim.M2.Battle.Behavior.WeaponGating",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBehaviorRangedTest::RunTest(const FString& Parameters)
{
	using EMove = EWSFBehaviorMove;
	using EAttack = EWSFBehaviorAttack;
	auto* Profile = NewObject<UWSFBehaviorProfile>();
	Profile->SetupRanged();
	FString Reason;
	TestTrue(TEXT("远程模板可直接使用"), Profile->Validate(Reason));

	FWSFBehaviorContext Context;
	Context.bCombat = true;
	Context.bTarget = true;
	Context.bRanged = true;
	Context.AttackRange = 1600;
	Context.TargetDistance = 1300;
	FWSFTroopTableRow Row;
	Row.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
	FWSFCapabilitySet Capabilities;
	Capabilities.Initialize(Row);
	FWSFBehaviorMemory Memory;
	const auto Decide = [&]() { return Profile->Evaluate(Context, Capabilities, Memory); };
	TestTrue(TEXT("没有移动射击授权则驻足射击"), Decide().Move == EMove::Hold && Decide().Attack == EAttack::Ranged);
	Context.Leader = EWSFLeaderState::Active;
	Context.bThreat = true;
	Context.ThreatDistance = 1200;
	Context.ThreatRange = 1000;
	TestFalse(TEXT("威胁目标受逆风影响时，不借用普通目标的射程"), Decide().bPreferThreat);
	Context.ThreatDistance = 1700;
	Context.ThreatRange = 1800;
	TestTrue(TEXT("顺风射程足够时优先射击威胁目标"), Decide().bPreferThreat);
	Context.bThreat = false;
	Context.Leader = EWSFLeaderState::Unassigned;
	Capabilities.Grant(WSFTags::Capability::MovingFire);
	const auto Moving = Decide();
	TestTrue(TEXT("移动射击同时给出攻击、朝向和保持距离意图"), Moving.Attack == EAttack::Ranged
		&& Moving.Move == EMove::KeepDistance && Moving.Distance == Context.AttackRange && Moving.bFaceTarget);
	Context.TargetDistance = 220;
	Context.bRetreatBlocked = true;
	const auto Cornered = Decide();
	TestTrue(TEXT("退路受阻时原地射击"), Cornered.Move == EMove::Hold && Cornered.Attack == EAttack::Ranged);
	Context.bRetreatBlocked = false;
	TestTrue(TEXT("退路恢复且目标过近时拉开距离"), Decide().Move == EMove::Withdraw);
	Context.TargetDistance = 420;
	TestTrue(TEXT("拉开距离的迟滞区间"), Decide().Move == EMove::Withdraw);
	Context.TargetDistance = 490;
	TestTrue(TEXT("拉开距离后恢复射击"), Decide().Attack == EAttack::Ranged);
	Capabilities.Disable(WSFTags::Capability::Ranged);
	TestTrue(TEXT("暂时缴械时不保留旧射击意图"), Decide().Attack == EAttack::None);
	Capabilities.Enable(WSFTags::Capability::Ranged);

	Profile->SetupAssault();
	Memory = {};
	TestFalse(TEXT("远程兵不能绑定近战突击型"), Profile->ValidateForTroop(Row, Reason));
	Context.bRanged = false;
	Row.TrajectoryType = EWSFProjectileTrajectory::None;
	Row.bIsMountedCavalry = true;
	Capabilities.Initialize(Row);
	TestTrue(TEXT("骑兵可绑定突击型并发起冲锋"), Profile->ValidateForTroop(Row, Reason) && Decide().Move == EMove::Charge);
	Capabilities.Disable(WSFTags::Capability::Charge);
	TestTrue(TEXT("冲锋临时禁用时保持同一模板并降级为正常接敌"), Decide().Move == EMove::Approach);
	Capabilities.Enable(WSFTags::Capability::Charge);
	TestTrue(TEXT("恢复冲锋后重新选择高优先级规则"), Decide().Move == EMove::Charge);
	return true;
}

/** 进入、维持、抢占和降级按逻辑帧处理；左侧数组在同优先级下始终优先。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorDecisionTest, "WarSim.M2.Battle.Behavior.Decision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBehaviorDecisionTest::RunTest(const FString& Parameters)
{
	using ETest = EWSFBehaviorTest;
	auto* Profile = NewObject<UWSFBehaviorProfile>();
	Profile->Rules.SetNum(3);
	auto& Interrupt = Profile->Rules[0];
	Interrupt.Name = TEXT("Emergency");
	Interrupt.Enter.All = { { ETest::HealthBelow, 0.3f } };
	Interrupt.Move = EWSFBehaviorMove::Hold;
	Interrupt.Priority = 80;
	auto& Defend = Profile->Rules[1];
	Defend.Name = TEXT("Defend");
	Defend.Priority = 80;
	Defend.Enter.All = { { ETest::Combat }, { ETest::Routing, 0.0f, {}, true } };
	Defend.Enter.Any = { { ETest::LeaderFallen }, { ETest::MoraleBelow, 0.4f } };
	Defend.Attack = EWSFBehaviorAttack::Shield;
	Defend.Move = EWSFBehaviorMove::Hold;
	Defend.MinimumFrames = 10;
	auto& Fallback = Profile->Rules[2];
	Fallback.Name = TEXT("Default");

	FWSFBehaviorContext Context;
	FWSFCapabilitySet Capabilities;
	Capabilities.Initialize(FWSFTroopTableRow());
	Capabilities.Grant(WSFTags::Capability::Shield);
	FWSFBehaviorMemory Memory;
	const auto Decide = [&](int64 Frame)
	{
		Context.Frame = Frame;
		return Profile->Evaluate(Context, Capabilities, Memory).Rule;
	};
	Context.bCombat = true;
	TestEqual(TEXT("任一候选条件均不匹配"), Decide(0), Fallback.Name);
	Context.MoraleRatio = 0.35f;
	TestEqual(TEXT("士气降低满足候选条件"), Decide(1), Defend.Name);
	Context.HealthRatio = 0.2f;
	TestEqual(TEXT("持续期间同优先级不能抢占"), Decide(10), Defend.Name);
	TestEqual(TEXT("持续结束后按同优先级数组原序裁决"), Decide(11), Interrupt.Name);

	Interrupt.Priority = 100;
	Context.HealthRatio = 1.0f;
	Context.bRouting = true;
	TestEqual(TEXT("反选条件拒绝溃逃状态"), Decide(12), Fallback.Name);
	Context.bRouting = false;
	Context.MoraleRatio = 1.0f;
	Context.Leader = EWSFLeaderState::Fallen;
	TestEqual(TEXT("另一候选条件可独立触发"), Decide(13), Defend.Name);
	Context.HealthRatio = 0.1f;
	TestEqual(TEXT("更高优先级可以提前打断"), Decide(14), Interrupt.Name);
	Defend.bInterruptible = false;
	Context.HealthRatio = 1.0f;
	TestEqual(TEXT("进入不可提前打断的规则"), Decide(15), Defend.Name);
	Context.HealthRatio = 0.1f;
	TestEqual(TEXT("高优先级仍需等待强制持续"), Decide(16), Defend.Name);
	Capabilities.Disable(WSFTags::Capability::Shield);
	TestEqual(TEXT("授权丢失高于强制持续"), Decide(17), Interrupt.Name);
	return true;
}

/** 调试层只读取本次真正采用的条件。维持、抢占失败、强制持续和没有行为时都要更新轨迹。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorDecisionTraceTest, "WarSim.M2.Battle.Behavior.DecisionTrace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBehaviorDecisionTraceTest::RunTest(const FString& Parameters)
{
	using ETest = EWSFBehaviorTest;
	auto* Profile = NewObject<UWSFBehaviorProfile>();
	Profile->Rules.SetNum(2);
	auto& Defend = Profile->Rules[0];
	Defend.Name = TEXT("Defend");
	Defend.Priority = 50;
	Defend.Attack = EWSFBehaviorAttack::Shield;
	Defend.Enter.Any = { { ETest::Ready }, { ETest::Threat } };

	auto& Wait = Profile->Rules[1];
	Wait.Name = TEXT("Wait");
	Wait.Enter.All = { { ETest::Combat } };
	Wait.Enter.Any = { { ETest::LeaderFallen }, { ETest::Target }, { ETest::Threat } };
	Wait.Sustain.Any = { { ETest::Target }, { ETest::Threat } };
	Wait.MinimumFrames = 5;
	Wait.bInterruptible = false;

	FWSFBehaviorContext Context;
	Context.bCombat = true;
	Context.bTarget = true;
	Context.bThreat = true;
	FWSFBehaviorMemory Memory;
	FWSFCapabilitySet Capabilities;
	Capabilities.Initialize(FWSFTroopTableRow());
	const auto Decide = [&](int64 Frame)
	{
		Context.Frame = Frame;
		return Profile->Evaluate(Context, Capabilities, Memory).Rule;
	};

	TestTrue(TEXT("进入后只记录首个成立的候选项"), Decide(0) == Wait.Name && Memory.RuleIndex == 1
		&& !Memory.bUsedSustain && Memory.MatchedAny == 1);
	Capabilities.Grant(WSFTags::Capability::Shield);
	TestTrue(TEXT("锁定期间重新记录维持条件"), Decide(1) == Wait.Name && Memory.bUsedSustain && Memory.MatchedAny == 0);
	Context.bTarget = false;
	TestTrue(TEXT("同一规则的新维持项覆盖上一帧"), Decide(2) == Wait.Name && Memory.bUsedSustain && Memory.MatchedAny == 1);
	Capabilities.Disable(WSFTags::Capability::Shield);
	Context.bReady = true;
	TestTrue(TEXT("高优先级候选授权不足，不污染当前规则的维持项"), Decide(5) == Wait.Name
		&& Memory.bUsedSustain && Memory.MatchedAny == 1);
	Capabilities.Enable(WSFTags::Capability::Shield);
	TestTrue(TEXT("成功抢占后显示新进入条件"), Decide(6) == Defend.Name && Memory.RuleIndex == 0
		&& !Memory.bUsedSustain && Memory.MatchedAny == 0);
	Context.bReady = false;
	TestTrue(TEXT("未配维持条件时显示原进入列表"), Decide(7) == Defend.Name && !Memory.bUsedSustain && Memory.MatchedAny == 1);
	Context.bThreat = false;
	TestTrue(TEXT("没有命中时彻底清空决策记录"), Decide(8).IsNone() && Memory.RuleIndex == INDEX_NONE
		&& !Memory.bUsedSustain && Memory.MatchedAny == INDEX_NONE);
	Wait.Enter.Any.Reset();
	TestTrue(TEXT("只有必选项时无需伪造候选下标"), Decide(9) == Wait.Name && Memory.MatchedAny == INDEX_NONE);
	return true;
}

/** 项目注册表按仿真实例隔离。缺失、禁用、注销或返回非法意图均应走原有候选降级。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorExtensionTest, "WarSim.M2.Battle.Behavior.ProjectExtension",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBehaviorExtensionTest::RunTest(const FString& Parameters)
{
	const FGameplayTag ConditionId = WSFTags::State::Concealed;
	const FGameplayTag ActionId = WSFTags::State::Braced;
	const FGameplayTag Permission = WSFTags::Skill::Category::HeroActive;
	auto* Profile = NewObject<UWSFBehaviorProfile>();
	FString Reason;
	TestFalse(TEXT("空模式不通过预检"), Profile->Validate(Reason));
	Profile->Rules.SetNum(2);
	auto& Special = Profile->Rules[0];
	Special.Name = TEXT("Special");
	Special.Enter.All.Add({ EWSFBehaviorTest::Custom, 0.5f, ConditionId, true });
	Special.CustomActions.Add(ActionId);
	auto& Fallback = Profile->Rules[1];
	Fallback.Name = Special.Name;
	TestFalse(TEXT("同名规则会导致调试歧义"), Profile->Validate(Reason));
	Fallback.Name = TEXT("Fallback");
	Fallback.Distance = -1.0f;
	TestFalse(TEXT("负距离被拒绝"), Profile->Validate(Reason));
	Fallback.Distance = 0.0f;
	Special.Enter.All[0].Tag = FGameplayTag();
	TestFalse(TEXT("扩展条件必须具备有效标签"), Profile->Validate(Reason));
	Special.Enter.All[0].Tag = ConditionId;
	TestTrue(TEXT("预检无需依赖某个运行实例的注册状态"), Profile->Validate(Reason));

	FWSFBehaviorExtensions Extensions;
	FWSFBehaviorContext Context;
	Context.Extensions = &Extensions;
	Context.HealthRatio = 0.8f;
	FWSFCapabilitySet Capabilities;
	Capabilities.Initialize(FWSFTroopTableRow());
	FWSFBehaviorMemory Memory;
	const auto Decide = [&]() { return Profile->Evaluate(Context, Capabilities, Memory); };
	const auto Condition = [](const FWSFBehaviorContext& Input, const FWSFCapabilitySet&, float Value)
	{
		return Input.HealthRatio < Value;
	};
	const auto Action = [](const FWSFBehaviorContext&, const FWSFCapabilitySet&, FWSFBehaviorIntent& Out)
	{
		Out.Move = EWSFBehaviorMove::Hold;
		Out.Attack = EWSFBehaviorAttack::Brace;
		return true;
	};
	TestFalse(TEXT("扩展行为必须声明能力"), Extensions.RegisterAction(ActionId, {}, Action));
	TestTrue(TEXT("注册项目行为"), Extensions.RegisterAction(ActionId, Permission, Action));
	Capabilities.Grant(Permission);
	Capabilities.Grant(WSFTags::Capability::Brace);
	TestEqual(TEXT("未注册条件不能被反选为真"), Decide().Rule, Fallback.Name);
	TestTrue(TEXT("注册项目条件"), Extensions.RegisterCondition(ConditionId, Condition));
	TestTrue(TEXT("授权齐全时输出项目意图"), Decide().Attack == EWSFBehaviorAttack::Brace);
	Capabilities.Disable(Permission);
	TestTrue(TEXT("缺少项目授权时不能残留部分意图"), Decide().Move == EWSFBehaviorMove::Default);
	Capabilities.Enable(Permission);
	Capabilities.Disable(WSFTags::Capability::Brace);
	TestEqual(TEXT("项目行为不能绕过原生授权"), Decide().Rule, Fallback.Name);
	Capabilities.Enable(WSFTags::Capability::Brace);
	FWSFBehaviorExtensions Other;
	Context.Extensions = &Other;
	TestEqual(TEXT("另一实例不共享注册表"), Decide().Rule, Fallback.Name);
	Context.Extensions = &Extensions;
	TestTrue(TEXT("注销行为"), Extensions.RegisterAction(ActionId, {}, nullptr));
	TestEqual(TEXT("注销后回退"), Decide().Rule, Fallback.Name);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
