// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Hydrology/WSFWaterCycle.h"
#include "WSFWaterBoundaryActor.generated.h"

class UArrowComponent;
class UBoxComponent;

/** 关卡只保存边界的空间与供排规则。运行时由场景按编号采样一次，不为河口开 Tick。 */
UCLASS(meta=(DisplayName="WSF 水文边界"), HideCategories=(Collision, Replication, Physics))
class WSFSCENARIO_API AWSFWaterBoundaryActor final : public AActor
{
	GENERATED_BODY()
public:
	AWSFWaterBoundaryActor();
	virtual void OnConstruction(const FTransform& Transform) override;

	/** 在本地图内唯一。显式编号决定水源的顺序，避免依赖流送、复制或大纲的枚举次序。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="边界编号", ClampMin="1"))
	int32 BoundaryId = 1;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="参与装配"))
	bool bEnabled = true;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="出水口（关闭为入水口）"))
	bool bOutlet = false;

	/** 箭头表示河道方向，横断面与箭头垂直，按最接近的 X 或 Y 轴对齐。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="横断面宽度", Units="cm", ClampMin="1"))
	float WidthCm = 200.f;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="流量上限（立方米每秒）", ClampMin="0"))
	float FlowM3PerSecond = 1.f;

	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="限制水位"))
	bool bLimitLevel = true;

	/** 入口不补过该高程，出口不排到该高程以下。采用世界高度，不随河床起伏改变。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="控制水位", Units="cm", EditCondition="bLimitLevel"))
	float WaterLevelCm = 0.f;

	/** 把横断面覆盖的格心编译到闭区间。跨图、无格心和非有限数一律在开局前报告。 */
	bool Resolve(const FWSFBattleField25D& Field, FWSFWaterBoundary& Out, FString& Error) const;

private:
	UPROPERTY(VisibleAnywhere, Category="WSF|Water", meta=(DisplayName="断面范围"))
	TObjectPtr<UBoxComponent> Section;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UArrowComponent> Direction;
#endif
};
