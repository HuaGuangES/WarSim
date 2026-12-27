// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "GameFramework/PlayerController.h"

/**
 * @file WSFCampaignInput.cpp
 * @brief 共用鼠标投影与地图坐标。输入只提交战略命令，遭遇期间冻结战略操作。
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

void AWSFCampaignPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bReady)
	{
		return;
	}
	const int32 Steps = Simulation->Advance(DeltaSeconds);
	if (Simulation->HasEncounter())
	{
		const int64 Serial = Simulation->GetState().Encounter.Serial;
		// 接敌立即收起城建并显示接触位置。宿主稍后绑定时仍能收到本次交接。
		if (Steps > 0 || OpenCity.IsValid())
		{
			VisualPhase = 1;
			LeaveCity();
			RefreshScene();
		}
		if (Serial != NotifiedSerial && OnEncounter.IsBound())
		{
			NotifiedSerial = Serial;
			OnEncounter.Broadcast(Serial);
		}
		return;
	}
	if (Steps > 0)
	{
		VisualPhase = 0;
		if (OpenCity.IsValid() && Simulation->GetState().Graph.FindNode(OpenCity.ToGraphNodeId())->OwnerGroupId != PlayerFaction.Value)
		{
			LeaveCity();
		}
		RefreshScene();
	}
	const auto& Clock = Simulation->GetState().Clock;
	if (VisualPhase < 1.0f && !Clock.IsPaused())
	{
		VisualPhase = FMath::Min(1.0f, VisualPhase + DeltaSeconds * Clock.GetTimeScale() / FMath::Min(0.75f, Clock.SecondsPerPhase));
		if (!OpenCity.IsValid())
		{
			UpdateArmies();
		}
	}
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
		FVector2f Local;
		const FIntPoint Cell = CursorLocal(Local) ? LocalToCell(Local, City->Grid) : FIntPoint(-1, -1);
		if (Cell != Hover)
		{
			PreviewBuilding(Cell, Rotation);
		}
	}
}

void AWSFCampaignPawn::UpdateCamera()
{
	const FRotator Look(OpenCity.IsValid() ? -76 : -55, -90, 0);
	Camera->SetRelativeLocationAndRotation(FVector(Focus.X, Focus.Y, 0) - Look.Vector() * Zoom, Look);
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

void AWSFCampaignPawn::Pause()
{
	if (!Simulation->HasEncounter())
	{
		Simulation->SetPaused(!Simulation->GetState().Clock.IsPaused());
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

bool AWSFCampaignPawn::StepCampaign()
{
	if (!bReady || !Simulation->StepPhase()) { return false; }
	VisualPhase = 1;
	// 与实时推进一致，接敌或据点易主后立即关闭内政，不能继续向失去的城池下令。
	if (OpenCity.IsValid() && (Simulation->HasEncounter() ||
		Simulation->GetState().Graph.FindNode(OpenCity.ToGraphNodeId())->OwnerGroupId != PlayerFaction.Value))
	{
		LeaveCity();
		return true;
	}
	RefreshScene();
	return true;
}

bool AWSFCampaignPawn::SetRoadCost(int32 EdgeId, float Cost)
{
	if (!bReady || OpenCity.IsValid() || !Simulation->SetRoadCost(EdgeId, Cost)) { return false; }
	RefreshScene();
	return true;
}

bool AWSFCampaignPawn::SetControl(FWSFSettlementId Site, int32 Group)
{
	if (!bReady || OpenCity.IsValid() || !Simulation->SetControl(Site, Group)) { return false; }
	RefreshScene();
	return true;
}

bool AWSFCampaignPawn::EnterCity(FWSFSettlementId Id)
{
	const auto* City = Simulation->FindCity(Id);
	if (!City || Simulation->HasEncounter() || Simulation->GetState().Graph.FindNode(Id.ToGraphNodeId())->OwnerGroupId != PlayerFaction.Value)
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
	Rotation = BlueprintIndex = 0;
	Focus = FVector2f::ZeroVector;
	Zoom = 170.0f * FMath::Max(City->Grid.GridWidth, City->Grid.GridHeight);
	UpdateCamera();
	RefreshScene();
	return true;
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
	if (!Blueprints.IsValidIndex(BlueprintIndex)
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
	if (!City || !City->Grid.IsValidCell(Cell.X, Cell.Y)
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
	FVector2f Local;
	if (!bReady || Simulation->HasEncounter() || !CursorLocal(Local))
	{
		return;
	}
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		if (PreviewBuilding(LocalToCell(Local, City->Grid), Rotation))
		{
			PlaceBuilding();
		}
		return;
	}
	// 命中柱体与底座使用各自的投影高度。同一据点按稳定顺序轮换驻军，最后进入内政。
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
	FVector2f Local;
	if (!bReady || Simulation->HasEncounter() || !CursorLocal(Local))
	{
		return;
	}
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		RemoveBuilding(LocalToCell(Local, City->Grid));
	}
	else
	{
		OrderMarch(PickNode(Local));
	}
}

bool AWSFCampaignPawn::SubmitBattle(int64 Serial, const FWSFBattleResult& Result)
{
	if (!Simulation->ResolveBattle(Serial, Result))
	{
		return false;
	}
	Selection.Invalidate();
	VisualPhase = 0.0f;
	RefreshScene();
	return true;
}

FString AWSFCampaignPawn::GetStatus() const
{
	const auto& Clock = Simulation->GetState().Clock;
	FString Text = FString::Printf(TEXT("%d 年 %d 月 %d 日   时段 %d / %d   %s"), Clock.Year, Clock.Month, Clock.Day,
		Clock.PhaseOfDay + 1, Clock.PhasesPerDay, Clock.IsPaused() ? TEXT("暂停") : TEXT("推进中"));
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		Text += FString::Printf(TEXT("    粮食 %d    建材 %d"), City->Grain, City->Materials);
		if (Blueprints.IsValidIndex(BlueprintIndex))
		{
			const auto& Plan = Blueprints[BlueprintIndex];
			Text += FString::Printf(TEXT("    %s  建材 %d  工期 %d"), *Plan.Type.ToString(), Plan.Cost, Plan.Phases);
		}
	}
	else if (const auto* Army = Simulation->FindArmy(Selection))
	{
		Text += FString::Printf(TEXT("    军团 %d    兵力 %d    军粮 %d"), Army->Id.Value, Army->Soldiers, Army->Grain);
	}
	return Text;
}
