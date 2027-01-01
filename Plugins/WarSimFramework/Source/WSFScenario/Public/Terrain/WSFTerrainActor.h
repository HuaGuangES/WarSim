// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "GameFramework/Actor.h"
#include "WSFTerrainActor.generated.h"

class AWSFDynamicBattleTerrainActor;
class ULevel;
class UWSFBattleFieldAsset;

/**
 * 一张地图的地形由同关卡唯一的摆放实例持有，高度场、图层和植被分布随关卡保存。
 * 静态地面按需生成，开战时让出显示权，结束后从关卡恢复，战时形变不会写回地图。
 */
UCLASS(BlueprintType, meta=(DisplayName="WSF 地形"), HideCategories=(Transform, Physics, Collision, Replication))
class WSFSCENARIO_API AWSFTerrainActor final : public AActor
{
	GENERATED_BODY()

public:
	AWSFTerrainActor();

	/** 保留旧属性名以读取旧地图的外部引用。编辑器通过模板导入或迁移创建内嵌数据，详情面板不能换绑。 */
	UPROPERTY(BlueprintReadOnly, Category="WSF|Terrain", meta=(DisplayName="关卡地形数据"))
	TObjectPtr<UWSFBattleFieldAsset> FieldAsset;

	/** 在指定关卡查找正式地形。多个实例时返回空并置歧义标志，临时拖放预览和城建地面不参与。 */
	static AWSFTerrainActor* FindInLevel(ULevel* Level, bool& bAmbiguous);
	/** 复制模板及它拥有的子对象，保留外部共享库、材质等引用。失败返回空且保持原地形。 */
	UWSFBattleFieldAsset* AdoptFieldTemplate(const UWSFBattleFieldAsset& Source);
	bool OwnsField() const;

	/** 供运行时临时城建地面绑定本局数据；编辑器的关卡地形应使用 AdoptFieldTemplate。 */
	void SetFieldAsset(UWSFBattleFieldAsset* Asset);
	void RefreshTerrain();
	AWSFDynamicBattleTerrainActor* GetTerrainRenderer() const;

	/** 战局的动态地形由场景统一创建，保留摆放实例及其地图数据。 */
	void SetBattleActive(bool bActive);
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Destroyed() override;
	virtual FBox GetComponentsBoundingBox(bool bNonColliding = false, bool bIncludeFromChildActors = false) const override;

#if WITH_EDITOR
	/** 编辑模式借用已摆放的网格，笔画直接更新脏区。其他场地暂时隐藏，退出模式时恢复。 */
	void SetEditorPreviewState(bool bEditing, bool bSuppressed);
	virtual void PostRegisterAllComponents() override;
	virtual void PostUnregisterAllComponents() override;
	virtual void PostEditMove(bool bFinished) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	virtual void PostEditUndo() override;
	virtual bool IsLockLocation() const override { return true; }
	virtual bool EditorCanAttachTo(const AActor* InParent, FText& OutReason) const override;
#endif

private:
	void AlignToField();
	/** 仅驱动运行时静态地面的距离细分。战局接管后动态地面自行跟随相机。 */
	void UpdateGameView(AWSFDynamicBattleTerrainActor& Ground);
	AWSFDynamicBattleTerrainActor* EnsureRenderer(UWorld& World);
	void ReleaseTerrain();

	/** 渲染器随世界生成，不进入关卡、复制或撤销数据，不把动态网格序列化进地图包。 */
	TWeakObjectPtr<AWSFDynamicBattleTerrainActor> Renderer;
	bool bBattleActive = false;

#if WITH_EDITOR
	bool TickEditor(float DeltaTime);
	void OnSourceChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnSourceTransacted(UObject* Object, const FTransactionObjectEvent& Event);
	bool UsesSource(UObject* Object) const;

	FTSTicker::FDelegateHandle EditorTick;
	bool bRefreshPending = false;
	bool bBeingEdited = false;
	bool bSuppressedByMode = false;
#endif
};
