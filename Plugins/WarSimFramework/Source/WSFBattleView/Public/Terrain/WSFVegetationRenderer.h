// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Components/ActorComponent.h"
#include "Containers/Ticker.h"
#include "WSFVegetationRenderer.generated.h"

class UInstancedStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;
struct FWSFBattleField25D;
struct FWSFWaterState;
class FWSFEnvironmentSimulator;

/** 仅在宿主未提供模型时使用的轮廓。表现模块不读取场地、植被库或编辑器状态。 */
enum class EWSFPlantShape : uint8 { Grass, Bush, Tree };

/** 渲染器只保存随战局变化的关联信息，预览不需要这些记录。 */
struct FWSFPlantAnchor
{
	FIntPoint Cell = FIntPoint::ZeroValue;
	FWSFObstacleId Obstacle;
	float DetailCm = 0.f;
	float Scale = 1.f;
	/** 实例以零缩放隐藏时，矩阵无法保留原有朝向。再次启用时用原始偏航角还原。 */
	float YawDegrees = 0.f;
};

/** 每种类型每个分块一个提交单元。变换采用世界厘米坐标，模型原点为根部。 */
struct FWSFPlantBatch
{
	FName TypeId;
	FIntPoint Tile = FIntPoint::ZeroValue;
	EWSFPlantShape Shape = EWSFPlantShape::Grass;
	UStaticMesh* Mesh = nullptr;
	UMaterialInterface* Material = nullptr;
	float CullDistanceCm = 0.f;
	TArray<FTransform> Transforms;
	TArray<FWSFPlantAnchor> Anchors;
};

/**
 * 在地形 Actor 上按类型和分块管理实例。只绘制，不注册模型碰撞或导航数据。
 * 玩法障碍在战局装配时确定。显示分块、宿主模型和裁剪距离都不参与战局判定。
 */
UCLASS(Transient, NotBlueprintable)
class WSFBATTLEVIEW_API UWSFVegetationRenderer final : public UActorComponent
{
	GENERATED_BODY()

public:
	UWSFVegetationRenderer();

	/** 战斗植被按同一分块规则生成和更新。仅在干湿边界变化时重算附近的视觉残差。 */
	static constexpr int32 TileSize = 64;
	void MarkShoreCell(int32 X, int32 Y);
	void RefreshWetDetail() { bNeedsSync = true; }
	/** 显示网格发布后同步贴地。传入本帧变化的区间或脏格范围，可重叠、越界；只在调用期间借用。 */
	void AlignDisplayGround(const FWSFBattleField25D& Field, TConstArrayView<FIntRect> Regions);

	/** 仅对声明了植被水分通道的材质更新实例属性，不改分布、变换、裁剪和玩法障碍。 */
	void UpdateMoisture(const FWSFBattleField25D& Field, const FWSFEnvironmentSimulator* Env, bool bAdjacent);
	void UpdateMoisture(const FWSFBattleField25D& Field, const FWSFWaterState* City);

	/** 全量提交清理不再出现的块，局部提交仅覆盖明确传入的块，空批次移除对应块。 */
	void BeginUpdate(bool bFull, bool bBattle);
	void Submit(FWSFPlantBatch&& Batch);
	int32 FinishUpdate(bool bClippedTrees = false);
	/** 实际漏画了实体时才请求下次全量恢复。恰好用完预算也可以继续局部更新。 */
	bool HasClippedTrees() const { return bTreeLimitExceeded; }
	int32 GetInstanceCount() const { return InstanceCount; }
	int32 GetBlockCount() const { return Blocks.Num(); }
#if WITH_EDITOR
	/** 只复制当前批次的类型标识和分块坐标，不遍历各株实例。输出顺序由内部映射决定。 */
	void GetDisplayBlockKeys(TArray<TPair<FName, FIntPoint>>& OutKeys) const;
	/** 按键借用当前实例组件。重刷后原批次可能已撤下，键不存在或组件已失效时返回空。 */
	UInstancedStaticMeshComponent* GetDisplayBlock(FName TypeId, FIntPoint Tile) const;
#endif
	/** 统计本次更新范围外仍保留的树木，用于局部编辑时核算整图预算。参数是左闭右开的分块范围。 */
	int32 CountTreesOutside(const FIntRect& Tiles) const;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTick) override;

protected:
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FWSFTerrainSoilCacheTest;
#endif
	struct FBlock
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh;
		EWSFPlantShape Shape = EWSFPlantShape::Grass;
		TArray<FWSFPlantAnchor> Anchors;
		/** 一株仅保存一个线性格号，复用现有实例缓冲中的色阶作为对照。 */
		TArray<int32> RootCells;
		TArray<int32> RootBlocks;
		bool bMoisture = false;
		uint32 LastSubmitted = 0;
	};

	/** 组件注册在所属地形上，弱引用不会阻止销毁或世界卸载。 */
	TMap<TPair<FName, FIntPoint>, FBlock> Blocks;
	TSet<FIntPoint> ShoreTiles;
	bool bFullUpdate = true;
	bool bTreeLimitExceeded = false;
	uint32 UpdateIndex = 0;
	uint32 LastTerrainRevision = 0;
	uint64 LastGeometryRevision = 0;
	uint64 LastCoverRevision = 0;
	bool bNeedsSync = false;
	int32 InstanceCount = 0;
	TOptional<uint64> MoistureRevision;
	UPTRINT MoistureSource = 0;
	FIntPoint RootSize = FIntPoint::ZeroValue;
	FVector2f RootOrigin = FVector2f::ZeroVector;
	float RootSpacing = 0.f;
	/** 跨帧仅持有组件弱引用和当步量化的目标色，不借用仿真数组、实例缓冲或可能搬迁的映射。 */
	struct FMoistureBatch
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh;
		int32 Offset = 0;
		int32 Count = 0;
		int32 First = 0;
		int32 Last = INDEX_NONE;
	};
	TArray<FMoistureBatch> PendingMoisture;
	TArray<uint8> MoistureLevels;
	FTSTicker::FDelegateHandle MoistureTicker;
	int32 MoistureSlices = 0;
	bool bBattleUpdate = false;
	void CancelMoisture();
	bool PublishMoisture(float DeltaTime);
	void ApplyMoisture(const FWSFBattleField25D& Field, TConstArrayView<float> Soil, float Capacity,
		TConstArrayView<uint8> Changes, bool bIncremental);

	/** 占位模型按需构造，在本地所有分块间共享，随渲染器释放。 */
	UPROPERTY(Transient)
	TMap<uint8, TObjectPtr<UStaticMesh>> Builtins;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PreviewMaterial;

	UStaticMesh* Builtin(EWSFPlantShape Shape);
};
