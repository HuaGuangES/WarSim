// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCityBattle.h"
#include "Battle/WSFScenarioPlan.h"
#include "Camera/WSFBattleTerrainPicking.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainTakeover.h"
#include "Misc/ScopeExit.h"
#include "WSFScenarioModule.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCityProjection
{
	static bool Resolve(const FWSFCampaignCity& City, const FWSFScenarioSettlement& Site,
		UWSFBattleScenarioAsset*& Source, FIntPoint& Start, FString& Key, FString& Error)
	{
		Source = Site.CityPreset.LoadSynchronous();
		if (!Source || !Source->FieldAsset || !City.Grid.IsValidGrid()
			|| Site.Node.NodeId != City.Id.ToGraphNodeId() || Site.CellsPerPlot < 1 || Site.CellsPerPlot > 32
			|| Site.LayoutVersion <= 0 || City.Grid.GridWidth != Site.GridSize.X || City.Grid.GridHeight != Site.GridSize.Y)
		{
			Error = TEXT("城市网格、战场预设或建设格边长无效");
			return false;
		}
		if (!Source->FieldAsset->ValidateField(Error)) { return false; }
		const auto& Field = Source->FieldAsset->Field;
		if (Site.GridSize.X > Field.GridWidth / Site.CellsPerPlot || Site.GridSize.Y > Field.GridHeight / Site.CellsPerPlot
			|| !AWSFDynamicBattleTerrainActor::CanPreviewField(Field))
		{
			Error = TEXT("建设区超出整张城市底图或地表表现预算");
			return false;
		}
		Start = (FIntPoint(Field.GridWidth, Field.GridHeight) - Site.GridSize * Site.CellsPerPlot) / 2;
		Key = FString::Printf(TEXT("%s|%d|%dx%d|%.9g,%.9g,%.9g|%d|%d"),
			*Source->FieldAsset->GetPathName(), Site.LayoutVersion, Field.GridWidth, Field.GridHeight,
			Field.Origin2D.X, Field.Origin2D.Y, Field.CellSize, Site.CellsPerPlot, Source->FieldAsset->Vegetation.Seed);
		return true;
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
	UWSFBattleScenarioAsset* Source;
	FIntPoint Start;
	FWSFCityGround Ground;
	if (!WSFCityProjection::Resolve(City, Site, Source, Start, Ground.Layout, Error)) { return false; }
	const auto& Field = Source->FieldAsset->Field;
	const int32 Edge = Site.CellsPerPlot;
	Ground.Cleared.SetNumZeroed(City.Grid.Cells.Num());
	Ground.Levels.Reserve(City.Grid.Cells.Num());
	for (int32 I = 0; I < City.Grid.Cells.Num(); ++I)
	{
		double Sum = 0;
		WSFCityProjection::Visit(Field, Start, Edge, I, City.Grid.GridWidth,
			[&](int32 Cell) { Sum += Field.Cells[Cell].BaseHeight; });
		Ground.Levels.Add(static_cast<float>(Sum / (Edge * Edge)));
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
	FWSFScenarioPlan& Plan, FString& Error)
{
	UWSFBattleScenarioAsset* Source;
	FIntPoint Start;
	FString Layout;
	if (!WSFCityProjection::Resolve(City, Site, Source, Start, Layout, Error)) { return false; }
	const auto& Ground = City.Ground;
	if (Layout != Ground.Layout || Ground.Levels.Num() != City.Grid.Cells.Num() || Ground.Cleared.Num() != Ground.Levels.Num())
	{
		Error = TEXT("城市存档与底图版本或网格不匹配");
		return false;
	}

	// 保留原场地引用的材质、兵种表和类型库，只把本城地基和清除记录应用到临时副本。
	Preset = NewObject<UWSFBattleScenarioAsset>(GetTransientPackage(), Source->GetClass(), NAME_None, RF_Transient, Source);
	Plan.Retain(Preset);
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Preset, Source->FieldAsset->GetClass(), NAME_None, RF_Transient, Source->FieldAsset.Get());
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
	AActor* Owner = World.SpawnActor<AActor>();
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
		ON_SCOPE_EXIT
		{
			// 进入、退出和准备失败都要恢复关卡原先的静态地面。普通施工刷新不重复扫描。
			if (bHadSurface != CitySurface.IsValid()) { WSFTerrainTakeover::Refresh(GetWorld()); }
		};
		if (CitySurface.IsValid()) { CitySurface->Destroy(); }
		CitySurface.Reset();
		if (CityBuildings.IsValid()) { CityBuildings->Destroy(); }
		VisibleCity.Invalidate();
		if (!bBound || GetWorld()->bIsTearingDown) { return false; }
		const auto* Site = FWSFCityBattle::Find(Settings, City->Id);
		FWSFScenarioPlan Plan;
		FWSFCityBattle Scene;
		FString Error;
		if (!Site || !Scene.Prepare(*City, *Site, Plan, Error))
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("无法显示同城地形 %s"), *Error);
			Notify(TEXT("无法匹配城市底图，当前为网格预览"));
			return false;
		}
		CitySurface = GetWorld()->SpawnActor<AWSFTerrainActor>();
		if (!CitySurface.IsValid()) { return false; }
		CitySurface->SetFieldAsset(Scene.Preset->FieldAsset);
		CityBuildings = Scene.SpawnBuildings(*GetWorld());
		VisibleCity = City->Id;
		VisibleNextId = City->NextBuildingId;
		VisibleBuildings = City->Buildings.Num();
		VisibleFinished = Finished;
		VisibleOrigin = Scene.Origin;
		VisiblePitch = Scene.Pitch;
	}
	OutOriginCm = VisibleOrigin - FVector2f(GetActorLocation().X, GetActorLocation().Y);
	OutCellSizeCm = VisiblePitch;
	return true;
}

bool AWSFCampaignScenario::CanRestoreState(const FWSFCampaignState& Candidate) const
{
	for (const auto& City : Candidate.Cities)
	{
		if (!City.Ground.IsBound()) { continue; }
		const auto* Site = FWSFCityBattle::Find(Settings, City.Id);
		UWSFBattleScenarioAsset* Source;
		FIntPoint Start;
		FString Layout, Error;
		if (!Site || !GetActorQuat().IsIdentity() || !GetActorScale3D().Equals(FVector::OneVector)
			|| !WSFCityProjection::Resolve(City, *Site, Source, Start, Layout, Error) || Layout != City.Ground.Layout)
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
