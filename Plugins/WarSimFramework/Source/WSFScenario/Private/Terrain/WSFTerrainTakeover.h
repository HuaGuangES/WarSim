// Copyright WarSim Team. All Rights Reserved.

#pragma once

class UWorld;

namespace WSFTerrainTakeover
{
	/** 入口先更新本局的接管状态，再统一检查同一世界的所有入口，防止旧局清理时误恢复新局的关卡地面。 */
	void Refresh(UWorld* World);
}
