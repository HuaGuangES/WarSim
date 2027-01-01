// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Rendering/IWSFSoldierRenderBackend.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Templates/SharedPointer.h"
#include "WSFBattleCrowdRendererActor.generated.h"

class ACharacter;
class AWSFDynamicBattleTerrainActor;
class UAnimMontage;
class UWSFTroopVisualAsset;
class UWSFHeroVisualAsset;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USceneComponent;
class UStaticMesh;
class FWSFBattleSimulation;

/**
 * 统一协调士兵、主将、弹道和军旗的表现。
 * 默认后端按外观分批复用实例，避免为每名士兵生成独立对象。
 * 替换后端时先释放旧实例，再初始化新后端。
 */
UCLASS(BlueprintType)
class WSFBATTLEVIEW_API AWSFBattleCrowdRendererActor : public AActor
{
	GENERATED_BODY()

public:
	AWSFBattleCrowdRendererActor();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;

	/** 战局显式指定本局地面，避免同世界的其他关卡干扰。静态地图的渲染器可能晚于战局创建或被重建，
	 * 因此允许在每帧同步开始时通过关卡地形解析一次。空指针恢复逻辑高度采样。 */
	DECLARE_DELEGATE_RetVal(AWSFDynamicBattleTerrainActor*, FResolveDisplayGround);
	void BindDisplayGround(AActor* Source, FResolveDisplayGround Resolver = {});

	/** 先重置旧后端和本局绑定，再初始化传入的后端。重复传入同一后端仍重新初始化，空指针恢复内置实现。 */
	void SetRenderBackend(TSharedPtr<IWSFSoldierRenderBackend> NewBackend);
	TSharedPtr<IWSFSoldierRenderBackend> GetRenderBackend() const { return ActiveRenderBackend; }

	/**
	 * 宿主在开战后为当前局绑定表现资源。软引用只在显式绑定时加载，失败时保留原表现。
	 * 顶点动画网格以足底为原点、正 X 为前方。材质按实例读取逻辑秒、动作枚举、阵营侧和单位序号。
	 */
	UInstancedStaticMeshComponent* BindTroopVisual(FName Row, const UWSFTroopVisualAsset& Visual);

	/** 武将使用无移动、无碰撞的表现角色。可选蒙太奇按技能动画键指定的段落播放。 */
	ACharacter* BindHeroVisual(FWSFHeroId Id, const UWSFHeroVisualAsset& Visual, UAnimMontage* Montage = nullptr);

	/** 以下接口供内置实例化网格后端调用。 */
	void InitializeBuiltinISMBackend();
	void PlayBuiltinSkillAnimation(const FWSFHeroId& HeroId, float PlayRate);
	void PlayCharacterSection(FWSFHeroId Id, const FWSFSkillAnimTrackKey& Key);
	void SyncBuiltinISMFrame(const FWSFBattleSimulation& Simulation, float InterpAlpha, float DeltaSeconds);
	/** 只释放表现对象持有的本局实例、临时组件和角色，默认子对象仍可复用。不会反向调用后端。 */
	void ClearAllISMs();
#if WITH_DEV_AUTOMATION_TESTS
	double GetLastSyncMs() const { return LastSyncMs; }
	int32 GetLastVisibilityQueries() const { return LastVisibilityQueries; }
	uint32 GetBuiltinClearCount() const { return BuiltinClearCount; }
#endif

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> LeftInfantryISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> RightInfantryISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> LeftCavalryMountISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> RightCavalryMountISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> LeftRangedISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> RightRangedISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> WeaponShaftISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> LeftHeroISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> RightHeroISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> HeroBeaconISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> HitFlashISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> TorchFlameISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> ProjectileISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> FireProjectileISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> BannerPoleISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> LeftBannerFlagISM;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CrowdRenderer")
	TObjectPtr<UInstancedStaticMeshComponent> RightBannerFlagISM;

private:
	TWeakObjectPtr<AActor> GroundSource;
	FResolveDisplayGround ResolveDisplayGround;

	/** 每个兵种保留一组连续实例缓冲，复用上一帧容量。组件由表现对象注册和销毁。 */
	struct FVertexBatch
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
		float Scale = 1.0f;
		TArray<FTransform> Transforms;
		TArray<float> Data;
	};

	TMap<FName, FVertexBatch> VertexBatches;
	TMap<FWSFHeroId, TWeakObjectPtr<ACharacter>> Characters;
	TSet<FWSFHeroId> VisibleCharacters;

	UPROPERTY(Transient)
	TMap<FWSFHeroId, TObjectPtr<UAnimMontage>> CharacterMontages;

	void ResetMixedVisuals();
	void BeginMixedFrame();
	void EndMixedFrame();
	bool PositionCharacter(FWSFHeroId Id, const FVector& Feet, float Yaw);

	UInstancedStaticMeshComponent* CreateCrowdISM(const FName& ComponentName, UStaticMesh* MeshAsset, bool bCastDynamicShadow);
	void EnsureDefaultRenderBackend();
	/** 后端先释放自己的资源。若其未代为释放表现对象的实例，则由对象自身补齐。 */
	void ResetRenderState();
	void InitializeDynamicMaterials();
	UMaterialInstanceDynamic* ApplyTintedMaterial(UInstancedStaticMeshComponent* TargetISM, const FLinearColor& ColorTint);
	void SyncISMTransforms(UInstancedStaticMeshComponent* TargetISM, const TArray<FTransform>& DesiredTransforms);

	void RenderUnitsAndHeroes(const FWSFBattleSimulation& Simulation, float InterpAlpha, const AWSFDynamicBattleTerrainActor* Ground);
	void RenderProjectiles(const FWSFBattleSimulation& Simulation, float InterpAlpha);
	void RenderSquadBanners(const FWSFBattleSimulation& Simulation, const AWSFDynamicBattleTerrainActor* Ground);

private:
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> BaseShapeMaterial;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ManagedMIDs;

	TSharedPtr<IWSFSoldierRenderBackend> ActiveRenderBackend;
	/** 仅比较一次同步回调前后的清理次数，兼容自行调用 ClearAllISMs 的外部后端。 */
	uint32 BuiltinClearCount = 0;
	/** 连续空闲帧只通知后端一次。换局、换后端和退场仍是各自独立的生命周期事件。 */
	bool bResetWhileIdle = false;
	/** 内置实例网格无骨骼段落，只保留最近一次施放的起点和速率，驱动短促前倾。 */
	struct FSkillPose
	{
		float StartSeconds;
		float PlayRate;
	};
	TMap<FWSFHeroId, FSkillPose> SkillPoses;

	/** 火焰、旗帜和标识随渲染帧推进，允许在战斗暂停时继续播放。 */
	float DecorationSeconds = 0.0f;

	/** 技能姿态与攻击动作跟随已执行的逻辑步和步内插值，避免再次乘以战斗倍率。 */
	float GetBattleAnimationSeconds() const;

	/** 按军团索引缓存兵种标签解析结果，骑乘与远程能力独立更新。 */
	struct FSquadStyle
	{
		/** 每帧按军团查找一次，单位循环期间不修改批次表。 */
		FVertexBatch* VertexBatch = nullptr;
		FName CategoryName = NAME_None;
		bool bRangedCategory = false;
		bool bMounted = false;
		bool bRanged = false;
		bool bSpear = false;
	};

	TArray<FSquadStyle> SquadStyles;

	/** 可见性使用逻辑位置，和渲染插值无关。同一逻辑快照内分别缓存成员与军旗，
	 *  不能因为前排露出就显示尚在迷雾内的阵心。0 未计算，1 隐藏，2 可见。 */
	TArray<uint8> UnitVisibility;
	TArray<uint8> BannerVisibility;
	uint64 LastVisibilityRevision = 0;
	float LastDayRadius = 0;
	bool VisibleInFrame(const FWSFBattleSimulation& Simulation, TArray<uint8>& Cache, int32 Index, FVector2f Position);
#if WITH_DEV_AUTOMATION_TESTS
	double LastSyncMs = 0;
	int32 LastVisibilityQueries = 0;
#endif

	/** 各实例批次串行追加时共用的尾部缓冲，保留历史容量。 */
	TArray<FTransform> ScratchAppended;
	TArray<FTransform> ScratchLeftInfantry;
	TArray<FTransform> ScratchRightInfantry;
	TArray<FTransform> ScratchLeftCavalryMount;
	TArray<FTransform> ScratchRightCavalryMount;
	TArray<FTransform> ScratchLeftRanged;
	TArray<FTransform> ScratchRightRanged;
	TArray<FTransform> ScratchWeapons;
	TArray<FTransform> ScratchLeftHeroes;
	TArray<FTransform> ScratchRightHeroes;
	TArray<FTransform> ScratchHeroBeacons;
	TArray<FTransform> ScratchHitFlashes;
	TArray<FTransform> ScratchTorches;
	TArray<FTransform> ScratchProjectiles;
	TArray<FTransform> ScratchFireProjectiles;
	TArray<FTransform> ScratchBannerPoles;
	TArray<FTransform> ScratchLeftFlags;
	TArray<FTransform> ScratchRightFlags;
};
