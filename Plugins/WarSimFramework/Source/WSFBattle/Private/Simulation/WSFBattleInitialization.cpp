// Copyright WarSim Team. All Rights Reserved.

// 开局分预检与替换两段。校验不访问旧局，成功后才按名单顺序装配单位。
#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFHeroDeployment.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "WSFBattleModule.h"
#include "Internationalization/Internationalization.h"
#include "UObject/Package.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleSimInternal
{
	/** 未配置行为的旧兵种仍可独立参战。已绑定的兵种必须在修改旧局或分配增援编号之前验证。 */
	bool ValidateTroopBehavior(const FWSFTroopTableRow& Row)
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

/** 只在 InitializeBattle 栈上存活。预检产生的槽位按输入顺序移交，不对旧局做任何写入。 */
struct FWSFBattleSimulation::FInitialDeployment
{
	TSet<FWSFSquadId> ReservedSquadIds;
	TSet<FWSFHeroId> ReservedIds;
	TArray<TArray<FVector2f>> InitialSlots;
	FRetreatZone LeftExit, RightExit;
	int32 ExpectedTotalUnits = 0;

	bool Prepare(const FWSFBattleInitContext& InContext, const FWSFBattleField25D& InField,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable);
};

bool FWSFBattleSimulation::FInitialDeployment::Prepare(
	const FWSFBattleInitContext& InContext, const FWSFBattleField25D& InField,
	const TMap<FName, FWSFTroopTableRow>& InTroopTable)
{
	// 环境预览允许空场景。正式战局必须有两个不同的阵营，检查失败时不重置旧局。
	const FWSFFactionId Left = InContext.LeftSideFactionId;
	const FWSFFactionId Right = InContext.RightSideFactionId;
	const bool bPreview = !Left.IsValid() && !Right.IsValid()
		&& InContext.ParticipatingSquads.IsEmpty() && InContext.ParticipatingHeroes.IsEmpty();
	if (!bPreview && (!Left.IsValid() || !Right.IsValid() || Left == Right))
	{
		return false;
	}
	if (!LeftExit.Prepare(InContext.LeftRetreatExit, InField) || !RightExit.Prepare(InContext.RightRetreatExit, InField))
	{
		return false;
	}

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
	ExpectedTotalUnits = static_cast<int32>(RequiredCapacity);
	return true;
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

	FInitialDeployment Plan;
	if (!Plan.Prepare(InContext, InField, InTroopTable))
	{
		return false;
	}

	// 从这里开始替换会话。军团先于武将入场，武将锚点依赖友军位置。
	BeginBattleSession(InContext, InField, InReactionMatrix, Plan);
	DeployInitialSquads(InContext, InTroopTable, Plan);
	DeployInitialHeroes(InContext, InHeroTable, Plan);
	IndexInitialUnits(Plan.ExpectedTotalUnits, InContext.bStrictDeployment);
	return true;
}

void FWSFBattleSimulation::BeginBattleSession(
	const FWSFBattleInitContext& InContext, const FWSFBattleField25D& InField,
	const UWSFElementReactionMatrix* InReactionMatrix, const FInitialDeployment& Plan)
{
	const int32 ExpectedTotalUnits = Plan.ExpectedTotalUnits;
	LeftExit = Plan.LeftExit;
	RightExit = Plan.RightExit;
	// 只有通过全部初始化校验的战局才更换会话标识。失败重开时仍可继续上一局。
	MarchSession = MakeShared<FWSFSquadMarch::FSession>();
	MarchOrders.Reset();
	CombatMarchUnits.Reset();
	ResetTactics();
	bMovedDuringDeployment = false;
	bTerrainGeometryDirty = false;
	bCheckSurfaceChanges = false;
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
	CombustibleObstacles.Empty();
	ObstacleField.RebuildFromField(BattleField, /*MinSlopeBarrierHeightStep=*/0.0f);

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
	bLeftCommandIssued = false;
	bRightCommandIssued = false;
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
	GroundHeightRevision = 1;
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
	SideFlowHazards.Empty();
	SideFlowClimbScales.Empty();
	SideFlowClimbHash = 0;
	PaletteClimbScales.Reset();
	PaletteClimbHash = 0;
	SurfaceSources.Reset();
	MixedSurfaces.Reset();
	NavigationGroups.AddDefaulted();
	RefreshNavigationCosts();
	EnvironmentSimulator.ReserveBuffers(BattleField.GetNumCells());
	EnvironmentSimulator.RefreshHazardCosts(BattleField);
	QueryNeighborScratch.Reserve(128);
}

void FWSFBattleSimulation::RefreshSurfaceProperties()
{
	const auto& Recipes = BattleField.SurfaceRecipes;
	if (Recipes.IsEmpty()) { return; }
	bool bChanged = SurfaceSources.Num() != TerrainPalette.Num() || MixedSurfaces.Num() != Recipes.Num();
	SurfaceSources.SetNum(TerrainPalette.Num(), EAllowShrinking::No);
	for (int32 I = 0; I < TerrainPalette.Num(); ++I)
	{
		const auto Source = WSFSurfaceBlend::FromProfile(TerrainPalette[I].Get());
		bChanged |= !(SurfaceSources[I] == Source);
		SurfaceSources[I] = Source;
	}
	if (!bChanged) { return; }
	MixedSurfaces.SetNum(Recipes.Num(), EAllowShrinking::No);
	for (int32 I = 0; I < Recipes.Num(); ++I)
	{
		MixedSurfaces[I] = WSFSurfaceBlend::Resolve(Recipes[I], TerrainPalette);
	}
}

void FWSFBattleSimulation::DeployInitialSquads(const FWSFBattleInitContext& InContext,
	const TMap<FName, FWSFTroopTableRow>& InTroopTable, FInitialDeployment& Plan)
{
	FWSFTroopTableRow FallbackTroopRow;
	FallbackTroopRow.DisplayName = NSLOCTEXT("WSFBattle", "DefaultTroopName", "Vanguard Infantry");

	int32 DeploymentIndex = 0;
	for (const FWSFSquadSpawnSnapshot& Snapshot : InContext.ParticipatingSquads)
	{
		const FWSFTroopTableRow* FoundTroop = InTroopTable.Find(Snapshot.TroopRowName);
		FWSFSquadSpawnSnapshot Resolved = Snapshot;
		if (!Resolved.SquadId.IsValid())
		{
			while (Plan.ReservedSquadIds.Contains(FWSFSquadId(NextDynamicSquadSerial)))
			{
				++NextDynamicSquadSerial;
			}
			Resolved.SquadId = FWSFSquadId(NextDynamicSquadSerial++);
		}
		SpawnPreparedSquad(Resolved, FoundTroop ? *FoundTroop : FallbackTroopRow,
			InContext.bStrictDeployment ? MoveTemp(Plan.InitialSlots[DeploymentIndex]) : TArray<FVector2f>());
		++DeploymentIndex;
	}
}

FVector2f WSFHeroDeployment::FormationPoint(FVector2f Mean, FVector2f Inward, FVector2f Lateral, int32 Ordinal)
{
	const float LateralOffset = static_cast<float>((Ordinal % 2 == 0) ? Ordinal : -Ordinal) * 140.f;
	return Mean + Inward * 220.f + Lateral * LateralOffset;
}

FVector2f WSFHeroDeployment::ClampPoint(const FWSFBattleField25D& Field, FVector2f Point, float Radius)
{
	const FVector2f Max = Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize;
	Point.X = FMath::Clamp(Point.X, Field.Origin2D.X + Radius + 10.f, Max.X - Radius - 10.f);
	Point.Y = FMath::Clamp(Point.Y, Field.Origin2D.Y + Radius + 10.f, Max.Y - Radius - 10.f);
	return Point;
}

FVector2f WSFHeroDeployment::NearestFree(const FWSFBattleField25D& Field, FVector2f Origin,
	TFunctionRef<bool(FVector2f)> IsFree)
{
	const FIntPoint Center = Field.WorldToCell(Origin);
	float BestDistanceSq = MAX_flt;
	FVector2f Best = Origin;
	for (int32 Y = Center.Y - 8; Y <= Center.Y + 8; ++Y)
	{
		for (int32 X = Center.X - 8; X <= Center.X + 8; ++X)
		{
			if (!Field.IsValidCell(X, Y)) { continue; }
			const FVector2f Point = Field.CellToWorldCenter(X, Y);
			const float DistanceSq = FVector2f::DistSquared(Point, Origin);
			if (DistanceSq < BestDistanceSq && IsFree(Point))
			{
				Best = Point;
				BestDistanceSq = DistanceSq;
			}
		}
	}
	return Best;
}

void FWSFBattleSimulation::ResolveInitialHeroOverlaps()
{
	// 军团槽位来自宿主，武将坐标则由战局推导。只处理推导出来的重叠，不移动任何士兵。
	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		const int32 Unit = Hero.UnitSoAIndex;
		const float Radius = Units.Radius[Unit];
		const FVector2f Origin = Units.Pos2D[Unit];
		const auto OverlapsUnit = [&](FVector2f Point)
		{
			QueryNeighborScratch.Reset();
			SpatialHash.QueryOverlappingDiscs(Point, Radius, Units.Pos2D, Units.Radius, QueryNeighborScratch, Unit);
			// 与最终重叠诊断一致，恰好相切的两个圆盘允许共存。
			return QueryNeighborScratch.ContainsByPredicate([&](int32 Other)
			{
				return FVector2f::DistSquared(Point, Units.Pos2D[Other]) < FMath::Square(Radius + Units.Radius[Other]);
			});
		};
		if (!OverlapsUnit(Origin))
		{
			continue;
		}

		// 沿用武将入场的八格搜索范围。按距离择近，同距保留先访问的行、列。
		// 找不到空位时保留原坐标，交给后续部署检查报错，不能取消整局的重叠校验。
		FWSFNavTerrainCostProfile Costs;
		const auto Body = GetMovementBody(Unit, Costs);
		const FVector2f Best = WSFHeroDeployment::NearestFree(BattleField, Origin, [&](FVector2f Point)
		{
			return !OverlapsUnit(Point) && ObstacleField.IsFree(BattleField, Point, Body);
		});
		if (Best != Origin)
		{
			Units.Pos2D[Unit] = Best;
			Units.PrevPos2D[Unit] = Best;
			// 后续武将必须看到已选定的位置。只在开局实际移动后重建。
			SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
		}
	}
}

void FWSFBattleSimulation::IndexInitialUnits(int32 ExpectedTotalUnits, bool bStrictDeployment)
{
	SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	if (bStrictDeployment)
	{
		ResolveInitialHeroOverlaps();
	}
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
}

namespace WSFBattleSimInternal
{
	/** 负值表示宿主没有提供该语义的属性。显式的零值会覆盖推导结果。 */
	struct FHeroEntryStats
	{
		float ExplicitHealth = -1.0f;
		float ExplicitAttack = -1.0f;
		float ExplicitArmor = -1.0f;
		float ExplicitSpeed = -1.0f;
		float ExplicitRange = -1.0f;
		float MartialScore = 0.0f;
		float CommandScore = 0.0f;
	};

	static FHeroEntryStats EvaluateEntryStats(const FWSFHeroInstance& HeroInst, const FWSFHeroTableRow& HeroRow,
		int64 CampaignTick, FWSFHeroBattleRuntime& HeroRuntime)
	{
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
		FHeroEntryStats Stats;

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
				Stats.ExplicitHealth = FMath::Max(Stats.ExplicitHealth, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::AttackDamage:
				Stats.ExplicitAttack = FMath::Max(Stats.ExplicitAttack, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Armor:
				Stats.ExplicitArmor = FMath::Max(Stats.ExplicitArmor, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::MoveSpeed:
				Stats.ExplicitSpeed = FMath::Max(Stats.ExplicitSpeed, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::AttackRange:
				Stats.ExplicitRange = FMath::Max(Stats.ExplicitRange, FMath::Max(0.0f, Val));
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Martial:
				Stats.MartialScore = FMath::Max(Stats.MartialScore, Val);
				break;
			case WSFBattleSimInternal::EWSFHeroAttributeSemantic::Command:
				Stats.CommandScore = FMath::Max(Stats.CommandScore, Val);
				break;
			default:
				break;
			}
		}
		return Stats;
	}
}

FVector2f FWSFBattleSimulation::FindInitialHeroPosition(
	FWSFHeroBattleRuntime& HeroRuntime, bool bIsLeftHero, int32 OrdinalOnSide, float HeroRadius)
{
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);
	const FVector2f FieldCenter = (FieldMin + FieldMax) * 0.5f;

	FVector2f SumSquadPos = FVector2f::ZeroVector;
	int32 AlliedSquadCount = 0;
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.FactionId == HeroRuntime.FactionId)
		{
			SumSquadPos += Squad.AnchorPos2D;
			++AlliedSquadCount;
		}
	}

	FVector2f HeroSpawnPos;
	const auto& Exit = ExitFor(bIsLeftHero);
	const float FacingDirX = bIsLeftHero ? 1.0f : -1.0f;
	if (AlliedSquadCount > 0)
	{
		const FVector2f MeanSquadPos = SumSquadPos / static_cast<float>(AlliedSquadCount);
		HeroSpawnPos = WSFHeroDeployment::FormationPoint(MeanSquadPos,
			Exit.IsSet() ? Exit.Inward : FVector2f(FacingDirX, 0.f),
			Exit.IsSet() ? Exit.Lateral() : FVector2f(0.f, 1.f), OrdinalOnSide);
	}
	else if (Exit.IsSet())
	{
		// 独立武将沿本方来路向内布置，纵深和横向错位均采用该边的局部坐标。
		const float Span = Exit.Inward.X != 0.f ? WorldWidth : WorldHeight;
		HeroSpawnPos = Exit.Border + Exit.Inward * (Span * .25f) + Exit.Lateral() * (float(OrdinalOnSide) * 160.f);
	}
	else
	{
		const float DefaultX = bIsLeftHero ? (FieldMin.X + WorldWidth * 0.25f) : (FieldMin.X + WorldWidth * 0.75f);
		const float DefaultY = FieldCenter.Y + static_cast<float>(OrdinalOnSide) * 160.0f;
		HeroSpawnPos = FVector2f(DefaultX, DefaultY);
	}

	HeroRuntime.NavigationGroup = RegisterNavigationGroup(
		FGameplayTag(), WSFBattleSimInternal::DefaultMaxClimbDelta, HeroRadius);
	HeroSpawnPos = WSFHeroDeployment::ClampPoint(BattleField, HeroSpawnPos, HeroRadius);

	// 若候选点受阻或位于不可通行的深水区，先寻找可用位置。
	const FIntPoint SpawnCell = BattleField.WorldToCell(HeroSpawnPos);
	if (!BattleField.IsValidCell(SpawnCell) || !IsCellBlockedForGround(SpawnCell.X, SpawnCell.Y))
	{
		return HeroSpawnPos;
	}

	// 按半径、行、列依次查找。未找到可通行格时沿用原始锚点。
	for (int32 SearchR = 1; SearchR <= 8; ++SearchR)
	{
		for (int32 DY = -SearchR; DY <= SearchR; ++DY)
		{
			for (int32 DX = -SearchR; DX <= SearchR; ++DX)
			{
				if (BattleField.IsValidCell(SpawnCell.X + DX, SpawnCell.Y + DY)
					&& !IsCellBlockedForGround(SpawnCell.X + DX, SpawnCell.Y + DY))
				{
					return BattleField.CellToWorldCenter(SpawnCell.X + DX, SpawnCell.Y + DY);
				}
			}
		}
	}
	return HeroSpawnPos;
}

void FWSFBattleSimulation::DeployInitialHeroes(const FWSFBattleInitContext& InContext,
	const TMap<FName, FWSFHeroTableRow>& InHeroTable, const FInitialDeployment& Plan)
{
	int32 NextHeroId = 1;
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
			while (Plan.ReservedIds.Contains(FWSFHeroId(NextHeroId)))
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
		const auto Stats = WSFBattleSimInternal::EvaluateEntryStats(HeroInst, HeroRow, CampaignTick, HeroRuntime);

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
		const float HeroRadius = HeroRow.CollisionRadius;
		const FVector2f HeroSpawnPos = FindInitialHeroPosition(HeroRuntime, bIsLeftHero, OrdinalOnSide, HeroRadius);

		const float LevelScale = 1.0f + static_cast<float>((FMath::Max(1, HeroInst.Level) - 1)) * 0.06f;
		const int32 HeroUnitIdx = Units.AllocateUnit();
		UnitCountdowns.AddDefaulted();
		HeroRuntime.UnitSoAIndex = HeroUnitIdx;

		Units.PrevPos2D[HeroUnitIdx] = HeroSpawnPos;
		Units.Pos2D[HeroUnitIdx] = HeroSpawnPos;
		Units.Vel2D[HeroUnitIdx] = FVector2f::ZeroVector;
		const auto& Exit = ExitFor(bIsLeftHero);
		Units.FacingRad[HeroUnitIdx] = Exit.IsSet()
			? WSFFloatMath::Atan2Rad(Exit.Inward.Y, Exit.Inward.X) : (bIsLeftHero ? 0.0f : UE_PI);
		Units.MaxAngularSpeed[HeroUnitIdx] = FMath::DegreesToRadians(HeroRow.MaxAngularSpeed);
		Units.AngularAcceleration[HeroUnitIdx] = FMath::DegreesToRadians(HeroRow.AngularAcceleration);
		Units.AttackArcCos[HeroUnitIdx] = WSFFloatMath::CosRad(FMath::DegreesToRadians(HeroRow.AttackArcDegrees * 0.5f));
		Units.Radius[HeroUnitIdx] = HeroRadius;
		Units.BaseMass[HeroUnitIdx] = HeroRow.HeroMass;
		Units.BracingMassMult[HeroUnitIdx] = 2.2f;
		Units.ChargeBonusMult[HeroUnitIdx] = 1.65f;
		Units.MoveSpeed[HeroUnitIdx] = (Stats.ExplicitSpeed >= 0.0f) ? Stats.ExplicitSpeed : 420.0f;

		const float EvaluatedMaxHP = (Stats.ExplicitHealth >= 0.0f)
			? FMath::Max(1.0f, Stats.ExplicitHealth)
			: ((1150.0f + Stats.MartialScore * 7.5f + Stats.CommandScore * 3.0f) * LevelScale);
		Units.MaxHealth[HeroUnitIdx] = EvaluatedMaxHP;
		Units.Health[HeroUnitIdx] = EvaluatedMaxHP;
		Units.AttackDamage[HeroUnitIdx] = (Stats.ExplicitAttack >= 0.0f)
			? Stats.ExplicitAttack
			: ((52.0f + Stats.MartialScore * 0.55f) * LevelScale);
		Units.Armor[HeroUnitIdx] = (Stats.ExplicitArmor >= 0.0f)
			? Stats.ExplicitArmor
			: (18.0f + Stats.CommandScore * 0.18f);
		Units.AttackRange[HeroUnitIdx] = (Stats.ExplicitRange >= 0.0f) ? Stats.ExplicitRange : 150.0f;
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
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
