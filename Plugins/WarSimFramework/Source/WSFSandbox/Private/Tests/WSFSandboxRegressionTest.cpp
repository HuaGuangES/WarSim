// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Debug/WSFSandboxNavigation.h"
#include "Engine/DataTable.h"
#include "UI/WSFExperimentReservePoint.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Tags/WSFUnitTags.h"
#include "UI/SWSFBattleTacticalOverlay.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "UI/WSFSandboxPreview.h"
#include "UI/WSFBattlePlateLayout.h"
#include "WSFBattleContracts.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFSandboxRegressionTest.cpp
 * @brief 在临时游戏世界中验证沙盒回调、战报与调试层的数据来源，不依赖渲染设备。
 */

/** 每项测试独占一个世界。同一世界内可以重开多局，覆盖默认规则、共享资产和旧界面复用。 */
struct FWSFSandboxTestScene
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UWSFBattleWorldSubsystem* Sub = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	TSharedPtr<SWSFBattleTacticalOverlay> Panel;
	FWSFBattleField25D Field;
	FWSFBattleInitContext Context;
	TMap<FName, FWSFTroopTableRow> Rows;
	TMap<FName, FWSFHeroTableRow> HeroRows;

	FWSFSandboxTestScene()
	{
		Field.Initialize(120, 56, 100.0f, FVector2f(-6000.0f, -2800.0f));
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.ParticipatingSquads.Add({ FWSFSquadId(11), Context.LeftSideFactionId,
			TEXT("Left"), 1, FVector2f(-100.0f, 0.0f), 0.0f });
		Context.ParticipatingSquads.Add({ FWSFSquadId(22), Context.RightSideFactionId,
			TEXT("Right"), 1, FVector2f(100.0f, 0.0f), 180.0f });
		Rows.Add(TEXT("Left"), FWSFTroopTableRow());
		Rows.Add(TEXT("Right"), FWSFTroopTableRow());
	}

	~FWSFSandboxTestScene()
	{
		Panel.Reset();
		World->DestroyWorld(false);
	}

	/** 复用已构建的 Slate 面板，重新读取世界子系统持有的新战局。 */
	bool Reset()
	{
		if (!Sub || !Sub->StartNewBattleSession(Context, Field, Rows, HeroRows))
		{
			return false;
		}
		Sub->GetSimulation().SetOpponentAIDirector(nullptr);
		if (!Panel)
		{
			auto* HUD = World->SpawnActor<AWSFBattleSandboxHUD>();
			if (!HUD)
			{
				return false;
			}
			Panel = SNew(SWSFBattleTacticalOverlay).OwningHUD(TWeakObjectPtr<AWSFBattleSandboxHUD>(HUD));
		}
		return true;
	}

	/** 每次只推进首个交战步，便于区分追击、双方溃败与直接结算。 */
	bool Fight()
	{
		if (!Reset() || !Sub->BeginCombatPhase())
		{
			return false;
		}
		Sub->SetBattlePaused(true);
		const bool bStepped = Sub->StepPausedBattle();
		Sub->SetBattlePaused(false);
		return bStepped;
	}

	void CheckElements(FAutomationTestBase& Test)
	{
		auto& Sim = Sub->GetSimulation();
		auto& Env = Sim.GetEnvironmentSimulator();
		Panel->OnClickSandboxCenterFire();
		const auto Before = Sim.GetCellElement(60, 28);
		Test.TestTrue(TEXT("中心已经起火"), Before.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire));
		Env.Toggles.bEnableElements = false;
		Panel->OnClickSandboxWeatherPreset(2);
		const auto After = Sim.GetCellElement(60, 28);
		Test.TestTrue(TEXT("关闭元素后暴雨保留火焰与光源"), After.ElementIndex == Before.ElementIndex
			&& After.RemainingTicks == Before.RemainingTicks && After.bEmitsLight == Before.bEmitsLight);
		Panel->OnClickSandboxCenterFire();
		Test.TestTrue(TEXT("点火被拒绝时给出原因"),
			Sim.GetFeelFeedback().LastBannerAnnouncement.ToString().Contains(TEXT("需要启用元素")));
		Env.Toggles.bEnableElements = true;
		Panel->OnClickSandboxWeatherPreset(2);
		Test.TestTrue(TEXT("重新开启元素后可灭火"), Sim.GetCellElement(60, 28).ElementIndex != Before.ElementIndex);
	}

	void CheckRules(FAutomationTestBase& Test)
	{
		auto& Sim = Sub->GetSimulation();
		Sub->BeginCombatPhase();
		Sim.IssueMacroCommand(Context.LeftSideFactionId, EWSFMacroCommandType::AllOutCharge);
		const float Cooldown = Sim.GetFactionCommandCooldown(Context.LeftSideFactionId);
		Panel->OnClickAdjustBraceResistance(0.25f);
		Test.TestEqual(TEXT("调参即时生效"), Sim.GetRuleConfig()->GlobalBracingMassScale, 1.25f);
		Test.TestTrue(TEXT("不联动军令和士气"), Sim.GetFactionMacroCommand(Context.LeftSideFactionId)
			== EWSFMacroCommandType::AllOutCharge && Sim.GetRuleConfig()->RoutingMoraleThreshold == 15.0f);
		Test.TestEqual(TEXT("保留军令冷却"), Sim.GetFactionCommandCooldown(Context.LeftSideFactionId), Cooldown);
		Test.TestTrue(TEXT("默认规则重开复位"), Reset() && Sim.GetRuleConfig()->GlobalBracingMassScale == 1.0f);
		auto* Template = NewObject<UWSFBattleRuleConfig>();
		Template->GlobalBracingMassScale = 1.5f;
		Context.RuleConfigOverride = Template;
		Test.TestTrue(TEXT("传入规则资产"), Reset() && Sim.GetRuleConfig() != Template);
		Panel->OnClickAdjustBraceResistance(0.25f);
		Test.TestEqual(TEXT("本局使用模板初值"), Sim.GetRuleConfig()->GlobalBracingMassScale, 1.75f);
		Test.TestEqual(TEXT("调参不回写共享规则"), Template->GlobalBracingMassScale, 1.5f);
		Test.TestTrue(TEXT("重开重新应用模板"), Reset() && Sim.GetRuleConfig()->GlobalBracingMassScale == 1.5f);
	}

	void CheckOutcome(FAutomationTestBase& Test)
	{
		auto& Sim = Sub->GetSimulation();
		Rows.FindChecked(TEXT("Right")).BaseMorale = 1.0f;
		Context.RuleConfigOverride = NewObject<UWSFBattleRuleConfig>();
		Context.RuleConfigOverride->PursuitPhaseDurationSeconds = 0.0f;
		if (!Test.TestTrue(TEXT("单方溃败后直接结算"), Fight() && Sim.GetPhase() == EWSFBattlePhase::Settlement))
		{
			return;
		}
		Test.TestTrue(TEXT("按军团显示人数、士气和溃败节点"), Panel->LeftReport.ToString().Contains(TEXT("#11 "))
			&& Panel->RightReport.ToString().Contains(TEXT("#22 ")) && Panel->RightReport.ToString().Contains(TEXT("俘1  士气"))
			&& Panel->EventReport.ToString().Contains(TEXT("首团溃退")));
		Test.TestTrue(TEXT("被俘单列"), Panel->GetSettlementDetailsText().ToString().Contains(TEXT("被俘 1 人")));
		Test.TestEqual(TEXT("战报与顶部人数一致"), Panel->GetRightTroopCountText().ToString(), FString(TEXT("0 敌军")));
		Test.TestEqual(TEXT("结算兵力条剔除俘虏"), Panel->GetLeftTroopBalanceRatio().GetValue(), 1.0f);
		Panel->OnClickSandboxBreachDamFlood();
		Test.TestEqual(TEXT("结算后不能决堤"), Sim.GetEnvironmentSimulator().GetWaterDepth(Field, 60, 2), 0.0f);
		Rows.FindChecked(TEXT("Left")).BaseMorale = 1.0f;
		Test.TestTrue(TEXT("双方溃败与超时区分"), Fight()
			&& Panel->GetSettlementHeadlineText().ToString().Contains(TEXT("两败俱伤")));
		Rows.FindChecked(TEXT("Right")).BaseMorale = 100.0f;
		Context.RuleConfigOverride->PursuitPhaseDurationSeconds = 10.0f;
		Test.TestTrue(TEXT("败方显示撤离"), Fight() && Panel->GetPhaseTitleText().ToString().Contains(TEXT("败退")));
		Test.TestTrue(TEXT("重开追击时不残留上局战报"), Panel->LeftReport.IsEmpty() && Panel->RightReport.IsEmpty()
			&& Panel->EventReport.IsEmpty() && Panel->Milestones.Contains(TEXT("开始追击")));
		Test.TestTrue(TEXT("追击阶段不显示常规军令"), Panel->GetCombatDeckVisibility() == EVisibility::Collapsed);
		Rows.FindChecked(TEXT("Left")).BaseMorale = 100.0f;
		Rows.FindChecked(TEXT("Right")).BaseMorale = 1.0f;
		Test.TestTrue(TEXT("胜方显示追击"), Fight() && Panel->GetPhaseTitleText().ToString().Contains(TEXT("乘胜追击")));
	}

	void CheckHydrology(FAutomationTestBase& Test)
	{
		auto& Sim = Sub->GetSimulation();
		auto& Env = Sim.GetEnvironmentSimulator();
		Env.SetWaterDepth(Field, 0, 0, 5.0f);
		Env.SetWaterDepth(Field, 1, 0, 40.0f);
		Env.SetWaterDepth(Field, 2, 0, 300.0f);
		Env.HydrologyConfig.MaxFreezableDepth = 80.0f;
		Env.SetWaterDepth(Field, 3, 0, 80.0f);
		Env.Toggles.bEnableHydrology = false;
		Panel->OnClickSandboxWeatherPreset(3);
		Test.TestFalse(TEXT("关闭水文不结冰"), Sim.GetCellElement(1, 0).bFrozenSurface != 0);
		Env.Toggles.bEnableHydrology = true;
		Panel->OnClickSandboxWeatherPreset(3);
		Test.TestTrue(TEXT("只冻结有效水深"), !Sim.GetCellElement(0, 0).bFrozenSurface
			&& Sim.GetCellElement(1, 0).bFrozenSurface && !Sim.GetCellElement(2, 0).bFrozenSurface
			&& !Sim.GetCellElement(3, 0).bFrozenSurface && Sim.IsCellBlockedForGround(2, 0));
		Sim.GetCellElementMutable(10, 10).bWaterDamBarrier = 1;
		Sim.GetCellElementMutable(50, 10).bWaterDamBarrier = 1;
		Panel->OnClickSandboxBreachDamFlood();
		Test.TestTrue(TEXT("两段坝独立涌水"), Env.GetWaterDepth(Field, 10, 10) == 210.0f
			&& Env.GetWaterDepth(Field, 30, 10) == 0.0f && Env.GetWaterDepth(Field, 50, 10) == 210.0f);
	}

	void CheckNavigation(FAutomationTestBase& Test)
	{
		using WSFSandboxNavigation::ECellState;
		Rows.FindChecked(TEXT("Left")).MovementTypeTag = WSFTags::MoveType::Infantry;
		auto* Restricted = NewObject<UWSFTerrainProfile>();
		Restricted->TraversalCostByMoveType.Add(WSFTags::MoveType::Infantry, -1.0f);
		Context.TerrainPalette.Add(NewObject<UWSFTerrainProfile>());
		Context.TerrainPalette.Add(Restricted);
		Field.GetCellMutable(20, 20).TerrainPaletteIndex = 1;
		Field.GetCellMutable(21, 20).BaseHeight = 100.0f;
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			Field.GetCellMutable(12, Y).TerrainPaletteIndex = 1;
		}
		if (!Test.TestTrue(TEXT("生成通行组流场"), Fight()))
		{
			return;
		}
		const auto& Sim = Sub->GetSimulation();
		const auto& Flow = Sim.GetSquadFlowField(FWSFSquadId(11));
		FWSFNavTerrainCostProfile Costs;
		const auto Body = Sim.GetSquadMovementBody(FWSFSquadId(11), Costs);
		Test.TestTrue(TEXT("禁行坡不能显示绿色"), WSFSandboxNavigation::Classify(Sim, Body, Flow, 20, 20) == ECellState::Blocked);
		Test.TestTrue(TEXT("隔离地块仍能站立"), WSFSandboxNavigation::Classify(Sim, Body, Flow, 8, 20) == ECellState::Unreachable);
		Test.TestTrue(TEXT("相邻格有通路"), WSFSandboxNavigation::Classify(Sim, Body, Flow, 19, 20) == ECellState::Reachable);
	}

	void CheckRange(FAutomationTestBase& Test)
	{
		auto& Row = Rows.FindChecked(TEXT("Left"));
		Row.AttackRange = 1000.0f;
		Row.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
		Context.Environment.WindStrength = 1.0f;
		Context.Environment.WindDirection = FVector2f(1.0f, 0.0f);
		for (auto& Cell : Field.Cells)
		{
			Cell.BaseHeight = 400.0f;
		}
		const auto& Sim = Sub->GetSimulation();
		Test.TestTrue(TEXT("同高平台无加成"), Reset() && Sim.GetAttackRangeAgainst(0, 1) == 1000.0f);
		const FIntPoint Target = Field.WorldToCell(Sim.GetUnits().Pos2D[1]);
		Field.GetCellMutable(Target).BaseHeight = 200.0f;
		Test.TestTrue(TEXT("平射只吃相对高差"), Reset() && FMath::IsNearlyEqual(Sim.GetAttackRangeAgainst(0, 1), 1150.0f, 0.01f));
		Row.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Test.TestTrue(TEXT("抛射叠加顺风投影"), Reset() && FMath::IsNearlyEqual(Sim.GetAttackRangeAgainst(0, 1), 1322.5f, 0.01f));
		Context.Environment.WindDirection.X = -1.0f;
		Test.TestTrue(TEXT("逆风无额外加成"), Reset() && FMath::IsNearlyEqual(Sim.GetAttackRangeAgainst(0, 1), 1150.0f, 0.01f));
		Row.TrajectoryType = EWSFProjectileTrajectory::None;
		Row.AttackRange = 120.0f;
		Test.TestTrue(TEXT("近战只显示基础范围"), Reset() && Sim.GetAttackRangeAgainst(0, 1) == 120.0f);
	}

	void CheckVisibility(FAutomationTestBase& Test)
	{
		Context.ParticipatingSquads[0].DeployOffset2D.X = -3800.0f;
		Context.ParticipatingSquads[1].DeployOffset2D.X = 3800.0f;
		auto& Enemy = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Enemy.HeroId = FWSFHeroId(1);
		Enemy.FactionId = Context.RightSideFactionId;
		Enemy.HeroRowName = TEXT("ObserverTarget");
		const auto& Sim = Sub->GetSimulation();
		if (!Test.TestTrue(TEXT("晴天显示敌方名牌"), Reset() && Sim.GetHeroes().Num() == 1
			&& WSFSandboxPreview::CanShowHeroPlate(Sim, Sim.GetHeroes()[0])))
		{
			return;
		}
		Context.Environment.GlobalVisionMultiplier = 0.25f;
		Test.TestTrue(TEXT("白昼能见度受限时隐藏远处敌将"), Reset() && Sim.IsDayVisionLimited()
			&& !WSFSandboxPreview::CanShowHeroPlate(Sim, Sim.GetHeroes()[0]));
	}

	void CheckPreview(FAutomationTestBase& Test)
	{
		auto* Skill = NewObject<UWSFSkillDataAsset>();
		Skill->CastRange = 40.0f;
		Skill->HitboxTrack.AddDefaulted_GetRef().TimeSeconds = -1.0f;
		auto& Key = Skill->HitboxTrack.AddDefaulted_GetRef();
		Key.LocalOffset2D = FVector2f(10.0f, 20.0f);
		Key.BoxExtentsOrRadiusAngle.X = 35.0f;
		WSFSandboxPreview::FReticle Result;
		Test.TestTrue(TEXT("短射程先裁剪再旋转偏移"), WSFSandboxPreview::BuildReticle(
			*Skill, FVector2f::ZeroVector, 0.0f, FVector2f(0.0f, 500.0f), 100.0f, Result)
			&& Result.Center.Equals(FVector2f(-20.0f, 50.0f), 0.01f) && Result.Extents.X == 35.0f);
		Skill->CastRange = 0.0f;
		Test.TestTrue(TEXT("自身技能沿朝向偏移"), WSFSandboxPreview::BuildReticle(
			*Skill, FVector2f::ZeroVector, 0.0f, FVector2f(0.0f, 500.0f), 100.0f, Result)
			&& Result.Center.Equals(FVector2f(10.0f, 20.0f), 0.01f));

		// 人数与临时兵种只属于测试剧本。用新行名、右侧自定义起点验证不依赖宿主兵种或默认阵营。
		auto* Preset = NewObject<UWSFBattleScenarioAsset>();
		Preset->TroopTable = NewObject<UDataTable>(Preset);
		Preset->TroopTable->RowStruct = FWSFTroopTableRow::StaticStruct();
		const FName First(TEXT("RenamedReserve"));
		const FName Second(TEXT("AnotherReserve"));
		FWSFTroopTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("校验增援"));
		Row.FormationSlotSpacing = 120.0f;
		Preset->TroopTable->AddRow(First, Row);
		Row.FormationSlotSpacing = 110.0f;
		Preset->TroopTable->AddRow(Second, Row);
		auto* Point = World->SpawnActor<AWSFExperimentReservePoint>();
		if (!Test.TestNotNull(TEXT("放置增援起点"), Point)) { return; }
		Point->TroopRow = First;
		Point->Count = 32;
		Point->bRightSide = true;
		Point->SetActorLocationAndRotation(FVector(4500, -1400, 0), FRotator(0, 180, 0));
		const auto Session = Sub->GetSessionRevision();
		const auto Right = Point->Describe(Sub->GetSimulation());
		Test.TestFalse(TEXT("未允许简化表现时拒绝缺失资产"), Panel->DeployReserve(Right, Session, *Preset, nullptr));
		Preset->bAllowFallbackVisuals = true;
		if (!Test.TestTrue(TEXT("右侧增援成功"), Panel->DeployReserve(Right, Session, *Preset, nullptr))) { return; }
		const auto& Squad = Sub->GetSimulation().GetSquads().Last();
		Test.TestTrue(TEXT("按剧本行、起点、阵营与人数入场"), Squad.TroopRowName == First
			&& Squad.FactionId == Context.RightSideFactionId && Squad.InitialCount == 32
			&& Squad.AnchorPos2D.Equals(FVector2f(4500, -1400), 0.01f) && Squad.BaseSlotSpacing == 120.0f
			&& Squad.DisplayName.EqualTo(Row.DisplayName));
		Point->TroopRow = Second;
		Point->Count = 56;
		Point->bRightSide = false;
		Point->SetActorLocationAndRotation(FVector(-4500, 1400, 0), FRotator::ZeroRotator);
		const auto Left = Point->Describe(Sub->GetSimulation());
		Test.TestTrue(TEXT("左侧增援成功"), Panel->DeployReserve(Left, Session, *Preset, nullptr));
		Test.TestEqual(TEXT("两类增援各入场一次"), Sub->GetSimulation().GetUnits().NumUnits, 90);
		Test.TestFalse(TEXT("重复占位拒绝增援"), Panel->DeployReserve(Left, Session, *Preset, nullptr));
		Test.TestEqual(TEXT("重复占位不生成半支军团"), Sub->GetSimulation().GetUnits().NumUnits, 90);
		Test.TestTrue(TEXT("重开后旧按钮不能操作新战局"), Reset() && !Panel->DeployReserve(Left, Session, *Preset, nullptr)
			&& Sub->GetSimulation().GetUnits().NumUnits == 2);
	}

	/** 为瞄准与文本热改提供同一份真实技能资产，重开时保持句柄、槽位和资产地址不变。 */
	UWSFSkillDataAsset* AddSkill()
	{
		auto& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.HeroId = FWSFHeroId(9);
		Hero.FactionId = Context.LeftSideFactionId;
		Hero.HeroRowName = TEXT("TestHero");
		auto* Skill = NewObject<UWSFSkillDataAsset>();
		Skill->DisplayName = FText::FromString(TEXT("初始名称"));
		Skill->ManaCost = 0.0f;
		HeroRows.FindOrAdd(Hero.HeroRowName).InitialSkills.Emplace(Skill);
		return Skill;
	}

	void CheckAimLifecycle(FAutomationTestBase& Test)
	{
		auto* Skill = AddSkill();
		Rows.FindChecked(TEXT("Right")).BaseMorale = 1.0f;
		if (!Test.TestTrue(TEXT("准备追击场景"), Reset() && Sub->BeginCombatPhase()))
		{
			return;
		}

		auto* PC = World->SpawnActor<AWSFBattlePlayerController>();
		if (!Test.TestNotNull(TEXT("创建战场控制器"), PC))
		{
			return;
		}
		// 临时世界没有本地玩家，显式创建输入对象以执行真实控制器的逐帧逻辑。
		PC->PlayerInput = NewObject<UPlayerInput>(PC);
		Sub->SetBattleTimeScale(4.0f);
		const FWSFHeroId Id(9);
		Test.TestTrue(TEXT("开战后可以瞄准"), PC->ArmSkillAiming(Id, 0));
		Sub->Tick(0.35f);
		Test.TestTrue(TEXT("进入追击时立即退出瞄准"), Sub->GetSimulation().GetPhase() == EWSFBattlePhase::Pursuit
			&& !PC->IsSkillAiming() && !Sub->IsTacticalAimingSlowMo());
		Test.TestEqual(TEXT("阶段切换恢复四倍速"), Sub->GetEffectiveBattleTimeScale(), 4.0f);

		Rows.FindChecked(TEXT("Right")).BaseMorale = 100.0f;
		if (!Test.TestTrue(TEXT("重开并重新瞄准"), Reset() && Sub->BeginCombatPhase() && PC->ArmSkillAiming(Id, 0)))
		{
			return;
		}
		Skill->ManaCost = 10000.0f;
		PC->PlayerTick(1.0f / 60.0f);
		Test.TestTrue(TEXT("资源不足时逐帧撤销瞄准"), !PC->IsSkillAiming() && !Sub->IsSlowMoActive());
	}

	void CheckElevation(FAutomationTestBase& Test)
	{
		Context.ParticipatingSquads[0].DeployOffset2D.X = -600.0f;
		Context.ParticipatingSquads[1].DeployOffset2D.X = 600.0f;
		auto& Row = Rows.FindChecked(TEXT("Left"));
		Row.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Row.AttackRange = 1000.0f;
		for (const float Offset : { 0.0f, 400.0f })
		{
			for (int32 Y = 0; Y < Field.GridHeight; ++Y)
			{
				for (int32 X = 0; X < Field.GridWidth; ++X)
				{
					Field.GetCellMutable(X, Y).BaseHeight = X < Field.GridWidth / 2 ? Offset : Offset - 400.0f;
				}
			}
			if (!Test.TestTrue(TEXT("重建高差相同的测试地图"), Reset()))
			{
				return;
			}
			auto& Sim = Sub->GetSimulation();
			Sim.IssueMacroCommand(Context.LeftSideFactionId, EWSFMacroCommandType::HoldAndBrace);
			Sim.IssueMacroCommand(Context.RightSideFactionId, EWSFMacroCommandType::HoldAndBrace);
			Sub->BeginCombatPhase();
			Test.TestEqual(TEXT("两图的查询射程均为 1300 厘米"), Sim.GetAttackRangeAgainst(0, 1), 1300.0f);
			// 等待初始随机冷却结束，再额外推进一步验证冷却期间的目标保留。
			for (int32 Step = 0; Step < 24 && Sim.GetUnits().LastTargetUnitIndex[0] == INDEX_NONE; ++Step)
			{
				Sub->Tick(1.0f / 30.0f);
			}
			Test.TestEqual(TEXT("候选筛选不受绝对海拔影响"), Sim.GetUnits().LastTargetUnitIndex[0], 1);
			Sub->Tick(1.0f / 30.0f);
			Test.TestEqual(TEXT("冷却期仍保留目标"), Sim.GetUnits().LastTargetUnitIndex[0], 1);
		}
	}

	void CheckPendingFlow(FAutomationTestBase& Test)
	{
		using WSFSandboxNavigation::ECellState;
		Context.ParticipatingSquads[0].DeployOffset2D.X = -2000.0f;
		Context.ParticipatingSquads[1].DeployOffset2D.X = 2000.0f;
		if (!Test.TestTrue(TEXT("创建可绕行水道"), Reset()))
		{
			return;
		}
		auto& Sim = Sub->GetSimulation();
		for (int32 Y = 10; Y < Field.GridHeight; ++Y)
		{
			Sim.GetEnvironmentSimulator().SetWaterDepth(Field, 55, Y, 300.0f);
		}
		const auto StateAt = [&Sim](int32 X, int32 Y)
		{
			const FWSFSquadId Id(11);
			FWSFNavTerrainCostProfile Costs;
			const auto Body = Sim.GetSquadMovementBody(Id, Costs);
			return WSFSandboxNavigation::Classify(Sim, Body, Sim.GetSquadFlowField(Id), X, Y);
		};
		Sub->BeginCombatPhase();
		Sub->Tick(1.0f / 30.0f);
		Test.TestTrue(TEXT("决堤前可以绕行"), StateAt(44, 24) == ECellState::Reachable);
		Sub->SetBattlePaused(true);
		Panel->OnClickSandboxBreachDamFlood();
		Sub->Tick(1.0f);
		Test.TestTrue(TEXT("暂停期屏蔽旧路径"), StateAt(44, 24) == ECellState::Unknown);
		Test.TestTrue(TEXT("暂停时仍可判断实际禁行格"), StateAt(55, 2) == ECellState::Blocked);
		Sub->SetBattlePaused(false);
		Sub->Tick(1.0f / 30.0f);
		Test.TestTrue(TEXT("重建后确认不可达"), StateAt(44, 24) == ECellState::Unreachable);
	}

	void CheckSlowMotion(FAutomationTestBase& Test)
	{
		Panel->OnClickTimeScale(4.0f);
		Panel->OnClickBulletTimeToggle();
		Test.TestEqual(TEXT("临时减速使用本局规则"), Sub->GetEffectiveBattleTimeScale(), Sub->GetAimingBulletTimeScale());
		Sub->SetTacticalAimingSlowMo(true);
		Sub->SetTacticalAimingSlowMo(false);
		Test.TestTrue(TEXT("退出瞄准保留手动减速"), Sub->IsSlowMoActive() && !Sub->IsTacticalAimingSlowMo());
		Panel->OnClickBulletTimeToggle();
		Test.TestEqual(TEXT("退出手动减速恢复四倍速"), Sub->GetEffectiveBattleTimeScale(), 4.0f);
		Sub->SetBattlePaused(true);
		Panel->OnClickBulletTimeToggle();
		Test.TestTrue(TEXT("切换减速不解除暂停"), Sub->IsBattlePaused() && Sub->IsSlowMoActive());
		Panel->OnClickTimeScale(2.0f);
		Test.TestTrue(TEXT("显式变速清除临时减速"), !Sub->IsSlowMoActive() && Sub->GetEffectiveBattleTimeScale() == 2.0f);
		Panel->OnClickBulletTimeToggle();
		Test.TestTrue(TEXT("重开不继承减速"), Reset() && !Sub->IsSlowMoActive() && Sub->GetEffectiveBattleTimeScale() == 1.0f);
	}

	/** 读取实际按钮的文本属性，防止只验证数据源而遗漏 Slate 捕获的旧值。 */
	static FString FirstSkillLabel(const TSharedPtr<SHorizontalBox>& Container)
	{
		if (!Container)
		{
			return FString();
		}
		TSharedRef<SWidget> Widget = Container.ToSharedRef();
		while (Widget->GetType() != FName(TEXT("STextBlock")))
		{
			FChildren* Children = Widget->GetChildren();
			if (!Children || Children->Num() == 0)
			{
				return FString();
			}
			Widget = Children->GetChildAt(0);
		}
		return StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
	}

	void CheckSkillLabels(FAutomationTestBase& Test)
	{
		auto* Skill = AddSkill();
		if (!Test.TestTrue(TEXT("重新加载含技能的战局"), Reset()))
		{
			return;
		}
		Panel->RefreshDynamicSkillButtonsIfNeeded();
		// 两区共用按钮构建逻辑。以同一技能核对阶段参数，避免战中按钮误读战前的显示规则。
		Test.TestTrue(TEXT("战前按钮显示军师技与初始名称"),
			FirstSkillLabel(Panel->PreBattleSkillsContainer).Contains(TEXT("军师技·初始名称")));
		Skill->DisplayName = FText::FromString(TEXT("战前新名称"));
		Panel->RefreshDynamicSkillButtonsIfNeeded();
		Test.TestTrue(TEXT("原地修改战前技能名称"), FirstSkillLabel(Panel->PreBattleSkillsContainer).Contains(TEXT("战前新名称")));
		if (!Test.TestTrue(TEXT("进入交战阶段"), Sub->BeginCombatPhase()))
		{
			return;
		}
		Panel->RefreshDynamicSkillButtonsIfNeeded();
		Skill->DisplayName = FText::FromString(TEXT("战中新名称"));
		Panel->RefreshDynamicSkillButtonsIfNeeded();
		Test.TestTrue(TEXT("原地修改战中技能名称后仍显示就绪样式"),
			FirstSkillLabel(Panel->CombatSkillsContainer).Contains(TEXT("·【战中新名称】")));

		HeroRows.FindChecked(TEXT("TestHero")).InitialSkills.Reset();
		if (!Test.TestTrue(TEXT("复用面板重开无技能战局"), Reset()))
		{
			return;
		}
		Panel->RefreshDynamicSkillButtonsIfNeeded();
		// 旧委托读不到已移除的技能时也会返回空文本，因此必须核对实际子控件数量。
		const TSharedPtr<SWidget> PreBattleRow = Panel->PreBattleSkillsContainer;
		const TSharedPtr<SWidget> CombatRow = Panel->CombatSkillsContainer;
		Test.TestTrue(TEXT("重开后两个技能区均已清空"),
			PreBattleRow && CombatRow && PreBattleRow->GetChildren()->Num() == 0 && CombatRow->GetChildren()->Num() == 0);
	}

	void CheckVisionBanner(FAutomationTestBase& Test)
	{
		const auto& Sim = Sub->GetSimulation();
		const auto HasText = [&Sim](const TCHAR* Label)
		{
			return Sim.GetFeelFeedback().LastBannerAnnouncement.ToString().Contains(Label);
		};
		Panel->OnClickSandboxWeatherPreset(2);
		Panel->OnClickSandboxTimeOfDay(WSFTimeOfDayNormalized::Noon);
		Test.TestTrue(TEXT("雨天切换白昼仍提示视野受限"), Sim.IsDayVisionLimited() && HasText(TEXT("视野受限")));
		Panel->OnClickSandboxTimeOfDay(WSFTimeOfDayNormalized::Midnight);
		Test.TestTrue(TEXT("夜战提示光照规则"), HasText(TEXT("火光即视野")));
		Panel->OnClickSandboxWeatherPreset(0);
		Panel->OnClickSandboxTimeOfDay(WSFTimeOfDayNormalized::Noon);
		Test.TestTrue(TEXT("晴朗白昼恢复视野"), !Sim.IsDayVisionLimited() && HasText(TEXT("视野全开")));
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxElementsTest,
	"WarSim.M2.Sandbox.Elements", FWSFSandboxTestScene::Flags)

bool FWSFSandboxElementsTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckElements(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxRulesTest,
	"WarSim.M2.Sandbox.Rules", FWSFSandboxTestScene::Flags)

bool FWSFSandboxRulesTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckRules(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxPlatesTest,
	"WarSim.M2.Sandbox.Plates", FWSFSandboxTestScene::Flags)

bool FWSFSandboxPlatesTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattlePlates;
	FColumn Left, Right;
	for (int32 I = 0; I < 9; ++I)
	{
		Left.Add(FPlate{ FVector2D(620, 570), I, I == 8, I == 7 });
		Right.Add(FPlate{ FVector2D(622, 571), I, I == 8, false });
	}
	TestTrue(TEXT("两军军团与主将重叠时分列"), Arrange(Left, Right, 1280, 684, true));
	TestEqual(TEXT("常规视口展示全部名牌"), Left.Num() + Right.Num(), 18);
	TArray<FBox2D> Boxes;
	for (const auto* Column : { &Left, &Right })
	{
		for (const auto& Plate : *Column)
		{
			const FBox2D Box(Plate.Corner, Plate.Corner + FVector2D(Plate.Width(), Plate.Height()));
			TestTrue(TEXT("留出顶部、底部与抽屉空间"), Box.Min.X >= 0 && Box.Min.Y >= 46
				&& Box.Max.X <= 976 && Box.Max.Y <= 598);
			TestFalse(TEXT("名牌互不覆盖"), Boxes.ContainsByPredicate([&](const FBox2D& Other)
			{
				return Box.Intersect(Other);
			}));
			Boxes.Add(Box);
		}
	}
	Arrange(Left, Right, 960, 390, false);
	TestTrue(TEXT("空间不足保留主将和选中军团"), Left.Num() < 9
		&& Left.ContainsByPredicate([](const FPlate& Plate) { return Plate.bHero; })
		&& Left.ContainsByPredicate([](const FPlate& Plate) { return Plate.bSelected; }));
	Left.Reset();
	Right.Reset();
	Left.Add(FPlate{ FVector2D(250, 246), 0, false, true });
	TestTrue(TEXT("单个名牌仍紧贴军团"), !Arrange(Left, Right, 1280, 684, true)
		&& Left.Num() == 1 && Left[0].Corner.Equals(FVector2D(193, 229)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxOutcomeTest,
	"WarSim.M2.Sandbox.Outcome", FWSFSandboxTestScene::Flags)

bool FWSFSandboxOutcomeTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckOutcome(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxHydrologyTest,
	"WarSim.M2.Sandbox.Hydrology", FWSFSandboxTestScene::Flags)

bool FWSFSandboxHydrologyTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckHydrology(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxNavigationTest,
	"WarSim.M2.Sandbox.Navigation", FWSFSandboxTestScene::Flags)

bool FWSFSandboxNavigationTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckNavigation(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxRangeTest,
	"WarSim.M2.Sandbox.Range", FWSFSandboxTestScene::Flags)

bool FWSFSandboxRangeTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckRange(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxPreviewTest,
	"WarSim.M2.Sandbox.Preview", FWSFSandboxTestScene::Flags)

bool FWSFSandboxPreviewTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckPreview(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxVisibilityTest,
	"WarSim.M2.Sandbox.Visibility", FWSFSandboxTestScene::Flags)

bool FWSFSandboxVisibilityTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckVisibility(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxAimLifecycleTest,
	"WarSim.M2.Sandbox.AimLifecycle", FWSFSandboxTestScene::Flags)

bool FWSFSandboxAimLifecycleTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckAimLifecycle(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxElevationTest,
	"WarSim.M2.Sandbox.Elevation", FWSFSandboxTestScene::Flags)

bool FWSFSandboxElevationTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckElevation(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxPendingFlowTest,
	"WarSim.M2.Sandbox.PendingFlow", FWSFSandboxTestScene::Flags)

bool FWSFSandboxPendingFlowTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckPendingFlow(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxSlowMotionTest,
	"WarSim.M2.Sandbox.SlowMotion", FWSFSandboxTestScene::Flags)

bool FWSFSandboxSlowMotionTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckSlowMotion(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxSkillLabelsTest,
	"WarSim.M2.Sandbox.SkillLabels", FWSFSandboxTestScene::Flags)

bool FWSFSandboxSkillLabelsTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckSkillLabels(*this);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxVisionBannerTest,
	"WarSim.M2.Sandbox.VisionBanner", FWSFSandboxTestScene::Flags)

bool FWSFSandboxVisionBannerTest::RunTest(const FString& Parameters)
{
	FWSFSandboxTestScene Scene;
	if (!TestTrue(TEXT("初始化独立战局"), Scene.Reset()))
	{
		return false;
	}
	Scene.CheckVisionBanner(*this);
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
