// Copyright WarSim Team. All Rights Reserved.

// 会话生命周期、外部命令和固定步调度。各阶段仍读写同一份战局数据。
#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

#include "HAL/UnrealMemory.h"
#include "Internationalization/Internationalization.h"
#include "Templates/UnrealTemplate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleSimulation)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

FWSFBattleSimulation::FWSFBattleSimulation()
	: OpponentAIDirector(MakeUnique<FWSFDefaultBattleAIDirector>())
{
	NavigationGroups.AddDefaulted();
}

void FWSFBattleSimulation::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (auto& Group : TacticalGroups)
	{
		for (auto& Member : Group.Members)
		{
			Collector.AddReferencedObject(Member.Formation);
		}
	}
	// 先生成军团再装配编组，中途也可能触发垃圾回收。由实际拥有行为的军团上报资产。
	for (auto& Squad : Squads)
	{
		Collector.AddReferencedObject(Squad.BehaviorProfile);
	}
	Collector.AddReferencedObject(ActiveRuleConfig);
	Collector.AddReferencedObject(ReactionMatrix);
	Collector.AddReferencedObjects(TerrainPalette);
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		Collector.AddReferencedObjects(Hero.Skills);
	}
	for (FWSFActiveSkillExecution& Exec : ActiveSkills)
	{
		Collector.AddReferencedObject(Exec.SkillAsset);
	}
}

void FWSFBattleSimulation::ResetSessionObservations()
{
	// 单位下标会在新局复用。观察对象、弹道样本序号与技能观测帧必须一起失效，保留宿主监听器。
	CombatTrace = {};
	ObservationSerial = 0;
	ObservationFrame = 0;
}

void FWSFBattleSimulation::ReleaseSession()
{
	CurrentPhase = EWSFBattlePhase::None;
	MarchSession.Reset();
	MarchOrders.Reset();
	CombatMarchUnits.Reset();
	ResetTactics();
	bMovedDuringDeployment = false;
	bTerrainGeometryDirty = false;
	bCheckSurfaceChanges = false;
	ActiveRuleConfig = nullptr;
	ReactionMatrix = nullptr;
	TerrainPalette.Reset();
	SurfaceSources.Reset();
	MixedSurfaces.Reset();
	Heroes.Reset();
	Squads.Reset();
	ActiveSkills.Reset();
	Projectiles.Reset();
	ResetSessionObservations();
	bDisableScatter = false;
	Units.Reset(0);
	UnitCountdowns.Reset();
	SkillCountdowns.Reset();
	NavigationGroups.Reset();
	NavigationGroups.AddDefaulted();
	SideFlowHazards.Empty();
	SideFlowClimbScales.Empty();
	SideFlowClimbHash = 0;
	PaletteClimbScales.Reset();
	CellLight.Reset();
	TorchPositions.Reset();
	BattleField = FWSFBattleField25D();
	ObstacleField.Reset();
	CombustibleObstacles.Empty();
	EnvironmentSimulator.ReserveBuffers(0);
	Environment = FWSFBattleEnvironmentState();
	FeelFeedback = FWSFBattleFeelFeedback();
	FinalResult = FWSFBattleResult();
	ElapsedCombatSeconds = 0.0;
	bUnlimitedCombat = false;
	PursuitElapsedSeconds = 0.0;
	InitialOverlapCount = 0;
	LeftFactionId.Invalidate();
	RightFactionId.Invalidate();
	LeftExit = {};
	RightExit = {};
}

void FWSFBattleSimulation::SetOpponentAIDirector(TUniquePtr<IWSFBattleAIDirector> InAIDirector)
{
	OpponentAIDirector = MoveTemp(InAIDirector);
}

bool FWSFBattleSimulation::StartCombat()
{
	if (bInFixedTick || bDispatchingSkill || !LeftFactionId.IsValid() || !RightFactionId.IsValid())
	{
		return false;
	}
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment
		&& CurrentPhase != EWSFBattlePhase::EnvironmentSetup)
	{
		return false;
	}

	// 暂停期间的最后一批编辑可能尚未触发逻辑步，交战前先同步通行快照。
	PrepareMarchNavigation();

	// 即使军团从未领到行军命令，战前减员也会改变接战时使用的槽位。
	for (auto& Squad : Squads)
	{
		RefreshDeploymentSlots(Squad);
	}

	// 行军目标是布阵期的暂存值。开战时以实际重心接管，避免未达终点的后撤令影响全军推进。
	if (bMovedDuringDeployment || !MarchOrders.IsEmpty())
	{
		for (auto& Squad : Squads)
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
		}
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			Units.Vel2D[I] = FVector2f::ZeroVector;
		}
	}
	MarchOrders.Reset();
	CombatMarchUnits.Reset();
	RefreshVisibility(true);
	CurrentPhase = EWSFBattlePhase::CombatActive;
	if (!TacticalGroups.IsEmpty())
	{
		UpdateTacticalOrders(0.0f, true);
	}
	ElapsedCombatSeconds = 0.0f;
	PursuitElapsedSeconds = 0.0f;
	bFlowFieldsDirty = true;

	AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleStartBanner", "擂鼓开战！"), 2.5f);
	return true;
}

void FWSFBattleSimulation::FCombatCountdown::Advance(float& Seconds, float Dt)
{
	if (Seconds <= 0.0f)
	{
		ElapsedSteps = 0;
		return;
	}

	// 独立实例兼容变步长。若下一步切回标准频率，从新的剩余量重新起算。
	if (Dt != 1.0f / 30.0f)
	{
		Seconds = FMath::Max(0.0f, Seconds - Dt);
		ElapsedSteps = 0;
		return;
	}

	// 只在持续时间被写入、延长或重新施放时重置。换武器只修改下一次攻击间隔，
	// 不改变尚未结束的本次冷却。极长的计时分段换算，避免整数帧超出单精度的精确表示范围。
	if (ElapsedSteps == 0 || Seconds != LastSeconds || ElapsedSteps >= (1 << 23))
	{
		StartSeconds = Seconds;
		ElapsedSteps = 0;
	}
	// 使用第一个达到配置时长的整数步。直接除以频率，使 0.2 秒在第 6 步、0.5 秒在第 15 步归零。
	const float Elapsed = static_cast<float>(++ElapsedSteps) / 30.0f;
	LastSeconds = FMath::Max(0.0f, StartSeconds - Elapsed);
	Seconds = LastSeconds;
}

void FWSFBattleSimulation::StepFixedTick(float FixedDt)
{
	// 托管关系贯穿整个会话。即使尚未收到军令或已进入交战，也只能由世界时钟提交逻辑帧。
	// 大步会在本帧内循环追赶 5 Hz 环境步。拒绝异常输入时不能改写计数、随机流或插值快照。
	if (!bManagedByWorld && FixedDt <= 60.0f)
	{
		AdvanceFixedTick(FixedDt);
	}
}

void FWSFBattleSimulation::AdvanceFixedTick(float FixedDt)
{
	if (bDispatchingSkill
		|| bInFixedTick
		|| !FMath::IsFinite(FixedDt)
		|| FixedDt <= 0.0f
		|| CurrentPhase == EWSFBattlePhase::None
		|| CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}

	// 同一帧中多个命中可能逐格点火，统一在索敌前和结算后更新光照，避免按命中次数重铺整张图。
	TGuardValue<bool> TickGuard(bInFixedTick, true);
	++ObservationFrame;

	// 技能、视线和流场都可能先于行军访问障碍。无军令的布阵和交战也须使用本步的新地形。
	SynchronizeTerrainGeometry();

	// 在任何位移发生前保留插值起点，表现层只读取相邻两步的快照。
	if (Units.NumUnits > 0)
	{
		FMemory::Memcpy(
			Units.PrevPos2D.GetData(),
			Units.Pos2D.GetData(),
			sizeof(FVector2f) * static_cast<SIZE_T>(Units.NumUnits));
	}

	for (FWSFProjectileInstance& Proj : Projectiles)
	{
		Proj.PrevPos3D = Proj.Pos3D;
	}

	// 布阵期间也要推进已施放的技能，随后提前返回，避免消耗正式交战时间。
	StepActiveSkillTimelines(FixedDt);

	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment || CurrentPhase == EWSFBattlePhase::EnvironmentSetup)
	{
		if (!MarchOrders.IsEmpty() || !TacticalGroups.IsEmpty())
		{
			UpdateOwnedMarches();
			if (!MarchOrders.IsEmpty() || !TacticalGroups.IsEmpty())
			{
				// 本步起点已由统一管线保存。所有军团一起求解位移，再发布最终可见性和动作。
				AdvanceMarches(MarchOrders, FixedDt);
				RefreshVisibility();
				return;
			}
		}
		for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
		{
			if (!Units.bAlive[UnitIdx])
			{
				continue;
			}
			const int32 SqIdx = Units.SquadIndex[UnitIdx];
			const bool bBracing = Squads.IsValidIndex(SqIdx) && Squads[SqIdx].bIsBracing;
			Units.AnimState[UnitIdx] = bBracing ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
		}
		RefreshVisibility();
		return;
	}

	// 交战和追击分别计时，两个阶段都推进军令与技能冷却。
	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		ElapsedCombatSeconds += FixedDt;
	}
	else if (CurrentPhase == EWSFBattlePhase::Pursuit)
	{
		PursuitElapsedSeconds += FixedDt;
	}

	LeftCommandClock.Advance(LeftCommandCooldown, FixedDt);
	RightCommandClock.Advance(RightCommandCooldown, FixedDt);

	for (int32 I = 0; I < Heroes.Num(); ++I)
	{
		auto& Hero = Heroes[I];
		if (Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex])
		{
			Hero.CurrentMana = FMath::Min(Hero.MaxMana, Hero.CurrentMana + 1.4f * FixedDt);
			for (int32 Slot = 0; Slot < Hero.SkillCooldownRemaining.Num(); ++Slot)
			{
				SkillCountdowns[I][Slot].Advance(Hero.SkillCooldownRemaining[Slot], FixedDt);
			}
		}
	}

	// 环境作用与近邻查询使用移动前的位置，索引范围包含单位半径。
	SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);

	// 环境以 5 Hz 固定步长推进，保留不足一步的余量，较大的逻辑步可跨过多个环境步。
	EnvironmentStepAccumulator += FixedDt;
	while (EnvironmentStepAccumulator >= WSFBattleSimInternal::EnvAutomataIntervalSeconds)
	{
		EnvironmentStepAccumulator -= WSFBattleSimInternal::EnvAutomataIntervalSeconds;
		StepEnvironmentAutomata(WSFBattleSimInternal::EnvAutomataIntervalSeconds);
	}

	RefreshVisibility();

	// 对手只在正式交战阶段下令，决策使用本步环境更新后的视野。
	if (CurrentPhase == EWSFBattlePhase::CombatActive
		&& bOpponentOrdersEnabled
		&& OpponentAIDirector.IsValid()
		&& RightFactionId.IsValid())
	{
		OpponentAIDirector->EvaluateAndIssueOrders(*this, RightFactionId, FixedDt);
	}

	// 流场按固定间隔刷新，地形或障碍变化时提前重建。
	FlowFieldRefreshAccumulator += FixedDt;
	if (AreFlowFieldsDirty() || FlowFieldRefreshAccumulator >= WSFBattleSimInternal::FlowFieldRefreshIntervalSeconds)
	{
		RebuildSideFlowFields();
		FlowFieldRefreshAccumulator = 0.0f;
		bFlowFieldsDirty = false;
		bReviewFlowGoals = false;
	}

	// 到达结果保留一个完整逻辑步供场景读取。下一步恢复自主索敌，避免军团反复被旧目标拉回。
	CombatMarchUnits.Reset();
	MarchOrders.RemoveAll([](const FWSFSquadMarch& Order)
	{
		return Order.bReleaseToCombat
			|| !Order.Members.ContainsByPredicate([](const auto& Member) { return !Member.IsArrived(); });
	});
	UpdateWeapons();
	StepSquadTacticsAndMorale(FixedDt);
	if (!MarchOrders.IsEmpty())
	{
		UpdateOwnedMarches();
	}

	// 一个逻辑步只求解一次全场推挤。即使只有一支军团改令，其余单位的追击、硬直和攻击仍正常计时。
	if (!MarchOrders.IsEmpty())
	{
		AdvanceMarches(MarchOrders, FixedDt);
	}
	else
	{
		if (!TacticalGroups.IsEmpty())
		{
			UpdateTacticalOrders(FixedDt, true);
		}
		StepUnitMovementAndSC2Collision(FixedDt);
		SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	}

	// 先按移动后的坐标索敌，战斗结算后立即剔除死亡持炬者，使表现和下一帧 AI 看到相同的光照。
	RefreshVisibility();
	StepUnitCombatAndProjectiles(FixedDt);
	// 只读本步推挤后的位置和战斗执行结果。暂停查询与零步刷新不会重复记账。
	for (const auto& Group : TacticalGroups)
	{
		for (const auto& Member : Group.Members)
		{
			for (const int32 Unit : Squads[Member.Index].MemberUnitIndices)
			{
				auto& A = TacticalUnits[Unit];
				const bool bAttacked = A.Execution.Attack == EWSFBehaviorAttack::Melee
					|| A.Execution.Attack == EWSFBehaviorAttack::Ranged;
				A.AttacksExecuted += bAttacked;
				A.LimitedFrames = A.bLimited && !A.Execution.bOrdered ? A.LimitedFrames + 1 : 0;
				const bool bWantsMotion = A.Intent.Move == EWSFBehaviorMove::Withdraw
					|| (A.Intent.Move == EWSFBehaviorMove::Approach && A.TargetDistance > A.AttackRange);
				A.StalledFrames = bWantsMotion && !bAttacked && !A.Execution.bOrdered && !A.Execution.bStaggered
					&& !A.bRegrouping && Units.bAlive[Unit] && A.Target != INDEX_NONE && Units.bAlive[A.Target]
					&& UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move)
					&& FVector2f::DistSquared(Units.Pos2D[Unit], Units.PrevPos2D[Unit]) < 0.25f
					? A.StalledFrames + 1 : 0;
			}
		}
	}
	if (Environment.IsNightBattle())
	{
		RefreshVisibility();
	}

	// 本步全部伤亡落定后，再判定追击、超时与终局。
	EvaluatePhaseTransitions(FixedDt);
	if (CurrentPhase != EWSFBattlePhase::CombatActive)
	{
		MarchOrders.Reset();
		CombatMarchUnits.Reset();
	}
}

void FWSFBattleSimulation::TickPresentationDecay(float RealUnscaledDt)
{
	const float Dt = FMath::Max(0.0f, RealUnscaledDt);
	if (Dt <= 0.0f)
	{
		return;
	}

	FeelFeedback.HitStopRemainingSeconds = FMath::Max(0.0f, FeelFeedback.HitStopRemainingSeconds - Dt);
	FeelFeedback.BannerAnnouncementRemainingSeconds = FMath::Max(0.0f, FeelFeedback.BannerAnnouncementRemainingSeconds - Dt);
	if (FeelFeedback.BannerAnnouncementRemainingSeconds <= 0.0f)
	{
		FeelFeedback.LastBannerAnnouncement = FText::GetEmpty();
	}

	FeelFeedback.EnvironmentDimmingWeight = FMath::FInterpTo(FeelFeedback.EnvironmentDimmingWeight, 0.0f, Dt, 4.0f);
	FeelFeedback.CameraZoomDelta = FMath::FInterpTo(FeelFeedback.CameraZoomDelta, 0.0f, Dt, 4.5f);
	FeelFeedback.CameraShakeIntensity = FMath::FInterpTo(FeelFeedback.CameraShakeIntensity, 0.0f, Dt, 6.0f);

	// 表现计时使用未缩放时间，避免瞄准减速延长受击闪烁。
	float* RESTRICT FlashTimers = Units.HitFlashTimer.GetData();
	for (int32 Idx = 0; Idx < Units.NumUnits; ++Idx)
	{
		if (FlashTimers[Idx] > 0.0f)
		{
			FlashTimers[Idx] = FMath::Max(0.0f, FlashTimers[Idx] - Dt);
		}
	}
}

bool FWSFBattleSimulation::IssueMacroCommand(FWSFFactionId FactionId, EWSFMacroCommandType Command, bool bIgnoreCooldown)
{
	if (!FactionId.IsValid() || CurrentPhase == EWSFBattlePhase::None || CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return false;
	}

	const bool bIsLeft = (FactionId == LeftFactionId);
	const bool bIsRight = (FactionId == RightFactionId);
	if (!bIsLeft && !bIsRight)
	{
		return false;
	}

	// 只有正式交战阶段读写军令冷却。忽略冷却的请求也不会重置原有计时。
	float& CooldownRef = bIsLeft ? LeftCommandCooldown : RightCommandCooldown;
	if (!bIgnoreCooldown && CurrentPhase == EWSFBattlePhase::CombatActive && CooldownRef > 0.0f)
	{
		return false;
	}

	EWSFMacroCommandType& CmdRef = bIsLeft ? LeftMacroCommand : RightMacroCommand;
	CmdRef = Command;
	// 冷却结束、零冷却或布阵期受理军令都不能让它变回默认待命。
	(bIsLeft ? bLeftCommandIssued : bRightCommandIssued) = true;

	if (!bIgnoreCooldown && CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		CooldownRef = ActiveRuleConfig ? ActiveRuleConfig->MacroCommandGlobalCooldown : 3.0f;
	}

	// 全军撤退优先于尚未执行完的定点移动，随后恢复进攻也不能重新拾起旧目标。
	if (Command == EWSFMacroCommandType::SoundRetreat && CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		MarchOrders.RemoveAll([this, FactionId](const FWSFSquadMarch& Order)
		{
			return Units.FactionId[Order.Members[0].UnitIndex] == FactionId;
		});
	}

	// 溃逃优先于军令。驻守时锁定下令瞬间的重心，后续推挤不会移动目标锚点。
	for (FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.FactionId == FactionId && !Squad.bIsRouting)
		{
			Squad.bIsBracing = (Command == EWSFMacroCommandType::HoldAndBrace);
			if (Squad.bIsBracing)
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			}
		}
	}

	return true;
}

EWSFMacroCommandType FWSFBattleSimulation::GetFactionMacroCommand(FWSFFactionId FactionId) const
{
	if (FactionId == RightFactionId)
	{
		return RightMacroCommand;
	}
	return LeftMacroCommand;
}

float FWSFBattleSimulation::GetFactionCommandCooldown(FWSFFactionId FactionId) const
{
	if (FactionId == RightFactionId)
	{
		return RightCommandCooldown;
	}
	return LeftCommandCooldown;
}

void FWSFBattleSimulation::AnnounceBanner(const FText& Message, float DurationSeconds)
{
	FeelFeedback.LastBannerAnnouncement = Message;
	FeelFeedback.BannerAnnouncementRemainingSeconds = FMath::Max(0.1f, DurationSeconds);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
