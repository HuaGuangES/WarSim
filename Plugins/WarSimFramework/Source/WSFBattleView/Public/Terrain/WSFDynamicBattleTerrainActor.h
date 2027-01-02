// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "GameFramework/Actor.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "WSFDynamicBattleTerrainActor.generated.h"

class USceneComponent;
class UWSFWaterSurfaceComponent;
struct FWSFBattleTerrainChanges;

/**
 * 从连续高度场生成可形变的战场地面和水面。
 * 地面提供鼠标拾取碰撞。因预算降低精度时关闭粗碰撞，由控制器直接拾取高度场。
 * 水面首次出现漫灌或结冰时才构建，沿用同一份受限的面片档位。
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
	virtual void PostUnregisterAllComponents() override;
	virtual void Tick(float DeltaTime) override;

	/** 立即重建网格拓扑、碰撞和顶点颜色。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Terrain")
	void ForceRebuildTerrain();

	/** 分块、材质和贴地均使用与关卡相同的显示组件。战时网格和战局事件由本 Actor 管理。 */
	UWSFTerrainSurfaceComponent* GetTerrainSurfaceComponent() const { return Surface; }

	/**
	 * 切换地面外观。材质可读取归一化 UV0 和线性 RGB 顶点色，留空恢复引擎顶点色材质。
	 * 颜色按地表编号覆盖底色，缺项沿用默认地貌。天气、光照与元素继续叠加在底色之上。
	 * 组件持有材质，颜色在下一次 Tick、强制重建或预览刷新时生效，不改写仿真调色板。
	 */
	void SetGroundAppearance(UMaterialInterface* Material, const TArray<FLinearColor>& PaletteColors);

	/** 指定读取流向和深度的材质，启用独立水面分块。留空保留旧图的顶点色水网。 */
	void SetWaterAppearance(UMaterialInterface* Material);
	UWSFWaterSurfaceComponent* GetWaterSurfaceComponent() const { return WaterSurface; }

	/** 战局创建时接收按八个绘制通道解析的贴图与平铺边长，之后由显示组件保活。 */
	void SetGroundLayerMaterials(TArray<FWSFTerrainLayerMaterial> Materials)
	{
		Surface->SetGroundLayerMaterials(MoveTemp(Materials));
	}

	/** 按八个视觉权重通道为宿主材质绑定可选法线贴图。缺失通道保留材质原值。 */
	void SetGroundNormals(const TArray<TObjectPtr<UTexture2D>>& Normals) { Surface->SetGroundNormals(Normals); }

	/** 接收一次外观快照。导入、撤销或修改设置后重送，普通笔刷只提交脏格。 */
	void SetTerrainLayers(const FWSFTerrainLayers& InLayers) { Surface->SetTerrainLayers(InLayers); }

	/** 采样已提交的可行走三角面，仅供表现贴地。无显示网格时回退逻辑高度，不参与仿真。 */
	float SampleDisplayGround(const FWSFBattleField25D& Field, FVector2f XY) const
	{
		return Surface->SampleDisplayGround(Field, XY);
	}
	const FWSFTerrainRenderStats& GetTerrainRenderStats() const { return Surface->GetTerrainRenderStats(); }
#if !UE_BUILD_SHIPPING
	/** 在当前视口绘制分块精度、可见性候选和更新计数。 */
	void DrawTerrainStats(FCanvas& Canvas, const FSceneView& View, float& Top) const
	{
		Surface->DrawTerrainStats(Canvas, View, Top);
	}
#endif
	uint32 GetDisplayGroundRevision() const { return Surface->GetDisplayGroundRevision(); }
#if WITH_DEV_AUTOMATION_TESTS
	/** 仅供离屏验收，累计指标以相邻采样差值计量。 */
	void InspectDisplayPoint(const FWSFBattleField25D& Field, FVector2f XY, float& Height, FVector4f& Color, FVector3f& Normal) const
	{
		Surface->InspectDisplayPoint(Field, XY, Height, Color, Normal);
	}
	UMeshComponent* GetDisplayChunk(int32 Index) const { return Surface->GetDisplayChunk(Index); }
	FIntPoint GetDisplayChunkCounts(int32 Index) const { return Surface->GetDisplayChunkCounts(Index); }
	TConstArrayView<uint8> GetDisplayLODLevels() const { return Surface->GetDisplayLODLevels(); }
	uint64 GetDisplayRebuildCount() const { return Surface->GetDisplayRebuildCount(); }
	uint64 GetDisplayBudgetRejects() const { return Surface->GetDisplayBudgetRejects(); }
	int32 GetDisplayOverTargetCount() const { return Surface->GetDisplayOverTargetCount(); }
	int32 GetDisplayTriangleBudget() const { return Surface->GetDisplayTriangleBudget(); }
	double GetDisplayBuildMs() const { return Surface->GetDisplayBuildMs(); }
	double GetDisplaySubmitMs() const { return Surface->GetDisplaySubmitMs(); }
	/** 统计实际进入地床和环境着色的基础顶点，包含地图边缘的半格重复点。 */
	uint64 GetSyncedTerrainVertices() const { return SyncedTerrainVertices; }
	/** 统计细分点的实际处理次数，以及送往水网分组更新接口的缓冲组数。 */
	uint64 GetSyncedPatchVertices() const { return SyncedPatchVertices; }
	uint64 GetSubmittedWaterGroups() const { return SubmittedWaterGroups; }
#endif

	/** 战斗显示中，水下的正残差需要给冰面和浅水留出空间。地面和植被共用这份视觉限幅。 */
	float LimitWetDetail(const FWSFBattleField25D& Field, float GridX, float GridY, float OffsetCm) const
	{
		return Surface->LimitWetDetail(Field, GridX, GridY, OffsetCm);
	}

	/**
	 * 在下一次 PreviewField 前同步权重笔刷改过的像素，矩形左闭右开，原点在左下。
	 * 仅用于不改变高程的笔画。按行复制并自行扩展双线性采样影响区，不持有场地数据。
	 * 已分块的显示网格可直接新增权重组。更改分辨率或通道布局时自动切换完整快照。
	 * 撤销及其他外观设置变化仍使用 SetTerrainLayers。
	 */
	void PreviewWeights(const FWSFTerrainLayers& InLayers, const FIntRect& DirtyPixels)
	{
		Surface->PreviewWeights(InLayers, DirtyPixels);
	}

	/** 只缓存当前视口的位置和投影，不保留场地或调色板指针。 */
	void UpdatePreviewView(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FVector& Camera, const FWSFTerrainView& View = {})
	{
		Surface->UpdatePreviewView(Field, Palette, Camera, View);
		bPendingBattleView = !Surface->bGroundPreview;
	}

	/** 预览与战斗共用的基础网格容量检查，包含外圈半格，供编辑器和开战预检使用。 */
	static bool CanPreviewGrid(int32 Width, int32 Height) { return UWSFTerrainSurfaceComponent::CanPreviewGrid(Width, Height); }
	static bool CanPreviewField(const FWSFBattleField25D& Field) { return UWSFTerrainSurfaceComponent::CanPreviewField(Field); }

	/**
	 * 为独立预览实例同步静态地面，无需启动战局。预览关闭组件选择、水面和拾取碰撞。
	 * 预算不足时仅降低预览细分上限。连基础拓扑也无法容纳时隐藏地面。
	 * DirtyCells 使用左闭右开的场地格号。切换场地、修改地表配置或撤销时传空指针完整刷新。
	 * 本方法只借用参数至调用结束，后续若要恢复同一实例的实时表现，需在开战后强制重建。
	 */
	void PreviewField(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FIntRect* DirtyCells = nullptr);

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
	UPROPERTY(Transient)
	TObjectPtr<UWSFTerrainSurfaceComponent> Surface;

	UPROPERTY(Transient)
	TObjectPtr<UWSFWaterSurfaceComponent> WaterSurface;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> WaterMaterial;

	/** 更新格间细分档位，仅档位切换时才需要重建索引和顶点属性。 */
	bool UpdatePatchLevels(const FWSFBattleField25D& Field);
	void BuildGridTopology(const FWSFBattleField25D& Field, bool bWater);
	void UpdateMeshPatches(const FWSFBattleField25D& Field, bool bRebuildGround, bool bRebuildWater);
	void UpdateTerrainMeshes(const FWSFBattleSimulation& Simulation, bool bRebuild);

	/** 仅战局使用。每个分块保留上次提交的输入，允许宿主通过已取得的可写引用修改水深和元素。 */
	TSharedPtr<FWSFBattleTerrainChanges> Changes;
	bool bPendingBattleView = false;
#if WITH_DEV_AUTOMATION_TESTS
	uint64 SyncedTerrainVertices = 0;
	uint64 SyncedPatchVertices = 0;
	uint64 SubmittedWaterGroups = 0;
#endif

	/** 细分点按追加顺序紧随基础网格，地面和水面共享局部坐标与左下角索引。 */
	struct FPatchVertex
	{
		int32 Corner;
		FVector2f UV;
	};

	TArray<uint8> PatchLevels;
	TArray<FPatchVertex> PatchVertices;

	/** PatchLevels 记录未截断的请求档位，按面片数量决定细分上限。仅供战局碰撞和水面使用。 */
	TArray<int32> PatchLevelCounts;
	uint8 PatchLevelLimit = MAX_uint8;
	bool bSavedGroundSelectable = true;
	bool bSavedWaterSelectable = true;

	uint32 LastSyncedTerrainRevision = 0;
	float LastSyncedTimeOfDayNormalized = -1.0f;
	float LastSyncedWetness = -1.0f;
	float LastSyncedColdness = -1.0f;
	float ShadingRefreshAccumulator = 0.0f;
};
