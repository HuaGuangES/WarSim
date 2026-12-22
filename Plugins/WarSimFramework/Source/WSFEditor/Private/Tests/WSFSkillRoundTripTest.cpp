// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimMontage.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/DataTable.h"
#include "Examples/WSFExampleBuilder.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Time/WSFFixedTickClock.h"
#include "Timeline/WSFSkillRehearsal.h"
#include "Timeline/WSFSkillTimeline.h"
#include "UObject/Linker.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

/**
 * @file WSFSkillRoundTripTest.cpp
 * @brief 使用时间轴的实际编辑事务移动副本的判定键，写盘后从独立包读回。
 *        比较试演与重建战局的首次受伤步。动画通知和蒙太奇段落单独核对。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillRoundTripTest, "WarSim.M2.Editor.SkillRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillRoundTripTest::RunTest(const FString&)
{
	using namespace WSFExamples;
	if (!TestTrue(TEXT("编辑器已就绪且无外部事务"), GEditor && !GEditor->IsTransactionActive())) { return false; }
	auto* Source = Load<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Sweep"));
	auto* Montage = Load<UAnimMontage>(TEXT("Units/Animations/AM_Hero"));
	auto* Troops = Load<UDataTable>(TEXT("Examples/Data/DT_Troops"));
	auto* Heroes = Load<UDataTable>(TEXT("Examples/Data/DT_Heroes"));
	auto* Rules = Load<UWSFBattleRuleConfig>(TEXT("Battle/DA_BattleRules"));
	if (!TestTrue(TEXT("读回原技能、动作、兵种、武将与规则"), Source && Montage && Troops && Heroes && Rules
		&& Source->HitboxTrack.Num() == 1 && Source->HitboxTrack[0].TimeSeconds == .3f
		&& Source->AnimTrack.Num() == 1 && Source->AnimTrack[0].TimeSeconds == 0.f
		&& Source->AnimTrack[0].SectionOrSlotName == TEXT("Attack"))) { return false; }
	const auto* Guard = Troops->FindRow<FWSFTroopTableRow>(TEXT("Guard"), TEXT("RoundTrip"));
	const auto* Target = Troops->FindRow<FWSFTroopTableRow>(TEXT("WoodenDummy"), TEXT("RoundTrip"));
	const auto* Commander = Heroes->FindRow<FWSFHeroTableRow>(TEXT("Commander"), TEXT("RoundTrip"));
	if (!TestTrue(TEXT("固定阵容可用"), Guard && Target && Commander)) { return false; }

	// 与独立编辑器相同的关键帧事务路径。仅临时接管撤销缓冲区，不清空已有编辑历史。
	const bool bDirtyBefore = Source->GetOutermost()->IsDirty();
	const FString Name = TEXT("WSFSkillTrial_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Trial = CreatePackage(*(TEXT("/Temp/") + Name));
	auto* Copy = DuplicateObject<UWSFSkillDataAsset>(Source, Trial, FName(*Name));
	if (!TestNotNull(TEXT("创建临时技能副本"), Copy)) { return false; }
	Copy->SetFlags(RF_Public | RF_Standalone);
	ON_SCOPE_EXIT
	{
		Copy->ClearFlags(RF_Standalone | RF_Public);
		Trial->SetDirtyFlag(false);
	};
	{
		TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
		auto* Buffer = NewObject<UTransBuffer>();
		Buffer->Initialize(4 * 1024 * 1024);
		TGuardValue<TObjectPtr<UTransactor>> Scope(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
		FWSFSkillKey Key{ EWSFSkillTrack::Hitbox, 0 };
		if (!TestTrue(TEXT("仅把判定键从 0.3 秒移至 0.5 秒"),
			WSFSkillTimeline::Edit(*Copy, Key, EWSFKeyEdit::Move, .5f) && Buffer->GetQueueLength() == 1))
		{
			return false;
		}
	}

	// 使用独立的 /Temp 包名进行对照加载，保证不会复用仍在内存里的编辑对象。
	// /Temp 挂载到工程 Saved。退出时先释放读包句柄，再清理唯一命名的测试文件。
	const FString ReloadName = TEXT("/Temp/") + Name + TEXT("_Reload");
	const FString Filename = FPackageName::LongPackageNameToFilename(ReloadName, FPackageName::GetAssetPackageExtension());
	if (!TestFalse(TEXT("不覆盖已有包"), FPaths::FileExists(Filename))) { return false; }
	ON_SCOPE_EXIT
	{
		if (FPaths::FileExists(Filename))
		{
			TestTrue(TEXT("删除临时技能文件"), IFileManager::Get().Delete(*Filename));
		}
	};
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	if (!TestTrue(TEXT("保存技能副本"), UPackage::SavePackage(Trial, Copy, *Filename, Args))) { return false; }
	UPackage* Loaded = LoadPackage(nullptr, *ReloadName, LOAD_ForDiff | LOAD_DisableCompileOnLoad);
	auto* Changed = Loaded ? FindObject<UWSFSkillDataAsset>(Loaded, *Name) : nullptr;
	ON_SCOPE_EXIT
	{
		if (Changed) { Changed->ClearFlags(RF_Standalone | RF_Public); }
		if (Loaded) { ResetLoaders(Loaded); }
	};
	if (!TestTrue(TEXT("重载为独立技能且保留原动画键"), Loaded != Trial && Changed && Changed != Copy && Changed != Source
		&& Changed->HitboxTrack.Num() == 1 && Changed->HitboxTrack[0].TimeSeconds == .5f
		&& Changed->AnimTrack.Num() == 1 && Changed->AnimTrack[0].TimeSeconds == 0.f
		&& Changed->AnimTrack[0].SectionOrSlotName == Source->AnimTrack[0].SectionOrSlotName)) { return false; }

	// 试演只核对首次受伤步。正式战局另用模板行与真实资源消耗，不复制编辑器的免耗逻辑。
	auto Run = [&](UWSFSkillDataAsset& Skill, int32 Expected)
	{
		FWSFSkillRehearsal Preview;
		if (!TestTrue(TEXT("编辑器开始试演"), Preview.Start(Skill, 600.f))) { return false; }
		const int32 RulerFrame = FWSFSkillRehearsal::FrameAt(Skill.HitboxTrack[0].TimeSeconds);
		int32 PreviewHit = INDEX_NONE;
		for (int32 Step = 0; Step <= 15; ++Step)
		{
			Preview.AdvanceTo(Step, 1);
			const auto& Units = Preview.GetBattle()->GetUnits();
			for (int32 I = 0; I < Units.NumUnits; ++I)
			{
				if (Units.FactionId[I] == Preview.GetBattle()->GetRightFactionId() && Units.Health[I] < Units.MaxHealth[I])
				{
					PreviewHit = Preview.GetFrame();
					break;
				}
			}
			if (PreviewHit != INDEX_NONE) { break; }
		}

		FWSFBattleField25D Field;
		Field.Initialize(32, 24, 100.f, FVector2f(-1600, -1200));
		FWSFBattleInitContext Context;
		Context.RandomSeed = 106;
		Context.RuleConfigOverride = Rules;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.ParticipatingSquads.Add({ FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Guard"), 3, FVector2f(-520, 0), 0.f });
		Context.ParticipatingSquads.Add({ FWSFSquadId(2), Context.RightSideFactionId, TEXT("WoodenDummy"), 1, FVector2f(300, 0), 180.f });
		auto& Instance = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Instance.HeroId = FWSFHeroId(1);
		Instance.FactionId = Context.LeftSideFactionId;
		Instance.HeroRowName = TEXT("Commander");
		FWSFHeroTableRow Row = *Commander;
		Row.InitialSkills.Reset();
		Row.InitialSkills.Emplace(&Skill);
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("新战局只装配被测技能"), Sim.InitializeBattle(Context, Field,
			{{TEXT("Guard"), *Guard}, {TEXT("WoodenDummy"), *Target}}, {{Instance.HeroRowName, Row}})
			&& Sim.GetHeroes().Num() == 1 && Sim.GetHeroes()[0].Skills.Num() == 1 && Sim.GetHeroes()[0].Skills[0] == &Skill))
		{
			return false;
		}
		Sim.SetOpponentAIDirector(nullptr);
		const auto& Units = Sim.GetUnits();
		const int32 Victim = Units.FactionId.IndexOfByKey(Context.RightSideFactionId);
		if (!TestTrue(TEXT("目标就绪并进入交战"), Units.Health.IsValidIndex(Victim) && Sim.StartCombat())) { return false; }
		int32 Frame = 0, AnimationFrame = INDEX_NONE, Count = 0, Hit = INDEX_NONE;
		FName Section;
		const auto Ticket = Sim.OnSkillAnimation.AddLambda([&](FWSFHeroId Id, const FWSFSkillAnimTrackKey& Key)
		{
			if (Id != Instance.HeroId) { return; }
			++Count;
			AnimationFrame = Frame;
			Section = Key.SectionOrSlotName;
		});
		ON_SCOPE_EXIT { Sim.OnSkillAnimation.Remove(Ticket); };
		const float Health = Units.Health[Victim];
		const float Mana = Sim.GetHeroes()[0].CurrentMana;
		if (!TestTrue(TEXT("按正式技能消耗施放"), Sim.TryCastHeroSkill(Instance.HeroId, 0, Units.Pos2D[Victim])
			&& Sim.GetHeroes()[0].CurrentMana == Mana - Source->ManaCost)) { return false; }
		for (; Frame <= 15; ++Frame)
		{
			if (Frame > 0) { Sim.StepFixedTick(FWSFFixedStepAccumulator().FixedDeltaSeconds); }
			if (Hit == INDEX_NONE && Units.Health[Victim] < Health) { Hit = Frame; }
		}
		AddInfo(FString::Printf(TEXT("时间轴复验 | %s 时间尺 %d 试演 %d 实战 %d 动作 %s 第 %d 步 通知 %d 次"),
			&Skill == Source ? TEXT("原件") : TEXT("重载副本"), RulerFrame, PreviewHit, Hit, *Section.ToString(), AnimationFrame, Count));
		TestTrue(TEXT("动画通知只派发一次且对应实际蒙太奇段落"), Count == 1 && AnimationFrame == 0
			&& Section == TEXT("Attack") && Montage->GetSectionIndex(Section) != INDEX_NONE);
		return TestTrue(TEXT("时间尺、试演和实战首次受伤帧相符"), RulerFrame == Expected && PreviewHit == Expected && Hit == Expected);
	};

	const bool bOriginal = Run(*Source, 9);
	const bool bChanged = Run(*Changed, 15);
	TestTrue(TEXT("原件判定键和包脏状态不变"), Source->HitboxTrack[0].TimeSeconds == .3f
		&& Source->GetOutermost()->IsDirty() == bDirtyBefore);
	return bOriginal && bChanged;
}

#endif
