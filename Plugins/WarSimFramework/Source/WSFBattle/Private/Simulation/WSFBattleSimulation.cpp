// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

#include "HAL/UnrealMemory.h"
#include "Internationalization/Internationalization.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleSimulation)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


// ============================================================================
// FWSFUnitSoA
// ============================================================================

void FWSFUnitSoA::Reset(int32 ExpectedCapacity)
{
	NumUnits = 0;
	const int32 Cap = FMath::Max(64, ExpectedCapacity);

	PrevPos2D.Reset(Cap);
	Pos2D.Reset(Cap);
	Vel2D.Reset(Cap);
	FacingRad.Reset(Cap);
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
	bIsHero.Reset(Cap);
	bCarriesTorch.Reset(Cap);
}

int32 FWSFUnitSoA::AllocateUnit()
{
	const int32 NewIndex = NumUnits++;

	PrevPos2D.Add(FVector2f::ZeroVector);
	Pos2D.Add(FVector2f::ZeroVector);
	Vel2D.Add(FVector2f::ZeroVector);
	FacingRad.Add(0.0f);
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
	bIsHero.Add(0);
	bCarriesTorch.Add(0);

	return NewIndex;
}

// ============================================================================
// FWSFBattleSimulation Orchestrator
// ============================================================================

FWSFBattleSimulation::FWSFBattleSimulation()
	: OpponentAIDirector(MakeUnique<FWSFDefaultBattleAIDirector>())
{
	NavigationGroups.AddDefaulted();
}

void FWSFBattleSimulation::AddReferencedObjects(FReferenceCollector& Collector)
{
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

void FWSFBattleSimulation::SetOpponentAIDirector(TUniquePtr<IWSFBattleAIDirector> InAIDirector)
{
	OpponentAIDirector = MoveTemp(InAIDirector);
}

void FWSFBattleSimulation::InitializeBattle(
	const FWSFBattleInitContext& InContext,
	const FWSFBattleField25D& InField,
	const TMap<FName, FWSFTroopTableRow>& InTroopTable,
	const TMap<FName, FWSFHeroTableRow>& InHeroTable,
	const UWSFElementReactionMatrix* InReactionMatrix)
{
	CurrentPhase = EWSFBattlePhase::EnvironmentSetup;
	RandomStream.Initialize(InContext.RandomSeed, 1);
	EnvironmentRandomStream.Initialize(InContext.RandomSeed, 2);

	LeftFactionId = InContext.LeftSideFactionId;
	RightFactionId = InContext.RightSideFactionId;
	Environment = InContext.Environment;
	TerrainPalette = InContext.TerrainPalette;
	ReactionMatrix = InReactionMatrix;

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

	int32 ExpectedTotalUnits = InContext.ParticipatingHeroes.Num() + 64;
	for (const FWSFSquadSpawnSnapshot& Snap : InContext.ParticipatingSquads)
	{
		ExpectedTotalUnits += FMath::Max(1, Snap.InitialSoldierCount);
	}

	Units.Reset(ExpectedTotalUnits);
	Squads.Reset(InContext.ParticipatingSquads.Num() + 8);
	Heroes.Reset(InContext.ParticipatingHeroes.Num() + 4);
	Projectiles.Reset(512);
	ActiveSkills.Reset(16);

	LeftMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	RightMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	LeftCommandCooldown = 0.0f;
	RightCommandCooldown = 0.0f;

	ElapsedCombatSeconds = 0.0f;
	PursuitElapsedSeconds = 0.0f;
	EnvironmentStepAccumulator = 0.0f;
	FlowFieldRefreshAccumulator = 0.0f;
	bFlowFieldsDirty = true;
	TerrainRenderRevision = 1;
	NextDynamicSquadSerial = 1000;
	FeelFeedback = FWSFBattleFeelFeedback();
	FinalResult = FWSFBattleResult();

	// Configure spatial hash and pre-size flow-field & 5Hz environment solver buffers for zero hot-path allocations
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const float HashCellSize = FMath::Max(120.0f, BattleField.CellSize * 1.5f);
	const int32 HashCols = FMath::Max(1, FMath::CeilToInt(WorldWidth / HashCellSize));
	const int32 HashRows = FMath::Max(1, FMath::CeilToInt(WorldHeight / HashCellSize));

	SpatialHash.Initialize(BattleField.Origin2D, HashCellSize, HashCols, HashRows);
	SpatialHash.ReserveAgents(FMath::Max(2048, ExpectedTotalUnits + 256));

	// 第零组供无兵种的武将和默认调试图使用。重开时必须清除旧场景的流场与代价。
	NavigationGroups.Reset();
	NavigationGroups.AddDefaulted();
	RefreshNavigationCosts();
	EnvironmentSimulator.ReserveBuffers(BattleField.GetNumCells());
	EnvironmentSimulator.RefreshHazardCosts(BattleField);
	QueryNeighborScratch.Reserve(128);

	// 1. Spawn all participating troop squads around their DeployOffset2D
	FWSFTroopTableRow FallbackTroopRow;
	FallbackTroopRow.DisplayName = NSLOCTEXT("WSFBattle", "DefaultTroopName", "Vanguard Infantry");

	for (const FWSFSquadSpawnSnapshot& Snapshot : InContext.ParticipatingSquads)
	{
		const FWSFTroopTableRow* FoundTroop = InTroopTable.Find(Snapshot.TroopRowName);
		SpawnSquad(Snapshot, FoundTroop ? *FoundTroop : FallbackTroopRow);
	}

	// 2. Spawn all participating Hero commanders as high-mass hero units (bIsHero = 1)
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);
	const FVector2f FieldCenter = (FieldMin + FieldMax) * 0.5f;

	int32 LeftHeroOrdinal = 0;
	int32 RightHeroOrdinal = 0;

	for (const FWSFHeroInstance& HeroInst : InContext.ParticipatingHeroes)
	{
		const FWSFHeroTableRow* FoundHeroRow = InHeroTable.Find(HeroInst.HeroRowName);
		FWSFHeroTableRow FallbackHeroRow;
		FallbackHeroRow.DisplayName = FText::FromName(HeroInst.HeroRowName.IsNone() ? FName(TEXT("Commander")) : HeroInst.HeroRowName);
		const FWSFHeroTableRow& HeroRow = FoundHeroRow ? *FoundHeroRow : FallbackHeroRow;

		const int32 HeroRuntimeIdx = Heroes.AddDefaulted();
		FWSFHeroBattleRuntime& HeroRuntime = Heroes[HeroRuntimeIdx];
		HeroRuntime.HeroId = HeroInst.HeroId.IsValid() ? HeroInst.HeroId : FWSFHeroId(HeroRuntimeIdx + 1);
		HeroRuntime.FactionId = HeroInst.FactionId;
		HeroRuntime.HeroRowName = HeroInst.HeroRowName;
		HeroRuntime.DisplayName = HeroRow.DisplayName.IsEmpty() ? FallbackHeroRow.DisplayName : HeroRow.DisplayName;
		HeroRuntime.MaxMana = FMath::Max(0.0f, HeroRow.MaxMana);
		HeroRuntime.CurrentMana = HeroRuntime.MaxMana;
		HeroRuntime.MaxRage = FMath::Max(0.0f, HeroRow.MaxRage);
		HeroRuntime.CurrentRage = 0.0f;
		HeroRuntime.SurroundPenaltyThreshold = FMath::Max(1, HeroRow.SurroundPenaltyUnitThreshold);
		HeroRuntime.SurroundingEnemyCount = 0;
		HeroRuntime.CurrentSurroundSpeedRatio = 1.0f;

		// Evaluate hero attributes combining BaseAttributes, level growth, and ActiveModifiers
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
			if (Mod.AttributeTag.IsValid())
			{
				AllAttrTags.Add(Mod.AttributeTag);
			}
		}

		float ExplicitHealth = 0.0f;
		float ExplicitAttack = 0.0f;
		float ExplicitArmor = 0.0f;
		float ExplicitSpeed = 0.0f;
		float ExplicitRange = 0.0f;
		float MartialScore = 0.0f;
		float CommandScore = 0.0f;

		for (const FGameplayTag& AttrTag : AllAttrTags)
		{
			const float Val = HeroInst.EvaluateHeroAttribute(AttrTag, HeroRow);
			HeroRuntime.EvaluatedAttributes.SetBaseValue(AttrTag, Val);

			switch (WSFBattleSimInternal::ClassifyHeroAttributeTag(AttrTag))
			{
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::MaxHealth:
				ExplicitHealth = FMath::Max(ExplicitHealth, Val);
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::AttackDamage:
				ExplicitAttack = FMath::Max(ExplicitAttack, Val);
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Armor:
				ExplicitArmor = FMath::Max(ExplicitArmor, Val);
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::MoveSpeed:
				ExplicitSpeed = FMath::Max(ExplicitSpeed, Val);
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::AttackRange:
				ExplicitRange = FMath::Max(ExplicitRange, Val);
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

		// Load skills from InitialSkills (supporting already-loaded assets and synchronous soft-object loads)
		for (const TSoftObjectPtr<UWSFSkillDataAsset>& SoftSkill : HeroRow.InitialSkills)
		{
			UWSFSkillDataAsset* SkillAsset = SoftSkill.Get();
			if (SkillAsset == nullptr && !SoftSkill.ToSoftObjectPath().IsNull())
			{
				SkillAsset = SoftSkill.LoadSynchronous();
			}
			if (SkillAsset != nullptr)
			{
				HeroRuntime.Skills.AddUnique(SkillAsset);
			}
		}
		HeroRuntime.SkillCooldownRemaining.Init(0.0f, HeroRuntime.Skills.Num());
		HeroRuntime.SkillUsesCount.Init(0, HeroRuntime.Skills.Num());

		// Compute hero deployment anchor beside/ahead of allied squads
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

		const float HeroRadius = FMath::Max(25.0f, HeroRow.CollisionRadius);
		HeroSpawnPos.X = FMath::Clamp(HeroSpawnPos.X, FieldMin.X + HeroRadius + 10.0f, FieldMax.X - HeroRadius - 10.0f);
		HeroSpawnPos.Y = FMath::Clamp(HeroSpawnPos.Y, FieldMin.Y + HeroRadius + 10.0f, FieldMax.Y - HeroRadius - 10.0f);

		// Nudge out of any blocked or deep unfrozen water cell if needed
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

		const float LevelScale = 1.0f + static_cast<float>(FMath::Max(0, HeroInst.Level - 1)) * 0.06f;
		const int32 HeroUnitIdx = Units.AllocateUnit();
		HeroRuntime.UnitSoAIndex = HeroUnitIdx;

		Units.PrevPos2D[HeroUnitIdx] = HeroSpawnPos;
		Units.Pos2D[HeroUnitIdx] = HeroSpawnPos;
		Units.Vel2D[HeroUnitIdx] = FVector2f::ZeroVector;
		Units.FacingRad[HeroUnitIdx] = bIsLeftHero ? 0.0f : UE_PI;
		Units.Radius[HeroUnitIdx] = HeroRadius;
		Units.BaseMass[HeroUnitIdx] = FMath::Max(50.0f, HeroRow.HeroMass);
		Units.BracingMassMult[HeroUnitIdx] = 2.2f;
		Units.ChargeBonusMult[HeroUnitIdx] = 1.65f;
		Units.MoveSpeed[HeroUnitIdx] = (ExplicitSpeed > 10.0f) ? ExplicitSpeed : 420.0f;

		const float EvaluatedMaxHP = (ExplicitHealth > 10.0f)
			? ExplicitHealth
			: ((1150.0f + MartialScore * 7.5f + CommandScore * 3.0f) * LevelScale);
		Units.MaxHealth[HeroUnitIdx] = EvaluatedMaxHP;
		Units.Health[HeroUnitIdx] = EvaluatedMaxHP;
		Units.AttackDamage[HeroUnitIdx] = (ExplicitAttack > 1.0f)
			? ExplicitAttack
			: ((52.0f + MartialScore * 0.55f) * LevelScale);
		Units.Armor[HeroUnitIdx] = (ExplicitArmor > 0.1f)
			? ExplicitArmor
			: (18.0f + CommandScore * 0.18f);
		Units.AttackRange[HeroUnitIdx] = (ExplicitRange > 10.0f) ? ExplicitRange : 150.0f;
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

	SpatialHash.Rebuild(Units.Pos2D);
	CurrentPhase = EWSFBattlePhase::PreBattleDeployment;

	TorchPositions.Reserve(ExpectedTotalUnits);
	RefreshVisibility(true);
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

bool FWSFBattleSimulation::IsPositionVisibleToFaction(FVector2f Position, FWSFFactionId Observer) const
{
	if (IsWorldPosIlluminated(Position))
	{
		return true;
	}
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.FactionId == Observer && Squad.AliveCount > 0
			&& FVector2f::DistSquared(Position, Squad.AnchorPos2D) <= FMath::Square(GetNightVisionRadius(Squad)))
		{
			return true;
		}
	}
	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.FactionId == Observer && Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex]
			&& FVector2f::DistSquared(Position, Units.Pos2D[Hero.UnitSoAIndex]) <= FMath::Square(GetHeroNightVisionRadius()))
		{
			return true;
		}
	}
	return false;
}

void FWSFBattleSimulation::RefreshVisibility(bool bForce)
{
	const bool bNight = Environment.IsNightBattle();
	bool bRebuild = bForce || bNight != bLightGridAtNight || CellLight.Num() != BattleField.GetNumCells()
		|| (bNight && LightTerrainRevision != TerrainRenderRevision);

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
		bLightGridAtNight = bNight;
	}

	// 批量完成可见性更新后再做索敌，避免前面的方阵读到后面方阵上一帧的标志。
	for (FWSFSquadRuntime& Squad : Squads)
	{
		const FWSFFactionId Observer = Squad.FactionId == LeftFactionId ? RightFactionId : LeftFactionId;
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
	}
}

bool FWSFBattleSimulation::StartCombat()
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment
		&& CurrentPhase != EWSFBattlePhase::EnvironmentSetup)
	{
		return false;
	}

	RefreshVisibility(true);
	CurrentPhase = EWSFBattlePhase::CombatActive;
	ElapsedCombatSeconds = 0.0f;
	PursuitElapsedSeconds = 0.0f;
	bFlowFieldsDirty = true;

	AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleStartBanner", "Drums of War — Clash Begins!"), 2.5f);
	return true;
}

void FWSFBattleSimulation::StepFixedTick(float FixedDt)
{
	if (FixedDt <= 0.0f || CurrentPhase == EWSFBattlePhase::None || CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}

	// 同一帧中多个命中可能逐格点火，统一在索敌前和结算后更新光照，避免按命中次数重铺整张图。
	TGuardValue<bool> TickGuard(bInFixedTick, true);

	// 1. Snapshot PrevPos2D & PrevPos3D for smooth render interpolation at arbitrary display FPS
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

	// 2. Tick active skill timelines in both PreBattleDeployment and CombatActive
	StepActiveSkillTimelines(FixedDt);

	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment || CurrentPhase == EWSFBattlePhase::EnvironmentSetup)
	{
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

	// 3. Advance battle timers & cooldowns during CombatActive / Pursuit
	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		ElapsedCombatSeconds += FixedDt;
	}
	else if (CurrentPhase == EWSFBattlePhase::Pursuit)
	{
		PursuitElapsedSeconds += FixedDt;
	}

	LeftCommandCooldown = FMath::Max(0.0f, LeftCommandCooldown - FixedDt);
	RightCommandCooldown = FMath::Max(0.0f, RightCommandCooldown - FixedDt);

	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex])
		{
			Hero.CurrentMana = FMath::Min(Hero.MaxMana, Hero.CurrentMana + 1.4f * FixedDt);
			for (float& Cooldown : Hero.SkillCooldownRemaining)
			{
				Cooldown = FMath::Max(0.0f, Cooldown - FixedDt);
			}
		}
	}

	// 4. Rebuild spatial hash at start of logic step
	SpatialHash.Rebuild(Units.Pos2D);

	// 5. 5Hz Natural Physics & Elemental Cellular Automata (delegated to FWSFEnvironmentSimulator)
	EnvironmentStepAccumulator += FixedDt;
	while (EnvironmentStepAccumulator >= WSFBattleSimInternal::EnvAutomataIntervalSeconds)
	{
		EnvironmentStepAccumulator -= WSFBattleSimInternal::EnvAutomataIntervalSeconds;
		StepEnvironmentAutomata(WSFBattleSimInternal::EnvAutomataIntervalSeconds);
	}

	RefreshVisibility();

	// 6. Opponent Tactical AI Director during CombatActive
	if (CurrentPhase == EWSFBattlePhase::CombatActive
		&& OpponentAIDirector.IsValid()
		&& RightFactionId.IsValid())
	{
		OpponentAIDirector->EvaluateAndIssueOrders(*this, RightFactionId, FixedDt);
	}

	// 7. Periodic 2.5D Flow-Field refresh (every 0.5s or when hazards/obstacles change)
	FlowFieldRefreshAccumulator += FixedDt;
	if (bFlowFieldsDirty || FlowFieldRefreshAccumulator >= WSFBattleSimInternal::FlowFieldRefreshIntervalSeconds)
	{
		RebuildSideFlowFields();
		FlowFieldRefreshAccumulator = 0.0f;
		bFlowFieldsDirty = false;
	}

	// 8. Squad tactical movement, morale, and Midnight visibility
	StepSquadTacticsAndMorale(FixedDt);

	// 9. Per-unit steering, slope/terrain modifiers, Hero surround, and SC2 push/charge collision
	StepUnitMovementAndSC2Collision(FixedDt);

	// 10. Refresh spatial hash after final resolved unit positions before combat & projectile raycasts
	SpatialHash.RebuildWithRadii(Units.Pos2D, Units.Radius);

	// 11. Elevation, Midnight Light=Vision targeting, melee strikes, and dual-track 3D projectiles
	// 先按移动后的坐标索敌，战斗结算后立即剔除死亡持炬者，使表现和下一帧 AI 看到相同的光照。
	RefreshVisibility();
	StepUnitCombatAndProjectiles(FixedDt);
	if (Environment.IsNightBattle())
	{
		RefreshVisibility();
	}

	// 12. Evaluate victory, pursuit, or 90s timeout settlement
	EvaluatePhaseTransitions(FixedDt);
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

	// Apply burning cell unit DoT & 1/InitialCount normalized fire morale shock
	const float EnvStepScale = EnvDt / WSFBattleSimInternal::EnvAutomataIntervalSeconds;
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 24.0f;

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
			Units.Health[UnitIdx] -= BurnDamage;
			Units.HitFlashTimer[UnitIdx] = FMath::Max(Units.HitFlashTimer[UnitIdx], 0.14f);

			const int32 SqIdx = Units.SquadIndex[UnitIdx];
			if (Squads.IsValidIndex(SqIdx))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[SqIdx].InitialCount));
				Squads[SqIdx].CurrentMorale = FMath::Max(0.0f, Squads[SqIdx].CurrentMorale - 0.95f * EnvStepScale * InvInitialSize);
			}

			if (Units.Health[UnitIdx] <= 0.0f)
			{
				Units.Health[UnitIdx] = 0.0f;
				Units.bAlive[UnitIdx] = 0;
				Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Dead;
				Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;

				if (Squads.IsValidIndex(SqIdx))
				{
					const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[SqIdx].InitialCount));
					Squads[SqIdx].AliveCount = FMath::Max(0, Squads[SqIdx].AliveCount - 1);
					Squads[SqIdx].CurrentMorale = FMath::Max(0.0f, Squads[SqIdx].CurrentMorale - 58.0f * InvInitialSize);
				}
				else if (Units.bIsHero[UnitIdx] != 0)
				{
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

	float& CooldownRef = bIsLeft ? LeftCommandCooldown : RightCommandCooldown;
	if (!bIgnoreCooldown && CurrentPhase == EWSFBattlePhase::CombatActive && CooldownRef > KINDA_SMALL_NUMBER)
	{
		return false;
	}

	EWSFMacroCommandType& CmdRef = bIsLeft ? LeftMacroCommand : RightMacroCommand;
	CmdRef = Command;

	if (!bIgnoreCooldown && CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		CooldownRef = ActiveRuleConfig ? ActiveRuleConfig->MacroCommandGlobalCooldown : 3.0f;
	}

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

// ============================================================================
// Live Playtest Sandbox Mutators
// ============================================================================

void FWSFBattleSimulation::SandboxSetTimeOfDayNormalized(float NewTimeOfDayNormalized)
{
	Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::WrapNormalized(NewTimeOfDayNormalized);
	if (Environment.IsNightBattle() && Environment.GlobalVisionMultiplier > 0.65f)
	{
		Environment.GlobalVisionMultiplier = 0.45f;
	}
	else if (!Environment.IsNightBattle() && Environment.GlobalVisionMultiplier < 0.65f)
	{
		Environment.GlobalVisionMultiplier = 1.0f;
	}
	RefreshVisibility();
}

void FWSFBattleSimulation::SandboxSetWeatherAndWind(
	FGameplayTag WeatherTag,
	FVector2f WindDir,
	float WindStrength,
	float Wetness,
	float Coldness)
{
	Environment.WeatherTag = WeatherTag;
	Environment.WindDirection = WindDir.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : WindDir.GetSafeNormal();
	Environment.WindStrength = FMath::Clamp(WindStrength, 0.0f, 1.0f);
	Environment.AmbientWetness = FMath::Clamp(Wetness, 0.0f, 1.0f);
	Environment.AmbientColdness = FMath::Clamp(Coldness, 0.0f, 1.0f);
}

FWSFSquadId FWSFBattleSimulation::SpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& TroopRow)
{
	FWSFSquadId AssignedId = Snapshot.SquadId;
	bool bIdCollision = !AssignedId.IsValid();
	if (!bIdCollision)
	{
		for (const FWSFSquadRuntime& Existing : Squads)
		{
			if (Existing.SquadId == AssignedId)
			{
				bIdCollision = true;
				break;
			}
		}
	}
	if (bIdCollision)
	{
		AssignedId = FWSFSquadId(NextDynamicSquadSerial++);
	}

	const int32 NewSquadIndex = Squads.AddDefaulted();
	FWSFSquadRuntime& Squad = Squads[NewSquadIndex];
	Squad.SquadId = AssignedId;
	Squad.FactionId = Snapshot.FactionId;
	Squad.TroopRowName = Snapshot.TroopRowName;
	Squad.DisplayName = TroopRow.DisplayName.IsEmpty()
		? FText::FromName(Snapshot.TroopRowName.IsNone() ? FName(TEXT("Squad")) : Snapshot.TroopRowName)
		: TroopRow.DisplayName;
	Squad.TroopCategoryTag = TroopRow.TroopCategoryTag;
	Squad.MovementTypeTag = TroopRow.MovementTypeTag;
	Squad.NavigationGroup = RegisterNavigationGroup(TroopRow);
	Squad.Formation = EWSFFormationType::CloseLine;
	Squad.TrajectoryType = TroopRow.TrajectoryType;
	Squad.ProjectileSpeed = FMath::Max(200.0f, TroopRow.ProjectileSpeed);
	Squad.bIsMountedCavalry = WSFBattleSimInternal::IsMountedCavalryArchetype(
		TroopRow.bIsMountedCavalry,
		TroopRow.MovementTypeTag,
		TroopRow.TroopCategoryTag);
	Squad.bIsHeavySiege = WSFBattleSimInternal::IsHeavySiegeArchetype(
		TroopRow.bIsHeavySiege,
		TroopRow.MovementTypeTag,
		TroopRow.TroopCategoryTag);
	Squad.AnchorPos2D = Snapshot.DeployOffset2D;
	Squad.TargetAnchorPos2D = Snapshot.DeployOffset2D;
	Squad.FacingRad = FMath::DegreesToRadians(Snapshot.InitialFacingYaw);
	Squad.MaxMorale = FMath::Max(10.0f, TroopRow.BaseMorale);
	Squad.CurrentMorale = Squad.MaxMorale;
	Squad.bIsRouting = false;
	Squad.bIsBracing = false;
	Squad.bVisibleToEnemy = true;
	Squad.InitialCount = FMath::Max(1, Snapshot.InitialSoldierCount);
	Squad.AliveCount = Squad.InitialCount;
	Squad.KillCount = 0;
	Squad.TargetEnemySquadIndex = INDEX_NONE;
	Squad.BaseSlotSpacing = FMath::Max(25.0f, TroopRow.FormationSlotSpacing);
	Squad.NightVisionRadius = FMath::Max(100.0f, TroopRow.NightVisionRadius);
	Squad.CounterBonusTargets = TroopRow.CounterBonusTargets;

	Squad.MemberUnitIndices.Reserve(Squad.InitialCount);
	Squad.RebuildFormationSlots();

	// 首帧即满足边界净空，避免大体积单位以非法起点进入连续运动裁剪而卡死。
	const float UnitRadius = FMath::Max(12.0f, TroopRow.CollisionRadius);
	const float Margin = FMath::Max(45.0f, UnitRadius);
	const FVector2f FieldMin = BattleField.Origin2D + FVector2f(Margin, Margin);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(
		FMath::Max(Margin, BattleField.GridWidth * BattleField.CellSize - Margin),
		FMath::Max(Margin, BattleField.GridHeight * BattleField.CellSize - Margin));

	float SinFacing = 0.0f;
	float CosFacing = 1.0f;
	WSFFloatMath::SinCosRad(Squad.FacingRad, SinFacing, CosFacing);

	const float UnitMaxHP = FMath::Max(1.0f, TroopRow.MaxHealth);
	const float UnitAttackInterval = FMath::Max(0.15f, TroopRow.AttackInterval);

	for (int32 SlotIdx = 0; SlotIdx < Squad.InitialCount; ++SlotIdx)
	{
		const int32 UnitIdx = Units.AllocateUnit();
		Squad.MemberUnitIndices.Add(UnitIdx);

		FVector2f SpawnPos = Squad.AnchorPos2D + WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx], CosFacing, SinFacing);
		SpawnPos.X = FMath::Clamp(SpawnPos.X, FieldMin.X, FieldMax.X);
		SpawnPos.Y = FMath::Clamp(SpawnPos.Y, FieldMin.Y, FieldMax.Y);

		Units.PrevPos2D[UnitIdx] = SpawnPos;
		Units.Pos2D[UnitIdx] = SpawnPos;
		Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
		Units.FacingRad[UnitIdx] = Squad.FacingRad;
		Units.Radius[UnitIdx] = UnitRadius;
		Units.BaseMass[UnitIdx] = FMath::Max(5.0f, TroopRow.UnitMass);
		Units.BracingMassMult[UnitIdx] = FMath::Max(1.0f, TroopRow.BracingMassMultiplier);
		Units.ChargeBonusMult[UnitIdx] = FMath::Max(0.5f, TroopRow.ChargeBonusMultiplier);
		Units.MoveSpeed[UnitIdx] = FMath::Max(20.0f, TroopRow.MoveSpeed);

		Units.MaxHealth[UnitIdx] = UnitMaxHP;
		Units.Health[UnitIdx] = UnitMaxHP;
		Units.AttackDamage[UnitIdx] = FMath::Max(0.0f, TroopRow.AttackDamage);
		Units.Armor[UnitIdx] = FMath::Max(0.0f, TroopRow.Armor);
		Units.AttackRange[UnitIdx] = FMath::Max(40.0f, TroopRow.AttackRange);
		Units.AttackInterval[UnitIdx] = UnitAttackInterval;
		Units.AttackCooldown[UnitIdx] = RandomStream.RandRangeFloat(0.0f, UnitAttackInterval * 0.35f);

		Units.SquadIndex[UnitIdx] = NewSquadIndex;
		Units.SlotIndexInSquad[UnitIdx] = SlotIdx;
		Units.HeroRuntimeIndex[UnitIdx] = INDEX_NONE;
		Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
		Units.FactionId[UnitIdx] = Squad.FactionId;
		Units.AnimState[UnitIdx] = EWSFUnitAnimState::Idle;
		Units.bAlive[UnitIdx] = 1;
		Units.bIsHero[UnitIdx] = 0;
		Units.bCarriesTorch[UnitIdx] = TroopRow.bCarriesTorchAtNight ? 1 : 0;
	}

	if (SpatialHash.IsInitialized())
	{
		SpatialHash.ReserveAgents(Units.NumUnits + 128);
		SpatialHash.Rebuild(Units.Pos2D);
	}
	bFlowFieldsDirty = true;

	if (CurrentPhase != EWSFBattlePhase::EnvironmentSetup)
	{
		RefreshVisibility();
	}
	return AssignedId;
}

void FWSFBattleSimulation::ApplySurfaceElementCircle(
	FVector2f Center2D,
	float Radius,
	EWSFBuiltinElementType Element,
	int32 DurationTicks)
{
	if (!EnvironmentSimulator.Toggles.bEnableElements)
	{
		return;
	}

	EnvironmentSimulator.EnsureSized(BattleField.GetNumCells());
	if (EnvironmentSimulator.ElementalSolver.ApplySurfaceElementCircle(
		BattleField,
		EnvironmentSimulator.GetWaterDepthCells(),
		EnvironmentSimulator.GetElementCellsMutable(),
		Center2D,
		Radius,
		Element,
		DurationTicks,
		ReactionMatrix,
		TerrainPalette))
	{
		EnvironmentSimulator.RefreshHazardCosts(BattleField, WSFBattleSimInternal::DeepWaterImpassableDepth, 1.0f, false);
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
	if (!EnvironmentSimulator.Toggles.bEnableTerrainDeform)
	{
		return;
	}

	if (EnvironmentSimulator.TerrainDeformSolver.ApplyCraterOrMound(BattleField, Center2D, Radius, HeightDelta))
	{
		ObstacleField.RebuildFromField(BattleField, /*MinSlopeBarrierHeightStep=*/0.0f);
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
	}
}

void FWSFBattleSimulation::BreachObstacleRect(FVector2f WorldMin, FVector2f WorldMax)
{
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
	if (EnvironmentSimulator.IsCellDeepLiquidWater(CellIdx, WSFBattleSimInternal::DeepWaterImpassableDepth))
	{
		return true;
	}
	if (ObstacleField.IsCellCenterBlockedByShapes(BattleField, CellX, CellY, 0.0f, 0.0f, 180.0f, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)))
	{
		return true;
	}
	return false;
}

// ============================================================================
// Lifecycle Settlement & Read-Only Accessors
// ============================================================================

void FWSFBattleSimulation::EvaluatePhaseTransitions(float FixedDt)
{
	(void)FixedDt;

	int32 LeftTotalAlive = 0;
	int32 LeftFightingAlive = 0;
	int32 RightTotalAlive = 0;
	int32 RightFightingAlive = 0;

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float LeftRetreatBoundaryX = BattleField.Origin2D.X + 260.0f;
	const float RightRetreatBoundaryX = BattleField.Origin2D.X + WorldWidth - 260.0f;

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		const FWSFFactionId UnitFaction = Units.FactionId[UnitIdx];
		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		const bool bInRoutingSquad = Squads.IsValidIndex(SqIdx) && Squads[SqIdx].bIsRouting;

		if (UnitFaction == LeftFactionId)
		{
			++LeftTotalAlive;
			const bool bCompletedRetreat = (LeftMacroCommand == EWSFMacroCommandType::SoundRetreat)
				&& (Units.Pos2D[UnitIdx].X <= LeftRetreatBoundaryX);
			if (!bInRoutingSquad && !bCompletedRetreat)
			{
				++LeftFightingAlive;
			}
		}
		else if (UnitFaction == RightFactionId)
		{
			++RightTotalAlive;
			const bool bCompletedRetreat = (RightMacroCommand == EWSFMacroCommandType::SoundRetreat)
				&& (Units.Pos2D[UnitIdx].X >= RightRetreatBoundaryX);
			if (!bInRoutingSquad && !bCompletedRetreat)
			{
				++RightFightingAlive;
			}
		}
	}

	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		const bool bLeftDefeated = (LeftTotalAlive == 0) || (LeftFightingAlive == 0);
		const bool bRightDefeated = (RightTotalAlive == 0) || (RightFightingAlive == 0);

		if (bLeftDefeated && bRightDefeated)
		{
			BuildSettlementResult(FWSFFactionId::Invalid(), true);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "MutualExhaustionBanner", "Mutual Exhaustion — Draw!"), 3.0f);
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

			if (LoserRemainingUnits > 0 && PursuitDuration > KINDA_SMALL_NUMBER)
			{
				CurrentPhase = EWSFBattlePhase::Pursuit;
				PursuitElapsedSeconds = 0.0f;
				AnnounceBanner(NSLOCTEXT("WSFBattle", "PursuitPhaseBanner", "Enemy Army Shattered — Pursuit!"), 2.8f);
			}
			else
			{
				BuildSettlementResult(Winner, false);
				CurrentPhase = EWSFBattlePhase::Settlement;
				AnnounceBanner(NSLOCTEXT("WSFBattle", "DecisiveVictoryBanner", "Decisive Victory!"), 3.0f);
			}
			return;
		}

		const float MaxBattleDuration = ActiveRuleConfig ? ActiveRuleConfig->MaxBattleDurationSeconds : 90.0f;
		if (ElapsedCombatSeconds >= MaxBattleDuration)
		{
			BuildSettlementResult(FWSFFactionId::Invalid(), true);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleTimeoutBanner", "Horns Sound — Stalemate at Dusk!"), 3.0f);
		}
	}
	else if (CurrentPhase == EWSFBattlePhase::Pursuit)
	{
		const FWSFFactionId Winner = FinalResult.WinnerFactionId;
		const int32 LoserAlive = (Winner == LeftFactionId) ? RightTotalAlive : LeftTotalAlive;
		const float PursuitDuration = ActiveRuleConfig ? ActiveRuleConfig->PursuitPhaseDurationSeconds : 10.0f;

		if (LoserAlive == 0 || PursuitElapsedSeconds >= PursuitDuration)
		{
			BuildSettlementResult(Winner, false);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleSettledBanner", "Battle Concluded!"), 3.0f);
		}
	}
}

void FWSFBattleSimulation::BuildSettlementResult(FWSFFactionId WinnerId, bool bTimeoutDraw)
{
	FinalResult = FWSFBattleResult();
	FinalResult.WinnerFactionId = bTimeoutDraw ? FWSFFactionId::Invalid() : WinnerId;
	FinalResult.bIsDrawTimeout = bTimeoutDraw;
	FinalResult.ElapsedBattleSeconds = GetElapsedCombatSeconds();
	FinalResult.SquadOutcomes.Reserve(Squads.Num());

	for (const FWSFSquadRuntime& Squad : Squads)
	{
		int32 LiveSoldiers = 0;
		int32 OverrunCaptives = 0;
		const bool bIsDefeatedSide = (!bTimeoutDraw && WinnerId.IsValid() && Squad.FactionId != WinnerId);

		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[UnitIdx])
			{
				++LiveSoldiers;
				if (bIsDefeatedSide && Squad.bIsRouting)
				{
					QueryNeighborScratch.Reset();
					SpatialHash.QueryRadius(Units.Pos2D[UnitIdx], 280.0f, Units.Pos2D, QueryNeighborScratch, UnitIdx);
					for (int32 NeighborIdx : QueryNeighborScratch)
					{
						if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] == WinnerId)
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

	if (!bTimeoutDraw && WinnerId.IsValid())
	{
		for (const FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == WinnerId)
			{
				continue;
			}

			const bool bHeroFallen = !Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex];
			const bool bHeroEncircled = (Hero.SurroundingEnemyCount >= 4);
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
	int32 Total = 0;
	for (int32 Idx = 0; Idx < Units.NumUnits; ++Idx)
	{
		if (Units.bAlive[Idx] && Units.bIsHero[Idx] == 0 && Units.FactionId[Idx] == FactionId)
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
