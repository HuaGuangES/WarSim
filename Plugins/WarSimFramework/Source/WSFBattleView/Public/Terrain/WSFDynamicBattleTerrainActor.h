// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "GameFramework/Actor.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFDynamicBattleTerrainActor.generated.h"

class UDynamicMeshComponent;
class USceneComponent;
class UWSFTerrainProfile;
class FWSFBattleSimulation;
struct FWSFBattleCell;
struct FWSFBattleEnvironmentState;
struct FWSFBattleField25D;

/**
 * Procedural 2.5D deformable battlefield terrain & floodwater renderer backed by UDynamicMeshComponent.
 * Renders StarCraft II cliff tiers, ramps, craters, destructible dams/barricades, elemental surface states
 * (fire, oil, scorched earth, mud, frozen river ice), and Midnight "Light = Vision" illumination shading
 * with zero external /Game/ asset dependencies.
 */
UCLASS(BlueprintType)
class WSFBATTLEVIEW_API AWSFDynamicBattleTerrainActor : public AActor
{
	GENERATED_BODY()

public:
	AWSFDynamicBattleTerrainActor();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	/** Forces an immediate full topology, collision, and vertex-color rebuild from the active battle field. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Terrain")
	void ForceRebuildTerrain();

	UDynamicMeshComponent* GetGroundMeshComponent() const { return GroundMeshComponent; }
	UDynamicMeshComponent* GetWaterMeshComponent() const { return WaterMeshComponent; }

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TObjectPtr<USceneComponent> SceneRoot;

	/** Solid ground mesh with ECC_Visibility complex-as-simple collision enabled for mouse tactical picking. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TObjectPtr<UDynamicMeshComponent> GroundMeshComponent;

	/** Separate water & frozen-ice surface mesh responding dynamically to dam breaches and freezing weather. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TObjectPtr<UDynamicMeshComponent> WaterMeshComponent;

	/** Optional terrain profile palette override for tag-driven forest/flammable color hints (falls back to Sim.GetTerrainPalette() when empty). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Terrain")
	TArray<TObjectPtr<UWSFTerrainProfile>> OptionalTerrainPalette;

	/** Refresh cadence (seconds) for 5Hz fire/oil/floodwater/night-torch vertex shading updates. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Terrain", meta = (ClampMin = "0.03"))
	float EnvironmentShadingRefreshInterval = 0.14f;

private:
	void RebuildMeshTopology(const FWSFBattleField25D& Field);
	void UpdateTerrainMeshes(
		const FWSFBattleSimulation& Simulation,
		bool bUpdateGroundGeometry,
		bool bRebuildGroundCollision,
		bool bUpdateWaterGeometry);

	void BuildNightIlluminationGrid(const FWSFBattleSimulation& Simulation);
	float ComputeCellVisualGroundHeight(
		const FWSFBattleSimulation& Simulation,
		const FWSFBattleField25D& Field,
		int32 CellX,
		int32 CellY) const;
	FLinearColor ComputeCellGroundColor(
		const FWSFBattleSimulation& Simulation,
		const FWSFBattleField25D& Field,
		const FWSFBattleEnvironmentState& Environment,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> ActiveTerrainPalette,
		int32 CellX,
		int32 CellY,
		float AnimTimeSeconds) const;

private:
	int32 CachedGridWidth = 0;
	int32 CachedGridHeight = 0;
	uint32 LastSyncedTerrainRevision = 0;
	float LastSyncedTimeOfDayNormalized = -1.0f;
	float LastSyncedWetness = -1.0f;
	float LastSyncedColdness = -1.0f;
	float ShadingRefreshAccumulator = 0.0f;
	float VisualPulseTimeSeconds = 0.0f;
	bool bHasBuiltTopology = false;

	/** Cached per-cell illumination [0..1] splatted during Midnight night battles. */
	TArray<float> CachedCellLightBuffer;

	/** Cached per-cell water height snapshot to detect active flood automata changes cleanly. */
	TArray<float> CachedWaterDepthSnapshot;
};
