// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "WSFCampaignPawn.h"
#include "WSFDemoCampaignGameMode.generated.h"

/** 独立战略演示入口。关卡可单独选择此模式，现有单局战场演示不受影响。 */
UCLASS()
class WARSIM_API AWSFDemoCampaignGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AWSFDemoCampaignGameMode();
	virtual void StartPlay() override;
};

/** 宿主负责构建演示剧本、管理存档槽、切换战术表现并回写战报。 */
UCLASS()
class WARSIM_API AWSFDemoCampaignPawn : public AWSFCampaignPawn
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void SetupPlayerInputComponent(UInputComponent* Input) override;

	static FWSFCampaignState MakeScenario();
	bool IsInBattle() const { return ActiveSerial != 0; }
	const FString& GetNotice() const { return Notice; }

private:
	void OpenBattle(int64 Serial);
	void FinishBattle(const FWSFBattleResult& Result);
	void ClearPresentation();
	void SaveSlot();
	void LoadSlot();
	void AdvanceOrder();
	void HoldOrder();
	void ToggleSpeed();

	UPROPERTY(Transient)
	TArray<TObjectPtr<AActor>> Presentation;

	int64 ActiveSerial = 0;
	FString Notice;
};

/** 轻量演示说明和资源读数，不注册全局快捷键。 */
UCLASS()
class WARSIM_API AWSFDemoCampaignHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
};
