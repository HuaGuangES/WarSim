// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"

namespace WSFBattleGroundPicking
{
	/** 高度场采样允许边缘外插，战场拾取则只接受实际网格覆盖的有限坐标。 */
	inline bool IsInsideField(const FWSFBattleField25D& Field, const FVector& Point)
	{
		if (!Field.IsValidGrid() || Point.ContainsNaN())
		{
			return false;
		}

		const FVector2f Position(Point.X, Point.Y);
		return Position.X >= Field.Origin2D.X && Position.Y >= Field.Origin2D.Y
			&& Position.X < Field.Origin2D.X + Field.GridWidth * Field.CellSize
			&& Position.Y < Field.Origin2D.Y + Field.GridHeight * Field.CellSize;
	}

	/** 可见性通道也可能被场景装饰遮挡，不能把其他组件的命中位置当作战场地面。 */
	inline bool IsGroundHit(const FWSFBattleField25D& Field, const FHitResult& Hit)
	{
		const UPrimitiveComponent* Component = Hit.GetComponent();
		const auto* Terrain = Component ? Cast<AWSFDynamicBattleTerrainActor>(Component->GetOwner()) : nullptr;
		return Hit.bBlockingHit && Terrain && Component == Terrain->GetGroundMeshComponent()
			&& Component->IsQueryCollisionEnabled() && IsInsideField(Field, Hit.ImpactPoint);
	}
}
