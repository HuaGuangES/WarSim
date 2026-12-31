// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "GameFramework/Actor.h"
#include "Terrain/WSFTerrainLayers.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFDynamicBattleTerrainActor.generated.h"

class UDynamicMeshComponent;
class UMaterialInterface;
class USceneComponent;
class UTexture2D;
class UWSFTerrainProfile;
class FWSFBattleSimulation;
struct FWSFBattleCell;
struct FWSFBattleEnvironmentState;
struct FWSFBattleField25D;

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

	/** 接收一次外观快照。导入、撤销或修改设置后重送，普通笔刷只提交脏格。 */
	void SetTerrainLayers(const FWSFTerrainLayers& InLayers);

	/** 战斗显示中，水下的正残差需要给冰面和浅水留出空间。地面和植被共用这份视觉限幅。 */
	float LimitWetDetail(const FWSFBattleField25D& Field, float GridX, float GridY, float OffsetCm) const;

	/**
	 * 在下一次 PreviewField 前同步权重笔刷改过的像素，矩形左闭右开，原点在左下。
	 * 仅用于不改变高程的笔画。按行复制并自行扩展双线性采样影响区，不持有场地数据。
	 * 已分块的显示网格可直接新增权重组。更改分辨率或通道布局时自动切换完整快照。
	 * 撤销及其他外观设置变化仍使用 SetTerrainLayers。
	 */
	void PreviewWeights(const FWSFTerrainLayers& InLayers, const FIntRect& DirtyPixels);

	/** 编辑模式显式转发当前视口位置。仅在距离档位变化时改建对应区块，不保留场地或调色板指针。 */
	void UpdatePreviewView(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FVector& Camera);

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
	/** 网格基础尺寸、原点或格长变化时，连边界上的半格顶点也需要重建。 */
	bool MatchesTopology(const FWSFBattleField25D& Field) const;
	/** 更新格间细分档位，仅档位切换时才需要重建索引和顶点属性。 */
	bool UpdatePatchLevels(const FWSFBattleField25D& Field, const FIntRect* DirtyCells = nullptr);
	void RebuildMeshTopology(const FWSFBattleField25D& Field);
	void BuildGridTopology(const FWSFBattleField25D& Field, bool bWater);
	void RefreshGroundBuffers();
	bool UpdatePreviewVertices(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FIntRect& Cells, TArray<int32>* OutVertices);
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
	bool UsesChunks() const;
	void ResetChunks();
	void RefreshChunkMaterial();
	void UpdateBattleViewPosition();
	void UpdateChunks(const FWSFBattleField25D& Field, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette,
		const FWSFBattleSimulation* Simulation, const FIntRect* DirtyCells, bool bAll);
	void MarkChunkCells(int32 X, int32 Y);

	/** 仅对可能穿出干地的大幅负残差，预计算每个水网顶点邻域所需的下沉量。 */
	void PrepareDryWaterOffsets(const FWSFBattleField25D& Field);
	static constexpr float DryOffsetCm = -42.f;
	static constexpr float WetLiftCm = 6.f;
	static constexpr float SurfaceGapCm = 2.f;
	TArray<float> DryWaterOffsets;
	FIntPoint DryWaterSize = FIntPoint::ZeroValue;
	TBitArray<> WetDetailCells;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UDynamicMeshComponent>> ChunkMeshes;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> ChunkMaterial;

	/** 动态材质持有纹理。这里只定位自己创建的两张临时图，绝不写入宿主材质的默认贴图。 */
	TWeakObjectPtr<UTexture2D> WeightTextures[2];
	FIntRect PendingWeightCells = FIntRect(0, 0, 0, 0);
	FWSFTerrainLayers TerrainLayers;
	TArray<uint8> ChunkScales;
	TBitArray<> ChangedChunks;
	FVector ChunkCamera = FVector::ZeroVector;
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

	/** PatchLevels 记录未截断的请求档位，按面片数量决定细分上限。预览增量更新，战局形变后重新核算。 */
	TArray<int32> PatchLevelCounts;
	uint8 PatchLevelLimit = MAX_uint8;
	bool bGroundPreview = false;
	bool bHasPreviewBuffers = false;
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
