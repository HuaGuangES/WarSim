// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WSFBattleCrowdRendererActor.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class USceneComponent;
class UStaticMesh;
class FWSFBattleSimulation;

/**
 * High-throughput hybrid ISM crowd, towering Hero Commander, 3D dual-track projectile,
 * and wind-reactive Squad Banner renderer for 2,000+ units using zero /Game/ assets.
 */
UCLASS(BlueprintType)
class WSFPRESENTATION_API AWSFBattleCrowdRendererActor : public AActor
{
	GENERATED_BODY()

public:
	AWSFBattleCrowdRendererActor();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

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
	UInstancedStaticMeshComponent* CreateCrowdISM(const FName& ComponentName, UStaticMesh* MeshAsset, bool bCastDynamicShadow);
	void InitializeDynamicMaterials();
	UMaterialInstanceDynamic* ApplyTintedMaterial(UInstancedStaticMeshComponent* TargetISM, const FLinearColor& ColorTint);
	static void SyncISMTransforms(UInstancedStaticMeshComponent* TargetISM, const TArray<FTransform>& DesiredTransforms);
	void ClearAllISMs();

	void RenderUnitsAndHeroes(const FWSFBattleSimulation& Simulation, float InterpAlpha);
	void RenderProjectiles(const FWSFBattleSimulation& Simulation, float InterpAlpha);
	void RenderSquadBanners(const FWSFBattleSimulation& Simulation);

private:
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> BaseShapeMaterial;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ManagedMIDs;

	float AnimClockSeconds = 0.0f;

	// Reusable per-frame scratch buffers avoiding per-tick heap allocations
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
