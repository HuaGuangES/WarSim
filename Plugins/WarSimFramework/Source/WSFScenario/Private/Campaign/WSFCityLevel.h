// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AActor;
class AWSFScenarioBarrier;
class ULevel;
class ULevelStreamingDynamic;
class UWSFBattleFieldAsset;
class UWSFBattleScenarioAsset;
class UWorld;
struct FWSFScenarioPlan;

/**
 * 单次城建或遭遇持有的关卡表现。原关卡只读，动态实例先隐藏装配，接管地面后才显示。
 * 由对应会话在结束时显式释放，仅保存弱引用，战略数据及存档均不依赖运行中的 Actor。
 */
struct FWSFCityLevel
{
	bool Load(UWorld& Host, const TSoftObjectPtr<UWorld>& Map, FString& Error);
	ULevel* GetLevel() const;
	bool Show(ULevel* Entry, const FWSFScenarioPlan& Plan, const UWSFBattleFieldAsset* Field);
	void Release();
	/** 城市子地图由战略会话接管，不能再有自动启动的战局或第二个玩家入口。 */
	static bool ValidateSource(ULevel& Source, FString& Error);

	/** 只覆盖场地输入。没有附加规则时沿用普通遭遇的缺省表现策略。 */
	static UWSFBattleScenarioAsset* MakePreset(FWSFScenarioPlan& Plan, UWSFBattleScenarioAsset* Rules,
		UWSFBattleFieldAsset& Field);

private:
	bool ShowInstance();
	struct FPreviousGround
	{
		TWeakObjectPtr<AActor> Actor;
		bool bHidden;
		bool bCollision;
	};
	TArray<FPreviousGround> SuppressedGround;
	TWeakObjectPtr<ULevel> Level;
	TWeakObjectPtr<ULevelStreamingDynamic> Instance;
	TArray<TWeakObjectPtr<AWSFScenarioBarrier>> Walls;
};
