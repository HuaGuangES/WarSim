// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Battle/WSFBattleScenario.h"
#include "UI/WSFSkillHistory.h"
#include "WSFBattleSandboxMode.generated.h"

/** 编组对照只操作场景副本。战中允许切换观察对象，重新部署必须显式触发。 */
enum class EWSFRosterAction : uint8
{
	Hero, Template, Add, Remove, Slot, Equip, Target, Troop, Fewer, More, Retry, Restore, Step, Record
};

/**
 * 供任意战术剧本使用的实战沙盒。沿用正式场景的战局、玩家控制器、镜头与重开流程，
 * 只将界面替换为已有的战术调试面板。军令和技能的权限仍由当前战局决定。
 */
UCLASS(Blueprintable)
class AWSFBattleSandboxMode : public AWSFBattleScenarioMode
{
	GENERATED_BODY()

public:
	AWSFBattleSandboxMode();
	virtual void StartPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	const FWSFSkillHistory& GetHistory() const { return History; }
	FText DescribeHistory() const;

	/** HUD 与视口自动化共用入口。界面只读取当前选择，不缓存跨局的运行时指针。 */
	bool Compare(EWSFRosterAction Action);
	FText Describe() const;
	FWSFHeroId SelectedHero() const;
	bool HasRoster() const;

private:
	UPROPERTY(Transient)
	TObjectPtr<AWSFBattleScenario> Scene;

	UPROPERTY(Transient)
	TObjectPtr<UWSFBattleScenarioAsset> InitialPreset;

	FWSFScenarioOptions InitialOptions;
	int32 HeroIndex = INDEX_NONE;
	int32 TargetIndex = INDEX_NONE;
	int32 Slot = 0;
	FString Feedback;
	FWSFSkillHistory History;

	UFUNCTION()
	void ResetHistory() { History.Reset(); }
	void SelectFirst();
};
