// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Algo/BinarySearch.h"
#include "WSFBattleModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

#include "HAL/UnrealMemory.h"
#include "Internationalization/Internationalization.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleSimulation)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFUnitSoA::Reset(int32 ExpectedCapacity)
{
	// 清空时保留各列容量，下一局仍按相同的单位索引同步写入。
	NumUnits = 0;
	const int32 Cap = FMath::Max(64, ExpectedCapacity);

	PrevPos2D.Reset(Cap);
	Pos2D.Reset(Cap);
	Vel2D.Reset(Cap);
	FacingRad.Reset(Cap);
	TurnDeltaRad.Reset(Cap);
	AngularVelocity.Reset(Cap);
	MaxAngularSpeed.Reset(Cap);
	AngularAcceleration.Reset(Cap);
	AttackArcCos.Reset(Cap);
	Radius.Reset(Cap);
	BaseMass.Reset(Cap);
	BracingMassMult.Reset(Cap);
	ChargeBonusMult.Reset(Cap);
	MoveSpeed.Reset(Cap);

	Health.Reset(Cap);
	MaxHealth.Reset(Cap);
	AttackDamage.Reset(Cap);
	Armor.Reset(Cap);
	AttackRange.Reset(Cap);
	AttackInterval.Reset(Cap);
	AttackCooldown.Reset(Cap);

	HitFlashTimer.Reset(Cap);
	StaggerTimer.Reset(Cap);

	SquadIndex.Reset(Cap);
	SlotIndexInSquad.Reset(Cap);
	HeroRuntimeIndex.Reset(Cap);
	LastTargetUnitIndex.Reset(Cap);
	FactionId.Reset(Cap);
	AnimState.Reset(Cap);
	bAlive.Reset(Cap);
	bWithdrawn.Reset(Cap);
	bIsHero.Reset(Cap);
	bCarriesTorch.Reset(Cap);
}

int32 FWSFUnitSoA::AllocateUnit()
{
	// 同一单位在所有列中的下标必须一致。新增列时，重置与分配逻辑也要一并更新。
	const int32 NewIndex = NumUnits++;

	PrevPos2D.Add(FVector2f::ZeroVector);
	Pos2D.Add(FVector2f::ZeroVector);
	Vel2D.Add(FVector2f::ZeroVector);
	FacingRad.Add(0.0f);
	TurnDeltaRad.Add(0.0f);
	AngularVelocity.Add(0.0f);
	MaxAngularSpeed.Add(UE_TWO_PI);
	AngularAcceleration.Add(4.0f * UE_TWO_PI);
	AttackArcCos.Add(0.5f);
	Radius.Add(40.0f);
	BaseMass.Add(80.0f);
	BracingMassMult.Add(3.0f);
	ChargeBonusMult.Add(1.2f);
	MoveSpeed.Add(350.0f);

	Health.Add(100.0f);
	MaxHealth.Add(100.0f);
	AttackDamage.Add(15.0f);
	Armor.Add(5.0f);
	AttackRange.Add(120.0f);
	AttackInterval.Add(1.2f);
	AttackCooldown.Add(0.0f);

	HitFlashTimer.Add(0.0f);
	StaggerTimer.Add(0.0f);

	SquadIndex.Add(INDEX_NONE);
	SlotIndexInSquad.Add(INDEX_NONE);
	HeroRuntimeIndex.Add(INDEX_NONE);
	LastTargetUnitIndex.Add(INDEX_NONE);
	FactionId.Add(FWSFFactionId::Invalid());
	AnimState.Add(EWSFUnitAnimState::Idle);
	bAlive.Add(1);
	bWithdrawn.Add(0);
	bIsHero.Add(0);
	bCarriesTorch.Add(0);

	return NewIndex;
}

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
	bDeploymentTerrainDirty = false;
	ActiveRuleConfig = nullptr;
	ReactionMatrix = nullptr;
	TerrainPalette.Reset();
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
	PaletteClimbScales.Reset();
	CellLight.Reset();
	TorchPositions.Reset();
	BattleField = FWSFBattleField25D();
	ObstacleField.Reset();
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
}

void FWSFBattleSimulation::SetOpponentAIDirector(TUniquePtr<IWSFBattleAIDirector> InAIDirector)
{
	OpponentAIDirector = MoveTemp(InAIDirector);
}

namespace WSFBattleSimInternal
{
	/** 未配置行为的旧兵种仍可独立参战。已绑定的兵种必须在修改旧局或分配增援编号之前验证。 */
	static bool ValidateTroopBehavior(const FWSFTroopTableRow& Row)
	{
		if (Row.bUseAttackModes && Row.AttackModes.ContainsByPredicate([](const auto& Mode)
			{ return Mode.Trajectory > EWSFProjectileTrajectory::ParabolicArc; }))
		{
			return false;
		}
		if (!Row.BehaviorProfile)
		{
			return true;
		}
		const auto* Profile = Cast<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
		FString Error;
		if (!IsValid(Profile) || !Profile->ValidateForTroop(Row, Error))
		{
			UE_LOG(LogWSFBattle, Verbose, TEXT("兵种行为配置无效，%s"), *Error);
			return false;
		}
		return true;
	}
}

bool FWSFBattleSimulation::InitializeBattle(
	const FWSFBattleInitContext& InContext,
	const FWSFBattleField25D& InField,
	const TMap<FName, FWSFTroopTableRow>& InTroopTable,
	const TMap<FName, FWSFHeroTableRow>& InHeroTable,
	const UWSFElementReactionMatrix* InReactionMatrix)
{
	// 载荷和表现通知位于时间轴迭代内，回调不得清空当前正在处理的战局。
	if (bDispatchingSkill || bInFixedTick)
	{
		return false;
	}

	// 环境预览允许空场景。正式战局必须有两个不同的阵营，检查失败时不重置旧局。
	const FWSFFactionId Left = InContext.LeftSideFactionId;
	const FWSFFactionId Right = InContext.RightSideFactionId;
	const bool bPreview = !Left.IsValid() && !Right.IsValid()
		&& InContext.ParticipatingSquads.IsEmpty() && InContext.ParticipatingHeroes.IsEmpty();
	if (!bPreview && (!Left.IsValid() || !Right.IsValid() || Left == Right))
	{
		return false;
	}

	TSet<FWSFSquadId> ReservedSquadIds;
	TArray<TArray<FVector2f>> InitialSlots;
	int64 RequiredCapacity = static_cast<int64>(InContext.ParticipatingHeroes.Num()) + 64;
	for (const FWSFSquadSpawnSnapshot& Snapshot : InContext.ParticipatingSquads)
	{
		if ((Snapshot.FactionId != Left && Snapshot.FactionId != Right)
			|| Snapshot.InitialSoldierCount < 1 || Snapshot.DeployOffset2D.ContainsNaN()
			|| !FMath::IsFinite(Snapshot.InitialFacingYaw))
		{
			return false;
		}
		RequiredCapacity += Snapshot.InitialSoldierCount;
		if (RequiredCapacity > MAX_int32 - 256)
		{
			return false;
		}
		const auto* Row = InTroopTable.Find(Snapshot.TroopRowName);
		if (Row && !WSFBattleSimInternal::ValidateTroopBehavior(*Row))
		{
			return false;
		}
		if (InContext.bStrictDeployment)
		{
			if (!Row || !PrepareInitialSlots(InField, Snapshot, *Row, InitialSlots.AddDefaulted_GetRef()))
			{
				return false;
			}
		}
		if (Snapshot.SquadId.IsValid())
		{
			if (ReservedSquadIds.Contains(Snapshot.SquadId))
			{
				return false;
			}
			ReservedSquadIds.Add(Snapshot.SquadId);
		}
	}

	// 先预留所有显式句柄。缺省编号不得抢占后续输入，也不能让施放指令命中另一名武将。
	TSet<FWSFHeroId> ReservedIds;
	for (const FWSFHeroInstance& Hero : InContext.ParticipatingHeroes)
	{
		if (Hero.FactionId != Left && Hero.FactionId != Right)
		{
			return false;
		}
		if (Hero.HeroId.IsValid())
		{
			if (ReservedIds.Contains(Hero.HeroId))
			{
				UE_LOG(LogWSFBattle, Warning, TEXT("重复武将句柄 %d（世代 %d），取消入战"), Hero.HeroId.Value, Hero.HeroId.Generation);
				return false;
			}
			ReservedIds.Add(Hero.HeroId);
		}
	}
	int32 NextHeroId = 1;
	// 只有通过全部初始化校验的战局才更换会话标识。失败重开时仍可继续上一局。
	MarchSession = MakeShared<FWSFSquadMarch::FSession>();
	MarchOrders.Reset();
	CombatMarchUnits.Reset();
	ResetTactics();
	bMovedDuringDeployment = false;
	bDeploymentTerrainDirty = false;
	CurrentPhase = EWSFBattlePhase::EnvironmentSetup;
	RandomStream.Initialize(InContext.RandomSeed, 1);
	EnvironmentRandomStream.Initialize(InContext.RandomSeed, 2);

	LeftFactionId = InContext.LeftSideFactionId;
	RightFactionId = InContext.RightSideFactionId;
	Environment = InContext.Environment;
	TerrainPalette = InContext.TerrainPalette;
	ReactionMatrix = InReactionMatrix;

	// 未指定规则时为本局单独创建默认资产，避免局内调参影响其他世界。
	if (InContext.RuleConfigOverride != nullptr)
	{
		ActiveRuleConfig = InContext.RuleConfigOverride;
	}
	else
	{
		ActiveRuleConfig = NewObject<UWSFBattleRuleConfig>(GetTransientPackage());
	}

	if (InField.IsValidGrid())
	{
		BattleField = InField;
	}
	else
	{
		BattleField.Initialize(64, 64, 100.0f, FVector2f(-3200.0f, -3200.0f));
	}

	ObstacleField.Reset();
	ObstacleField.RebuildFromField(BattleField, /*MinSlopeBarrierHeightStep=*/0.0f);

	const int32 ExpectedTotalUnits = static_cast<int32>(RequiredCapacity);
	Units.Reset(ExpectedTotalUnits);
	UnitCountdowns.Reset(ExpectedTotalUnits);
	SkillCountdowns.Reset(InContext.ParticipatingHeroes.Num());
	LeftCommandClock = {};
	RightCommandClock = {};
	Squads.Reset(InContext.ParticipatingSquads.Num() + 8);
	Heroes.Reset(InContext.ParticipatingHeroes.Num() + 4);
	Projectiles.Reset(512);
	ActiveSkills.Reset(16);
	ResetSessionObservations();

	LeftMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	RightMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	bLeftCommandIssued = bRightCommandIssued = false;
	bOpponentOrdersEnabled = true;
	LeftCommandCooldown = 0.0f;
	RightCommandCooldown = 0.0f;

	ElapsedCombatSeconds = 0.0f;
	PursuitElapsedSeconds = 0.0f;
	EnvironmentStepAccumulator = 0.0f;
	FlowFieldRefreshAccumulator = 0.0f;
	bFlowFieldsDirty = true;
	bReviewFlowGoals = false;
	bUnlimitedCombat = InContext.bUnlimitedCombat;
	bDisableScatter = InContext.bDisableScatter;
	TerrainRenderRevision = 1;
	NextDynamicSquadSerial = 1000;
	FeelFeedback = FWSFBattleFeelFeedback();
	FinalResult = FWSFBattleResult();

	// 按战场范围初始化空间索引与环境缓存，供后续固定步复用。
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const float HashCellSize = FMath::Max(120.0f, BattleField.CellSize * 1.5f);
	const int32 HashCols = FMath::Max(1, FMath::CeilToInt(WorldWidth / HashCellSize));
	const int32 HashRows = FMath::Max(1, FMath::CeilToInt(WorldHeight / HashCellSize));

	SpatialHash.Initialize(BattleField.Origin2D, HashCellSize, HashCols, HashRows);
	SpatialHash.ReserveAgents(FMath::Max(2048, ExpectedTotalUnits + 256), FMath::Max(2048, ExpectedTotalUnits + 256));

	// 第零组保留给默认调试图。重开时必须清除旧场景的流场与代价。
	NavigationGroups.Reset();
	NavigationGroups.AddDefaulted();
	RefreshNavigationCosts();
	EnvironmentSimulator.ReserveBuffers(BattleField.GetNumCells());
	EnvironmentSimulator.RefreshHazardCosts(BattleField);
	QueryNeighborScratch.Reserve(128);

	// 先按快照顺序部署军团，后续武将定位依赖己方军团的位置。
	FWSFTroopTableRow FallbackTroopRow;
	FallbackTroopRow.DisplayName = NSLOCTEXT("WSFBattle", "DefaultTroopName", "Vanguard Infantry");

	int32 DeploymentIndex = 0;
	for (const FWSFSquadSpawnSnapshot& Snapshot : InContext.ParticipatingSquads)
	{
		const FWSFTroopTableRow* FoundTroop = InTroopTable.Find(Snapshot.TroopRowName);
		FWSFSquadSpawnSnapshot Resolved = Snapshot;
		if (!Resolved.SquadId.IsValid())
		{
			while (ReservedSquadIds.Contains(FWSFSquadId(NextDynamicSquadSerial)))
			{
				++NextDynamicSquadSerial;
			}
			Resolved.SquadId = FWSFSquadId(NextDynamicSquadSerial++);
		}
		SpawnPreparedSquad(Resolved, FoundTroop ? *FoundTroop : FallbackTroopRow,
			InContext.bStrictDeployment ? MoveTemp(InitialSlots[DeploymentIndex]) : TArray<FVector2f>());
		++DeploymentIndex;
	}

	// 武将独立占用单位槽位，通过运行时索引与技能、资源数据关联。
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);
	const FVector2f FieldCenter = (FieldMin + FieldMax) * 0.5f;

	int32 LeftHeroOrdinal = 0;
	int32 RightHeroOrdinal = 0;

	const int64 CampaignTick = FMath::Max<int64>(0, InContext.CampaignTick);
	for (const FWSFHeroInstance& HeroInst : InContext.ParticipatingHeroes)
	{
		const FWSFHeroTableRow* FoundHeroRow = InHeroTable.Find(HeroInst.HeroRowName);
		// 动态创建的模板未必经过导表回调。只处理局内副本，不修改宿主资产。
		FWSFHeroTableRow HeroRow = FoundHeroRow ? *FoundHeroRow : FWSFHeroTableRow();
		HeroRow.NormalizeParameters();

		const int32 HeroRuntimeIdx = Heroes.AddDefaulted();
		FWSFHeroBattleRuntime& HeroRuntime = Heroes[HeroRuntimeIdx];
		HeroRuntime.HeroId = HeroInst.HeroId;
		if (!HeroRuntime.HeroId.IsValid())
		{
			while (ReservedIds.Contains(FWSFHeroId(NextHeroId)))
			{
				++NextHeroId;
			}
			HeroRuntime.HeroId = FWSFHeroId(NextHeroId++);
		}
		HeroRuntime.FactionId = HeroInst.FactionId;
		HeroRuntime.HeroRowName = HeroInst.HeroRowName;
		HeroRuntime.DisplayName = HeroRow.DisplayName.IsEmpty()
			? FText::FromName(HeroInst.HeroRowName.IsNone() ? FName(TEXT("Commander")) : HeroInst.HeroRowName)
			: HeroRow.DisplayName;
		HeroRuntime.MaxMana = FMath::Max(0.0f, HeroRow.MaxMana);
		HeroRuntime.CurrentMana = HeroRuntime.MaxMana;
		HeroRuntime.MaxRage = FMath::Max(0.0f, HeroRow.MaxRage);
		HeroRuntime.CurrentRage = 0.0f;
		HeroRuntime.SurroundPenaltyThreshold = FMath::Max(1, HeroRow.SurroundPenaltyUnitThreshold);
		HeroRuntime.SurroundingEnemyCount = 0;
		HeroRuntime.CurrentSurroundSpeedRatio = 1.0f;

		// 收集属性标签与求值使用同一时刻，避免到期修饰器凭空创建属性条目。
		TSet<FGameplayTag> AllAttrTags;
		for (const FWSFAttributeBaseEntry& BaseEntry : HeroRow.BaseAttributes.BaseEntries)
		{
			if (BaseEntry.AttributeTag.IsValid())
			{
				AllAttrTags.Add(BaseEntry.AttributeTag);
			}
		}
		for (const TPair<FGameplayTag, float>& Pair : HeroRow.AttributeGrowthPerLevel)
		{
			if (Pair.Key.IsValid())
			{
				AllAttrTags.Add(Pair.Key);
			}
		}
		for (const FWSFAttributeModifier& Mod : HeroInst.ActiveModifiers)
		{
			if (Mod.AttributeTag.IsValid() && !Mod.IsExpiredAtTick(CampaignTick))
			{
				AllAttrTags.Add(Mod.AttributeTag);
			}
		}

		// 零值也可能来自显式配置或限时修饰器。只有缺少该语义的属性时才推导默认值。
		float ExplicitHealth = -1.0f;
		float ExplicitAttack = -1.0f;
		float ExplicitArmor = -1.0f;
		float ExplicitSpeed = -1.0f;
		float ExplicitRange = -1.0f;
		float MartialScore = 0.0f;
		float CommandScore = 0.0f;

		for (const FGameplayTag& AttrTag : AllAttrTags)
		{
			const float Val = HeroInst.EvaluateHeroAttribute(AttrTag, HeroRow, CampaignTick);
			HeroRuntime.EvaluatedAttributes.SetBaseValue(AttrTag, Val);

			switch (WSFBattleSimInternal::ClassifyHeroAttributeTag(AttrTag))
			{
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Unmapped:
				UE_LOG(LogWSFBattle, Verbose, TEXT("武将 %s 的扩展属性 %s 已保留在账本，不替换战斗字段"),
					*HeroInst.HeroRowName.ToString(), *AttrTag.ToString());
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::MaxHealth:
				ExplicitHealth = FMath::Max(ExplicitHealth, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::AttackDamage:
				ExplicitAttack = FMath::Max(ExplicitAttack, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Armor:
				ExplicitArmor = FMath::Max(ExplicitArmor, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::MoveSpeed:
				ExplicitSpeed = FMath::Max(ExplicitSpeed, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::AttackRange:
				ExplicitRange = FMath::Max(ExplicitRange, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Martial:
				MartialScore = FMath::Max(MartialScore, Val);
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Command:
				CommandScore = FMath::Max(CommandScore, Val);
				break;
			default:
				break;
			}
		}

		// 施放指令直接引用配表下标。空引用、加载失败或重复技能均不得影响后续槽号。
		if (HeroInst.EquippedSkillIds.IsEmpty())
		{
			HeroRuntime.Skills.Reserve(HeroRow.InitialSkills.Num());
			for (const TSoftObjectPtr<UWSFSkillDataAsset>& SoftSkill : HeroRow.InitialSkills)
			{
				HeroRuntime.Skills.Add(SoftSkill.IsNull() ? nullptr : SoftSkill.LoadSynchronous());
			}
		}
		else
		{
			HeroRuntime.Skills.Reserve(HeroInst.EquippedSkillIds.Num());
			for (const FPrimaryAssetId& Id : HeroInst.EquippedSkillIds)
			{
				UWSFSkillDataAsset* Skill = Id.IsValid() ? InContext.ResolvedSkills.FindRef(Id).Get() : nullptr;
				if (!Skill && Id.IsValid())
				{
					UE_LOG(LogWSFBattle, Warning, TEXT("武将 %s 的装备技能 %s 未解析，保留空槽"), *HeroInst.HeroRowName.ToString(), *Id.ToString());
				}
				HeroRuntime.Skills.Add(Skill);
			}
		}
		HeroRuntime.SkillCooldownRemaining.Init(0.0f, HeroRuntime.Skills.Num());
		SkillCountdowns.AddDefaulted_GetRef().SetNum(HeroRuntime.Skills.Num());
		HeroRuntime.SkillUsesCount.Init(0, HeroRuntime.Skills.Num());

		// 根据友军部署位置确定武将的初始锚点。
		const bool bIsLeftHero = (HeroInst.FactionId == LeftFactionId);
		const int32 OrdinalOnSide = bIsLeftHero ? (LeftHeroOrdinal++) : (RightHeroOrdinal++);

		FVector2f SumSquadPos = FVector2f::ZeroVector;
		int32 AlliedSquadCount = 0;
		for (const FWSFSquadRuntime& Squad : Squads)
		{
			if (Squad.FactionId == HeroInst.FactionId)
			{
				SumSquadPos += Squad.AnchorPos2D;
				++AlliedSquadCount;
			}
		}

		FVector2f HeroSpawnPos;
		const float FacingDirX = bIsLeftHero ? 1.0f : -1.0f;
		if (AlliedSquadCount > 0)
		{
			const FVector2f MeanSquadPos = SumSquadPos / static_cast<float>(AlliedSquadCount);
			const float LateralOffset = static_cast<float>((OrdinalOnSide % 2 == 0) ? OrdinalOnSide : -OrdinalOnSide) * 140.0f;
			HeroSpawnPos = MeanSquadPos + FVector2f(FacingDirX * 220.0f, LateralOffset);
		}
		else
		{
			const float DefaultX = bIsLeftHero ? (FieldMin.X + WorldWidth * 0.25f) : (FieldMin.X + WorldWidth * 0.75f);
			const float DefaultY = FieldCenter.Y + static_cast<float>(OrdinalOnSide) * 160.0f;
			HeroSpawnPos = FVector2f(DefaultX, DefaultY);
		}

		const float HeroRadius = HeroRow.CollisionRadius;
		HeroRuntime.NavigationGroup = RegisterNavigationGroup(
			FGameplayTag(), WSFBattleSimInternal::DefaultMaxClimbDelta, HeroRadius);
		HeroSpawnPos.X = FMath::Clamp(HeroSpawnPos.X, FieldMin.X + HeroRadius + 10.0f, FieldMax.X - HeroRadius - 10.0f);
		HeroSpawnPos.Y = FMath::Clamp(HeroSpawnPos.Y, FieldMin.Y + HeroRadius + 10.0f, FieldMax.Y - HeroRadius - 10.0f);

		// 若候选点受阻或位于不可通行的深水区，先寻找可用位置。
		const FIntPoint SpawnCell = BattleField.WorldToCell(HeroSpawnPos);
		if (BattleField.IsValidCell(SpawnCell))
		{
			if (IsCellBlockedForGround(SpawnCell.X, SpawnCell.Y))
			{
				for (int32 SearchR = 1; SearchR <= 8; ++SearchR)
				{
					bool bFoundSafe = false;
					for (int32 DY = -SearchR; DY <= SearchR && !bFoundSafe; ++DY)
					{
						for (int32 DX = -SearchR; DX <= SearchR; ++DX)
						{
							if (BattleField.IsValidCell(SpawnCell.X + DX, SpawnCell.Y + DY)
								&& !IsCellBlockedForGround(SpawnCell.X + DX, SpawnCell.Y + DY))
							{
								HeroSpawnPos = BattleField.CellToWorldCenter(SpawnCell.X + DX, SpawnCell.Y + DY);
								bFoundSafe = true;
								break;
							}
						}
					}
					if (bFoundSafe)
					{
						break;
					}
				}
			}
		}

		const float LevelScale = 1.0f + static_cast<float>((FMath::Max(1, HeroInst.Level) - 1)) * 0.06f;
		const int32 HeroUnitIdx = Units.AllocateUnit();
		UnitCountdowns.AddDefaulted();
		HeroRuntime.UnitSoAIndex = HeroUnitIdx;

		Units.PrevPos2D[HeroUnitIdx] = HeroSpawnPos;
		Units.Pos2D[HeroUnitIdx] = HeroSpawnPos;
		Units.Vel2D[HeroUnitIdx] = FVector2f::ZeroVector;
		Units.FacingRad[HeroUnitIdx] = bIsLeftHero ? 0.0f : UE_PI;
		Units.MaxAngularSpeed[HeroUnitIdx] = FMath::DegreesToRadians(HeroRow.MaxAngularSpeed);
		Units.AngularAcceleration[HeroUnitIdx] = FMath::DegreesToRadians(HeroRow.AngularAcceleration);
		Units.AttackArcCos[HeroUnitIdx] = WSFFloatMath::CosRad(FMath::DegreesToRadians(HeroRow.AttackArcDegrees * 0.5f));
		Units.Radius[HeroUnitIdx] = HeroRadius;
		Units.BaseMass[HeroUnitIdx] = HeroRow.HeroMass;
		Units.BracingMassMult[HeroUnitIdx] = 2.2f;
		Units.ChargeBonusMult[HeroUnitIdx] = 1.65f;
		Units.MoveSpeed[HeroUnitIdx] = (ExplicitSpeed >= 0.0f) ? ExplicitSpeed : 420.0f;

		const float EvaluatedMaxHP = (ExplicitHealth >= 0.0f)
			? FMath::Max(1.0f, ExplicitHealth)
			: ((1150.0f + MartialScore * 7.5f + CommandScore * 3.0f) * LevelScale);
		Units.MaxHealth[HeroUnitIdx] = EvaluatedMaxHP;
		Units.Health[HeroUnitIdx] = EvaluatedMaxHP;
		Units.AttackDamage[HeroUnitIdx] = (ExplicitAttack >= 0.0f)
			? ExplicitAttack
			: ((52.0f + MartialScore * 0.55f) * LevelScale);
		Units.Armor[HeroUnitIdx] = (ExplicitArmor >= 0.0f)
			? ExplicitArmor
			: (18.0f + CommandScore * 0.18f);
		Units.AttackRange[HeroUnitIdx] = (ExplicitRange >= 0.0f) ? ExplicitRange : 150.0f;
		Units.AttackInterval[HeroUnitIdx] = 0.85f;
		Units.AttackCooldown[HeroUnitIdx] = 0.0f;

		Units.SquadIndex[HeroUnitIdx] = INDEX_NONE;
		Units.SlotIndexInSquad[HeroUnitIdx] = INDEX_NONE;
		Units.HeroRuntimeIndex[HeroUnitIdx] = HeroRuntimeIdx;
		Units.LastTargetUnitIndex[HeroUnitIdx] = INDEX_NONE;
		Units.FactionId[HeroUnitIdx] = HeroInst.FactionId;
		Units.AnimState[HeroUnitIdx] = EWSFUnitAnimState::Idle;
		Units.bAlive[HeroUnitIdx] = 1;
		Units.bIsHero[HeroUnitIdx] = 1;
		Units.bCarriesTorch[HeroUnitIdx] = 0;
	}

	SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	// 初始快照可能来自旧存档。保留宿主指定的坐标，用已有空间哈希逐对诊断，包含武将。
	InitialOverlapCount = 0;
	for (int32 Index = 0; Index < Units.NumUnits; ++Index)
	{
		QueryNeighborScratch.Reset();
		SpatialHash.QueryOverlappingDiscs(
			Units.Pos2D[Index], Units.Radius[Index], Units.Pos2D, Units.Radius, QueryNeighborScratch);
		for (int32 Other : QueryNeighborScratch)
		{
			if (Other > Index && FVector2f::DistSquared(Units.Pos2D[Index], Units.Pos2D[Other])
				< FMath::Square(Units.Radius[Index] + Units.Radius[Other]))
			{
				++InitialOverlapCount;
			}
		}
	}
	CurrentPhase = EWSFBattlePhase::PreBattleDeployment;

	TorchPositions.Reserve(ExpectedTotalUnits);
	RefreshVisibility(true);
	return true;
}

bool FWSFBattleSimulation::IsWorldPosIlluminated(FVector2f WorldPos2D, float LightSourceRadiusCells) const
{
	if (!Environment.IsNightBattle())
	{
		return true;
	}
	const FIntPoint Cell = BattleField.WorldToCell(WorldPos2D);
	if (!BattleField.IsValidCell(Cell) || LightSourceRadiusCells < 0.0f)
	{
		return false;
	}
	if (LightSourceRadiusCells == StaticLightRadiusCells)
	{
		return GetCellLight(BattleField.GetCellIndex(Cell)) > 0.0f;
	}

	// 保留外部调用者自定义固定光源半径的点查询；火把仍以相同格心和世界半径计算。
	const FVector2f Center = BattleField.CellToWorldCenter(Cell);
	for (const FVector2f& Torch : TorchPositions)
	{
		if (BattleField.WorldToCell(Torch) == Cell || FVector2f::DistSquared(Center, Torch) <= FMath::Square(TorchRadiusCm))
		{
			return true;
		}
	}
	return FWSFWeatherSystem::IsWorldPosIlluminated(
		BattleField, EnvironmentSimulator.GetElementCells(), WorldPos2D, true, LightSourceRadiusCells);
}

bool FWSFBattleSimulation::HasUnitSight(int32 Observer, int32 Target) const
{
	if (!Units.bAlive.IsValidIndex(Observer) || !Units.bAlive[Observer]
		|| !Units.bAlive.IsValidIndex(Target) || !Units.bAlive[Target])
	{
		return false;
	}
	const FVector2f A = Units.Pos2D[Observer];
	const FVector2f B = Units.Pos2D[Target];
	if (IsDayVisionLimited() && FVector2f::DistSquared(A, B) > FMath::Square(GetDayVisionRadius()))
	{
		return false;
	}
	// 照明可以补足暗处的视距，仍须验证观察者本人到目标的通路。
	if (Environment.IsNightBattle() && !IsWorldPosIlluminated(B))
	{
		const int32 Squad = Units.SquadIndex[Observer];
		const float Radius = Squads.IsValidIndex(Squad) ? GetNightVisionRadius(Squads[Squad]) : GetHeroNightVisionRadius();
		if (Radius <= 0 || FVector2f::DistSquared(A, B) > FMath::Square(Radius))
		{
			return false;
		}
	}
	if (EnvironmentSimulator.MayHaveSmoke() && FWSFWeatherSystem::IsSightBlockedBySmoke(
		BattleField, EnvironmentSimulator.GetElementCells(), A, B))
	{
		return false;
	}
	constexpr uint8 Mask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Vision);
	if (!ObstacleField.HasActiveShapeLayers(Mask))
	{
		return true;
	}
	// 眼线采用双方所在地表上的同一观察高度，与较低的平射出膛点分离。
	// 阵营情报允许隔棱线抛射，地形仍由弹道扫掠检测；这里只处理带视野通道的三维形状。
	constexpr float EyeHeight = 150.0f;
	FWSFSpatialRayHit3D Hit;
	return !ObstacleField.RaycastShapes3D({A.X, A.Y, SampleSurfaceHeight(A) + EyeHeight},
		{B.X, B.Y, SampleSurfaceHeight(B) + EyeHeight}, Mask, Hit);
}

bool FWSFBattleSimulation::IsPositionVisibleToFaction(FVector2f Position, FWSFFactionId Observer) const
{
	const bool bLimitedDay = IsDayVisionLimited();
	if (!bLimitedDay && IsWorldPosIlluminated(Position))
	{
		return true;
	}
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.FactionId == Observer && Squad.AliveCount > 0
			&& (bLimitedDay || Squad.NightVisionRadius > 0.0f)
			&& FVector2f::DistSquared(Position, Squad.AnchorPos2D)
				<= FMath::Square(bLimitedDay ? GetDayVisionRadius() : GetNightVisionRadius(Squad)))
		{
			return true;
		}
	}
	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.FactionId == Observer && Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex]
			&& FVector2f::DistSquared(Position, Units.Pos2D[Hero.UnitSoAIndex])
				<= FMath::Square(bLimitedDay ? GetDayVisionRadius() : GetHeroNightVisionRadius()))
		{
			return true;
		}
	}
	return false;
}

void FWSFBattleSimulation::RefreshVisibility(bool bForce)
{
	++VisibilityRevision;
	const bool bNight = Environment.IsNightBattle();
	bool bRebuild = bForce || bNight != bLightGridAtNight || CellLight.Num() != BattleField.GetNumCells()
		|| (bNight && (LightTerrainRevision != TerrainRenderRevision
			|| CachedLightSourceRevision != EnvironmentSimulator.GetLightSourceRevision()));

	// 按单位顺序比对光源快照。未移动的军团、同一帧的多次查询均不重复铺光。
	int32 TorchCount = 0;
	if (bNight)
	{
		for (int32 Index = 0; Index < Units.NumUnits; ++Index)
		{
			if (!Units.bAlive[Index] || !Units.bCarriesTorch[Index])
			{
				continue;
			}
			if (!TorchPositions.IsValidIndex(TorchCount))
			{
				TorchPositions.Add(Units.Pos2D[Index]);
				bRebuild = true;
			}
			else if (TorchPositions[TorchCount] != Units.Pos2D[Index])
			{
				TorchPositions[TorchCount] = Units.Pos2D[Index];
				bRebuild = true;
			}
			++TorchCount;
		}
	}
	if (TorchCount != TorchPositions.Num())
	{
		TorchPositions.SetNum(TorchCount, EAllowShrinking::No);
		bRebuild = true;
	}
	if (bRebuild)
	{
		FWSFWeatherSystem::BuildIlluminationGrid(BattleField, EnvironmentSimulator.GetElementCells(), Environment,
			TorchPositions, StaticLightRadiusCells, TorchRadiusCm, CellLight);
		LightTerrainRevision = TerrainRenderRevision;
		CachedLightSourceRevision = EnvironmentSimulator.GetLightSourceRevision();
		bLightGridAtNight = bNight;
	}

	// 批量完成可见性更新后再做索敌，避免前面的方阵读到后面方阵上一帧的标志。
	for (FWSFSquadRuntime& Squad : Squads)
	{
		const FWSFFactionId Observer = Squad.FactionId == LeftFactionId ? RightFactionId : LeftFactionId;
		const bool bWasVisible = Squad.bVisibleToEnemy;
		Squad.bVisibleToEnemy = Squad.AliveCount > 0 && IsPositionVisibleToFaction(Squad.AnchorPos2D, Observer);
		if (Squad.AliveCount > 0 && !Squad.bVisibleToEnemy)
		{
			for (int32 Index : Squad.MemberUnitIndices)
			{
				if (Units.bAlive[Index] && IsPositionVisibleToFaction(Units.Pos2D[Index], Observer))
				{
					Squad.bVisibleToEnemy = true;
					break;
				}
			}
		}
		bReviewFlowGoals |= bWasVisible != Squad.bVisibleToEnemy;
	}
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		const FWSFFactionId Observer = Hero.FactionId == LeftFactionId ? RightFactionId : LeftFactionId;
		const bool bVisible = Units.bAlive[Hero.UnitSoAIndex]
			&& IsPositionVisibleToFaction(Units.Pos2D[Hero.UnitSoAIndex], Observer);
		bReviewFlowGoals |= Hero.bVisibleToEnemy != bVisible;
		Hero.bVisibleToEnemy = bVisible;
	}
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

void FWSFBattleSimulation::StepEnvironmentAutomata(float EnvDt)
{
	if (!BattleField.IsValidGrid())
	{
		return;
	}

	const float DownwindBoost = ActiveRuleConfig ? ActiveRuleConfig->DownwindFireSpreadBoost : 2.5f;
	const FWSFEnvironmentStepResult StepResult = EnvironmentSimulator.Step5Hz(
		BattleField,
		Environment,
		TerrainPalette,
		EnvironmentRandomStream,
		DownwindBoost);

	if (StepResult.bVisualChanged)
	{
		++TerrainRenderRevision;
	}
	if (StepResult.bTopologyChanged)
	{
		bFlowFieldsDirty = true;
	}

	// 周期灼烧与即时反应共用环境伤亡结算。灼烧沿用每队至少十人的士气折算基数。
	const float EnvStepScale = EnvDt / WSFBattleSimInternal::EnvAutomataIntervalSeconds;

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		const FIntPoint UnitCell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
		if (!BattleField.IsValidCell(UnitCell))
		{
			continue;
		}

		const FWSFCellElementState& CellElem = GetCellElement(UnitCell);
		if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire)
			&& CellElem.RemainingTicks > 0)
		{
			const float IntensityRatio = static_cast<float>(CellElem.Intensity) / 255.0f;
			const float BurnDamage = (3.5f + 2.5f * IntensityRatio) * EnvStepScale;
			const int32 SqIdx = Units.SquadIndex[UnitIdx];
			const float Scale = Squads.IsValidIndex(SqIdx) ? 1.0f / FMath::Max(10, Squads[SqIdx].InitialCount) : 0.0f;
			ApplyEnvironmentImpact(UnitIdx, BurnDamage, 0.95f * EnvStepScale * Scale);
		}
	}
}

void FWSFBattleSimulation::ResolveReactionEvents()
{
	if (ReactionEvents.IsEmpty())
	{
		return;
	}

	// 反应可在移动前后触发，直接读取当前位置，不依赖上一帧空间哈希。
	// 单位按稳定下标结算；友军和敌军共用地表规则，队伍士气按受影响人数占初始编制的比例扣减。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}
		const FIntPoint Cell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
		if (!BattleField.IsValidCell(Cell))
		{
			continue;
		}
		const int32 Index = BattleField.GetCellIndex(Cell.X, Cell.Y);
		const int32 Slot = Algo::LowerBoundBy(ReactionEvents, Index, &FWSFElementReactionEvent::CellIndex);
		if (ReactionEvents.IsValidIndex(Slot) && ReactionEvents[Slot].CellIndex == Index)
		{
			const FWSFElementReactionEvent& Event = ReactionEvents[Slot];
			const int32 SqIdx = Units.SquadIndex[UnitIdx];
			const int32 Count = Squads.IsValidIndex(SqIdx) ? FMath::Max(1, Squads[SqIdx].InitialCount) : 1;
			ApplyEnvironmentImpact(UnitIdx, Event.InstantDamage, Event.MoraleShock / Count);
		}
	}
	ReactionEvents.Reset();
}

void FWSFBattleSimulation::ApplyEnvironmentImpact(int32 UnitIdx, float Damage, float MoraleLoss)
{
	const int32 SqIdx = Units.SquadIndex[UnitIdx];
	if (Squads.IsValidIndex(SqIdx))
	{
		Squads[SqIdx].CurrentMorale = FMath::Max(0.0f, Squads[SqIdx].CurrentMorale - MoraleLoss);
	}
	if (Damage <= 0.0f)
	{
		return;
	}
	Units.Health[UnitIdx] -= Damage;
	Units.HitFlashTimer[UnitIdx] = FMath::Max(Units.HitFlashTimer[UnitIdx], 0.14f);
	if (Units.Health[UnitIdx] <= 0.0f)
	{
		ResolveUnitDeath(UnitIdx, 1.0f);
	}
}

void FWSFBattleSimulation::GrantCombatRage(FWSFFactionId Faction, float RageAmount)
{
	if (RageAmount <= 0.0f)
	{
		return;
	}

	// 同一步内也可能有武将阵亡。逐次按当前名单入账并封顶，不能在步末合并各次伤害。
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.FactionId == Faction && Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex])
		{
			Hero.CurrentRage = FMath::Min(Hero.MaxRage, Hero.CurrentRage + RageAmount);
		}
	}
}

void FWSFBattleSimulation::ResolveUnitDeath(int32 UnitIdx, float MoraleShockMult, int32 CreditedSquadIndex)
{
	// 技能扣血后还可能触发即时地表反应。若反应已提交这名单位的阵亡，外层不得再次扣减编制和士气。
	if (!Units.bAlive[UnitIdx])
	{
		return;
	}

	// 保留原索引供弹道和战报追溯。主动撤出另有结算规则，不能作为阵亡处理。
	const int32 SqIdx = Units.SquadIndex[UnitIdx];
	Units.Health[UnitIdx] = 0.0f;
	Units.bAlive[UnitIdx] = 0;
	Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
	Units.AnimState[UnitIdx] = EWSFUnitAnimState::Dead;
	Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;

	if (Squads.IsValidIndex(CreditedSquadIndex))
	{
		++Squads[CreditedSquadIndex].KillCount;
	}

	if (Squads.IsValidIndex(SqIdx))
	{
		const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[SqIdx].InitialCount));
		Squads[SqIdx].AliveCount = FMath::Max(0, Squads[SqIdx].AliveCount - 1);
		Squads[SqIdx].CurrentMorale = FMath::Max(0.0f, Squads[SqIdx].CurrentMorale - 58.0f * MoraleShockMult * InvInitialSize);
	}
	else if (Units.bIsHero[UnitIdx] != 0)
	{
		const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 24.0f;
		const FWSFFactionId FallenFaction = Units.FactionId[UnitIdx];
		for (FWSFSquadRuntime& AlliedSquad : Squads)
		{
			if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
			{
				AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
			}
		}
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

void FWSFBattleSimulation::SandboxSetTimeOfDayNormalized(float NewTimeOfDayNormalized)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::WrapNormalized(NewTimeOfDayNormalized);
	// 切换时辰时重算当前天气对应的视距，不改写调试面板手动指定的风力、温度和湿度。
	FWSFBattleEnvironmentState Preview = Environment;
	Preview.GlobalVisionMultiplier = Preview.IsNightBattle() ? 0.45f : 1.0f;
	FWSFWeatherSystem::ApplyWeatherTagTransition(Preview, Environment.WeatherTag);
	Environment.GlobalVisionMultiplier = Preview.GlobalVisionMultiplier;
	RefreshVisibility();
}

void FWSFBattleSimulation::SandboxSetWeatherAndWind(
	FGameplayTag WeatherTag,
	FVector2f WindDir,
	float WindStrength,
	float Wetness,
	float Coldness)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	FWSFWeatherSystem::ApplyWeatherTagTransition(Environment, WeatherTag);
	Environment.WindDirection = WindDir.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : WindDir.GetSafeNormal();
	Environment.WindStrength = FMath::Clamp(WindStrength, 0.0f, 1.0f);
	Environment.AmbientWetness = FMath::Clamp(Wetness, 0.0f, 1.0f);
	Environment.AmbientColdness = FMath::Clamp(Coldness, 0.0f, 1.0f);
	RefreshVisibility();
}

FWSFSquadId FWSFBattleSimulation::SpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& InTroopRow)
{
	if (!WSFBattleSimInternal::ValidateTroopBehavior(InTroopRow))
	{
		return FWSFSquadId::Invalid();
	}
	// 同局增援不能用同一行名传入另一份行为。无行名的匿名增援按各自的兵种配置校验。
	if (!Snapshot.TroopRowName.IsNone() && Squads.ContainsByPredicate([&](const FWSFSquadRuntime& Existing)
	{
		return Existing.TroopRowName == Snapshot.TroopRowName
			&& Existing.BehaviorProfile.Get() != InTroopRow.BehaviorProfile.Get();
	}))
	{
		return FWSFSquadId::Invalid();
	}
	return SpawnPreparedSquad(Snapshot, InTroopRow, {});
}

FWSFSquadId FWSFBattleSimulation::SpawnPreparedSquad(const FWSFSquadSpawnSnapshot& Snapshot,
	const FWSFTroopTableRow& InTroopRow, TArray<FVector2f> PreparedOffsets)
{
	const bool bInitial = CurrentPhase == EWSFBattlePhase::EnvironmentSetup;
	if ((!bInitial && CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::CombatActive)
		|| !Snapshot.FactionId.IsValid() || (Snapshot.FactionId != LeftFactionId && Snapshot.FactionId != RightFactionId)
		|| Snapshot.InitialSoldierCount < 1 || Snapshot.InitialSoldierCount > MAX_int32 - Units.NumUnits
		|| Snapshot.DeployOffset2D.ContainsNaN() || !FMath::IsFinite(Snapshot.InitialFacingYaw))
	{
		return FWSFSquadId::Invalid();
	}

	// 初始化已经预留全部显式编号。增援失败时既不占用编号，也不推进战局随机流。
	const auto IsTaken = [this](FWSFSquadId Id)
	{
		return Squads.ContainsByPredicate([Id](const FWSFSquadRuntime& Existing)
		{
			return Existing.SquadId == Id;
		});
	};
	FWSFSquadId AssignedId = Snapshot.SquadId;
	if (!AssignedId.IsValid())
	{
		int32 Serial = NextDynamicSquadSerial;
		while (IsTaken(FWSFSquadId(Serial)))
		{
			++Serial;
		}
		AssignedId = FWSFSquadId(Serial);
	}
	else if (!bInitial && IsTaken(AssignedId))
	{
		return FWSFSquadId::Invalid();
	}

	FWSFTroopTableRow TroopRow = InTroopRow;
	TroopRow.NormalizeParameters();
	FWSFSquadRuntime Candidate;
	Candidate.SquadId = AssignedId;
	Candidate.FactionId = Snapshot.FactionId;
	Candidate.TroopRowName = Snapshot.TroopRowName;
	Candidate.DisplayName = TroopRow.DisplayName.IsEmpty()
		? FText::FromName(Snapshot.TroopRowName.IsNone() ? FName(TEXT("Squad")) : Snapshot.TroopRowName)
		: TroopRow.DisplayName;
	Candidate.BehaviorProfile = Cast<UWSFBehaviorProfile>(TroopRow.BehaviorProfile.Get());
	Candidate.BaseCapabilities.Initialize(TroopRow);
	Candidate.bExplicitCapabilities = TroopRow.bOverrideCapabilities || TroopRow.bUseAttackModes;
	if (TroopRow.bUseAttackModes)
	{
		Candidate.AttackModes = TroopRow.AttackModes;
		for (const auto& Mode : Candidate.AttackModes)
		{
			Candidate.MaxWeaponRange = FMath::Max(Candidate.MaxWeaponRange, Mode.Range);
		}
		Candidate.bUnarmed = Candidate.AttackModes.IsEmpty();
	}
	Candidate.TroopCategoryTag = TroopRow.TroopCategoryTag;
	Candidate.MovementTypeTag = TroopRow.MovementTypeTag;
	Candidate.Formation = Snapshot.InitialFormation;
	Candidate.TrajectoryType = TroopRow.TrajectoryType;
	Candidate.ProjectileSpeed = TroopRow.ProjectileSpeed;
	// 同时保留移动介质和兵种标签，供代价查询与克制匹配。通行组和成员不再自行猜测物理类型。
	using EPhysics = WSFBattleSimInternal::ETroopPhysicsTag;
	const auto MovePhysics = WSFBattleSimInternal::ClassifyTroopPhysics(TroopRow.MovementTypeTag, true);
	const auto CategoryPhysics = WSFBattleSimInternal::ClassifyTroopPhysics(TroopRow.TroopCategoryTag, false);
	Candidate.bIsMountedCavalry = TroopRow.bIsMountedCavalry
		|| MovePhysics == EPhysics::Mounted || CategoryPhysics == EPhysics::Mounted;
	Candidate.bIsHeavySiege = TroopRow.bIsHeavySiege
		|| MovePhysics == EPhysics::Siege || CategoryPhysics == EPhysics::Siege;
	if (MovePhysics == EPhysics::Unmapped || CategoryPhysics == EPhysics::Unmapped)
	{
		// 自定义标签允许只表达地表代价或克制关系。用详细日志排查旧项目，避免正常局反复告警。
		UE_LOG(LogWSFBattle, Verbose, TEXT("兵种 %s 含未映射的物理标签，移动 %s，类别 %s。最终骑乘 %d，重型攻城 %d，特殊类型请显式配表"),
			*Candidate.TroopRowName.ToString(), *TroopRow.MovementTypeTag.ToString(), *TroopRow.TroopCategoryTag.ToString(),
			Candidate.bIsMountedCavalry, Candidate.bIsHeavySiege);
	}
	Candidate.AnchorPos2D = Snapshot.DeployOffset2D;
	Candidate.TargetAnchorPos2D = Snapshot.DeployOffset2D;
	Candidate.FacingRad = FMath::DegreesToRadians(Snapshot.InitialFacingYaw);
	Candidate.MaxMorale = TroopRow.BaseMorale;
	Candidate.CurrentMorale = Candidate.MaxMorale;
	Candidate.bIsRouting = false;
	Candidate.bIsBracing = false;
	Candidate.bVisibleToEnemy = true;
	Candidate.InitialCount = Snapshot.InitialSoldierCount;
	Candidate.AliveCount = Candidate.InitialCount;
	Candidate.KillCount = 0;
	Candidate.TargetEnemySquadIndex = INDEX_NONE;
	Candidate.BaseSlotSpacing = TroopRow.FormationSlotSpacing;
	Candidate.NightVisionRadius = TroopRow.NightVisionRadius;
	Candidate.CounterBonusTargets = TroopRow.CounterBonusTargets;

	auto& Defaults = Candidate.SoldierDefaults;
	Defaults.Radius = TroopRow.CollisionRadius;
	Defaults.Mass = TroopRow.UnitMass;
	Defaults.BraceMultiplier = TroopRow.BracingMassMultiplier;
	Defaults.ChargeMultiplier = TroopRow.ChargeBonusMultiplier;
	Defaults.MoveSpeed = TroopRow.MoveSpeed;
	Defaults.MaxAngularSpeed = FMath::DegreesToRadians(TroopRow.MaxAngularSpeed);
	Defaults.AngularAcceleration = FMath::DegreesToRadians(TroopRow.AngularAcceleration);
	Defaults.AttackArcCos = WSFFloatMath::CosRad(FMath::DegreesToRadians(TroopRow.AttackArcDegrees * 0.5f));
	Defaults.MaxHealth = TroopRow.MaxHealth;
	Defaults.AttackDamage = TroopRow.AttackDamage;
	Defaults.Armor = TroopRow.Armor;
	// 同一军团只在建制时展开一次防区。零度禁用，整圆覆盖所有有效来向。
	const auto DefenseCos = [](float Arc)
	{
		if (Arc <= 0.0f)
		{
			return 2.0f;
		}
		return Arc >= 360.0f ? -1.0f : WSFFloatMath::CosRad(FMath::DegreesToRadians(Arc * 0.5f));
	};
	Defaults.FrontDefenseCos = DefenseCos(TroopRow.FrontDefenseArcDegrees);
	Defaults.RearDefenseCos = DefenseCos(TroopRow.RearDefenseArcDegrees);
	Defaults.FlankDamageMultiplier = TroopRow.FlankDamageMultiplier;
	Defaults.RearDamageMultiplier = TroopRow.RearDamageMultiplier;
	Defaults.FlankMoraleShockMultiplier = TroopRow.FlankMoraleShockMultiplier;
	Defaults.RearMoraleShockMultiplier = TroopRow.RearMoraleShockMultiplier;
	Defaults.AttackRange = TroopRow.AttackRange;
	Defaults.AttackInterval = TroopRow.AttackInterval;
	Defaults.bCarriesTorch = TroopRow.bCarriesTorchAtNight;

	Candidate.MemberUnitIndices.Reserve(Candidate.InitialCount);
	const bool bVerified = !PreparedOffsets.IsEmpty();
	if (bVerified)
	{
		Candidate.LocalSlotOffsets = MoveTemp(PreparedOffsets);
	}
	else
	{
		Candidate.RebuildFormationSlots();
	}

	// 首帧即满足边界净空，避免大体积单位以非法起点进入连续运动裁剪而卡死。
	const float UnitRadius = TroopRow.CollisionRadius;
	const float MaxClimb = TroopRow.MaxWalkableSlopeDegrees < 0.0f
		? WSFBattleSimInternal::DefaultMaxClimbDelta
		: FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(TroopRow.MaxWalkableSlopeDegrees, BattleField.CellSize);
	float SinFacing = 0.0f;
	float CosFacing = 1.0f;
	WSFFloatMath::SinCosRad(Candidate.FacingRad, SinFacing, CosFacing);
	const auto SlotPosition = [&Candidate, CosFacing, SinFacing](int32 Slot)
	{
		return Candidate.AnchorPos2D
			+ WSFBattleSimInternal::RotateVector2D(Candidate.LocalSlotOffsets[Slot], CosFacing, SinFacing);
	};

	// 增援按请求位置逐槽检查，不将越界成员挤到同一个边界点。先用临时代价视图，
	// 全队通过后再注册导航组，避免失败请求分配持久流场或留下半支部队。
	TArray<FVector2f> ValidatedPositions;
	if (!bInitial)
	{
		EnvironmentSimulator.RefreshHazardCosts(BattleField);
		TArray<float, TInlineAllocator<16>> TraversalCosts;
		TArray<float, TInlineAllocator<16>> ClimbScales;
		for (const UWSFTerrainProfile* Profile : TerrainPalette)
		{
			TraversalCosts.Add(Profile ? Profile->GetTraversalCostForMoveType(TroopRow.MovementTypeTag) : 1.0f);
			ClimbScales.Add(Profile ? FMath::Max(0.0f, Profile->MaxClimbScale) : 1.0f);
		}
		FWSFNavTerrainCostProfile Costs;
		Costs.PaletteTraversalCosts = TraversalCosts;
		Costs.PaletteMaxClimbScales = ClimbScales;
		Costs.ExternalCellCostPenalties = EnvironmentSimulator.GetCellHazardCosts();
		FWSFMovementBodySpec Body;
		Body.Radius = UnitRadius;
		Body.MaxClimbHeightDelta = MaxClimb;
		Body.TerrainCostProfile = &Costs;
		ValidatedPositions.Reserve(Candidate.InitialCount);
		for (int32 Slot = 0; Slot < Candidate.InitialCount; ++Slot)
		{
			const FVector2f Pos = SlotPosition(Slot);
			if (!CanOccupySlot(Pos, Body))
			{
				return FWSFSquadId::Invalid();
			}
			ValidatedPositions.Add(Pos);
		}
		if (HasSlotOverlap(ValidatedPositions, UnitRadius))
		{
			return FWSFSquadId::Invalid();
		}
		if (!Snapshot.SquadId.IsValid())
		{
			NextDynamicSquadSerial = AssignedId.Value + 1;
		}
	}

	const float Margin = FMath::Max(45.0f, UnitRadius);
	const FVector2f FieldMin = BattleField.Origin2D + FVector2f(Margin, Margin);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(
		FMath::Max(Margin, BattleField.GridWidth * BattleField.CellSize - Margin),
		FMath::Max(Margin, BattleField.GridHeight * BattleField.CellSize - Margin));
	const int32 NewSquadIndex = Squads.Add(MoveTemp(Candidate));
	FWSFSquadRuntime& Squad = Squads[NewSquadIndex];
	Squad.NavigationGroup = RegisterNavigationGroup(TroopRow.MovementTypeTag, MaxClimb, UnitRadius);

	for (int32 SlotIdx = 0; SlotIdx < Squad.InitialCount; ++SlotIdx)
	{
		FVector2f SpawnPos;
		if (bInitial)
		{
			// 严格部署已按实际半径检查整队边界。只有兼容旧宿主快照时才逐兵内缩。
			SpawnPos = Squad.AnchorPos2D
				+ WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx], CosFacing, SinFacing);
			if (!bVerified)
			{
				SpawnPos.X = FMath::Clamp(SpawnPos.X, FieldMin.X, FieldMax.X);
				SpawnPos.Y = FMath::Clamp(SpawnPos.Y, FieldMin.Y, FieldMax.Y);
			}
		}
		else
		{
			SpawnPos = ValidatedPositions[SlotIdx];
		}

		SpawnSoldier(NewSquadIndex, SlotIdx, SpawnPos);
	}

	if (!bInitial && SpatialHash.IsInitialized())
	{
		SpatialHash.ReserveAgents(Units.NumUnits + 128, Units.NumUnits + 128);
		SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	}
	bFlowFieldsDirty = true;

	if (CurrentPhase != EWSFBattlePhase::EnvironmentSetup)
	{
		RefreshVisibility();
	}
	return AssignedId;
}

void FWSFBattleSimulation::SpawnSoldier(int32 SquadIndex, int32 Slot, FVector2f Position)
{
	auto& Squad = Squads[SquadIndex];
	const auto& Defaults = Squad.SoldierDefaults;
	const int32 Unit = Units.AllocateUnit();
	UnitCountdowns.AddDefaulted();
	Squad.MemberUnitIndices.Add(Unit);
	Units.PrevPos2D[Unit] = Position;
	Units.Pos2D[Unit] = Position;
	Units.FacingRad[Unit] = Squad.FacingRad;
	Units.Radius[Unit] = Defaults.Radius;
	Units.BaseMass[Unit] = Defaults.Mass;
	Units.BracingMassMult[Unit] = Defaults.BraceMultiplier;
	Units.ChargeBonusMult[Unit] = Defaults.ChargeMultiplier;
	Units.MoveSpeed[Unit] = Defaults.MoveSpeed;
	Units.MaxAngularSpeed[Unit] = Defaults.MaxAngularSpeed;
	Units.AngularAcceleration[Unit] = Defaults.AngularAcceleration;
	Units.AttackArcCos[Unit] = Defaults.AttackArcCos;

	Units.MaxHealth[Unit] = Defaults.MaxHealth;
	Units.Health[Unit] = Defaults.MaxHealth;
	Units.AttackDamage[Unit] = Defaults.AttackDamage;
	Units.Armor[Unit] = Defaults.Armor;
	Units.AttackRange[Unit] = Defaults.AttackRange;
	Units.AttackInterval[Unit] = Defaults.AttackInterval;
	Units.AttackCooldown[Unit] = RandomStream.RandRangeFloat(0.0f, Defaults.AttackInterval * 0.35f);

	Units.SquadIndex[Unit] = SquadIndex;
	Units.SlotIndexInSquad[Unit] = Slot;
	Units.FactionId[Unit] = Squad.FactionId;
	Units.bCarriesTorch[Unit] = Defaults.bCarriesTorch ? 1 : 0;
}

bool FWSFBattleSimulation::FindReinforcementPositions(const FWSFSquadRuntime& Squad, int32 Count, TArray<FVector2f>& Positions)
{
	FWSFNavTerrainCostProfile Costs;
	const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
	const float Diameter = Body.Radius * 2.0f;
	const float Step = Diameter + 1.0f;

	// 先向队尾展开，再检查两侧和前方。只沿本兵种可以直接走通的短段扩展，不能隔墙或跨崖召入。
	// 同一批已预留的点也可作为下一层起点，单人队因此能一次接收多名援兵。
	float Sin, Cos;
	WSFFloatMath::SinCosRad(Squad.FacingRad, Sin, Cos);
	const FVector2f Back(-Cos, -Sin);
	const FVector2f Side(-Sin, Cos);
	const float Diagonal = Step / FMath::Sqrt(2.0f);
	const FVector2f Offsets[] = {
		Back * Step, (Back + Side) * Diagonal, (Back - Side) * Diagonal, Side * Step,
		-Side * Step, (Side - Back) * Diagonal, -(Side + Back) * Diagonal, -Back * Step
	};
	const auto Expand = [&](FVector2f Origin)
	{
		for (const auto& Offset : Offsets)
		{
			const FVector2f Point = Origin + Offset;
			if (Positions.ContainsByPredicate([&](FVector2f Other)
				{
					return FVector2f::DistSquared(Other, Point) < FMath::Square(Diameter);
				})
				|| !CanOccupySlot(Point, Body)
				|| !ObstacleField.IsCorridorClear(BattleField, Origin, Point, Body))
			{
				continue;
			}
			Positions.Add(Point);
			if (Positions.Num() == Count)
			{
				return true;
			}
		}
		return false;
	};

	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (Units.bAlive[Unit] && Expand(Units.Pos2D[Unit]))
		{
			return true;
		}
	}
	for (int32 I = 0; I < Positions.Num(); ++I)
	{
		if (Expand(Positions[I]))
		{
			return true;
		}
	}
	return false;
}

bool FWSFBattleSimulation::ChangeSquadStrength(FWSFSquadId Id, int32 Delta, FString& OutError)
{
	OutError.Reset();
	const int32 Index = Squads.IndexOfByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
	if (!CanChangeTactics() || Index == INDEX_NONE || Delta == 0 || Delta > MAX_int32 - 256 - Units.NumUnits)
	{
		OutError = TEXT("当前阶段、军团或增减人数无效");
		return false;
	}

	auto& Squad = Squads[Index];
	if (Squad.AliveCount <= 0 || Delta <= -Squad.AliveCount)
	{
		OutError = TEXT("须保留至少一名在场成员");
		return false;
	}
	const int32 GroupIndex = Squad.TacticalGroup;
	if (Delta > 0)
	{
		// 先按场地总面积排除不可能容纳的请求，再为当前编制试排。整个预检阶段不分配单位、不消耗随机数。
		const double Radius = Squad.SoldierDefaults.Radius;
		const double Area = static_cast<double>(BattleField.GetNumCells()) * FMath::Square(static_cast<double>(BattleField.CellSize));
		if ((Squad.AliveCount + Delta) * UE_DOUBLE_PI * Radius * Radius > Area)
		{
			OutError = TEXT("场地无法容纳请求的增援人数");
			return false;
		}
		PrepareMarchNavigation();
		if (GroupIndex != INDEX_NONE)
		{
			TArray<TArray<FVector2f>> Slots;
			if (!BuildGroupSlots(TacticalGroups[GroupIndex], Slots, OutError, Index, Delta))
			{
				return false;
			}
		}
		else if (const auto* Order = GetSquadMarch(Id))
		{
			auto Candidate = Squad;
			Candidate.AliveCount += Delta;
			Candidate.RebuildFormationSlots();
			FWSFSquadMarch Preview;
			if (!BuildSquadMarch(Candidate, Order->GetGoal(), Preview, true, &OutError))
			{
				return false;
			}
		}

		TArray<FVector2f> Positions;
		if (!FindReinforcementPositions(Squad, Delta, Positions))
		{
			OutError = TEXT("队伍附近没有足够的可达空位");
			return false;
		}
		for (const FVector2f& Position : Positions)
		{
			SpawnSoldier(Index, Squad.AliveCount, Position);
			++Squad.AliveCount;
		}
		Squad.InitialCount += Delta;
		if (GroupIndex != INDEX_NONE)
		{
			TacticalUnits.SetNum(Units.NumUnits);
		}
		SpatialHash.ReserveAgents(Units.NumUnits + 128, Units.NumUnits + 128);
		SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	}
	else
	{
		// 不移除编制记录，也不复用阵亡者的单位索引。即使最后一名队员刚被任为领袖也要跳过。
		const int32 Leader = GroupIndex == INDEX_NONE ? INDEX_NONE : TacticalGroups[GroupIndex].Leader;
		int32 Remaining = -Delta;
		for (int32 I = Squad.MemberUnitIndices.Num() - 1; I >= 0 && Remaining > 0; --I)
		{
			const int32 Unit = Squad.MemberUnitIndices[I];
			if (Units.bAlive[Unit] && Unit != Leader)
			{
				ResolveUnitDeath(Unit, 1.0f);
				--Remaining;
			}
		}
	}

	// 自然减员后可能恰好补回原人数。即使数量相同，也须把原路径上的死者换成新成员。
	const FVector2f Target = Squad.TargetAnchorPos2D;
	Squad.LocalSlotOffsets.Reset();
	RefreshDeploymentSlots(Squad);
	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		// 战中即使没有定点行军令，也不能把架阵或追击锚点改到新重心。
		Squad.TargetAnchorPos2D = Target;
	}
	UpdateOwnedMarches();
	bFlowFieldsDirty = true;
	RefreshVisibility();
	UpdateTacticalOrders(0.0f, CurrentPhase == EWSFBattlePhase::CombatActive, MarchOrders);
	return true;
}

void FWSFBattleSimulation::ApplySurfaceElementCircle(
	FVector2f Center2D,
	float Radius,
	EWSFBuiltinElementType Element,
	int32 DurationTicks,
	FGameplayTag SourceTag)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	if (!EnvironmentSimulator.Toggles.bEnableElements)
	{
		return;
	}

	EnvironmentSimulator.EnsureSized(BattleField.GetNumCells());
	ReactionEvents.Reset();
	if (EnvironmentSimulator.ElementalSolver.ApplySurfaceElementCircle(
		BattleField,
		EnvironmentSimulator.GetWaterDepthCells(),
		EnvironmentSimulator.GetElementCellsMutable(),
		Center2D,
		Radius,
		Element,
		DurationTicks,
		ReactionMatrix,
		TerrainPalette,
		EnvironmentSimulator.GetElementalStepParams(), &ReactionEvents, SourceTag))
	{
		// 先结算本次地表反应再刷新通行代价，逻辑步外的操作还需立即更新视野。
		ResolveReactionEvents();
		EnvironmentSimulator.RefreshHazardCosts(BattleField);
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		if (!bInFixedTick)
		{
			RefreshVisibility();
		}
	}
}

void FWSFBattleSimulation::DeformTerrainCircle(FVector2f Center2D, float Radius, float HeightDelta)
{
	DeformTerrainCircles(MakeArrayView(&Center2D, 1), Radius, HeightDelta);
}

bool FWSFBattleSimulation::DeformTerrainCircles(TConstArrayView<FVector2f> Centers, float Radius, float HeightDelta)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement || !EnvironmentSimulator.Toggles.bEnableTerrainDeform
		|| !FMath::IsFinite(Radius) || !FMath::IsFinite(HeightDelta) || Radius <= 0.0f)
	{
		return false;
	}
	for (const auto& Center : Centers)
	{
		if (Center.ContainsNaN()) { return false; }
	}
	// 按顺序累计重叠区域。即使前面的落点已生效，也要继续处理剩余落点。
	bool bChanged = false;
	for (const auto& Center : Centers)
	{
		bChanged |= EnvironmentSimulator.TerrainDeformSolver.ApplyCraterOrMound(BattleField, Center, Radius, HeightDelta);
	}
	if (bChanged)
	{
		// 高度改变会影响相邻格的坡度屏障，导航与表现必须使用同一份新地形。
		ObstacleField.RebuildFromField(BattleField, /*MinSlopeBarrierHeightStep=*/0.0f);
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
	}
	return bChanged;
}

void FWSFBattleSimulation::BreachObstacleRect(FVector2f WorldMin, FVector2f WorldMax)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	if (!EnvironmentSimulator.Toggles.bEnableTerrainDeform)
	{
		return;
	}

	const FVector2f ActualMin(FMath::Min(WorldMin.X, WorldMax.X), FMath::Min(WorldMin.Y, WorldMax.Y));
	const FVector2f ActualMax(FMath::Max(WorldMin.X, WorldMax.X), FMath::Max(WorldMin.Y, WorldMax.Y));

	bool bAnyChanged = EnvironmentSimulator.SetWaterDamRect(BattleField, ActualMin, ActualMax, false);

	// 清除与决堤/破障矩形重叠且带有战局可破坏通道位（Custom0）的三维形状障碍
	TArray<FWSFObstacleId, TInlineAllocator<16>> ShapesToRemove;
	ObstacleField.ForEachObstacle([&](FWSFObstacleId Handle, const FWSFObstacleShape25D& Shape)
	{
		if (!Shape.bEnabled)
		{
			return;
		}
		if ((Shape.CollisionLayerMask & WSFBattleSimInternal::DestructibleObstacleLayerBit) == 0)
		{
			return;
		}
		FVector2f ShapeMin, ShapeMax;
		Shape.ComputeWorldAABB2D(ShapeMin, ShapeMax);
		if (ShapeMax.X >= ActualMin.X && ShapeMin.X <= ActualMax.X
			&& ShapeMax.Y >= ActualMin.Y && ShapeMin.Y <= ActualMax.Y)
		{
			ShapesToRemove.Add(Handle);
		}
	});

	for (const FWSFObstacleId Handle : ShapesToRemove)
	{
		bAnyChanged |= ObstacleField.RemoveObstacle(BattleField, Handle);
	}

	if (bAnyChanged)
	{
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
	}
}

bool FWSFBattleSimulation::IsCellBlockedForGround(int32 CellX, int32 CellY) const
{
	if (!BattleField.IsValidCell(CellX, CellY))
	{
		return true;
	}

	const int32 CellIdx = BattleField.GetCellIndex(CellX, CellY);
	const FWSFCellElementState& Elem = EnvironmentSimulator.GetCellElement(CellIdx);
	if (Elem.HasHydraulicStructure())
	{
		return true;
	}
	if (EnvironmentSimulator.IsCellDeepLiquidWater(CellIdx))
	{
		return true;
	}
	if (ObstacleField.IsCellCenterBlockedByShapes(
		BattleField, CellX, CellY, 0.0f, 0.0f, 180.0f, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)))
	{
		return true;
	}
	return false;
}

void FWSFBattleSimulation::EvaluatePhaseTransitions(float FixedDt)
{
	(void)FixedDt;

	int32 LeftTotalAlive = 0;
	int32 LeftFightingAlive = 0;
	int32 RightTotalAlive = 0;
	int32 RightFightingAlive = 0;

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float ExitDepth = FMath::Min(260.0f, WorldWidth * 0.25f);
	bool bLeftWithdrew = false;
	bool bRightWithdrew = false;
	bool bChanged = false;

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		const bool bLeft = Units.FactionId[UnitIdx] == LeftFactionId;
		bool& bWithdrew = bLeft ? bLeftWithdrew : bRightWithdrew;
		if (!Units.bAlive[UnitIdx])
		{
			bWithdrew |= Units.bWithdrawn[UnitIdx] != 0;
			continue;
		}

		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		const float Distance = bLeft ? Units.Pos2D[UnitIdx].X - BattleField.Origin2D.X
			: BattleField.Origin2D.X + WorldWidth - Units.Pos2D[UnitIdx].X;
		// 鸣金撤出按个人越线提交。移出在场集合后不再阻塞后排，也不能因改令返回战场。
		if (CurrentPhase == EWSFBattlePhase::CombatActive && Distance <= ExitDepth
			&& (bLeft ? LeftMacroCommand : RightMacroCommand) == EWSFMacroCommandType::SoundRetreat)
		{
			Units.bWithdrawn[UnitIdx] = 1;
			Units.bAlive[UnitIdx] = 0;
			Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
			Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
			if (Squads.IsValidIndex(SqIdx))
			{
				--Squads[SqIdx].AliveCount;
			}
			bWithdrew = true;
			bChanged = true;
			continue;
		}
		++(bLeft ? LeftTotalAlive : RightTotalAlive);
		if (!Squads.IsValidIndex(SqIdx) || !Squads[SqIdx].bIsRouting)
		{
			++(bLeft ? LeftFightingAlive : RightFightingAlive);
		}
	}
	if (bChanged)
	{
		RefreshVisibility();
	}

	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		const bool bLeftDefeated = (LeftTotalAlive == 0) || (LeftFightingAlive == 0);
		const bool bRightDefeated = (RightTotalAlive == 0) || (RightFightingAlive == 0);

		// 同一步内双方都失去战力时直接判为两败俱伤，避免遍历顺序决定胜方。
		if (bLeftDefeated && bRightDefeated)
		{
			BuildSettlementResult(FWSFFactionId::Invalid(), EWSFBattleEndReason::MutualDefeat);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "MutualExhaustionBanner", "两军俱败，平局"), 3.0f);
			return;
		}

		if (bLeftDefeated || bRightDefeated)
		{
			const FWSFFactionId Winner = bLeftDefeated ? RightFactionId : LeftFactionId;
			const int32 LoserRemainingUnits = bLeftDefeated ? LeftTotalAlive : RightTotalAlive;
			const float PursuitDuration = ActiveRuleConfig ? ActiveRuleConfig->PursuitPhaseDurationSeconds : 10.0f;

			FinalResult.WinnerFactionId = Winner;
			for (FWSFSquadRuntime& Squad : Squads)
			{
				if (Squad.FactionId != Winner && Squad.AliveCount > 0)
				{
					Squad.bIsRouting = true;
					Squad.bIsBracing = false;
				}
			}

			// 只有败方仍有人在场且规则开放追击时才延后结算，胜方在进入追击前已经确定。
			if (LoserRemainingUnits > 0 && PursuitDuration > KINDA_SMALL_NUMBER)
			{
				CurrentPhase = EWSFBattlePhase::Pursuit;
				PursuitElapsedSeconds = 0.0f;
				AnnounceBanner(NSLOCTEXT("WSFBattle", "PursuitPhaseBanner", "一方溃败，进入追击"), 2.8f);
			}
			else
			{
				const bool bEliminated = LoserRemainingUnits == 0 && !(bLeftDefeated ? bLeftWithdrew : bRightWithdrew);
				BuildSettlementResult(Winner, bEliminated ? EWSFBattleEndReason::Elimination : EWSFBattleEndReason::Rout);
				CurrentPhase = EWSFBattlePhase::Settlement;
				AnnounceBanner(NSLOCTEXT("WSFBattle", "DecisiveVictoryBanner", "胜负已分"), 3.0f);
			}
			return;
		}

		// 先处理本步胜负，再检查时限，避免最后一个逻辑步产生的胜负被超时覆盖。
		const float MaxBattleDuration = ActiveRuleConfig ? ActiveRuleConfig->MaxBattleDurationSeconds : 90.0f;
		if (!bUnlimitedCombat && ElapsedCombatSeconds >= MaxBattleDuration)
		{
			BuildSettlementResult(FWSFFactionId::Invalid(), EWSFBattleEndReason::Timeout);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleTimeoutBanner", "时限已至，平局"), 3.0f);
		}
	}
	else if (CurrentPhase == EWSFBattlePhase::Pursuit)
	{
		const FWSFFactionId Winner = FinalResult.WinnerFactionId;
		const int32 LoserAlive = (Winner == LeftFactionId) ? RightTotalAlive : LeftTotalAlive;
		const float PursuitDuration = ActiveRuleConfig ? ActiveRuleConfig->PursuitPhaseDurationSeconds : 10.0f;

		if (LoserAlive == 0 || PursuitElapsedSeconds >= PursuitDuration)
		{
			BuildSettlementResult(Winner, EWSFBattleEndReason::PursuitEnded);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleSettledBanner", "追击结束，鸣金收兵"), 3.0f);
		}
	}
}

void FWSFBattleSimulation::BuildSettlementResult(FWSFFactionId WinnerId, EWSFBattleEndReason Reason)
{
	FinalResult = FWSFBattleResult();
	FinalResult.EndReason = Reason;
	FinalResult.WinnerFactionId = WinnerId;
	FinalResult.bIsDrawTimeout = Reason == EWSFBattleEndReason::Timeout;
	FinalResult.ElapsedBattleSeconds = GetElapsedCombatSeconds();
	FinalResult.SquadOutcomes.Reserve(Squads.Num());

	for (const FWSFSquadRuntime& Squad : Squads)
	{
		int32 LiveSoldiers = 0;
		int32 OverrunCaptives = 0;
		const bool bIsDefeatedSide = (WinnerId.IsValid() && Squad.FactionId != WinnerId);

		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (Units.bWithdrawn[UnitIdx])
			{
				++LiveSoldiers;
				continue;
			}
			if (Units.bAlive[UnitIdx])
			{
				++LiveSoldiers;
				if (bIsDefeatedSide && Squad.bIsRouting)
				{
					QueryNeighborScratch.Reset();
					// 同一名溃兵只计俘一次，附近存在多名胜方单位也不重复扣减。
					SpatialHash.QueryRadius(Units.Pos2D[UnitIdx], 280.0f, Units.Pos2D, QueryNeighborScratch, UnitIdx);
					for (int32 NeighborIdx : QueryNeighborScratch)
					{
						if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] == WinnerId
							&& ObstacleField.CanInteractLocally(BattleField, Units.Pos2D[UnitIdx], Units.Pos2D[NeighborIdx]))
						{
							++OverrunCaptives;
							break;
						}
					}
				}
			}
		}

		FWSFSquadBattleOutcome Outcome;
		Outcome.SquadId = Squad.SquadId;
		Outcome.CapturedCount = FMath::Clamp(OverrunCaptives, 0, LiveSoldiers);
		Outcome.SurvivingCount = FMath::Max(0, LiveSoldiers - Outcome.CapturedCount);
		Outcome.KilledCount = FMath::Max(0, Squad.InitialCount - LiveSoldiers);
		Outcome.bRouted = Squad.bIsRouting;
		FinalResult.SquadOutcomes.Add(Outcome);
	}

	if (WinnerId.IsValid())
	{
		for (const FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == WinnerId
				|| (Units.bWithdrawn.IsValidIndex(Hero.UnitSoAIndex) && Units.bWithdrawn[Hero.UnitSoAIndex]))
			{
				continue;
			}

			const bool bHeroFallen = !Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex];
			const bool bHeroEncircled = !bHeroFallen && CountSurroundingEnemies(Hero.UnitSoAIndex) >= 4;
			if (bHeroFallen || bHeroEncircled)
			{
				FinalResult.CapturedHeroCandidates.AddUnique(Hero.HeroId);
			}
		}
	}
}

float FWSFBattleSimulation::GetRemainingCombatSeconds() const
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return 0.0f;
	}
	if (CurrentPhase == EWSFBattlePhase::Pursuit)
	{
		const float PursuitCap = ActiveRuleConfig ? ActiveRuleConfig->PursuitPhaseDurationSeconds : 10.0f;
		return FMath::Max(0.0f, PursuitCap - static_cast<float>(PursuitElapsedSeconds));
	}
	if (bUnlimitedCombat)
	{
		return -1.0f;
	}
	const float MaxDuration = ActiveRuleConfig ? ActiveRuleConfig->MaxBattleDurationSeconds : 90.0f;
	return FMath::Max(0.0f, MaxDuration - GetElapsedCombatSeconds());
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

int32 FWSFBattleSimulation::GetTotalAliveSoldiers(FWSFFactionId FactionId) const
{
	// 这里统计战后存活口径。安全撤出的士兵仍然存活，但不再参与战场上的近邻查询。
	int32 Total = 0;
	for (int32 Idx = 0; Idx < Units.NumUnits; ++Idx)
	{
		if ((Units.bAlive[Idx] || Units.bWithdrawn[Idx]) && Units.bIsHero[Idx] == 0 && Units.FactionId[Idx] == FactionId)
		{
			++Total;
		}
	}
	return Total;
}

void FWSFBattleSimulation::AnnounceBanner(const FText& Message, float DurationSeconds)
{
	FeelFeedback.LastBannerAnnouncement = Message;
	FeelFeedback.BannerAnnouncementRemainingSeconds = FMath::Max(0.1f, DurationSeconds);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
