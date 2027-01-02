// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCityBattle.h"
#include "Battle/WSFScenarioPlan.h"
#include "Camera/WSFBattleTerrainPicking.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFTerrainTakeover.h"
#include "Misc/ScopeExit.h"
#include "WSFEnvironmentSimulator.h"
#include "WSFScenarioModule.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCityProjection
{
	/** 开局和读档只短暂读取源图。进城与战斗直接读取本次实例，不保留其它城市的世界。 */
	struct FSource
	{
		TStrongObjectPtr<UWorld> Map;
		TStrongObjectPtr<UWSFBattleScenarioAsset> Rules;
		ULevel* Level = nullptr;
		UWSFBattleFieldAsset* Terrain = nullptr;
	};

	static bool Resolve(const FWSFCampaignCity& City, const FWSFScenarioSettlement& Site,
		FWSFScenarioPlan& Plan, FSource& Source, FIntPoint& Start, FString& Key, FString& Error,
		ULevel* LoadedLevel = nullptr)
	{
		Source.Rules.Reset(Site.CityPreset.LoadSynchronous());
		if ((!Site.CityPreset.IsNull() && !Source.Rules.IsValid()) || !City.Grid.IsValidGrid()
			|| Site.Node.NodeId != City.Id.ToGraphNodeId() || Site.CellsPerPlot < 1 || Site.CellsPerPlot > 32
			|| Site.LayoutVersion <= 0 || City.Grid.GridWidth != Site.GridSize.X || City.Grid.GridHeight != Site.GridSize.Y)
		{
			Error = TEXT("城市网格、战场预设或建设格边长无效");
			return false;
		}
		FString Identity;
		if (!Site.CityMap.IsNull())
		{
			Source.Level = LoadedLevel;
			if (!Source.Level)
			{
				Source.Map.Reset(Site.CityMap.LoadSynchronous());
				if (Source.Map.IsValid()) { Source.Level = Source.Map->PersistentLevel; }
			}
			// 只取宿主指定的磁盘路径。PIE 前缀、动态关卡序号、Actor 和内嵌对象名称都不进存档。
			Identity = UWorld::RemovePIEPrefix(Site.CityMap.ToSoftObjectPath().GetLongPackageName());
			if (!IsValid(Source.Level) || Source.Level->GetWorldPartition())
			{
				Error = FString::Printf(TEXT("找不到城市关卡或使用了世界分区 %s"), *Identity);
				return false;
			}
			if (Source.Map.IsValid() && !Source.Map->IsGameWorld() && !FWSFCityLevel::ValidateSource(*Source.Level, Error))
			{
				return false;
			}
			bool bAmbiguous = false;
			const auto* Actor = AWSFTerrainActor::FindInLevel(Source.Level, bAmbiguous);
			if (!Actor || !IsValid(Actor->FieldAsset))
			{
				Error = FString::Printf(TEXT("城市关卡 %s %s"), *Identity, bAmbiguous
					? TEXT("存在多个地形 Actor") : TEXT("缺少有效地形 Actor"));
				return false;
			}
			Source.Terrain = Actor->FieldAsset;
		}
		else
		{
			// 保持未配置城市关卡的旧布局签名逐字不变，便于原有战略存档直接续玩。
			if (!Source.Rules.IsValid() || !IsValid(Source.Rules->FieldAsset))
			{
				Error = TEXT("旧版城市预设缺少场地");
				return false;
			}
			Source.Terrain = Source.Rules->FieldAsset;
			Identity = Source.Terrain->GetPathName();
		}
		if (!Source.Terrain->ValidateField(Error)) { return false; }
		const auto& Field = Source.Terrain->Field;
		if (Site.GridSize.X > Field.GridWidth / Site.CellsPerPlot || Site.GridSize.Y > Field.GridHeight / Site.CellsPerPlot
			|| !UWSFTerrainSurfaceComponent::CanPreviewField(Field))
		{
			Error = TEXT("建设区超出整张城市底图或地表表现预算");
			return false;
		}
		Start = (FIntPoint(Field.GridWidth, Field.GridHeight) - Site.GridSize * Site.CellsPerPlot) / 2;
		Key = FString::Printf(TEXT("%s|%d|%dx%d|%.9g,%.9g,%.9g|%d|%d"),
			*Identity, Site.LayoutVersion, Field.GridWidth, Field.GridHeight,
			Field.Origin2D.X, Field.Origin2D.Y, Field.CellSize, Site.CellsPerPlot, Source.Terrain->Vegetation.Seed);
		if (Source.Level)
		{
			Plan.Retain(Source.Level);
			if (!Plan.AddBarriers(*Source.Level, Field, Error)) { return false; }
			// 预摆构筑物改变可建设区域。按稳定编号及切段后的实际几何校验，避免读档后在墙上盖房。
			FWSFChecksum Layout;
			for (const auto& Wall : Plan.Walls)
			{
				Layout.AddInt32(Wall.Source->BarrierNumber);
				Layout.AddInt32(Wall.Shapes.Num());
				for (const auto& Shape : Wall.Shapes) { Shape.AppendChecksum(Layout); }
			}
			for (const auto& Gate : Plan.Gates) { Layout.AddName(Gate.Key); }
			Key += FString::Printf(TEXT("|%016llx"), Layout.Finalize());
		}
		// 地图水区优先，留空时沿用场景规则。此处仅收集配置，读档和反复进城不注入初始水。
		if (Source.Rules.IsValid() && Source.Terrain->WaterRegions.IsEmpty())
		{
			Plan.WaterRegions = Source.Rules->WaterRegions;
		}
		if (!Plan.BindWater(*Source.Terrain, Source.Level, Error)) { return false; }
		if (Plan.WaterCycle.bEnabled)
		{
			if (!Plan.ValidateDamGates(Error)) { return false; }
			// 进出水截面和坝门改变后不能复用旧快照。未启用的地图仍沿用原来的布局签名。
			FWSFChecksum Water;
			Plan.WaterCycle.AppendChecksum(Water);
			Water.AddInt32(Plan.WaterRegions.Num());
			for (const auto& Region : Plan.WaterRegions)
			{
				Water.AddInt32(Region.First.X);
				Water.AddInt32(Region.First.Y);
				Water.AddInt32(Region.Last.X);
				Water.AddInt32(Region.Last.Y);
				Water.AddFloat(Region.Depth);
				Water.AddName(Region.DamGate);
			}
			Key += FString::Printf(TEXT("|W%016llx"), Water.Finalize());
		}
		return true;
	}

	/** 底图签名始终取自原始配置。只允许战略命令改变天气、开度与坝体破损，不能借读档改写设施位置。 */
	static bool MatchesWater(const FWSFWaterCycleConfig& Original, const FWSFWaterCycleConfig& Saved)
	{
		if (Original.bEnabled != Saved.bEnabled) { return false; }
		if (!Original.bEnabled) { return true; }
		if (Original.Works.Items.Num() != Saved.Works.Items.Num()) { return false; }
		FWSFWaterCycleConfig Expected = Original;
		Expected.Weather = Saved.Weather;
		Expected.Weather.TimeScale = Original.Weather.TimeScale;
		for (int32 I = 0; I < Expected.Works.Items.Num(); ++I)
		{
			auto& Work = Expected.Works.Items[I];
			const auto& Current = Saved.Works.Items[I];
			if (Work.Kind == EWSFWaterWorkKind::Gate) { Work.Opening = Current.Opening; }
			if (Work.Kind == EWSFWaterWorkKind::Dam) { Work.bBreached |= Current.bBreached; }
		}
		FWSFChecksum A, B;
		Expected.AppendChecksum(A);
		Saved.AppendChecksum(B);
		return A.Finalize() == B.Finalize();
	}

	/** 墙和门洞都需为城建留出位置。先以世界包围盒筛选建设格，再测墙体局部两轴，
	 *  避免斜墙的大包围盒误封两侧空地。恰好贴边时允许建设。 */
	static void ReserveWall(FWSFCityGrid2D& Grid, FVector2f Origin, float Pitch, const FWSFObstacleShape25D& Wall)
	{
		if (!(Wall.CollisionLayerMask & WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement))) { return; }
		FVector2f Min, Max;
		Wall.ComputeWorldAABB2D(Min, Max);
		Min = (Min - Origin) / Pitch;
		Max = (Max - Origin) / Pitch;
		const int32 FirstX = FMath::FloorToInt(FMath::Clamp(Min.X, 0.f, float(Grid.GridWidth)));
		const int32 FirstY = FMath::FloorToInt(FMath::Clamp(Min.Y, 0.f, float(Grid.GridHeight)));
		const int32 EndX = FMath::CeilToInt(FMath::Clamp(Max.X, 0.f, float(Grid.GridWidth)));
		const int32 EndY = FMath::CeilToInt(FMath::Clamp(Max.Y, 0.f, float(Grid.GridHeight)));
		const float Reach = Pitch * .5f * (FMath::Abs(Wall.CachedAxisX.X) + FMath::Abs(Wall.CachedAxisX.Y));
		for (int32 Y = FirstY; Y < EndY; ++Y)
		{
			for (int32 X = FirstX; X < EndX; ++X)
			{
				const auto Delta = Origin + FVector2f(X + .5f, Y + .5f) * Pitch - Wall.Center2D;
				if (FMath::Abs(FVector2f::DotProduct(Delta, Wall.CachedAxisX)) < Wall.HalfExtents2D.X + Reach
					&& FMath::Abs(FVector2f::DotProduct(Delta, Wall.CachedAxisY)) < Wall.HalfExtents2D.Y + Reach)
				{
					Grid.SetCellTerrainMask(X, Y, static_cast<uint8>(EWSFGridTerrainMask::Blocked));
				}
			}
		}
	}

	/** 固定按行遍历完整建设格，不使用相机、细节网格或碰撞回读。 */
	template<typename Func>
	static void Visit(const FWSFBattleField25D& Field, FIntPoint Start, int32 Edge, int32 Plot, int32 Width, Func Apply)
	{
		const FIntPoint Base = Start + FIntPoint(Plot % Width, Plot / Width) * Edge;
		for (int32 Y = 0; Y < Edge; ++Y)
		{
			for (int32 X = 0; X < Edge; ++X) { Apply(Field.GetCellIndex(Base.X + X, Base.Y + Y)); }
		}
	}
}

bool FWSFCityBattle::Bind(FWSFCampaignCity& City, const FWSFScenarioSettlement& Site, FString& Error)
{
	WSFCityProjection::FSource Source;
	FIntPoint Start;
	FWSFCityGround Ground;
	FWSFScenarioPlan Plan;
	if (!WSFCityProjection::Resolve(City, Site, Plan, Source, Start, Ground.Layout, Error)) { return false; }
	const auto& Field = Source.Terrain->Field;
	const int32 Edge = Site.CellsPerPlot;
	const FVector2f Origin = Field.Origin2D + FVector2f(Start.X, Start.Y) * Field.CellSize;
	for (const auto& Wall : Plan.Walls)
	{
		for (const auto& Shape : Wall.Shapes)
		{
			WSFCityProjection::ReserveWall(City.Grid, Origin, Field.CellSize * Edge, Shape);
		}
	}
	Ground.Cleared.SetNumZeroed(City.Grid.Cells.Num());
	Ground.Levels.Reserve(City.Grid.Cells.Num());
	for (int32 I = 0; I < City.Grid.Cells.Num(); ++I)
	{
		double Sum = 0;
		WSFCityProjection::Visit(Field, Start, Edge, I, City.Grid.GridWidth,
			[&](int32 Cell) { Sum += Field.Cells[Cell].BaseHeight; });
		Ground.Levels.Add(static_cast<float>(Sum / (Edge * Edge)));
	}
	if (Plan.WaterCycle.bEnabled)
	{
		// 只有创建新城市时应用初始水区。关闭的坝单独记录，避免离城后丢失拦水条件。
		auto& Water = Ground.Water;
		FWSFEnvironmentSimulator Initial;
		// 初始土壤储量也取决于入渗倍率，必须先按战术装配的同一配方重建主地表编号。
		FWSFBattleField25D Compiled = Field;
		if (!Source.Terrain->Layers.CompileSurfaces(Compiled, Error)
			|| !Plan.ApplyInitialWater(Compiled, Initial, &Error) || !Initial.CaptureWaterState(Water.State))
		{
			if (Error.IsEmpty()) { Error = TEXT("无法创建城市初始水情"); }
			return false;
		}
		Water.CellsPerPlot = Edge;
		if (Source.Rules.IsValid()) { Water.Climate = Source.Rules->Environment; }
		Water.BedCm.Reserve(Field.GetNumCells());
		Water.Surface.Reserve(Field.GetNumCells());
		for (int32 I = 0; I < Field.GetNumCells(); ++I)
		{
			Water.BedCm.Add(Field.Cells[I].BaseHeight);
			Water.Surface.Add(Compiled.Cells[I].TerrainPaletteIndex);
			if (Initial.GetCellElement(I).bWaterDamBarrier) { Water.Dams.Add(I); }
		}
	}
	City.Ground = MoveTemp(Ground);
	return true;
}

const FWSFCampaignCity* FWSFCityBattle::Encounter(const FWSFCampaignSimulation& Campaign)
{
	if (!Campaign.HasEncounter()) { return nullptr; }
	const auto& Pair = Campaign.GetState().Encounter;
	const auto* A = Campaign.FindArmy(Pair.Left);
	const auto* B = Campaign.FindArmy(Pair.Right);
	if (!A || !B || A->EdgeId != INDEX_NONE || B->EdgeId != INDEX_NONE || A->Station != B->Station) { return nullptr; }
	const auto* City = Campaign.FindCity(A->Station);
	return City && City->Ground.IsBound() ? City : nullptr;
}

const FWSFScenarioSettlement* FWSFCityBattle::Find(const FWSFCampaignScenarioSettings& Settings, FWSFSettlementId Id)
{
	return Settings.Settlements.FindByPredicate([&](const auto& Site) { return Site.Node.NodeId == Id.ToGraphNodeId(); });
}

bool FWSFCityBattle::Prepare(const FWSFCampaignCity& City, const FWSFScenarioSettlement& Site,
	FWSFScenarioPlan& Plan, FString& Error, ULevel* LoadedLevel, bool bForBattle)
{
	WSFCityProjection::FSource Source;
	FIntPoint Start;
	FString Layout;
	if (!WSFCityProjection::Resolve(City, Site, Plan, Source, Start, Layout, Error, LoadedLevel)) { return false; }
	const auto& Ground = City.Ground;
	if (Layout != Ground.Layout || Ground.Levels.Num() != City.Grid.Cells.Num() || Ground.Cleared.Num() != Ground.Levels.Num()
		|| !WSFCityProjection::MatchesWater(Plan.WaterCycle, Ground.Water.State.Config))
	{
		Error = TEXT("城市存档与底图版本或网格不匹配");
		return false;
	}
	Plan.WaterState.Reset();
	if (bForBattle && Ground.Water.IsEnabled())
	{
		// 部署试排与实际战斗均从该快照恢复，战斗中的降雨、破坝和泥泞只留在局内副本。
		Plan.WaterCycle = Ground.Water.State.Config;
		Plan.WaterState = Ground.Water.State;
	}

	// 保留原场地引用的材质、兵种表和类型库，只把本城地基和清除记录应用到临时副本。
	Preset = FWSFCityLevel::MakePreset(Plan, Source.Rules.Get(), *Source.Terrain);
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Preset, Source.Terrain->GetClass(), NAME_None, RF_Transient, Source.Terrain);
	Preset->FieldAsset = Asset;
	auto& Field = Asset->Field;
	Pitch = Field.CellSize * Site.CellsPerPlot;
	Origin = Field.Origin2D + FVector2f(Start.X, Start.Y) * Field.CellSize;
	Asset->Vegetation.RemovedSolids.Append(Ground.Removed);
	for (int32 I = 0; I < Ground.Cleared.Num(); ++I)
	{
		if (!Ground.Cleared[I]) { continue; }
		WSFCityProjection::Visit(Field, Start, Site.CellsPerPlot, I, Site.GridSize.X, [&](int32 Cell)
		{
			Field.Cells[Cell].BaseHeight = Ground.Levels[I];
			for (auto& Layer : Asset->Vegetation.Layers) { Layer.Density[Cell] = 0; }
		});
	}

	// 按残差像素中心反查逻辑格，避免局部整平后地面细节穿过地板。
	auto& Detail = Asset->Layers;
	if (!Detail.DetailCm.IsEmpty() && Ground.Cleared.Contains(1))
	{
		for (int32 Y = 0; Y < Detail.DetailHeight; ++Y)
		{
			const int32 DY = int32((int64(2) * Y + 1) * Field.GridHeight / (2LL * Detail.DetailHeight)) - Start.Y;
			if (DY < 0 || DY >= Site.GridSize.Y * Site.CellsPerPlot) { continue; }
			for (int32 X = 0; X < Detail.DetailWidth; ++X)
			{
				const int32 DX = int32((int64(2) * X + 1) * Field.GridWidth / (2LL * Detail.DetailWidth)) - Start.X;
				if (DX >= 0 && DX < Site.GridSize.X * Site.CellsPerPlot &&
					Ground.Cleared[(DY / Site.CellsPerPlot) * Site.GridSize.X + DX / Site.CellsPerPlot])
				{
					Detail.DetailCm[Y * Detail.DetailWidth + X] = 0;
				}
			}
		}
	}
	Buildings.Reset();
	Plan.CityStructures.Reset();
	for (const auto& Project : City.Buildings)
	{
		const auto* Plot = City.Grid.FindPlacedBuilding(Project.Id);
		if (!Plot) { Error = TEXT("城市建筑缺少占地"); return false; }
		const auto* Visual = Site.BuildingMeshes.Find(Project.Spec.Type);
		const bool bModel = Project.Remaining == 0 && Visual && !Visual->IsNull();
		auto* Mesh = bModel ? Visual->LoadSynchronous() : LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (!Mesh || Mesh->GetBoundingBox().GetSize().GetMin() <= KINDA_SMALL_NUMBER)
		{
			Error = FString::Printf(TEXT("建筑 %s 缺少有效的三维模型"), *Project.Spec.Type.ToString());
			return false;
		}
		Plan.Retain(Mesh);
		const auto Rotated = Plot->GetRotatedSize();
		const auto Base = Plot->BaseSize;
		const auto Corner = Plot->AnchorCell;
		const FVector2f Center = Origin + FVector2f(Corner.X + .5f * Rotated.X, Corner.Y + .5f * Rotated.Y) * Pitch;
		const float Floor = Ground.Levels[Corner.Y * Site.GridSize.X + Corner.X];
		const auto Box = Mesh->GetBoundingBox();
		const FVector Extent = Box.GetSize();
		const double X = Pitch * Base.X / Extent.X, Y = Pitch * Base.Y / Extent.Y;
		const double Z = bModel ? FMath::Min(X, Y) : Pitch * (Project.Remaining > 0 ? .25 : .9) / Extent.Z;
		const FVector Scale(X, Y, Z);
		const FQuat Rotation = FRotator(0, Plot->RotationQuarterTurns * 90., 0).Quaternion();
		const FVector Pivot(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z);
		auto& Building = Buildings.AddDefaulted_GetRef();
		Building.Mesh = Mesh;
		Building.Transform = FTransform(Rotation, FVector(Center.X, Center.Y, Floor) - Rotation.RotateVector(Pivot * Scale), Scale);

		auto& Shape = Plan.CityStructures.AddDefaulted_GetRef();
		Shape.Kind = EWSFObstacleShapeKind::Box;
		Shape.Center2D = Center;
		Shape.Radius = 0;
		Shape.HalfExtents2D = FVector2f(Rotated.X, Rotated.Y) * (.5f * Pitch);
		Shape.BottomZ = Floor;
		Shape.TopZ = Floor + static_cast<float>(Extent.Z * Z);
		Shape.bHasOwnVisual = true;
		Shape.CollisionLayerMask = WSFDefaultFullObstacleLayers;
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

AActor* FWSFCityBattle::SpawnBuildings(UWorld& World) const
{
	if (Buildings.IsEmpty()) { return nullptr; }
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	AActor* Owner = World.SpawnActor<AActor>(Params);
	if (!Owner) { return nullptr; }
	auto* Root = NewObject<USceneComponent>(Owner);
	Owner->SetRootComponent(Root);
	Root->RegisterComponent();
	TMap<UStaticMesh*, UInstancedStaticMeshComponent*> Groups;
	for (const auto& Building : Buildings)
	{
		auto*& Batch = Groups.FindOrAdd(Building.Mesh);
		if (!Batch)
		{
			Batch = NewObject<UInstancedStaticMeshComponent>(Owner);
			Batch->SetupAttachment(Root);
			Batch->SetStaticMesh(Building.Mesh);
			Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Batch->SetCanEverAffectNavigation(false);
			Batch->RegisterComponent();
		}
		Batch->AddInstance(Building.Transform, true);
	}
	return Owner;
}

bool AWSFCampaignScenario::RefreshCityScene(const FWSFCampaignCity* City, FVector2f& OutOriginCm, float& OutCellSizeCm)
{
	if (bResolvingLevel) { return false; }
	TGuardValue<bool> ResolveGuard(bResolvingLevel, true);
	const bool bBound = City && City->Ground.IsBound();
	int32 Finished = 0;
	if (bBound)
	{
		for (const auto& Item : City->Buildings) { Finished += Item.Remaining == 0; }
	}
	// 同一会话内城建只能开工、完工、拆除。战斗与读档均先退城，普通日历推进无需重建整张地表。
	if (!bBound || VisibleCity != City->Id || !CitySurface.IsValid() || VisibleNextId != City->NextBuildingId
		|| VisibleBuildings != City->Buildings.Num() || VisibleFinished != Finished)
	{
		const bool bHadSurface = CitySurface.IsValid();
		const bool bKeepLevel = bBound && VisibleCity == City->Id && CityLevel.GetLevel();
		ON_SCOPE_EXIT
		{
			if (!VisibleCity.IsValid())
			{
				CityLevel.Release();
				if (CitySurface.IsValid()) { CitySurface->Destroy(); }
				CitySurface.Reset();
				if (CityBuildings.IsValid()) { CityBuildings->Destroy(); }
				CityBuildings.Reset();
			}
			// 进入、退出和准备失败都要恢复关卡原先的静态地面。普通施工刷新不重复扫描。
			if (bHadSurface != CitySurface.IsValid()) { WSFTerrainTakeover::Refresh(GetWorld()); }
		};
		VisibleCity.Invalidate();
		if (!bBound || GetWorld()->bIsTearingDown) { return false; }
		const FWSFSettlementId Target = City->Id;
		if (!bKeepLevel) { CityLevel.Release(); }
		const auto* Site = FWSFCityBattle::Find(Settings, Target);
		FWSFScenarioPlan Plan;
		FWSFCityBattle Scene;
		FString Error;
		if (!Site || (!bKeepLevel && !CityLevel.Load(*GetWorld(), Site->CityMap, Error))
			|| bLeaving || GetOpenCity() != Target
			|| !Scene.Prepare(*City, *Site, Plan, Error, CityLevel.GetLevel(), /*bForBattle=*/false))
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("无法显示同城地形 %s"), *Error);
			Notify(TEXT("无法匹配城市地形或构筑物，请检查城市关卡"));
			return false;
		}
		// 临时地面不可被误认为关卡数据源。原地更新时复用实例并直接更换地基副本。
		if (!CitySurface.IsValid())
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags = RF_Transient;
			CitySurface = GetWorld()->SpawnActor<AWSFTerrainActor>(Params);
		}
		if (!CitySurface.IsValid()) { return false; }
		CitySurface->SetFieldAsset(Scene.Preset->FieldAsset);
		VisibleWaterPhase = INDEX_NONE;
		if (CityBuildings.IsValid()) { CityBuildings->Destroy(); }
		CityBuildings = Scene.SpawnBuildings(*GetWorld());
		if ((!Plan.CityStructures.IsEmpty() && !CityBuildings.IsValid())
			|| !CityLevel.Show(GetLevel(), Plan, Scene.Preset->FieldAsset)
			|| bLeaving || !CitySurface.IsValid() || GetOpenCity() != Target) { return false; }
		VisibleCity = Target;
		VisibleNextId = City->NextBuildingId;
		VisibleBuildings = City->Buildings.Num();
		VisibleFinished = Finished;
		VisibleOrigin = Scene.Origin;
		VisiblePitch = Scene.Pitch;
	}
	if (!RefreshCityWater()) { return false; }
	OutOriginCm = VisibleOrigin - FVector2f(GetActorLocation().X, GetActorLocation().Y);
	OutCellSizeCm = VisiblePitch;
	return true;
}

bool AWSFCampaignScenario::RefreshCityWater()
{
	// 日历推进只刷新水网。临时世界可能先进入城市再启动地面 Actor，首帧再试时重新取当前城市。
	bCityWaterPending = false;
	const auto* City = GetSimulation().FindCity(GetOpenCity());
	if (!City || !City->Ground.Water.IsEnabled() || VisibleWaterPhase == City->Ground.Water.ThroughPhase) { return true; }
	if (!CitySurface.IsValid() || VisibleCity != City->Id) { return false; }
	if (!CitySurface->HasActorBegunPlay())
	{
		bCityWaterPending = true;
		return true;
	}
	FString Error;
	if (!CitySurface->ShowCityWater(City->Ground.Water.State, Error))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("城市水面显示失败 %s"), *Error);
		return false;
	}
	VisibleWaterPhase = City->Ground.Water.ThroughPhase;
	return true;
}

bool AWSFCampaignScenario::CanRestoreState(const FWSFCampaignState& Candidate) const
{
	for (const auto& City : Candidate.Cities)
	{
		const auto* Site = FWSFCityBattle::Find(Settings, City.Id);
		if (!City.Ground.IsBound())
		{
			// 无布局的旧网格没有地基或版本，不能冒充已装配的城市关卡。
			if (Site && !Site->CityMap.IsNull()) { return false; }
			continue;
		}
		WSFCityProjection::FSource Source;
		FWSFScenarioPlan Plan;
		FIntPoint Start;
		FString Layout, Error;
		if (!Site || !GetActorQuat().IsIdentity() || !GetActorScale3D().Equals(FVector::OneVector)
			|| !WSFCityProjection::Resolve(City, *Site, Plan, Source, Start, Layout, Error) || Layout != City.Ground.Layout
			|| !WSFCityProjection::MatchesWater(Plan.WaterCycle, City.Ground.Water.State.Config)
			|| (Plan.WaterCycle.bEnabled && !City.Ground.Water.State.Validate(Source.Terrain->Field, Error)))
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("读档被拒绝，城市 %d 的底图或版本不匹配 %s"), City.Id.Value, *Error);
			return false;
		}
	}
	return true;
}

const AWSFTerrainActor* AWSFCampaignScenario::GetCitySurface() const
{
	return CitySurface.Get();
}

bool AWSFCampaignScenario::RequiresCityLevel(FWSFSettlementId Id) const
{
	const auto* Site = FWSFCityBattle::Find(Settings, Id);
	const auto* City = GetSimulation().FindCity(Id);
	return (Site && !Site->CityMap.IsNull()) || (City && City->Ground.Water.IsEnabled());
}

float AWSFCampaignScenario::SampleCityGround(FVector2f Local) const
{
	if (!CitySurface.IsValid() || !CitySurface->FieldAsset) { return 0; }
	const FVector P = GetActorLocation();
	return CitySurface->FieldAsset->Field.SampleGroundHeight(Local + FVector2f(P.X, P.Y)) - float(P.Z);
}

bool AWSFCampaignScenario::TraceCityGround(const FVector& Start, const FVector& Direction, FVector& Hit) const
{
	return CitySurface.IsValid() && CitySurface->FieldAsset
		&& WSFBattleGroundPicking::IntersectHeightField(CitySurface->FieldAsset->Field, Start, Direction, Hit);
}
