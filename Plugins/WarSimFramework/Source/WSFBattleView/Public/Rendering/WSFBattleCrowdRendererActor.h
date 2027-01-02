// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Rendering/IWSFSoldierRenderBackend.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "WSFBattleCrowdRendererActor.generated.h"

class ACharacter;
class UDynamicMeshComponent;
class UWSFTerrainSurfaceComponent;
class UAnimMontage;
class UWSFTroopVisualAsset;
class UWSFHeroVisualAsset;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USceneComponent;
class UStaticMesh;
class FWSFBattleSimulation;
struct FWSFUnitSoA;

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

	/** 以本局的地形宿主建立帧更新顺序。关卡地形在战局切换时可能重建显示组件，
	 * 因此每帧只解析一次并供兵、将和军旗共用。组件尚未就绪时回退到逻辑高度。 */
	DECLARE_DELEGATE_RetVal(UWSFTerrainSurfaceComponent*, FResolveDisplayGround);
	void BindDisplayGround(AActor* Source, FResolveDisplayGround Resolver = {});

	/** 先重置旧后端和本局绑定，再初始化传入的后端。重复传入同一后端仍重新初始化，空指针恢复内置实现。 */
	void SetRenderBackend(TSharedPtr<IWSFSoldierRenderBackend> NewBackend);
	TSharedPtr<IWSFSoldierRenderBackend> GetRenderBackend() const { return ActiveRenderBackend; }

	/**
	 * 宿主在开战后为当前局绑定表现资源。软引用只在显式绑定时加载，失败时保留原表现。
	 * 顶点动画网格以足底为原点、正 X 为前方。材质按实例读取逻辑秒、动作枚举、阵营侧和单位序号。
	 * 需要直接持有完整实例列表的宿主使用本接口，始终只返回一个组件。
	 */
	UInstancedStaticMeshComponent* BindTroopVisual(FName Row, const UWSFTroopVisualAsset& Visual);

	/** 内置后端按兵种绑定资源，默认每支军团独立持有固定槽位，伤亡和迷雾变化不压紧实例。 */
	bool BindTroopVisualBatches(FName Row, const UWSFTroopVisualAsset& Visual);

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

	struct FSquadStyle;

	/** 同局单位序号只增不复用。槽主是整数仿真索引，和材质里供显示用的浮点编号分别管理。 */
	struct FSquadSlots
	{
		TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
		TArray<int32> Owners;
		TArray<int32> Free;
		TArray<FTransform> Transforms;
		TArray<float> Data;
		int32 FirstVisible = INDEX_NONE;
		float EmptySince = -1.f;

		/** 在新成员入槽前清退阵亡者和已换队的旧编号。隐藏的活兵仍持有槽位。 */
		void BeginFrame(const FWSFUnitSoA& Units, TConstArrayView<FSquadStyle> Styles);
		int32 Claim(int32 Unit, int32& PreviousSlot);
		void Hide(int32 Slot);
	};

	/** 同一兵种只绑定一次资源。显式整行接口沿用紧凑缓冲，固定槽位按军团完整句柄隔离。 */
	struct FVertexBatch
	{
		/** 逻辑秒、动作、阵营侧和单位序号。固定槽位隐藏时前三项归零，最后一项为 -1。 */
		static constexpr int32 FloatsPerInstance = 4;
		float Scale = 1.0f;
		/** 全队退场到下次增援之间可能没有组件，必须让绑定的网格和材质跨过垃圾回收。 */
		TStrongObjectPtr<UStaticMesh> FixedMesh;
		TStrongObjectPtr<UMaterialInterface> FixedMaterial;
		/** 同一帧可追加其他同兵种军团，独立存储保证已缓存的军团指针不随映射扩容而失效。 */
		TMap<FWSFSquadId, TUniquePtr<FSquadSlots>> Squads;
		void ClearSquads();

		/** 各组件依次对应可见序列的一段。收缩后清空多出的组件，留给援军和视野恢复复用。 */
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>, TInlineAllocator<1>> Components;
		int32 BatchSize = MAX_int32;
		TArray<FTransform> Transforms;
		TArray<float> Data;
	};

	TMap<FName, FVertexBatch> VertexBatches;
	/** 只作反查提示。每次使用前向所属军团核实槽主，允许重绑、回收和重新入场。 */
	TArray<int32> SlotByUnit;
	TMap<FWSFHeroId, TWeakObjectPtr<ACharacter>> Characters;
	TSet<FWSFHeroId> VisibleCharacters;

	UPROPERTY(Transient)
	TMap<FWSFHeroId, TObjectPtr<UAnimMontage>> CharacterMontages;

	void ResetMixedVisuals();
	bool BindTroopVisualInternal(FName Row, const UWSFTroopVisualAsset& Visual, int32 BatchSize, bool bFixed);
	UInstancedStaticMeshComponent* CreateVertexComponent(UStaticMesh* Mesh, UMaterialInterface* Material);
	void BeginMixedFrame(const FWSFUnitSoA& Units);
	void EndMixedFrame(float BattleSeconds);
	void SyncSquadSlots(FVertexBatch& Batch, float BattleSeconds);
	bool PositionCharacter(FWSFHeroId Id, const FVector& Feet, float Yaw);

	UInstancedStaticMeshComponent* CreateCrowdISM(const FName& ComponentName, UStaticMesh* MeshAsset, bool bCastDynamicShadow);
	void EnsureDefaultRenderBackend();
	/** 后端先释放自己的资源。若其未代为释放表现对象的实例，则由对象自身补齐。 */
	void ResetRenderState();
	void InitializeDynamicMaterials();
	UMaterialInstanceDynamic* ApplyTintedMaterial(UInstancedStaticMeshComponent* TargetISM, const FLinearColor& ColorTint);
	/** 保留可见序列的槽位，分别提交变换和可选的顶点动画数据。 */
	void SyncISMBatch(UInstancedStaticMeshComponent* TargetISM, TConstArrayView<FTransform> DesiredTransforms,
		TConstArrayView<float> CustomData = {});

	void RenderUnitsAndHeroes(const FWSFBattleSimulation& Simulation, float InterpAlpha,
		const UWSFTerrainSurfaceComponent* Ground, const UDynamicMeshComponent* Water);
	void RenderProjectiles(const FWSFBattleSimulation& Simulation, float InterpAlpha);
	void RenderSquadBanners(const FWSFBattleSimulation& Simulation,
		const UWSFTerrainSurfaceComponent* Ground, const UDynamicMeshComponent* Water);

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
		FSquadSlots* Slots = nullptr;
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
