// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "GameFramework/Actor.h"
#include "WSFTerrainActor.generated.h"

class ULevel;
class UWSFWaterSurfaceComponent;
class FWSFEnvironmentSimulator;
struct FWSFBattleField25D;
struct FWSFWaterState;
struct FWSFWaterBoundary;
struct FWSFWaterWeather;
struct FWSFMapWaterSession;
class UWSFBattleFieldAsset;
class UWSFTerrainSurfaceComponent;
class UWSFVegetationRenderer;

/**
 * 一张地图的地形由同关卡唯一的摆放实例持有，高度场、图层和植被分布随关卡保存。
 * 静态地面和植被由本实例的临时组件显示。动态战局接管时释放这些组件，
 * 结束后从关卡数据重建，战时形变不会写回地图。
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
	/** 同一水文运行时。城建只显示战略时钟交付的快照，战时由战局接管，空场景由地形实例推进。 */
	bool ShowCityWater(const FWSFWaterState& State, FString& Error);
	/** 旧的可写访问允许调用者长期持有地址。本会话从此改回同步求解，只读查询使用 ReadMapEnvironment。 */
	FWSFEnvironmentSimulator* GetMapEnvironment() const;
	const FWSFEnvironmentSimulator* ReadMapEnvironment() const;
	bool CaptureMapWater(FWSFWaterState& Out) const;

	/** 按设施编号设置当前地图的水闸开度（0 到 1）。预演中须传入借用水文的控制者，正常运行时留空。 */
	UFUNCTION(BlueprintCallable, Category="WSF|Water", meta=(DisplayName="设置地图水闸开度", AdvancedDisplay="ControlOwner"))
	bool SetMapGateOpening(int32 Id, float Opening, UObject* ControlOwner = nullptr);

	/** 决开本次水情中的一段坝，水量在下一水文步释放。开战或由战略时钟管理的地形不接受该指令。 */
	UFUNCTION(BlueprintCallable, Category="WSF|Water", meta=(DisplayName="决开地图水坝", AdvancedDisplay="ControlOwner"))
	bool BreachMapDam(int32 Id, UObject* ControlOwner = nullptr);

	/** 临时借用时钟以固定步试跑，归还时恢复入场水情。控制者不能改变存档与关卡。 */
	bool BeginWaterControl(UObject* ControlOwner);
	void EndWaterControl(UObject* ControlOwner);
	/** 大地图允许在下一个显示帧统一提交水面和湿色。默认同步，水情和通行结果始终在本次调用结束前可读。 */
	bool ResetControlledWater(UObject* ControlOwner, bool bDeferDisplay = false);
	bool StepControlledWater(UObject* ControlOwner, int32 Steps, float WeatherWetness, bool bDeferDisplay = false);
	/** 控制器只通过该入口修改下一逻辑步的气象及边界，避免向外暴露在途缓冲。 */
	bool SetControlledWaterForcing(UObject* ControlOwner, const FWSFWaterWeather& Weather, const TArray<FWSFWaterBoundary>& Ports);
	/** Elapsed 是距离上次水文提交的游戏秒。这里只准备下一步，不改变任何已发布结果。 */
	void PrepareControlledWater(UObject* ControlOwner, double Elapsed, float WeatherWetness);
	void CancelControlledWater(UObject* ControlOwner);
	/** 控制期间可按需启用当前地图的季节参数，复位时随原水情一起恢复。 */
	bool EnableControlledSeason(UObject* ControlOwner);
	/** 破冰不改变水柱。返回实际破开的格数，拒绝越权和非有限坐标。 */
	int32 ShatterControlledIce(UObject* ControlOwner, FVector2f Center, float RadiusCm);

	bool HasWaterControl(const UObject* ControlOwner) const;
	UWSFWaterSurfaceComponent* GetWaterSurface() const;
	/** 只在控制期间有效，避免调试层再次复制全图水情。 */
	const FWSFWaterState* GetWaterBaseline(const UObject* ControlOwner) const;
	/** 仅借用当前显示组件。接管、撤销或场地失效会释放它，跨帧使用时应重新获取。 */
	UWSFTerrainSurfaceComponent* GetTerrainSurfaceComponent() const;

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
	/** 植被可能在首次落笔时才创建。只在组件增删后通知编辑器更新当前选择的组件树。 */
	void ShowVegetationComponent(UWSFVegetationRenderer& Renderer);
	static FSimpleMulticastDelegate& OnDisplayComponentsChanged();
	virtual bool CanEditChangeComponent(const UActorComponent* Component, const FProperty* InProperty) const override;
	virtual void PostRegisterAllComponents() override;
	virtual void PostUnregisterAllComponents() override;
	virtual void PostEditMove(bool bFinished) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	virtual void PostEditUndo() override;
	virtual bool IsLockLocation() const override { return true; }
	virtual bool EditorCanAttachTo(const AActor* InParent, FText& OutReason) const override;
#endif

private:
	/** 运行时水情不随关卡序列化。显示组件可在组件树检查，退出或开战即释放。 */
	TSharedPtr<FWSFMapWaterSession> MapWater;
	UPROPERTY(VisibleInstanceOnly, Transient, DuplicateTransient, TextExportTransient, NonTransactional, Category="WSF|Water", meta=(DisplayName="动态水面"))
	TObjectPtr<UWSFWaterSurfaceComponent> WaterSurface;
	bool StartMapWater();
	bool ChangeMapWaterWork(int32 Id, TOptional<float> Opening, UObject* ControlOwner);
	void TickMapWater(float Seconds);
	bool PresentMapWater(bool bDeferDisplay, float BlendSeconds = 0.f);
	bool UpdateMapWater(const FWSFBattleField25D& Field, const FWSFEnvironmentSimulator* Env,
		const FWSFWaterState* City = nullptr, float BlendSeconds = 0.f);
	void ReleaseWaterSurface();
	void AlignToField();
	/** 仅驱动运行时静态地面的距离细分。战局接管后动态地面自行跟随相机。 */
	void UpdateGameView(UWSFTerrainSurfaceComponent& Ground);
	UWSFTerrainSurfaceComponent* EnsureTerrainSurface();
	void ReleaseTerrain();

	/** 强引用由 Actor 的组件集合持有。这里只缓存当前实例，复制、加载和撤销均不继承该缓存。 */
	TWeakObjectPtr<UWSFTerrainSurfaceComponent> SurfaceComponent;
	bool bReleasingTerrain = false;
	bool bBattleActive = false;

#if WITH_EDITORONLY_DATA
	// UE 的原生组件树只列出能通过可见属性找到的组件。只读引用仅供编辑器查看，
	// 不随关卡、撤销记录、剪贴板或 PIE 复制，也不把每个渲染分块都挂到属性树上。
	UPROPERTY(VisibleInstanceOnly, Transient, DuplicateTransient, TextExportTransient, NonTransactional, Category="WSF|Terrain", meta=(DisplayName="地表显示"))
	TObjectPtr<UWSFTerrainSurfaceComponent> TerrainSurface;

	UPROPERTY(VisibleInstanceOnly, Transient, DuplicateTransient, TextExportTransient, NonTransactional, Category="WSF|Terrain", meta=(DisplayName="植被显示"))
	TObjectPtr<UWSFVegetationRenderer> VegetationRenderer;
#endif

#if WITH_EDITOR
	bool TickEditor(float DeltaTime);
	void OnSourceChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnSourceTransacted(UObject* Object, const FTransactionObjectEvent& Event);
	bool UsesSource(UObject* Object) const;

	FTSTicker::FDelegateHandle EditorTick;
	bool bComponentTreeDirty = false;
	bool bRefreshPending = false;
	bool bBeingEdited = false;
	bool bSuppressedByMode = false;
#endif
};
