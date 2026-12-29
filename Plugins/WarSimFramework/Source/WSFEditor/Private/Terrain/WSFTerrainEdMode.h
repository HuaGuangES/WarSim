// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InputBehaviorSet.h"
#include "ScopedTransaction.h"
#include "Tools/UEdMode.h"
#include "Terrain/WSFTerrainBrush.h"
#include "WSFTerrainEdMode.generated.h"

class AWSFDynamicBattleTerrainActor;
class IToolsContextRenderAPI;
class UWSFBattleFieldAsset;
class UWSFTerrainEdMode;
class UWSFTerrainProfile;
struct FWSFTerrainLayers;
struct FWSFBattleField25D;

namespace WSFTerrainEditor
{
	/** 在格心之间逐段求射线与双线性高度场的首个交点，完全独立于物理碰撞的烘焙时机。 */
	bool Trace(const FWSFBattleField25D& Field, const FRay& Ray, double& OutDepth);

	/** 对话框只修改这一份临时数据。创建资产前先检查预览预算，避免为无效输入分配格子。 */
	struct FFieldSize
	{
		int32 Width = 64;
		int32 Height = 32;
		float CellSize = 100.f;

		bool Validate(FString& Error) const;
	};

	/** 仅供新建空资产使用。以世界原点为中心，初始地表作为场地的子对象一起存储。 */
	bool InitializeFlatField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size = {});

	/** 从原点向正 X、正 Y 调整。每次提交只产生一笔撤销，失败或尺寸相同时不写入。 */
	bool ResizeField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size, bool bTransaction = true);

	/** 以原图像的每格像素密度裁剪或补零，格长变化不重采样。 */
	bool ResizeLayerImages(FWSFTerrainLayers& Layers, int32 OldWidth, int32 OldHeight, int32 Width, int32 Height, FString& Error);

	/** 传入当前尺寸时提供裁剪反馈。取消或关闭窗口时保持调用方的参数不变。 */
	bool ChooseFieldSize(FFieldSize& Size, bool bResize);

	/** 地表库、图像交换、渲染参数和可选的本地工具入口。 */
	TSharedRef<SWidget> TerrainDataPanel(TWeakObjectPtr<UWSFTerrainEdMode> Mode);
}

/**
 * 关卡编辑模式持有唯一编辑目标。四个工具共享同一套 ITF 输入捕获，
 * 按下时固定笔刷和目标高度，释放或失去捕获时结束该笔事务。
 * 预览仅存在于当前编辑世界，关卡文件、PIE 和正式场景均不持有预览实例。
 */
UCLASS(Transient)
class UWSFTerrainEdMode final : public UEdMode, public IInputBehaviorSource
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

	void SetField(UWSFBattleFieldAsset* Asset);
	UWSFBattleFieldAsset* GetField() const { return Target; }
	bool IsReady() const;
	void FocusField();
	void SaveField();
	FText GetStatus() const;
	const TArray<TObjectPtr<UWSFTerrainProfile>>& GetProfiles() const { return Profiles; }
	const TArray<FLinearColor>& GetColors() const { return Colors; }
	/** 仅切换当前视口。导入的高频细节或满权重图不应遮蔽逻辑涂绘结果。 */
	void ShowLogicOnly(bool bShow) { bLogicOnly = bShow; bNeedsRefresh = true; }
	bool ShowsLogicOnly() const { return bLogicOnly; }
	WSFTerrainBrush::FSettings Brush;

protected:
	virtual void CreateToolkit() override;

private:
	void RegisterInput();
	void RenderBrush(IToolsContextRenderAPI* API);
	FInputRayHit HitTest(const FInputDeviceRay& Ray) const;
	bool MoveCursor(const FInputDeviceRay& Ray);
	void BeginStroke(const FInputDeviceRay& Ray);
	void DragStroke(const FInputDeviceRay& Ray);
	void EndStroke();

	void Refresh();
	void DropPreview();
	void BeforePlay(bool bSimulating);
	void AfterPlay(bool bSimulating);
	void OnPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);

	UPROPERTY(Transient)
	TObjectPtr<UWSFBattleFieldAsset> Target;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;

	TArray<FLinearColor> Colors;

	UPROPERTY(Transient)
	TObjectPtr<UInputBehaviorSet> Behaviors;

	TWeakObjectPtr<AWSFDynamicBattleTerrainActor> Preview;
	FString Status;
	bool bSuspended = false;
	bool bLogicOnly = false;
	bool bNeedsRefresh = false;
	bool bOverField = false;
	bool bLower = false;
	bool bChanged = false;
	bool bHasLastStamp = false;
	float FlattenHeight = 0;
	FVector2f Cursor = FVector2f::ZeroVector;
	FVector2f LastStamp = FVector2f::ZeroVector;
	WSFTerrainBrush::FSettings Stroke;
	TUniquePtr<FScopedTransaction> Transaction;
};
