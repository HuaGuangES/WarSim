// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Terrain/WSFTerrainRenderData.h"

class FPrimitiveSceneProxy;
class UWSFTerrainRenderComponent;

namespace WSFTerrainRendering
{
	/** 跨线程只传不可变布局和纹理资源句柄。光追有独立快照，常规光栅没有逐块顶点副本。 */
	using FSnapshot = TSharedPtr<const FWSFTerrainRenderPacket, ESPMode::ThreadSafe>;
	FPrimitiveSceneProxy* Create(UWSFTerrainRenderComponent& Component, FSnapshot Snapshot);
	void Submit(FPrimitiveSceneProxy* Proxy, FSnapshot Snapshot);
}
