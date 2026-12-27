// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "GameFramework/Actor.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFDynamicBattleTerrainActor.generated.h"

class UDynamicMeshComponent;
class USceneComponent;
class UWSFTerrainProfile;
class FWSFBattleSimulation;
struct FWSFBattleCell;
struct FWSFBattleEnvironmentState;
struct FWSFBattleField25D;

/**
 * 从连续高度场生成可形变的战场地面和水面。
 * 地面提供鼠标拾取碰撞，水面独立响应漫灌、退水和冰封。
 * 按环境节奏刷新顶点颜色，表现元素变化与夜间照明。
 */
UCLASS(BlueprintType)
class WSFBATTLEVIEW_API AWSFDynamicBattleTerrainActor : public AActor
{
	GENERATED_BODY()

public:
	AWSFDynamicBattleTerrainActor();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;

	/** 立即重建网格拓扑、碰撞和顶点颜色。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Terrain")
	void ForceRebuildTerrain();

	UDynamicMeshComponent* GetGroundMeshComponent() const { return GroundMeshComponent; }
	UDynamicMeshComponent* GetWaterMeshComponent() const { return WaterMeshComponent; }

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TObjectPtr<USceneComponent> SceneRoot;

	/** 地表复杂碰撞供鼠标可见性射线拾取。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TObjectPtr<UDynamicMeshComponent> GroundMeshComponent;

	/** 水面与冰层单独更新，不参与地面拾取。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TObjectPtr<UDynamicMeshComponent> WaterMeshComponent;

	/** 可覆盖地表配置，留空时沿用仿真调色板。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Terrain")
	TArray<TObjectPtr<UWSFTerrainProfile>> OptionalTerrainPalette;

	/** 环境顶点着色的刷新间隔，单位为秒。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Terrain", meta = (ClampMin = "0.03"))
	float EnvironmentShadingRefreshInterval = 0.14f;

private:
	/** 更新格间细分档位，仅档位切换时才需要重建索引和顶点属性。 */
	bool UpdatePatchLevels(const FWSFBattleField25D& Field);
	void RebuildMeshTopology(const FWSFBattleField25D& Field);
	void UpdateTerrainMeshes(const FWSFBattleSimulation& Simulation, bool bForceGeometry);

	/** 表现分类只取决于地貌标签，调色板顺序和可燃性不参与判定。 */
	enum class EGroundStyle : uint8
	{
		Plain,
		Forest,
		Riverbed,
		Scorched
	};

	static EGroundStyle ResolveGroundStyle(const UWSFTerrainProfile* Profile);

	FLinearColor ComputeCellGroundColor(
		const FWSFBattleSimulation& Simulation,
		const FWSFBattleField25D& Field,
		const FWSFBattleEnvironmentState& Environment,
		EGroundStyle Style,
		bool bBlocked,
		int32 CellX,
		int32 CellY,
		float AnimTimeSeconds) const;

private:
	/** 细分点按追加顺序紧随基础网格，地面和水面共享局部坐标与左下角索引。 */
	struct FPatchVertex
	{
		int32 Corner;
		FVector2f UV;
	};

	TArray<uint8> PatchLevels;
	TArray<FPatchVertex> PatchVertices;

	int32 CachedGridWidth = 0;
	int32 CachedGridHeight = 0;
	uint32 LastSyncedTerrainRevision = 0;
	float LastSyncedTimeOfDayNormalized = -1.0f;
	float LastSyncedWetness = -1.0f;
	float LastSyncedColdness = -1.0f;
	float ShadingRefreshAccumulator = 0.0f;
	float VisualPulseTimeSeconds = 0.0f;
	bool bHasBuiltTopology = false;

	/** 拓扑包含半格边界，原点或格长变化时须同步更新顶点位置。 */
	FVector2f CachedOrigin = FVector2f::ZeroVector;
	float CachedCellSize = 0.0f;
};
