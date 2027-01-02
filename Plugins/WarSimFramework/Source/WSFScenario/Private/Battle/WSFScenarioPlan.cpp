// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFScenarioPlan.h"

#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/AssetManager.h"
#include "Engine/Texture2D.h"
#include "Engine/Level.h"
#include "Terrain/WSFWaterBoundaryActor.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"

/**
 * @file WSFScenarioPlan.cpp
 * @brief 将内容引用和摆放对象转换成可重复执行的开局描述。校验和运行时使用同一套装配过程。
 */

namespace WSFScenarioPlan
{
	/** 先检查世界坐标，再收窄为仿真精度，避免极端值进入格子换算。 */
	static bool Contains(const FWSFBattleField25D& Field, FVector2D Point)
	{
		const FVector2D Local = Point - FVector2D(Field.Origin2D);
		return Local.X >= 0 && Local.X < Field.GridWidth * Field.CellSize
			&& Local.Y >= 0 && Local.Y < Field.GridHeight * Field.CellSize;
	}

	/**
	 * 增援可以在原队附近落位，重开时却需要把完整编制一次放回原阵型。若新阵宽使边缘槽位
	 * 压上陡坡，在摆放点附近选一个能放下全阵的中心。只写临时计划，不改地图、表行和旧局。
	 * 原点非法、硬障碍、禁行地表、军团或武将相互重叠都沿用严格拒绝，不能靠搬迁掩盖。
	 */
	static bool FitChangedRosters(FWSFScenarioPlan& Plan, const FWSFBattleSimulation& Sim, int32 FirstBlocked)
	{
		if (Sim.GetInitialOverlapCount() > 0)
		{
			return false;
		}
		const auto& Field = Sim.GetBattleField();
		const auto& Obstacles = Sim.GetObstacleField();
		const auto& Units = Sim.GetUnits();
		TArray<int32, TInlineAllocator<4>> Pending;
		for (int32 I = FirstBlocked; I < Units.NumUnits; ++I)
		{
			FWSFNavTerrainCostProfile Costs;
			auto Body = Sim.GetMovementBody(I, Costs);
			if (Obstacles.IsFree(Field, Units.Pos2D[I], Body))
			{
				continue;
			}
			const int32 Index = Units.SquadIndex[I];
			if (!Plan.Deployments.IsValidIndex(Index) || !Plan.Deployments[Index].bRosterChanged
				|| !Obstacles.IsFree(Field, Plan.Context.ParticipatingSquads[Index].DeployOffset2D, Body))
			{
				return false;
			}
			// 仅用来鉴别失败原因，最终落点仍须用原始通行能力复核。
			Body.MaxClimbHeightDelta = -1.0f;
			if (!Obstacles.IsFree(Field, Units.Pos2D[I], Body))
			{
				return false;
			}
			Pending.AddUnique(Index);
		}

		// 按实际偏移由近及远，等距以格坐标稳定裁决。半径四格共 48 个候选，编制规模不影响上限。
		TArray<FIntPoint, TInlineAllocator<48>> Offsets;
		constexpr int32 Limit = 4;
		for (int32 Y = -Limit; Y <= Limit; ++Y)
		{
			for (int32 X = -Limit; X <= Limit; ++X)
			{
				const int32 D = X * X + Y * Y;
				if (D > 0 && D <= Limit * Limit)
				{
					Offsets.Emplace(X, Y);
				}
			}
		}
		Offsets.Sort([](FIntPoint A, FIntPoint B)
		{
			return A.SizeSquared() != B.SizeSquared() ? A.SizeSquared() < B.SizeSquared()
				: A.Y != B.Y ? A.Y < B.Y : A.X < B.X;
		});

		// 只在预检确实失败时建临时占位索引。每队复用同一批槽位和障碍，试探期间不重建战局。
		FWSFSpatialHash2D Occupied;
		Occupied.Initialize(Field.Origin2D, Field.CellSize * 2.0f, (Field.GridWidth + 1) / 2, (Field.GridHeight + 1) / 2);
		auto Positions = Units.Pos2D;
		for (const int32 Index : Pending)
		{
			Occupied.RebuildWithRadii(Positions, Units.Radius);
			const auto& Members = Sim.GetSquads()[Index].MemberUnitIndices;
			auto& Origin = Plan.Context.ParticipatingSquads[Index].DeployOffset2D;
			FWSFNavTerrainCostProfile Costs;
			const auto Body = Sim.GetMovementBody(Members[0], Costs);
			auto WithoutSlope = Body;
			WithoutSlope.MaxClimbHeightDelta = -1.0f;
			const auto Fits = [&](FVector2f Delta)
			{
				if (!Obstacles.IsCorridorClear(Field, Origin, Origin + Delta, Body))
				{
					return false;
				}
				for (int32 Unit : Members)
				{
					const FVector2f Point = Positions[Unit] + Delta;
					// 原槽本就压坡，平移扫掠只排除硬障碍。新中心到每个新槽都要按完整能力连通，
					// 避免把边缘成员摆到悬崖另一侧。走廊检测包含终点的圆盘净空。
					if (!Obstacles.IsCorridorClear(Field, Origin + Delta, Point, Body)
						|| !Obstacles.IsCorridorClear(Field, Positions[Unit], Point, WithoutSlope))
					{
						return false;
					}
					bool bOverlap = false;
					Occupied.ForEachOverlappingDisc(Point, Body.Radius, Positions, Units.Radius, Unit, [&](int32 Other)
					{
						bOverlap |= Units.SquadIndex[Other] != Index
							&& FVector2f::DistSquared(Point, Positions[Other]) < FMath::Square(Body.Radius + Units.Radius[Other]);
					});
					if (bOverlap)
					{
						return false;
					}
				}
				return true;
			};
			const FIntPoint* Cell = Offsets.FindByPredicate([&](FIntPoint Offset)
			{
				return Fits(FVector2f(Offset.X, Offset.Y) * Field.CellSize);
			});
			if (!Cell)
			{
				return false;
			}
			const FVector2f Delta = FVector2f(Cell->X, Cell->Y) * Field.CellSize;
			Origin += Delta;
			for (int32 Unit : Members)
			{
				Positions[Unit] += Delta;
			}
		}
		return !Pending.IsEmpty();
	}
}

TArray<FName> AWSFBattleScenario::GetTroopNames() const
{
	const auto* Source = IsReady() ? ActivePreset.Get() : Preset.Get();
	return Source ? Source->CollectTroopNames() : TArray<FName>();
}

bool FWSFScenarioPlan::BindWater(const UWSFBattleFieldAsset& Asset, ULevel* Source, FString& Error)
{
	WaterCycle = Asset.WaterCycle;
	WaterMaterial = nullptr;
	bWaterBound = true;
	if (!WaterCycle.bEnabled) { return true; }
	if (!Asset.WaterRegions.IsEmpty()) { WaterRegions = Asset.WaterRegions; }
	if (Source)
	{
		TArray<const AWSFWaterBoundaryActor*> Markers;
		for (AActor* Actor : Source->Actors)
		{
			auto* Boundary = Cast<AWSFWaterBoundaryActor>(Actor);
			if (IsValid(Boundary) && Boundary->bEnabled && !Boundary->IsActorBeingDestroyed()
				&& Boundary->GetLevel() == Source && !Boundary->HasAnyFlags(RF_Transient))
			{
				Markers.Add(Boundary);
			}
		}
		Markers.Sort([](const AWSFWaterBoundaryActor& A, const AWSFWaterBoundaryActor& B)
		{
			return A.BoundaryId < B.BoundaryId;
		});
		int32 Previous = 0;
		for (const auto* Marker : Markers)
		{
			if (Previous == Marker->BoundaryId)
			{
				Error = FString::Printf(TEXT("水文边界编号 %d 重复"), Previous);
				return false;
			}
			if (!Marker->Resolve(Asset.Field, WaterCycle.Boundaries.AddDefaulted_GetRef(), Error)) { return false; }
			Previous = Marker->BoundaryId;
		}
	}
	if (!UWSFBattleFieldAsset::ValidateWaterRegions(WaterRegions, &Asset.Field, Error)
		|| !WaterCycle.Validate(Asset.Field, Error)) { return false; }
	WaterMaterial = Asset.WaterMaterial;
	Retain(WaterMaterial);
	return true;
}

bool FWSFScenarioPlan::BindField(const UWSFBattleScenarioAsset& Preset, FString& Error, bool bEncounter)
{
	if (!Preset.ValidateFieldInputs(Error))
	{
		return false;
	}

	// 战略遭遇始终生成战斗地面。仅使用宿主自有地面的剧本不受网格表现预算约束。
	const auto& Grid = Preset.FieldAsset->Field;
	if ((bEncounter || Preset.bDynamicTerrain) && !UWSFTerrainSurfaceComponent::CanPreviewField(Grid))
	{
		Error = FString::Printf(TEXT("场地 %d × %d 超出动态地面基础网格预算，请缩小逻辑场地或使用自定义地面"),
			Grid.GridWidth, Grid.GridHeight);
		return false;
	}

	// 明确提供了场地的两种入口都按原始位置预检，拒绝用裁剪掩盖越界。
	Context.bStrictDeployment = true;
	Context.Environment = Preset.Environment;
	Context.RuleConfigOverride = Preset.Rules;
	if (!Preset.FieldAsset->ResolveSurfaces(Context.TerrainPalette, PaletteColors, Error)) { return false; }
	for (const auto& Profile : Context.TerrainPalette) { Retain(Profile.Get()); }
	if (!bWaterBound)
	{
		WaterRegions = Preset.WaterRegions;
		if (!BindWater(*Preset.FieldAsset, Preset.FieldAsset->GetTypedOuter<ULevel>(), Error)) { return false; }
	}
	else if (!WaterCycle.bEnabled || Preset.FieldAsset->WaterRegions.IsEmpty())
	{
		WaterRegions = Preset.WaterRegions;
	}
	if (WaterState && !WaterState->Validate(Grid, Error)) { return false; }

	// 旧局退出和新局阶段通知都可能切换场地。表现与本次校验的地表顺序保持一致。
	GroundMaterial = Preset.FieldAsset->ResolveGroundMaterial();
	Retain(GroundMaterial);
	GroundLayerMaterials = Preset.FieldAsset->ResolveGroundLayerMaterials();
	for (const auto& Layer : GroundLayerMaterials)
	{
		Retain(Layer.BaseColorMap.Get());
		Retain(Layer.NormalMap.Get());
		Retain(Layer.ORMMap.Get());
	}
	GroundLayers = Preset.FieldAsset->Layers;
	SurfaceField.Reset();
	// 内存模板有可能来自已编译的战场。即使删掉权重后主编号恰好不变，也得丢弃旧的混合配方。
	if (Preset.FieldAsset->NeedsSurfaceCompilation())
	{
		SurfaceField = MakeUnique<FWSFBattleField25D>(Grid);
		if (!GroundLayers.CompileSurfaces(*SurfaceField, Error)) { return false; }
	}
	VegetationField = Preset.FieldAsset->Vegetation.Layers.IsEmpty() ? nullptr : Preset.FieldAsset.Get();
	Retain(VegetationField);
	// 战略遭遇始终创建动态地面，关卡入口则遵循剧本的动态地形开关。
	return VegetationBake.Bake(PreparedField(Grid), Preset.FieldAsset->Vegetation, Error, bEncounter || Preset.bDynamicTerrain);
}

bool FWSFScenarioPlan::ValidateDamGates(FString& Error) const
{
	for (const auto& Region : WaterRegions)
	{
		if (!Region.DamGate.IsNone() && !Gates.ContainsByPredicate([&](const auto& Gate)
			{ return Gate.Key == Region.DamGate && Gate.bClosed; }))
		{
			Error = FString::Printf(TEXT("坝口 %s 需要同名且初始关闭的门"), *Region.DamGate.ToString());
			return false;
		}
	}
	return true;
}

bool FWSFScenarioPlan::PrepareEncounterField(const UWSFBattleScenarioAsset* Preset, FString& Error)
{
	if (Preset)
	{
		// 战略层已经锁定时辰。预设只补充风、天气及昼夜窗口，不能修改出征名单、阵营或随机序列。
		const float CampaignTime = Context.Environment.FixedTimeOfDayNormalized;
		if (!BindField(*Preset, Error, true))
		{
			return false;
		}
		Context.Environment.FixedTimeOfDayNormalized = CampaignTime;
		if (!ValidateDamGates(Error))
		{
			return false;
		}
	}
	else
	{
		// 默认平原也不能逐兵裁剪越界槽位，否则阵心合法仍可能在边界堆叠士兵。
		Context.bStrictDeployment = true;
	}

	// 战略入口不读取场景摆放物，也不替军团下令。保留名单顺序供 Deploy 核对实际入场数。
	Deployments.Reset(Context.ParticipatingSquads.Num());
	for (const auto& Squad : Context.ParticipatingSquads)
	{
		Deployments.AddDefaulted_GetRef().Squad = Squad.SquadId;
	}
	return true;
}

bool AWSFBattleScenario::Assemble(const FWSFScenarioOptions& Settings, FWSFScenarioPlan& Plan, FString& Error) const
{
	if (!IsValid(Preset) || !GetWorld() || !GetLevel())
	{
		Error = TEXT("缺少战术预设或运行关卡");
		return false;
	}
	bool bAmbiguous = false;
	const auto* LevelTerrain = AWSFTerrainActor::FindInLevel(GetLevel(), bAmbiguous);
	if (bAmbiguous)
	{
		Error = TEXT("战术场景所在关卡有多个 WSF 地形，请只保留一个");
		return false;
	}
	// 同关卡有地形时，它是唯一数据源。空地形或损坏数据必须明确报错，不能悄悄改用别的地图。
	if (LevelTerrain && !IsValid(LevelTerrain->FieldAsset))
	{
		Error = FString::Printf(TEXT("关卡地形 %s 缺少地图数据，请在地形面板中初始化"), *LevelTerrain->GetName());
		return false;
	}
	// 只复制剧本属性，保留地形、技能和表格引用。独立预设及编辑器世界均不写入本次解析结果。
	Plan.MapPreset.Reset(NewObject<UWSFBattleScenarioAsset>(GetTransientPackage(), Preset->GetClass(),
		NAME_None, RF_Transient, Preset.Get()));
	auto* Resolved = Plan.MapPreset.Get();
	if (LevelTerrain)
	{
		Resolved->FieldAsset = LevelTerrain->FieldAsset;
		if (Resolved->FieldAsset->WaterCycle.bEnabled)
		{
			Plan.WaterRegions = Resolved->WaterRegions;
			if (!Plan.BindWater(*Resolved->FieldAsset, GetLevel(), Error)) { return false; }
			if (LevelTerrain->ReadMapEnvironment())
			{
				if (!LevelTerrain->CaptureMapWater(Plan.WaterState.Emplace()))
				{
					Error = TEXT("无法捕获当前关卡水情");
					return false;
				}
			}
		}
	}
	if (!Plan.BindField(*Resolved, Error) || !Resolved->ValidateRosterReferences(Error))
	{
		return false;
	}
	if (Find(this) != this)
	{
		Error = TEXT("场景须有唯一入口");
		return false;
	}
	if (Settings.PrimarySquadSize != -1 && Settings.PrimarySquadSize < 1)
	{
		Error = TEXT("主军团人数须为正数，或用 -1 沿用摆放人数");
		return false;
	}
	auto ValidOverride = [](float Value, float Minimum)
	{
		return Value == -1 || (FMath::IsFinite(Value) && Value >= Minimum);
	};
	if (!ValidOverride(Settings.CollisionRadius, 1) || !ValidOverride(Settings.MaxSlopeDegrees, 0)
		|| Settings.MaxSlopeDegrees > 85 || !ValidOverride(Settings.GateWidth, 1)
		|| !ValidOverride(Settings.TerrainCost, KINDA_SMALL_NUMBER)
		|| (Settings.TerrainCost > 0 && !Settings.bUniformCost && Resolved->CostPaletteIndex == INDEX_NONE))
	{
		Error = TEXT("半径、坡度、门宽或地表代价覆盖无效");
		return false;
	}

	auto& Context = Plan.Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	Context.RandomSeed = Resolved->RandomSeed;
	Context.bUnlimitedCombat = Resolved->bUnlimitedCombat;
	Context.bDisableScatter = Settings.bDisableScatter;
	if (Settings.TrajectoryOverride > EWSFProjectileTrajectory::ParabolicArc)
	{
		Error = TEXT("弹道类型无效");
		return false;
	}
	Context.ParticipatingHeroes = Resolved->Heroes;
	const auto& Field = Resolved->FieldAsset->Field;

	TMap<FName, FVector2f> Targets;
	for (TActorIterator<AWSFMarchTarget> It(GetWorld()); It; ++It)
	{
		if (It->GetLevel() != GetLevel()) { continue; }
		const FVector2D Location(It->GetActorLocation());
		if (It->Key.IsNone() || Targets.Contains(It->Key) || !WSFScenarioPlan::Contains(Field, Location))
		{
			Error = FString::Printf(TEXT("%s 目标标识重复、为空或位置越界"), *It->GetName());
			return false;
		}
		Targets.Add(It->Key, FVector2f(Location));
	}

	// 坝口依赖实际摆放对象，在预检阶段核对全部引用，不能等到玩家操作后才发现无门可开。
	if (!Plan.AddBarriers(*GetLevel(), Field, Error, Settings.GateWidth) || !Plan.ValidateDamGates(Error))
	{
		return false;
	}
	if (Plan.Gates.IsEmpty() && Settings.GateWidth > 0)
	{
		Error = TEXT("没有可调整的门");
		return false;
	}

	// 编组引用在旧局退出前保活。衔接部署时只向仿真传入编号，世代由本局实际军团决定。
	TSet<int32> GroupedSquads;
	if (!Resolved->ValidateTactics(GroupedSquads, Error))
	{
		return false;
	}
	for (const auto& Group : Resolved->Groups)
	{
		Plan.Retain(Group.Get());
		Plan.Groups.Add(Group.Get());
	}

	TArray<AWSFSquadSpawner*> Spawns;
	for (TActorIterator<AWSFSquadSpawner> It(GetWorld()); It; ++It)
	{
		if (It->GetLevel() != GetLevel()) { continue; }
		Spawns.Add(*It);
	}
	Spawns.Sort([](const auto& A, const auto& B) { return A.SquadNumber < B.SquadNumber; });
	if (Spawns.IsEmpty())
	{
		Error = TEXT("未放置军团起点");
		return false;
	}
	Plan.bPrimaryGrouped = GroupedSquads.Contains(Spawns[0]->SquadNumber);
	const FName Primary = Settings.TroopRow.IsNone() ? Spawns[0]->TroopRow : Settings.TroopRow;
	if (!Settings.TroopRow.IsNone() && !Resolved->TroopChoices.IsEmpty() && !Resolved->TroopChoices.Contains(Primary))
	{
		Error = FString::Printf(TEXT("兵种 %s 不在可选范围"), *Primary.ToString());
		return false;
	}

	// 顺着已排序的摆放对象消费覆盖项，拒绝重复指定主军团或引用另一张地图中的编号。
	int32 MatchedTroops = 0;
	int32 MatchedSizes = 0;
	int32 PreviousSquad = 0;
	for (const auto* Spawn : Spawns)
	{
		const FVector2D Position(Spawn->GetActorLocation());
		const float Facing = static_cast<float>(Spawn->GetActorRotation().Yaw);
		if (Spawn->SquadNumber <= PreviousSquad || Spawn->Count < 1 || !FMath::IsFinite(Facing)
			|| !WSFScenarioPlan::Contains(Field, Position) || !ValidOverride(Spawn->SlotSpacing, 10))
		{
			Error = FString::Printf(TEXT("%s 军团编号重复、编制参数无效或起点越界"), *Spawn->GetName());
			return false;
		}
		PreviousSquad = Spawn->SquadNumber;
		Plan.SpawnCounts.Add(Spawn->SquadNumber, Spawn->Count);
		const bool bPrimary = Spawn == Spawns[0];
		const auto* Troop = bPrimary ? nullptr : Settings.SquadTroops.Find(Spawn->SquadNumber);
		const auto* Size = bPrimary ? nullptr : Settings.SquadSizes.Find(Spawn->SquadNumber);
		if ((Size && *Size < 1) || (Troop && (Troop->IsNone()
			|| (!Resolved->TroopChoices.IsEmpty() && !Resolved->TroopChoices.Contains(*Troop)))))
		{
			Error = FString::Printf(TEXT("军团 %d 的人数或候选兵种无效"), Spawn->SquadNumber);
			return false;
		}
		MatchedTroops += Troop ? 1 : 0;
		MatchedSizes += Size ? 1 : 0;
		const FName Name = bPrimary ? Primary : Troop ? *Troop : Spawn->TroopRow;
		const auto* Source = Resolved->TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("Scenario"), false);
		if (!Source)
		{
			Error = FString::Printf(TEXT("%s 在 %s 中找不到兵种 %s"), *Spawn->GetName(), *Resolved->TroopTable->GetPathName(), *Name.ToString());
			return false;
		}
		auto Row = *Source;
		if (Name == Primary)
		{
			// 只改部署副本中已有的远程方式。纯近战、未装备武器和能力授权保持不变。
			if (Settings.TrajectoryOverride != EWSFProjectileTrajectory::None)
			{
				if (Row.TrajectoryType != EWSFProjectileTrajectory::None)
				{
					Row.TrajectoryType = Settings.TrajectoryOverride;
				}
				for (auto& Weapon : Row.AttackModes)
				{
					if (Weapon.Trajectory != EWSFProjectileTrajectory::None)
					{
						Weapon.Trajectory = Settings.TrajectoryOverride;
					}
				}
			}
			if (Settings.CollisionRadius > 0)
			{
				Row.CollisionRadius = Settings.CollisionRadius;
			}
			if (Settings.MaxSlopeDegrees >= 0)
			{
				Row.MaxWalkableSlopeDegrees = Settings.MaxSlopeDegrees;
			}
		}
		if (Spawn->SlotSpacing > 0)
		{
			Row.FormationSlotSpacing = Spawn->SlotSpacing;
		}
		const auto* Existing = Plan.Troops.Find(Name);
		// 同一行可供不同军团共用。若先部署了非编组军团，后续入组时仍须检查该行是否具备行为。
		const bool bGrouped = GroupedSquads.Contains(Spawn->SquadNumber);
		if ((!Existing || (bGrouped && !Row.BehaviorProfile))
			&& !Resolved->ValidateTroop(*Resolved->TroopTable, Name, Row, Name == Primary && Settings.TerrainCost > 0, bGrouped, Error))
		{
			return false;
		}
		if (Existing && Existing->FormationSlotSpacing != Row.FormationSlotSpacing)
		{
			Error = FString::Printf(TEXT("兵种 %s 的多个起点使用了不同槽距"), *Name.ToString());
			return false;
		}
		Plan.Troops.Add(Name, Row);
		Plan.Retain(Row.VisualAsset.Get());
		Plan.Retain(Row.BehaviorProfile.Get());
		const FWSFSquadId Id(Spawn->SquadNumber);
		// 人数属于这次入场的军团快照。兵种表、敌方编制与关卡中的原始人数均保持不变。
		const int32 Count = bPrimary && Settings.PrimarySquadSize > 0 ? Settings.PrimarySquadSize : Size ? *Size : Spawn->Count;
		Context.ParticipatingSquads.Add({Id, Spawn->bRightSide ? Context.RightSideFactionId : Context.LeftSideFactionId,
			Name, Count, FVector2f(Position), Facing, Spawn->Formation});
		auto& Deployment = Plan.Deployments.Add_GetRef({Id, {}, Count != Spawn->Count || Name != Spawn->TroopRow});
		if (!Spawn->InitialTarget.IsNone())
		{
			const auto* Point = Targets.Find(Spawn->InitialTarget);
			if (!Point || !Resolved->bAllowMarch)
			{
				Error = FString::Printf(TEXT("%s 初始目标缺失或未允许布阵行军"), *Spawn->GetName());
				return false;
			}
			Deployment.Goal = *Point;
		}
	}

	if (MatchedTroops != Settings.SquadTroops.Num() || MatchedSizes != Settings.SquadSizes.Num())
	{
		Error = TEXT("军团覆盖只能引用本场景中主军团以外的摆放编号");
		return false;
	}

	// 地表只在用户调整通行代价时复制，避免影响其他场景共用的资产。
	if (Settings.TerrainCost > 0)
	{
		const auto MoveType = Plan.Troops.FindChecked(Primary).MovementTypeTag;
		for (int32 I = 0; I < Context.TerrainPalette.Num(); ++I)
		{
			if (Settings.bUniformCost || I == Resolved->CostPaletteIndex)
			{
				auto& Entry = Context.TerrainPalette[I];
				Entry = DuplicateObject<UWSFTerrainProfile>(Entry.Get(), GetTransientPackage());
				Plan.Retain(Entry.Get());
				Entry->TraversalCostByMoveType.Add(MoveType, Settings.TerrainCost);
			}
		}
	}
	// 模板和剧本共享技能标识。相同标识指向不同资源时拒绝歧义。
	return Plan.ResolveHeroes(Resolved, Error);
}

bool FWSFScenarioPlan::ResolveHeroes(const UWSFBattleScenarioAsset* Preset, FString& Error)
{
	if (!Preset || (!Context.ParticipatingHeroes.IsEmpty() && !Preset->HeroTable))
	{
		Error = TEXT("参战武将缺少配置表");
		return false;
	}
	auto RememberSkill = [&](UWSFSkillDataAsset* Asset)
	{
		const FPrimaryAssetId Id = Asset ? Asset->GetPrimaryAssetId() : FPrimaryAssetId();
		if (!Id.IsValid() || (Context.ResolvedSkills.Contains(Id) && Context.ResolvedSkills.FindRef(Id).Get() != Asset))
		{
			Error = FString::Printf(TEXT("技能引用为空或标识冲突，%s"), *GetPathNameSafe(Asset));
			return false;
		}
		Retain(Asset);
		Context.ResolvedSkills.Add(Id, Asset);
		return true;
	};
	for (const auto& Skill : Preset->ExtraSkills)
	{
		if (!RememberSkill(Skill))
		{
			return false;
		}
	}
	for (const auto& Hero : Context.ParticipatingHeroes)
	{
		const auto* Row = Preset->HeroTable->FindRow<FWSFHeroTableRow>(Hero.HeroRowName, TEXT("Scenario"), false);
		if (!Row || !Preset->ValidateHero(Hero.HeroRowName, *Row, Error))
		{
			return false;
		}
		Retain(Row->VisualAsset.Get());
		Heroes.Add(Hero.HeroRowName, *Row);
		for (const auto& Skill : Row->InitialSkills)
		{
			if (!Skill.IsNull() && !RememberSkill(Skill.LoadSynchronous()))
			{
				Error = FString::Printf(TEXT("武将 %s 的技能 %s 无法解析或标识冲突"), *Hero.HeroRowName.ToString(), *Skill.ToString());
				return false;
			}
		}
	}
	for (const auto& Hero : Context.ParticipatingHeroes)
	{
		for (const auto& Id : Hero.EquippedSkillIds)
		{
			// 空槽保留原位，显式填写的标识在启动和编辑器预检中都须能解析。
			if (Id.IsValid() && !Context.ResolvedSkills.Contains(Id))
			{
				const auto Path = UAssetManager::Get().GetPrimaryAssetPath(Id);
				auto* Asset = Path.IsValid() ? Cast<UWSFSkillDataAsset>(Path.TryLoad()) : nullptr;
				if (!Asset || Asset->GetPrimaryAssetId() != Id)
				{
					Error = FString::Printf(TEXT("武将 %s 的装备技能 %s 未解析，请在剧本中补充技能引用"),
						*Hero.HeroRowName.ToString(), *Id.ToString());
					return false;
				}
				Retain(Asset);
				Context.ResolvedSkills.Add(Id, Asset);
			}
		}
	}
	return true;
}

bool FWSFScenarioPlan::ApplyInitialWater(const FWSFBattleField25D& Grid, FWSFEnvironmentSimulator& Env, FString* Error) const
{
	// 有历史快照时直接恢复水柱，坝口仍按这次场景装配。不能再向保存的水量叠加地图初值。
	if (!WaterRegions.IsEmpty() || WaterCycle.bEnabled)
	{
		Env.EnsureSized(Grid.GetNumCells());
		for (const auto& Region : WaterRegions)
		{
			for (int32 Y = Region.First.Y; Y <= Region.Last.Y; ++Y)
			{
				for (int32 X = Region.First.X; X <= Region.Last.X; ++X)
				{
					const int32 Index = Grid.GetCellIndex(X, Y);
					if (Region.DamGate.IsNone())
					{
						if (!WaterState) { Env.SetWaterDepth(Index, Region.Depth); }
					}
					else
					{
						Env.GetCellElementMutable(Index).bWaterDamBarrier = true;
					}
				}
			}
		}
		if (WaterCycle.bEnabled)
		{
			FString Reason;
			const bool bValid = WaterState ? Env.RestoreWaterState(Grid, WaterState.GetValue(), Reason)
				: Env.ConfigureWaterCycle(Grid, WaterCycle, Reason);
			if (!bValid)
			{
				if (Error) { *Error = Reason; }
				return false;
			}
		}
		Env.RefreshHazardCosts(Grid);
	}
	return true;
}

bool FWSFScenarioPlan::Deploy(FWSFBattleSimulation& Sim, FString& Error, int32* BlockedUnit)
{
	if (Sim.GetSquads().Num() != Deployments.Num())
	{
		Error = TEXT("部分军团无法部署，请检查起点净空和军团编号");
		return false;
	}
	// 在校验出生净空和发布第一条路线之前装配水柱。
	if (!ApplyInitialWater(Sim.GetBattleField(), Sim.GetEnvironmentSimulator(), &Error)) { return false; }
	GateHandles.SetNum(Gates.Num());
	const auto& Field = Sim.GetBattleField();
	if (!CityStructures.IsEmpty())
	{
		TArray<FWSFObstacleId> Buildings;
		if (!Sim.GetObstacleFieldMutable().AddObstacles(Field, CityStructures, Buildings))
		{
			Error = TEXT("城建占地无法加入战术障碍");
			return false;
		}
	}
	for (auto& Wall : Walls)
	{
		Wall.Handles.Reset();
		auto& Obstacles = Sim.GetObstacleFieldMutable();
		for (int32 I = 0; I < Wall.Shapes.Num(); ++I)
		{
			const auto Id = Obstacles.AddObstacle(Field, Wall.Shapes[I]);
			if (!Id.IsValid())
			{
				Error = FString::Printf(TEXT("%s 墙段 %d 添加失败"), *Wall.Source->GetName(), I);
				return false;
			}
			Wall.Handles.Add(Id);
			if (Wall.GateIndices[I] != INDEX_NONE)
			{
				GateHandles[Wall.GateIndices[I]] = Id;
			}
		}
	}

	// 预检、战略遭遇和战术关卡共用同一入口。沿用各兵种实际半径与高度检查树干净空。
	if (!VegetationBake.Deploy(Sim, VegetationHandles, Error)) { return false; }

	// 战局已经按最终阵型和朝向生成全部槽位。此处只核对场景添加的障碍、地表与整批部署结果。
	const auto& Units = Sim.GetUnits();
	for (int32 I = 0; I < Units.NumUnits; ++I)
	{
		FWSFNavTerrainCostProfile Costs;
		const auto Body = Sim.GetMovementBody(I, Costs);
		if (!Sim.GetObstacleField().IsFree(Field, Units.Pos2D[I], Body))
		{
			if (BlockedUnit)
			{
				*BlockedUnit = I;
			}
			Error = FString::Printf(TEXT("单位 %d 的初始位置与障碍或禁行地形冲突"), I);
			return false;
		}
	}
	if (Sim.GetInitialOverlapCount() > 0)
	{
		Error = TEXT("部署位置存在重叠，请检查军团起点、阵型槽距与武将位置");
		return false;
	}
	// 等到全部军团、武将和障碍就绪，再以运行时阵型规划初始行军。独立预检也走同一条路径。
	for (const auto* Group : Groups)
	{
		if (!Sim.ConfigureGroup(*Group, Error))
		{
			Error = FString::Printf(TEXT("无法部署编组 %s，%s"), *Group->GetName(), *Error);
			return false;
		}
	}
	for (const auto& Item : Deployments)
	{
		if (Item.Goal && !Sim.RequestSquadMarch(Item.Squad, Item.Goal.GetValue(), &Error))
		{
			Error = FString::Printf(TEXT("军团 %d 的初始目标无效，%s"), Item.Squad.Value, *Error);
			return false;
		}
	}
	return Sim.RefreshDeploymentMarches();
}

bool FWSFScenarioPlan::Preview(const UWSFBattleScenarioAsset& Preset, FString& Error, bool bFitRoster)
{
	FWSFBattleSimulation Simulation;
	const auto Check = [&](int32* BlockedUnit)
	{
		if (!Simulation.InitializeBattle(Context, PreparedField(Preset.FieldAsset->Field), Troops, Heroes, Preset.ReactionMatrix))
		{
			Error = TEXT("战局初始化失败，请检查阵营、编制和武将配置");
			return false;
		}
		return Deploy(Simulation, Error, BlockedUnit);
	};
	int32 Blocked = INDEX_NONE;
	if (Check(&Blocked))
	{
		return true;
	}
	if (!bFitRoster || Blocked == INDEX_NONE || !WSFScenarioPlan::FitChangedRosters(*this, Simulation, Blocked))
	{
		return false;
	}
	// 全部军团确认新阵心后，只再跑一次完整预检。武将、重叠、领袖和初始行军仍按正式部署裁决。
	Error.Reset();
	return Check(nullptr);
}

bool AWSFBattleScenario::ValidateScenario(FString& OutError) const
{
	FWSFScenarioPlan Plan;
	return Assemble(Options, Plan, OutError) && Plan.MapPreset->ValidateInspectionLights(OutError)
		&& Plan.MapPreset->ValidateCandidates(Options, Plan.bPrimaryGrouped, OutError)
		&& Plan.Preview(*Plan.MapPreset, OutError);
}
