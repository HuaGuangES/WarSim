// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AWSFTerrainActor;
class ULevel;
class UWSFBattleFieldAsset;

namespace WSFTerrainEditor
{
	struct FFieldSize;

	/** 面板、放置和本地命令只在编辑器当前关卡工作。空关卡返回空指针且无错误，多地形拒绝猜测。 */
	ULevel* CurrentTerrainLevel();
	AWSFTerrainActor* FindLevelTerrain(ULevel* Level, FString& Error);
	bool CanEditLevelTerrain(const AWSFTerrainActor* Actor, FString& Error);

	/** 空关卡创建 Actor，已有空 Actor 则填充。两者都不保存磁盘，也不覆盖已有地形。 */
	AWSFTerrainActor* CreateLevelTerrain(const FFieldSize& Size, FString& Error);
	AWSFTerrainActor* ImportLevelTerrain(UWSFBattleFieldAsset& Source, FString& Error);
	/** 旧关卡只有显式迁移才会解除外部引用，整个操作可撤销。 */
	bool MigrateLevelTerrain(AWSFTerrainActor& Actor, FString& Error);

	/** 与 UE 当前关卡保存范围一致，包含改动和删除后尚未提交的外部 Actor。 */
	bool IsTerrainLevelDirty(const ULevel& Level);

	/** 保存当前关卡及其外部 Actor。非交互调用禁止弹出首次保存窗口或选择其他地图。 */
	bool SaveTerrainLevel(FString& Error, bool bInteractive = true);
}
