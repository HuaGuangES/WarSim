// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Components/ActorComponent.h"
#include "Terrain/WSFTerrainLayers.h"
#include "Terrain/WSFTerrainView.h"
#include "WSFTerrainSurfaceComponent.generated.h"

class UDynamicMeshComponent;
class UMeshComponent;
class UWSFTerrainRenderComponent;
class UMaterialInterface;
class UTexture2D;
class UWSFTerrainProfile;
class FWSFBattleSimulation;
class FWSFEnvironmentSimulator;
struct FWSFWaterState;
struct FWSFWaterCycleConfig;
struct FWSFBattleCell;
struct FWSFBattleEnvironmentState;
struct FWSFBattleField25D;
struct FWSFTerrainRenderCache;
class FCanvas;
class FSceneView;
struct FWSFTerrainSoilInbox;

/**
 * 空场景湿色工作项。后台仅从即将发布的环境读取数值，使用私有的上步色阶和冻结的底色。
 * 所有者在发布水文后、回到游戏线程时调用 Accept。撤销则直接丢弃，绝不修改现有显示。
 */
struct WSFBATTLEVIEW_API FWSFTerrainSoilWork final : TSharedFromThis<FWSFTerrainSoilWork, ESPMode::ThreadSafe>
{
	void Prepare(const FWSFEnvironmentSimulator& Next);
	void Accept();
	/** 仅统计独占的色阶副本、脏矩形和上传暂存。共享底色计在地形组件名下。 */
	uint64 GetBufferBytes() const;

private:
	friend class UWSFTerrainSurfaceComponent;
	TWeakPtr<FWSFTerrainSoilInbox, ESPMode::ThreadSafe> Inbox;
	TSharedPtr<const TArray<FVector3f>, ESPMode::ThreadSafe> Dry;
	FIntPoint Size = FIntPoint::ZeroValue;
	uint64 PreviousRevision = 0;
	uint64 Revision = 0;
	TArray<uint8> Tint;
	TArray<FIntRect> Changed;
	/** 连片变化共用一个矩形，分散变化沿用地形块索引，以便逐块核对范围后直接移交。 */
	struct FUpload
	{
		FIntRect Rect = FIntRect(0, 0, 0, 0);
		TArray<FColor> Colors;
	};
	TArray<FUpload> Uploads;
	int32 ScannedCells = 0;
	bool bPrepared = false;
};

/** 一个绘制通道的表现快照。只保留纹理与平铺边长，渲染时无需再读取地表库或编辑器对象。 */
USTRUCT()
struct WSFBATTLEVIEW_API FWSFTerrainLayerMaterial
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UTexture2D> BaseColorMap;

	UPROPERTY()
	TObjectPtr<UTexture2D> NormalMap;

	/** 线性 R/G/B 通道依次保存环境光遮蔽、粗糙度与金属度。 */
	UPROPERTY()
	TObjectPtr<UTexture2D> ORMMap;

	/** 厘米。零表示没有绑定外观，保留宿主材质原有的平铺参数。 */
	UPROPERTY()
	float TileSizeCm = 0.f;

	bool operator==(const FWSFTerrainLayerMaterial&) const = default;
};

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
 * 静态关卡、城建和战斗共用的地形显示。只管理派生资源，不保存场地，不订阅战局或自行 Tick。
 * 宿主提供镜头、外观快照与脏区。分块挂在宿主根上，组件撤下时一并释放，避免接管后叠画。
 */
UCLASS(Transient, NotBlueprintable)
class WSFBATTLEVIEW_API UWSFTerrainSurfaceComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	UWSFTerrainSurfaceComponent();

	/** 静态地面切换视距时继续使用同一组配置，动态地面由战局宿主提供当帧调色板。 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UWSFTerrainProfile>> OptionalTerrainPalette;

	/**
	 * 切换地面外观。材质可读取归一化 UV0 和线性 RGB 顶点色，留空恢复引擎顶点色材质。
	 * 颜色按地表编号覆盖底色，缺项沿用默认地貌。天气、光照与元素继续叠加在底色之上。
	 * 组件持有材质，颜色在宿主下一次 Tick、强制重建或预览刷新时生效，不改写仿真调色板。
	 */
	void SetGroundAppearance(UMaterialInterface* Material, const TArray<FLinearColor>& PaletteColors);

	/** 整体替换八个视觉通道的材质快照，清空的通道恢复宿主材质默认值。 */
	void SetGroundLayerMaterials(TArray<FWSFTerrainLayerMaterial> Materials);

	/** 兼容只绑定法线的宿主。覆盖所有通道的法线，保留已有颜色贴图、ORM 与平铺边长。 */
	void SetGroundNormals(const TArray<TObjectPtr<UTexture2D>>& Normals);

	/** 接收一次外观快照。导入、撤销或修改设置后重送，普通笔刷只提交脏格。 */
	void SetTerrainLayers(const FWSFTerrainLayers& InLayers);

	/** 取一份独立工作项，交给同一地图的下一次预计算。未初始化的场地返回空。 */
	TSharedPtr<FWSFTerrainSoilWork, ESPMode::ThreadSafe> BeginSoilPreparation();
	/** 正时长按世界游戏时间平滑，传零立即显示并清历史。只有同源连续单步才能传 bAdjacent。 */
	void UpdateSoilMoisture(const FWSFBattleField25D& Field, const FWSFEnvironmentSimulator* Env,
		float BlendSeconds = 0.f, bool bAdjacent = false);
	/** 城建的存档快照立即生效，不与上一座城的湿色混合。 */
	void UpdateSoilMoisture(const FWSFBattleField25D& Field, const FWSFWaterState& State);

	/** 采样已提交的可行走三角面，仅供表现贴地。无显示网格时回退逻辑高度，不参与仿真。 */
	float SampleDisplayGround(const FWSFBattleField25D& Field, FVector2f XY) const;
	const FWSFTerrainRenderStats& GetTerrainRenderStats() const { return TerrainStats; }
#if !UE_BUILD_SHIPPING
	/** 在当前视口绘制分块精度、可见性候选和更新计数。 */
	void DrawTerrainStats(FCanvas& Canvas, const FSceneView& View, float& Top) const;
#endif
	uint32 GetDisplayGroundRevision() const { return bHasBuiltTopology && !DisplayTiles.IsEmpty() ? DisplayGroundRevision : 0; }
#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
	/** 借用当前分块的网格组件。分块未创建或索引越界时返回空，重建后需重新查询。 */
	UMeshComponent* GetDisplayChunk(int32 Index) const;
	/** 当前档位含接缝的分块计数。X 为块内实际引用的唯一顶点数，Y 为三角形数。无布局时两者均为零。 */
	FIntPoint GetDisplayChunkCounts(int32 Index) const;
	/** 按分块索引借用当前细节档位，地形更新后需重新获取视图。 */
	TConstArrayView<uint8> GetDisplayLODLevels() const { return ChunkLevels; }
#endif
#if WITH_DEV_AUTOMATION_TESTS
	/** 仅供离屏验收，累计指标以相邻采样差值计量。 */
	void InspectDisplayPoint(const FWSFBattleField25D& Field, FVector2f XY, float& Height, FVector4f& Color, FVector3f& Normal) const;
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

	/** 只缓存当前视口的位置和投影，不保留场地或调色板指针。 */
	void UpdatePreviewView(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FVector& Camera, const FWSFTerrainView& View = {});

	/** 预览与战斗共用的基础网格容量检查，包含外圈半格，供编辑器和开战预检使用。 */
	static bool CanPreviewGrid(int32 Width, int32 Height);
	static bool CanPreviewField(const FWSFBattleField25D& Field);

	/**
	 * 为关卡或城建宿主同步静态地面，只创建分块，不需要战局、水面或拾取碰撞。
	 * 预算不足时仅降低预览细分上限。连基础拓扑也无法容纳时隐藏地面。
	 * DirtyCells 使用左闭右开的场地格号。切换场地、修改地表配置或撤销时传空指针完整刷新。
	 * 场地只借用到调用结束。战斗实例切换模式须通过战时宿主，以同步拾取和水面状态。
	 */
	void PreviewField(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FIntRect* DirtyCells = nullptr);

protected:
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	// 战时宿主在同一轮地床更新中写入格心颜色和岸线脏区，避免复制全场快照。
	friend class AWSFDynamicBattleTerrainActor;
	friend class UWSFWaterSurfaceComponent;

	/** 与表层积水和旧图高度保护分别存储。每格只保留量化后的视觉强度，不引用环境对象。 */
	TArray<uint8> SoilTint;
	/** 仅静态湿地的格心缓存未量化 RGB。各上传行独占对应的有效字节，光追在并行写入结束后只读。 */
	TSharedPtr<TArray<FVector3f>, ESPMode::ThreadSafe> DryCellRGB;
	/** 首次整图写完后释放有效字节。此后底色冻结，可以共享给后台，重新涂绘时换一份存储。 */
	TArray<uint8> DryCellValid;
	/** 只有当前呈现代次能接收准备结果。换源或重建地表时丢弃收件对象，使未完成的旧任务自动失效。 */
	TSharedPtr<FWSFTerrainSoilInbox, ESPMode::ThreadSafe> SoilInbox;
	TOptional<uint64> SoilRevision;
	/** 每个宿主各自持有雪水当量，换材质时从这里恢复，避免把场地状态写进共享资产。 */
	float SnowMm = 0.f;
	bool bSupportsSnow = false;
	void ApplySnow(double WaterEquivalentMm);
	/** 调用者保证连续性，另以来源标识防止在不同模拟器间复用同一修订号。不借用环境图层。 */
	UPTRINT SoilSourceId = 0;
	int32 LastSoilScanned = 0;
	void DiscardDryColors();
	bool SyncBattleSoil(const FWSFBattleField25D& Field, const FWSFEnvironmentSimulator& Env);
	bool SyncSoil(const FWSFBattleField25D& Field, const FWSFWaterCycleConfig* Config,
		TConstArrayView<float> Soil, TConstArrayView<float> Retained, TConstArrayView<uint8> Muddy = {},
		const FWSFEnvironmentSimulator* Adjacent = nullptr, FWSFTerrainSoilWork* Prepared = nullptr);

	/** 静态地形不创建碰撞网格。只有动态宿主提供用于读取障碍抬升的网格。 */
	UPROPERTY(Transient)
	TObjectPtr<UDynamicMeshComponent> BattleGround;
	bool bWaterVisible = false;

	/** 显式持有基础材质。权重纹理或法线变更时，据此重建材质实例。 */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> GroundMaterial;

#if WITH_DEV_AUTOMATION_TESTS
	friend struct FWSFTerrainProbe;
	friend class FWSFTerrainSoilCacheTest;
#endif
	struct FSurfaceSource;
	/** 网格基础尺寸、原点或格长变化时，连边界上的半格顶点也需要重建。 */
	bool MatchesTopology(const FWSFBattleField25D& Field) const;

	/** 表现分类只取决于地貌标签，调色板顺序和可燃性不参与判定。 */
	enum class EGroundStyle : uint8
	{
		Plain,
		Forest,
		Riverbed,
		Scorched
	};
	/** 配置对象允许原址更改标签，按实际地貌分类校验缓存，不依赖调色板指针。 */
	TArray<EGroundStyle> DryCellStyles;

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
		const FWSFBattleSimulation* Simulation, const FIntRect* DirtyCells, bool bAll, float SoilBlendSeconds = -1.f,
		FWSFTerrainSoilWork* PreparedSoil = nullptr);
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
	TArray<FWSFTerrainLayerMaterial> GroundLayerMaterials;

	/** 动态材质持有纹理。这里只定位自己创建的两张临时图，绝不写入宿主材质的默认贴图。 */
	TWeakObjectPtr<UTexture2D> WeightTextures[2];
	FIntRect PendingWeightCells = FIntRect(0, 0, 0, 0);
	FWSFTerrainLayers TerrainLayers;
	/** 限定权重变化引起的颜色更新范围，不提交高程和光追几何。 */
	void PreviewSurfaceColors(const FIntRect& Cells);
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

	TArray<FLinearColor> GroundPaletteColors;
	/** 战局每格仅缓存一次环境配色，索引与逻辑格一致。碰撞网格无需材质属性。 */
	TArray<FVector4f> BattleCellColors;

	bool bGroundPreview = false;
	bool bGroundPaletteDirty = false;

	int32 CachedGridWidth = 0;
	int32 CachedGridHeight = 0;
	float VisualPulseTimeSeconds = 0.0f;
	bool bHasBuiltTopology = false;

	/** 拓扑包含半格边界，原点或格长变化时须同步更新顶点位置。 */
	FVector2f CachedOrigin = FVector2f::ZeroVector;
	float CachedCellSize = 0.0f;
};
