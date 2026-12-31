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
	bool ChooseFieldSize(FFieldSize& Size, bool bResize, bool* bPlaceInLevel = nullptr, UWSFBattleFieldAsset* Source = nullptr);

	/** 地表库、图像交换、渲染参数和可选的本地工具入口。 */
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
 * 已放置时借用关卡实例的临时渲染器，独立编辑资产时由模式创建并回收预览。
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
	virtual void ActorSelectionChangeNotify() override;
	virtual void ModeTick(float DeltaTime) override;
	virtual bool CanAutoSave() const override { return !Transaction; }
	virtual bool IsSelectionDisallowed(AActor* Actor, bool bSelect) const override;
	virtual bool IsEditingDisallowed(AActor* Actor) const override;
	virtual const UInputBehaviorSet* GetInputBehaviors() const override { return Behaviors; }
	/** 传统视口额外补接 Alt 笔画首键、半径与强度快捷键，保留正常的相机导航。 */
	virtual bool RequiresLegacyViewportInteractions() const override { return false; }
	virtual bool InputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event) override;

	void SetField(UWSFBattleFieldAsset* Asset);
	/** 标签与视口共用同一状态。切页只改变当前工具，不改场地、相机或笔刷参数。 */
	void SetPanelTab(WSFTerrainEditor::EPanelTab Tab);
	WSFTerrainEditor::EPanelTab GetPanelTab() const { return PanelTab; }
	/** 面板、笔刷和外部切换目标后统一查找有效类型。找不到原标识时使用库内首个可用项。 */
	FName GetVegetationId() const;
	UWSFBattleFieldAsset* GetField() const { return Target; }
	bool IsReady() const;
	void FocusField();
	void SaveField();
	/** 场地、关卡和外置配置各自保存。单独指定包时再次检查该包仍属于当前场地的配置。 */
	void SaveDependency(UPackage* Package);
	TArray<UPackage*> DirtyDependencies() const;
	FText GetStatus() const;
	FText GetWarning() const;
	/** 锁定只抑制外部请求切图，不阻止同图编辑，也不改变本地服务的读写权限。 */
	bool bLockMCPField = false;
	const FString& GetMCPNotice() const { return MCPNotice; }
	bool CanReturnFromMCP() const { return PreviousMCPField.IsValid() && !Transaction; }
	void ReturnFromMCP();
	const TArray<TObjectPtr<UWSFTerrainProfile>>& GetProfiles() const { return Profiles; }
	const TArray<FLinearColor>& GetColors() const { return Colors; }
	/** 仅切换当前视口。导入的高频细节或满权重图不应遮蔽逻辑涂绘结果。 */
	void ShowLogicOnly(bool bShow) { bLogicOnly = bShow; bNeedsRefresh = true; }
	bool ShowsLogicOnly() const { return bLogicOnly; }
	WSFTerrainBrush::FSettings Brush;

	/** 仅在当前编辑目标生效，不写入场地包，不改变运行时配置。 */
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

	void Refresh();
	void RefreshVegetation(const FIntRect* Dirty = nullptr);
	FName SoloType() const;
	FName RenderedSolo;
	void DropPreview();
	AWSFTerrainActor* SelectedTerrain() const;
	void OnTerrainActorChanged(AActor* Actor);
	void BeforePlay(bool bSimulating);
	void AfterPlay(bool bSimulating);
	void OnPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	void FollowMCPField(UWSFBattleFieldAsset* Asset);
	void RefreshDependencies();
	void SaveTargetPackage(UPackage* Package);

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
	TArray<TWeakObjectPtr<AWSFTerrainActor>> SuppressedTerrains;
	TArray<TWeakObjectPtr<UPackage>> Dependencies;
	TArray<TWeakObjectPtr<UPackage>> FailedSaves;
	TWeakObjectPtr<UWSFBattleFieldAsset> PreviousMCPField;
	FString MCPNotice;
	bool bSelectionChanged = false;
	WSFTerrainEditor::EPanelTab PanelTab = WSFTerrainEditor::EPanelTab::Config;
	/** 离开雕刻页时保留法线雕刻、平整或平滑，返回时继续使用。 */
	WSFTerrainBrush::ETool LastSculptTool = WSFTerrainBrush::ETool::Sculpt;
	FString Status;
	bool bSuspended = false;
	bool bLogicOnly = false;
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
