// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "GameFramework/Actor.h"
#include "Terrain/WSFTerrainLayers.h"
#include "Terrain/WSFTerrainView.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFDynamicBattleTerrainActor.generated.h"

class UDynamicMeshComponent;
class UMeshComponent;
class UWSFTerrainRenderComponent;
class UMaterialInterface;
class USceneComponent;
class UTexture2D;
class UWSFTerrainProfile;
class FWSFBattleSimulation;
struct FWSFBattleCell;
struct FWSFBattleEnvironmentState;
struct FWSFBattleField25D;
struct FWSFTerrainRenderCache;
class FCanvas;
class FSceneView;

/** 分块调度与上传观测。字节数是游戏线程提交的有效数据，排除驱动对齐、共享模板与索引初始化。 */
struct FWSFTerrainRenderStats
{
	bool bGPU = false;
	int32 Chunks = 0;
	int32 Outside = 0;
	int32 Deferred = 0;
	int32 Predicted = 0;
	uint64 TopologyChanges = 0;
	uint64 SeamChanges = 0;
	uint64 MorphChanges = 0;
	uint64 HeightBytes = 0;
	uint64 AttributeBytes = 0;
	uint64 ProxyRebuilds = 0;
	uint64 RayUpdates = 0;
};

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
	virtual void Tick(float DeltaTime) override;

	/** 立即重建网格拓扑、碰撞和顶点颜色。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Terrain")
	void ForceRebuildTerrain();

	/**
	 * 切换地面外观。材质可读取归一化 UV0 和线性 RGB 顶点色，留空恢复引擎顶点色材质。
	 * 颜色按地表编号覆盖底色，缺项沿用默认地貌。天气、光照与元素继续叠加在底色之上。
	 * 组件持有材质，颜色在下一次 Tick、强制重建或预览刷新时生效，不改写仿真调色板。
	 */
	void SetGroundAppearance(UMaterialInterface* Material, const TArray<FLinearColor>& PaletteColors);

	/** 按八个视觉权重通道为宿主材质绑定可选法线贴图。缺失通道保留材质原值。 */
	void SetGroundNormals(const TArray<TObjectPtr<UTexture2D>>& Normals);

	/** 接收一次外观快照。导入、撤销或修改设置后重送，普通笔刷只提交脏格。 */
	void SetTerrainLayers(const FWSFTerrainLayers& InLayers);

	/** 仅关卡编辑预览按主地表显示。手动覆盖和自动切换主地表均不改外观的底色来源。 */
	void SetLogicalSurfacePreview(bool bEnabled) { bLogicalSurfacePreview = bEnabled; }

	/** 采样已提交的可行走三角面，仅供表现贴地。无显示网格时回退逻辑高度，不参与仿真。 */
	float SampleDisplayGround(const FWSFBattleField25D& Field, FVector2f XY) const;
	const FWSFTerrainRenderStats& GetTerrainRenderStats() const { return TerrainStats; }
#if !UE_BUILD_SHIPPING
	/** 在当前视口绘制分块精度、可见性候选和更新计数。 */
	void DrawTerrainStats(FCanvas& Canvas, const FSceneView& View, float& Top) const;
#endif
	uint32 GetDisplayGroundRevision() const { return bHasBuiltTopology && !DisplayTiles.IsEmpty() ? DisplayGroundRevision : 0; }
#if WITH_DEV_AUTOMATION_TESTS
	/** 仅供离屏验收，累计指标以相邻采样差值计量。 */
	void InspectDisplayPoint(const FWSFBattleField25D& Field, FVector2f XY, float& Height, FVector4f& Color, FVector3f& Normal) const;
	UMeshComponent* GetDisplayChunk(int32 Index) const;
	FIntPoint GetDisplayChunkCounts(int32 Index) const;
	TConstArrayView<uint8> GetDisplayLODLevels() const { return ChunkLevels; }
	uint64 GetDisplayRebuildCount() const { return TerrainStats.TopologyChanges; }
	uint64 GetDisplayBudgetRejects() const { return DisplayBudgetRejects; }
	int32 GetDisplayOverTargetCount() const { return DisplayOverTargetCount; }
	int32 GetDisplayTriangleBudget() const;
	double GetDisplayBuildMs() const { return DisplayBuildMs; }
	double GetDisplaySubmitMs() const { return DisplaySubmitMs; }
#endif

	/** 战斗显示中，水下的正残差需要给冰面和浅水留出空间。地面和植被共用这份视觉限幅。 */
	float LimitWetDetail(const FWSFBattleField25D& Field, float GridX, float GridY, float OffsetCm) const;

	/**
	 * 在下一次 PreviewField 前同步权重笔刷改过的像素，矩形左闭右开，原点在左下。
	 * 仅用于不改变高程的笔画。按行复制并自行扩展双线性采样影响区，不持有场地数据。
	 * 已分块的显示网格可直接新增权重组。更改分辨率或通道布局时自动切换完整快照。
	 * 撤销及其他外观设置变化仍使用 SetTerrainLayers。
	 */
	void PreviewWeights(const FWSFTerrainLayers& InLayers, const FIntRect& DirtyPixels);

	/** 标记只改表面颜色的逻辑格，紧接 PreviewField。主地表预览和手动覆盖不提交高程或光追几何。 */
	void PreviewSurfaceColors(const FIntRect& Cells);

	/** 只缓存当前视口的位置和投影，不保留场地或调色板指针。 */
	void UpdatePreviewView(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FVector& Camera, const FWSFTerrainView& View = {});

	/** 预览与战斗共用的基础网格容量检查，包含外圈半格，供编辑器和开战预检使用。 */
	static bool CanPreviewGrid(int32 Width, int32 Height);
	static bool CanPreviewField(const FWSFBattleField25D& Field);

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
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FWSFTerrainProbe;
#endif
	struct FSurfaceSource;
	/** 网格基础尺寸、原点或格长变化时，连边界上的半格顶点也需要重建。 */
	bool MatchesTopology(const FWSFBattleField25D& Field) const;
	/** 更新格间细分档位，仅档位切换时才需要重建索引和顶点属性。 */
	bool UpdatePatchLevels(const FWSFBattleField25D& Field);
	void RebuildMeshTopology(const FWSFBattleField25D& Field);
	void BuildGridTopology(const FWSFBattleField25D& Field, bool bWater);
	void UpdateTerrainMeshes(const FWSFBattleSimulation& Simulation, bool bForceGeometry, bool bSameBattle = false);

	/** 表现分类只取决于地貌标签，调色板顺序和可燃性不参与判定。 */
	enum class EGroundStyle : uint8
	{
		Plain,
		Forest,
		Riverbed,
		Scorched
	};

	static EGroundStyle ResolveGroundStyle(const UWSFTerrainProfile* Profile);

	/** 预览与开战使用同一静态底色计算，战斗中的动态环境叠色单独处理。 */
	FLinearColor ComputeGroundBaseColor(const FWSFBattleField25D& Field, EGroundStyle Style,
		int32 CellX, int32 CellY, bool bHasWater, int32 OverrideSlot = INDEX_NONE) const;

	FLinearColor ComputeCellGroundColor(
		const FWSFBattleSimulation& Simulation,
		const FWSFBattleField25D& Field,
		const FWSFBattleEnvironmentState& Environment,
		EGroundStyle Style,
		bool bBlocked,
		int32 CellX,
		int32 CellY,
		float AnimTimeSeconds, const FLinearColor* LayerColor = nullptr) const;

	/** 每块覆盖至多 64 格，边缘采用较细一侧的共同采样序列。显示网格不参与碰撞。 */
	void ResetChunks();
	void RefreshChunkMaterial();
	bool UpdateBattleViewPosition();
	void UpdateChunks(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FWSFBattleSimulation* Simulation, const FIntRect* DirtyCells, bool bAll);
	void MarkChunkCells(int32 X, int32 Y, bool bGeometry, bool bShore = false);
	void MeasureChunk(const FWSFBattleField25D& Field, const FWSFBattleSimulation* Simulation, FIntRect Tile, int32 Index);
	TArray<uint8> SelectChunkLevels(const FWSFBattleField25D& Field, const FWSFBattleSimulation* Simulation,
		const FIntRect* Dirty, bool bAll);

	/** 仅对可能穿出干地的大幅负残差，预计算每个水网顶点邻域所需的下沉量。 */
	void PrepareDryWaterOffsets(const FWSFBattleField25D& Field);
	static constexpr float DryOffsetCm = -42.f;
	static constexpr float WetLiftCm = 6.f;
	static constexpr float SurfaceGapCm = 2.f;
	TArray<float> DryWaterOffsets;
	FIntPoint DryWaterSize = FIntPoint::ZeroValue;
	TBitArray<> WetDetailCells;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UWSFTerrainRenderComponent>> ChunkMeshes;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> ChunkMaterial;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> GroundNormals;

	/** 动态材质持有纹理。这里只定位自己创建的两张临时图，绝不写入宿主材质的默认贴图。 */
	TWeakObjectPtr<UTexture2D> WeightTextures[2];
	FIntRect PendingWeightCells = FIntRect(0, 0, 0, 0);
	FWSFTerrainLayers TerrainLayers;
	bool bLogicalSurfacePreview = false;
	TArray<uint8> ChunkLevels;
	FWSFTerrainRenderStats TerrainStats;
	/** 跨分块共享索引布局和纹理，离屏或无图形设备时贴地仍可按同一套布局采样。 */
	TSharedPtr<FWSFTerrainRenderCache> RenderCache;
#if WITH_DEV_AUTOMATION_TESTS
	uint64 DisplayBudgetRejects = 0;
	int32 DisplayOverTargetCount = 0;
	double DisplayBuildMs = 0.;
	double DisplaySubmitMs = 0.;
#endif
	/** 分块仅保留误差、边界和选档状态。贴地按需解码局部三角形。 */
	struct FDisplayTile
	{
		/** 仅在几何、地表分界和岸线变化时重算。每个档位存相对近景的最大高差估计（厘米）。 */
		float ErrorCm[5] = {};
		float Low = 0.f, High = 0.f;
		uint8 Coarsest = 4;
		bool bMeasure = true;
		bool bHeightDirty = true;
		bool bOutside = false;
		bool bPredicted = false;
		bool bDeferred = false;
		/** 本次选档对应的像素尺度。当前档与父档的过渡由屏幕尺寸和地形误差共同约束。 */
		float PixelsPerCm = 0.f;
		float MergeScale[5] = {};
		uint8 AllowedLevel = 4;
	};
	TArray<FDisplayTile> DisplayTiles;
	uint32 DisplayGroundRevision = 0;
	TBitArray<> ChangedChunks;
	FVector ChunkCamera = FVector::ZeroVector;
	FWSFTerrainView ChunkView;
	bool bChunkMaterialDirty = true;

private:
	/** 细分点按追加顺序紧随基础网格，地面和水面共享局部坐标与左下角索引。 */
	struct FPatchVertex
	{
		int32 Corner;
		FVector2f UV;
	};

	TArray<uint8> PatchLevels;
	TArray<FPatchVertex> PatchVertices;
	TArray<FLinearColor> GroundPaletteColors;
	/** 战局每格仅缓存一次环境配色，索引与逻辑格一致。碰撞网格无需材质属性。 */
	TArray<FVector4f> BattleCellColors;

	/** PatchLevels 记录未截断的请求档位，按面片数量决定细分上限。仅供战局碰撞和水面使用。 */
	TArray<int32> PatchLevelCounts;
	uint8 PatchLevelLimit = MAX_uint8;
	bool bGroundPreview = false;
	bool bGroundPaletteDirty = false;
	bool bSavedGroundSelectable = true;
	bool bSavedWaterSelectable = true;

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
