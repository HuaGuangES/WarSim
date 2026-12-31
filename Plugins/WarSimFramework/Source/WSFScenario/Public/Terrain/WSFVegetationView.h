// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFObstacleField25D.h"

class AActor;
class UWSFBattleFieldAsset;
struct FWSFBattleField25D;
struct FWSFTerrainLayers;
struct FWSFVegetationBake;

namespace WSFVegetationView
{
	/**
	 * 使用场地的世界厘米坐标，在原点地面 Actor 上提交实例。
	 * 空范围指针表示更换或重载场地，非空时只重绘受影响的格块。
	 * 返回裁剪前的显示实例数，绝不能拿它作为玩法数量。
	 */
	WSFSCENARIO_API int32 Refresh(AActor& Ground, const UWSFBattleFieldAsset& Asset, const FIntRect* Dirty = nullptr,
		bool bBattle = false, bool bLogicOnly = false, const TMap<uint64, FWSFObstacleId>* Handles = nullptr);

	/** 单类型预览。切换选项时调用方须全量刷新，后续同类型落笔可只更新脏区。不会修改场地或战局分布。 */
	WSFSCENARIO_API int32 RefreshType(AActor& Ground, const UWSFBattleFieldAsset& Asset, FName OnlyType,
		const FIntRect* Dirty = nullptr, bool bLogicOnly = false);

	/** 从校验与部署共用的快照绘制本局植被。旧局释放和阶段回调不得改写本局的植被内容。 */
	int32 RefreshBattle(AActor& Ground, const FWSFBattleField25D& Field, const FWSFTerrainLayers& Detail,
		const FWSFVegetationBake& Bake, const TMap<uint64, FWSFObstacleId>& Handles);
}
