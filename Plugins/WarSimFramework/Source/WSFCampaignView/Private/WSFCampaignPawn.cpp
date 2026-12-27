// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFCampaignPawn)

/**
 * @file WSFCampaignPawn.cpp
 * @brief 按用途合并实例批次。静态节点和道路只在场景切换或战略结算时重建，移动时只更新军团标记。
 */

namespace WSFCampaignView
{
	enum ELayer : int32
	{
		Ground, Road, Friendly, Foreign, Neutral, Building, Work, Valid, Invalid, Selected, AllyArmy, EnemyArmy, Count
	};

	static constexpr float Cell = 100.0f;
	static const FLinearColor Palette[] = {
		{0.045f, 0.085f, 0.105f}, {0.55f, 0.43f, 0.24f}, {0.07f, 0.49f, 0.81f}, {0.85f, 0.18f, 0.12f},
		{0.43f, 0.46f, 0.45f}, {0.3f, 0.65f, 0.72f}, {0.85f, 0.52f, 0.17f}, {0.14f, 0.93f, 0.38f},
		{0.96f, 0.1f, 0.1f}, {1.0f, 0.8f, 0.21f}, {0.22f, 0.82f, 1.0f}, {1.0f, 0.36f, 0.2f}
	};
	static_assert(UE_ARRAY_COUNT(Palette) == Count);

	static FVector CellCenter(const FWSFCityGrid2D& Grid, FIntPoint Anchor, FIntPoint Size, float Z)
	{
		return FVector((Anchor.X + (Size.X - Grid.GridWidth) * 0.5f) * Cell,
			(Anchor.Y + (Size.Y - Grid.GridHeight) * 0.5f) * Cell, Z);
	}
}

FVector AWSFCampaignPawn::CityCellCenter(const FWSFCityGrid2D& Grid, FIntPoint Anchor, FIntPoint Size, float Z)
{
	return WSFCampaignView::CellCenter(Grid, Anchor, Size, Z);
}

AWSFCampaignPawn::AWSFCampaignPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(RootComponent);
	Camera->FieldOfView = 55.0f;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Base(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	Material = Base.Object;
	for (int32 Layer = 0; Layer < WSFCampaignView::Count; ++Layer)
	{
		const FName Name(*FString::Printf(TEXT("Layer_%d"), Layer));
		auto* Batch = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
		Batch->SetupAttachment(RootComponent);
		Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Batch->SetCanEverAffectNavigation(false);
		Batch->SetStaticMesh(Layer >= WSFCampaignView::Selected ? Cylinder.Object : Cube.Object);
		Batch->SetCastShadow(false);
		MapBatches.Add(Batch);
	}
}

void AWSFCampaignPawn::BeginPlay()
{
	Super::BeginPlay();
	if (Material)
	{
		for (int32 Index = 0; Index < MapBatches.Num(); ++Index)
		{
			auto* Instance = UMaterialInstanceDynamic::Create(Material, this);
			Instance->SetVectorParameterValue(TEXT("Color"), WSFCampaignView::Palette[Index]);
			Instance->SetVectorParameterValue(TEXT("BaseColor"), WSFCampaignView::Palette[Index]);
			MapBatches[Index]->SetMaterial(0, Instance);
		}
	}
	UpdateCamera();
}

void AWSFCampaignPawn::AddBlock(int32 Layer, FVector Center, FVector Size, float Yaw)
{
	MapBatches[Layer]->AddInstance(FTransform(FRotator(0, Yaw, 0), Center, Size / 100.0));
}

bool AWSFCampaignPawn::InitializeCampaign(FWSFCampaignState Scenario, FWSFFactionId Player)
{
	if (!Player.IsValid() || !Simulation->Initialize(MoveTemp(Scenario)))
	{
		return false;
	}
	PlayerFaction = Player;
	ResetView();
	return true;
}

bool AWSFCampaignPawn::RestoreCampaign(TConstArrayView<uint8> Bytes)
{
	if (!bReady || !Simulation->Load(Bytes))
	{
		return false;
	}
	ResetView();
	return true;
}

void AWSFCampaignPawn::AttachCampaign(TSharedRef<FWSFCampaignSimulation> Session, FWSFFactionId Player)
{
	Simulation = MoveTemp(Session);
	PlayerFaction = Player;
	ResetView();
}

void AWSFCampaignPawn::ResetView()
{
	bReady = true;
	OpenCity.Invalidate();
	Selection.Invalidate();
	NotifiedSerial = 0;
	VisualPhase = 1.0f;
	FBox2f Bounds(ForceInit);
	for (const auto& Node : Simulation->GetState().Graph.GetNodes())
	{
		Bounds += Node.MapPos2D;
	}
	Focus = Bounds.GetCenter();
	Zoom = FMath::Max(800.0f, Bounds.GetSize().GetMax() * 1.65f + 500.0f);
	UpdateCamera();
	RefreshScene();
}

FVector2f AWSFCampaignPawn::RoadPoint(const FWSFCampaignGraph& Graph, const FWSFGraphEdge& Road, float Alpha)
{
	const auto* A = Graph.FindNode(Road.NodeA);
	const auto* B = Graph.FindNode(Road.NodeB);
	if (!A || !B)
	{
		return FVector2f::ZeroVector;
	}
	// 二次曲线共用端点与控制点。反向行军只反转参数，不重新计算法线。
	const FVector2f Delta = B->MapPos2D - A->MapPos2D;
	const FVector2f Bend(-Delta.Y, Delta.X);
	const float T = FMath::Clamp(Alpha, 0.0f, 1.0f);
	return A->MapPos2D + T * Delta + (Road.EdgeId % 2 == 0 ? 0.32f : -0.32f) * T * (1.0f - T) * Bend;
}

FVector2f AWSFCampaignPawn::GetArmyPosition(const FWSFCampaignArmy& Army) const
{
	const auto& Graph = Simulation->GetState().Graph;
	if (VisualPhase < 1.0f)
	{
		for (const auto& Leg : Simulation->GetRecentLegs())
		{
			if (Leg.Army == Army.Id && VisualPhase >= Leg.BeginTime && VisualPhase < Leg.EndTime)
			{
				const float T = (VisualPhase - Leg.BeginTime) / (Leg.EndTime - Leg.BeginTime);
				return RoadPoint(Graph, *Graph.FindEdge(Leg.EdgeId), FMath::Lerp(Leg.BeginProgress, Leg.EndProgress, T));
			}
		}
	}
	if (const auto* Road = Graph.FindEdge(Army.EdgeId))
	{
		return RoadPoint(Graph, *Road, Road->NodeA == Army.Station.ToGraphNodeId() ? Army.Progress : 1.0f - Army.Progress);
	}
	return Simulation->GetMapPosition(Army);
}

FIntPoint AWSFCampaignPawn::LocalToCell(FVector2f Local, const FWSFCityGrid2D& Grid)
{
	return FIntPoint(FMath::FloorToInt(Local.X / WSFCampaignView::Cell + Grid.GridWidth * 0.5f),
		FMath::FloorToInt(Local.Y / WSFCampaignView::Cell + Grid.GridHeight * 0.5f));
}

void AWSFCampaignPawn::RefreshScene()
{
	++MapRevision;
	using namespace WSFCampaignView;
	for (auto& Batch : MapBatches)
	{
		Batch->ClearInstances();
	}
	const auto& State = Simulation->GetState();
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		const auto& Grid = City->Grid;
		for (int32 Y = 0; Y < Grid.GridHeight; ++Y)
		{
			for (int32 X = 0; X < Grid.GridWidth; ++X)
			{
				const bool bBlocked = (Grid.GetCell(X, Y).TerrainMask & static_cast<uint8>(EWSFGridTerrainMask::Blocked)) != 0;
				AddBlock(bBlocked ? Neutral : Ground, CellCenter(Grid, {X, Y}, {1, 1}, -4), FVector(96, 96, 8));
			}
		}
		for (const auto& Project : City->Buildings)
		{
			const auto* Placement = Grid.FindPlacedBuilding(Project.Id);
			const auto Size = Placement->GetRotatedSize();
			const float Height = Project.Remaining > 0 ? 28.0f : 88.0f;
			AddBlock(Project.Remaining > 0 ? Work : Building, CellCenter(Grid, Placement->AnchorCell, Size, Height / 2),
				FVector(Size.X * Cell - 10, Size.Y * Cell - 10, Height));
		}
		PreviewBuilding(Hover, Rotation);
		return;
	}

	FBox2f Bounds(ForceInit);
	for (const auto& Node : State.Graph.GetNodes())
	{
		Bounds += Node.MapPos2D;
		const int32 Layer = Node.OwnerGroupId == INDEX_NONE ? Neutral : Node.OwnerGroupId == PlayerFaction.Value ? Friendly : Foreign;
		const float Radius = Simulation->FindCity(FWSFSettlementId::FromGraphNodeId(Node.NodeId)) ? 86.0f : 40.0f;
		AddBlock(Layer, FVector(Node.MapPos2D.X, Node.MapPos2D.Y, 25), FVector(Radius, Radius, 50));
	}
	const auto Center = Bounds.GetCenter();
	const auto Size = Bounds.GetSize();
	AddBlock(Ground, FVector(Center.X, Center.Y, -10), FVector(Size.X + 700, Size.Y + 700, 18));
	for (const auto& Edge : State.Graph.GetEdges())
	{
		auto From = RoadPoint(State.Graph, Edge, 0);
		for (int32 Part = 1; Part <= 16; ++Part)
		{
			const auto To = RoadPoint(State.Graph, Edge, Part / 16.0f);
			const auto Middle = (To + From) * 0.5f;
			const auto Delta = To - From;
			const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(Delta.Y, Delta.X));
			AddBlock(Edge.BaseCostMultiplier > KINDA_SMALL_NUMBER ? Road : Neutral, FVector(Middle.X, Middle.Y, 1),
				FVector(Delta.Size() + 1, 12, 4), Yaw);
			if (!Edge.bBidirectional && Part == 8)
			{
				for (int32 Side : { -1, 1 })
				{
					const FVector Tip = FVector(To.X, To.Y, 5);
					const FRotator Arrow(0, Yaw + 35 * Side, 0);
					AddBlock(Road, Tip - Arrow.Vector() * 16, FVector(32, 7, 4), Arrow.Yaw);
				}
			}
			From = To;
		}
	}
	UpdateArmies();
}

void AWSFCampaignPawn::UpdateArmies()
{
	using namespace WSFCampaignView;
	// 连续插值不重建实例缓冲区。只在编制消失或选择变化时增减实例。
	int32 Used[Count] = {};
	auto Marker = [&](int32 Layer, FVector Center, FVector Size)
	{
		auto* Batch = MapBatches[Layer].Get();
		const int32 Index = Used[Layer]++;
		const FTransform Transform(FQuat::Identity, Center, Size / 100.0);
		if (Index < Batch->GetInstanceCount())
		{
			Batch->UpdateInstanceTransform(Index, Transform, false, false, true);
		}
		else
		{
			Batch->AddInstance(Transform);
		}
	};
	for (const auto& Army : Simulation->GetState().Armies)
	{
		if (Army.Soldiers <= 0)
		{
			continue;
		}
		const auto Position = GetArmyPosition(Army);
		Marker(Army.Faction == PlayerFaction ? AllyArmy : EnemyArmy,
			FVector(Position.X, Position.Y, 96), FVector(46, 46, 88));
		if (Army.Id == Selection)
		{
			Marker(Selected, FVector(Position.X, Position.Y, 54), FVector(76, 76, 6));
		}
	}
	for (int32 Layer = Selected; Layer < Count; ++Layer)
	{
		auto* Batch = MapBatches[Layer].Get();
		while (Batch->GetInstanceCount() > Used[Layer])
		{
			Batch->RemoveInstance(Batch->GetInstanceCount() - 1);
		}
		if (Used[Layer] > 0)
		{
			Batch->MarkRenderStateDirty();
		}
	}
}

bool AWSFCampaignPawn::PreviewBuilding(FIntPoint CellIndex, int32 QuarterTurns)
{
	using namespace WSFCampaignView;
	Hover = CellIndex;
	Rotation = FWSFCityGrid2D::NormalizeQuarterTurns(QuarterTurns);
	MapBatches[Valid]->ClearInstances();
	MapBatches[Invalid]->ClearInstances();
	BuildCheck = EWSFBuildCheck::Invalid;
	const auto* City = Simulation->FindCity(OpenCity);
	if (!City || !City->Grid.IsValidCell(Hover.X, Hover.Y) || !Blueprints.IsValidIndex(BlueprintIndex))
	{
		return false;
	}
	const auto& Spec = Blueprints[BlueprintIndex];
	BuildCheck = Simulation->CheckBuild(OpenCity, Spec, Hover, Rotation);
	const bool bMayPlace = BuildCheck == EWSFBuildCheck::Allowed;
	const FIntPoint Size = FWSFCityGrid2D::GetRotatedFootprintSize(Spec.Size, Rotation);
	if (Size.X > 0 && Size.Y > 0)
	{
		// 用空心边框标记实际占地，避免覆盖已有建筑。红色表示无法提交。
		const int32 Layer = bMayPlace ? Valid : Invalid;
		const auto Center = CellCenter(City->Grid, Hover, Size, 95);
		for (int32 Side : { -1, 1 })
		{
			AddBlock(Layer, Center + FVector(Side * 0.5f * Size.X * Cell, 0, 0), FVector(6, Size.Y * Cell, 6));
			AddBlock(Layer, Center + FVector(0, Side * 0.5f * Size.Y * Cell, 0), FVector(Size.X * Cell, 6, 6));
		}
	}
	return bMayPlace;
}
