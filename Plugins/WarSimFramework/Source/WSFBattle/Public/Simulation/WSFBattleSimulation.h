// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AI/WSFBattleAIDirector.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Navigation/WSFFlowField25D.h"
#include "Misc/TVariant.h"
#include "Skills/WSFSkillDataAsset.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "Templates/UniquePtr.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectKey.h"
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
	/** 在场且存活的单位参与索敌、碰撞和绘制。撤出与阵亡均离场，结算时单独统计撤出者。 */
	TArray<uint8> bAlive;
	TArray<uint8> bWithdrawn;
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

	/** 仿真内部索引，指向同移动类型、同坡度上限共享的导航数据。 */
	int32 NavigationGroup = 0;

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

	/** 与军团共用同一轮视野快照，避免流场继续追踪消失的武将。 */
	bool bVisibleToEnemy = false;

	/** 武将独立于所属军团行军，按自身碰撞半径选择流场。 */
	int32 NavigationGroup = 0;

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

/** 施放时只复制有效关键帧。后续编辑资产或重新排序不能改变已经排队的效果。 */
struct FWSFSkillKeySnapshot
{
	using FValue = TVariant<FWSFSkillFeelTrackKey, FWSFSkillEnvironmentTrackKey, FWSFSkillHitboxTrackKey, FWSFSkillAnimTrackKey>;
	float TimeSeconds;
	FValue Value;

	template <typename TKey>
	explicit FWSFSkillKeySnapshot(const TKey& Key)
		: TimeSeconds(Key.TimeSeconds), Value(TInPlaceType<TKey>(), Key)
	{
	}
};

/** 单次施放持有独立游标。相邻逻辑步不重复扫描已执行的关键帧。 */
struct WSFBATTLE_API FWSFActiveSkillExecution
{
	TObjectPtr<const UWSFSkillDataAsset> SkillAsset = nullptr;
	int32 CasterHeroRuntimeIndex = INDEX_NONE;
	FWSFFactionId CasterFactionId;
	FVector2f OriginPos2D = FVector2f::ZeroVector;
	FVector2f TargetPos2D = FVector2f::ZeroVector;
	FVector2f AimDir2D = FVector2f(1.0f, 0.0f);
	TArray<FWSFSkillKeySnapshot, TInlineAllocator<4>> OrderedKeys;
	int32 NextKey = 0;
	float Duration = 0.0f;
	/** 连续等长逻辑步按帧计数。切换步长时保留前一段时间，支持宿主调整固定步长。 */
	int64 ElapsedSteps = 0;
	float StepSeconds = 0.0f;
	double SegmentStartSeconds = 0.0;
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

	/** 阵营非法或显式句柄重复时拒绝整次初始化，保留原战局。无参战者的空场景可用于环境预览。 */
	bool InitializeBattle(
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
	/** 仅查询阶段和类别，供沙盒筛选按钮。资源、冷却及次数在 CanCastHeroSkill 中另行判断。 */
	bool IsSkillAllowedInPhase(const UWSFSkillDataAsset& Skill, EWSFBattlePhase Phase) const;

	/** 动画通知只携带表现数据，按逻辑帧同步派发，不参与仿真判定。 */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FSkillAnimation, FWSFHeroId, const FWSFSkillAnimTrackKey&);
	FSkillAnimation OnSkillAnimation;

	/** 处理器由宿主在开战前按结构类型注册。每次成功施放按载荷数组顺序调用一次，禁止递归施放。 */
	using FPayloadHandler = void (*)(FWSFBattleSimulation&, FWSFHeroId, FVector2f, const FInstancedStruct&);
	void RegisterSkillPayloadHandler(const UScriptStruct* Type, FPayloadHandler Handler);

	bool CanCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FString* OutFailReason = nullptr) const;
	bool TryCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FVector2f TargetWorldPos2D, FString* OutFailReason = nullptr);

	/** 在旧场中为受影响单位预留合法退出点。任一单位无路可退时整次放置不生效。 */
	bool TryPlaceObstacle(const FWSFObstacleShape25D& Candidate);

	// 局内操作由技能、场景初始化和开发调试共用。
	void SandboxSetTimeOfDayNormalized(float NewTimeOfDayNormalized);
	void SandboxSetWeatherAndWind(FGameplayTag WeatherTag, FVector2f WindDir, float WindStrength, float Wetness, float Coldness);
	FWSFSquadId SpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& TroopRow);
	void ApplySurfaceElementCircle(FVector2f Center2D, float Radius, EWSFBuiltinElementType Element, int32 DurationTicks,
		FGameplayTag SourceTag = FGameplayTag());
	void DeformTerrainCircle(FVector2f Center2D, float Radius, float HeightDelta);
	void BreachObstacleRect(FVector2f WorldMin, FVector2f WorldMax);

	// 兼容已有宿主的沙盒入口。正式仿真、技能与新版调试面板统一调用上方的领域接口。
	FWSFSquadId SandboxSpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& Row)
	{
		return SpawnSquad(Snapshot, Row);
	}
	void SandboxApplySurfaceElementCircle(FVector2f Center, float Radius, EWSFBuiltinElementType Element, int32 Ticks)
	{
		ApplySurfaceElementCircle(Center, Radius, Element, Ticks);
	}
	void SandboxDeformTerrainCircle(FVector2f Center, float Radius, float Delta) { DeformTerrainCircle(Center, Radius, Delta); }
	void SandboxBreachObstacleRect(FVector2f Min, FVector2f Max) { BreachObstacleRect(Min, Max); }

	// 供表现、调试工具与自动化测试读取的战场状态。
	EWSFBattlePhase GetPhase() const { return CurrentPhase; }
	float GetElapsedCombatSeconds() const { return static_cast<float>(ElapsedCombatSeconds); }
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
		return EnvironmentSimulator.GetCellElement(BattleField.IsValidCell(CellX, CellY) ? BattleField.GetCellIndex(CellX, CellY) : INDEX_NONE);
	}
	FORCEINLINE const FWSFCellElementState& GetCellElement(FIntPoint CellCoord) const
	{
		return GetCellElement(CellCoord.X, CellCoord.Y);
	}
	FORCEINLINE FWSFCellElementState& GetCellElementMutable(int32 CellX, int32 CellY)
	{
		return EnvironmentSimulator.GetCellElementMutable(BattleField.IsValidCell(CellX, CellY) ? BattleField.GetCellIndex(CellX, CellY) : INDEX_NONE);
	}
	/** 夜战固定光源按格计算，移动火把按世界厘米计算。战斗、地表和调试层读取同一份光照。 */
	static constexpr float StaticLightRadiusCells = 6.0f;
	static constexpr float TorchRadiusCm = 520.0f;
	float GetCellLight(int32 CellIndex) const
	{
		return CellLight.IsValidIndex(CellIndex) ? CellLight[CellIndex] : 0.0f;
	}
	bool IsWorldPosIlluminated(FVector2f WorldPos2D, float LightSourceRadiusCells = StaticLightRadiusCells) const;
	/** 阵营共享视野供军团决策、模型和铭牌使用。单兵发射时还要检查自身的视距与烟雾。 */
	bool IsPositionVisibleToFaction(FVector2f Position, FWSFFactionId Observer) const;
	/** 白昼光照与能见度分开计算。晴天不设上限，雾天按规则表缩短视距。 */
	bool IsDayVisionLimited() const { return !Environment.IsNightBattle() && Environment.GlobalVisionMultiplier < 1.0f; }
	float GetDayVisionRadius() const
	{
		const float Base = ActiveRuleConfig ? ActiveRuleConfig->DayVisionRadius : 3000.0f;
		return FMath::Max(1.0f, Base) * FMath::Clamp(Environment.GlobalVisionMultiplier, 0.05f, 1.0f);
	}

	/** 无军团编制的主将保留独立近身夜视，但不向周围发光。 */
	float GetHeroNightVisionRadius() const { return 900.0f * FMath::Max(0.1f, Environment.GlobalVisionMultiplier); }
	float GetNightVisionRadius(const FWSFSquadRuntime& Squad) const
	{
		return Squad.NightVisionRadius * FMath::Max(0.1f, Environment.GlobalVisionMultiplier);
	}
	const TArray<TObjectPtr<UWSFTerrainProfile>>& GetTerrainPalette() const { return TerrainPalette; }
	const UWSFBattleRuleConfig* GetRuleConfig() const { return ActiveRuleConfig; }
	UWSFBattleRuleConfig* GetRuleConfigMutable() { return ActiveRuleConfig; }

	const FWSFUnitSoA& GetUnits() const { return Units; }
	const TArray<FWSFSquadRuntime>& GetSquads() const { return Squads; }
	const TArray<FWSFHeroBattleRuntime>& GetHeroes() const { return Heroes; }
	const TArray<FWSFProjectileInstance>& GetProjectiles() const { return Projectiles; }
	const TArray<FWSFActiveSkillExecution>& GetActiveSkills() const { return ActiveSkills; }
	/** 调试层按所选军团读取实际通行组，未选中时展示左侧默认流场。 */
	const FWSFFlowField25D& GetSquadFlowField(FWSFSquadId Id) const;
	const FWSFFlowField25D& GetLeftToRightFlowField() const { return NavigationGroups[0].ToRight; }
	const FWSFFlowField25D& GetRightToLeftFlowField() const { return NavigationGroups[0].ToLeft; }
	const FWSFBattleFeelFeedback& GetFeelFeedback() const { return FeelFeedback; }
	const FWSFBattleResult& GetSettlementResult() const { return FinalResult; }

	FWSFFactionId GetLeftFactionId() const { return LeftFactionId; }
	FWSFFactionId GetRightFactionId() const { return RightFactionId; }
	EWSFMacroCommandType GetFactionMacroCommand(FWSFFactionId FactionId) const;
	float GetFactionCommandCooldown(FWSFFactionId FactionId) const;
	/** 初始快照中相交的单位对数。允许宿主诊断旧场景，不静默移动预设单位。 */
	int32 GetInitialOverlapCount() const { return InitialOverlapCount; }

	int32 GetTotalAliveSoldiers(FWSFFactionId FactionId) const;

	void AnnounceBanner(const FText& Message, float DurationSeconds = 2.8f);

private:
	/** 同一兵种使用相同碰撞半径，整队提交前还须检查候选槽位之间的距离。 */
	static bool HasSlotOverlap(const TArray<FVector2f>& Positions, float Radius);
	bool CanOccupySlot(FVector2f Position, const FWSFMovementBodySpec& Body, int32 MovingSquad = INDEX_NONE);
	int32 CountSurroundingEnemies(int32 HeroUnitIndex);
	bool TryDeploySquad(FWSFSquadRuntime& Squad, FVector2f Anchor, EWSFFormationType Formation);

	// --- Sub-Pipeline 1: Environment Bridge (Simulation/WSFBattleSimulation.cpp) ---
	void StepEnvironmentAutomata(float EnvDt);
	void ResolveReactionEvents();
	void ApplyEnvironmentImpact(int32 UnitIdx, float Damage, float MoraleLoss);
	void RefreshVisibility(bool bForce = false);

	// --- Sub-Pipeline 2: Skill Timelines (Skills/WSFBattleSkillExecutor.cpp) ---
	/** 首次结算包含零时刻，后续只消费上次终点之后尚未执行的关键帧。 */
	void AdvanceSkillTimeline(FWSFActiveSkillExecution& Exec, float DeltaSeconds);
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
	void BuildSettlementResult(FWSFFactionId WinnerId, EWSFBattleEndReason Reason);

private:
	EWSFBattlePhase CurrentPhase = EWSFBattlePhase::None;
	FWSFFactionId LeftFactionId;
	FWSFFactionId RightFactionId;

	FWSFDeterministicRng RandomStream;
	/** 火势蔓延单独取样，避免战斗索敌次数改变天气演进的随机序列。 */
	FWSFDeterministicRng EnvironmentRandomStream;
	FWSFBattleField25D BattleField;
	FWSFObstacleField25D ObstacleField;
	FWSFBattleEnvironmentState Environment;
	FWSFEnvironmentSimulator EnvironmentSimulator;
	// 光照快照仅在地表光源或存活持炬者位置变化时重绘。两个数组在逻辑帧间复用。
	TArray<float> CellLight;
	TArray<FVector2f> TorchPositions;
	uint32 LightTerrainRevision = 0;
	uint32 CachedLightSourceRevision = 0;

	/** 同一批次每格最多一条即时反应，沿用地表遍历顺序，按格号二分查找。 */
	TArray<FWSFElementReactionEvent> ReactionEvents;
	bool bLightGridAtNight = false;
	bool bInFixedTick = false;
	TUniquePtr<IWSFBattleAIDirector> OpponentAIDirector;

	TObjectPtr<UWSFBattleRuleConfig> ActiveRuleConfig = nullptr;
	TObjectPtr<const UWSFElementReactionMatrix> ReactionMatrix = nullptr;
	TArray<TObjectPtr<UWSFTerrainProfile>> TerrainPalette;

	FWSFUnitSoA Units;
	TArray<FWSFSquadRuntime> Squads;
	TArray<FWSFHeroBattleRuntime> Heroes;
	TArray<FWSFProjectileInstance> Projectiles;
	TMap<FObjectKey, FPayloadHandler> PayloadHandlers;
	bool bDispatchingSkill = false;
	TArray<FWSFActiveSkillExecution> ActiveSkills;

	FWSFSpatialHash2D SpatialHash;
	int32 InitialOverlapCount = 0;
	/** 按首次出现顺序分组。只持有数组，查询时才构造视图，避免重建后留下悬垂引用。 */
	struct FNavigationGroup
	{
		FGameplayTag MoveType;
		float MaxClimb = 150.0f;
		/** 与实体最终写入的半径完全一致。零半径仅用于默认调试流场。 */
		float Radius = 0.0f;
		TArray<float> PaletteCosts;
		FWSFFlowField25D ToRight;
		FWSFFlowField25D ToLeft;
		const FWSFFlowField25D& Flow(bool bLeft) const { return bLeft ? ToRight : ToLeft; }
	};
	TArray<FNavigationGroup> NavigationGroups;
	TArray<float> PaletteClimbScales;
	int32 RegisterNavigationGroup(FGameplayTag MoveType, float MaxClimb, float Radius);
	void RefreshNavigationCosts();
	FWSFNavTerrainCostProfile GetNavigationCosts(int32 GroupIndex) const;
	FWSFMovementBodySpec GetMovementBody(int32 UnitIdx, FWSFNavTerrainCostProfile& Costs) const;
	TArray<int32> QueryNeighborScratch;
	/** 本帧主动位移裁剪后的圆心，只有被推挤改变的单位才需要再次扫掠。 */
	TArray<FVector2f> BeforePushPositions;

	EWSFMacroCommandType LeftMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	EWSFMacroCommandType RightMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;
	float LeftCommandCooldown = 0.0f;
	float RightCommandCooldown = 0.0f;

	// 双精度累积以避免 30Hz 单精度步长在 2700 帧时仍未达到 90 秒。
	double ElapsedCombatSeconds = 0.0;
	double PursuitElapsedSeconds = 0.0;
	float EnvironmentStepAccumulator = 0.0f;
	float FlowFieldRefreshAccumulator = 0.0f;
	bool bFlowFieldsDirty = true;
	uint32 TerrainRenderRevision = 1;
	int32 NextDynamicSquadSerial = 1000;

	FWSFBattleFeelFeedback FeelFeedback;
	FWSFBattleResult FinalResult;
};
