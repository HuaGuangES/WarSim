// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AI/WSFBattleAIDirector.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Math/RandomStream.h"
#include "Navigation/WSFFlowField25D.h"
#include "Skills/WSFSkillDataAsset.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "Templates/UniquePtr.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/GCObject.h"
#include "WSFBattleContracts.h"
#include "WSFEnvironmentSimulator.h"
#include "WSFEnvironmentTypes.h"
#include "WSFBattleSimulation.generated.h"

/**
 * Squad formation presets trading off bracing mass, charge momentum, and ranged dispersion.
 */
UENUM(BlueprintType)
enum class EWSFFormationType : uint8
{
	CloseLine     UMETA(DisplayName = "Close Phalanx Line (严整方阵)"),
	ChargeWedge   UMETA(DisplayName = "Assault Wedge (锋矢冲阵)"),
	LooseSkirmish UMETA(DisplayName = "Loose Skirmish (散开疏阵)")
};

/**
 * Per-unit animation/state enum passed to ISM/VAT custom data and hero visual actors.
 */
UENUM(BlueprintType)
enum class EWSFUnitAnimState : uint8
{
	Idle    = 0,
	March   = 1,
	Charge  = 2,
	Brace   = 3,
	Attack  = 4,
	Stagger = 5,
	Routing = 6,
	Dead    = 7
};

/**
 * Cache-friendly Structure-of-Arrays (SoA) storage for 1,000~5,000+ 2.5D battlefield units (soldiers + heroes).
 */
struct WSFBATTLE_API FWSFUnitSoA
{
	int32 NumUnits = 0;

	TArray<FVector2f> PrevPos2D;
	TArray<FVector2f> Pos2D;
	TArray<FVector2f> Vel2D;
	TArray<float> FacingRad;
	TArray<float> Radius;
	TArray<float> BaseMass;
	TArray<float> BracingMassMult;
	TArray<float> ChargeBonusMult;
	TArray<float> MoveSpeed;

	TArray<float> Health;
	TArray<float> MaxHealth;
	TArray<float> AttackDamage;
	TArray<float> Armor;
	TArray<float> AttackRange;
	TArray<float> AttackInterval;
	TArray<float> AttackCooldown;

	TArray<float> HitFlashTimer;
	TArray<float> StaggerTimer;

	TArray<int32> SquadIndex;
	TArray<int32> SlotIndexInSquad;
	TArray<int32> HeroRuntimeIndex;
	TArray<int32> LastTargetUnitIndex;
	TArray<FWSFFactionId> FactionId;
	TArray<EWSFUnitAnimState> AnimState;
	TArray<uint8> bAlive;
	TArray<uint8> bIsHero;
	TArray<uint8> bCarriesTorch;

	void Reset(int32 ExpectedCapacity = 2048);
	int32 AllocateUnit();

	FORCEINLINE FVector2f GetInterpolatedPos2D(int32 Index, float Alpha) const
	{
		return FMath::Lerp(PrevPos2D[Index], Pos2D[Index], Alpha);
	}
};

/**
 * Runtime tactical state for a troop squad/formation on the battlefield.
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFSquadRuntime
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FWSFSquadId SquadId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FWSFFactionId FactionId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FName TroopRowName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FText DisplayName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FGameplayTag TroopCategoryTag;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FGameplayTag MovementTypeTag;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	EWSFFormationType Formation = EWSFFormationType::CloseLine;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	EWSFProjectileTrajectory TrajectoryType = EWSFProjectileTrajectory::None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float ProjectileSpeed = 1800.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsMountedCavalry = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsHeavySiege = false;

	UPROPERTY(VisibleAnywhere, Category = "WSF|Squad")
	FVector2f AnchorPos2D = FVector2f::ZeroVector;

	UPROPERTY(VisibleAnywhere, Category = "WSF|Squad")
	FVector2f TargetAnchorPos2D = FVector2f::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float FacingRad = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float CurrentMorale = 100.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float MaxMorale = 100.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsRouting = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bIsBracing = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	bool bVisibleToEnemy = true;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 InitialCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 AliveCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 KillCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	int32 TargetEnemySquadIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float BaseSlotSpacing = 110.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	float NightVisionRadius = 800.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Squad")
	FGameplayTagContainer CounterBonusTargets;

	TArray<int32> MemberUnitIndices;
	TArray<FVector2f> LocalSlotOffsets;

	void RebuildFormationSlots();
};

/**
 * Runtime combat, dual-resource (Mana + Rage), surround-penalty, and skill state for a Hero commander.
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFHeroBattleRuntime
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FWSFHeroId HeroId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FWSFFactionId FactionId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FName HeroRowName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FText DisplayName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	int32 UnitSoAIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float CurrentMana = 100.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float MaxMana = 100.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float CurrentRage = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float MaxRage = 100.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	int32 SurroundPenaltyThreshold = 8;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	int32 SurroundingEnemyCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	float CurrentSurroundSpeedRatio = 1.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	FWSFAttributeSetData EvaluatedAttributes;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	TArray<TObjectPtr<UWSFSkillDataAsset>> Skills;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	TArray<float> SkillCooldownRemaining;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Hero")
	TArray<int32> SkillUsesCount;
};

/**
 * Dual-track 2.5D projectile (DirectFlat bolt/gun blocked by terrain ridges & shields vs ParabolicArc arrow/boulder).
 */
struct WSFBATTLE_API FWSFProjectileInstance
{
	FVector3f PrevPos3D = FVector3f::ZeroVector;
	FVector3f Pos3D = FVector3f::ZeroVector;
	FVector3f Vel3D = FVector3f::ZeroVector;
	FWSFFactionId SourceFactionId;
	int32 SourceUnitIndex = INDEX_NONE;
	EWSFProjectileTrajectory TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
	float Damage = 15.0f;
	float KnockbackImpulse = 0.0f;
	float SplashRadius = 0.0f;
	uint8 ApplyElementIndex = 0;
	bool bBreaksFrozenIce = false;
	float RemainingLifetime = 4.0f;
	bool bActive = true;
};

/**
 * Running timeline instance of a cast Advisor Stratagem or Hero Skill.
 */
struct WSFBATTLE_API FWSFActiveSkillExecution
{
	TObjectPtr<const UWSFSkillDataAsset> SkillAsset = nullptr;
	int32 CasterHeroRuntimeIndex = INDEX_NONE;
	FWSFFactionId CasterFactionId;
	FVector2f OriginPos2D = FVector2f::ZeroVector;
	FVector2f TargetPos2D = FVector2f::ZeroVector;
	FVector2f AimDir2D = FVector2f(1.0f, 0.0f);
	float PrevTimeSeconds = -0.001f;
	float ElapsedTimeSeconds = 0.0f;
	bool bFinished = false;
};

/**
 * Transient in-place presentation feedback (HitStop, background dimming, micro camera zoom, banner callout).
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBattleFeelFeedback
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float HitStopRemainingSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float EnvironmentDimmingWeight = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float CameraZoomDelta = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float CameraShakeIntensity = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	FText LastBannerAnnouncement;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float BannerAnnouncementRemainingSeconds = 0.0f;
};

/**
 * Modular 30Hz deterministic 2.5D single-battle simulation orchestrator.
 * Delegates natural physics to FWSFEnvironmentSimulator (WSFEnvironment), and organizes battle logic into
 * 6 clean internal compilation units: Formation, Kinematics, Combat, Skills, AI, and Orchestrator.
 */
class WSFBATTLE_API FWSFBattleSimulation : public FGCObject
{
public:
	FWSFBattleSimulation();
	virtual ~FWSFBattleSimulation() override = default;

	FWSFBattleSimulation(const FWSFBattleSimulation&) = delete;
	FWSFBattleSimulation& operator=(const FWSFBattleSimulation&) = delete;

	// ~FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FWSFBattleSimulation"); }

	void InitializeBattle(
		const FWSFBattleInitContext& InContext,
		const FWSFBattleField25D& InField,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable,
		const UWSFElementReactionMatrix* InReactionMatrix = nullptr);

	/** Replaces the opponent tactical AI policy at runtime (pass nullptr to disable automated opponent commands). */
	void SetOpponentAIDirector(TUniquePtr<IWSFBattleAIDirector> InAIDirector);

	/** Transitions from PreBattleDeployment into active 90s CombatActive clash. */
	bool StartCombat();

	/** Advances exactly one fixed logic tick (default dt = 1/30s). */
	void StepFixedTick(float FixedDt);

	/** Updates transient presentation decay (HitStop, banner announcement, hit flashes) on real frame dt. */
	void TickPresentationDecay(float RealUnscaledDt);

	// --- Player / AI Commander Minimalist Decisions ---
	bool SetSquadDeploymentPosition(FWSFSquadId SquadId, FVector2f NewWorldPos2D);
	bool SetSquadFormation(FWSFSquadId SquadId, EWSFFormationType NewFormation);
	bool IssueMacroCommand(FWSFFactionId FactionId, EWSFMacroCommandType Command, bool bIgnoreCooldown = false);
	bool CanCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FString* OutFailReason = nullptr) const;
	bool TryCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FVector2f TargetWorldPos2D, FString* OutFailReason = nullptr);

	// --- Live Playtest Sandbox Mutators ---
	void SandboxSetTimeOfDayNormalized(float NewTimeOfDayNormalized);
	void SandboxSetWeatherAndWind(FGameplayTag WeatherTag, FVector2f WindDir, float WindStrength, float Wetness, float Coldness);
	FWSFSquadId SandboxSpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& TroopRow);
	void SandboxApplySurfaceElementCircle(FVector2f Center2D, float Radius, EWSFBuiltinElementType Element, int32 DurationTicks);
	void SandboxDeformTerrainCircle(FVector2f Center2D, float Radius, float HeightDelta);
	void SandboxBreachObstacleRect(FVector2f WorldMin, FVector2f WorldMax);

	// --- Read-Only State Accessors for WSFBattleView, WSFSandbox Visual Debugger & Tests ---
	EWSFBattlePhase GetPhase() const { return CurrentPhase; }
	float GetElapsedCombatSeconds() const { return ElapsedCombatSeconds; }
	float GetRemainingCombatSeconds() const;
	const FWSFBattleField25D& GetBattleField() const { return BattleField; }
	FWSFBattleField25D& GetBattleFieldMutable() { ++TerrainRenderRevision; bFlowFieldsDirty = true; return BattleField; }
	const FWSFObstacleField25D& GetObstacleField() const { return ObstacleField; }
	FWSFObstacleField25D& GetObstacleFieldMutable() { ++TerrainRenderRevision; bFlowFieldsDirty = true; return ObstacleField; }
	uint32 GetTerrainRenderRevision() const { return TerrainRenderRevision; }
	const FWSFBattleEnvironmentState& GetEnvironment() const { return Environment; }
	FWSFEnvironmentSimulator& GetEnvironmentSimulator() { return EnvironmentSimulator; }
	const FWSFEnvironmentSimulator& GetEnvironmentSimulator() const { return EnvironmentSimulator; }
	FORCEINLINE float SampleSurfaceHeight(FVector2f WorldPos2D) const
	{
		return EnvironmentSimulator.SampleSurfaceHeight(BattleField, WorldPos2D);
	}
	bool IsCellBlockedForGround(int32 CellX, int32 CellY) const;
	FORCEINLINE const FWSFCellElementState& GetCellElement(int32 CellX, int32 CellY) const
	{
		return EnvironmentSimulator.GetCellElement(BattleField.GetCellIndex(CellX, CellY));
	}
	FORCEINLINE const FWSFCellElementState& GetCellElement(FIntPoint CellCoord) const
	{
		return GetCellElement(CellCoord.X, CellCoord.Y);
	}
	FORCEINLINE FWSFCellElementState& GetCellElementMutable(int32 CellX, int32 CellY)
	{
		return EnvironmentSimulator.GetCellElementMutable(BattleField.GetCellIndex(CellX, CellY));
	}
	FORCEINLINE bool IsWorldPosIlluminated(FVector2f WorldPos2D, float LightSourceRadiusCells = 6.0f) const
	{
		return FWSFWeatherSystem::IsWorldPosIlluminated(
			BattleField,
			EnvironmentSimulator.GetElementCells(),
			WorldPos2D,
			Environment.IsNightBattle(),
			LightSourceRadiusCells);
	}
	const TArray<TObjectPtr<UWSFTerrainProfile>>& GetTerrainPalette() const { return TerrainPalette; }
	const UWSFBattleRuleConfig* GetRuleConfig() const { return ActiveRuleConfig; }
	UWSFBattleRuleConfig* GetRuleConfigMutable() { return ActiveRuleConfig; }

	const FWSFUnitSoA& GetUnits() const { return Units; }
	const TArray<FWSFSquadRuntime>& GetSquads() const { return Squads; }
	const TArray<FWSFHeroBattleRuntime>& GetHeroes() const { return Heroes; }
	const TArray<FWSFProjectileInstance>& GetProjectiles() const { return Projectiles; }
	const TArray<FWSFActiveSkillExecution>& GetActiveSkills() const { return ActiveSkills; }
	const FWSFFlowField25D& GetLeftToRightFlowField() const { return LeftToRightFlowField; }
	const FWSFFlowField25D& GetRightToLeftFlowField() const { return RightToLeftFlowField; }
	const FWSFBattleFeelFeedback& GetFeelFeedback() const { return FeelFeedback; }
	const FWSFBattleResult& GetSettlementResult() const { return FinalResult; }

	FWSFFactionId GetLeftFactionId() const { return LeftFactionId; }
	FWSFFactionId GetRightFactionId() const { return RightFactionId; }
	EWSFMacroCommandType GetFactionMacroCommand(FWSFFactionId FactionId) const;
	float GetFactionCommandCooldown(FWSFFactionId FactionId) const;
	int32 GetTotalAliveSoldiers(FWSFFactionId FactionId) const;

	void AnnounceBanner(const FText& Message, float DurationSeconds = 2.8f);

private:
	// --- Sub-Pipeline 1: Environment Bridge (Simulation/WSFBattleSimulation.cpp) ---
	void StepEnvironmentAutomata(float EnvDt);

	// --- Sub-Pipeline 2: Skill Timelines (Skills/WSFBattleSkillExecutor.cpp) ---
	void StepActiveSkillTimelines(float FixedDt);
	void ExecuteSkillHitboxKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillHitboxTrackKey& Key);
	void ExecuteSkillEnvironmentKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillEnvironmentTrackKey& Key);

	// --- Sub-Pipeline 3: Kinematics, Flow Fields & SC2 Push Collision (Kinematics/WSFBattleKinematicsSystem.cpp) ---
	void RebuildSideFlowFields();
	void StepSquadTacticsAndMorale(float FixedDt);
	void StepUnitMovementAndSC2Collision(float FixedDt);

	// --- Sub-Pipeline 4: Melee, Dual-Track Ballistics & Morale (Combat/WSFBattleCombatSystem.cpp) ---
	void StepUnitCombatAndProjectiles(float FixedDt);

	// --- Lifecycle & Settlement (Simulation/WSFBattleSimulation.cpp) ---
	void EvaluatePhaseTransitions(float FixedDt);
	void BuildSettlementResult(FWSFFactionId WinnerId, bool bTimeoutDraw);

private:
	EWSFBattlePhase CurrentPhase = EWSFBattlePhase::None;
	FWSFFactionId LeftFactionId;
	FWSFFactionId RightFactionId;

	FRandomStream RandomStream;
	FWSFBattleField25D BattleField;
	FWSFObstacleField25D ObstacleField;
	FWSFBattleEnvironmentState Environment;
	FWSFEnvironmentSimulator EnvironmentSimulator;
	TUniquePtr<IWSFBattleAIDirector> OpponentAIDirector;

	TObjectPtr<UWSFBattleRuleConfig> ActiveRuleConfig = nullptr;
	TObjectPtr<const UWSFElementReactionMatrix> ReactionMatrix = nullptr;
	TArray<TObjectPtr<UWSFTerrainProfile>> TerrainPalette;

	FWSFUnitSoA Units;
	TArray<FWSFSquadRuntime> Squads;
	TArray<FWSFHeroBattleRuntime> Heroes;
	TArray<FWSFProjectileInstance> Projectiles;
	TArray<FWSFActiveSkillExecution> ActiveSkills;

	FWSFSpatialHash2D SpatialHash;
	FWSFFlowField25D LeftToRightFlowField;
	FWSFFlowField25D RightToLeftFlowField;
	TArray<int32> QueryNeighborScratch;

	EWSFMacroCommandType LeftMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	EWSFMacroCommandType RightMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	float LeftCommandCooldown = 0.0f;
	float RightCommandCooldown = 0.0f;

	float ElapsedCombatSeconds = 0.0f;
	float PursuitElapsedSeconds = 0.0f;
	float EnvironmentStepAccumulator = 0.0f;
	float FlowFieldRefreshAccumulator = 0.0f;
	bool bFlowFieldsDirty = true;
	uint32 TerrainRenderRevision = 1;
	int32 NextDynamicSquadSerial = 1000;

	FWSFBattleFeelFeedback FeelFeedback;
	FWSFBattleResult FinalResult;
};
