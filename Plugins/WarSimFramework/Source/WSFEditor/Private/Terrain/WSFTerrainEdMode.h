// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InputBehaviorSet.h"
#include "ScopedTransaction.h"
#include "Tools/LegacyEdModeInterfaces.h"
#include "Tools/UEdMode.h"
#include "Terrain/WSFTerrainBrush.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainStrokeChange.h"
#include "WSFTerrainEdMode.generated.h"

class AWSFDynamicBattleTerrainActor;
class AWSFTerrainActor;
class IToolsContextRenderAPI;
class ULevel;
class UWSFBattleFieldAsset;
class UWSFTerrainEdMode;
class UWSFTerrainProfile;
struct FWSFTerrainLayers;
struct FWSFBattleField25D;

namespace WSFTerrainEditor
{
	/** 仅控制编辑器当前工作页。配置页允许预览和相机导航，不向视口提供笔刷。 */
	enum class EPanelTab : uint8
	{
		Config,
		Sculpt,
		Paint,
		Vegetation
	};

	/** 通行代价只在绘制页作为局部热力图叠加，使用与战局相同的移动介质。 */
	enum class ESurfacePreview : uint8 { Appearance, Dominant, Cost };
	enum class ETravelMode : uint8 { Infantry, Cavalry, Aquatic, Siege };

	/** 由最近使用的磁盘目录或资产所在包目录生成保存建议。输出目录不带尾斜杠，不改全局目录记录。 */
	void SuggestTerrainAsset(const FString& Directory, const FString& BaseName, FString& OutFolder, FString& OutName);

	/** 在格心之间逐段求射线与双线性高度场的首个交点，完全独立于物理碰撞的烘焙时机。 */
	bool Trace(const FWSFBattleField25D& Field, const FRay& Ray, double& OutDepth);

	/** 从原点向正 X、正 Y 调整。每次提交只产生一笔撤销，失败或尺寸相同时不写入。 */
	bool ResizeField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size, bool bTransaction = true);

	/** 以原图像的每格像素密度裁剪或补零，格长变化不重采样。 */
	bool ResizeLayerImages(FWSFTerrainLayers& Layers, int32 OldWidth, int32 OldHeight, int32 Width, int32 Height, FString& Error);

	/** 实时预检附加图和植被总量，不建立副本。正式提交复用同一套尺寸换算。 */
	bool CheckResize(const UWSFBattleFieldAsset& Asset, const FFieldSize& Size, FString& Error, FString* Summary = nullptr);

	/** 传入当前尺寸时提供裁剪反馈。取消或关闭窗口时保持调用方的参数不变。 */
	bool ChooseFieldSize(FFieldSize& Size, bool bResize, UWSFBattleFieldAsset* Source = nullptr);

	/** 地表库、图像交换与当前地表图层信息。 */
	TSharedRef<SWidget> TerrainDataPanel(TWeakObjectPtr<UWSFTerrainEdMode> Mode);

	/** 植被库、当前类型与种子。共用的笔刷设置由工具面板生成。 */
	TSharedRef<SWidget> VegetationTools(TWeakObjectPtr<UWSFTerrainEdMode> Mode);

	/** 地表、植被的只读检查和图层锁。失效图层的修复入口不依赖可用的预览网格。 */
	TSharedRef<SWidget> BrushLayerTools(TWeakObjectPtr<UWSFTerrainEdMode> Mode, EPanelTab Tab);
	TSharedRef<SWidget> VegetationRepairTools(TWeakObjectPtr<UWSFTerrainEdMode> Mode);
}

/**
 * 关卡编辑模式持有唯一编辑目标。各笔刷共享同一套 ITF 输入捕获，
 * 按下时固定笔刷和目标高度，释放或失去捕获时结束该笔事务。
 * 仅借用当前关卡唯一地形 Actor 的渲染器。旧版外部引用需先复制到关卡。
 */
UCLASS(Transient)
class UWSFTerrainEdMode final : public UEdMode, public IInputBehaviorSource, public ILegacyEdModeViewportInterface
{
	GENERATED_BODY()

public:
	UWSFTerrainEdMode();
	static const FEditorModeID ModeId;
	virtual void Enter() override;
	virtual void Exit() override;
	virtual void PostUndo() override;
	virtual void ModeTick(float DeltaTime) override;
	virtual bool CanAutoSave() const override { return !Transaction; }
	virtual bool IsSelectionDisallowed(AActor* Actor, bool bSelect) const override;
	virtual bool IsEditingDisallowed(AActor* Actor) const override;
	virtual const UInputBehaviorSet* GetInputBehaviors() const override { return Behaviors; }
	/** 传统视口额外补接 Alt 笔画首键、半径与强度快捷键，保留正常的相机导航。 */
	virtual bool RequiresLegacyViewportInteractions() const override { return false; }
	virtual bool InputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event) override;

	/** 在创建、模板导入和迁移后立刻同步。调用方不能指定任意编辑资产。 */
	void RefreshLevelTerrain();
	AWSFTerrainActor* GetLevelTerrain() const;
	bool CanInitializeTerrain() const;
	bool CanMigrateTerrain() const;
	/** 标签与视口共用同一状态。切页只改变当前工具，不改场地、相机或笔刷参数。 */
	void SetPanelTab(WSFTerrainEditor::EPanelTab Tab);
	WSFTerrainEditor::EPanelTab GetPanelTab() const { return PanelTab; }
	/** 面板、笔刷和切换关卡后统一查找有效类型。找不到原标识时使用库内首个可用项。 */
	FName GetVegetationId() const;
	/** 仅返回当前关卡持有且可写的地形。损坏的植被层仍可通过面板修复。 */
	UWSFBattleFieldAsset* GetField() const;
	/** 仅在起笔、弹窗确认等写入边界重新检查唯一性和关卡锁，避免每个控件每帧都扫描关卡。 */
	bool CanCommitField(const UWSFBattleFieldAsset* Source);
	bool IsReady() const;
	void FocusField();
	void SaveLevel();
	/** 仅对外部共享配置提供单独保存。保存前再次检查其是否仍被当前关卡地形引用。 */
	void SaveDependency(UPackage* Package);
	TArray<UPackage*> DirtyDependencies() const;
	FText GetStatus() const;
	FText GetWarning() const;
	const TArray<TObjectPtr<UWSFTerrainProfile>>& GetProfiles() const { return Profiles; }
	const TArray<FLinearColor>& GetColors() const { return Colors; }
	/** 仅切换当前视口。主地表显示整个逻辑格，通行代价在外观上叠加鼠标附近的采样结果。 */
	void SetSurfacePreview(WSFTerrainEditor::ESurfacePreview Value);
	WSFTerrainEditor::ESurfacePreview GetSurfacePreview() const { return SurfacePreview; }
	void ShowLogicOnly(bool bShow)
	{
		SetSurfacePreview(bShow ? WSFTerrainEditor::ESurfacePreview::Dominant : WSFTerrainEditor::ESurfacePreview::Appearance);
	}
	bool ShowsLogicOnly() const { return SurfacePreview == WSFTerrainEditor::ESurfacePreview::Dominant; }
	WSFTerrainEditor::ETravelMode TravelMode = WSFTerrainEditor::ETravelMode::Infantry;
	void SetSurfacePaint(WSFTerrainBrush::ESurfacePaint Value);
	WSFTerrainBrush::FSettings Brush;

	/** 仅在当前编辑目标生效，不写入关卡，不改变运行时配置。 */
	int32 InspectLayer = 0;
	bool bSoloVegetation = false;
	bool bPickSurface = false;
	TSet<FName> LockedPlants;
	TSet<int32> LockedSurfaces;
	bool IsBrushLayerLocked() const;
	void DrawBrushOverlay(IToolsContextRenderAPI* API);
	/** 按当前工具显示格心、高程、地表、权重和植被筛选依据。吸管只切换选择，不产生笔画或撤销记录。 */
	FText GetHoverText() const;
	void SelectSurfaceAtCursor();
	void ClearBrushNotice() { if (IsReady()) { Status.Reset(); } }

protected:
	virtual void CreateToolkit() override;

private:
	void RegisterInput();
	void RenderBrush(IToolsContextRenderAPI* API);
	FInputRayHit HitTest(const FInputDeviceRay& Ray) const;
	bool MoveCursor(const FInputDeviceRay& Ray);
	void BeginStroke(const FInputDeviceRay& Ray);
	void DragStroke(const FInputDeviceRay& Ray);
	void StampToCursor();
	void EndStroke();

	void SetLevelTerrain(ULevel* Level, AWSFTerrainActor* Terrain);
	void RefreshVegetation(const FIntRect* Dirty = nullptr);
	FName SoloType() const;
	FName RenderedSolo;
	void DropPreview();
	void BeforeLevelRemoved(ULevel* Level, UWorld* World);
	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	void OnTerrainActorChanged(AActor* Actor);
	void BeforePlay(bool bSimulating);
	void AfterPlay(bool bSimulating);
	void OnPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnMCPFieldEdited(UWSFBattleFieldAsset* Asset);
	void RefreshDependencies();

	UPROPERTY(Transient)
	TObjectPtr<UWSFBattleFieldAsset> Target;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;

	TArray<FLinearColor> Colors;

	UPROPERTY(Transient)
	TObjectPtr<UInputBehaviorSet> Behaviors;

	TWeakObjectPtr<AWSFDynamicBattleTerrainActor> Preview;
	/** 借用网格时不拥有它。退出、切图或进入 PIE 时仅解除编辑状态。 */
	TWeakObjectPtr<AWSFTerrainActor> Placement;
	TWeakObjectPtr<ULevel> BoundLevel;
	TArray<TWeakObjectPtr<UPackage>> Dependencies;
	/** UE 的外部 Actor 查询会扫描已加载包，只有脏状态变化或重新绑定后才需重算。 */
	mutable TOptional<bool> CachedLevelDirty;
	TArray<TWeakObjectPtr<UPackage>> FailedSaves;
	/** 放置事务结束前仅令绑定失效，不在回调中修改 Actor 或重建网格。 */
	bool bBindingChanged = false;
	TWeakObjectPtr<UWSFBattleFieldAsset> FocusAfterRefresh;
	bool bLevelLocked = false;
	bool bTerrainHidden = false;
	bool bEditable = false;
	WSFTerrainEditor::EPanelTab PanelTab = WSFTerrainEditor::EPanelTab::Config;
	/** 离开雕刻页时保留法线雕刻、平整或平滑，返回时继续使用。 */
	WSFTerrainBrush::ETool LastSculptTool = WSFTerrainBrush::ETool::Sculpt;
	FString Status;
	bool bSuspended = false;
	/** 仅关卡编辑器管理本地 MCP。销毁期查询全局管理器可能重新创建该单例。 */
	bool bManagesMCP = false;
	/** EndPIE 早于 PlayWorld 释放，等编辑器恢复的第一帧再发布新会话。 */
	bool bResumeMCP = false;
	WSFTerrainEditor::ESurfacePreview SurfacePreview = WSFTerrainEditor::ESurfacePreview::Appearance;
	bool bNeedsRefresh = false;
	bool bOverField = false;
	bool bLower = false;
	bool bAltPressed = false;
	bool bShiftPressed = false;
	bool bChanged = false;
	bool bHasLastStamp = false;
	float FlattenHeight = 0;
	FVector2f Cursor = FVector2f::ZeroVector;
	FVector2f LastStamp = FVector2f::ZeroVector;
	WSFTerrainBrush::FSettings Stroke;
	TUniquePtr<FScopedTransaction> Transaction;
	TUniquePtr<WSFTerrainEditor::FStrokeChange> StrokeChange;
};
