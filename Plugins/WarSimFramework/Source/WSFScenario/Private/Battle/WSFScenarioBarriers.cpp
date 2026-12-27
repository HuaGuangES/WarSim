// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFScenarioPlan.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFScenarioBarriers.cpp
 * @brief 按门的局部偏移切分实墙，显示顺序沿用编辑器数组。门使用固定句柄，开关只更新启用状态。
 */

bool FWSFScenarioPlan::AddBarrier(AWSFScenarioBarrier& Actor, const FWSFBattleField25D& Field,
	float FirstWidth, FString& Error)
{
	const auto Origin = FVector2f(FVector2D(Actor.GetActorLocation()));
	const auto Rotation = Actor.GetActorRotation();
	if (!FMath::IsFinite(Actor.HalfLength) || Actor.HalfLength <= 0 || !FMath::IsFinite(Actor.HalfThickness)
		|| Actor.HalfThickness <= 0 || !FMath::IsFinite(Actor.TopZ) || !FMath::IsFinite(Actor.BottomZ)
		|| Actor.CollisionLayerMask < 1 || Actor.CollisionLayerMask > MAX_uint8
		|| Actor.TopZ <= Actor.BottomZ || Origin.ContainsNaN() || Rotation.ContainsNaN()
		|| !FMath::IsNearlyZero(Rotation.Pitch) || !FMath::IsNearlyZero(Rotation.Roll)
		|| !Actor.GetActorScale3D().Equals(FVector::OneVector))
	{
		Error = FString::Printf(TEXT("%s 尺寸或高度无效，墙体仅支持水平旋转和单位缩放"), *Actor.GetName());
		return false;
	}
	auto& Wall = Walls.AddDefaulted_GetRef();
	Wall.Source = &Actor;
	const float Yaw = FMath::DegreesToRadians(static_cast<float>(Rotation.Yaw));
	float Sin, Cos;
	WSFFloatMath::SinCosRad(Yaw, Sin, Cos);
	const FVector2f Axis(-Sin, Cos);

	// 先保留摆放顺序，再按开口左端排序。物理段和界面之间通过原下标关联。
	TArray<int32> Order;
	const int32 Base = Gates.Num();
	for (const auto& Opening : Actor.Gates)
	{
		const float Width = Gates.IsEmpty() && FirstWidth > 0 ? FirstWidth : Opening.Width;
		if (Opening.Key.IsNone() || Gates.ContainsByPredicate([&](const auto& Gate) { return Gate.Key == Opening.Key; })
			|| !FMath::IsFinite(Width) || !FMath::IsFinite(Opening.Offset) || Width <= 0)
		{
			Error = FString::Printf(TEXT("%s 门标识 %s 重复或参数无效"), *Actor.GetName(), *Opening.Key.ToString());
			return false;
		}
		Order.Add(Gates.Num() - Base);
		auto& State = Gates.AddDefaulted_GetRef();
		State.Key = Opening.Key;
		State.Label = Opening.Label.IsEmpty() ? FText::FromName(Opening.Key) : Opening.Label;
		State.Center = FVector2D(Origin + Axis * Opening.Offset);
		State.Axis = FVector2D(Axis);
		State.Width = Width;
		State.bClosed = Opening.bClosed;
	}
	Order.Sort([&](int32 A, int32 B) { return Actor.Gates[A].Offset < Actor.Gates[B].Offset; });

	auto Add = [&](float From, float To, int32 Gate)
	{
		if (To <= From)
		{
			return;
		}
		auto Shape = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Origin + Axis * ((From + To) * 0.5f),
			FVector2f(Actor.HalfThickness, (To - From) * 0.5f), Yaw);
		Shape.BottomZ = Actor.BottomZ;
		Shape.TopZ = Actor.TopZ;
		Shape.CollisionLayerMask = static_cast<uint8>(Actor.CollisionLayerMask);
		Shape.bEnabled = Gate == INDEX_NONE || Gates[Gate].bClosed;
		Wall.Shapes.Add(Shape);
		Wall.GateIndices.Add(Gate);
	};
	float Cursor = -Actor.HalfLength;
	for (const int32 Index : Order)
	{
		const auto& Gate = Gates[Base + Index];
		const float Begin = Actor.Gates[Index].Offset - Gate.Width * 0.5f;
		const float End = Actor.Gates[Index].Offset + Gate.Width * 0.5f;
		if (Begin < Cursor || End > Actor.HalfLength)
		{
			Error = FString::Printf(TEXT("%s 开口超出墙长或与其他开口重叠"), *Gate.Key.ToString());
			return false;
		}
		Add(Cursor, Begin, INDEX_NONE);
		Add(Begin, End, Base + Index);
		Cursor = End;
	}
	Add(Cursor, Actor.HalfLength, INDEX_NONE);
	return true;
}

void AWSFBattleScenario::RefreshBarriers()
{
	for (const auto& Wall : Walls)
	{
		if (auto* Source = Wall.Source.Get())
		{
			Source->ShowSections(GetBattle()->GetSimulation(), Wall.Sections);
		}
	}
}

bool AWSFBattleScenario::IsGateOccupied(FName Key) const
{
	const int32 Index = GateStates.IndexOfByPredicate([Key](const auto& Gate) { return Gate.Key == Key; });
	if (!IsReady() || !GateHandles.IsValidIndex(Index))
	{
		return false;
	}
	return GetBattle()->GetSimulation().IsDeploymentObstacleOccupied(GateHandles[Index]);
}

bool AWSFBattleScenario::SetGateClosed(FName Key, bool bClosed)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	const int32 Index = GateStates.IndexOfByPredicate([Key](const auto& Gate) { return Gate.Key == Key; });
	if (!IsReady() || !GateHandles.IsValidIndex(Index))
	{
		return Reject(TEXT("未找到活动门"));
	}
	auto& Sim = GetBattle()->GetSimulation();
	auto& Gate = GateStates[Index];
	FString Reason;
	// 先解除阻水，再由物理门的统一入口发布路线和表现，通知监听者只能看到一致状态。
	// 若物理操作被拒绝，恢复这一门对应的坝格。开门永远不额外注水。
	const bool bDam = ActivePreset->WaterRegions.ContainsByPredicate([Key](const auto& R) { return R.DamGate == Key; });
	if (bDam && bClosed && !Gate.bClosed)
	{
		return Reject(Gate.Label.ToString() + TEXT("已决口，重开可恢复"));
	}
	auto SetDam = [&](bool bIntact)
	{
		const auto& Field = Sim.GetBattleField();
		for (const auto& R : ActivePreset->WaterRegions)
		{
			if (R.DamGate == Key)
			{
				Sim.GetEnvironmentSimulator().SetWaterDamRect(Field,
					Field.CellToWorldCenter(R.First), Field.CellToWorldCenter(R.Last), bIntact);
			}
		}
	};
	const bool bBreach = bDam && Gate.bClosed && !bClosed;
	if (bBreach) { SetDam(false); }
	if (!Sim.SetDeploymentObstacleEnabled(GateHandles[Index], bClosed, &Reason))
	{
		if (bBreach) { SetDam(true); }
		return Reject(Gate.Label.ToString() + Reason);
	}
	if (Gate.bClosed == bClosed)
	{
		LastMessage = Gate.Label.ToString() + (bClosed ? TEXT("已关闭") : TEXT("已开启"));
		return true;
	}
	Gate.bClosed = bClosed;
	++Revision;
	LastMessage = Gate.Label.ToString() + (bBreach ? TEXT("已决口，重开可恢复")
		: bClosed ? TEXT("已关，路线已重算") : TEXT("已开，路线已重算"));
	RefreshBarriers();
	// 门先改变，行军状态随之更新。两种通知共用同一队列，回调重新开门时仍按实际顺序送达。
	auto& Event = EnqueueNotification(ENotification::Gate);
	Event.Gate = Key;
	Event.bClosed = bClosed;
	ObserveMarches(false);
	return true;
}
