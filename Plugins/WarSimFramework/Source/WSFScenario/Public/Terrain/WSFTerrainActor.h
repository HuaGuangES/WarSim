// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "GameFramework/Actor.h"
#include "WSFTerrainActor.generated.h"

class AWSFDynamicBattleTerrainActor;
class UWSFBattleFieldAsset;

/**
 * 保存在关卡中的地形实例。场地资产拥有高度场和图层，关卡仅保存资产引用。
 * 静态地面按需生成，开战时让出显示权，结束后从原资产恢复，战时形变不会写回资产。
 */
UCLASS(BlueprintType, meta=(DisplayName="WSF 地形"), HideCategories=(Transform, Physics, Collision, Replication))
class WSFSCENARIO_API AWSFTerrainActor final : public AActor
{
	GENERATED_BODY()

public:
	AWSFTerrainActor();

	/** 逻辑坐标、网格和地表均由此场地提供。修改它会影响所有引用同一资产的关卡。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Terrain", meta=(DisplayName="战术场地"))
	TObjectPtr<UWSFBattleFieldAsset> FieldAsset;

	void SetFieldAsset(UWSFBattleFieldAsset* Asset);
	void RefreshTerrain();
	AWSFDynamicBattleTerrainActor* GetTerrainRenderer() const;

	/** 战局的动态地形由场景统一创建，保留摆放实例及其资产引用。 */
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
