// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FWSFBattleField25D;

/** 正式部署和同城来路试排共用的武将定位规则。计算过程不创建战局或修改单位。 */
namespace WSFHeroDeployment
{
	/** 按本方阵心平均位置、来路朝向和武将出场顺序向前展开。 */
	WSFBATTLE_API FVector2f FormationPoint(FVector2f Mean, FVector2f Inward, FVector2f Lateral, int32 Ordinal);

	/** 为武将圆盘和边界留出净空。 */
	WSFBATTLE_API FVector2f ClampPoint(const FWSFBattleField25D& Field, FVector2f Point, float Radius);

	/** 与其他单位重叠时，在周围八格内按距离择近，同距保留先访问的行、列。无解返回原位。 */
	WSFBATTLE_API FVector2f NearestFree(const FWSFBattleField25D& Field, FVector2f Origin,
		TFunctionRef<bool(FVector2f)> IsFree);
}
