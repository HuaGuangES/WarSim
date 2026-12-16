// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <limits>
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFUnitTags.h"
#include "UObject/Package.h"

namespace WSFUnitTests
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;

	/** 通过正式的入战入口构建双方各一队的平地战场，避免测试直接写入战斗内部状态。 */
	struct FScenario
	{
		FWSFHeroInstance Hero;
		FWSFHeroTableRow Row;
		FWSFTroopTableRow Troop;
		TArray<FWSFHeroInstance> ExtraHeroes;
		TMap<FPrimaryAssetId, TObjectPtr<UWSFSkillDataAsset>> ResolvedSkills;
		FWSFBattleSimulation Sim;

		FScenario()
		{
			Hero.HeroId = FWSFHeroId(7, 2);
			Hero.FactionId = FWSFFactionId(1, 3);
			Hero.HeroRowName = TEXT("UnitTestHero");
		}

		UWSFSkillDataAsset* AddSkill()
		{
			auto* Skill = NewObject<UWSFSkillDataAsset>(GetTransientPackage());
			Row.InitialSkills.Emplace(Skill);
			return Skill;
		}

		bool Initialize(int64 CampaignTick = 0)
		{
			FWSFBattleField25D Field;
			Field.Initialize(24, 12, 100.0f, FVector2f(-1200.0f, -600.0f));
			FWSFBattleInitContext Context;
			Context.CampaignTick = CampaignTick;
			Context.LeftSideFactionId = Hero.FactionId;
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.ParticipatingHeroes.Add(Hero);
			Context.ParticipatingHeroes.Append(ExtraHeroes);
			Context.ResolvedSkills = ResolvedSkills;
			const FName Name = TEXT("UnitTestTroop");
			Context.ParticipatingSquads.Add({ FWSFSquadId(1), Hero.FactionId, Name, 3, FVector2f(-600.0f, 0.0f), 0.0f });
			Context.ParticipatingSquads.Add({ FWSFSquadId(2), Context.RightSideFactionId, Name, 3, FVector2f(600.0f, 0.0f), 180.0f });
			if (!Sim.InitializeBattle(Context, Field, {{Name, Troop}}, {{Hero.HeroRowName, Row}}, nullptr))
			{
				return false;
			}
			Sim.SetOpponentAIDirector(nullptr);
			return true;
		}

		bool Cast(int32 Slot = 0)
		{
			return Sim.TryCastHeroSkill(Hero.HeroId, Slot, FVector2f::ZeroVector);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitHeroSaveGameTest,
	"WarSim.M1.Unit.HeroSaveGame",
	WSFUnitTests::Flags)

bool FWSFUnitHeroSaveGameTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario Scenario;
	FWSFHeroInstance& Hero = Scenario.Hero;
	Hero.Level = 7;
	Hero.Experience = 234;
	Hero.CurrentStamina = 36.0f;
	Hero.ActiveModifiers.Add(FWSFAttributeModifier::MakePercentAdd(
		WSFTags::Attr::Hero::Martial, WSFTags::Attr::Hero::Command, 0.25f, 42, 9));
	Hero.ActiveModifiers[0].Priority = 3;
	Hero.EquippedSkillIds.Emplace(FPrimaryAssetType(TEXT("Skill")), FName(TEXT("TestSkill")));

	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FNameAsStringProxyArchive Archive(Writer);
		Archive.ArIsSaveGame = true;
		FWSFHeroInstance::StaticStruct()->SerializeItem(Archive, &Hero, nullptr);
		TestFalse(TEXT("写档成功"), Archive.IsError());
	}

	FWSFHeroInstance Loaded;
	FMemoryReader Reader(Bytes);
	FNameAsStringProxyArchive Archive(Reader);
	Archive.ArIsSaveGame = true;
	FWSFHeroInstance::StaticStruct()->SerializeItem(Archive, &Loaded, nullptr);
	TestFalse(TEXT("读档成功"), Archive.IsError());
	TestTrue(TEXT("身份、阵营及世代完整"), Loaded.HeroId == Hero.HeroId && Loaded.FactionId == Hero.FactionId);
	TestEqual(TEXT("模板行名"), Loaded.HeroRowName, Hero.HeroRowName);
	TestEqual(TEXT("等级"), Loaded.Level, Hero.Level);
	TestEqual(TEXT("经验"), Loaded.Experience, Hero.Experience);
	TestEqual(TEXT("体力"), Loaded.CurrentStamina, Hero.CurrentStamina);
	TestTrue(TEXT("装备技能类型与名称"), Loaded.EquippedSkillIds == Hero.EquippedSkillIds);
	TestTrue(TEXT("修饰器的标签、运算、期限及优先级完整"),
		Loaded.ActiveModifiers.Num() == 1 && FWSFAttributeModifier::StaticStruct()->CompareScriptStruct(&Loaded.ActiveModifiers[0],
			&Hero.ActiveModifiers[0], 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitHeroModifierExpiryTest,
	"WarSim.M2.Unit.HeroModifierExpiry",
	WSFUnitTests::Flags)

bool FWSFUnitHeroModifierExpiryTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario Scenario;
	const FGameplayTag Attr = WSFTags::Attr::Hero::Command;
	Scenario.Row.BaseAttributes.SetBaseValue(Attr, 30.0f);
	auto& Hero = Scenario.Hero;
	Hero.ActiveModifiers.Add(FWSFAttributeModifier::MakeFlat(Attr, Attr, 10.0f, 0));
	TestEqual(TEXT("第零刻到期项默认失效"), Hero.EvaluateHeroAttribute(Attr, Scenario.Row), 30.0f);
	Hero.ActiveModifiers.Add(FWSFAttributeModifier::MakeFlat(Attr, Attr, 5.0f));
	Hero.ActiveModifiers.Add(FWSFAttributeModifier::MakeFlat(Attr, Attr, 8.0f, 9));
	TestEqual(TEXT("到期前一刻仍有效"), Hero.EvaluateHeroAttribute(Attr, Scenario.Row, 8), 43.0f);
	Scenario.Initialize(9);
	TestEqual(TEXT("入战时只保留永久加成"), Scenario.Sim.GetHeroes()[0].EvaluatedAttributes.GetBaseValue(Attr, 0.0f), 35.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitSkillSlotsTest,
	"WarSim.M2.Unit.SkillSlots",
	WSFUnitTests::Flags)

bool FWSFUnitSkillSlotsTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario Scenario;
	auto* Skill = Scenario.AddSkill();
	Skill->MaxUsesPerBattle = 1;
	Scenario.Row.InitialSkills.AddDefaulted();
	auto* Other = Scenario.AddSkill();
	// 路径有效但资产类型不匹配，模拟导入旧表后无法解析为技能的引用。
	Scenario.Row.InitialSkills.Emplace(FSoftObjectPath(UWSFHeroVisualAsset::StaticClass()));
	Scenario.Row.InitialSkills.Emplace(Skill);
	Scenario.Initialize();
	const auto& Runtime = Scenario.Sim.GetHeroes()[0];
	if (!TestEqual(TEXT("空槽和重复槽均占位"), Runtime.Skills.Num(), 5))
	{
		return false;
	}
	TestFalse(TEXT("空槽拒绝施放"), Scenario.Cast(1));
	TestTrue(TEXT("后续技能保留原槽"), Runtime.Skills[2] == Other && Scenario.Cast(2));
	TestFalse(TEXT("解析失败的技能保留空槽"), Scenario.Cast(3));
	TestTrue(TEXT("可从重复槽施放"), Scenario.Cast(4));
	TestEqual(TEXT("共享冷却"), Runtime.SkillCooldownRemaining[0], Skill->CooldownSeconds);
	TestEqual(TEXT("共享次数"), Runtime.SkillUsesCount[0], 1);
	TestFalse(TEXT("换槽不能再次施放"), Scenario.Cast(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitSkillTimelineTest,
	"WarSim.M2.Unit.SkillTimeline",
	WSFUnitTests::Flags)

bool FWSFUnitSkillTimelineTest::RunTest(const FString& Parameters)
{
	for (const bool bCombat : { false, true })
	{
		WSFUnitTests::FScenario Scenario;
		auto* Skill = Scenario.AddSkill();
		Skill->TotalDuration = 0.1f;
		for (const float Time : { 0.0f, 0.1f, 0.11f, 0.5f })
		{
			auto& Key = Skill->EnvironmentTrack.AddDefaulted_GetRef();
			Key.TimeSeconds = Time;
			Key.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
			Key.NewWindVector = FVector2f(0.25f + Time, 0.0f);
		}
		Scenario.Initialize();
		if (bCombat)
		{
			TestTrue(TEXT("切入战中"), Scenario.Sim.StartCombat());
		}
		TestTrue(TEXT("施放改风技能"), Scenario.Cast());
		if (bCombat)
		{
			TestEqual(TEXT("零时刻立即生效"), Scenario.Sim.GetEnvironment().WindStrength, 0.25f);
			Scenario.Sim.StepFixedTick(0.12f);
		}
		TestEqual(TEXT("恰好到期的关键帧生效，之后的帧均被丢弃"), Scenario.Sim.GetEnvironment().WindStrength, 0.35f);
	}

	// 瞬发技能仅结算零时刻，负时间和下一逻辑帧的关键帧均无效。
	WSFUnitTests::FScenario Instant;
	auto* Skill = Instant.AddSkill();
	Skill->TotalDuration = 0.0f;
	for (const float Time : { -0.0001f, 0.0f, 0.01f })
	{
		auto& Key = Skill->FeelTrack.AddDefaulted_GetRef();
		Key.TimeSeconds = Time;
		Key.ShakeIntensity = Time == 0.0f ? 0.5f : 1.0f;
	}
	Instant.Initialize();
	TestTrue(TEXT("零时长技能可施放"), Instant.Cast());
	TestEqual(TEXT("只执行零时刻反馈"), Instant.Sim.GetFeelFeedback().CameraShakeIntensity, 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitStableTrackOrderTest,
	"WarSim.M1.Unit.StableTrackOrder",
	WSFUnitTests::Flags)

bool FWSFUnitStableTrackOrderTest::RunTest(const FString& Parameters)
{
	auto* Skill = NewObject<UWSFSkillDataAsset>(GetTransientPackage());
	for (int32 I = 0; I < 32; ++I)
	{
		Skill->AnimTrack.AddDefaulted_GetRef().PlayRate = I + 1.0f;
		Skill->HitboxTrack.AddDefaulted_GetRef().ScalingCoefficient = I;
		Skill->EnvironmentTrack.AddDefaulted_GetRef().DurationTicks = I;
		Skill->FeelTrack.AddDefaulted_GetRef().CameraZoomDelta = I;
	}
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		Skill->SortTracksByTime();
		for (int32 I = 0; I < 32; ++I)
		{
			TestTrue(TEXT("四条轨道的同刻帧均保留原顺序"), Skill->AnimTrack[I].PlayRate == I + 1.0f
				&& Skill->HitboxTrack[I].ScalingCoefficient == I && Skill->EnvironmentTrack[I].DurationTicks == I
				&& Skill->FeelTrack[I].CameraZoomDelta == I);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitSkillPhaseTest,
	"WarSim.M2.Unit.SkillPhase",
	WSFUnitTests::Flags)

bool FWSFUnitSkillPhaseTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario Scenario;
	auto* Skill = Scenario.AddSkill();
	const auto HostPhase = FGameplayTag::RequestGameplayTag(TEXT("WarSim.Phase.PreBattleDeployment"));
	Skill->AllowedPhaseTags.AddTag(HostPhase);
	Scenario.Initialize();
	TestTrue(TEXT("宿主战前标签与原生阶段一致"), Skill->IsAllowedInPhase(WSFTags::Phase::PreBattle)
		&& Scenario.Sim.CanCastHeroSkill(Scenario.Hero.HeroId, 0));
	TestTrue(TEXT("切入战中"), Scenario.Sim.StartCombat());
	TestFalse(TEXT("资产拒绝战中阶段"), Skill->IsAllowedInPhase(WSFTags::Phase::CombatActive));
	TestFalse(TEXT("战中不可施放战前技能"), Scenario.Cast());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitInvalidCastCostTest,
	"WarSim.M2.Unit.InvalidCastCost",
	WSFUnitTests::Flags)

bool FWSFUnitInvalidCastCostTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario Scenario;
	auto* Skill = Scenario.AddSkill();
	Scenario.Initialize();
	const auto& Runtime = Scenario.Sim.GetHeroes()[0];
	Skill->ManaCost = -12.0f;
	TestFalse(TEXT("拒绝负法力消耗"), Scenario.Cast());
	Skill->ManaCost = 0.0f;
	Skill->RageCost = -1.0f;
	TestFalse(TEXT("拒绝负怒气消耗"), Scenario.Cast());
	Skill->RageCost = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("拒绝非有限消耗"), Scenario.Cast());
	TestEqual(TEXT("法力不变"), Runtime.CurrentMana, 100.0f);
	TestEqual(TEXT("怒气不变"), Runtime.CurrentRage, 0.0f);
	TestEqual(TEXT("不占用次数"), Runtime.SkillUsesCount[0], 0);
	TestEqual(TEXT("不进入冷却"), Runtime.SkillCooldownRemaining[0], 0.0f);
	Skill->RageCost = 0.0f;
	TestTrue(TEXT("零消耗仍可施放"), Scenario.Cast());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitTroopBoundariesTest,
	"WarSim.M2.Unit.TroopBoundaries",
	WSFUnitTests::Flags)

bool FWSFUnitTroopBoundariesTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario Scenario;
	auto& Row = Scenario.Troop;
	Row.UnitMass = 1.0f;
	Row.CollisionRadius = 1.0f;
	Row.AttackInterval = 0.1f;
	Row.NightVisionRadius = 0.0f;
	Row.FormationSlotSpacing = 10.0f;
	TArray<FString> Problems;
	Row.OnPostDataImport(nullptr, TEXT("Valid"), Problems);
	TestTrue(TEXT("合法边界导表无告警"), Problems.IsEmpty());
	Scenario.Initialize();
	const auto& Squad = Scenario.Sim.GetSquads()[0];
	const auto& Units = Scenario.Sim.GetUnits();
	const int32 First = Squad.MemberUnitIndices[0];
	TestEqual(TEXT("最小质量"), Units.BaseMass[First], 1.0f);
	TestEqual(TEXT("最小半径"), Units.Radius[First], 1.0f);
	TestEqual(TEXT("最小攻击间隔"), Units.AttackInterval[First], 0.1f);
	TestEqual(TEXT("允许关闭自身夜视"), Squad.NightVisionRadius, 0.0f);
	TestEqual(TEXT("阵型重建后保留实际槽距"), Squad.LocalSlotOffsets[1].Y - Squad.LocalSlotOffsets[0].Y, 10.0f);
	Row.UnitMass = -1.0f;
	Row.AttackInterval = 0.0f;
	Row.OnPostDataImport(nullptr, TEXT("Invalid"), Problems);
	TestTrue(TEXT("非法导表值报告并修正"), !Problems.IsEmpty() && Row.UnitMass == 1.0f && Row.AttackInterval == 0.1f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitHeroIdentityTest,
	"WarSim.M2.Unit.HeroIdentity",
	WSFUnitTests::Flags)

bool FWSFUnitHeroIdentityTest::RunTest(const FString& Parameters)
{
	AddExpectedMessagePlain(TEXT("重复武将句柄"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	for (const bool bImplicitFirst : { false, true })
	{
		WSFUnitTests::FScenario S;
		S.Hero.HeroId = bImplicitFirst ? FWSFHeroId() : FWSFHeroId(2);
		S.AddSkill();
		auto& Extra = S.ExtraHeroes.Add_GetRef(S.Hero);
		Extra.HeroId = bImplicitFirst ? FWSFHeroId(1) : FWSFHeroId();
		Extra.FactionId = FWSFFactionId(2);
		if (!TestTrue(TEXT("显式句柄和缺省句柄可混用"), S.Initialize()))
		{
			return false;
		}
		const auto& Heroes = S.Sim.GetHeroes();
		TestTrue(TEXT("两名武将句柄互异"), Heroes[0].HeroId != Heroes[1].HeroId);
		TestTrue(TEXT("按第二名武将的句柄施放"), S.Sim.TryCastHeroSkill(Heroes[1].HeroId, 0, FVector2f::ZeroVector));
		TestEqual(TEXT("第一人不扣费"), Heroes[0].CurrentMana, 100.0f);
		TestEqual(TEXT("第二人独立扣费"), Heroes[1].CurrentMana, 70.0f);

		S.Hero.HeroId = FWSFHeroId(5, 2);
		Extra.HeroId = S.Hero.HeroId;
		TestFalse(TEXT("重复显式句柄拒绝入战"), S.Initialize());
		TestEqual(TEXT("拒绝初始化不得破坏现有战局"), Heroes[1].CurrentMana, 70.0f);
		Extra.HeroId = FWSFHeroId(5, 3);
		TestTrue(TEXT("世代参与身份判断"), S.Initialize());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitHeroImportTest,
	"WarSim.M2.Unit.HeroImport",
	WSFUnitTests::Flags)

bool FWSFUnitHeroImportTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	auto& Base = S.Row.BaseAttributes;
	Base.SetBaseValue(WSFTags::Attr::Hero::Command, 88.0f);
	Base.SetBaseValue(WSFTags::Attr::Hero::Martial, 76.0f);
	Base.BaseEntries.Swap(0, 1);
	S.Initialize();
	const auto& Snapshot = S.Sim.GetHeroes()[0].EvaluatedAttributes;
	TestEqual(TEXT("逆序模板入战保留统率"), Snapshot.GetBaseValue(WSFTags::Attr::Hero::Command, -1.0f), 88.0f);
	TestEqual(TEXT("逆序模板入战保留武力"), Snapshot.GetBaseValue(WSFTags::Attr::Hero::Martial, -1.0f), 76.0f);

	auto& Duplicate = Base.BaseEntries.AddDefaulted_GetRef();
	Duplicate.AttributeTag = WSFTags::Attr::Hero::Command;
	Duplicate.BaseValue = 91.0f;
	Base.BaseEntries.AddDefaulted();
	TArray<FString> Problems;
	S.Row.OnPostDataImport(nullptr, TEXT("Hero"), Problems);
	TestEqual(TEXT("重复及无效标签各报告一次"), Problems.Num(), 2);
	TestEqual(TEXT("只保留两个有效条目"), Base.BaseEntries.Num(), 2);
	TestEqual(TEXT("最后一个有效值覆盖重复项"), Base.GetBaseValue(WSFTags::Attr::Hero::Command, -1.0f), 91.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitExplicitHeroStatsTest,
	"WarSim.M2.Unit.ExplicitHeroStats",
	WSFUnitTests::Flags)

bool FWSFUnitExplicitHeroStatsTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	S.Row.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::AttackDamage, 1.0f);
	S.Row.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::Armor, 0.0f);
	S.Row.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::MoveSpeed, 30.0f);
	S.Hero.ActiveModifiers.Add(FWSFAttributeModifier::MakeFlat(
		WSFTags::Attr::Hero::Command, WSFTags::Attr::Hero::MoveSpeed, -30.0f));
	S.Initialize();
	const auto& Units = S.Sim.GetUnits();
	const int32 Index = S.Sim.GetHeroes()[0].UnitSoAIndex;
	TestEqual(TEXT("显式攻击保留"), Units.AttackDamage[Index], 1.0f);
	TestEqual(TEXT("显式零护甲保留"), Units.Armor[Index], 0.0f);
	TestEqual(TEXT("修饰器归零的速度保留"), Units.MoveSpeed[Index], 0.0f);
	TestTrue(TEXT("未配置生命值仍有默认推导"), Units.MaxHealth[Index] > 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitHeroPhysicsTest,
	"WarSim.M2.Unit.HeroPhysics",
	WSFUnitTests::Flags)

bool FWSFUnitHeroPhysicsTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	S.Row.CollisionRadius = 1.0f;
	S.Row.HeroMass = 1.0f;
	S.Initialize();
	const auto& Units = S.Sim.GetUnits();
	const int32 Index = S.Sim.GetHeroes()[0].UnitSoAIndex;
	TestEqual(TEXT("合法最小半径"), Units.Radius[Index], 1.0f);
	TestEqual(TEXT("合法最小质量"), Units.BaseMass[Index], 1.0f);
	S.Row.HeroMass = -1.0f;
	S.Row.CollisionRadius = 0.0f;
	TArray<FString> Problems;
	S.Row.OnPostDataImport(nullptr, TEXT("BadPhysics"), Problems);
	TestTrue(TEXT("越界物理参数修正并报告"), Problems.Num() == 2 && S.Row.HeroMass == 1.0f && S.Row.CollisionRadius == 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitConcurrentTimelinesTest,
	"WarSim.M2.Unit.ConcurrentTimelines",
	WSFUnitTests::Flags)

bool FWSFUnitConcurrentTimelinesTest::RunTest(const FString& Parameters)
{
	for (const bool bInsertShortSkill : { false, true })
	{
		WSFUnitTests::FScenario S;
		S.AddSkill()->TotalDuration = 0.01f;
		for (float Wind : { 0.2f, 0.8f })
		{
			auto& Key = S.AddSkill()->EnvironmentTrack.AddDefaulted_GetRef();
			Key.TimeSeconds = 0.05f;
			Key.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
			Key.NewWindVector = FVector2f(Wind, 0.0f);
		}
		S.Initialize();
		S.Sim.StartCombat();
		if (bInsertShortSkill)
		{
			TestTrue(TEXT("先插入提前结束的技能"), S.Cast());
		}
		TestTrue(TEXT("同帧施放两个技能"), S.Cast(1) && S.Cast(2));
		S.Sim.StepFixedTick(1.0f / 30.0f);
		S.Sim.StepFixedTick(1.0f / 30.0f);
		TestEqual(TEXT("不受提前结束的时间轴影响，后施放者最后生效"), S.Sim.GetEnvironment().WindStrength, 0.8f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitUnsortedTimelineTest,
	"WarSim.M2.Unit.UnsortedTimeline",
	WSFUnitTests::Flags)

bool FWSFUnitUnsortedTimelineTest::RunTest(const FString& Parameters)
{
	for (const bool bCombat : { false, true })
	{
		WSFUnitTests::FScenario S;
		auto* Skill = S.AddSkill();
		for (float Time : { 0.08f, 0.02f })
		{
			auto& Key = Skill->EnvironmentTrack.AddDefaulted_GetRef();
			Key.TimeSeconds = Time;
			Key.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
			Key.NewWindVector = FVector2f(Time > 0.05f ? 0.8f : 0.2f, 0.0f);
		}
		S.Initialize();
		if (bCombat)
		{
			S.Sim.StartCombat();
		}
		TestTrue(TEXT("乱序资产可施放"), S.Cast());
		if (bCombat)
		{
			S.Sim.StepFixedTick(0.1f);
		}
		TestEqual(TEXT("单步跨过多个关键帧仍按时间结算"), S.Sim.GetEnvironment().WindStrength, 0.8f);
		TestEqual(TEXT("共享资产未被原地排序"), Skill->EnvironmentTrack[0].TimeSeconds, 0.08f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitInvalidTrackValuesTest,
	"WarSim.M2.Unit.InvalidTrackValues",
	WSFUnitTests::Flags)

bool FWSFUnitInvalidTrackValuesTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	auto* Skill = S.AddSkill();
	S.Initialize();
	const float Invalid = std::numeric_limits<float>::quiet_NaN();
	Skill->EnvironmentTrack.AddDefaulted_GetRef().TimeSeconds = Invalid;
	TestFalse(TEXT("环境轨时间非法"), S.Cast());
	Skill->EnvironmentTrack.Reset();
	Skill->AnimTrack.AddDefaulted_GetRef().PlayRate = Invalid;
	TestFalse(TEXT("动画轨速率非法"), S.Cast());
	Skill->AnimTrack.Reset();
	Skill->FeelTrack.AddDefaulted_GetRef().CameraZoomDelta = Invalid;
	TestFalse(TEXT("反馈轨数值非法"), S.Cast());
	Skill->FeelTrack.Reset();
	Skill->HitboxTrack.AddDefaulted_GetRef().BaseDamage = Invalid;
	TestFalse(TEXT("判定轨数值非法"), S.Cast());
	const auto& Hero = S.Sim.GetHeroes()[0];
	TestEqual(TEXT("非法关键帧不扣费"), Hero.CurrentMana, 100.0f);
	TestEqual(TEXT("不占次数"), Hero.SkillUsesCount[0], 0);
	TestEqual(TEXT("不进入冷却"), Hero.SkillCooldownRemaining[0], 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitCategoryWhitelistTest,
	"WarSim.M2.Unit.CategoryWhitelist",
	WSFUnitTests::Flags)

bool FWSFUnitCategoryWhitelistTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	auto* Skill = S.AddSkill();
	S.Initialize();
	auto* Rules = S.Sim.GetRuleConfigMutable();
	Rules->PreBattleAllowedSkillCategories.AddTag(WSFTags::Skill::Category::AdvisorStratagem);
	TestFalse(TEXT("白名单拒绝空类别"), S.Cast());
	Skill->SkillCategoryTag = WSFTags::Skill::Category::AdvisorStratagem;
	Skill->AllowedPhaseTags.AddTag(WSFTags::Phase::CombatActive);
	TestFalse(TEXT("通过类别也必须满足阶段"), S.Cast());
	Skill->AllowedPhaseTags.Reset();
	TestTrue(TEXT("显示与施放共用白名单"), S.Sim.IsSkillAllowedInPhase(*Skill, EWSFBattlePhase::PreBattleDeployment) && S.Cast());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitEquippedSkillsTest,
	"WarSim.M2.Unit.EquippedSkills",
	WSFUnitTests::Flags)

bool FWSFUnitEquippedSkillsTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	S.AddSkill();
	auto* Equipped = NewObject<UWSFSkillDataAsset>(GetTransientPackage());
	const FPrimaryAssetId Known(FPrimaryAssetType(TEXT("Skill")), TEXT("Known"));
	const FPrimaryAssetId Missing(FPrimaryAssetType(TEXT("Skill")), TEXT("Missing"));
	AddExpectedMessagePlain(TEXT("未解析，保留空槽"), ELogVerbosity::Warning);
	S.ResolvedSkills.Add(Known, Equipped);
	S.Hero.EquippedSkillIds = { Missing, FPrimaryAssetId(), Known, Known };
	S.Initialize();
	const auto& Hero = S.Sim.GetHeroes()[0];
	if (!TestEqual(TEXT("非空装备列表整体覆盖模板"), Hero.Skills.Num(), 4))
	{
		return false;
	}
	TestFalse(TEXT("解析失败不回退到模板"), S.Cast(0));
	TestFalse(TEXT("保留主动留空的技能槽"), S.Cast(1));
	TestTrue(TEXT("装备技能按指定槽生效"), Hero.Skills[2] == Equipped && S.Cast(2));
	TestFalse(TEXT("重复装备共享冷却"), S.Cast(3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitAnimationEventsTest,
	"WarSim.M2.Unit.AnimationEvents",
	WSFUnitTests::Flags)

bool FWSFUnitAnimationEventsTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	auto* Skill = S.AddSkill();
	Skill->TotalDuration = 0.1f;
	for (const float Time : { 0.1f, 0.0f, 0.1f, 0.2f })
	{
		auto& Key = Skill->AnimTrack.AddDefaulted_GetRef();
		Key.TimeSeconds = Time;
		Key.PlayRate = static_cast<float>(Skill->AnimTrack.Num());
		Key.SectionOrSlotName = TEXT("Cast");
	}
	S.Initialize();
	TArray<float> Rates;
	S.Sim.OnSkillAnimation.AddLambda([&](FWSFHeroId Id, const FWSFSkillAnimTrackKey& Key)
	{
		if (Id == S.Hero.HeroId && Key.SectionOrSlotName == TEXT("Cast"))
		{
			Rates.Add(Key.PlayRate);
		}
	});
	S.Sim.StartCombat();
	TestTrue(TEXT("施放技能"), S.Cast());
	TestTrue(TEXT("零时刻立即通知"), Rates == TArray<float>{ 2.0f });
	S.Sim.StepFixedTick(0.05f);
	S.Sim.StepFixedTick(0.05f);
	S.Sim.StepFixedTick(0.2f);
	TestTrue(TEXT("同刻动画保序且不重播越界帧"), Rates == TArray<float>{ 2.0f, 1.0f, 3.0f });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitSkillPayloadsTest,
	"WarSim.M2.Unit.SkillPayloads",
	WSFUnitTests::Flags)

bool FWSFUnitSkillPayloadsTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	auto* Skill = S.AddSkill();
	AddExpectedMessagePlain(TEXT("跳过未注册载荷"), ELogVerbosity::Warning);
	// 两种载荷仅注册其一。用表现反馈记录派发结果，不向插件引入宿主数据类型。
	Skill->CustomPayloads.Add(FInstancedStruct::Make<FWSFSkillAnimTrackKey>());
	auto& Payload = Skill->CustomPayloads.AddDefaulted_GetRef();
	Payload.InitializeAs<FWSFSkillFeelTrackKey>();
	Payload.GetMutable<FWSFSkillFeelTrackKey>().ShakeIntensity = 0.75f;
	S.Initialize();
	S.Sim.RegisterSkillPayloadHandler(FWSFSkillFeelTrackKey::StaticStruct(),
		[](FWSFBattleSimulation& Sim, FWSFHeroId Id, FVector2f Target, const FInstancedStruct& Data)
		{
			Sim.AnnounceBanner(FText::FromString(TEXT("载荷已派发")), Data.Get<FWSFSkillFeelTrackKey>().ShakeIntensity);
		});
	TestTrue(TEXT("未知载荷不阻塞已注册载荷"), S.Cast());
	TestEqual(TEXT("处理器收到原始载荷"), S.Sim.GetFeelFeedback().BannerAnnouncementRemainingSeconds, 0.75f);
	S.Sim.AnnounceBanner(FText::FromString(TEXT("等待")), 2.0f);
	TestFalse(TEXT("冷却中不能再次施放"), S.Cast());
	TestEqual(TEXT("拒绝施放不重复派发"), S.Sim.GetFeelFeedback().BannerAnnouncementRemainingSeconds, 2.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFUnitActiveSkillSnapshotTest,
	"WarSim.M2.Unit.ActiveSkillSnapshot",
	WSFUnitTests::Flags)

bool FWSFUnitActiveSkillSnapshotTest::RunTest(const FString& Parameters)
{
	WSFUnitTests::FScenario S;
	auto* Skill = S.AddSkill();
	Skill->CooldownSeconds = 0.0f;
	Skill->TotalDuration = 0.1f;
	auto& Key = Skill->EnvironmentTrack.AddDefaulted_GetRef();
	Key.TimeSeconds = 0.1f;
	Key.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
	Key.NewWindVector = FVector2f(0.8f, 0.0f);
	S.Initialize();
	S.Sim.StartCombat();
	TestTrue(TEXT("启动第一条时间轴"), S.Cast());

	// 施放后热改关键帧和总时长。已排队的末帧沿用原快照，下一次施放读取新值。
	Key.NewWindVector = FVector2f(0.2f, 0.0f);
	Skill->TotalDuration = 0.2f;
	S.Sim.StepFixedTick(0.1f);
	TestEqual(TEXT("已排队关键帧不被热改覆盖"), S.Sim.GetEnvironment().WindStrength, 0.8f);
	TestTrue(TEXT("沿用施放时的总时长"), S.Sim.GetActiveSkills().IsEmpty());
	TestTrue(TEXT("再次施放"), S.Cast());
	S.Sim.StepFixedTick(0.1f);
	TestEqual(TEXT("下一次使用新关键帧"), S.Sim.GetEnvironment().WindStrength, 0.2f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
