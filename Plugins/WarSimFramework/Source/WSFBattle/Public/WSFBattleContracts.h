// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFBattleContracts.generated.h"

/**
 * Lifecycle phases of a tactical single-battle instance.
 */
UENUM(BlueprintType)
enum class EWSFBattlePhase : uint8
{
	None                UMETA(DisplayName = "None"),
	EnvironmentSetup    UMETA(DisplayName = "Environment Setup"),
	PreBattleDeployment UMETA(DisplayName = "Pre-Battle Deployment"),
	CombatActive        UMETA(DisplayName = "Combat Active"),
	Pursuit             UMETA(DisplayName = "Pursuit"),
	Settlement          UMETA(DisplayName = "Settlement")
};

/**
 * Commander-level macro orders enforcing drum-beat tactical pacing rather than RTS micro-spam.
 */
UENUM(BlueprintType)
enum class EWSFMacroCommandType : uint8
{
	HoldAndBrace     UMETA(DisplayName = "Hold and Brace (驻定死守)"),
	AdvanceAndEngage UMETA(DisplayName = "Advance and Engage (全军推进)"),
	AllOutCharge     UMETA(DisplayName = "All-Out Charge (击鼓猛进)"),
	FlankManeuver    UMETA(DisplayName = "Flank Maneuver (两翼迂回)"),
	HeroSoloAssault  UMETA(DisplayName = "Hero Solo Assault (武将出击)"),
	SoundRetreat     UMETA(DisplayName = "Sound Retreat (鸣金收兵)")
};

/**
 * Pluggable soft rule policy asset governing battle pacing, elevation modifiers,
 * surround penalties, morale shocks, and wind/phase skill permissions.
 */
UCLASS(BlueprintType)
class WSFBATTLE_API UWSFBattleRuleConfig : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Crisp tactical battle duration cap before timeout draw/settlement (seconds). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "1.0"))
	float MaxBattleDurationSeconds = 90.0f;

	/** Duration of the post-victory pursuit window (seconds). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "0.0"))
	float PursuitPhaseDurationSeconds = 10.0f;

	/** Shared cooldown between macro commands to enforce commander drum pacing. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "0.0"))
	float MacroCommandGlobalCooldown = 3.0f;

	/** Configurable tactical bullet-time scale applied while aiming hero skills (default 0.1x). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Pacing", meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float AimingBulletTimeScale = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Elevation")
	float HighGroundRangeBonusPerCliff = 0.15f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Elevation")
	float HighGroundDamageBonusPerCliff = 0.12f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Elevation", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LowToHighAccuracyPenalty = 0.25f;

	/** Minimum movement speed ratio when a hero/unit is heavily surrounded. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Surround", meta = (ClampMin = "0.05", ClampMax = "1.0"))
	float SurroundMoveSpeedMinRatio = 0.35f;

	/** Maximum stagger vulnerability multiplier under full encirclement. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Surround", meta = (ClampMin = "1.0"))
	float SurroundStaggerVulnerabilityMax = 1.75f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float FlankMoraleShockMultiplier = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float RearMoraleShockMultiplier = 2.2f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float HeroFallenArmyMoraleShock = 24.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Morale", meta = (ClampMin = "0.0"))
	float RoutingMoraleThreshold = 15.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Environment", meta = (ClampMin = "1.0"))
	float DownwindFireSpreadBoost = 2.5f;

	/** 白昼能见度受限时的基础视距（厘米）。天气倍率达到 1 时恢复全场视野。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Environment", meta = (ClampMin = "1.0"))
	float DayVisionRadius = 3000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Environment", meta = (ClampMin = "0.0"))
	float DownwindArcRangeBonus = 0.15f;

	/** Global physical mass multiplier applied to braced formations holding ground against charges. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Bracing", meta = (ClampMin = "0.25"))
	float GlobalBracingMassScale = 1.0f;

	/** Skill categories allowed during PreBattleDeployment (e.g. advisor stratagems). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Skills")
	FGameplayTagContainer PreBattleAllowedSkillCategories;

	/** Skill categories allowed during CombatActive. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Rules|Skills")
	FGameplayTagContainer CombatAllowedSkillCategories;

public:
	/** Evaluates whether a skill category is permitted under the specified battle phase. */
	UFUNCTION(BlueprintPure, Category = "WSF|Rules|Skills")
	bool IsSkillCategoryAllowedInPhase(EWSFBattlePhase Phase, const FGameplayTag& SkillCategoryTag) const;
};

/**
 * Initial squad spawn descriptor passed from campaign/scenario setup into battle initialization.
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFSquadSpawnSnapshot
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	FWSFSquadId SquadId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	FWSFFactionId FactionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	FName TroopRowName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup", meta = (ClampMin = "1"))
	int32 InitialSoldierCount = 60;

	UPROPERTY(EditAnywhere, Category = "WSF|Battle|Setup")
	FVector2f DeployOffset2D = FVector2f::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Setup")
	float InitialFacingYaw = 0.0f;
};

/**
 * Self-contained deterministic initialization payload for launching a tactical battle.
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBattleInitContext
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	int32 RandomSeed = 12345;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFFactionId LeftSideFactionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFFactionId RightSideFactionId;

	/** Locked battle environment state (FixedTimeOfDay, weather, wind vector). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	FWSFBattleEnvironmentState Environment;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TArray<FWSFHeroInstance> ParticipatingHeroes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TArray<FWSFSquadSpawnSnapshot> ParticipatingSquads;

	/** Optional policy override; falls back to project/mode default rule config if null. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TObjectPtr<UWSFBattleRuleConfig> RuleConfigOverride = nullptr;

	/** Indexed terrain palette referenced by compact uint8 terrain indices on grid cells. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init")
	TArray<TObjectPtr<UWSFTerrainProfile>> TerrainPalette;

	/** 入战时的大地图累计时段数。武将属性在此刻取快照，不与战斗逻辑帧混算。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Init", meta = (ClampMin = "0"))
	int64 CampaignTick = 0;

	/** 宿主在入战前解析装备技能。独立仿真也可直接传入内存资产，无需依赖资产管理器。 */
	UPROPERTY(Transient)
	TMap<FPrimaryAssetId, TObjectPtr<UWSFSkillDataAsset>> ResolvedSkills;
};

/**
 * Post-battle casualty and rout summary for a single participating squad.
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFSquadBattleOutcome
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	FWSFSquadId SquadId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0"))
	int32 SurvivingCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0"))
	int32 KilledCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0"))
	int32 CapturedCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	bool bRouted = false;
};

/** 终局原因与胜方分别记录。双方同时失去战力不等于耗尽战斗时间。 */
UENUM(BlueprintType)
enum class EWSFBattleEndReason : uint8
{
	None,
	Timeout,
	MutualDefeat,
	Elimination,
	Rout,
	PursuitEnded
};

/** 交给战略层或宿主场景的最终结算快照。 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBattleResult
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	FWSFFactionId WinnerFactionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	bool bIsDrawTimeout = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result", meta = (ClampMin = "0.0"))
	float ElapsedBattleSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	TArray<FWSFSquadBattleOutcome> SquadOutcomes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Battle|Result")
	TArray<FWSFHeroId> CapturedHeroCandidates;

	/** bIsDrawTimeout 仅为旧接口保留，只有 Timeout 会置位。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Battle|Result")
	EWSFBattleEndReason EndReason = EWSFBattleEndReason::None;
};
