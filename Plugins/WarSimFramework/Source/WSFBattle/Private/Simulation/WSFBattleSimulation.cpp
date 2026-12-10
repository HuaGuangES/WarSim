// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "HAL/UnrealMemory.h"
#include "Internationalization/Internationalization.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleSimulation)

namespace WSFBattleSimInternal
{
	static constexpr float DefaultMaxClimbDelta = 150.0f;
	static constexpr float DeepWaterImpassableDepth = 120.0f;
	static constexpr float ProjectileGravityZ = 980.0f;
	static constexpr float EnvAutomataIntervalSeconds = 0.2f; // 5Hz
	static constexpr float FlowFieldRefreshIntervalSeconds = 0.5f;

	FORCEINLINE FVector2f RotateVector2D(const FVector2f& LocalVec, float CosAngle, float SinAngle)
	{
		return FVector2f(
			LocalVec.X * CosAngle - LocalVec.Y * SinAngle,
			LocalVec.X * SinAngle + LocalVec.Y * CosAngle);
	}

	FORCEINLINE FVector2f RotateVector2D(const FVector2f& LocalVec, float AngleRad)
	{
		float SinAngle = 0.0f;
		float CosAngle = 1.0f;
		FMath::SinCos(&SinAngle, &CosAngle, AngleRad);
		return RotateVector2D(LocalVec, CosAngle, SinAngle);
	}

	FORCEINLINE float WrapAngleRad(float AngleRad)
	{
		while (AngleRad > UE_PI)
		{
			AngleRad -= UE_TWO_PI;
		}
		while (AngleRad < -UE_PI)
		{
			AngleRad += UE_TWO_PI;
		}
		return AngleRad;
	}

	FORCEINLINE float InterpAngleRad(float CurrentRad, float TargetRad, float DeltaTime, float InterpSpeed)
	{
		const float Diff = WrapAngleRad(TargetRad - CurrentRad);
		const float Step = FMath::Clamp(DeltaTime * InterpSpeed, 0.0f, 1.0f);
		return WrapAngleRad(CurrentRad + Diff * Step);
	}

	static bool TagContainsKeyword(const FGameplayTag& Tag, const TCHAR* Keyword)
	{
		if (!Tag.IsValid() || Keyword == nullptr)
		{
			return false;
		}
		return Tag.ToString().Contains(Keyword, ESearchCase::IgnoreCase);
	}

	static bool IsCavalrySquad(const FWSFSquadRuntime& Squad)
	{
		return TagContainsKeyword(Squad.MovementTypeTag, TEXT("Cavalry"))
			|| TagContainsKeyword(Squad.MovementTypeTag, TEXT("Mounted"))
			|| TagContainsKeyword(Squad.TroopCategoryTag, TEXT("Cavalry"))
			|| TagContainsKeyword(Squad.TroopCategoryTag, TEXT("Mounted"));
	}

	static bool IsSiegeSquad(const FWSFSquadRuntime& Squad)
	{
		return TagContainsKeyword(Squad.TroopCategoryTag, TEXT("Siege"))
			|| TagContainsKeyword(Squad.TroopCategoryTag, TEXT("Catapult"))
			|| TagContainsKeyword(Squad.TroopCategoryTag, TEXT("Trebuchet"));
	}

	static bool IsPointInSkillShape25D(
		FVector2f Point,
		FVector2f ShapeCenter,
		FVector2f ForwardDir,
		EWSFSkillShape25D Shape,
		FVector2f ExtentsOrRadiusAngle)
	{
		switch (Shape)
		{
		case EWSFSkillShape25D::GlobalField:
			return true;

		case EWSFSkillShape25D::Circle:
		{
			const float Radius = FMath::Max(0.0f, ExtentsOrRadiusAngle.X);
			return FVector2f::DistSquared(Point, ShapeCenter) <= (Radius * Radius);
		}

		case EWSFSkillShape25D::SectorCone:
		{
			const float Radius = FMath::Max(0.0f, ExtentsOrRadiusAngle.X);
			const FVector2f Delta = Point - ShapeCenter;
			const float DistSq = Delta.SizeSquared();
			if (DistSq > (Radius * Radius))
			{
				return false;
			}
			if (DistSq <= KINDA_SMALL_NUMBER)
			{
				return true;
			}
			const float HalfAngleRad = FMath::DegreesToRadians(FMath::Clamp(ExtentsOrRadiusAngle.Y, 1.0f, 180.0f));
			const float CosThreshold = FMath::Cos(HalfAngleRad);
			const FVector2f DirToPoint = Delta / FMath::Sqrt(DistSq);
			return FVector2f::DotProduct(DirToPoint, ForwardDir) >= CosThreshold;
		}

		case EWSFSkillShape25D::OrientedBox:
		{
			const FVector2f Rel = Point - ShapeCenter;
			const FVector2f RightDir(-ForwardDir.Y, ForwardDir.X);
			const float ForwardProj = FMath::Abs(FVector2f::DotProduct(Rel, ForwardDir));
			const float RightProj = FMath::Abs(FVector2f::DotProduct(Rel, RightDir));
			return ForwardProj <= FMath::Max(1.0f, ExtentsOrRadiusAngle.X)
				&& RightProj <= FMath::Max(1.0f, ExtentsOrRadiusAngle.Y);
		}

		default:
			return false;
		}
	}

	static float PointToSegmentDistSq2D(FVector2f Point, FVector2f SegA, FVector2f SegB)
	{
		const FVector2f AB = SegB - SegA;
		const float LenSq = AB.SizeSquared();
		if (LenSq <= KINDA_SMALL_NUMBER)
		{
			return FVector2f::DistSquared(Point, SegA);
		}
		const float T = FMath::Clamp(FVector2f::DotProduct(Point - SegA, AB) / LenSq, 0.0f, 1.0f);
		const FVector2f Closest = SegA + AB * T;
		return FVector2f::DistSquared(Point, Closest);
	}
}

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
	FactionId.Add(FWSFFactionId::Invalid());
	AnimState.Add(EWSFUnitAnimState::Idle);
	bAlive.Add(1);
	bIsHero.Add(0);
	bCarriesTorch.Add(0);

	return NewIndex;
}

// ============================================================================
// FWSFSquadRuntime
// ============================================================================

void FWSFSquadRuntime::RebuildFormationSlots()
{
	const int32 ActiveSlots = FMath::Max3(1, AliveCount, InitialCount);
	const int32 TotalSlotsNeeded = FMath::Max(ActiveSlots, MemberUnitIndices.Num());
	LocalSlotOffsets.Reset(TotalSlotsNeeded);

	const float ClampedBaseSpacing = FMath::Max(25.0f, BaseSlotSpacing);

	if (Formation == EWSFFormationType::CloseLine)
	{
		const float Spacing = 1.0f * ClampedBaseSpacing;
		const int32 Cols = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(static_cast<float>(TotalSlotsNeeded) * 1.8f)));
		const int32 Rows = FMath::DivideAndRoundUp(TotalSlotsNeeded, Cols);
		const float HalfRows = static_cast<float>(Rows - 1) * 0.5f;

		for (int32 SlotIdx = 0; SlotIdx < TotalSlotsNeeded; ++SlotIdx)
		{
			const int32 Row = SlotIdx / Cols;
			const int32 Col = SlotIdx % Cols;
			const int32 ColsInRow = FMath::Min(Cols, TotalSlotsNeeded - Row * Cols);
			const float HalfCols = static_cast<float>(ColsInRow - 1) * 0.5f;

			// Local +X = front rank, Local +Y = right flank
			const float LocalX = (HalfRows - static_cast<float>(Row)) * Spacing;
			const float LocalY = (static_cast<float>(Col) - HalfCols) * Spacing;
			LocalSlotOffsets.Add(FVector2f(LocalX, LocalY));
		}
	}
	else if (Formation == EWSFFormationType::ChargeWedge)
	{
		// V-shaped assault wedge tapering from front tip (+X) backward (-X)
		const float Spacing = 0.95f * ClampedBaseSpacing;
		int32 Remaining = TotalSlotsNeeded;
		int32 Row = 0;
		float SumX = 0.0f;

		while (Remaining > 0)
		{
			const int32 RowCapacity = 2 * Row + 1;
			const int32 ColsInRow = FMath::Min(RowCapacity, Remaining);
			const float HalfCols = static_cast<float>(ColsInRow - 1) * 0.5f;

			for (int32 Col = 0; Col < ColsInRow; ++Col)
			{
				const float LateralIndex = static_cast<float>(Col) - HalfCols;
				const float ChevronSweepBack = FMath::Abs(LateralIndex) * 0.32f * Spacing;
				const float RawX = -static_cast<float>(Row) * Spacing - ChevronSweepBack;
				const float LocalY = LateralIndex * Spacing;
				LocalSlotOffsets.Add(FVector2f(RawX, LocalY));
				SumX += RawX;
			}

			Remaining -= ColsInRow;
			++Row;
		}

		// Center X centroid around 0 so formation switches preserve squad anchor position
		const float MeanX = SumX / static_cast<float>(LocalSlotOffsets.Num());
		for (FVector2f& Offset : LocalSlotOffsets)
		{
			Offset.X -= MeanX;
		}
	}
	else // EWSFFormationType::LooseSkirmish
	{
		// Staggered wide ranks minimizing AoE & parabolic volley casualties
		const float Spacing = 1.45f * ClampedBaseSpacing;
		const int32 Cols = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(static_cast<float>(TotalSlotsNeeded) * 2.1f)));
		const int32 Rows = FMath::DivideAndRoundUp(TotalSlotsNeeded, Cols);
		const float HalfRows = static_cast<float>(Rows - 1) * 0.5f;

		for (int32 SlotIdx = 0; SlotIdx < TotalSlotsNeeded; ++SlotIdx)
		{
			const int32 Row = SlotIdx / Cols;
			const int32 Col = SlotIdx % Cols;
			const int32 ColsInRow = FMath::Min(Cols, TotalSlotsNeeded - Row * Cols);
			const float HalfCols = static_cast<float>(ColsInRow - 1) * 0.5f;
			const float StaggerY = ((Row & 1) != 0) ? (0.45f * Spacing) : (-0.15f * Spacing);

			const float LocalX = (HalfRows - static_cast<float>(Row)) * (Spacing * 0.92f);
			const float LocalY = (static_cast<float>(Col) - HalfCols) * Spacing + StaggerY;
			LocalSlotOffsets.Add(FVector2f(LocalX, LocalY));
		}
	}
}

// ============================================================================
// FWSFBattleSimulation
// ============================================================================

FWSFBattleSimulation::FWSFBattleSimulation() = default;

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

void FWSFBattleSimulation::InitializeBattle(
	const FWSFBattleInitContext& InContext,
	const FWSFBattleField25D& InField,
	const TMap<FName, FWSFTroopTableRow>& InTroopTable,
	const TMap<FName, FWSFHeroTableRow>& InHeroTable,
	const UWSFElementReactionMatrix* InReactionMatrix)
{
	CurrentPhase = EWSFBattlePhase::EnvironmentSetup;
	RandomStream.Initialize(InContext.RandomSeed);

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

	// Configure spatial hash and pre-size flow-field / automata buffers for zero hot-path allocations
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const float HashCellSize = FMath::Max(120.0f, BattleField.CellSize * 1.5f);
	const int32 HashCols = FMath::Max(1, FMath::CeilToInt(WorldWidth / HashCellSize));
	const int32 HashRows = FMath::Max(1, FMath::CeilToInt(WorldHeight / HashCellSize));

	SpatialHash.Initialize(BattleField.Origin2D, HashCellSize, HashCols, HashRows);
	SpatialHash.ReserveAgents(FMath::Max(2048, ExpectedTotalUnits + 256));

	LeftToRightFlowField.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
	RightToLeftFlowField.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
	WaterFloodScratchBuffer.SetNumZeroed(BattleField.GetNumCells());
	EnvAutomataNextElementBuffer.SetNumZeroed(BattleField.GetNumCells());
	QueryNeighborScratch.Reserve(128);

	// 1. Spawn all participating troop squads around their DeployOffset2D
	FWSFTroopTableRow FallbackTroopRow;
	FallbackTroopRow.DisplayName = NSLOCTEXT("WSFBattle", "DefaultTroopName", " Vanguard Infantry");

	for (const FWSFSquadSpawnSnapshot& Snapshot : InContext.ParticipatingSquads)
	{
		const FWSFTroopTableRow* FoundTroop = InTroopTable.Find(Snapshot.TroopRowName);
		SandboxSpawnSquad(Snapshot, FoundTroop ? *FoundTroop : FallbackTroopRow);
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
		for (const TPair<FGameplayTag, float>& Pair : HeroRow.BaseAttributes.BaseValues)
		{
			if (Pair.Key.IsValid())
			{
				AllAttrTags.Add(Pair.Key);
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

			if (WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Health")) || WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("HP")))
			{
				ExplicitHealth = FMath::Max(ExplicitHealth, Val);
			}
			else if (WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("AttackDamage")))
			{
				ExplicitAttack = FMath::Max(ExplicitAttack, Val);
			}
			else if (WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Armor")) || WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Defense")))
			{
				ExplicitArmor = FMath::Max(ExplicitArmor, Val);
			}
			else if (WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("MoveSpeed")) || WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Speed")))
			{
				ExplicitSpeed = FMath::Max(ExplicitSpeed, Val);
			}
			else if (WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("AttackRange")))
			{
				ExplicitRange = FMath::Max(ExplicitRange, Val);
			}
			else if (WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Martial"))
				|| WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Might"))
				|| WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Strength"))
				|| WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Valor")))
			{
				MartialScore = FMath::Max(MartialScore, Val);
			}
			else if (WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Command"))
				|| WSFBattleSimInternal::TagContainsKeyword(AttrTag, TEXT("Leadership")))
			{
				CommandScore = FMath::Max(CommandScore, Val);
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

		// Nudge out of any blocked/deep-water cell if needed
		const FIntPoint SpawnCell = BattleField.WorldToCell(HeroSpawnPos);
		if (BattleField.IsValidCell(SpawnCell))
		{
			const FWSFBattleCell& CellObj = BattleField.GetCell(SpawnCell);
			if (CellObj.IsBlocked() || (CellObj.WaterDepth >= WSFBattleSimInternal::DeepWaterImpassableDepth && !CellObj.ElementState.bFrozenSurface))
			{
				for (int32 SearchR = 1; SearchR <= 8; ++SearchR)
				{
					bool bFoundSafe = false;
					for (int32 DY = -SearchR; DY <= SearchR && !bFoundSafe; ++DY)
					{
						for (int32 DX = -SearchR; DX <= SearchR; ++DX)
						{
							if (BattleField.IsValidCell(SpawnCell.X + DX, SpawnCell.Y + DY))
							{
								const FWSFBattleCell& Candidate = BattleField.GetCell(SpawnCell.X + DX, SpawnCell.Y + DY);
								if (!Candidate.IsBlocked() && (Candidate.WaterDepth < WSFBattleSimInternal::DeepWaterImpassableDepth || Candidate.ElementState.bFrozenSurface))
								{
									HeroSpawnPos = BattleField.CellToWorldCenter(SpawnCell.X + DX, SpawnCell.Y + DY);
									bFoundSafe = true;
									break;
								}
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
		Units.FactionId[HeroUnitIdx] = HeroInst.FactionId;
		Units.AnimState[HeroUnitIdx] = EWSFUnitAnimState::Idle;
		Units.bAlive[HeroUnitIdx] = 1;
		Units.bIsHero[HeroUnitIdx] = 1;
		Units.bCarriesTorch[HeroUnitIdx] = 0;
	}

	SpatialHash.Rebuild(Units.Pos2D);
	CurrentPhase = EWSFBattlePhase::PreBattleDeployment;

	// Update initial visibility flags for night battles
	for (FWSFSquadRuntime& Squad : Squads)
	{
		if (!Environment.IsNightBattle())
		{
			Squad.bVisibleToEnemy = true;
		}
		else
		{
			bool bAnyTorch = false;
			for (int32 MemberIdx : Squad.MemberUnitIndices)
			{
				if (Units.bAlive[MemberIdx] && Units.bCarriesTorch[MemberIdx] != 0)
				{
					bAnyTorch = true;
					break;
				}
			}
			Squad.bVisibleToEnemy = bAnyTorch || BattleField.IsWorldPosIlluminated(Squad.AnchorPos2D, true, 6.0f);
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

	// 1. Snapshot PrevPos2D for smooth render interpolation at arbitrary display FPS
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

	// Tick active skill timelines in both PreBattleDeployment and CombatActive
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
		return;
	}

	// 2. Advance battle timers & cooldowns during CombatActive / Pursuit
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

	// 3. Rebuild spatial hash at start of logic step
	SpatialHash.Rebuild(Units.Pos2D);

	// 4. 5Hz Physical & Elemental Cellular Automata (every 0.2s)
	EnvironmentStepAccumulator += FixedDt;
	while (EnvironmentStepAccumulator >= WSFBattleSimInternal::EnvAutomataIntervalSeconds)
	{
		EnvironmentStepAccumulator -= WSFBattleSimInternal::EnvAutomataIntervalSeconds;
		StepEnvironmentAutomata(WSFBattleSimInternal::EnvAutomataIntervalSeconds);
	}

	// 5. Lightweight Opponent Tactical AI Director for RightFactionId during CombatActive
	if (CurrentPhase == EWSFBattlePhase::CombatActive && RightFactionId.IsValid())
	{
		const int32 LeftAlive = GetTotalAliveSoldiers(LeftFactionId);
		const int32 RightAlive = GetTotalAliveSoldiers(RightFactionId);

		float MinFrontlineDistSq = MAX_FLT;
		int32 RightActiveSquads = 0;
		for (const FWSFSquadRuntime& RSquad : Squads)
		{
			if (RSquad.FactionId != RightFactionId || RSquad.AliveCount <= 0 || RSquad.bIsRouting)
			{
				continue;
			}
			++RightActiveSquads;
			for (const FWSFSquadRuntime& LSquad : Squads)
			{
				if (LSquad.FactionId == LeftFactionId && LSquad.AliveCount > 0)
				{
					MinFrontlineDistSq = FMath::Min(MinFrontlineDistSq, FVector2f::DistSquared(RSquad.AnchorPos2D, LSquad.AnchorPos2D));
				}
			}
		}

		// Macro command decision when off cooldown
		if (RightCommandCooldown <= 0.0f && RightActiveSquads > 0 && MinFrontlineDistSq < MAX_FLT)
		{
			const float FrontlineDist = FMath::Sqrt(MinFrontlineDistSq);
			EWSFMacroCommandType DesiredAICmd = RightMacroCommand;

			if (ElapsedCombatSeconds < 14.0f && RightAlive < FMath::RoundToInt(static_cast<float>(LeftAlive) * 0.82f) && FrontlineDist > 420.0f)
			{
				DesiredAICmd = EWSFMacroCommandType::HoldAndBrace;
			}
			else if (FrontlineDist < 550.0f && RightAlive >= FMath::RoundToInt(static_cast<float>(LeftAlive) * 0.65f))
			{
				DesiredAICmd = EWSFMacroCommandType::AllOutCharge;
			}
			else if (RightActiveSquads >= 3 && FrontlineDist >= 550.0f && FrontlineDist < 1350.0f && ElapsedCombatSeconds > 8.0f)
			{
				DesiredAICmd = EWSFMacroCommandType::FlankManeuver;
			}
			else if (FrontlineDist >= 550.0f && RightMacroCommand == EWSFMacroCommandType::HoldAndBrace && ElapsedCombatSeconds >= 14.0f)
			{
				DesiredAICmd = EWSFMacroCommandType::AdvanceAndEngage;
			}

			if (DesiredAICmd != RightMacroCommand)
			{
				IssueMacroCommand(RightFactionId, DesiredAICmd, false);
			}
		}

		// Check if an alive enemy Hero has a high-value cluster in range for an active skill (after initial 12s engagement buildup & staggered pacing)
		if (ElapsedCombatSeconds >= 12.0f && ActiveSkills.IsEmpty())
		{
			bool bAICastSkillThisTick = false;
			for (const FWSFHeroBattleRuntime& Hero : Heroes)
			{
				if (bAICastSkillThisTick || Hero.FactionId != RightFactionId || !Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
				{
					continue;
				}

			const FVector2f HeroPos = Units.Pos2D[Hero.UnitSoAIndex];
			for (int32 SlotIdx = 0; SlotIdx < Hero.Skills.Num(); ++SlotIdx)
			{
				const UWSFSkillDataAsset* Skill = Hero.Skills[SlotIdx];
				if (Skill == nullptr || !CanCastHeroSkill(Hero.HeroId, SlotIdx, nullptr))
				{
					continue;
				}

				const float EffectiveCastRange = (Skill->CastRange > 10.0f) ? Skill->CastRange : 320.0f;
				const float CastRangeSq = EffectiveCastRange * EffectiveCastRange;

				FVector2f BestClusterPos = HeroPos;
				int32 BestClusterWeight = 0;

				for (const FWSFSquadRuntime& EnemySquad : Squads)
				{
					if (EnemySquad.FactionId == RightFactionId || EnemySquad.AliveCount < 6 || !EnemySquad.bVisibleToEnemy)
					{
						continue;
					}
					if (FVector2f::DistSquared(HeroPos, EnemySquad.AnchorPos2D) <= CastRangeSq)
					{
						if (EnemySquad.AliveCount > BestClusterWeight)
						{
							BestClusterWeight = EnemySquad.AliveCount;
							BestClusterPos = EnemySquad.AnchorPos2D;
						}
					}
				}

				// Also consider enemy hero duel range
				if (BestClusterWeight == 0)
				{
					for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
					{
						if (EnemyHero.FactionId != RightFactionId
							&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
							&& Units.bAlive[EnemyHero.UnitSoAIndex])
						{
							const FVector2f EnemyHeroPos = Units.Pos2D[EnemyHero.UnitSoAIndex];
							if (FVector2f::DistSquared(HeroPos, EnemyHeroPos) <= CastRangeSq)
							{
								BestClusterWeight = 10;
								BestClusterPos = EnemyHeroPos;
								break;
							}
						}
					}
				}

				if (BestClusterWeight >= 12)
				{
					if (TryCastHeroSkill(Hero.HeroId, SlotIdx, BestClusterPos, nullptr))
					{
						bAICastSkillThisTick = true;
						break;
					}
				}
			}
			}
		}
	}

	// 6. Periodic 2.5D Flow-Field refresh (every 0.5s or when hazards/obstacles change)
	FlowFieldRefreshAccumulator += FixedDt;
	if (bFlowFieldsDirty || FlowFieldRefreshAccumulator >= WSFBattleSimInternal::FlowFieldRefreshIntervalSeconds)
	{
		RebuildSideFlowFields();
		FlowFieldRefreshAccumulator = 0.0f;
		bFlowFieldsDirty = false;
	}

	// 7. Squad tactical movement, morale, and night visibility
	StepSquadTacticsAndMorale(FixedDt);

	// 8. Per-unit steering, slope/terrain modifiers, Hero surround, and SC2 push/charge collision
	StepUnitMovementAndSC2Collision(FixedDt);

	// 9. Refresh spatial hash after final resolved unit positions before combat & projectile raycasts
	SpatialHash.Rebuild(Units.Pos2D);

	// 10. Elevation, Midnight Light=Vision targeting, melee strikes, and dual-track 3D projectiles
	StepUnitCombatAndProjectiles(FixedDt);

	// 11. Evaluate victory, pursuit, or 90s timeout settlement
	EvaluatePhaseTransitions(FixedDt);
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

bool FWSFBattleSimulation::SetSquadDeploymentPosition(FWSFSquadId SquadId, FVector2f NewWorldPos2D)
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::EnvironmentSetup)
	{
		return false;
	}

	FWSFSquadRuntime* TargetSquad = nullptr;
	for (FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.SquadId == SquadId)
		{
			TargetSquad = &Squad;
			break;
		}
	}
	if (TargetSquad == nullptr)
	{
		return false;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D + FVector2f(80.0f, 80.0f);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth - 80.0f, WorldHeight - 80.0f);

	// Enforce faction deployment zones (Left: 0..42% width; Right: 58..100% width) so clicking enemy half doesn't teleport squads.
	float ZoneMinX = FieldMin.X;
	float ZoneMaxX = FMath::Max(FieldMin.X, FieldMax.X);
	if (TargetSquad->FactionId == LeftFactionId)
	{
		const float LeftBoundaryX = BattleField.Origin2D.X + WorldWidth * 0.42f;
		if (NewWorldPos2D.X > LeftBoundaryX + BattleField.CellSize * 0.5f)
		{
			return false;
		}
		ZoneMaxX = FMath::Clamp(LeftBoundaryX, FieldMin.X, ZoneMaxX);
	}
	else if (TargetSquad->FactionId == RightFactionId)
	{
		const float RightBoundaryX = BattleField.Origin2D.X + WorldWidth * 0.58f;
		if (NewWorldPos2D.X < RightBoundaryX - BattleField.CellSize * 0.5f)
		{
			return false;
		}
		ZoneMinX = FMath::Clamp(RightBoundaryX, FieldMin.X, ZoneMaxX);
	}

	const FVector2f ClampedAnchor(
		FMath::Clamp(NewWorldPos2D.X, ZoneMinX, ZoneMaxX),
		FMath::Clamp(NewWorldPos2D.Y, FieldMin.Y, FMath::Max(FieldMin.Y, FieldMax.Y)));

	if (BattleField.IsValidGrid())
	{
		const FIntPoint TargetCellCoord = BattleField.WorldToCell(ClampedAnchor);
		if (BattleField.IsValidCell(TargetCellCoord))
		{
			const FWSFBattleCell& TargetCell = BattleField.GetCell(TargetCellCoord);
			if (TargetCell.IsBlocked()
				|| (TargetCell.WaterDepth >= WSFBattleSimInternal::DeepWaterImpassableDepth && !TargetCell.ElementState.bFrozenSurface))
			{
				return false;
			}
		}
	}

	TargetSquad->AnchorPos2D = ClampedAnchor;
	TargetSquad->TargetAnchorPos2D = ClampedAnchor;
	TargetSquad->RebuildFormationSlots();

	float SinFacing = 0.0f;
	float CosFacing = 1.0f;
	FMath::SinCos(&SinFacing, &CosFacing, TargetSquad->FacingRad);

	for (int32 MemberOrdinal = 0; MemberOrdinal < TargetSquad->MemberUnitIndices.Num(); ++MemberOrdinal)
	{
		const int32 UnitIdx = TargetSquad->MemberUnitIndices[MemberOrdinal];
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		const int32 SlotIdx = FMath::Clamp(Units.SlotIndexInSquad[UnitIdx], 0, TargetSquad->LocalSlotOffsets.Num() - 1);
		FVector2f MemberPos = ClampedAnchor + WSFBattleSimInternal::RotateVector2D(TargetSquad->LocalSlotOffsets[SlotIdx], CosFacing, SinFacing);
		MemberPos.X = FMath::Clamp(MemberPos.X, FieldMin.X, FMath::Max(FieldMin.X, FieldMax.X));
		MemberPos.Y = FMath::Clamp(MemberPos.Y, FieldMin.Y, FMath::Max(FieldMin.Y, FieldMax.Y));

		Units.Pos2D[UnitIdx] = MemberPos;
		Units.PrevPos2D[UnitIdx] = MemberPos;
		Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
	}

	SpatialHash.Rebuild(Units.Pos2D);
	return true;
}

bool FWSFBattleSimulation::SetSquadFormation(FWSFSquadId SquadId, EWSFFormationType NewFormation)
{
	if (CurrentPhase == EWSFBattlePhase::None || CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return false;
	}

	FWSFSquadRuntime* TargetSquad = nullptr;
	for (FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.SquadId == SquadId)
		{
			TargetSquad = &Squad;
			break;
		}
	}
	if (TargetSquad == nullptr || TargetSquad->bIsRouting || TargetSquad->AliveCount <= 0)
	{
		return false;
	}

	TargetSquad->Formation = NewFormation;

	// Compact alive member slot assignments so ranks stay tight
	int32 CompactSlot = 0;
	for (int32 UnitIdx : TargetSquad->MemberUnitIndices)
	{
		if (Units.bAlive[UnitIdx])
		{
			Units.SlotIndexInSquad[UnitIdx] = CompactSlot++;
		}
	}
	TargetSquad->AliveCount = CompactSlot;
	TargetSquad->RebuildFormationSlots();

	// Snap immediately in-place around current AnchorPos2D during PreBattleDeployment (without rejecting custom scenario coordinates)
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment || CurrentPhase == EWSFBattlePhase::EnvironmentSetup)
	{
		const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
		const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
		const FVector2f FieldMin = BattleField.Origin2D + FVector2f(80.0f, 80.0f);
		const FVector2f FieldMax = BattleField.Origin2D + FVector2f(FMath::Max(80.0f, WorldWidth - 80.0f), FMath::Max(80.0f, WorldHeight - 80.0f));

		float SinFacing = 0.0f;
		float CosFacing = 1.0f;
		FMath::SinCos(&SinFacing, &CosFacing, TargetSquad->FacingRad);

		for (int32 UnitIdx : TargetSquad->MemberUnitIndices)
		{
			if (!Units.bAlive[UnitIdx])
			{
				continue;
			}
			const int32 SlotIdx = FMath::Clamp(Units.SlotIndexInSquad[UnitIdx], 0, TargetSquad->LocalSlotOffsets.Num() - 1);
			FVector2f MemberPos = TargetSquad->AnchorPos2D + WSFBattleSimInternal::RotateVector2D(TargetSquad->LocalSlotOffsets[SlotIdx], CosFacing, SinFacing);
			MemberPos.X = FMath::Clamp(MemberPos.X, FieldMin.X, FieldMax.X);
			MemberPos.Y = FMath::Clamp(MemberPos.Y, FieldMin.Y, FieldMax.Y);
			Units.Pos2D[UnitIdx] = MemberPos;
			Units.PrevPos2D[UnitIdx] = MemberPos;
			Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
		}
		SpatialHash.Rebuild(Units.Pos2D);
	}

	return true;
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

bool FWSFBattleSimulation::CanCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FString* OutFailReason) const
{
	auto SetReason = [OutFailReason](const TCHAR* Msg)
	{
		if (OutFailReason != nullptr)
		{
			*OutFailReason = Msg;
		}
		return false;
	};

	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::CombatActive)
	{
		return SetReason(TEXT("Skills can only be cast during PreBattleDeployment or CombatActive."));
	}

	const FWSFHeroBattleRuntime* FoundHero = nullptr;
	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.HeroId == HeroId)
		{
			FoundHero = &Hero;
			break;
		}
	}
	if (FoundHero == nullptr)
	{
		return SetReason(TEXT("Hero not found in active battle."));
	}

	if (!Units.bAlive.IsValidIndex(FoundHero->UnitSoAIndex) || !Units.bAlive[FoundHero->UnitSoAIndex])
	{
		return SetReason(TEXT("Hero has fallen in battle."));
	}

	if (!FoundHero->Skills.IsValidIndex(SkillSlotIndex) || FoundHero->Skills[SkillSlotIndex] == nullptr)
	{
		return SetReason(TEXT("Invalid skill slot index."));
	}

	const UWSFSkillDataAsset* Skill = FoundHero->Skills[SkillSlotIndex];

	// Evaluate phase permission combining RuleConfig policy and Skill asset phase/category tags
	bool bPhasePermitted = true;
	if (ActiveRuleConfig != nullptr && Skill->SkillCategoryTag.IsValid())
	{
		const FGameplayTagContainer& ConfiguredContainer = (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
			? ActiveRuleConfig->PreBattleAllowedSkillCategories
			: ActiveRuleConfig->CombatAllowedSkillCategories;

		if (!ConfiguredContainer.IsEmpty())
		{
			bPhasePermitted = ActiveRuleConfig->IsSkillCategoryAllowedInPhase(CurrentPhase, Skill->SkillCategoryTag);
		}
	}

	if (bPhasePermitted && !Skill->AllowedPhaseTags.IsEmpty())
	{
		const TCHAR* PhaseKeyword = (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
			? TEXT("PreBattle")
			: TEXT("Combat");
		const TCHAR* AltKeyword = (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
			? TEXT("Deployment")
			: TEXT("Active");

		bool bMatchedPhaseTag = false;
		for (const FGameplayTag& AllowedTag : Skill->AllowedPhaseTags)
		{
			if (WSFBattleSimInternal::TagContainsKeyword(AllowedTag, PhaseKeyword)
				|| WSFBattleSimInternal::TagContainsKeyword(AllowedTag, AltKeyword))
			{
				bMatchedPhaseTag = true;
				break;
			}
		}
		bPhasePermitted = bMatchedPhaseTag;
	}
	else if (bPhasePermitted
		&& CurrentPhase == EWSFBattlePhase::PreBattleDeployment
		&& (ActiveRuleConfig == nullptr || ActiveRuleConfig->PreBattleAllowedSkillCategories.IsEmpty()))
	{
		// When using an unconfigured default RuleConfig during PreBattleDeployment, allow Advisor Stratagems
		// and environment-setup skills while holding combat-only HeroActive skills for CombatActive.
		if (Skill->SkillCategoryTag.IsValid())
		{
			const bool bIsStratagem = WSFBattleSimInternal::TagContainsKeyword(Skill->SkillCategoryTag, TEXT("Stratagem"))
				|| WSFBattleSimInternal::TagContainsKeyword(Skill->SkillCategoryTag, TEXT("Advisor"))
				|| WSFBattleSimInternal::TagContainsKeyword(Skill->SkillCategoryTag, TEXT("PreBattle"));
			const bool bIsHeroCombatOnly = WSFBattleSimInternal::TagContainsKeyword(Skill->SkillCategoryTag, TEXT("HeroActive"))
				|| WSFBattleSimInternal::TagContainsKeyword(Skill->SkillCategoryTag, TEXT("Combat"));
			if (bIsHeroCombatOnly && !bIsStratagem)
			{
				bPhasePermitted = false;
			}
		}
		else if (Skill->RageCost > KINDA_SMALL_NUMBER || (Skill->EnvironmentTrack.IsEmpty() && !Skill->HitboxTrack.IsEmpty()))
		{
			bPhasePermitted = false;
		}
	}

	if (!bPhasePermitted)
	{
		return SetReason(TEXT("Skill is not permitted in the current battle phase."));
	}

	const int32 UsesSoFar = FoundHero->SkillUsesCount.IsValidIndex(SkillSlotIndex) ? FoundHero->SkillUsesCount[SkillSlotIndex] : 0;
	if (Skill->MaxUsesPerBattle > 0 && UsesSoFar >= Skill->MaxUsesPerBattle)
	{
		return SetReason(TEXT("Maximum uses per battle reached for this skill."));
	}

	const float RemainingCD = FoundHero->SkillCooldownRemaining.IsValidIndex(SkillSlotIndex) ? FoundHero->SkillCooldownRemaining[SkillSlotIndex] : 0.0f;
	if (RemainingCD > KINDA_SMALL_NUMBER)
	{
		return SetReason(TEXT("Skill is on cooldown."));
	}

	if (FoundHero->CurrentMana + KINDA_SMALL_NUMBER < Skill->ManaCost)
	{
		return SetReason(TEXT("Insufficient Mana."));
	}

	if (FoundHero->CurrentRage + KINDA_SMALL_NUMBER < Skill->RageCost)
	{
		return SetReason(TEXT("Insufficient Rage."));
	}

	return true;
}

bool FWSFBattleSimulation::TryCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FVector2f TargetWorldPos2D, FString* OutFailReason)
{
	if (!CanCastHeroSkill(HeroId, SkillSlotIndex, OutFailReason))
	{
		return false;
	}

	int32 HeroRuntimeIdx = INDEX_NONE;
	for (int32 Idx = 0; Idx < Heroes.Num(); ++Idx)
	{
		if (Heroes[Idx].HeroId == HeroId)
		{
			HeroRuntimeIdx = Idx;
			break;
		}
	}
	if (HeroRuntimeIdx == INDEX_NONE)
	{
		return false;
	}

	FWSFHeroBattleRuntime& Hero = Heroes[HeroRuntimeIdx];
	if (Hero.SkillCooldownRemaining.Num() < Hero.Skills.Num())
	{
		Hero.SkillCooldownRemaining.SetNumZeroed(Hero.Skills.Num());
	}
	if (Hero.SkillUsesCount.Num() < Hero.Skills.Num())
	{
		Hero.SkillUsesCount.SetNumZeroed(Hero.Skills.Num());
	}

	const UWSFSkillDataAsset* Skill = Hero.Skills[SkillSlotIndex];
	Hero.CurrentMana = FMath::Max(0.0f, Hero.CurrentMana - Skill->ManaCost);
	Hero.CurrentRage = FMath::Max(0.0f, Hero.CurrentRage - Skill->RageCost);
	Hero.SkillCooldownRemaining[SkillSlotIndex] = Skill->CooldownSeconds;
	Hero.SkillUsesCount[SkillSlotIndex] += 1;

	const int32 CasterUnitIdx = Hero.UnitSoAIndex;
	const FVector2f OriginPos = Units.Pos2D[CasterUnitIdx];

	FVector2f ClampedTarget = TargetWorldPos2D;
	if (Skill->CastRange > KINDA_SMALL_NUMBER)
	{
		const FVector2f Delta = TargetWorldPos2D - OriginPos;
		const float DistSq = Delta.SizeSquared();
		if (DistSq > (Skill->CastRange * Skill->CastRange))
		{
			ClampedTarget = OriginPos + (Delta / FMath::Sqrt(DistSq)) * Skill->CastRange;
		}
	}
	else
	{
		ClampedTarget = OriginPos;
	}

	FVector2f AimDir = ClampedTarget - OriginPos;
	if (AimDir.SizeSquared() > KINDA_SMALL_NUMBER)
	{
		AimDir.Normalize();
		Units.FacingRad[CasterUnitIdx] = FMath::Atan2(AimDir.Y, AimDir.X);
	}
	else
	{
		float SinFace = 0.0f;
		float CosFace = 1.0f;
		FMath::SinCos(&SinFace, &CosFace, Units.FacingRad[CasterUnitIdx]);
		AimDir = FVector2f(CosFace, SinFace);
	}
	Units.AnimState[CasterUnitIdx] = EWSFUnitAnimState::Attack;

	const FText SkillLabel = Skill->DisplayName.IsEmpty() ? FText::FromString(TEXT("Stratagem")) : Skill->DisplayName;
	AnnounceBanner(FText::Format(NSLOCTEXT("WSFBattle", "HeroCastCallout", "{0}: {1}!"), Hero.DisplayName, SkillLabel), 2.8f);

	FWSFActiveSkillExecution Exec;
	Exec.SkillAsset = Skill;
	Exec.CasterHeroRuntimeIndex = HeroRuntimeIdx;
	Exec.CasterFactionId = Hero.FactionId;
	Exec.OriginPos2D = OriginPos;
	Exec.TargetPos2D = ClampedTarget;
	Exec.AimDir2D = AimDir;
	Exec.PrevTimeSeconds = -0.001f;
	Exec.ElapsedTimeSeconds = 0.0f;
	Exec.bFinished = false;

	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
	{
		// Execute Pre-Battle Stratagems immediately so wind shifts, oil spills, frozen rivers, or barricades appear right away!
		ActiveSkills.Add(Exec);
		StepActiveSkillTimelines(FMath::Max(1.0f, Skill->TotalDuration + 0.1f));
	}
	else
	{
		// Fire t=0 keys immediately and queue timeline for subsequent fixed steps
		const int32 ExecIdx = ActiveSkills.Add(Exec);
		FWSFActiveSkillExecution& QueuedExec = ActiveSkills[ExecIdx];

		for (const FWSFSkillFeelTrackKey& FeelKey : Skill->FeelTrack)
		{
			if (FeelKey.TimeSeconds > QueuedExec.PrevTimeSeconds && FeelKey.TimeSeconds <= 0.0f)
			{
				FeelFeedback.HitStopRemainingSeconds = FMath::Max(FeelFeedback.HitStopRemainingSeconds, FeelKey.HitStopDuration);
				FeelFeedback.EnvironmentDimmingWeight = FMath::Max(FeelFeedback.EnvironmentDimmingWeight, FeelKey.EnvironmentDimmingWeight);
				FeelFeedback.CameraZoomDelta = FeelKey.CameraZoomDelta;
				FeelFeedback.CameraShakeIntensity = FMath::Max(FeelFeedback.CameraShakeIntensity, FeelKey.ShakeIntensity);
			}
		}
		for (const FWSFSkillEnvironmentTrackKey& EnvKey : Skill->EnvironmentTrack)
		{
			if (EnvKey.TimeSeconds > QueuedExec.PrevTimeSeconds && EnvKey.TimeSeconds <= 0.0f)
			{
				ExecuteSkillEnvironmentKey(QueuedExec, EnvKey);
			}
		}
		for (const FWSFSkillHitboxTrackKey& HitKey : Skill->HitboxTrack)
		{
			if (HitKey.TimeSeconds > QueuedExec.PrevTimeSeconds && HitKey.TimeSeconds <= 0.0f)
			{
				ExecuteSkillHitboxKey(QueuedExec, HitKey);
			}
		}

		QueuedExec.PrevTimeSeconds = 0.0f;
		if (Skill->TotalDuration <= 0.0f)
		{
			QueuedExec.bFinished = true;
		}
	}

	return true;
}

void FWSFBattleSimulation::SandboxSetTimeOfDay(EWSFTimeOfDay NewTimeOfDay)
{
	Environment.FixedTimeOfDay = NewTimeOfDay;
	if (NewTimeOfDay == EWSFTimeOfDay::Midnight && Environment.GlobalVisionMultiplier > 0.65f)
	{
		Environment.GlobalVisionMultiplier = 0.45f;
	}
	else if (NewTimeOfDay == EWSFTimeOfDay::Day && Environment.GlobalVisionMultiplier < 0.65f)
	{
		Environment.GlobalVisionMultiplier = 1.0f;
	}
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

FWSFSquadId FWSFBattleSimulation::SandboxSpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& TroopRow)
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
	Squad.Formation = EWSFFormationType::CloseLine;
	Squad.TrajectoryType = TroopRow.TrajectoryType;
	Squad.ProjectileSpeed = FMath::Max(200.0f, TroopRow.ProjectileSpeed);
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

	const FVector2f FieldMin = BattleField.Origin2D + FVector2f(45.0f, 45.0f);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(
		FMath::Max(90.0f, static_cast<float>(BattleField.GridWidth) * BattleField.CellSize - 45.0f),
		FMath::Max(90.0f, static_cast<float>(BattleField.GridHeight) * BattleField.CellSize - 45.0f));

	float SinFacing = 0.0f;
	float CosFacing = 1.0f;
	FMath::SinCos(&SinFacing, &CosFacing, Squad.FacingRad);

	const float UnitRadius = FMath::Max(12.0f, TroopRow.CollisionRadius);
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
		Units.AttackCooldown[UnitIdx] = RandomStream.FRandRange(0.0f, UnitAttackInterval * 0.35f);

		Units.SquadIndex[UnitIdx] = NewSquadIndex;
		Units.SlotIndexInSquad[UnitIdx] = SlotIdx;
		Units.HeroRuntimeIndex[UnitIdx] = INDEX_NONE;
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

	return AssignedId;
}

void FWSFBattleSimulation::SandboxApplySurfaceElementCircle(
	FVector2f Center2D,
	float Radius,
	EWSFBuiltinElementType Element,
	int32 DurationTicks)
{
	if (!BattleField.IsValidGrid() || Radius <= 0.0f)
	{
		return;
	}

	const FIntPoint MinCell = BattleField.WorldToCell(Center2D - FVector2f(Radius, Radius));
	const FIntPoint MaxCell = BattleField.WorldToCell(Center2D + FVector2f(Radius, Radius));

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, BattleField.GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, BattleField.GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, BattleField.GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, BattleField.GridHeight - 1);

	const float RadiusSq = Radius * Radius;
	const uint16 Ticks = static_cast<uint16>(FMath::Clamp(DurationTicks > 0 ? DurationTicks : 50, 1, 65535));
	bool bModified = false;

	for (int32 CellY = ClampedMinY; CellY <= ClampedMaxY; ++CellY)
	{
		for (int32 CellX = ClampedMinX; CellX <= ClampedMaxX; ++CellX)
		{
			if (FVector2f::DistSquared(BattleField.CellToWorldCenter(CellX, CellY), Center2D) > RadiusSq)
			{
				continue;
			}

			FWSFBattleCell& Cell = BattleField.GetCellMutable(CellX, CellY);
			if (Element == EWSFBuiltinElementType::None)
			{
				Cell.ElementState.ClearActiveElement();
				Cell.ElementState.bObscuredBySmoke = 0;
				bModified = true;
			}
			else if (Element == EWSFBuiltinElementType::Fire)
			{
				if (Cell.ElementState.bScorchedInert || Cell.IsBlocked())
				{
					continue;
				}
				if (Cell.ElementState.bFrozenSurface)
				{
					Cell.ElementState.bFrozenSurface = 0;
					bModified = true;
					continue;
				}
				if (Cell.WaterDepth > 25.0f)
				{
					Cell.ElementState.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
					Cell.ElementState.Intensity = 200;
					Cell.ElementState.RemainingTicks = 20;
					Cell.ElementState.bEmitsLight = 0;
					Cell.ElementState.bObscuredBySmoke = 1;
					bModified = true;
					continue;
				}

				Cell.ElementState.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::Fire);
				Cell.ElementState.Intensity = 220;
				Cell.ElementState.RemainingTicks = Ticks;
				Cell.ElementState.bEmitsLight = 1;
				Cell.ElementState.bObscuredBySmoke = 1;
				bModified = true;
			}
			else if (Element == EWSFBuiltinElementType::FlammableOil)
			{
				Cell.ElementState.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::FlammableOil);
				Cell.ElementState.Intensity = 200;
				Cell.ElementState.RemainingTicks = Ticks;
				Cell.ElementState.bEmitsLight = 0;
				Cell.ElementState.bObscuredBySmoke = 0;
				bModified = true;
			}
			else if (Element == EWSFBuiltinElementType::DenseSmoke)
			{
				Cell.ElementState.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
				Cell.ElementState.Intensity = 210;
				Cell.ElementState.RemainingTicks = Ticks;
				Cell.ElementState.bEmitsLight = 0;
				Cell.ElementState.bObscuredBySmoke = 1;
				bModified = true;
			}
			else if (Element == EWSFBuiltinElementType::MudBog)
			{
				Cell.ElementState.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::MudBog);
				Cell.ElementState.Intensity = 180;
				Cell.ElementState.RemainingTicks = Ticks;
				Cell.ElementState.bEmitsLight = 0;
				Cell.ElementState.bObscuredBySmoke = 0;
				bModified = true;
			}
		}
	}

	if (bModified)
	{
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
	}
}

void FWSFBattleSimulation::SandboxDeformTerrainCircle(FVector2f Center2D, float Radius, float HeightDelta)
{
	BattleField.DeformHeightCircle(Center2D, Radius, HeightDelta);
	++TerrainRenderRevision;
	bFlowFieldsDirty = true;
}

void FWSFBattleSimulation::SandboxBreachObstacleRect(FVector2f WorldMin, FVector2f WorldMax)
{
	constexpr uint8 ClearFlags = static_cast<uint8>(EWSFCellObstacleFlags::StaticBlock)
		| static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock)
		| static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);
	BattleField.SetDynamicObstacleRect(WorldMin, WorldMax, 0, ClearFlags);
	++TerrainRenderRevision;
	bFlowFieldsDirty = true;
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
		return FMath::Max(0.0f, PursuitCap - PursuitElapsedSeconds);
	}
	const float MaxDuration = ActiveRuleConfig ? ActiveRuleConfig->MaxBattleDurationSeconds : 90.0f;
	return FMath::Max(0.0f, MaxDuration - ElapsedCombatSeconds);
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

// ============================================================================
// Private Simulation Passes
// ============================================================================

void FWSFBattleSimulation::StepEnvironmentAutomata(float EnvDt)
{
	if (!BattleField.IsValidGrid())
	{
		return;
	}

	const int32 NumCells = BattleField.GetNumCells();
	bool bVisualChanged = false;
	bool bTopologyChanged = false;

	// 1. Hydrostatic Water Flood Step (4 mass-conserving sub-iterations per 0.2s tick for crisp 90s-battle flood surge)
	for (int32 FloodSubStep = 0; FloodSubStep < 4; ++FloodSubStep)
	{
		BattleField.StepWaterFloodAutomata(WaterFloodScratchBuffer, 0.36f);
		if (WaterFloodScratchBuffer.Num() == NumCells)
		{
			const float* RESTRICT WaterDeltas = WaterFloodScratchBuffer.GetData();
			for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
			{
				const float AbsDelta = FMath::Abs(WaterDeltas[CellIdx]);
				if (AbsDelta > 0.02f)
				{
					bVisualChanged = true;
					if (AbsDelta > 1.0f)
					{
						bTopologyChanged = true;
					}
				}
			}
		}
	}

	// Prepare non-cascading fire ignition scratch buffer
	if (EnvAutomataNextElementBuffer.Num() != NumCells)
	{
		EnvAutomataNextElementBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
	}
	else
	{
		FMemory::Memzero(EnvAutomataNextElementBuffer.GetData(), sizeof(uint8) * static_cast<SIZE_T>(NumCells));
	}

	const bool bFreezingCold = (Environment.AmbientColdness >= 0.6f);
	const bool bHeavyRainWetness = (Environment.AmbientWetness >= 0.5f);
	const float WindStrength = FMath::Clamp(Environment.WindStrength, 0.0f, 1.0f);
	const FVector2f WindDir = (WindStrength > KINDA_SMALL_NUMBER && !Environment.WindDirection.IsNearlyZero())
		? Environment.WindDirection.GetSafeNormal()
		: FVector2f::ZeroVector;
	const float DownwindBoost = ActiveRuleConfig ? ActiveRuleConfig->DownwindFireSpreadBoost : 2.5f;
	const float WetnessFireMult = FMath::Max(0.0f, 1.0f - Environment.AmbientWetness * 0.8f);

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

	// 2. Water quenching, Freezing Cold, Rain/MudBog, and Fire/Wind spread pass
	for (int32 CellY = 0; CellY < BattleField.GridHeight; ++CellY)
	{
		const int32 RowOffset = CellY * BattleField.GridWidth;
		for (int32 CellX = 0; CellX < BattleField.GridWidth; ++CellX)
		{
			const int32 CellIdx = RowOffset + CellX;
			FWSFBattleCell& Cell = BattleField.Cells[CellIdx];
			FWSFCellElementState& Elem = Cell.ElementState;

			if (Elem.ReactionCooldownTicks > 0)
			{
				--Elem.ReactionCooldownTicks;
			}

			// Floodwater > 25cm extinguishes active Fire into DenseSmoke steam for 20 ticks
			if (Cell.WaterDepth > 25.0f && Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
				Elem.Intensity = 210;
				Elem.RemainingTicks = 20;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 1;
				bVisualChanged = true;
				bTopologyChanged = true;
				continue;
			}

			// Freezing cold freezes shallow/medium water (5cm .. 140cm) into passable ice
			if (bFreezingCold
				&& Cell.WaterDepth > 5.0f
				&& Cell.WaterDepth < 140.0f
				&& !Elem.bFrozenSurface
				&& Elem.ElementIndex != static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				Elem.bFrozenSurface = 1;
				bVisualChanged = true;
				bTopologyChanged = true;
			}

			// Rain / high wetness softens dry low-ground (CliffLevel == 0 && !HasWater()) into MudBog
			if (bHeavyRainWetness
				&& Cell.CliffLevel == 0
				&& !Cell.HasWater()
				&& !Cell.IsBlocked()
				&& Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::None)
				&& !Elem.bScorchedInert)
			{
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::MudBog);
				Elem.Intensity = 165;
				Elem.RemainingTicks = 25;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 0;
				bVisualChanged = true;
				bTopologyChanged = true;
				continue;
			}

			if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				Elem.bEmitsLight = 1;
				Elem.bObscuredBySmoke = 1;
				if (Elem.bFrozenSurface)
				{
					Elem.bFrozenSurface = 0;
					bTopologyChanged = true;
				}

				// Attempt wind-driven fire spread to 8-neighbors into scratch buffer
				for (int32 DirIdx = 0; DirIdx < 8; ++DirIdx)
				{
					const int32 NX = CellX + NeighborDX[DirIdx];
					const int32 NY = CellY + NeighborDY[DirIdx];
					if (!BattleField.IsValidCell(NX, NY))
					{
						continue;
					}

					const int32 NeighborIdx = NY * BattleField.GridWidth + NX;
					const FWSFBattleCell& Neighbor = BattleField.Cells[NeighborIdx];
					if (Neighbor.IsBlocked()
						|| Neighbor.ElementState.bScorchedInert
						|| Neighbor.ElementState.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
					{
						continue;
					}

					// Liquid water blocks fire spread
					if (Neighbor.HasWater() && !Neighbor.ElementState.bFrozenSurface)
					{
						continue;
					}

					const bool bHasOil = (Neighbor.ElementState.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::FlammableOil))
						&& (Neighbor.ElementState.RemainingTicks > 0);

					bool bFlammableTerrain = false;
					if (!Neighbor.HasWater()
						&& TerrainPalette.IsValidIndex(Neighbor.TerrainPaletteIndex)
						&& TerrainPalette[Neighbor.TerrainPaletteIndex] != nullptr)
					{
						bFlammableTerrain = TerrainPalette[Neighbor.TerrainPaletteIndex]->bFlammable;
					}

					if (!bHasOil && !bFlammableTerrain)
					{
						continue;
					}

					FVector2f StepDir(static_cast<float>(NeighborDX[DirIdx]), static_cast<float>(NeighborDY[DirIdx]));
					StepDir.Normalize();

					float WindSpreadMult = 1.0f;
					if (WindStrength > KINDA_SMALL_NUMBER)
					{
						const float Alignment = FVector2f::DotProduct(StepDir, WindDir);
						if (Alignment >= 0.0f)
						{
							WindSpreadMult = 1.0f + Alignment * WindStrength * DownwindBoost;
						}
						else
						{
							// Heavily penalize upwind fire spread
							WindSpreadMult = FMath::Max(0.05f, 1.0f + Alignment * WindStrength * 0.92f);
						}
					}

					const float BaseIgniteChance = bHasOil ? 0.58f : 0.17f;
					const float DiagonalMult = (NeighborDX[DirIdx] != 0 && NeighborDY[DirIdx] != 0) ? 0.7071f : 1.0f;
					const float IgniteProb = BaseIgniteChance * DiagonalMult * WindSpreadMult * WetnessFireMult;

					if (IgniteProb > 0.0f && RandomStream.FRand() < IgniteProb)
					{
						const uint8 IgniteType = bHasOil ? 2 : 1;
						EnvAutomataNextElementBuffer[NeighborIdx] = FMath::Max(EnvAutomataNextElementBuffer[NeighborIdx], IgniteType);
					}
				}

				// Fuel decay (3x faster under heavy rain/wetness) -> burnout transitions to bScorchedInert
				const uint16 FuelDecay = bHeavyRainWetness ? 3 : 1;
				if (Elem.RemainingTicks <= FuelDecay)
				{
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
					Elem.bScorchedInert = 1;
					bVisualChanged = true;
					bTopologyChanged = true;
				}
				else
				{
					Elem.RemainingTicks = static_cast<uint16>(Elem.RemainingTicks - FuelDecay);
				}
			}
			else if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke))
			{
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 1;
				if (Elem.RemainingTicks <= 1)
				{
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
					bVisualChanged = true;
				}
				else
				{
					--Elem.RemainingTicks;
				}
			}
			else if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog))
			{
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 0;
				if (!bHeavyRainWetness)
				{
					if (Elem.RemainingTicks <= 1)
					{
						Elem.ClearActiveElement();
						bVisualChanged = true;
						bTopologyChanged = true;
					}
					else
					{
						--Elem.RemainingTicks;
					}
				}
			}
			else if (Elem.ElementIndex != static_cast<uint8>(EWSFBuiltinElementType::None))
			{
				if (Elem.RemainingTicks <= 1)
				{
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
					bVisualChanged = true;
				}
				else
				{
					--Elem.RemainingTicks;
				}
			}
		}
	}

	// 3. Commit queued fire ignitions simultaneously (preventing single-tick full-map cascade)
	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		const uint8 QueuedIgnition = EnvAutomataNextElementBuffer[CellIdx];
		if (QueuedIgnition == 0)
		{
			continue;
		}

		FWSFBattleCell& Cell = BattleField.Cells[CellIdx];
		int32 FuelTicks = (QueuedIgnition == 2) ? 65 : 75;
		if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
		{
			FuelTicks = FMath::Max(15, TerrainPalette[Cell.TerrainPaletteIndex]->DefaultFuelTicks);
		}

		Cell.ElementState.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::Fire);
		Cell.ElementState.Intensity = (QueuedIgnition == 2) ? 240 : 195;
		Cell.ElementState.RemainingTicks = static_cast<uint16>(FMath::Clamp(FuelTicks, 1, 65535));
		Cell.ElementState.bEmitsLight = 1;
		Cell.ElementState.bObscuredBySmoke = 1;
		Cell.ElementState.bFrozenSurface = 0;

		bVisualChanged = true;
		bTopologyChanged = true;
	}

	// 4. Burning DoT & squad morale shock to alive units standing on Fire cells
	const float EnvStepScale = EnvDt / WSFBattleSimInternal::EnvAutomataIntervalSeconds;
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 45.0f;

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

		const FWSFBattleCell& Cell = BattleField.GetCell(UnitCell);
		if (Cell.ElementState.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire)
			&& Cell.ElementState.RemainingTicks > 0)
		{
			const float IntensityRatio = static_cast<float>(Cell.ElementState.Intensity) / 255.0f;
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

	if (bVisualChanged)
	{
		++TerrainRenderRevision;
	}
	if (bTopologyChanged)
	{
		bFlowFieldsDirty = true;
	}
}

void FWSFBattleSimulation::StepActiveSkillTimelines(float FixedDt)
{
	if (ActiveSkills.IsEmpty())
	{
		return;
	}

	for (FWSFActiveSkillExecution& Exec : ActiveSkills)
	{
		if (Exec.bFinished || Exec.SkillAsset == nullptr)
		{
			Exec.bFinished = true;
			continue;
		}

		// Keep caster origin updated for melee cone/cleave skills if caster is alive
		if (Heroes.IsValidIndex(Exec.CasterHeroRuntimeIndex))
		{
			const int32 CasterUnitIdx = Heroes[Exec.CasterHeroRuntimeIndex].UnitSoAIndex;
			if (Units.bAlive.IsValidIndex(CasterUnitIdx) && Units.bAlive[CasterUnitIdx])
			{
				Exec.OriginPos2D = Units.Pos2D[CasterUnitIdx];
			}
		}

		const float WindowStart = Exec.PrevTimeSeconds;
		Exec.ElapsedTimeSeconds += FixedDt;
		const float WindowEnd = Exec.ElapsedTimeSeconds;

		const UWSFSkillDataAsset* Skill = Exec.SkillAsset;

		for (const FWSFSkillFeelTrackKey& FeelKey : Skill->FeelTrack)
		{
			if (FeelKey.TimeSeconds > WindowStart && FeelKey.TimeSeconds <= WindowEnd)
			{
				FeelFeedback.HitStopRemainingSeconds = FMath::Max(FeelFeedback.HitStopRemainingSeconds, FeelKey.HitStopDuration);
				FeelFeedback.EnvironmentDimmingWeight = FMath::Max(FeelFeedback.EnvironmentDimmingWeight, FeelKey.EnvironmentDimmingWeight);
				FeelFeedback.CameraZoomDelta = FeelKey.CameraZoomDelta;
				FeelFeedback.CameraShakeIntensity = FMath::Max(FeelFeedback.CameraShakeIntensity, FeelKey.ShakeIntensity);
			}
		}

		for (const FWSFSkillEnvironmentTrackKey& EnvKey : Skill->EnvironmentTrack)
		{
			if (EnvKey.TimeSeconds > WindowStart && EnvKey.TimeSeconds <= WindowEnd)
			{
				ExecuteSkillEnvironmentKey(Exec, EnvKey);
			}
		}

		for (const FWSFSkillHitboxTrackKey& HitKey : Skill->HitboxTrack)
		{
			if (HitKey.TimeSeconds > WindowStart && HitKey.TimeSeconds <= WindowEnd)
			{
				ExecuteSkillHitboxKey(Exec, HitKey);
			}
		}

		Exec.PrevTimeSeconds = WindowEnd;
		if (Exec.ElapsedTimeSeconds >= Skill->TotalDuration)
		{
			Exec.bFinished = true;
		}
	}

	ActiveSkills.RemoveAllSwap([](const FWSFActiveSkillExecution& Item)
	{
		return Item.bFinished;
	}, EAllowShrinking::No);
}

void FWSFBattleSimulation::ExecuteSkillHitboxKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillHitboxTrackKey& Key)
{
	const FVector2f Forward = Exec.AimDir2D.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : Exec.AimDir2D.GetSafeNormal();
	const FVector2f Right(-Forward.Y, Forward.X);
	const FVector2f WorldOffset = Forward * Key.LocalOffset2D.X + Right * Key.LocalOffset2D.Y;

	const FVector2f BaseAnchor = (Key.Shape == EWSFSkillShape25D::SectorCone)
		? Exec.OriginPos2D
		: Exec.TargetPos2D;
	const FVector2f ShapeCenter = BaseAnchor + WorldOffset;

	float ScaledDamage = Key.BaseDamage;
	if (Key.ScalingAttributeTag.IsValid() && Heroes.IsValidIndex(Exec.CasterHeroRuntimeIndex))
	{
		const float AttrVal = Heroes[Exec.CasterHeroRuntimeIndex].EvaluatedAttributes.GetBaseValue(Key.ScalingAttributeTag, 0.0f);
		ScaledDamage += AttrVal * Key.ScalingCoefficient;
	}
	ScaledDamage = FMath::Max(0.0f, ScaledDamage);

	const uint8 ElementIdx = ResolveElementTagToIndex(Key.ElementTagToApply);
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 45.0f;

	TMap<int32, int32> HitCountBySquad;

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx] || Units.FactionId[UnitIdx] == Exec.CasterFactionId)
		{
			continue;
		}

		const FVector2f UnitPos = Units.Pos2D[UnitIdx];
		if (!WSFBattleSimInternal::IsPointInSkillShape25D(UnitPos, ShapeCenter, Forward, Key.Shape, Key.BoxExtentsOrRadiusAngle))
		{
			continue;
		}

		const float ArmorMitigation = 100.0f / (100.0f + FMath::Max(0.0f, Units.Armor[UnitIdx]) * 1.5f);
		const float FinalDamage = ScaledDamage * ArmorMitigation;
		Units.Health[UnitIdx] -= FinalDamage;
		Units.HitFlashTimer[UnitIdx] = 0.20f;

		if (Key.KnockbackImpulse > KINDA_SMALL_NUMBER)
		{
			FVector2f PushDir = UnitPos - Exec.OriginPos2D;
			if (PushDir.SizeSquared() <= KINDA_SMALL_NUMBER)
			{
				PushDir = Forward;
			}
			else
			{
				PushDir.Normalize();
			}
			const float MassResistance = FMath::Clamp(90.0f / FMath::Max(30.0f, Units.BaseMass[UnitIdx]), 0.25f, 1.35f);
			Units.Vel2D[UnitIdx] += PushDir * (Key.KnockbackImpulse * MassResistance);
			Units.StaggerTimer[UnitIdx] = FMath::Max(Units.StaggerTimer[UnitIdx], 0.35f);
		}

		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		if (Squads.IsValidIndex(SqIdx) && Key.MoraleDamage > 0.0f)
		{
			HitCountBySquad.FindOrAdd(SqIdx) += 1;
		}

		if (ElementIdx != 0)
		{
			const FIntPoint HitCell = BattleField.WorldToCell(UnitPos);
			if (BattleField.IsValidCell(HitCell))
			{
				SandboxApplySurfaceElementCircle(
					BattleField.CellToWorldCenter(HitCell),
					BattleField.CellSize * 0.75f,
					static_cast<EWSFBuiltinElementType>(ElementIdx),
					50);
			}
		}

		if (Units.Health[UnitIdx] <= 0.0f)
		{
			Units.Health[UnitIdx] = 0.0f;
			Units.bAlive[UnitIdx] = 0;
			Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::Dead;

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

	// Apply bounded per-squad skill morale shock proportional to hit coverage (capped at 1.0x Key.MoraleDamage!)
	if (Key.MoraleDamage > 0.0f)
	{
		for (const TPair<int32, int32>& Pair : HitCountBySquad)
		{
			if (Squads.IsValidIndex(Pair.Key))
			{
				FWSFSquadRuntime& ShockedSquad = Squads[Pair.Key];
				const float Coverage = FMath::Clamp(
					static_cast<float>(Pair.Value) / static_cast<float>(FMath::Max(1, ShockedSquad.InitialCount)),
					0.25f,
					1.0f);
				ShockedSquad.CurrentMorale = FMath::Max(0.0f, ShockedSquad.CurrentMorale - Key.MoraleDamage * Coverage);
			}
		}
	}
}

void FWSFBattleSimulation::ExecuteSkillEnvironmentKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillEnvironmentTrackKey& Key)
{
	const FVector2f Forward = Exec.AimDir2D.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : Exec.AimDir2D.GetSafeNormal();
	const FVector2f Right(-Forward.Y, Forward.X);
	const FVector2f Center = Exec.TargetPos2D + Forward * Key.LocalOffset2D.X + Right * Key.LocalOffset2D.Y;
	const float EffectiveRadius = FMath::Max(BattleField.CellSize * 0.5f, Key.Radius);

	switch (Key.Operation)
	{
	case EWSFEnvironmentMutationOp::ApplyElementSurface:
	{
		// Evaluate data-driven UWSFElementReactionMatrix rules first when a matrix is bound
		if (ReactionMatrix != nullptr && Key.TargetElementOrWeatherTag.IsValid() && BattleField.IsValidGrid())
		{
			bool bAppliedMatrixReaction = false;
			const FVector2f ShapeParam(EffectiveRadius, 90.0f);

			for (int32 CellY = 0; CellY < BattleField.GridHeight; ++CellY)
			{
				for (int32 CellX = 0; CellX < BattleField.GridWidth; ++CellX)
				{
					const FVector2f CellPos = BattleField.CellToWorldCenter(CellX, CellY);
					if (!WSFBattleSimInternal::IsPointInSkillShape25D(CellPos, Center, Forward, Key.AreaShape, ShapeParam))
					{
						continue;
					}

					FWSFBattleCell& Cell = BattleField.GetCellMutable(CellX, CellY);
					FGameplayTag SurfaceTag;
					if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
					{
						SurfaceTag = TerrainPalette[Cell.TerrainPaletteIndex]->TerrainTag;
					}

					const FWSFElementReactionRule* MatchedRule = SurfaceTag.IsValid()
						? ReactionMatrix->FindMatchingRule(Key.TargetElementOrWeatherTag, SurfaceTag)
						: nullptr;
					if (MatchedRule == nullptr)
					{
						continue;
					}

					bAppliedMatrixReaction = true;
					const uint8 ResultElemIdx = ResolveElementTagToIndex(MatchedRule->ResultingElementTag);
					if (MatchedRule->bFreezesWater && Cell.WaterDepth > 5.0f)
					{
						Cell.ElementState.bFrozenSurface = 1;
					}
					if (MatchedRule->bBreaksFrozenIce)
					{
						Cell.ElementState.bFrozenSurface = 0;
					}
					if (ResultElemIdx != 0)
					{
						Cell.ElementState.ElementIndex = ResultElemIdx;
						Cell.ElementState.Intensity = 220;
						Cell.ElementState.RemainingTicks = static_cast<uint16>(FMath::Clamp(MatchedRule->ResultDurationTicks, 1, 65535));
						Cell.ElementState.bEmitsLight = (ResultElemIdx == static_cast<uint8>(EWSFBuiltinElementType::Fire)) ? 1 : 0;
					}
					if (MatchedRule->bCreatesSmokeOcclusion)
					{
						Cell.ElementState.bObscuredBySmoke = 1;
					}
					if (MatchedRule->bScorchesTerrainOnBurnout && ResultElemIdx == 0)
					{
						Cell.ElementState.bScorchedInert = 1;
					}
				}
			}

			if (bAppliedMatrixReaction)
			{
				++TerrainRenderRevision;
				bFlowFieldsDirty = true;
				break;
			}
		}

		const bool bFreezeTag = WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Ice"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Freeze"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Frost"));

		if (bFreezeTag && BattleField.IsValidGrid())
		{
			const FVector2f ShapeParam(EffectiveRadius, 90.0f);
			for (int32 CellY = 0; CellY < BattleField.GridHeight; ++CellY)
			{
				for (int32 CellX = 0; CellX < BattleField.GridWidth; ++CellX)
				{
					const FVector2f CellPos = BattleField.CellToWorldCenter(CellX, CellY);
					if (!WSFBattleSimInternal::IsPointInSkillShape25D(CellPos, Center, Forward, Key.AreaShape, ShapeParam))
					{
						continue;
					}
					FWSFBattleCell& Cell = BattleField.GetCellMutable(CellX, CellY);
					if (Cell.WaterDepth > 5.0f)
					{
						Cell.ElementState.bFrozenSurface = 1;
						if (Cell.ElementState.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
						{
							Cell.ElementState.ClearActiveElement();
							Cell.ElementState.bObscuredBySmoke = 0;
						}
					}
				}
			}
			++TerrainRenderRevision;
			bFlowFieldsDirty = true;
		}
		else
		{
			const uint8 ElemIdx = ResolveElementTagToIndex(Key.TargetElementOrWeatherTag);
			const EWSFBuiltinElementType BuiltinElem = static_cast<EWSFBuiltinElementType>(ElemIdx);

			if (Key.AreaShape == EWSFSkillShape25D::Circle)
			{
				SandboxApplySurfaceElementCircle(Center, EffectiveRadius, BuiltinElem, Key.DurationTicks);
			}
			else if (BattleField.IsValidGrid())
			{
				const FVector2f ShapeParam(EffectiveRadius, 60.0f);
				for (int32 CellY = 0; CellY < BattleField.GridHeight; ++CellY)
				{
					for (int32 CellX = 0; CellX < BattleField.GridWidth; ++CellX)
					{
						const FVector2f CellPos = BattleField.CellToWorldCenter(CellX, CellY);
						if (WSFBattleSimInternal::IsPointInSkillShape25D(CellPos, Center, Forward, Key.AreaShape, ShapeParam))
						{
							SandboxApplySurfaceElementCircle(CellPos, BattleField.CellSize * 0.6f, BuiltinElem, Key.DurationTicks);
						}
					}
				}
			}
		}
		break;
	}

	case EWSFEnvironmentMutationOp::DeformTerrainHeight:
	{
		SandboxDeformTerrainCircle(Center, EffectiveRadius, Key.HeightDelta);
		break;
	}

	case EWSFEnvironmentMutationOp::SpawnDynamicObstacle:
	{
		const FVector2f HalfExt(EffectiveRadius, EffectiveRadius);
		uint8 FlagsToSet = static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock)
			| static_cast<uint8>(EWSFCellObstacleFlags::PartialCover);

		if (WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Light"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Torch"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Brazier")))
		{
			FlagsToSet |= static_cast<uint8>(EWSFCellObstacleFlags::LightSource);
		}
		if (WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Dam")))
		{
			FlagsToSet |= static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);
		}

		BattleField.SetDynamicObstacleRect(Center - HalfExt, Center + HalfExt, FlagsToSet, 0);

		// Nudge any alive unit overlapping newly blocked cells outside the obstacle perimeter
		for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
		{
			if (!Units.bAlive[UnitIdx])
			{
				continue;
			}
			const FIntPoint UnitCell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
			if (BattleField.IsValidCell(UnitCell) && BattleField.GetCell(UnitCell).IsBlocked())
			{
				FVector2f PushOut = Units.Pos2D[UnitIdx] - Center;
				if (PushOut.SizeSquared() <= KINDA_SMALL_NUMBER)
				{
					PushOut = Forward;
				}
				else
				{
					PushOut.Normalize();
				}
				Units.Pos2D[UnitIdx] = Center + PushOut * (EffectiveRadius + Units.Radius[UnitIdx] + 20.0f);
			}
		}

		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		break;
	}

	case EWSFEnvironmentMutationOp::BreachObstacleOrDam:
	{
		const FVector2f HalfExt(EffectiveRadius, EffectiveRadius);
		SandboxBreachObstacleRect(Center - HalfExt, Center + HalfExt);
		break;
	}

	case EWSFEnvironmentMutationOp::ChangeWindVector:
	{
		const float RawMag = Key.NewWindVector.Size();
		Environment.WindDirection = (RawMag > KINDA_SMALL_NUMBER) ? (Key.NewWindVector / RawMag) : FVector2f(1.0f, 0.0f);
		Environment.WindStrength = FMath::Clamp(RawMag, 0.0f, 1.0f);
		break;
	}

	case EWSFEnvironmentMutationOp::ChangeWeather:
	{
		Environment.WeatherTag = Key.TargetElementOrWeatherTag;
		if (WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Rain"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Storm")))
		{
			Environment.AmbientWetness = FMath::Max(Environment.AmbientWetness, 0.85f);
		}
		else if (WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Snow"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Freez"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Cold")))
		{
			Environment.AmbientColdness = FMath::Max(Environment.AmbientColdness, 0.85f);
		}
		else if (WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Fog"))
			|| WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Mist")))
		{
			Environment.GlobalVisionMultiplier = FMath::Min(Environment.GlobalVisionMultiplier, 0.50f);
		}
		else if (WSFBattleSimInternal::TagContainsKeyword(Key.TargetElementOrWeatherTag, TEXT("Clear")))
		{
			Environment.AmbientWetness = 0.0f;
			Environment.AmbientColdness = 0.0f;
			Environment.GlobalVisionMultiplier = Environment.IsNightBattle() ? 0.45f : 1.0f;
		}
		break;
	}
	}
}

void FWSFBattleSimulation::RebuildSideFlowFields()
{
	if (!BattleField.IsValidGrid())
	{
		return;
	}

	TArray<float, TInlineAllocator<32>> PaletteCosts;
	PaletteCosts.Reserve(TerrainPalette.Num());
	for (const TObjectPtr<UWSFTerrainProfile>& Profile : TerrainPalette)
	{
		if (Profile == nullptr || Profile->TraversalCostByMoveType.IsEmpty())
		{
			PaletteCosts.Add(1.0f);
		}
		else
		{
			float SumCost = 0.0f;
			int32 ValidCount = 0;
			for (const TPair<FGameplayTag, float>& Entry : Profile->TraversalCostByMoveType)
			{
				if (Entry.Value > 0.0f)
				{
					SumCost += Entry.Value;
					++ValidCount;
				}
			}
			PaletteCosts.Add((ValidCount > 0) ? (SumCost / static_cast<float>(ValidCount)) : 0.0f);
		}
	}

	FWSFFlowFieldCostParams CostParams;
	CostParams.PaletteTraversalCosts = PaletteCosts;
	CostParams.UphillSlopePenaltyScale = 2.0f;
	CostParams.ActiveElementHazardPenalty = 10.0f;
	CostParams.DeepWaterThreshold = WSFBattleSimInternal::DeepWaterImpassableDepth;
	CostParams.bAllowDeepWater = false;
	CostParams.MaxClimbHeightDelta = WSFBattleSimInternal::DefaultMaxClimbDelta;

	TArray<FIntPoint, TInlineAllocator<128>> RightSideGoals;
	TArray<FIntPoint, TInlineAllocator<128>> LeftSideGoals;

	// Seed squad anchors + frontline member samples as Dijkstra goal cells
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.AliveCount <= 0)
		{
			continue;
		}

		TArray<FIntPoint, TInlineAllocator<128>>& TargetGoals = (Squad.FactionId == RightFactionId) ? RightSideGoals : LeftSideGoals;

		const FIntPoint AnchorCell = BattleField.WorldToCell(Squad.AnchorPos2D);
		if (BattleField.IsValidCell(AnchorCell) && !BattleField.GetCell(AnchorCell).IsBlocked())
		{
			TargetGoals.AddUnique(AnchorCell);
		}

		const int32 Stride = FMath::Max(1, Squad.MemberUnitIndices.Num() / 6);
		for (int32 MemberOrdinal = 0; MemberOrdinal < Squad.MemberUnitIndices.Num(); MemberOrdinal += Stride)
		{
			const int32 UnitIdx = Squad.MemberUnitIndices[MemberOrdinal];
			if (Units.bAlive[UnitIdx])
			{
				const FIntPoint UnitCell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
				if (BattleField.IsValidCell(UnitCell) && !BattleField.GetCell(UnitCell).IsBlocked())
				{
					TargetGoals.AddUnique(UnitCell);
				}
			}
		}
	}

	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (!Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
		{
			continue;
		}
		const FIntPoint HeroCell = BattleField.WorldToCell(Units.Pos2D[Hero.UnitSoAIndex]);
		if (BattleField.IsValidCell(HeroCell) && !BattleField.GetCell(HeroCell).IsBlocked())
		{
			if (Hero.FactionId == RightFactionId)
			{
				RightSideGoals.AddUnique(HeroCell);
			}
			else
			{
				LeftSideGoals.AddUnique(HeroCell);
			}
		}
	}

	if (!RightSideGoals.IsEmpty())
	{
		LeftToRightFlowField.GenerateFlowField(BattleField, RightSideGoals, CostParams);
	}
	if (!LeftSideGoals.IsEmpty())
	{
		RightToLeftFlowField.GenerateFlowField(BattleField, LeftSideGoals, CostParams);
	}
}

void FWSFBattleSimulation::StepSquadTacticsAndMorale(float FixedDt)
{
	const float RoutingThreshold = ActiveRuleConfig ? ActiveRuleConfig->RoutingMoraleThreshold : 15.0f;
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);
	const float FieldCenterY = (FieldMin.Y + FieldMax.Y) * 0.5f;

	// 1. Recompute live member counts, squad centroids, morale routing triggers, and army Y-centers
	float LeftArmySumY = 0.0f;
	int32 LeftArmySquads = 0;
	float RightArmySumY = 0.0f;
	int32 RightArmySquads = 0;

	for (FWSFSquadRuntime& Squad : Squads)
	{
		FVector2f SumPos = FVector2f::ZeroVector;
		int32 LiveMembers = 0;
		float AvgMoveSpeed = 320.0f;

		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[UnitIdx])
			{
				SumPos += Units.Pos2D[UnitIdx];
				AvgMoveSpeed = Units.MoveSpeed[UnitIdx];
				++LiveMembers;
			}
		}

		Squad.AliveCount = LiveMembers;
		if (LiveMembers == 0)
		{
			Squad.bVisibleToEnemy = false;
			continue;
		}

		const FVector2f LiveCentroid = SumPos / static_cast<float>(LiveMembers);
		Squad.AnchorPos2D = FMath::Lerp(Squad.AnchorPos2D, LiveCentroid, FMath::Clamp(FixedDt * 6.0f, 0.0f, 1.0f));

		if (Squad.FactionId == LeftFactionId)
		{
			LeftArmySumY += Squad.AnchorPos2D.Y;
			++LeftArmySquads;
		}
		else
		{
			RightArmySumY += Squad.AnchorPos2D.Y;
			++RightArmySquads;
		}

		// Check routing threshold & Pursuit phase forced rout on defeated side
		if (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId.IsValid() && Squad.FactionId != FinalResult.WinnerFactionId)
		{
			Squad.bIsRouting = true;
			Squad.bIsBracing = false;
		}
		else if (!Squad.bIsRouting && Squad.CurrentMorale <= RoutingThreshold)
		{
			Squad.bIsRouting = true;
			Squad.bIsBracing = false;
		}
		else if (Squad.bIsRouting && CurrentPhase == EWSFBattlePhase::CombatActive)
		{
			// Slight morale recovery when far from enemies; rally if above threshold + 22
			Squad.CurrentMorale = FMath::Min(Squad.MaxMorale, Squad.CurrentMorale + 1.2f * FixedDt);
			if (Squad.CurrentMorale >= (RoutingThreshold + 22.0f) && LiveMembers >= FMath::Max(3, Squad.InitialCount / 5))
			{
				Squad.bIsRouting = false;
			}
		}
		else if (!Squad.bIsRouting)
		{
			float SteadyRecoveryPerSec = Squad.bIsBracing ? 1.0f : 0.0f;
			// Nearby alive friendly Hero commander steadies squad morale ("主将压阵稳军心")
			for (const FWSFHeroBattleRuntime& Hero : Heroes)
			{
				if (Hero.FactionId == Squad.FactionId
					&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
					&& Units.bAlive[Hero.UnitSoAIndex]
					&& FVector2f::DistSquared(Squad.AnchorPos2D, Units.Pos2D[Hero.UnitSoAIndex]) <= (1150.0f * 1150.0f))
				{
					SteadyRecoveryPerSec += 1.25f;
					break;
				}
			}
			if (SteadyRecoveryPerSec > 0.0f)
			{
				Squad.CurrentMorale = FMath::Min(Squad.MaxMorale, Squad.CurrentMorale + SteadyRecoveryPerSec * FixedDt);
			}
		}

		(void)AvgMoveSpeed;
	}

	const float LeftMeanY = (LeftArmySquads > 0) ? (LeftArmySumY / static_cast<float>(LeftArmySquads)) : FieldCenterY;
	const float RightMeanY = (RightArmySquads > 0) ? (RightArmySumY / static_cast<float>(RightArmySquads)) : FieldCenterY;

	// 2. Night visibility & Squad macro movement orders
	for (int32 SquadIdx = 0; SquadIdx < Squads.Num(); ++SquadIdx)
	{
		FWSFSquadRuntime& Squad = Squads[SquadIdx];
		if (Squad.AliveCount <= 0)
		{
			continue;
		}

		// Evaluate Midnight "Light = Vision" squad visibility
		if (!Environment.IsNightBattle())
		{
			Squad.bVisibleToEnemy = true;
		}
		else
		{
			bool bIlluminatedOrTorch = BattleField.IsWorldPosIlluminated(Squad.AnchorPos2D, true, 6.0f);
			if (!bIlluminatedOrTorch)
			{
				for (int32 MemberIdx : Squad.MemberUnitIndices)
				{
					if (Units.bAlive[MemberIdx] && Units.bCarriesTorch[MemberIdx] != 0)
					{
						bIlluminatedOrTorch = true;
						break;
					}
				}
			}

			if (!bIlluminatedOrTorch)
			{
				for (const FWSFSquadRuntime& EnemySquad : Squads)
				{
					if (EnemySquad.FactionId != Squad.FactionId && EnemySquad.AliveCount > 0)
					{
						const float EnemyVision = EnemySquad.NightVisionRadius * FMath::Max(0.1f, Environment.GlobalVisionMultiplier);
						if (FVector2f::DistSquared(Squad.AnchorPos2D, EnemySquad.AnchorPos2D) <= (EnemyVision * EnemyVision))
						{
							bIlluminatedOrTorch = true;
							break;
						}
					}
				}
			}
			Squad.bVisibleToEnemy = bIlluminatedOrTorch;
		}

		const bool bIsLeft = (Squad.FactionId == LeftFactionId);
		const float FriendlyRetreatX = bIsLeft ? (FieldMin.X + 160.0f) : (FieldMax.X - 160.0f);

		// Routing squads flee toward friendly X boundary
		if (Squad.bIsRouting)
		{
			Squad.bIsBracing = false;
			Squad.TargetEnemySquadIndex = INDEX_NONE;
			const FVector2f RetreatGoal(FriendlyRetreatX, Squad.AnchorPos2D.Y);
			const FVector2f FleeDir = (RetreatGoal - Squad.AnchorPos2D).GetSafeNormal();
			if (!FleeDir.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D + FleeDir * 240.0f;
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(FleeDir.Y, FleeDir.X), FixedDt, 5.0f);
			}
			continue;
		}

		// Find nearest alive enemy squad (or enemy hero fallback)
		int32 BestEnemySquadIdx = INDEX_NONE;
		float BestDistSq = MAX_FLT;
		FVector2f EnemyGoalPos = FVector2f(bIsLeft ? (FieldMax.X - 300.0f) : (FieldMin.X + 300.0f), Squad.AnchorPos2D.Y);

		for (int32 OtherIdx = 0; OtherIdx < Squads.Num(); ++OtherIdx)
		{
			const FWSFSquadRuntime& Other = Squads[OtherIdx];
			if (Other.FactionId == Squad.FactionId || Other.AliveCount <= 0)
			{
				continue;
			}

			// In night battles, ranged squads do not lock onto unilluminated distant enemies
			const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, Other.AnchorPos2D);
			if (Environment.IsNightBattle() && Squad.TrajectoryType != EWSFProjectileTrajectory::None && !Other.bVisibleToEnemy)
			{
				const float EffectiveVision = Squad.NightVisionRadius * FMath::Max(0.1f, Environment.GlobalVisionMultiplier);
				if (DistSq > EffectiveVision * EffectiveVision)
				{
					continue;
				}
			}

			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				BestEnemySquadIdx = OtherIdx;
				EnemyGoalPos = Other.AnchorPos2D;
			}
		}

		if (BestEnemySquadIdx == INDEX_NONE)
		{
			for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
			{
				if (EnemyHero.FactionId != Squad.FactionId
					&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
					&& Units.bAlive[EnemyHero.UnitSoAIndex])
				{
					const FVector2f HeroPos = Units.Pos2D[EnemyHero.UnitSoAIndex];
					const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, HeroPos);
					if (DistSq < BestDistSq)
					{
						BestDistSq = DistSq;
						EnemyGoalPos = HeroPos;
					}
				}
			}
		}

		Squad.TargetEnemySquadIndex = BestEnemySquadIdx;
		const float DistToEnemy = (BestDistSq < MAX_FLT) ? FMath::Sqrt(BestDistSq) : 0.0f;
		const FVector2f DirectToEnemy = (EnemyGoalPos - Squad.AnchorPos2D).GetSafeNormal();

		EWSFMacroCommandType ActiveCmd = bIsLeft ? LeftMacroCommand : RightMacroCommand;
		if (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId == Squad.FactionId)
		{
			ActiveCmd = EWSFMacroCommandType::AllOutCharge;
		}

		const FWSFFlowField25D& ActiveFlowField = bIsLeft ? LeftToRightFlowField : RightToLeftFlowField;
		FVector2f FlowSteer = ActiveFlowField.IsValidForField(BattleField)
			? ActiveFlowField.SampleFlowVector(BattleField, Squad.AnchorPos2D)
			: FVector2f::ZeroVector;
		if (FlowSteer.IsNearlyZero())
		{
			FlowSteer = DirectToEnemy;
		}
		else if (!DirectToEnemy.IsNearlyZero() && DistToEnemy < 420.0f)
		{
			FlowSteer = (FlowSteer * 0.45f + DirectToEnemy * 0.55f).GetSafeNormal();
		}

		float RepresentativeSpeed = 300.0f;
		float RepresentativeRange = 120.0f;
		for (int32 MemberIdx : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[MemberIdx])
			{
				RepresentativeSpeed = Units.MoveSpeed[MemberIdx];
				RepresentativeRange = Units.AttackRange[MemberIdx];
				break;
			}
		}

		const bool bIsRangedSquad = (Squad.TrajectoryType != EWSFProjectileTrajectory::None);

		switch (ActiveCmd)
		{
		case EWSFMacroCommandType::HoldAndBrace:
		{
			Squad.bIsBracing = true;
			// Keep Squad.TargetAnchorPos2D locked so braced phalanxes hold their ground without centroid drift!
			if (!DirectToEnemy.IsNearlyZero())
			{
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 3.0f);
			}
			break;
		}

		case EWSFMacroCommandType::AdvanceAndEngage:
		{
			Squad.bIsBracing = false;
			const float HoldFireRange = bIsRangedSquad ? (RepresentativeRange * 0.85f) : 0.0f;
			if (bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= HoldFireRange)
			{
				// Hold current firing line anchor rather than drifting forward when pushed from behind
				if (!DirectToEnemy.IsNearlyZero())
				{
					Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 4.5f);
				}
			}
			else if (!FlowSteer.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(FlowSteer.Y, FlowSteer.X), FixedDt, 4.0f);
			}
			break;
		}

		case EWSFMacroCommandType::AllOutCharge:
		{
			Squad.bIsBracing = false;
			const float ChargeStopRange = bIsRangedSquad ? (RepresentativeRange * 0.65f) : 0.0f;
			if (bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= ChargeStopRange)
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			}
			else if (!FlowSteer.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * 1.15f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(FlowSteer.Y, FlowSteer.X), FixedDt, 5.5f);
			}
			break;
		}

		case EWSFMacroCommandType::FlankManeuver:
		{
			Squad.bIsBracing = false;
			const float AlliedCenterY = bIsLeft ? LeftMeanY : RightMeanY;
			const float OffsetFromCenterY = Squad.AnchorPos2D.Y - AlliedCenterY;
			const bool bIsOuterWing = (FMath::Abs(OffsetFromCenterY) > 120.0f) || ((SquadIdx & 1) == 0 && (bIsLeft ? LeftArmySquads : RightArmySquads) >= 2);

			FVector2f ManeuverDir = FlowSteer;
			if (bIsOuterWing && FMath::Abs(Squad.AnchorPos2D.X - EnemyGoalPos.X) > 420.0f)
			{
				const float FlankSign = (OffsetFromCenterY >= 0.0f) ? 1.0f : -1.0f;
				const float WingLaneY = FMath::Clamp(FieldCenterY + FlankSign * (WorldHeight * 0.36f), FieldMin.Y + 180.0f, FieldMax.Y - 180.0f);
				const FVector2f Waypoint(EnemyGoalPos.X, WingLaneY);
				ManeuverDir = ((Waypoint - Squad.AnchorPos2D).GetSafeNormal() * 0.65f + FlowSteer * 0.35f).GetSafeNormal();
			}

			if (bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= RepresentativeRange * 0.80f)
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			}
			else if (!ManeuverDir.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += ManeuverDir * (RepresentativeSpeed * 1.08f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(ManeuverDir.Y, ManeuverDir.X), FixedDt, 4.5f);
			}
			break;
		}

		case EWSFMacroCommandType::HeroSoloAssault:
		{
			// Squads hold supporting line while Hero commanders surge ahead
			Squad.bIsBracing = (!bIsRangedSquad && DistToEnemy > 260.0f);
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			if (!DirectToEnemy.IsNearlyZero())
			{
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 3.5f);
			}
			break;
		}

		case EWSFMacroCommandType::SoundRetreat:
		{
			Squad.bIsBracing = false;
			const FVector2f RetreatTarget(FriendlyRetreatX, Squad.AnchorPos2D.Y);
			const FVector2f RetreatVec = RetreatTarget - Squad.AnchorPos2D;
			if (RetreatVec.SizeSquared() > 2500.0f)
			{
				const FVector2f RetreatDir = RetreatVec.GetSafeNormal();
				Squad.TargetAnchorPos2D += RetreatDir * (RepresentativeSpeed * 0.95f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, FMath::Atan2(RetreatDir.Y, RetreatDir.X), FixedDt, 4.5f);
			}
			break;
		}
		}

		// Leash TargetAnchorPos2D to live AnchorPos2D so engaged frontlines never drift infinitely ahead
		const FVector2f AnchorLead = Squad.TargetAnchorPos2D - Squad.AnchorPos2D;
		constexpr float MaxAnchorLead = 260.0f;
		if (AnchorLead.SizeSquared() > (MaxAnchorLead * MaxAnchorLead))
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D + AnchorLead.GetSafeNormal() * MaxAnchorLead;
		}

		Squad.TargetAnchorPos2D.X = FMath::Clamp(Squad.TargetAnchorPos2D.X, FieldMin.X + 80.0f, FieldMax.X - 80.0f);
		Squad.TargetAnchorPos2D.Y = FMath::Clamp(Squad.TargetAnchorPos2D.Y, FieldMin.Y + 80.0f, FieldMax.Y - 80.0f);
	}
}

void FWSFBattleSimulation::StepUnitMovementAndSC2Collision(float FixedDt)
{
	if (Units.NumUnits <= 0)
	{
		return;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);

	// 1. Evaluate Hero Surround Penalty ("人海围将")
	const float MinSurroundSpeedRatio = ActiveRuleConfig ? ActiveRuleConfig->SurroundMoveSpeedMinRatio : 0.35f;
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (!Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
		{
			Hero.SurroundingEnemyCount = 0;
			Hero.CurrentSurroundSpeedRatio = 1.0f;
			continue;
		}

		const int32 HeroUnitIdx = Hero.UnitSoAIndex;
		const float SearchRadius = Units.Radius[HeroUnitIdx] + 95.0f;

		QueryNeighborScratch.Reset();
		SpatialHash.QueryRadius(Units.Pos2D[HeroUnitIdx], SearchRadius, Units.Pos2D, QueryNeighborScratch, HeroUnitIdx);

		int32 SurroundingEnemies = 0;
		for (int32 NeighborIdx : QueryNeighborScratch)
		{
			if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] != Hero.FactionId)
			{
				++SurroundingEnemies;
			}
		}

		Hero.SurroundingEnemyCount = SurroundingEnemies;
		const float TargetSpeedRatio = (SurroundingEnemies >= Hero.SurroundPenaltyThreshold) ? MinSurroundSpeedRatio : 1.0f;
		Hero.CurrentSurroundSpeedRatio = FMath::FInterpTo(Hero.CurrentSurroundSpeedRatio, TargetSpeedRatio, FixedDt, 5.0f);
	}

	// Precompute SinCos per squad for fast formation slot projection
	TArray<FVector2f, TInlineAllocator<64>> SquadCosSin;
	SquadCosSin.SetNumUninitialized(Squads.Num());
	for (int32 SqIdx = 0; SqIdx < Squads.Num(); ++SqIdx)
	{
		float SinVal = 0.0f;
		float CosVal = 1.0f;
		FMath::SinCos(&SinVal, &CosVal, Squads[SqIdx].FacingRad);
		SquadCosSin[SqIdx] = FVector2f(CosVal, SinVal);
	}

	// 2. Per-unit steering + Terrain/Mud/Water/Slope/Surround speed modifiers
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		Units.AttackCooldown[UnitIdx] = FMath::Max(0.0f, Units.AttackCooldown[UnitIdx] - FixedDt);

		if (Units.StaggerTimer[UnitIdx] > 0.0f)
		{
			Units.StaggerTimer[UnitIdx] = FMath::Max(0.0f, Units.StaggerTimer[UnitIdx] - FixedDt);
			Units.Vel2D[UnitIdx] *= FMath::Exp(-3.0f * FixedDt);
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::Stagger;
			continue;
		}

		const FVector2f CurPos = Units.Pos2D[UnitIdx];
		const FWSFFactionId UnitFaction = Units.FactionId[UnitIdx];
		const bool bIsLeft = (UnitFaction == LeftFactionId);
		const EWSFMacroCommandType FactionCmd = bIsLeft ? LeftMacroCommand : RightMacroCommand;
		const bool bIsHeroUnit = (Units.bIsHero[UnitIdx] != 0);
		const int32 SqIdx = Units.SquadIndex[UnitIdx];

		FVector2f DesiredDir = FVector2f::ZeroVector;
		float DesiredSpeedRatio = 1.0f;
		bool bWantsBrace = false;
		bool bUnitRouting = false;
		bool bIsCavalry = false;
		FGameplayTag MoveTypeTag;

		if (bIsHeroUnit)
		{
			if (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId.IsValid() && UnitFaction != FinalResult.WinnerFactionId)
			{
				bUnitRouting = true;
				const float RetreatX = bIsLeft ? (FieldMin.X + 140.0f) : (FieldMax.X - 140.0f);
				DesiredDir = (FVector2f(RetreatX, CurPos.Y) - CurPos).GetSafeNormal();
			}
			else if (FactionCmd == EWSFMacroCommandType::HoldAndBrace)
			{
				bWantsBrace = true;
				DesiredSpeedRatio = 0.0f;
			}
			else if (FactionCmd == EWSFMacroCommandType::SoundRetreat)
			{
				const float RetreatX = bIsLeft ? (FieldMin.X + 200.0f) : (FieldMax.X - 200.0f);
				const FVector2f ToEdge = FVector2f(RetreatX, CurPos.Y) - CurPos;
				if (ToEdge.SizeSquared() > 1600.0f)
				{
					DesiredDir = ToEdge.GetSafeNormal();
				}
			}
			else
			{
				// Hero seeks nearest enemy hero or frontline enemy cluster
				FVector2f BestTargetPos = CurPos;
				float BestTargetDistSq = MAX_FLT;

				for (const FWSFHeroBattleRuntime& OtherHero : Heroes)
				{
					if (OtherHero.FactionId != UnitFaction
						&& Units.bAlive.IsValidIndex(OtherHero.UnitSoAIndex)
						&& Units.bAlive[OtherHero.UnitSoAIndex])
					{
						const float DistSq = FVector2f::DistSquared(CurPos, Units.Pos2D[OtherHero.UnitSoAIndex]);
						if (DistSq < BestTargetDistSq)
						{
							BestTargetDistSq = DistSq;
							BestTargetPos = Units.Pos2D[OtherHero.UnitSoAIndex];
						}
					}
				}

				for (const FWSFSquadRuntime& EnemySquad : Squads)
				{
					if (EnemySquad.FactionId != UnitFaction && EnemySquad.AliveCount > 0)
					{
						const float DistSq = FVector2f::DistSquared(CurPos, EnemySquad.AnchorPos2D);
						if (DistSq < BestTargetDistSq)
						{
							BestTargetDistSq = DistSq;
							BestTargetPos = EnemySquad.AnchorPos2D;
						}
					}
				}

				if (BestTargetDistSq < MAX_FLT)
				{
					// Unless explicitly ordered to HeroSoloAssault or AllOutCharge, keep commander disciplined with friendly vanguard line!
					bool bHoldWithVanguard = false;
					if (FactionCmd != EWSFMacroCommandType::HeroSoloAssault && FactionCmd != EWSFMacroCommandType::AllOutCharge)
					{
						float FriendlyVanguardX = bIsLeft ? -MAX_FLT : MAX_FLT;
						bool bHasFriendlyInfantryLine = false;
						for (const FWSFSquadRuntime& AlliedSq : Squads)
						{
							if (AlliedSq.FactionId == UnitFaction && AlliedSq.AliveCount > 0 && !AlliedSq.bIsRouting)
							{
								bHasFriendlyInfantryLine = true;
								FriendlyVanguardX = bIsLeft
									? FMath::Max(FriendlyVanguardX, AlliedSq.AnchorPos2D.X)
									: FMath::Min(FriendlyVanguardX, AlliedSq.AnchorPos2D.X);
							}
						}
						if (bHasFriendlyInfantryLine)
						{
							const float LeadMargin = 95.0f;
							if ((bIsLeft && CurPos.X > FriendlyVanguardX + LeadMargin && BestTargetPos.X > CurPos.X)
								|| (!bIsLeft && CurPos.X < FriendlyVanguardX - LeadMargin && BestTargetPos.X < CurPos.X))
							{
								bHoldWithVanguard = true;
							}
						}
					}

					const float StopDist = Units.AttackRange[UnitIdx] * 0.72f;
					if (!bHoldWithVanguard && BestTargetDistSq > (StopDist * StopDist))
					{
						const FWSFFlowField25D& Flow = bIsLeft ? LeftToRightFlowField : RightToLeftFlowField;
						const FVector2f FlowVec = Flow.IsValidForField(BattleField) ? Flow.SampleFlowVector(BattleField, CurPos) : FVector2f::ZeroVector;
						const FVector2f DirectVec = (BestTargetPos - CurPos).GetSafeNormal();
						DesiredDir = (!FlowVec.IsNearlyZero() && BestTargetDistSq > 160000.0f)
							? (FlowVec * 0.65f + DirectVec * 0.35f).GetSafeNormal()
							: DirectVec;

						if (FactionCmd == EWSFMacroCommandType::HeroSoloAssault || FactionCmd == EWSFMacroCommandType::AllOutCharge)
						{
							DesiredSpeedRatio = 1.18f;
						}
					}
				}
			}
		}
		else if (Squads.IsValidIndex(SqIdx))
		{
			const FWSFSquadRuntime& Squad = Squads[SqIdx];
			MoveTypeTag = Squad.MovementTypeTag;
			bIsCavalry = WSFBattleSimInternal::IsCavalrySquad(Squad);
			bUnitRouting = Squad.bIsRouting;
			bWantsBrace = Squad.bIsBracing && !Squad.bIsRouting;

			if (bUnitRouting)
			{
				const float RetreatX = bIsLeft ? (FieldMin.X + 120.0f) : (FieldMax.X - 120.0f);
				const FVector2f FleeVec = FVector2f(RetreatX, CurPos.Y) - CurPos;
				if (FleeVec.SizeSquared() > 900.0f)
				{
					DesiredDir = FleeVec.GetSafeNormal();
					DesiredSpeedRatio = 1.08f;
				}
			}
			else
			{
				const int32 SlotIdx = FMath::Clamp(Units.SlotIndexInSquad[UnitIdx], 0, Squad.LocalSlotOffsets.Num() - 1);
				const FVector2f CosSin = SquadCosSin[SqIdx];
				const FVector2f WorldSlotPos = Squad.TargetAnchorPos2D
					+ WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx], CosSin.X, CosSin.Y);

				const FVector2f ToSlot = WorldSlotPos - CurPos;
				const float DistToSlotSq = ToSlot.SizeSquared();

				// Check immediate local melee engagement when non-bracing melee unit is close to enemies
				bool bEngagingLocalEnemy = false;
				if (!bWantsBrace
					&& Squad.TrajectoryType == EWSFProjectileTrajectory::None
					&& FactionCmd != EWSFMacroCommandType::SoundRetreat)
				{
					QueryNeighborScratch.Reset();
					SpatialHash.QueryRadius(CurPos, 240.0f, Units.Pos2D, QueryNeighborScratch, UnitIdx);
					int32 ClosestEnemy = INDEX_NONE;
					float ClosestEnemyDistSq = MAX_FLT;
					for (int32 NeighborIdx : QueryNeighborScratch)
					{
						if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] != UnitFaction)
						{
							const float EDistSq = FVector2f::DistSquared(CurPos, Units.Pos2D[NeighborIdx]);
							if (EDistSq < ClosestEnemyDistSq)
							{
								ClosestEnemyDistSq = EDistSq;
								ClosestEnemy = NeighborIdx;
							}
						}
					}

					if (ClosestEnemy != INDEX_NONE)
					{
						bEngagingLocalEnemy = true;
						const float DesiredContact = (Units.Radius[UnitIdx] + Units.Radius[ClosestEnemy] + Units.AttackRange[UnitIdx] * 0.55f);
						if (ClosestEnemyDistSq > (DesiredContact * DesiredContact))
						{
							DesiredDir = (Units.Pos2D[ClosestEnemy] - CurPos).GetSafeNormal();
						}
						else
						{
							DesiredDir = FVector2f::ZeroVector;
							Units.FacingRad[UnitIdx] = FMath::Atan2(
								Units.Pos2D[ClosestEnemy].Y - CurPos.Y,
								Units.Pos2D[ClosestEnemy].X - CurPos.X);
						}
					}
				}

				if (!bEngagingLocalEnemy)
				{
					if (DistToSlotSq > 144.0f)
					{
						const float DistToSlot = FMath::Sqrt(DistToSlotSq);
						const FVector2f SlotDir = ToSlot / DistToSlot;
						const FWSFFlowField25D& Flow = bIsLeft ? LeftToRightFlowField : RightToLeftFlowField;

						// Blend flow field navigation when slot or squad anchor crosses terrain obstacles
						if (DistToSlot > 260.0f && Flow.IsValidForField(BattleField) && FactionCmd != EWSFMacroCommandType::SoundRetreat)
						{
							const FVector2f FlowVec = Flow.SampleFlowVector(BattleField, CurPos);
							DesiredDir = FlowVec.IsNearlyZero() ? SlotDir : (SlotDir * 0.6f + FlowVec * 0.4f).GetSafeNormal();
						}
						else
						{
							DesiredDir = SlotDir;
						}

						DesiredSpeedRatio = FMath::Clamp(DistToSlot / 90.0f, 0.35f, 1.0f);
						if (FactionCmd == EWSFMacroCommandType::AllOutCharge
							|| (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId == UnitFaction))
						{
							DesiredSpeedRatio *= 1.15f;
						}
					}
					else
					{
						DesiredDir = FVector2f::ZeroVector;
						DesiredSpeedRatio = 0.0f;
						Units.FacingRad[UnitIdx] = WSFBattleSimInternal::InterpAngleRad(Units.FacingRad[UnitIdx], Squad.FacingRad, FixedDt, 6.0f);
					}
				}
			}
		}

		// Sample terrain, surface hazard, 2.5D slope, and Hero surround speed multipliers
		float EnvironmentSpeedMult = 1.0f;
		const FIntPoint CurCellCoord = BattleField.WorldToCell(CurPos);
		if (BattleField.IsValidCell(CurCellCoord))
		{
			const FWSFBattleCell& Cell = BattleField.GetCell(CurCellCoord);
			if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
			{
				const float TraversalCost = TerrainPalette[Cell.TerrainPaletteIndex]->GetTraversalCostForMoveType(MoveTypeTag, 1.0f);
				EnvironmentSpeedMult *= (TraversalCost > 0.05f) ? (1.0f / TraversalCost) : 0.35f;
			}

			if (Cell.ElementState.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog))
			{
				EnvironmentSpeedMult *= bIsCavalry ? 0.40f : 0.68f;
			}

			if (Cell.HasWater() && !Cell.ElementState.bFrozenSurface)
			{
				EnvironmentSpeedMult *= bIsCavalry ? 0.48f : 0.65f;
			}
			else if (Cell.ElementState.bFrozenSurface)
			{
				EnvironmentSpeedMult *= 0.92f;
			}
		}

		if (!DesiredDir.IsNearlyZero())
		{
			const FVector2f SlopeGrad = BattleField.SampleSlopeGradient(CurPos);
			const float SlopeAlongMove = FVector2f::DotProduct(DesiredDir, SlopeGrad);
			if (SlopeAlongMove > 0.0f)
			{
				// Uphill climb penalty
				EnvironmentSpeedMult *= FMath::Clamp(1.0f - SlopeAlongMove * 0.85f, 0.45f, 1.0f);
			}
			else if (SlopeAlongMove < 0.0f)
			{
				// Downhill charge boost up to +20%
				EnvironmentSpeedMult *= FMath::Clamp(1.0f + (-SlopeAlongMove) * 0.65f, 1.0f, 1.20f);
			}
		}

		if (bIsHeroUnit && Heroes.IsValidIndex(Units.HeroRuntimeIndex[UnitIdx]))
		{
			EnvironmentSpeedMult *= Heroes[Units.HeroRuntimeIndex[UnitIdx]].CurrentSurroundSpeedRatio;
		}

		const float FinalTargetSpeed = Units.MoveSpeed[UnitIdx] * DesiredSpeedRatio * FMath::Clamp(EnvironmentSpeedMult, 0.15f, 1.6f);
		const FVector2f TargetVel = DesiredDir * FinalTargetSpeed;
		Units.Vel2D[UnitIdx] = FMath::Lerp(Units.Vel2D[UnitIdx], TargetVel, FMath::Clamp(FixedDt * 10.0f, 0.0f, 1.0f));

		if (Units.Vel2D[UnitIdx].SizeSquared() > 400.0f)
		{
			Units.FacingRad[UnitIdx] = WSFBattleSimInternal::InterpAngleRad(
				Units.FacingRad[UnitIdx],
				FMath::Atan2(Units.Vel2D[UnitIdx].Y, Units.Vel2D[UnitIdx].X),
				FixedDt,
				9.0f);

			if (bUnitRouting)
			{
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Routing;
			}
			else if (FactionCmd == EWSFMacroCommandType::AllOutCharge || DesiredSpeedRatio > 1.05f)
			{
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Charge;
			}
			else
			{
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::March;
			}
		}
		else if (Units.AttackCooldown[UnitIdx] <= Units.AttackInterval[UnitIdx] * 0.55f)
		{
			Units.AnimState[UnitIdx] = bWantsBrace ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
		}
	}

	// 3. Integrate tentative positions & rebuild spatial hash for collision sweeps
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (Units.bAlive[UnitIdx])
		{
			Units.Pos2D[UnitIdx] += Units.Vel2D[UnitIdx] * FixedDt;
		}
	}

	SpatialHash.Rebuild(Units.Pos2D);

	// 4. Pairwise Circle Collision & StarCraft II Push Rules + Charge Momentum vs Bracing
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 45.0f;

	auto ComputeUnitEffectiveMass = [this](int32 Idx, bool& bOutBracing, float& OutEffectiveChargeMult) -> float
	{
		bOutBracing = false;
		OutEffectiveChargeMult = Units.ChargeBonusMult[Idx];
		float FormationMult = 1.0f;

		const int32 SqIdx = Units.SquadIndex[Idx];
		if (Squads.IsValidIndex(SqIdx))
		{
			const FWSFSquadRuntime& Squad = Squads[SqIdx];
			bOutBracing = Squad.bIsBracing && !Squad.bIsRouting;
			if (Squad.Formation == EWSFFormationType::CloseLine)
			{
				FormationMult = 1.2f;
			}
			else if (Squad.Formation == EWSFFormationType::LooseSkirmish)
			{
				FormationMult = 0.8f;
			}

			// MudBog & Terrain cavalry charge momentum dampening
			if (WSFBattleSimInternal::IsCavalrySquad(Squad))
			{
				const FIntPoint CellCoord = BattleField.WorldToCell(Units.Pos2D[Idx]);
				if (BattleField.IsValidCell(CellCoord))
				{
					const FWSFBattleCell& Cell = BattleField.GetCell(CellCoord);
					if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
					{
						OutEffectiveChargeMult *= TerrainPalette[Cell.TerrainPaletteIndex]->CavalryChargeMomentumMultiplier;
					}
					if (Cell.ElementState.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog)
						|| (Cell.HasWater() && !Cell.ElementState.bFrozenSurface))
					{
						OutEffectiveChargeMult *= 0.45f;
					}
				}
			}
		}
		else if (Units.bIsHero[Idx] != 0)
		{
			const EWSFMacroCommandType Cmd = (Units.FactionId[Idx] == LeftFactionId) ? LeftMacroCommand : RightMacroCommand;
			bOutBracing = (Cmd == EWSFMacroCommandType::HoldAndBrace);
		}

		return Units.BaseMass[Idx] * (bOutBracing ? Units.BracingMassMult[Idx] : 1.0f) * FormationMult;
	};

	auto GrantRageToSide = [this](FWSFFactionId SideFaction, float RageDelta)
	{
		if (RageDelta <= 0.0f)
		{
			return;
		}
		for (FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == SideFaction
				&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
				&& Units.bAlive[Hero.UnitSoAIndex])
			{
				Hero.CurrentRage = FMath::Min(Hero.MaxRage, Hero.CurrentRage + RageDelta);
			}
		}
	};

	auto ApplyCollisionImpactDamage = [this, HeroFallenShock, &GrantRageToSide](int32 AttackerIdx, int32 VictimIdx, float RawDamage)
	{
		if (!Units.bAlive[VictimIdx] || RawDamage <= 0.0f)
		{
			return;
		}

		const float ArmorMit = 100.0f / (100.0f + FMath::Max(0.0f, Units.Armor[VictimIdx]) * 1.8f);
		const float FinalDmg = RawDamage * ArmorMit;
		Units.Health[VictimIdx] -= FinalDmg;
		Units.HitFlashTimer[VictimIdx] = 0.16f;

		GrantRageToSide(Units.FactionId[AttackerIdx], FinalDmg * 0.03f);
		GrantRageToSide(Units.FactionId[VictimIdx], FinalDmg * 0.035f);

		if (Units.Health[VictimIdx] <= 0.0f)
		{
			Units.Health[VictimIdx] = 0.0f;
			Units.bAlive[VictimIdx] = 0;
			Units.Vel2D[VictimIdx] = FVector2f::ZeroVector;
			Units.AnimState[VictimIdx] = EWSFUnitAnimState::Dead;

			const int32 AttackerSq = Units.SquadIndex[AttackerIdx];
			if (Squads.IsValidIndex(AttackerSq))
			{
				Squads[AttackerSq].KillCount += 1;
			}

			const int32 VictimSq = Units.SquadIndex[VictimIdx];
			if (Squads.IsValidIndex(VictimSq))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[VictimSq].InitialCount));
				Squads[VictimSq].AliveCount = FMath::Max(0, Squads[VictimSq].AliveCount - 1);
				Squads[VictimSq].CurrentMorale = FMath::Max(0.0f, Squads[VictimSq].CurrentMorale - 58.0f * InvInitialSize);
			}
			else if (Units.bIsHero[VictimIdx] != 0)
			{
				const FWSFFactionId FallenFaction = Units.FactionId[VictimIdx];
				for (FWSFSquadRuntime& AlliedSquad : Squads)
				{
					if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
					{
						AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
					}
				}
			}
		}
	};

	for (int32 Iter = 0; Iter < 2; ++Iter)
	{
		if (Iter > 0)
		{
			SpatialHash.Rebuild(Units.Pos2D);
		}

		for (int32 UnitI = 0; UnitI < Units.NumUnits; ++UnitI)
		{
			if (!Units.bAlive[UnitI])
			{
				continue;
			}

			const float RadiusI = Units.Radius[UnitI];
			const float MaxSearchRadius = RadiusI + 80.0f;

			QueryNeighborScratch.Reset();
			SpatialHash.QueryRadius(Units.Pos2D[UnitI], MaxSearchRadius, Units.Pos2D, QueryNeighborScratch, UnitI);

			for (int32 UnitJ : QueryNeighborScratch)
			{
				if (UnitJ <= UnitI || !Units.bAlive[UnitJ] || !Units.bAlive[UnitI])
				{
					continue;
				}

				const FVector2f PosI = Units.Pos2D[UnitI];
				const FVector2f PosJ = Units.Pos2D[UnitJ];
				const FVector2f Delta = PosJ - PosI;
				const float MinDist = RadiusI + Units.Radius[UnitJ];
				const float DistSq = Delta.SizeSquared();

				if (DistSq >= (MinDist * MinDist))
				{
					continue;
				}

				float Dist = 0.0f;
				FVector2f Normal(1.0f, 0.0f);
				if (DistSq > 1.0e-4f)
				{
					Dist = FMath::Sqrt(DistSq);
					Normal = Delta / Dist;
				}
				else
				{
					const float FallbackAngle = static_cast<float>((UnitI * 73 + UnitJ * 37) % 360) * (UE_PI / 180.0f);
					Normal = FVector2f(FMath::Cos(FallbackAngle), FMath::Sin(FallbackAngle));
				}

				const float Overlap = MinDist - Dist;

				bool bBracingI = false;
				bool bBracingJ = false;
				float ChargeMultI = 1.0f;
				float ChargeMultJ = 1.0f;
				const float EffMassI = ComputeUnitEffectiveMass(UnitI, bBracingI, ChargeMultI);
				const float EffMassJ = ComputeUnitEffectiveMass(UnitJ, bBracingJ, ChargeMultJ);

				if (Units.FactionId[UnitI] == Units.FactionId[UnitJ])
				{
					// --- StarCraft II Friendly Push Rules ---
					const bool bHeroI = (Units.bIsHero[UnitI] != 0);
					const bool bHeroJ = (Units.bIsHero[UnitJ] != 0);
					const bool bMovingI = bHeroI || (Units.Vel2D[UnitI].SizeSquared() > 2500.0f);
					const bool bMovingJ = bHeroJ || (Units.Vel2D[UnitJ].SizeSquared() > 2500.0f);

					float WeightI = 0.5f;
					float WeightJ = 0.5f;
					FVector2f LateralSlideJ = FVector2f::ZeroVector;
					FVector2f LateralSlideI = FVector2f::ZeroVector;

					if (bBracingI && !bBracingJ)
					{
						// Bracing friendlies resist 90%
						WeightI = 0.10f;
						WeightJ = 0.90f;
					}
					else if (bBracingJ && !bBracingI)
					{
						WeightI = 0.90f;
						WeightJ = 0.10f;
					}
					else if (bMovingI && !bMovingJ && !bBracingJ)
					{
						// Idle non-bracing friendly yields 80% + lateral slide to part ranks for Hero / charging cavalry
						WeightI = 0.20f;
						WeightJ = 0.80f;
						const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Normal : Units.Vel2D[UnitI].GetSafeNormal();
						FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
						if (FVector2f::DotProduct(Perp, Delta) < 0.0f)
						{
							Perp = -Perp;
						}
						LateralSlideJ = Perp * (Overlap * 0.35f);
					}
					else if (bMovingJ && !bMovingI && !bBracingI)
					{
						WeightI = 0.80f;
						WeightJ = 0.20f;
						const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
						FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
						if (FVector2f::DotProduct(Perp, -Delta) < 0.0f)
						{
							Perp = -Perp;
						}
						LateralSlideI = Perp * (Overlap * 0.35f);
					}
					else
					{
						const float InvI = 1.0f / FMath::Max(1.0f, EffMassI);
						const float InvJ = 1.0f / FMath::Max(1.0f, EffMassJ);
						const float InvSum = InvI + InvJ;
						WeightI = InvI / InvSum;
						WeightJ = InvJ / InvSum;

						// Hero or heavier faster friendly (e.g. charging cavalry passing infantry) parts friendly ranks laterally
						const bool bIHeavyCharger = (bHeroI && !bHeroJ) || (!bBracingJ && EffMassI > EffMassJ * 1.35f && Units.Vel2D[UnitI].SizeSquared() > Units.Vel2D[UnitJ].SizeSquared() + 6400.0f);
						const bool bJHeavyCharger = (bHeroJ && !bHeroI) || (!bBracingI && EffMassJ > EffMassI * 1.35f && Units.Vel2D[UnitJ].SizeSquared() > Units.Vel2D[UnitI].SizeSquared() + 6400.0f);
						if (bIHeavyCharger && !bBracingJ)
						{
							WeightI = 0.15f;
							WeightJ = 0.85f;
							const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Normal : Units.Vel2D[UnitI].GetSafeNormal();
							FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
							if (FVector2f::DotProduct(Perp, Delta) < 0.0f)
							{
								Perp = -Perp;
							}
							LateralSlideJ = Perp * (Overlap * 0.45f);
						}
						else if (bJHeavyCharger && !bBracingI)
						{
							WeightI = 0.85f;
							WeightJ = 0.15f;
							const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
							FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
							if (FVector2f::DotProduct(Perp, -Delta) < 0.0f)
							{
								Perp = -Perp;
							}
							LateralSlideI = Perp * (Overlap * 0.45f);
						}
					}

					Units.Pos2D[UnitI] -= Normal * (Overlap * WeightI) - LateralSlideI;
					Units.Pos2D[UnitJ] += Normal * (Overlap * WeightJ) + LateralSlideJ;
				}
				else
				{
					// --- Enemy vs Enemy: Hard Frontline Block + Charge Momentum Override ---
					float EnemyYieldI = 0.5f;
					float EnemyYieldJ = 0.5f;
					if (bBracingI && !bBracingJ && EffMassI > EffMassJ * 1.25f)
					{
						// Ground-anchored braced phalanx yields almost zero ground against unbraced attacker
						EnemyYieldI = 0.05f;
						EnemyYieldJ = 0.95f;
					}
					else if (bBracingJ && !bBracingI && EffMassJ > EffMassI * 1.25f)
					{
						EnemyYieldI = 0.95f;
						EnemyYieldJ = 0.05f;
					}
					else
					{
						const float InvMassI = 1.0f / FMath::Max(1.0f, EffMassI);
						const float InvMassJ = 1.0f / FMath::Max(1.0f, EffMassJ);
						const float InvMassSum = InvMassI + InvMassJ;
						EnemyYieldI = InvMassI / InvMassSum;
						EnemyYieldJ = InvMassJ / InvMassSum;
					}

					Units.Pos2D[UnitI] -= Normal * (Overlap * EnemyYieldI);
					Units.Pos2D[UnitJ] += Normal * (Overlap * EnemyYieldJ);

					if (Iter == 0)
					{
						const float ClosingSpeed = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Normal);
						if (ClosingSpeed > 85.0f)
						{
							const float InwardSpeedI = FVector2f::DotProduct(Units.Vel2D[UnitI], Normal);
							const float InwardSpeedJ = FVector2f::DotProduct(Units.Vel2D[UnitJ], -Normal);

							const bool bIAttacker = (InwardSpeedI >= InwardSpeedJ);
							const int32 Attacker = bIAttacker ? UnitI : UnitJ;
							const int32 Defender = bIAttacker ? UnitJ : UnitI;
							const FVector2f AttackNormal = bIAttacker ? Normal : (-Normal);
							const float EffMassAttacker = bIAttacker ? EffMassI : EffMassJ;
							const float EffMassDefender = bIAttacker ? EffMassJ : EffMassI;
							const float AttackerChargeMult = bIAttacker ? ChargeMultI : ChargeMultJ;
							const bool bDefenderBracing = bIAttacker ? bBracingJ : bBracingI;

							bool bDefenderCountersAttacker = false;
							const int32 AttackerSq = Units.SquadIndex[Attacker];
							const int32 DefenderSq = Units.SquadIndex[Defender];
							if (Squads.IsValidIndex(DefenderSq) && Squads.IsValidIndex(AttackerSq))
							{
								const FGameplayTag& AttackerCat = Squads[AttackerSq].TroopCategoryTag;
								if (AttackerCat.IsValid())
								{
									bDefenderCountersAttacker = Squads[DefenderSq].CounterBonusTargets.HasTag(AttackerCat);
								}
							}

							if (bDefenderBracing && (EffMassDefender > EffMassAttacker * 1.25f || bDefenderCountersAttacker))
							{
								// 1. Braced Spear Counter-Stop!
								const float InwardVel = FVector2f::DotProduct(Units.Vel2D[Attacker], AttackNormal);
								if (InwardVel > 0.0f)
								{
									Units.Vel2D[Attacker] -= AttackNormal * InwardVel;
								}

								if (Units.StaggerTimer[Attacker] <= 0.05f)
								{
									Units.StaggerTimer[Attacker] = 0.30f;
									const float CounterMult = bDefenderCountersAttacker ? 1.35f : 0.85f;
									const float SpeedFactor = FMath::Clamp(ClosingSpeed / 260.0f, 0.8f, 1.8f);
									ApplyCollisionImpactDamage(Defender, Attacker, Units.AttackDamage[Defender] * CounterMult * SpeedFactor);
								}
							}
							else if ((EffMassAttacker * AttackerChargeMult) > (EffMassDefender * 1.45f))
							{
								// 2. Heavy Cavalry Trample / Knockback!
								if (Units.StaggerTimer[Defender] <= 0.05f)
								{
									const float ImpulseSpeed = FMath::Clamp(ClosingSpeed * 1.35f, 300.0f, 620.0f);
									Units.Pos2D[Defender] += AttackNormal * FMath::Min(28.0f, Overlap * 0.65f + 10.0f);
									Units.Vel2D[Defender] = AttackNormal * ImpulseSpeed;
									Units.Vel2D[Attacker] *= 0.86f;
									Units.StaggerTimer[Defender] = 0.55f;

									const float TrampleDamage = Units.AttackDamage[Attacker] * 0.85f * AttackerChargeMult;
									ApplyCollisionImpactDamage(Attacker, Defender, TrampleDamage);

									if (Squads.IsValidIndex(DefenderSq))
									{
										const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[DefenderSq].InitialCount));
										Squads[DefenderSq].CurrentMorale = FMath::Max(0.0f, Squads[DefenderSq].CurrentMorale - 16.0f * InvInitialSize);
										// Buckling frontline shock pushes unbraced squad's formation anchor back slightly
										const float InvSquadSize = 1.0f / static_cast<float>(FMath::Max(1, Squads[DefenderSq].AliveCount));
										Squads[DefenderSq].TargetAnchorPos2D += AttackNormal * (95.0f * InvSquadSize * 6.0f);
									}
								}
							}
							else
							{
								// Standard hard frontline momentum stop proportional to yield weights
								const float RelVelAlongNormal = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Normal);
								if (RelVelAlongNormal > 0.0f)
								{
									Units.Vel2D[UnitI] -= Normal * (RelVelAlongNormal * EnemyYieldI);
									Units.Vel2D[UnitJ] += Normal * (RelVelAlongNormal * EnemyYieldJ);
								}
							}
						}
					}
				}
			}
		}
	}

	// 5. Enforce Battlefield World Bounds, SC2 Cliffs/Ramps, Dynamic Obstacles, and Deep Unfrozen Water
	auto IsWorldPosPassableFromCell = [this](FIntPoint PrevCell, FVector2f CandidatePos) -> bool
	{
		if (!BattleField.IsValidGrid())
		{
			return true;
		}
		const FIntPoint NextCell = BattleField.WorldToCell(CandidatePos);
		if (!BattleField.IsValidCell(NextCell))
		{
			return false;
		}

		const FWSFBattleCell& DestCell = BattleField.GetCell(NextCell);
		if (DestCell.IsBlocked())
		{
			return false;
		}
		if (DestCell.WaterDepth >= WSFBattleSimInternal::DeepWaterImpassableDepth && !DestCell.ElementState.bFrozenSurface)
		{
			return false;
		}

		if (NextCell == PrevCell || !BattleField.IsValidCell(PrevCell))
		{
			return true;
		}

		const int32 DX = FMath::Abs(NextCell.X - PrevCell.X);
		const int32 DY = FMath::Abs(NextCell.Y - PrevCell.Y);
		if (DX <= 1 && DY <= 1)
		{
			return BattleField.CanTraverseBetweenAdjacentCells(
				PrevCell.X,
				PrevCell.Y,
				NextCell.X,
				NextCell.Y,
				WSFBattleSimInternal::DefaultMaxClimbDelta);
		}

		const FWSFBattleCell& SrcCell = BattleField.GetCell(PrevCell);
		const int32 CliffDiff = FMath::Abs(static_cast<int32>(DestCell.CliffLevel) - static_cast<int32>(SrcCell.CliffLevel));
		return (CliffDiff == 0) || (CliffDiff == 1 && (SrcCell.bIsRamp || DestCell.bIsRamp));
	};

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		const float R = Units.Radius[UnitIdx];
		FVector2f Candidate = Units.Pos2D[UnitIdx];
		Candidate.X = FMath::Clamp(Candidate.X, FieldMin.X + R, FMath::Max(FieldMin.X + R, FieldMax.X - R));
		Candidate.Y = FMath::Clamp(Candidate.Y, FieldMin.Y + R, FMath::Max(FieldMin.Y + R, FieldMax.Y - R));

		const FVector2f PrevPos = Units.PrevPos2D[UnitIdx];
		const FIntPoint PrevCell = BattleField.WorldToCell(PrevPos);

		// Allow escape if previous cell itself became blocked; otherwise strictly enforce SC2 cliff/obstacle passability
		const bool bPrevCellValidAndBlocked = BattleField.IsValidCell(PrevCell) && BattleField.GetCell(PrevCell).IsBlocked();
		if (!bPrevCellValidAndBlocked && !IsWorldPosPassableFromCell(PrevCell, Candidate))
		{
			const FVector2f SlideX(Candidate.X, PrevPos.Y);
			const FVector2f SlideY(PrevPos.X, Candidate.Y);

			if (IsWorldPosPassableFromCell(PrevCell, SlideX))
			{
				Candidate = SlideX;
				Units.Vel2D[UnitIdx].Y = 0.0f;
			}
			else if (IsWorldPosPassableFromCell(PrevCell, SlideY))
			{
				Candidate = SlideY;
				Units.Vel2D[UnitIdx].X = 0.0f;
			}
			else
			{
				Candidate = PrevPos;
				Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
			}
		}

		Units.Pos2D[UnitIdx] = Candidate;
	}
}

void FWSFBattleSimulation::StepUnitCombatAndProjectiles(float FixedDt)
{
	const float HighGroundRangePerCliff = ActiveRuleConfig ? ActiveRuleConfig->HighGroundRangeBonusPerCliff : 0.15f;
	const float HighGroundDmgPerCliff = ActiveRuleConfig ? ActiveRuleConfig->HighGroundDamageBonusPerCliff : 0.12f;
	const float LowToHighAccPenalty = ActiveRuleConfig ? ActiveRuleConfig->LowToHighAccuracyPenalty : 0.25f;
	const float FlankShockMult = ActiveRuleConfig ? ActiveRuleConfig->FlankMoraleShockMultiplier : 1.5f;
	const float RearShockMult = ActiveRuleConfig ? ActiveRuleConfig->RearMoraleShockMultiplier : 2.2f;
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 45.0f;
	const float SurroundStaggerMax = ActiveRuleConfig ? ActiveRuleConfig->SurroundStaggerVulnerabilityMax : 1.75f;
	const float DownwindArcBonus = ActiveRuleConfig ? ActiveRuleConfig->DownwindArcRangeBonus : 0.15f;

	const bool bNightBattle = Environment.IsNightBattle();
	const FVector2f WindVector = Environment.GetWindVector();
	const FVector2f WindDirNorm = (Environment.WindStrength > KINDA_SMALL_NUMBER && !Environment.WindDirection.IsNearlyZero())
		? Environment.WindDirection.GetSafeNormal()
		: FVector2f::ZeroVector;

	auto GrantCombatRage = [this](FWSFFactionId SideFaction, float RageAmount)
	{
		if (RageAmount <= 0.0f)
		{
			return;
		}
		for (FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == SideFaction
				&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
				&& Units.bAlive[Hero.UnitSoAIndex])
			{
				Hero.CurrentRage = FMath::Min(Hero.MaxRage, Hero.CurrentRage + RageAmount);
			}
		}
	};

	auto ApplyCombatDamageToUnit = [this, FlankShockMult, RearShockMult, HeroFallenShock, SurroundStaggerMax, &GrantCombatRage](
		int32 AttackerIdx,
		FWSFFactionId AttackerFaction,
		FVector2f AttackSourcePos,
		int32 TargetIdx,
		float RawDamage,
		bool bIsRangedHit)
	{
		if (!Units.bAlive[TargetIdx] || RawDamage <= 0.0f)
		{
			return;
		}

		float DefenseMult = 1.0f;
		const FIntPoint TargetCellCoord = BattleField.WorldToCell(Units.Pos2D[TargetIdx]);
		if (!bIsRangedHit && BattleField.IsValidCell(TargetCellCoord))
		{
			const FWSFBattleCell& TargetCell = BattleField.GetCell(TargetCellCoord);
			if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex) && TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
			{
				DefenseMult = FMath::Max(0.25f, TerrainPalette[TargetCell.TerrainPaletteIndex]->MeleeDefenseMultiplier);
			}
		}

		// Directional flank / rear check
		float DirectionalDmgMult = 1.0f;
		float MoraleShockMult = 1.0f;
		const FVector2f AttackDir = (Units.Pos2D[TargetIdx] - AttackSourcePos).GetSafeNormal();
		if (!AttackDir.IsNearlyZero())
		{
			const int32 TargetSq = Units.SquadIndex[TargetIdx];
			const float RefFacing = Squads.IsValidIndex(TargetSq) ? Squads[TargetSq].FacingRad : Units.FacingRad[TargetIdx];
			const FVector2f TargetFacingVec(FMath::Cos(RefFacing), FMath::Sin(RefFacing));
			const float DirDot = FVector2f::DotProduct(AttackDir, TargetFacingVec);
			if (DirDot > 0.65f)
			{
				// True Rear strike (> ~130 deg behind facing)!
				DirectionalDmgMult = 1.25f;
				MoraleShockMult = RearShockMult;
			}
			else if (DirDot > 0.25f)
			{
				// True Flank strike (> ~104 deg off frontal arc)!
				DirectionalDmgMult = 1.12f;
				MoraleShockMult = FlankShockMult;
			}
		}

		// Hero surround stagger/pressure vulnerability
		if (Units.bIsHero[TargetIdx] != 0 && Heroes.IsValidIndex(Units.HeroRuntimeIndex[TargetIdx]))
		{
			const FWSFHeroBattleRuntime& TargetHero = Heroes[Units.HeroRuntimeIndex[TargetIdx]];
			if (TargetHero.SurroundingEnemyCount >= TargetHero.SurroundPenaltyThreshold)
			{
				const float EncircleAlpha = FMath::Clamp(
					static_cast<float>(TargetHero.SurroundingEnemyCount - TargetHero.SurroundPenaltyThreshold + 2) / 10.0f,
					0.0f,
					1.0f);
				const float VulnMult = FMath::Lerp(1.1f, SurroundStaggerMax, EncircleAlpha);
				DirectionalDmgMult *= FMath::Lerp(1.0f, VulnMult, 0.45f);
				if (!bIsRangedHit && Units.StaggerTimer[TargetIdx] <= 0.0f && RandomStream.FRand() < (0.14f * VulnMult))
				{
					Units.StaggerTimer[TargetIdx] = 0.22f;
				}
			}
		}

		const float EffectiveArmor = FMath::Max(0.0f, Units.Armor[TargetIdx] * DefenseMult);
		const float ArmorMitigation = 100.0f / (100.0f + EffectiveArmor * 2.0f);
		const float FinalDamage = RawDamage * DirectionalDmgMult * ArmorMitigation;

		Units.Health[TargetIdx] -= FinalDamage;
		Units.HitFlashTimer[TargetIdx] = 0.15f;

		const float AttackerRageGain = (AttackerIdx != INDEX_NONE && Units.bIsHero[AttackerIdx] != 0)
			? (FinalDamage * 0.06f + 1.5f)
			: (FinalDamage * 0.022f);
		const float VictimRageGain = (Units.bIsHero[TargetIdx] != 0)
			? (FinalDamage * 0.08f + 1.2f)
			: (FinalDamage * 0.025f);

		GrantCombatRage(AttackerFaction, AttackerRageGain);
		GrantCombatRage(Units.FactionId[TargetIdx], VictimRageGain);

		const int32 TargetSqIdx = Units.SquadIndex[TargetIdx];
		if (!bIsRangedHit && Squads.IsValidIndex(TargetSqIdx) && MoraleShockMult > 1.05f)
		{
			const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[TargetSqIdx].InitialCount));
			Squads[TargetSqIdx].CurrentMorale = FMath::Max(0.0f, Squads[TargetSqIdx].CurrentMorale - 5.5f * MoraleShockMult * InvInitialSize);
		}

		if (Units.Health[TargetIdx] <= 0.0f)
		{
			Units.Health[TargetIdx] = 0.0f;
			Units.bAlive[TargetIdx] = 0;
			Units.Vel2D[TargetIdx] = FVector2f::ZeroVector;
			Units.AnimState[TargetIdx] = EWSFUnitAnimState::Dead;

			if (AttackerIdx != INDEX_NONE)
			{
				const int32 AttackerSqIdx = Units.SquadIndex[AttackerIdx];
				if (Squads.IsValidIndex(AttackerSqIdx))
				{
					Squads[AttackerSqIdx].KillCount += 1;
				}
			}

			if (Squads.IsValidIndex(TargetSqIdx))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[TargetSqIdx].InitialCount));
				Squads[TargetSqIdx].AliveCount = FMath::Max(0, Squads[TargetSqIdx].AliveCount - 1);
				Squads[TargetSqIdx].CurrentMorale = FMath::Max(0.0f, Squads[TargetSqIdx].CurrentMorale - 58.0f * MoraleShockMult * InvInitialSize);
			}
			else if (Units.bIsHero[TargetIdx] != 0)
			{
				const FWSFFactionId FallenFaction = Units.FactionId[TargetIdx];
				for (FWSFSquadRuntime& AlliedSquad : Squads)
				{
					if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
					{
						AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
					}
				}
			}
		}
	};

	auto CanRangedTargetUnitAtNight = [this, bNightBattle](int32 AttackerIdx, int32 TargetIdx, float DistSq) -> bool
	{
		if (!bNightBattle)
		{
			return true;
		}

		const int32 AttackerSq = Units.SquadIndex[AttackerIdx];
		const float BaseNightVision = Squads.IsValidIndex(AttackerSq) ? Squads[AttackerSq].NightVisionRadius : 900.0f;
		const float EffectiveNightVision = BaseNightVision * FMath::Max(0.1f, Environment.GlobalVisionMultiplier);

		if (DistSq <= (EffectiveNightVision * EffectiveNightVision))
		{
			return true;
		}

		// Midnight "Light = Vision" Rule: distant enemies beyond night vision radius are ONLY targetable
		// if carrying a torch OR standing within an illuminated light/fire zone!
		if (Units.bCarriesTorch[TargetIdx] != 0)
		{
			return true;
		}
		return BattleField.IsWorldPosIlluminated(Units.Pos2D[TargetIdx], true, 6.0f);
	};

	// 1. Melee strikes & Ranged projectile launches
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx] || Units.StaggerTimer[UnitIdx] > 0.0f || Units.AttackCooldown[UnitIdx] > 0.0f)
		{
			continue;
		}

		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		if (Squads.IsValidIndex(SqIdx) && Squads[SqIdx].bIsRouting)
		{
			continue;
		}

		const FVector2f AttackerPos = Units.Pos2D[UnitIdx];
		const FWSFFactionId AttackerFaction = Units.FactionId[UnitIdx];
		const FIntPoint AttackerCellCoord = BattleField.WorldToCell(AttackerPos);
		const FWSFBattleCell AttackerCell = BattleField.IsValidCell(AttackerCellCoord)
			? BattleField.GetCell(AttackerCellCoord)
			: FWSFBattleCell();

		const EWSFProjectileTrajectory Trajectory = (Units.bIsHero[UnitIdx] == 0 && Squads.IsValidIndex(SqIdx))
			? Squads[SqIdx].TrajectoryType
			: EWSFProjectileTrajectory::None;

		if (Trajectory == EWSFProjectileTrajectory::None)
		{
			// --- Melee Combat ---
			const float BaseReach = Units.AttackRange[UnitIdx];
			const float QueryReach = BaseReach + Units.Radius[UnitIdx] + 75.0f;

			QueryNeighborScratch.Reset();
			SpatialHash.QueryRadius(AttackerPos, QueryReach, Units.Pos2D, QueryNeighborScratch, UnitIdx);

			int32 PrimaryTarget = INDEX_NONE;
			float PrimaryDistSq = MAX_FLT;

			for (int32 CandidateIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
				{
					continue;
				}

				const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
				const float DistSq = FVector2f::DistSquared(AttackerPos, Units.Pos2D[CandidateIdx]);
				if (DistSq > (MaxStrikeDist * MaxStrikeDist))
				{
					continue;
				}

				const FIntPoint TargetCellCoord = BattleField.WorldToCell(Units.Pos2D[CandidateIdx]);
				if (BattleField.IsValidCell(TargetCellCoord))
				{
					const FWSFBattleCell& TargetCell = BattleField.GetCell(TargetCellCoord);
					const int32 CliffDiff = FMath::Abs(static_cast<int32>(AttackerCell.CliffLevel) - static_cast<int32>(TargetCell.CliffLevel));
					if (CliffDiff > 1 || (CliffDiff == 1 && !AttackerCell.bIsRamp && !TargetCell.bIsRamp))
					{
						continue;
					}
				}

				if (DistSq < PrimaryDistSq)
				{
					PrimaryDistSq = DistSq;
					PrimaryTarget = CandidateIdx;
				}
			}

			if (PrimaryTarget != INDEX_NONE)
			{
				const FVector2f ToPrimary = (Units.Pos2D[PrimaryTarget] - AttackerPos).GetSafeNormal();
				if (!ToPrimary.IsNearlyZero())
				{
					Units.FacingRad[UnitIdx] = FMath::Atan2(ToPrimary.Y, ToPrimary.X);
				}
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Attack;
				Units.AttackCooldown[UnitIdx] = Units.AttackInterval[UnitIdx];

				auto ComputeMeleeDamageAgainst = [&](int32 VictimIdx, float CleaveScale) -> float
				{
					float Dmg = Units.AttackDamage[UnitIdx] * CleaveScale;

					const FIntPoint VictimCellCoord = BattleField.WorldToCell(Units.Pos2D[VictimIdx]);
					if (BattleField.IsValidCell(VictimCellCoord))
					{
						const int32 CliffAdv = static_cast<int32>(AttackerCell.CliffLevel) - static_cast<int32>(BattleField.GetCell(VictimCellCoord).CliffLevel);
						if (CliffAdv > 0)
						{
							Dmg *= (1.0f + static_cast<float>(CliffAdv) * HighGroundDmgPerCliff);
						}
					}

					const int32 VictimSq = Units.SquadIndex[VictimIdx];
					if (Squads.IsValidIndex(SqIdx) && Squads.IsValidIndex(VictimSq))
					{
						const FGameplayTag& VictimCat = Squads[VictimSq].TroopCategoryTag;
						if (VictimCat.IsValid() && Squads[SqIdx].CounterBonusTargets.HasTag(VictimCat))
						{
							Dmg *= 1.35f;
						}
					}
					return Dmg;
				};

				ApplyCombatDamageToUnit(UnitIdx, AttackerFaction, AttackerPos, PrimaryTarget, ComputeMeleeDamageAgainst(PrimaryTarget, 1.0f), false);

				// Hero melee cleave hits up to 2 additional enemies in frontal weapon arc
				if (Units.bIsHero[UnitIdx] != 0 && !ToPrimary.IsNearlyZero())
				{
					int32 ExtraCleaved = 0;
					for (int32 CandidateIdx : QueryNeighborScratch)
					{
						if (CandidateIdx == PrimaryTarget || !Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
						{
							continue;
						}
						const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
						if (FVector2f::DistSquared(AttackerPos, Units.Pos2D[CandidateIdx]) <= (MaxStrikeDist * MaxStrikeDist))
						{
							const FVector2f ToExtra = (Units.Pos2D[CandidateIdx] - AttackerPos).GetSafeNormal();
							if (FVector2f::DotProduct(ToPrimary, ToExtra) >= 0.45f)
							{
								ApplyCombatDamageToUnit(UnitIdx, AttackerFaction, AttackerPos, CandidateIdx, ComputeMeleeDamageAgainst(CandidateIdx, 0.72f), false);
								if (++ExtraCleaved >= 2)
								{
									break;
								}
							}
						}
					}
				}
			}
		}
		else
		{
			// --- Ranged Combat (DirectFlat vs ParabolicArc) ---
			const FWSFSquadRuntime& AttackerSquad = Squads[SqIdx];
			const float BaseRange = Units.AttackRange[UnitIdx];

			// High-ground range bonus + downwind parabolic arc range bonus
			const float MaxPotentialCliffBoost = 1.0f + static_cast<float>(AttackerCell.CliffLevel) * HighGroundRangePerCliff;
			const float MaxSearchRange = BaseRange * MaxPotentialCliffBoost * (1.0f + Environment.WindStrength * DownwindArcBonus);

			int32 ChosenTarget = INDEX_NONE;
			float ChosenTargetDistSq = MAX_FLT;

			auto TryAcceptRangedCandidate = [&](int32 CandidateIdx)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
				{
					return;
				}

				const FVector2f CandidatePos = Units.Pos2D[CandidateIdx];
				const float DistSq = FVector2f::DistSquared(AttackerPos, CandidatePos);
				if (DistSq > (MaxSearchRange * MaxSearchRange) || DistSq < 100.0f)
				{
					return;
				}

				if (!CanRangedTargetUnitAtNight(UnitIdx, CandidateIdx, DistSq))
				{
					return;
				}

				const FIntPoint TargetCellCoord = BattleField.WorldToCell(CandidatePos);
				const int32 TargetCliff = BattleField.IsValidCell(TargetCellCoord)
					? static_cast<int32>(BattleField.GetCell(TargetCellCoord).CliffLevel)
					: 0;
				const int32 CliffDelta = static_cast<int32>(AttackerCell.CliffLevel) - TargetCliff;

				float EffectiveRange = BaseRange * (1.0f + static_cast<float>(FMath::Max(0, CliffDelta)) * HighGroundRangePerCliff);
				if (Trajectory == EWSFProjectileTrajectory::ParabolicArc && Environment.WindStrength > KINDA_SMALL_NUMBER)
				{
					const FVector2f AimDir = (CandidatePos - AttackerPos).GetSafeNormal();
					const float WindAlign = FMath::Max(0.0f, FVector2f::DotProduct(AimDir, WindDirNorm));
					EffectiveRange *= (1.0f + WindAlign * Environment.WindStrength * DownwindArcBonus);
				}

				if (DistSq <= (EffectiveRange * EffectiveRange) && DistSq < ChosenTargetDistSq)
				{
					ChosenTargetDistSq = DistSq;
					ChosenTarget = CandidateIdx;
				}
			};

			// Fast squad-guided target acquisition (O(NumSquads + NumHeroes))
			auto SampleSquadForTarget = [&](const FWSFSquadRuntime& EnemySquad)
			{
				if (EnemySquad.AliveCount <= 0 || EnemySquad.MemberUnitIndices.IsEmpty())
				{
					return;
				}
				const int32 NumMembers = EnemySquad.MemberUnitIndices.Num();
				const int32 StartOffset = RandomStream.RandHelper(NumMembers);
				const int32 MaxChecks = FMath::Min(8, NumMembers);
				for (int32 Check = 0; Check < MaxChecks; ++Check)
				{
					const int32 CandidateUnit = EnemySquad.MemberUnitIndices[(StartOffset + Check * 3) % NumMembers];
					if (Units.bAlive[CandidateUnit])
					{
						TryAcceptRangedCandidate(CandidateUnit);
						if (ChosenTarget != INDEX_NONE)
						{
							return;
						}
					}
				}
			};

			if (Squads.IsValidIndex(AttackerSquad.TargetEnemySquadIndex))
			{
				SampleSquadForTarget(Squads[AttackerSquad.TargetEnemySquadIndex]);
			}

			if (ChosenTarget == INDEX_NONE)
			{
				for (const FWSFSquadRuntime& EnemySquad : Squads)
				{
					if (EnemySquad.FactionId != AttackerFaction && EnemySquad.AliveCount > 0)
					{
						const float AnchorDistSq = FVector2f::DistSquared(AttackerPos, EnemySquad.AnchorPos2D);
						if (AnchorDistSq <= FMath::Square(MaxSearchRange + 450.0f))
						{
							SampleSquadForTarget(EnemySquad);
						}
					}
				}
			}

			for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
			{
				if (EnemyHero.FactionId != AttackerFaction
					&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
					&& Units.bAlive[EnemyHero.UnitSoAIndex])
				{
					TryAcceptRangedCandidate(EnemyHero.UnitSoAIndex);
				}
			}

			if (ChosenTarget != INDEX_NONE)
			{
				const FVector2f TargetPos = Units.Pos2D[ChosenTarget];
				const FIntPoint TargetCellCoord = BattleField.WorldToCell(TargetPos);
				const FWSFBattleCell TargetCell = BattleField.IsValidCell(TargetCellCoord)
					? BattleField.GetCell(TargetCellCoord)
					: FWSFBattleCell();

				const int32 CliffDelta = static_cast<int32>(AttackerCell.CliffLevel) - static_cast<int32>(TargetCell.CliffLevel);
				const float ElevDmgBonus = 1.0f + static_cast<float>(FMath::Max(0, CliffDelta)) * HighGroundDmgPerCliff;

				// Compute accuracy penalty from Low->High shooting, DenseSmoke occlusion, and terrain cover
				float AccuracyPenalty = 0.0f;
				if (CliffDelta < 0)
				{
					AccuracyPenalty += LowToHighAccPenalty * static_cast<float>(FMath::Min(2, -CliffDelta));
				}

				const FIntPoint MidCellCoord = BattleField.WorldToCell((AttackerPos + TargetPos) * 0.5f);
				const bool bSmokeOccluded = AttackerCell.ElementState.bObscuredBySmoke
					|| TargetCell.ElementState.bObscuredBySmoke
					|| (BattleField.IsValidCell(MidCellCoord) && BattleField.GetCell(MidCellCoord).ElementState.bObscuredBySmoke);
				if (bSmokeOccluded)
				{
					AccuracyPenalty += 0.35f;
				}

				if (TargetCell.HasObstacleFlag(EWSFCellObstacleFlags::PartialCover))
				{
					AccuracyPenalty += 0.18f;
				}
				if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex) && TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
				{
					AccuracyPenalty += TerrainPalette[TargetCell.TerrainPaletteIndex]->RangedEvasionBonus;
				}

				AccuracyPenalty = FMath::Clamp(AccuracyPenalty, 0.0f, 0.85f);

				// Lead moving target slightly & apply scatter proportional to AccuracyPenalty
				FVector2f AimedXY = TargetPos + Units.Vel2D[ChosenTarget] * 0.25f;
				if (AccuracyPenalty > 0.01f && RandomStream.FRand() < AccuracyPenalty)
				{
					const float ScatterAngle = RandomStream.FRandRange(0.0f, UE_TWO_PI);
					const float ScatterRadius = RandomStream.FRandRange(95.0f, 160.0f + 220.0f * AccuracyPenalty);
					AimedXY += FVector2f(FMath::Cos(ScatterAngle), FMath::Sin(ScatterAngle)) * ScatterRadius;
				}

				const FVector2f AimDir2D = (AimedXY - AttackerPos).GetSafeNormal();
				if (!AimDir2D.IsNearlyZero())
				{
					Units.FacingRad[UnitIdx] = FMath::Atan2(AimDir2D.Y, AimDir2D.X);
				}
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Attack;
				Units.AttackCooldown[UnitIdx] = Units.AttackInterval[UnitIdx];

				const float StartZ = BattleField.SampleSurfaceHeight(AttackerPos) + 95.0f;
				const float TargetZ = BattleField.SampleSurfaceHeight(AimedXY) + ((Trajectory == EWSFProjectileTrajectory::DirectFlat) ? 68.0f : 15.0f);

				float ProjDamage = Units.AttackDamage[UnitIdx] * ElevDmgBonus;
				const int32 ChosenSq = Units.SquadIndex[ChosenTarget];
				if (Squads.IsValidIndex(ChosenSq)
					&& Squads[ChosenSq].TroopCategoryTag.IsValid()
					&& AttackerSquad.CounterBonusTargets.HasTag(Squads[ChosenSq].TroopCategoryTag))
				{
					ProjDamage *= 1.30f;
				}

				FWSFProjectileInstance Proj;
				Proj.PrevPos3D = FVector3f(AttackerPos.X, AttackerPos.Y, StartZ);
				Proj.Pos3D = Proj.PrevPos3D;
				Proj.SourceFactionId = AttackerFaction;
				Proj.SourceUnitIndex = UnitIdx;
				Proj.TrajectoryType = Trajectory;
				Proj.Damage = ProjDamage;
				Proj.bActive = true;

				const float ProjSpeed = FMath::Max(300.0f, AttackerSquad.ProjectileSpeed);
				if (Trajectory == EWSFProjectileTrajectory::DirectFlat)
				{
					const FVector3f Delta3D(AimedXY.X - AttackerPos.X, AimedXY.Y - AttackerPos.Y, TargetZ - StartZ);
					Proj.Vel3D = Delta3D.GetSafeNormal() * ProjSpeed;
					Proj.SplashRadius = 0.0f;
					Proj.KnockbackImpulse = 40.0f;
					Proj.bBreaksFrozenIce = false;
					Proj.RemainingLifetime = FMath::Clamp(MaxSearchRange / ProjSpeed + 0.5f, 0.8f, 3.5f);
				}
				else // EWSFProjectileTrajectory::ParabolicArc
				{
					const FVector2f DeltaXY = AimedXY - AttackerPos;
					const float HorizDist = FMath::Max(60.0f, DeltaXY.Size());
					const float HorizSpeed = ProjSpeed * 0.82f;
					const float FlightTime = FMath::Clamp(HorizDist / HorizSpeed, 0.30f, 3.8f);

					const FVector2f VelXY = DeltaXY / FlightTime;
					const float VelZ = ((TargetZ - StartZ) + 0.5f * WSFBattleSimInternal::ProjectileGravityZ * FlightTime * FlightTime) / FlightTime;

					Proj.Vel3D = FVector3f(VelXY.X, VelXY.Y, VelZ);

					const bool bHeavySiegeShot = WSFBattleSimInternal::IsSiegeSquad(AttackerSquad) || Units.AttackDamage[UnitIdx] >= 45.0f;
					Proj.SplashRadius = bHeavySiegeShot ? 190.0f : 0.0f;
					Proj.KnockbackImpulse = bHeavySiegeShot ? 340.0f : 0.0f;
					Proj.bBreaksFrozenIce = bHeavySiegeShot;
					Proj.RemainingLifetime = FlightTime + 1.2f;
				}

				Projectiles.Add(Proj);
			}
		}
	}

	// 2. Step Active 3D Dual-Track Projectiles
	if (Projectiles.IsEmpty())
	{
		return;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D - FVector2f(200.0f, 200.0f);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth + 200.0f, WorldHeight + 200.0f);

	for (FWSFProjectileInstance& Proj : Projectiles)
	{
		if (!Proj.bActive)
		{
			continue;
		}

		Proj.PrevPos3D = Proj.Pos3D;
		Proj.RemainingLifetime -= FixedDt;
		if (Proj.RemainingLifetime <= 0.0f)
		{
			Proj.bActive = false;
			continue;
		}

		if (Proj.TrajectoryType == EWSFProjectileTrajectory::DirectFlat)
		{
			// --- DirectFlat: blocked by terrain ridges, StaticBlock/DynamicBlock walls/gates, or first frontline enemy ---
			Proj.Pos3D += Proj.Vel3D * FixedDt;
			const FVector2f PrevXY(Proj.PrevPos3D.X, Proj.PrevPos3D.Y);
			const FVector2f CurXY(Proj.Pos3D.X, Proj.Pos3D.Y);

			if (CurXY.X < FieldMin.X || CurXY.X > FieldMax.X || CurXY.Y < FieldMin.Y || CurXY.Y > FieldMax.Y)
			{
				Proj.bActive = false;
				continue;
			}

			// Sub-step check along 3D ray for terrain ridge & wall/gate occlusion
			const float StepLen2D = FVector2f::Distance(PrevXY, CurXY);
			const int32 SubSamples = FMath::Clamp(FMath::CeilToInt(StepLen2D / FMath::Max(25.0f, BattleField.CellSize * 0.45f)), 1, 8);
			bool bBlockedByTerrainOrObstacle = false;
			float BlockedFraction = 1.0f;

			for (int32 SampleIdx = 1; SampleIdx <= SubSamples; ++SampleIdx)
			{
				const float Alpha = static_cast<float>(SampleIdx) / static_cast<float>(SubSamples);
				const FVector3f SamplePos = FMath::Lerp(Proj.PrevPos3D, Proj.Pos3D, Alpha);
				const FVector2f SampleXY(SamplePos.X, SamplePos.Y);

				if (SamplePos.Z < (BattleField.SampleGroundHeight(SampleXY) + 20.0f))
				{
					bBlockedByTerrainOrObstacle = true;
					BlockedFraction = Alpha;
					break;
				}

				const FIntPoint SampleCellCoord = BattleField.WorldToCell(SampleXY);
				if (BattleField.IsValidCell(SampleCellCoord))
				{
					const FWSFBattleCell& Cell = BattleField.GetCell(SampleCellCoord);
					if (Cell.HasObstacleFlag(EWSFCellObstacleFlags::StaticBlock)
						|| Cell.HasObstacleFlag(EWSFCellObstacleFlags::DynamicBlock))
					{
						bBlockedByTerrainOrObstacle = true;
						BlockedFraction = Alpha;
						break;
					}

					if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex)
						&& TerrainPalette[Cell.TerrainPaletteIndex] != nullptr
						&& TerrainPalette[Cell.TerrainPaletteIndex]->bBlocksDirectProjectiles)
					{
						bBlockedByTerrainOrObstacle = true;
						BlockedFraction = Alpha;
						break;
					}
				}
			}

			const FVector2f EffectiveEndXY = FMath::Lerp(PrevXY, CurXY, BlockedFraction);
			const FVector2f MidXY = (PrevXY + EffectiveEndXY) * 0.5f;
			const float HalfSeg = FVector2f::Distance(PrevXY, EffectiveEndXY) * 0.5f;

			QueryNeighborScratch.Reset();
			SpatialHash.QueryRadius(MidXY, HalfSeg + 75.0f, Units.Pos2D, QueryNeighborScratch);

			int32 HitEnemyIdx = INDEX_NONE;
			float ClosestAlongRaySq = MAX_FLT;

			for (int32 CandidateIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
				{
					continue;
				}

				const FVector2f UnitPos = Units.Pos2D[CandidateIdx];
				const float HitRadius = Units.Radius[CandidateIdx] + 10.0f;
				if (WSFBattleSimInternal::PointToSegmentDistSq2D(UnitPos, PrevXY, EffectiveEndXY) > (HitRadius * HitRadius))
				{
					continue;
				}

				// Verify vertical height alignment with soldier body
				const float UnitBaseZ = BattleField.SampleSurfaceHeight(UnitPos);
				const float ProjMidZ = (Proj.PrevPos3D.Z + Proj.Pos3D.Z) * 0.5f;
				if (ProjMidZ < (UnitBaseZ - 15.0f) || ProjMidZ > (UnitBaseZ + 165.0f))
				{
					continue;
				}

				const float DistFromStartSq = FVector2f::DistSquared(PrevXY, UnitPos);
				if (DistFromStartSq < ClosestAlongRaySq)
				{
					ClosestAlongRaySq = DistFromStartSq;
					HitEnemyIdx = CandidateIdx;
				}
			}

			if (HitEnemyIdx != INDEX_NONE)
			{
				float FlatBoltDamage = Proj.Damage;
				const int32 HitSq = Units.SquadIndex[HitEnemyIdx];
				const bool bHitUnitBracing = Squads.IsValidIndex(HitSq) && Squads[HitSq].bIsBracing && !Squads[HitSq].bIsRouting;
				if (bHitUnitBracing)
				{
					// Braced units with raised shields/formations take 40% less flat bolt damage!
					FlatBoltDamage *= 0.60f;
				}

				const int32 ValidAttacker = Units.bAlive.IsValidIndex(Proj.SourceUnitIndex) ? Proj.SourceUnitIndex : INDEX_NONE;
				const FVector2f BoltFlightDir = FVector2f(Proj.Vel3D.X, Proj.Vel3D.Y).GetSafeNormal();
				const FVector2f TrueAttackOrigin = Units.Pos2D[HitEnemyIdx] - BoltFlightDir * 250.0f;
				ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, TrueAttackOrigin, HitEnemyIdx, FlatBoltDamage, true);

				if (Proj.ApplyElementIndex != 0)
				{
					SandboxApplySurfaceElementCircle(
						Units.Pos2D[HitEnemyIdx],
						BattleField.CellSize * 0.7f,
						static_cast<EWSFBuiltinElementType>(Proj.ApplyElementIndex),
						45);
				}

				Proj.bActive = false;
			}
			else if (bBlockedByTerrainOrObstacle)
			{
				Proj.bActive = false;
			}
		}
		else // EWSFProjectileTrajectory::ParabolicArc
		{
			// --- ParabolicArc: true ballistic arc clearing frontlines, drifted by wind, AoE / ice-shattering on impact ---
			Proj.Vel3D.X += WindVector.X * (320.0f * DownwindArcBonus) * FixedDt;
			Proj.Vel3D.Y += WindVector.Y * (320.0f * DownwindArcBonus) * FixedDt;
			Proj.Vel3D.Z -= WSFBattleSimInternal::ProjectileGravityZ * FixedDt;
			Proj.Pos3D += Proj.Vel3D * FixedDt;

			const FVector2f CurXY(Proj.Pos3D.X, Proj.Pos3D.Y);
			if (CurXY.X < FieldMin.X || CurXY.X > FieldMax.X || CurXY.Y < FieldMin.Y || CurXY.Y > FieldMax.Y)
			{
				Proj.bActive = false;
				continue;
			}

			const float SurfaceZ = BattleField.SampleSurfaceHeight(CurXY);
			bool bImpacted = (Proj.Pos3D.Z <= SurfaceZ);
			int32 DirectHitUnit = INDEX_NONE;

			// Descending arrows/boulders can strike an enemy unit's torso before touching ground
			if (!bImpacted && Proj.Vel3D.Z < 0.0f && Proj.Pos3D.Z <= (SurfaceZ + 135.0f))
			{
				QueryNeighborScratch.Reset();
				SpatialHash.QueryRadius(CurXY, 75.0f, Units.Pos2D, QueryNeighborScratch);
				float ClosestSq = MAX_FLT;
				for (int32 CandidateIdx : QueryNeighborScratch)
				{
					if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
					{
						continue;
					}
					const float HitRad = Units.Radius[CandidateIdx] + 12.0f;
					const float DSq = FVector2f::DistSquared(CurXY, Units.Pos2D[CandidateIdx]);
					if (DSq <= (HitRad * HitRad) && DSq < ClosestSq)
					{
						ClosestSq = DSq;
						DirectHitUnit = CandidateIdx;
					}
				}
				if (DirectHitUnit != INDEX_NONE)
				{
					bImpacted = true;
				}
			}

			if (bImpacted)
			{
				const FVector2f ImpactXY = (DirectHitUnit != INDEX_NONE) ? Units.Pos2D[DirectHitUnit] : CurXY;
				const FVector2f ArcHorizDir = FVector2f(Proj.Vel3D.X, Proj.Vel3D.Y).GetSafeNormal();
				const int32 ValidAttacker = Units.bAlive.IsValidIndex(Proj.SourceUnitIndex) ? Proj.SourceUnitIndex : INDEX_NONE;
				const FVector2f SourcePrevXY = !ArcHorizDir.IsNearlyZero()
					? (ImpactXY - ArcHorizDir * 300.0f)
					: ((ValidAttacker != INDEX_NONE) ? Units.Pos2D[ValidAttacker] : FVector2f(Proj.PrevPos3D.X, Proj.PrevPos3D.Y));

				if (Proj.ApplyElementIndex != 0)
				{
					SandboxApplySurfaceElementCircle(
						ImpactXY,
						FMath::Max(BattleField.CellSize * 0.8f, Proj.SplashRadius),
						static_cast<EWSFBuiltinElementType>(Proj.ApplyElementIndex),
						50);
				}

				// Frozen river ice-shattering boulder / firebomb mechanic!
				if ((Proj.bBreaksFrozenIce || Proj.ApplyElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
					&& BattleField.IsValidGrid())
				{
					const float ShatterRadius = FMath::Max(BattleField.CellSize * 0.85f, Proj.SplashRadius);
					const FIntPoint MinC = BattleField.WorldToCell(ImpactXY - FVector2f(ShatterRadius, ShatterRadius));
					const FIntPoint MaxC = BattleField.WorldToCell(ImpactXY + FVector2f(ShatterRadius, ShatterRadius));
					const int32 CMinX = FMath::Clamp(MinC.X, 0, BattleField.GridWidth - 1);
					const int32 CMaxX = FMath::Clamp(MaxC.X, 0, BattleField.GridWidth - 1);
					const int32 CMinY = FMath::Clamp(MinC.Y, 0, BattleField.GridHeight - 1);
					const int32 CMaxY = FMath::Clamp(MaxC.Y, 0, BattleField.GridHeight - 1);

					bool bShatteredAnyIce = false;
					for (int32 CY = CMinY; CY <= CMaxY; ++CY)
					{
						for (int32 CX = CMinX; CX <= CMaxX; ++CX)
						{
							if (FVector2f::DistSquared(BattleField.CellToWorldCenter(CX, CY), ImpactXY) > (ShatterRadius * ShatterRadius))
							{
								continue;
							}

							FWSFBattleCell& Cell = BattleField.GetCellMutable(CX, CY);
							if (Cell.ElementState.bFrozenSurface && Cell.WaterDepth > 40.0f)
							{
								Cell.ElementState.bFrozenSurface = 0;
								bShatteredAnyIce = true;

								// Heavy drowning damage to all units plunging through shattered river ice!
								const FVector2f ShatteredCenter = BattleField.CellToWorldCenter(CX, CY);
								QueryNeighborScratch.Reset();
								SpatialHash.QueryRadius(ShatteredCenter, BattleField.CellSize * 0.85f, Units.Pos2D, QueryNeighborScratch);
								for (int32 PlungedUnit : QueryNeighborScratch)
								{
									if (Units.bAlive[PlungedUnit] && BattleField.WorldToCell(Units.Pos2D[PlungedUnit]) == FIntPoint(CX, CY))
									{
										const float DrownDmg = (Cell.WaterDepth >= WSFBattleSimInternal::DeepWaterImpassableDepth)
											? (Units.MaxHealth[PlungedUnit] * 2.0f)
											: 95.0f;
										ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, ImpactXY, PlungedUnit, DrownDmg, true);
									}
								}
							}
						}
					}

					if (bShatteredAnyIce)
					{
						++TerrainRenderRevision;
						bFlowFieldsDirty = true;
					}
				}

				// Apply AoE splash or single-arrow impact damage
				if (Proj.SplashRadius > 1.0f)
				{
					QueryNeighborScratch.Reset();
					SpatialHash.QueryRadius(ImpactXY, Proj.SplashRadius + 45.0f, Units.Pos2D, QueryNeighborScratch);
					for (int32 HitIdx : QueryNeighborScratch)
					{
						if (!Units.bAlive[HitIdx] || Units.FactionId[HitIdx] == Proj.SourceFactionId)
						{
							continue;
						}
						const float Dist = FVector2f::Distance(ImpactXY, Units.Pos2D[HitIdx]);
						if (Dist <= (Proj.SplashRadius + Units.Radius[HitIdx]))
						{
							const float Falloff = FMath::Clamp(1.0f - (Dist / (Proj.SplashRadius + Units.Radius[HitIdx])) * 0.55f, 0.35f, 1.0f);
							ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, SourcePrevXY, HitIdx, Proj.Damage * Falloff, true);

							if (Proj.KnockbackImpulse > 0.0f && Units.bAlive[HitIdx])
							{
								const FVector2f PushDir = (Units.Pos2D[HitIdx] - ImpactXY).GetSafeNormal();
								Units.Vel2D[HitIdx] += (PushDir.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : PushDir) * (Proj.KnockbackImpulse * Falloff);
								Units.StaggerTimer[HitIdx] = FMath::Max(Units.StaggerTimer[HitIdx], 0.30f);
							}
						}
					}
				}
				else
				{
					int32 VictimIdx = DirectHitUnit;
					if (VictimIdx == INDEX_NONE)
					{
						QueryNeighborScratch.Reset();
						SpatialHash.QueryRadius(ImpactXY, 70.0f, Units.Pos2D, QueryNeighborScratch);
						float ClosestSq = MAX_FLT;
						for (int32 CandidateIdx : QueryNeighborScratch)
						{
							if (Units.bAlive[CandidateIdx] && Units.FactionId[CandidateIdx] != Proj.SourceFactionId)
							{
								const float MaxArrowHit = Units.Radius[CandidateIdx] + 18.0f;
								const float DSq = FVector2f::DistSquared(ImpactXY, Units.Pos2D[CandidateIdx]);
								if (DSq <= (MaxArrowHit * MaxArrowHit) && DSq < ClosestSq)
								{
									ClosestSq = DSq;
									VictimIdx = CandidateIdx;
								}
							}
						}
					}

					if (VictimIdx != INDEX_NONE)
					{
						ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, SourcePrevXY, VictimIdx, Proj.Damage, true);
					}
				}

				Proj.bActive = false;
			}
		}
	}

	Projectiles.RemoveAllSwap([](const FWSFProjectileInstance& Item)
	{
		return !Item.bActive;
	}, EAllowShrinking::No);
}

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
	FinalResult.ElapsedBattleSeconds = ElapsedCombatSeconds;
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

uint8 FWSFBattleSimulation::ResolveElementTagToIndex(const FGameplayTag& ElementTag) const
{
	if (!ElementTag.IsValid())
	{
		return static_cast<uint8>(EWSFBuiltinElementType::None);
	}

	if (WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Fire"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Flame"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Burn")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::Fire);
	}

	if (WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Oil"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Pitch"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Fuel")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::FlammableOil);
	}

	if (WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Smoke"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Steam"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Mist"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Fog")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
	}

	if (WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Mud"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Bog"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Mire"))
		|| WSFBattleSimInternal::TagContainsKeyword(ElementTag, TEXT("Swamp")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::MudBog);
	}

	return static_cast<uint8>(EWSFBuiltinElementType::None);
}
