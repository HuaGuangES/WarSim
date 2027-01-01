// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "WSFCityProjection.h"

/**
 * @file WSFCampaignInput.cpp
 * @brief 绑定按键、处理镜头和地图操作。会话完成本帧推进且未发生遭遇时，才轮询本地输入。
 */

void AWSFCampaignPawn::PawnClientRestart()
{
	Super::PawnClientRestart();
	if (auto* PC = Cast<APlayerController>(GetController()))
	{
		if (PC != CursorOwner.Get())
		{
			RestoreCursor();
			CursorOwner = PC;
			bSavedCursor = PC->bShowMouseCursor;
		}
		PC->SetShowMouseCursor(true);
	}
}

void AWSFCampaignPawn::RestoreCursor()
{
	if (auto* PC = CursorOwner.Get())
	{
		PC->SetShowMouseCursor(bSavedCursor);
	}
	CursorOwner.Reset();
}

void AWSFCampaignPawn::UnPossessed()
{
	RestoreCursor();
	Super::UnPossessed();
}

void AWSFCampaignPawn::EndPlay(const EEndPlayReason::Type Reason)
{
	if (bTerrainCity)
	{
		bTerrainCity = false;
		RefreshCityScene(nullptr, CityOriginCm, CityCellSizeCm);
	}
	RestoreCursor();
	OnEncounter.Clear();
	Super::EndPlay(Reason);
}

void AWSFCampaignPawn::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AWSFCampaignPawn::Primary);
	Input->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &AWSFCampaignPawn::Secondary);
	Input->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &AWSFCampaignPawn::ZoomIn);
	Input->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &AWSFCampaignPawn::ZoomOut);
	Input->BindKey(EKeys::R, IE_Pressed, this, &AWSFCampaignPawn::RotatePlan);
	Input->BindKey(EKeys::Tab, IE_Pressed, this, &AWSFCampaignPawn::NextPlan);
	Input->BindKey(EKeys::SpaceBar, IE_Pressed, this, &AWSFCampaignPawn::Pause);
	Input->BindKey(EKeys::BackSpace, IE_Pressed, this, &AWSFCampaignPawn::LeaveCity);
}

void AWSFCampaignPawn::UpdateLocalInput(float DeltaSeconds)
{
	auto* PC = Cast<APlayerController>(GetController());
	if (!PC || !PC->IsLocalController())
	{
		return;
	}
	const FVector2f Pan(static_cast<float>(PC->IsInputKeyDown(EKeys::D)) - PC->IsInputKeyDown(EKeys::A),
		static_cast<float>(PC->IsInputKeyDown(EKeys::S)) - PC->IsInputKeyDown(EKeys::W));
	if (!Pan.IsNearlyZero())
	{
		Focus += Pan.GetSafeNormal() * Zoom * DeltaSeconds * 0.6f;
		UpdateCamera();
	}
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		const FIntPoint Cell = CursorCityCell(City->Grid);
		if (Cell != Hover)
		{
			PreviewBuilding(Cell, Rotation);
		}
	}
}

void AWSFCampaignPawn::UpdateCamera()
{
	const FRotator Look(OpenCity.IsValid() ? -76 : -55, -90, 0);
	const float Height = bTerrainCity && OpenCity.IsValid() ? SampleCityGround(Focus) : 0.f;
	Camera->SetRelativeLocationAndRotation(FVector(Focus.X, Focus.Y, Height) - Look.Vector() * Zoom, Look);
}

void AWSFCampaignPawn::ZoomIn()
{
	if (!Simulation->HasEncounter())
	{
		Zoom = FMath::Max(250.0f, Zoom / 1.15f);
		UpdateCamera();
	}
}

void AWSFCampaignPawn::ZoomOut()
{
	if (!Simulation->HasEncounter())
	{
		Zoom = FMath::Min(1000000.0f, Zoom * 1.15f);
		UpdateCamera();
	}
}

bool AWSFCampaignPawn::CursorLocal(FVector2f& Local, float Height) const
{
	auto* PC = Cast<APlayerController>(GetController());
	FVector Origin, Direction;
	if (!PC || !PC->DeprojectMousePositionToWorld(Origin, Direction))
	{
		return false;
	}
	Origin = GetActorTransform().InverseTransformPosition(Origin);
	Direction = GetActorTransform().InverseTransformVector(Direction);
	if (FMath::IsNearlyZero(Direction.Z) || (Origin.Z - Height) * Direction.Z > 0)
	{
		return false;
	}
	const FVector Point = Origin - Direction * ((Origin.Z - Height) / Direction.Z);
	Local = FVector2f(Point.X, Point.Y);
	return true;
}

FIntPoint AWSFCampaignPawn::CursorCityCell(const FWSFCityGrid2D& Grid) const
{
	if (!bTerrainCity)
	{
		FVector2f Local;
		return CursorLocal(Local) ? LocalToCell(Local, Grid) : FIntPoint(-1, -1);
	}

	// 悬浮、开工和拆除都取射线在真实地面的第一个交点，不使用可能遮挡格子的模型碰撞。
	const auto* PC = Cast<APlayerController>(GetController());
	FVector Start, Direction, Hit;
	if (!PC || !PC->DeprojectMousePositionToWorld(Start, Direction) || !TraceCityGround(Start, Direction, Hit))
	{
		return FIntPoint(-1, -1);
	}
	return WSFCityProjection::HitCell(Hit, GetActorTransform(), CityOriginCm, CityCellSizeCm,
		FIntPoint(Grid.GridWidth, Grid.GridHeight));
}

FWSFSettlementId AWSFCampaignPawn::PickNode(FVector2f Local) const
{
	FWSFSettlementId Pick;
	float Best = FMath::Square(64.0f);
	for (const auto& Node : Simulation->GetState().Graph.GetNodes())
	{
		const float Dist = FVector2f::DistSquared(Node.MapPos2D, Local);
		if (Dist < Best)
		{
			Best = Dist;
			Pick = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
		}
	}
	return Pick;
}

bool AWSFCampaignPawn::SelectArmy(FWSFArmyId Id)
{
	const auto* Army = Simulation->FindArmy(Id);
	if (!Army || Army->Faction != PlayerFaction || !Army->Soldiers || Simulation->HasEncounter() || OpenCity.IsValid())
	{
		return false;
	}
	Selection = Id;
	UpdateArmies();
	return true;
}

bool AWSFCampaignPawn::OrderMarch(FWSFSettlementId City)
{
	const bool bAccepted = !OpenCity.IsValid() && Selection.IsValid() && Simulation->March(Selection, City);
	OnMarchOrder(bAccepted, City);
	return bAccepted;
}

bool AWSFCampaignPawn::EnterCity(FWSFSettlementId Id)
{
	const auto* City = Simulation->FindCity(Id);
	if (!CanReplaceCampaign() || !City || Simulation->HasEncounter()
		|| Simulation->GetState().Graph.FindNode(Id.ToGraphNodeId())->OwnerGroupId != PlayerFaction.Value)
	{
		return false;
	}
	if (!OpenCity.IsValid())
	{
		MapFocus = Focus;
		MapZoom = Zoom;
	}
	OpenCity = Id;
	Simulation->ObserveCity(Id);
	Selection.Invalidate();
	Hover = FIntPoint(-1, -1);
	BlueprintIndex = 0;
	Rotation = 0;
	RefreshScene(/*bFocusCity=*/true);
	return OpenCity == Id;
}

void AWSFCampaignPawn::LeaveCity()
{
	if (OpenCity.IsValid())
	{
		OpenCity.Invalidate();
		Simulation->ObserveCity({});
		Focus = MapFocus;
		Zoom = MapZoom;
		UpdateCamera();
		RefreshScene();
	}
}

bool AWSFCampaignPawn::PlaceBuilding()
{
	if (!CanReplaceCampaign() || !Blueprints.IsValidIndex(BlueprintIndex)
		|| Simulation->Build(OpenCity, Blueprints[BlueprintIndex], Hover, Rotation) == INDEX_NONE)
	{
		return false;
	}
	RefreshScene();
	return true;
}

bool AWSFCampaignPawn::RemoveBuilding(FIntPoint Cell)
{
	const auto* City = Simulation->FindCity(OpenCity);
	if (!CanReplaceCampaign() || !City || !City->Grid.IsValidCell(Cell.X, Cell.Y)
		|| !Simulation->Demolish(OpenCity, City->Grid.GetBuildingAtCell(Cell.X, Cell.Y)))
	{
		return false;
	}
	RefreshScene();
	return true;
}

void AWSFCampaignPawn::RotatePlan()
{
	if (OpenCity.IsValid())
	{
		PreviewBuilding(Hover, Rotation + 1);
	}
}

void AWSFCampaignPawn::NextPlan()
{
	if (OpenCity.IsValid() && !Blueprints.IsEmpty())
	{
		BlueprintIndex = (BlueprintIndex + 1) % Blueprints.Num();
		PreviewBuilding(Hover, Rotation);
	}
}

void AWSFCampaignPawn::Primary()
{
	if (!bReady || Simulation->HasEncounter())
	{
		return;
	}
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		if (PreviewBuilding(CursorCityCell(City->Grid), Rotation))
		{
			PlaceBuilding();
		}
		return;
	}
	// 命中柱体与底座使用各自的投影高度。同一据点按稳定顺序轮换驻军，最后进入内政。
	FVector2f Local;
	if (!CursorLocal(Local)) { return; }
	FVector2f Marker = Local;
	CursorLocal(Marker, 96.0f);
	const auto Id = PickNode(Local);
	FWSFArmyId First;
	bool bAfterSelected = false;
	for (const auto& Army : Simulation->GetState().Armies)
	{
		if (Army.Faction != PlayerFaction || Army.Soldiers <= 0)
		{
			continue;
		}
		const auto Position = GetArmyPosition(Army);
		if (FMath::Min(FVector2f::DistSquared(Position, Local), FVector2f::DistSquared(Position, Marker)) > FMath::Square(58.0f))
		{
			continue;
		}
		if (bAfterSelected)
		{
			SelectArmy(Army.Id);
			return;
		}
		if (!First.IsValid())
		{
			First = Army.Id;
		}
		bAfterSelected = Army.Id == Selection;
	}
	if (First.IsValid() && (!bAfterSelected || !Id.IsValid()))
	{
		SelectArmy(First);
		return;
	}
	if (!EnterCity(Id))
	{
		Selection.Invalidate();
		UpdateArmies();
	}
}

void AWSFCampaignPawn::Secondary()
{
	if (!bReady || Simulation->HasEncounter())
	{
		return;
	}
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		RemoveBuilding(CursorCityCell(City->Grid));
	}
	else if (FVector2f Local; CursorLocal(Local))
	{
		OrderMarch(PickNode(Local));
	}
}
