// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WSFWaterFixture.generated.h"

class AWSFTerrainActor;
class UStaticMesh;
class UStaticMeshComponent;

UENUM(BlueprintType, meta=(ScriptName="WSFWaterFixtureKind"))
enum class EWSFWaterFixture : uint8
{
	Gate UMETA(DisplayName="升降闸门"),
	Dam UMETA(DisplayName="决口坝段"),
	Well UMETA(DisplayName="水井"),
	Spring UMETA(DisplayName="泉眼"),
	Crop UMETA(DisplayName="作物")
};

/**
 * 同关卡水文设施的可编辑外观。逻辑格边与用水地块始终由地形水循环配置定义。
 * 外观只读已发布水情，移动模型不能无意挪动堤线，显示插值也不写回井流量或闸门开度。
 */
UCLASS(meta=(DisplayName="WSF 水文设施外观"))
class WSFSCENARIO_API AWSFWaterFixture final : public AActor
{
	GENERATED_BODY()

public:
	AWSFWaterFixture();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="WSF|Water", meta=(DisplayName="主体"))
	TObjectPtr<UStaticMeshComponent> Body;

	/** 闸板或井泉水面。沿局部 Z 从编辑器指定的最低点升起。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="WSF|Water", meta=(DisplayName="活动部件"))
	TObjectPtr<UStaticMeshComponent> Lift;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="WSF|Water", meta=(DisplayName="吊索"))
	TObjectPtr<UStaticMeshComponent> Cable;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="设施类型"))
	EWSFWaterFixture Kind = EWSFWaterFixture::Gate;

	/** 闸、坝使用设施正整数 ID，井、泉使用含水区序号，作物使用用水地块序号（均从零起）。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="设施 ID 或分区序号", ClampMin="0"))
	int32 Binding = 0;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="破损网格", EditCondition="Kind == EWSFWaterFixture::Dam"))
	TObjectPtr<UStaticMesh> BreachedMesh;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="最大升程", Units="cm", ClampMin="0"))
	float TravelCm = 240.f;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="初始垂索长度", Units="cm", ClampMin="1", EditCondition="Kind == EWSFWaterFixture::Gate"))
	float CableCm = 290.f;

	/** 井水按地下水绝对高程映射，泉水按泉口实际水深映射。两端允许按模型可见深度标定。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="水位显示范围（厘米）"))
	FVector2D LevelRange = FVector2D(0., 100.);

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	TWeakObjectPtr<AWSFTerrainActor> Terrain;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> IntactMesh;
	FVector BasePosition = FVector::ZeroVector;
	FVector BaseScale = FVector::OneVector;
	float LastAmount = -1.f;
};
