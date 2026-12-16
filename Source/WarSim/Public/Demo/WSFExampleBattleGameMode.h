// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "WSFExampleBattleGameMode.generated.h"

class AWSFBattleCrowdRendererActor;
class UInstancedStaticMeshComponent;
class UAnimSequence;
class UAnimMontage;
class ACharacter;
class FWSFBattleSimulation;

/**
 * 宿主舞台只读取本局状态。火焰和烟雾分别合并为一批，主将移动循环让位于技能蒙太奇。
 * 所有对象随场景释放，不在插件内登记宿主专用的表现规则。
 */
UCLASS()
class WARSIM_API AWSFExampleBattleStage : public AActor
{
	GENERATED_BODY()

public:
	AWSFExampleBattleStage();
	virtual void Tick(float DeltaSeconds) override;

	/** 绑定美术资源，并按参战顺序登记本局的两个主将。 */
	bool Initialize();
	void RegisterLeader(ACharacter* Character, int32 UnitIndex);

private:
	/** 按环境更新频率取样。只有格子集合变化时才重新提交实例。 */
	void SyncElements(const FWSFBattleSimulation& Simulation);
	void SyncLeaders(const FWSFBattleSimulation& Simulation);

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> Flames;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> Smoke;

	UPROPERTY()
	TObjectPtr<UAnimSequence> March;

	UPROPERTY()
	TObjectPtr<UAnimSequence> Charge;

	struct FLeader
	{
		TWeakObjectPtr<ACharacter> Character;
		int32 UnitIndex = INDEX_NONE;
		TWeakObjectPtr<UAnimMontage> Movement;
	};
	TArray<FLeader> Leaders;
	TArray<int32> FireCells;
	TArray<int32> SmokeCells;
	TArray<int32> PendingFire;
	TArray<int32> PendingSmoke;
	float NextSample = 0.0f;
};

/**
 * 通过关卡 URL 显式选择的实战演示。仅宿主知道范例资产的位置，
 * 插件关卡不反向引用宿主，也不改变原有沙盒的默认模式。
 */
UCLASS()
class WARSIM_API AWSFExampleBattleGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AWSFExampleBattleGameMode();
	virtual void StartPlay() override;

	/** 从两张数据表构建双方编制，表现资源全部就绪后才隐藏陈列军阵。 */
	static AWSFBattleCrowdRendererActor* StartExample(UWorld& World);

	/** 战前施放军师技，交战后以距离己方主将最近的在场敌军为目标。 */
	static bool CastExampleSkill(UWorld& World, int32 Slot);

	/** 提示只保存到下一次操作或超时，不写入战局快照。 */
	const FString& GetNotice() const { return Notice; }
	float GetNoticeUntil() const { return NoticeUntil; }

private:
	void StartOrPause();
	void Charge();
	void Brace();
	void Sweep();
	void Ignite();
	void Wind();
	void Rain();
	void RequestSkill(int32 Slot);
	void AutoCast();
	FTimerHandle AutoCastHandle;
	int32 AutoSlot = 1;

	FString Notice;
	float NoticeUntil = 0.0f;
};

/** 使用运行时的在场人数与战局阶段显示提示，不维护第二份战局状态。 */
UCLASS()
class WARSIM_API AWSFExampleBattleHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
};
