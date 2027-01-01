// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFObstacleField25D.h"
#include "GameFramework/Actor.h"
#include "WSFBattleOrders.h"
#include "WSFSpatialTypes.h"
#include "WSFScenarioPlacement.generated.h"

class FWSFBattleSimulation;
class UInstancedStaticMeshComponent;
class UBoxComponent;
class UStaticMesh;

/**
 * @file WSFScenarioPlacement.h
 * @brief 由编辑器摆放的开局描述。入口按编号收集，Actor 自身不推进时间或单位运动。
 */

/** 军团起点。位置表示阵型中心，绕 Z 轴的旋转给出初始朝向。 */
UCLASS(BlueprintType)
class WSFSCENARIO_API AWSFSquadSpawner : public AActor
{
	GENERATED_BODY()

public:
	AWSFSquadSpawner();

	/** 在同一场景内唯一，编号最小的军团是默认操作对象。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment", meta = (ClampMin = "1"))
	int32 SquadNumber = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment")
	bool bRightSide = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment")
	FName TroopRow;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment", meta = (ClampMin = "1"))
	int32 Count = 1;

	/** 负一沿用兵种表。同一行的多个起点须采用相同的槽距。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment")
	float SlotSpacing = -1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment")
	EWSFFormationType Formation = EWSFFormationType::CloseLine;

	/** 初始行军目标的标识，留空则原地部署。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment")
	FName InitialTarget;
};

/** 同一目标可以分配给多个军团，标识与 Actor 名称及地图路径无关。 */
UCLASS(BlueprintType)
class WSFSCENARIO_API AWSFMarchTarget : public AActor
{
	GENERATED_BODY()

public:
	AWSFMarchTarget();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Deployment")
	FName Key;
};

/** 墙体上的活动开口，偏移与全宽均沿墙体局部 Y 轴测量。 */
USTRUCT(BlueprintType)
struct WSFSCENARIO_API FWSFScenarioGate
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Gate")
	FName Key;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Gate")
	FText Label;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Gate")
	float Offset = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Gate")
	float Width = 300;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Gate")
	bool bClosed = false;
};

/** 视图与交互使用的实时门状态，仿真中的障碍句柄由场景独占。 */
USTRUCT(BlueprintType)
struct WSFSCENARIO_API FWSFScenarioGateState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Gate")
	FName Key;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Gate")
	FText Label;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Gate")
	FVector2D Center = FVector2D::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Gate")
	FVector2D Axis = FVector2D(0, 1);

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Gate")
	float Width = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|Gate")
	bool bClosed = false;
};

/** 沿自身 Y 轴布置墙段和门。高度使用绝对区间，跨坡墙体需覆盖两端地表。 */
UCLASS(BlueprintType)
class WSFSCENARIO_API AWSFScenarioBarrier : public AActor
{
	GENERATED_BODY()

public:
	AWSFScenarioBarrier();
	virtual void OnConstruction(const FTransform& Transform) override;

	/** 多段墙按此编号排序，避免加载顺序改变障碍句柄。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Barrier")
	int32 BarrierNumber = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Barrier", meta = (ClampMin = "1"))
	float HalfLength = 500;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Barrier", meta = (ClampMin = "1"))
	float HalfThickness = 50;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Barrier")
	float BottomZ = -100;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Barrier")
	float TopZ = 900;

	/** 与空间层共用位掩码。移动、弹丸、视野可任意组合，旧墙体沿用三个通道。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Barrier", meta = (Bitmask))
	int32 CollisionLayerMask = WSFDefaultFullObstacleLayers;

	/** 按实际顶高缩放网格。默认保留既有场景的原始美术高度。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Barrier")
	bool bFitHeight = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Barrier")
	TObjectPtr<UStaticMesh> FenceMesh;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Barrier")
	TArray<FWSFScenarioGate> Gates;

	/** 刷新显示时直接读取仿真墙段，两扇门之间没有单独的模型位置表。 */
	void ShowSections(const FWSFBattleSimulation& Battle, TConstArrayView<FWSFObstacleId> Sections);
	/** 城建没有战局句柄，直接使用同一装配计划在地基整平后的场地上显示各段。 */
	void ShowSections(const FWSFBattleField25D& Field, TConstArrayView<FWSFObstacleShape25D> Sections);
	void ClearSections();

private:
	UPROPERTY(VisibleAnywhere, Category = "WSF|Barrier")
	TObjectPtr<UBoxComponent> BoundsPreview;

	UPROPERTY(VisibleAnywhere, Category = "WSF|Barrier")
	TObjectPtr<UInstancedStaticMeshComponent> Fences;
};
