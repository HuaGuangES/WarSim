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
#include "Organization/WSFGroupDefinition.h"
#include "Simulation/WSFBattleRoster.h"
#include "Simulation/WSFCombatTrace.h"
#include "Simulation/WSFSkillExecution.h"
#include "Simulation/WSFSquadMarch.h"
#include "Skills/WSFSkillDataAsset.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "Templates/UniquePtr.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFSurfaceBlend.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectKey.h"
#include "WSFBattleContracts.h"
#include "WSFEnvironmentSimulator.h"
#include "WSFEnvironmentTypes.h"
#include "WSFBattleSimulation.generated.h"

/**
 * @file WSFBattleSimulation.h
 * @brief 固定步战局的生命周期、操作与只读查询。旧入口继续汇总各数据头。
 */

/**
 * 瞬时表现反馈。由逻辑事件写入，表现层按未缩放时间衰减，避免变速延长提示与镜头效果。
 */
USTRUCT(BlueprintType)
struct WSFBATTLE_API FWSFBattleFeelFeedback
{
	GENERATED_BODY()

	/** 顿帧剩余时间（秒）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float HitStopRemainingSeconds = 0.0f;

	/** 环境压暗效果的混合权重。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float EnvironmentDimmingWeight = 0.0f;

	/** 技能演出叠加的镜头缩放偏移。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float CameraZoomDelta = 0.0f;

	/** 当前镜头震动强度。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float CameraShakeIntensity = 0.0f;

	/** 最近一次横幅公告的本地化文本。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	FText LastBannerAnnouncement;

	/** 当前公告的剩余展示时间（秒）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Feel")
	float BannerAnnouncementRemainingSeconds = 0.0f;
};

/**
 * 战术单局的固定步长仿真入口，默认每秒推进 30 个逻辑帧。
 * 每步先保存插值起点，再按阶段推进技能、环境、军团决策、移动与战斗，最后判定终局。
 * 仿真独立于世界帧运行。规则、地表和技能资产通过 FGCObject 保持引用，直至战局释放。
 */
class WSFBATTLE_API FWSFBattleSimulation : public FGCObject
{
public:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FWSFBattleLocalNavigationTest;
	/** 仅供自动化对照串并行路径和观测工作量。每个实例独立，正式构建没有开关、计数或测试分支。 */
	struct FTestProbe
	{
		bool bForceSerialFlow = false;
		bool bForceFullFlow = false;
		int64 NeighborVisits = 0;
		int64 PathRebuilds = 0;
		int64 ScratchGrowth = 0;
		int64 FlowPairs = 0;
		int64 FlowDirections = 0;
		// 仅测试侧累计游戏线程的墙钟时间，绝不作为仿真输入。
		double LastWorldStepMs = 0;
		double FollowSeconds = 0, FlowSeconds = 0, MarchSeconds = 0, EscapeSeconds = 0, PushSeconds = 0, CombatSeconds = 0;
		int64 CoverAssignments = 0;
	};
	mutable FTestProbe TestProbe;
	/** 供逐步指纹区分初始默认态与显式下达的同名军令。 */
	uint8 GetIssuedCommandMask() const { return uint8(bLeftCommandIssued) | (uint8(bRightCommandIssued) << 1); }
#endif
	FWSFBattleSimulation();
	virtual ~FWSFBattleSimulation() override = default;

	FWSFBattleSimulation(const FWSFBattleSimulation&) = delete;
	FWSFBattleSimulation& operator=(const FWSFBattleSimulation&) = delete;

	// 向垃圾回收器上报纯 C++ 战局持有的资产，避免长局中途失效。
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FWSFBattleSimulation"); }

	/** 阵营非法或显式句柄重复时拒绝整次初始化，保留原战局。无参战者的空场景可用于环境预览。 */
	bool InitializeBattle(
		const FWSFBattleInitContext& InContext,
		const FWSFBattleField25D& InField,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable,
		const UWSFElementReactionMatrix* InReactionMatrix = nullptr);

	/** 替换对手的决策策略，传入空指针可关闭自动指挥。 */
	void SetOpponentAIDirector(TUniquePtr<IWSFBattleAIDirector> InAIDirector);

	/** 本局临时接管对手的全军指令，不替换项目安装的决策器，也不暂停单兵索敌与行为。 */
	void SetOpponentOrdersEnabled(bool bEnabled) { bOpponentOrdersEnabled = bEnabled; }
	bool AreOpponentOrdersEnabled() const { return bOpponentOrdersEnabled; }

	/** 请求从布阵切换到交战阶段，返回是否成功切换。 */
	bool StartCombat();

	/** 独立仿真推进一个逻辑步，接受有限正秒数，单次至多 60 秒。受管实例只接受世界时钟或暂停单步。 */
	void StepFixedTick(float FixedDt);

	/** 按未缩放的真实时间衰减顿帧、公告与受击闪烁。 */
	void TickPresentationDecay(float RealUnscaledDt);

	/** 环境准备或布阵时移动军团，整队通过部署校验后才提交。 */
	bool SetSquadDeploymentPosition(FWSFSquadId SquadId, FVector2f NewWorldPos2D);

	/** 布阵与交战均可整队移动。默认精确校验全队落点。显式允许调整时才就近集结，交战到位后交还自主决策。 */
	// Facing 为可选的世界偏航弧度，范围 [-π, π]。指定时不允许退回原方向。
	bool RequestSquadMarch(FWSFSquadId Id, FVector2f Goal, FString* OutFailReason = nullptr, bool bAllowAdjustment = false, TOptional<float> Facing = {});

	/** 多支同阵营独立军团围绕同一位置集结。按实际阵型宽度分配终点，任一军团无法落位则保留全部旧令。 */
	bool RequestSquadsMarch(TConstArrayView<FWSFSquadId> Ids, FVector2f Goal, FString* OutFailReason = nullptr, TOptional<float> Facing = {});

	/** 布阵时保留到达快照，战时到达快照仅保留到下一步。返回值仅供即时读取，重新下令、换阵或切换阶段后需重新查询。 */
	const FWSFSquadMarch* GetSquadMarch(FWSFSquadId Id) const;

	/** 场景在没有行军状态变化时可直接跳过逐队采样。 */
	bool HasMarchOrders() const { return !MarchOrders.IsEmpty(); }

	/** 无当前军令或通行条件变化后，调试层应等待重规划完成再展示行军流场。 */
	bool IsSquadMarchDirty(FWSFSquadId Id) const;

	/** 取消军令。布阵时在当前重心停下，交战时下一步恢复自主行动。 */
	bool CancelSquadMarch(FWSFSquadId Id);

	/** 布阵编辑完成后即时同步导航和视野，适用于暂停期间的一批地形或障碍变更。不消耗逻辑帧。 */
	bool RefreshDeploymentMarches();

	/** 查询指定军团是否有在场成员接近可见敌军。隔墙或隔崖不算接敌，距离单位为厘米。 */
	bool HasEnemyContact(FWSFSquadId Id, float Distance);

	/** 仅按指定障碍的物理通道和高度区间检查占用。周围地形或其他障碍不会导致误判。 */
	bool IsDeploymentObstacleOccupied(FWSFObstacleId ObstacleId) const;

	/** 布阵或交战时在逻辑步之间切换阻挡。bEnabled 为真表示启用阻挡，占用时拒绝启用。
	 *  重复设置当前值视为成功。实际切换后立即刷新路线与视野，固定步和技能派发期间拒绝请求。 */
	bool SetDeploymentObstacleEnabled(FWSFObstacleId ObstacleId, bool bEnabled, FString* OutFailReason = nullptr);

	/** 先同步通行数据，再构造独立预览。成功不代表已下令，失败保留原批次。 */
	bool PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March);

	/** 只读调用无法重建脏缓存，通行条件有变化时拒绝使用旧快照。 */
	bool PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March) const;

	/**
	 * 同一逻辑帧的行军军团一并提交，未下令单位仍参与碰撞。世界托管或战局持令期间拒绝手动步进。
	 * 复用交战阶段的地表、坡度、速度、几何裁剪及推挤，不触发索敌、冲撞伤害或战斗计时。
	 */
	bool StepDeploymentMarch(TArrayView<FWSFSquadMarch> Marches, float FixedDt);

	/** 切换军团阵型，布阵阶段同时校验新槽位能否容纳所有成员。 */
	bool SetSquadFormation(FWSFSquadId SquadId, EWSFFormationType NewFormation);

	/** 向指定阵营下达军令，bIgnoreCooldown 允许调用方跳过冷却检查。 */
	bool IssueMacroCommand(FWSFFactionId FactionId, EWSFMacroCommandType Command, bool bIgnoreCooldown = false);

	/** 仅查询阶段和类别，供沙盒筛选按钮。资源、冷却及次数在 CanCastHeroSkill 中另行判断。 */
	bool IsSkillAllowedInPhase(const UWSFSkillDataAsset& Skill, EWSFBattlePhase Phase) const;

	/** 动画通知只携带表现数据，按逻辑帧同步派发，不参与仿真判定。 */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FSkillAnimation, FWSFHeroId, const FWSFSkillAnimTrackKey&);
	FSkillAnimation OnSkillAnimation;

	DECLARE_MULTICAST_DELEGATE_OneParam(FSkillMomentSignal, const FWSFSkillMoment&);
	FSkillMomentSignal OnSkillMoment;

	/** 处理器由宿主在开战前按结构类型注册。每次成功施放按载荷数组顺序调用一次，禁止递归施放。 */
	using FPayloadHandler = void (*)(FWSFBattleSimulation&, FWSFHeroId, FVector2f, const FInstancedStruct&);

	/** 按载荷结构类型登记技能扩展处理器。 */
	void RegisterSkillPayloadHandler(const UScriptStruct* Type, FPayloadHandler Handler);

	/** 检查指定技能槽位能否施放，可选返回失败原因。 */
	bool CanCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FString* OutFailReason = nullptr) const;

	/** 向指定世界坐标施放技能，返回本次请求是否成功。 */
	bool TryCastHeroSkill(
		FWSFHeroId HeroId,
		int32 SkillSlotIndex,
		FVector2f TargetWorldPos2D,
		FString* OutFailReason = nullptr);

	/** 在旧场中为受影响单位预留合法退出点。任一单位无路可退时整次放置不生效。 */
	bool TryPlaceObstacle(const FWSFObstacleShape25D& Candidate);

	/** 调试时修改归一化时刻，常规战局沿用入战时刻。 */
	void SandboxSetTimeOfDayNormalized(float NewTimeOfDayNormalized);

	/** 更新天气标签、风向、风力及湿冷参数。 */
	void SandboxSetWeatherAndWind(
		FGameplayTag WeatherTag,
		FVector2f WindDir,
		float WindStrength,
		float Wetness,
		float Coldness);

	/** 按快照追加军团，失败时返回无效句柄。 */
	FWSFSquadId SpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& TroopRow);

	/**
	 * 在两个逻辑步之间调整原军团的在场人数。正数从队员身边增援，负数从编制末尾依次结算无击杀归属的阵亡。
	 * 保留现任领袖和至少一名在场成员。整批增援需通过阵型、行军目标及入场净空检查，失败时不消耗随机数。
	 */
	bool ChangeSquadStrength(FWSFSquadId Id, int32 Delta, FString& OutError);

	/** 在圆形区域施加地表元素，持续时间以环境更新步数计。 */
	void ApplySurfaceElementCircle(FVector2f Center2D, float Radius, EWSFBuiltinElementType Element, int32 DurationTicks,
		FGameplayTag SourceTag = FGameplayTag());

	/** 按圆形范围修改地表高度，半径与高差均以厘米计。 */
	void DeformTerrainCircle(FVector2f Center2D, float Radius, float HeightDelta);

	/** 连续施加同一形变笔刷，按输入顺序累加高度，整批只更新一次坡度屏障与表现版本。 */
	bool DeformTerrainCircles(TConstArrayView<FVector2f> Centers, float Radius, float HeightDelta);

	/** 在战斗逻辑步之间施加无攻击者的局部重击。共用弹丸破冰与落水判定，死亡归为环境伤亡。 */
	bool ShatterIceCircle(FVector2f Center, float Radius);

	/** 处理世界坐标矩形内可被移除的障碍。 */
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

	void SandboxDeformTerrainCircle(FVector2f Center, float Radius, float Delta)
	{
		DeformTerrainCircle(Center, Radius, Delta);
	}

	void SandboxBreachObstacleRect(FVector2f Min, FVector2f Max)
	{
		BreachObstacleRect(Min, Max);
	}

	/** 读取当前战局阶段，供宿主选择可用操作。 */
	EWSFBattlePhase GetPhase() const { return CurrentPhase; }

	/** 读取正式交战用时（秒），不含布阵与追击。 */
	float GetElapsedCombatSeconds() const { return static_cast<float>(ElapsedCombatSeconds); }

	/** 交战与追击分别返回本阶段剩余秒数，不限时返回 -1，结算后返回零。 */
	float GetRemainingCombatSeconds() const;

	/** 只读访问当前高度场，不触发地形刷新。 */
	const FWSFBattleField25D& GetBattleField() const { return BattleField; }

	/**
	 * 可集中修改格高或主地表编号，配方与索引表由装配器维护。每批修改须重新取得引用。
	 * 最迟在下一有效逻辑步同步障碍和坡度屏障。改号的混合格切为指定的纯地表。
	 */
	FWSFBattleField25D& GetBattleFieldMutable()
	{
		++TerrainRenderRevision;
		++GroundHeightRevision;
		bFlowFieldsDirty = true;
		bTerrainGeometryDirty = true;
		bCheckSurfaceChanges = !BattleField.SurfaceKeys.IsEmpty();
		return BattleField;
	}

	/** 只读访问当前障碍场，不改变流场状态。 */
	const FWSFObstacleField25D& GetObstacleField() const { return ObstacleField; }

	/** 场景在部署时登记可燃障碍。本局只保留世代句柄，已被移除的旧句柄不会误伤后来的对象。 */
	void SetCombustibleObstacles(TArray<FWSFObstacleId>&& Handles) { CombustibleObstacles = MoveTemp(Handles); }

	/** 获取可写障碍场时同步使地形表现与流场缓存失效。 */
	FWSFObstacleField25D& GetObstacleFieldMutable()
	{
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		return ObstacleField;
	}

	/** 返回地形表现修订号，供宿主判断是否需要更新网格。 */
	uint32 GetTerrainRenderRevision() const { return TerrainRenderRevision; }

	/** 只跟踪逻辑高度场写入。水深、火焰和障碍变化不应让地面附着物重新采高。 */
	uint32 GetGroundHeightRevision() const { return GroundHeightRevision; }

	/** 表现缓存用的可见性快照序号。暂停中修改照明也会递增，不参与战斗规则或复演校验。 */
	uint64 GetVisibilityRevision() const { return VisibilityRevision; }

	/** 读取本局昼夜、风场及能见度快照。 */
	const FWSFBattleEnvironmentState& GetEnvironment() const { return Environment; }

	/** 访问本局环境求解器，供宿主配置求解参数。 */
	FWSFEnvironmentSimulator& GetEnvironmentSimulator() { return EnvironmentSimulator; }

	/** 查询环境求解结果，保持求解器状态不变。 */
	const FWSFEnvironmentSimulator& GetEnvironmentSimulator() const { return EnvironmentSimulator; }

	/** 按世界平面坐标采样当前表面高度（厘米）。 */
	FORCEINLINE float SampleSurfaceHeight(FVector2f WorldPos2D) const
	{
		return EnvironmentSimulator.SampleSurfaceHeight(BattleField, WorldPos2D);
	}

	/** 查询指定格对地面移动的阻挡状态。 */
	bool IsCellBlockedForGround(int32 CellX, int32 CellY) const;

	/** 按格坐标读取地表元素，越界时交由环境层处理无效索引。 */
	FORCEINLINE const FWSFCellElementState& GetCellElement(int32 CellX, int32 CellY) const
	{
		return EnvironmentSimulator.GetCellElement(
			BattleField.IsValidCell(CellX, CellY) ? BattleField.GetCellIndex(CellX, CellY) : INDEX_NONE);
	}

	/** 使用二维格坐标读取同一份地表状态。 */
	FORCEINLINE const FWSFCellElementState& GetCellElement(FIntPoint CellCoord) const
	{
		return GetCellElement(CellCoord.X, CellCoord.Y);
	}

	/** 取得指定格的可写元素状态，越界时沿用环境求解器的无效格约定。 */
	FORCEINLINE FWSFCellElementState& GetCellElementMutable(int32 CellX, int32 CellY)
	{
		return EnvironmentSimulator.GetCellElementMutable(
			BattleField.IsValidCell(CellX, CellY) ? BattleField.GetCellIndex(CellX, CellY) : INDEX_NONE);
	}

	/** 夜战固定光源按格计算，移动火把按世界厘米计算。战斗、地表和调试层读取同一份光照。 */
	static constexpr float StaticLightRadiusCells = 6.0f;
	static constexpr float TorchRadiusCm = 520.0f;

	/** 按格索引查询光照强度，越界返回零。 */
	float GetCellLight(int32 CellIndex) const
	{
		return CellLight.IsValidIndex(CellIndex) ? CellLight[CellIndex] : 0.0f;
	}

	/** 判断指定位置是否受光，固定光源的搜索半径以格计。 */
	bool IsWorldPosIlluminated(FVector2f WorldPos2D, float LightSourceRadiusCells = StaticLightRadiusCells) const;

	/** 阵营共享视野供军团决策、模型和铭牌使用。单兵发射时还要检查自身的视距与烟雾。 */
	bool IsPositionVisibleToFaction(FVector2f Position, FWSFFactionId Observer) const;

	/** 两个存活单位间的个人视线。传入本局单位数组下标，布阵与交战均可查询。
	 *  只考虑光照、天气、浓烟和视野障碍，武器射程、发射扇区与弹道碰撞独立判定。 */
	bool HasUnitSight(int32 Observer, int32 Target) const;

	/** 白昼光照与能见度分开计算。晴天不设上限，雾天按规则表缩短视距。 */
	bool IsDayVisionLimited() const { return !Environment.IsNightBattle() && Environment.GlobalVisionMultiplier < 1.0f; }

	/** 返回受天气修正的白昼视距（厘米），仅在白昼视野受限时使用。 */
	float GetDayVisionRadius() const
	{
		const float Base = ActiveRuleConfig ? ActiveRuleConfig->DayVisionRadius : 3000.0f;
		return FMath::Max(1.0f, Base) * FMath::Clamp(Environment.GlobalVisionMultiplier, 0.05f, 1.0f);
	}

	/** 无军团编制的主将保留独立近身夜视，但不向周围发光。 */
	float GetHeroNightVisionRadius() const { return 900.0f * FMath::Max(0.1f, Environment.GlobalVisionMultiplier); }

	/** 按军团基础夜视范围和当前天气计算近身视距（厘米）。 */
	float GetNightVisionRadius(const FWSFSquadRuntime& Squad) const
	{
		return Squad.NightVisionRadius * FMath::Max(0.1f, Environment.GlobalVisionMultiplier);
	}

	/** 读取与地形格索引对应的配置表。 */
	const TArray<TObjectPtr<UWSFTerrainProfile>>& GetTerrainPalette() const { return TerrainPalette; }

	/** 纯地表沿用原配置指针。混合地表由战局持有紧凑属性表，射线和单位不访问权重图。 */
	const FWSFSurfaceProperties* MixedProperties(int32 CellIndex) const
	{
		if (!BattleField.SurfaceKeys.IsValidIndex(CellIndex)) { return nullptr; }
		const int32 Index = int32(BattleField.SurfaceKeys[CellIndex]) - 256;
		return MixedSurfaces.IsValidIndex(Index) ? &MixedSurfaces[Index] : nullptr;
	}

	/** 读取本局规则，未配置时可能为空。 */
	const UWSFBattleRuleConfig* GetRuleConfig() const { return ActiveRuleConfig; }

	/** 供宿主调整当前规则资产，返回值与只读接口指向同一对象。 */
	UWSFBattleRuleConfig* GetRuleConfigMutable() { return ActiveRuleConfig; }

	/** 读取全部已分配槽位，遍历在场单位时须检查 bAlive。 */
	const FWSFUnitSoA& GetUnits() const { return Units; }

	/** 读取军团状态，顺序与单位的 SquadIndex 对应。 */
	const TArray<FWSFSquadRuntime>& GetSquads() const { return Squads; }

	/** 读取武将状态，顺序与单位的 HeroRuntimeIndex 对应。 */
	const TArray<FWSFHeroBattleRuntime>& GetHeroes() const { return Heroes; }

	/** 读取投射物位置快照，供表现层插值。 */
	const TArray<FWSFProjectileInstance>& GetProjectiles() const { return Projectiles; }

	/** 只保留一名观察对象最近一次出手。切人或关闭时清空，重开后编号与记录同时失效。 */
	void ObserveCombat(int32 Index)
	{
		if (CombatTrace.Source != Index)
		{
			CombatTrace = {};
			CombatTrace.Source = Units.bAlive.IsValidIndex(Index) ? Index : INDEX_NONE;
		}
	}
	const FWSFCombatTrace& GetCombatTrace() const { return CombatTrace; }

	/** 查看当前实际装备的武器。近战按身体边缘量距，投射物按中心量距。 */
	EWSFProjectileTrajectory GetUnitTrajectory(int32 Unit) const
	{
		return Units.bAlive.IsValidIndex(Unit) ? UnitTrajectory(Unit) : EWSFProjectileTrajectory::None;
	}
	float GetMinimumRange(int32 Unit) const
	{
		const auto* Mode = Units.bAlive.IsValidIndex(Unit) ? ActiveWeapon(Unit) : nullptr;
		return Mode ? Mode->MinimumRange : 0.0f;
	}

	/** 读取技能执行进度，调用方不持有跨帧的数组元素引用。 */
	const TArray<FWSFActiveSkillExecution>& GetActiveSkills() const { return ActiveSkills; }

	/** 地形、障碍或可见目标变化后，旧流场在下次重建前不能作为当前路径依据。 */
	bool AreFlowFieldsDirty() const { return bFlowFieldsDirty || bReviewFlowGoals; }

	/** 调试层按所选军团读取实际通行组，未选中时展示左侧默认流场。
	 * 大图首次请求某个方向会同步生成完整结果，返回的视图只在当前建场版本内有效。 */
	const FWSFFlowField25D& GetSquadFlowField(FWSFSquadId Id) const;

	/** 返回军团的移动体与通行代价视图。Costs 须比返回值存活更久，通行组刷新后应重新查询。 */
	FWSFMovementBodySpec GetSquadMovementBody(FWSFSquadId Id, FWSFNavTerrainCostProfile& Costs) const;

	/** 按单位选择通行参数。无效编号返回空移动体，通行组刷新后应重新取得 Costs 及其视图。 */
	FWSFMovementBodySpec GetMovementBody(int32 UnitIdx, FWSFNavTerrainCostProfile& Costs) const;

	/** 指定目标方向上的攻击距离（厘米）。仅远程计入相对高差和顺风修正，不含视野与遮挡判定。 */
	float GetAttackRangeAgainst(int32 UnitIndex, int32 TargetIndex) const;

	/** 读取默认通行组从左向右的调试流场。 */
	const FWSFFlowField25D& GetLeftToRightFlowField() const { return CompleteSideFlow(0, true); }

	/** 读取默认通行组从右向左的调试流场。 */
	const FWSFFlowField25D& GetRightToLeftFlowField() const { return CompleteSideFlow(0, false); }

	/** 获取当前顿帧、镜头与公告反馈。 */
	const FWSFBattleFeelFeedback& GetFeelFeedback() const { return FeelFeedback; }

	/** 读取战局结果，完整人员明细在结算阶段生成。 */
	const FWSFBattleResult& GetSettlementResult() const { return FinalResult; }

	/** 读取本局左侧阵营句柄。 */
	FWSFFactionId GetLeftFactionId() const { return LeftFactionId; }

	/** 读取本局右侧阵营句柄。 */
	FWSFFactionId GetRightFactionId() const { return RightFactionId; }

	/** 查询指定阵营当前执行的宏观军令。 */
	EWSFMacroCommandType GetFactionMacroCommand(FWSFFactionId FactionId) const;

	/** 查询指定阵营距离下次允许下令的剩余时间（秒）。 */
	float GetFactionCommandCooldown(FWSFFactionId FactionId) const;

	/** 初始快照中相交的单位对数。允许宿主诊断旧场景，不静默移动预设单位。 */
	int32 GetInitialOverlapCount() const { return InitialOverlapCount; }

	/** 统计指定阵营在场与已撤出的存活士兵总数，不含武将。 */
	int32 GetTotalAliveSoldiers(FWSFFactionId FactionId) const;

	/** 开局将资产编号解析到本局。所有军团和候选槽位通过检查后才提交整个编组。 */
	bool ConfigureGroup(const UWSFGroupDefinition& Definition, FString& OutError);

	/** 只在逻辑步之间交接。Member 为原编制下标，INDEX_NONE 主动解除领袖。 */
	bool SetGroupLeader(FWSFSquadId Squad, int32 Member);
	bool SetGroupHero(FWSFSquadId Squad, FWSFHeroId Hero);
	/** 校验新阵型和原军令，失败时保留原槽位、路线和行为状态。 */
	bool SetSquadLayout(FWSFSquadId Squad, UWSFFormationProfile* Formation, FString* OutError = nullptr);
	UWSFBehaviorProfile* GetSquadBehavior(FWSFSquadId Squad) const;
	UWSFFormationProfile* GetSquadLayout(FWSFSquadId Squad) const;

	/** 一次全队授权按原编制逐人检查。任一成员不能撤销时整条请求失败，不留下半队变更。 */
	bool ChangeCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability, EWSFCapabilityChange Change);
	bool IsCapabilityEnabled(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const;
	bool HasCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const;

	/** 返回编制成员的最新决策快照，不触发寻路、决策或缓存更新。 */
	bool GetTacticalStatus(FWSFSquadId Squad, int32 Member, FWSFTacticalStatus& Out) const;

	/** 读取该军团最近一次决策。未启用策略或受军令接管时策略名称为空。 */
	bool GetSquadTactic(FWSFSquadId Squad, FWSFTacticStatus& Out) const;

	/** 扩展表由仿真实例持有，跨该实例的会话复用。项目卸载处理器前须显式注销。 */
	FWSFBehaviorExtensions& GetBehaviorExtensions() { return BehaviorExtensions; }

	/** 更新表现层公告及其显示时长（秒）。 */
	void AnnounceBanner(const FText& Message, float DurationSeconds = 2.8f);

private:
	friend class UWSFBattleWorldSubsystem;

	/**
	 * 跨步保存的主敌。非负值为军团下标，-1 表示无目标，独立武将从 -2 向下编号。
	 * 武将下标只取自本局武将表，增援追加军团时既有键不变。单位下标和本轮观测槽号不可直接当作主敌。
	 */
	struct FTacticalEnemyKey
	{
		FTacticalEnemyKey() = default;
		static FTacticalEnemyKey FromSquad(int32 Index) { return FTacticalEnemyKey(Index); }
		static FTacticalEnemyKey FromHero(int32 Index) { return FTacticalEnemyKey(FirstHero - Index); }

		bool IsSet() const { return Encoded != INDEX_NONE; }
		bool IsHero() const { return Encoded <= FirstHero; }
		int32 SquadIndex() const { return Encoded >= 0 ? Encoded : INDEX_NONE; }
		int32 HeroIndex() const { return IsHero() ? FirstHero - Encoded : INDEX_NONE; }
		bool operator==(FTacticalEnemyKey Other) const { return Encoded == Other.Encoded; }
		bool operator!=(FTacticalEnemyKey Other) const { return Encoded != Other.Encoded; }

		/** 行军快照保留原有整数编码。票数与距离相同时按有符号值裁决，不能改用观测槽号。 */
		int32 MarchKey() const { return Encoded; }

	private:
		static constexpr int32 FirstHero = -2;
		explicit FTacticalEnemyKey(int32 Value) : Encoded(Value) {}
		int32 Encoded = INDEX_NONE;
	};

	/** 上层槽位与军团一一对应，所有索引在本局有效。资产引用通过 AddReferencedObjects 上报。 */
	struct FTacticalSquad
	{
		int32 Index = INDEX_NONE;
		FVector2f Offset = FVector2f::ZeroVector;
		TObjectPtr<UWSFFormationProfile> Formation;

		/** 同组的每支军团独立保存策略进度。领袖交接不改变其他编组的记忆。 */
		FWSFTacticStatus Tactic;

		/** 首次接敌后阵心不跟随个别追兵。集体推进和退避各自累计距离，策略切换不返还额度。 */
		FVector2f CombatAnchor = FVector2f::ZeroVector;
		FVector2f EscapeDirection = FVector2f::ZeroVector;
		float Advanced = 0.0f;
		int64 LastReformFrame = -1;
		/** 重整后正向哪个可见军团恢复推进。只维持本段推进，不跨目标或军令继承。 */
		int32 ReformTarget = INDEX_NONE;
		/** 最后进入接战范围的军团或独立武将。原目标已失去战力时允许恢复推进。 */
		FTacticalEnemyKey EngagedEnemy;
		/** 主敌只能由整队采样提交。换目标的时间按逻辑步计算，重开、改令、换帅后不继承。 */
		int64 PrimarySince = -1;
		float Retreated = 0.0f;
		bool bAnchored = false;
		bool bEngaged = false;
		bool bFallingBack = false;
		int32 Focus = INDEX_NONE;
		/** 零步长刷新可以重采事实，但不能挤掉下次固定步的阶段判定。 */
		int64 LastDecisionFrame = -3;
		int32 LastLeader = INDEX_NONE;
		bool bSuspended = true;
	};

	struct FTacticalGroup
	{
		/** 按上次采样的近战接触共享火力需求。固定候选数，避免全组成员两两匹配。 */
		struct FFireRequest
		{
			int32 Enemy = INDEX_NONE;
			int32 Weight = 0;
			int32 Reserved = 0;
		};
		TArray<FFireRequest, TInlineAllocator<4>> FireRequests;
		TArray<FTacticalSquad> Members;
		int32 Leader = INDEX_NONE;
		float Heading = 0.0f;

		/** 累积可见转角后才重排，消除领袖细微转向造成的反复换位。停转时再按最终朝向匹配。 */
		float LastSlotHeading = 0.0f;
		bool bMatchSlots = false;
		bool bTurning = false;
		float SeparationDistance = 0.0f;
		float RegroupDistance = 0.0f;
		float GuardRadius = 0.0f;
		int32 Threat = INDEX_NONE;

		/** 由全组共用的一次威胁采样确定，避免每名护卫分别向领袖做净空查询。 */
		bool bLeaderInMelee = false;
		bool bWait = false;
	};

	/** 移动与战斗各自在实际采用动作的位置写入。新逻辑步清零，暂停时修改配置不重复产生攻击。 */
	struct FTacticalExecution
	{
		int32 Target = INDEX_NONE;
		EWSFBehaviorMove Move = EWSFBehaviorMove::Hold;
		EWSFBehaviorAttack Attack = EWSFBehaviorAttack::None;
		bool bOrdered = false;
		bool bStaggered = false;
	};

	/** 内部状态按单位索引直取。跨帧保留的目标仅在原会话内使用，离场后不复用下标。 */
	struct FTacticalUnit
	{
		FWSFBehaviorMemory Memory;
		FWSFBehaviorIntent Intent;

		/** 先采集个人目标，再按统一快照分配响应者。不可用支援目标反写个人索敌历史。 */
		int32 LocalTarget = INDEX_NONE;
		/** 主敌裁决后，本次决策实际采用的目标。保留 LocalTarget 供下一轮独立报告。 */
		int32 LineTarget = INDEX_NONE;
		/** 主任务只改动有权接管的通道。局部反击、援护和强制行军不继承旧的主攻限制。 */
		FTacticalEnemyKey AssignedEnemy;
		FVector2f LineDirection = FVector2f::ZeroVector;
		bool bContact = false;
		bool bIncoming = false;
		bool bAvoiding = false;
		/** 同一次感知中对所有局部威胁选出的可通行退路。连续脱离失败时允许原地自卫。 */
		FVector2f EscapeDirection = FVector2f::ZeroVector;
		float BestClearance = 0.0f;
		int64 LastEscapeProgress = 0;
		bool bPinned = false;
		int64 RetryEscapeFrame = 0;
		/** 可感知且能实际威胁自己的近战敌人。与我方能否够到敌人分开。 */
		int32 PressingEnemy = INDEX_NONE;
		int32 PressureCount = 0;
		int32 SupportTarget = INDEX_NONE;
		int32 CoverTarget = INDEX_NONE;
		/** 纪律只约束本步主动运动，保留原始意图供调试与攻击裁决。 */
		FWSFCombatDiscipline Discipline;
		bool bRegrouping = false;
		/** 本步军团已抵达追击边界，超出个人可达范围的目标只能观察。 */
		bool bPursuitSpent = false;
		bool bLimited = false;
		bool bFallingBack = false;
		bool bSupporting = false;
		FTacticalExecution Execution;
		/** 执行后逐步累计。跨越三帧一次的决策采样，避免漏掉中间帧的攻击与移动受限。 */
		int32 AttacksExecuted = 0;
		int32 StalledFrames = 0;
		int32 LimitedFrames = 0;

		/** 求值与移动不一定同帧。记录当时参与比较的距离，避免用新位置解释上一次决策。 */
		int64 DecisionFrame = 0;
		float TargetDistance = -1.0f;
		float AttackRange = 0.0f;
		float SlotDistance = 0.0f;
		FVector2f Slot = FVector2f::ZeroVector;

		/** 阵型槽位的世界朝向。临时避让和索敌都不修改这份归位参考。 */
		float SlotFacing = 0.0f;

		/** 仅缓存寻路成功后得到的路点。失败时仍保留下次规划帧，惯性和推挤不会生成反向目标。 */
		TOptional<FVector2f> Approach;
		int64 NextPlan = 0;
		EWSFLeaderState Leader = EWSFLeaderState::Unassigned;
		int32 Target = INDEX_NONE;
		float Pace = 1.0f;
		bool bDirty = true;
		bool bCompressed = false;
		bool bCombat = false;
	};

	/** 每名单位独立记录助跑和上次接触的敌人。按实际位移蓄势，切换索敌目标不会刷新冲击资格。 */
	struct FChargeRun
	{
		enum class EPhase : uint8
		{
			Ready,
			RunUp,
			Charging,
			Melee
		};

		EPhase Phase = EPhase::Ready;
		float Distance = 0.0f;
		int32 Opponent = INDEX_NONE;

		/** 双方第一次相碰即结束本次助跑。同一逻辑步后续碰撞和二次推挤不能重复结算。 */
		void Engage(int32 Other)
		{
			Phase = EPhase::Melee;
			Distance = 0.0f;
			Opponent = Other;
		}
	};

	/** 接敌点只在当前步内使用。以目标索引为表头、进攻者索引为链节，避免为每个目标另建容器。 */
	struct FMeleeContact
	{
		int32 First = INDEX_NONE;
		int32 Next = INDEX_NONE;
		FVector2f Point = FVector2f::ZeroVector;
	};

	TArray<FChargeRun> ChargeRuns;
	TArray<FMeleeContact> MeleeContacts;
	void PrepareMeleeContacts();
	void ReserveMeleeContact(int32 Index, int32 Target, FVector2f Point);
	bool IsMeleeContactFree(int32 Index, int32 Target, FVector2f Point) const;

	TArray<FTacticalGroup> TacticalGroups;
	TArray<FTacticalUnit> TacticalUnits;
	TMap<int32, FWSFCapabilitySet> CapabilityOverrides;
	FWSFBehaviorExtensions BehaviorExtensions;
	int64 TacticalFrame = 0;
	/** 仅装配可选攻击方式的战局分配时钟。准备要求同一目标连续合法，切换不刷新攻击冷却。 */
	struct FWeaponClock
	{
		int32 Mode = 0;
		int32 PreparingFor = INDEX_NONE;
		int32 Prepared = 0;
		int64 LastAttempt = -1;
		int64 ReadyAt = 0;
	};
	TArray<FWeaponClock> WeaponClocks;
	/** 先读同一份武器快照再批量切换，避免后决策者看到本帧前人的换装结果。 */
	TArray<TPair<int32, int32>> PendingSwitches;
	int64 WeaponFrame = 0;
	void UpdateWeapons();
	const FWSFAttackMode* ActiveWeapon(int32 Unit) const;
	EWSFProjectileTrajectory UnitTrajectory(int32 Unit) const;
	bool FinishPreparation(int32 Unit, int32 Target, const FWSFAttackMode* Mode);

	void ResetTactics();
	bool CanChangeTactics() const;
	int32 FindTacticalSquad(FWSFSquadId Id) const;
	const FTacticalSquad* FindGroupMember(FWSFSquadId Id) const;
	const FWSFCapabilitySet& UnitCapabilities(int32 Index) const;
	float MeleeReach(int32 Unit) const;
	bool InMeleeRange(int32 Unit, int32 Other, float DistanceSq, float Reach) const;
	float MaxMeleeReach() const;
	bool HasFiringSpace(int32 Unit, float MaxReach, const FWSFAttackMode* Mode);
	float EffectiveWeaponRange(int32 UnitIndex, int32 TargetIndex, float BaseRange, EWSFProjectileTrajectory Trajectory) const;
	bool ApplyGroup(FTacticalGroup Candidate, int32 GroupIndex, FString& OutError, bool bChangeLayout = false);
	bool BuildGroupSlots(const FTacticalGroup& Candidate, TArray<TArray<FVector2f>>& Pending, FString& OutError,
		int32 ReinforcedSquad = INDEX_NONE, int32 ExtraCount = 0, bool bRefit = false) const;
	/** 不为每名士兵常驻一张寻路网格。直达受阻时共享一次搜索的工作区，仅保留下一路点。 */
	FWSFTacticalRouteBatch25D FollowPlanner;
	int32 FollowGroup = INDEX_NONE;
	float FollowRadius = 0;
	int32 MovementGroup(int32 UnitIdx) const;
	FWSFTacticalRoute25D FollowRoute;
	void RebuildTacticalSlots(FWSFSquadRuntime& Squad);
	/** 正式槽号始终由阵型维护。这里只为受阻成员生成本步的局部归队目标。 */
	void ResolveBlockedSlots(const FWSFSquadRuntime& Squad, const FTacticalGroup& Group, FVector2f Center,
		float Cos, float Sin, float Scale, const FWSFMovementBodySpec& Body, bool bAutonomous);
	void MatchTacticalSlots(FWSFSquadRuntime& Squad, int32 Leader, FVector2f Center,
		float Cos, float Sin, FWSFSquadMarch* March);
	/** 按本帧圆盘净空分流，返回是否已允许整队恢复正式槽位。 */
	bool UpdateMarchPassage(FWSFSquadMarch& March, const FWSFMovementBodySpec& Body);
	FVector2f FollowWaypoint(int32 Unit, FVector2f Goal, FVector2f Fallback, float Contact = 0.0f);
	void UpdateTacticalOrders(float FixedDt, bool bCombat, TArrayView<FWSFSquadMarch> Marches = {});

	/** 先冻结编组朝向，再逐军团生成槽位、采样决策并更新执行状态。 */
	struct FTacticalGroupFrame;
	struct FTacticalSlotFrame;
	void UpdateMemberOrders(FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
		TArrayView<FWSFSquadMarch> Marches, float& Pace);
	/** 整队采样结束后检查旧战线是否可以解除，必须在单兵执行前完成。 */
	void TryResumeSquadAdvance(const FTacticalGroup& Group, FTacticalSquad& Member,
		const FTacticalGroupFrame& Frame, bool bConstrain);
	void PublishTacticalSlots(FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
		FTacticalSlotFrame& Slots, const FWSFMovementBodySpec& Body);
	void ApplyMemberOrders(FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
		const FTacticalSlotFrame& Slots, const FWSFMovementBodySpec& Body, float& Pace);
	/** 槽位更新后、单兵求值前统一采集。只在正式逻辑步推进阶段。 */
	void UpdateSquadDecision(FTacticalSquad& Member, FTacticalGroup& Group, bool bAdvance, bool bActive);

	/** 接触点只在本轮采样和支援分配间借用，不跨固定步缓存。 */
	struct FSquadContactSample;
	void SampleSquadContacts(FTacticalSquad& Member, FTacticalGroup& Group,
		bool bAdvance, bool bReset, FSquadContactSample& Sample);
	void AssignSquadSupport(FTacticalSquad& Member, TConstArrayView<int32> Contacts,
		bool bStationary, bool bResetMemory, bool bKeep);
	/** 从一个已确认的战场单位取得跨步主敌键。 */
	FTacticalEnemyKey TacticalEnemyKey(int32 Target) const
	{
		const int32 Owner = Units.SquadIndex[Target];
		return Owner != INDEX_NONE ? FTacticalEnemyKey::FromSquad(Owner) : FTacticalEnemyKey::FromHero(Units.HeroRuntimeIndex[Target]);
	}

	/** 观测缓冲是紧密排列的数组，前段军团、后段武将。只在本次采样内使用槽号。 */
	int32 EnemyObservationSlot(int32 Unit) const
	{
		const int32 Owner = Units.SquadIndex[Unit];
		return Owner != INDEX_NONE ? Owner : Squads.Num() + Units.HeroRuntimeIndex[Unit];
	}

	FTacticalEnemyKey EnemyFromObservationSlot(int32 Slot) const
	{
		return Slot < Squads.Num() ? FTacticalEnemyKey::FromSquad(Slot) : FTacticalEnemyKey::FromHero(Slot - Squads.Num());
	}

	/** 复用每个成员已经完成的邻域查询。按军团下标归并，独立武将另占一项，清理只遍历本轮观测到的项。 */
	struct FEnemyObservation
	{
		int32 Witnesses = 0;
		int32 Contacts = 0;
		int32 Front = 0;
		int32 Unit = INDEX_NONE;
		float DistanceSq = MAX_flt;
	};
	TArray<FEnemyObservation> ObservationScratch;
	TArray<int32> ObservedEnemies;
	void ResolveSquadSight(FTacticalSquad& Member, FVector2f Forward, const FWSFSquadSituation& Previous);
	/** 主敌确定后按实际武器统计稳定作战机会，再为全队提交唯一的接战状态。 */
	void ResolveEngagement(FTacticalSquad& Member, const FWSFSquadSituation& Previous);
	void CollectFireRequests(FTacticalGroup& Group);
	void UpdateEscapeRoute(int32 Unit, FVector2f Away, float Clearance, bool bContinue, bool bAdvance);
	void AdvanceCombatAnchor(FTacticalSquad& Member, const FWSFCombatDiscipline& Rules,
		const FWSFMovementBodySpec& Body, float FixedDt, bool bActiveLeader);

	void EvaluateTactics(int32 Index, const FTacticalSquad& Member, const FTacticalGroup& Group, bool bCombat);
	int32 FindTacticalTarget(int32 Index, FVector2f Origin, float Range, int32 Protect, bool bCheckContact = false,
		int32 Previous = INDEX_NONE, bool bTargetOnly = false);
	void ConstrainTacticalMovement(int32 Index, FVector2f& Direction, float& Speed);
	void ApplyTacticalMovement(int32 Index, FVector2f& Direction, float& Speed, bool& bBrace);
	bool IsTacticalUnit(int32 Index) const;
	bool IsUnitBracing(int32 Index) const;
	bool IsUnitShielding(int32 Index) const;
	bool CanCharge(int32 Index) const;
	bool CanUnitAttack(int32 Index, FWSFCombatTrace::ECheck* Reason = nullptr) const;

	/** 固定步按整数帧推进，从起始秒数重算读数，避免累减浮点误差让整帧冷却多等一帧。
	 *  计时器只拥有用于换算的内部状态。技能、军令和单位状态仍通过现有秒数字段重置或延长冷却。 */
	struct FCombatCountdown
	{
		float StartSeconds = 0;
		float LastSeconds = 0;
		int32 ElapsedSteps = 0;
		void Advance(float& Seconds, float Dt);
	};
	struct FUnitCountdowns
	{
		FCombatCountdown Attack;
		FCombatCountdown Stagger;
	};
	TArray<FUnitCountdowns> UnitCountdowns;
	TArray<TArray<FCombatCountdown>> SkillCountdowns;
	FCombatCountdown LeftCommandClock;
	FCombatCountdown RightCommandClock;

	/** 世界统一调度战局时，不允许其他调用者单独推进正在执行的军令。 */
	void AdvanceFixedTick(float FixedDt);

	/** 结束会话后主动释放战局对资源和指令的引用，原有表现层监听器可继续等待下一局。 */
	void ReleaseSession();

	/** 仅在释放或成功替换战局时清空观测。局内切换观察对象时仍须区分尚在飞行的弹丸。 */
	void ResetSessionObservations();

	/** 预检通过后才允许替换旧局。准备数据只在开局调用栈内有效。 */
	struct FInitialDeployment;
	void BeginBattleSession(const FWSFBattleInitContext& InContext, const FWSFBattleField25D& InField,
		const UWSFElementReactionMatrix* InReactionMatrix, const FInitialDeployment& Plan);
	void DeployInitialSquads(const FWSFBattleInitContext& InContext,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable, FInitialDeployment& Plan);
	void DeployInitialHeroes(const FWSFBattleInitContext& InContext,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable, const FInitialDeployment& Plan);
	FVector2f FindInitialHeroPosition(FWSFHeroBattleRuntime& HeroRuntime, bool bIsLeftHero, int32 OrdinalOnSide, float HeroRadius);
	void IndexInitialUnits(int32 ExpectedTotalUnits, bool bStrictDeployment);
	void ResolveInitialHeroOverlaps();

	/** 同一兵种使用相同碰撞半径，整队提交前还须检查候选槽位之间的距离。 */
	static bool HasSlotOverlap(const TArray<FVector2f>& Positions, float Radius);

	/** 严格部署在替换旧局前检查入场边界，成功后直接复用同一批局部槽位。 */
	static bool PrepareInitialSlots(const FWSFBattleField25D& Field, const FWSFSquadSpawnSnapshot& Snapshot,
		const FWSFTroopTableRow& Row, TArray<FVector2f>& OutOffsets);

	/** 未提供预检槽位时，按兼容快照或战中增援的规则生成。 */
	FWSFSquadId SpawnPreparedSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& Row,
		TArray<FVector2f> PreparedOffsets);

	/** 战前减员后按编制顺序压紧存活者的槽号，不移动成员的实际位置。 */
	void RefreshDeploymentSlots(FWSFSquadRuntime& Squad);

	/** 检查候选槽位是否可用，整队重新部署时排除本队原位置。 */
	bool CanOccupySlot(FVector2f Position, const FWSFMovementBodySpec& Body, int32 MovingSquad = INDEX_NONE);

	/** 统计参与武将包围判定的附近敌军数。 */
	int32 CountSurroundingEnemies(int32 HeroUnitIndex);

	/** 先计算所有候选槽位，再统一提交锚点、阵型与成员位置。 */
	bool TryDeploySquad(FWSFSquadRuntime& Squad, FVector2f Anchor, EWSFFormationType Formation);

	/** 以环境步长推进地表、天气与水文求解。 */
	void StepEnvironmentAutomata(float EnvDt);

	/** 将环境反应按格关联到受影响的在场单位。 */
	void ResolveReactionEvents();

	/** 初次部署、整队召唤和原队补员共用的入场初始化。槽号只在存活成员之间连续。 */
	void SpawnSoldier(int32 SquadIndex, int32 Slot, FVector2f Position);
	bool FindReinforcementPositions(const FWSFSquadRuntime& Squad, int32 Count, TArray<FVector2f>& Positions);

	/** 按当前存活名单逐将增加怒气。来源负责按实际扣血量换算，并在提交阵亡前调用。 */
	void GrantCombatRage(FWSFFactionId Faction, float RageAmount);

	/** 同一单位只提交一次阵亡。来源指定应记击杀的军团下标，默认不记击杀。 */
	void ResolveUnitDeath(int32 UnitIdx, float MoraleShockMult, int32 CreditedSquadIndex = INDEX_NONE);

	/** 向单位及所在军团结算环境伤害与士气损失。 */
	void ApplyEnvironmentImpact(int32 UnitIdx, float Damage, float MoraleLoss);

	uint64 VisibilityRevision = 0;
	/** 复用未变化的光照缓存，更新双方对军团和武将的可见性。 */
	void RefreshVisibility(bool bForce = false);

	/** 首次结算包含零时刻，后续只消费上次终点之后尚未执行的关键帧。 */
	void AdvanceSkillTimeline(FWSFActiveSkillExecution& Exec, float DeltaSeconds);

	/** 推进活动时间轴并清理已结束的施放记录。 */
	void StepActiveSkillTimelines(float FixedDt);

	/** 按命中范围结算单位效果和军团士气。 */
	void ExecuteSkillHitboxKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillHitboxTrackKey& Key);

	/** 将环境关键帧投影到地表与障碍场。 */
	void ExecuteSkillEnvironmentKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillEnvironmentTrackKey& Key);

	/** 为各通行组重建面向双方目标的流场。 */
	void RebuildSideFlowFields();

	/** 重算军团重心与士气，再按军令确定目标锚点。 */
	void StepSquadTacticsAndMorale(float FixedDt);
	struct FSquadMovementStep;
	void UpdateSquadAnchor(int32 SquadIdx, const FSquadMovementStep& Step);
	void ApplySquadManeuver(int32 SquadIdx, const FSquadMovementStep& Step, float FriendlyRetreatX,
		FVector2f EnemyGoalPos, float BestDistSq, bool bConfirmed, const FTacticalSquad* Commanded);

	/** 先按阵型和地形裁剪主动位移，再处理接触分离与二次裁剪。 */
	void StepUnitMovementAndSC2Collision(float FixedDt, TConstArrayView<FVector2f> MarchOffsets = {});

	/** 单步准备军团旋转和槽位重心。单兵依次更新运动意图、速度与身体朝向，暂不写入新坐标。 */
	struct FMovementStep;
	struct FUnitMotion;
	void UpdateUnitVelocities(float FixedDt, bool bDeployment, TConstArrayView<FVector2f> MarchOffsets);
	void PrepareCombatMovement(FMovementStep& Step);
	bool BeginUnitMovement(int32 UnitIdx, float FixedDt, bool bDeployment);
	void SelectHeroMovement(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion) const;
	void SelectSoldierMovement(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion);
	void ApplyMovementOrders(int32 UnitIdx, FUnitMotion& Motion);
	void CommitUnitVelocity(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion);
	void UpdateUnitFacing(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion);

	/** 首次裁剪从上一步末端起算。地表突变时先脱困，推挤结束后只复核额外位移。 */
	FVector2f ClipDisplacement(int32 Index, FVector2f Start, FVector2f Delta, const FWSFMovementBodySpec& Body);
	void ClipActiveMovement(float FixedDt, TArray<int32, TInlineAllocator<32>>& Stranded);
	void EscapeStrandedUnits(float FixedDt, TConstArrayView<int32> Stranded);
	void ClipPushedMovement();

	/** 按稳定顺序处理每对接触。友军只让行，敌军先分离，首轮再按冲势结算反制或践踏。 */
	struct FUnitContact;
	void ResolveUnitContacts(bool bDeployment);
	float ComputeUnitEffectiveMass(int32 Idx, float GlobalBracingScale, bool& bOutBracing, float& OutEffectiveChargeMult) const;
	void SeparateFriendlyUnits(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, bool bDeployment);
	void SeparateEnemyUnits(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, bool bResolveImpact);
	void ResolveEnemyImpact(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, float EnemyYieldI, float EnemyYieldJ);
	void ApplyCollisionImpactDamage(int32 AttackerIdx, int32 VictimIdx, float RawDamage);

	/** 依据锚点进场路线求终点朝向，布阵预览和正式军令共用。 */
	float ResolveMarchHeading(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFTacticalPathfinder25D& Pathfinder) const;
	bool PlanMarchArrival(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFSquadMarch& March, bool bAdjust, FString* OutFailReason, TOptional<float> Facing = {}) const;

	/** 新目标严格校验整队终点。通行变化导致的重规划仍保留旧令，直至阻挡解除或调用者取消。 */
	bool BuildSquadMarch(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFSquadMarch& March,
		bool bCheckGoal, FString* OutFailReason = nullptr, float SlotScale = 1.0f) const;

	/** 就近调整单军团的临时集结位置。多军团保持共享锚点，由原校验统一裁决。 */
	float AdjustMarchGoal(const FWSFSquadRuntime& Squad, FVector2f& Goal) const;

	/** 在空间查询前一次性发布宿主通过可写高度场提交的修改。 */
	void SynchronizeTerrainGeometry();

	/** 合并同帧地形和水文修改，只在输入有变时重建屏障与代价。 */
	void PrepareMarchNavigation();
	bool IsMarchPaletteCurrent() const;
	bool IsMarchRouteDirty(const FWSFSquadMarch& March) const;
	void UpdateMarchRoutes(TArrayView<FWSFSquadMarch> Marches);
	void UpdateOwnedMarches();
	/** 两个阶段共用寻路和到达判定。战时只替换受令单位的移动输入，其余单位继续自主行动。 */
	void AdvanceMarches(TArrayView<FWSFSquadMarch> Marches, float FixedDt);
	int32 GetMarchFireTarget(const FWSFSquadMarch& Order, const FWSFSquadRuntime& Squad, bool bOnRequest);
	void CheckCombatArrival(FWSFSquadMarch& Order, const FWSFSquadRuntime& Squad);

	/** 只在对向接触持续抵消位移时检查侧向净空，下一步仍由共用运动学求解。 */
	FVector2f FindMarchYieldOffset(int32 UnitIndex);

	/** 每次成功启动生成独立标识，区分重复使用同一军团编号的不同战局。 */
	TSharedPtr<FWSFSquadMarch::FSession> MarchSession;
	TArray<FWSFSquadMarch> MarchOrders;
	uint64 PaletteRevision = 0;
	bool bTerrainGeometryDirty = false;
	bool bManagedByWorld = false;

	/** 仅用于通知世界子系统处理暂停期间的结束请求，独立仿真不绑定。 */
	FSimpleDelegate OnSkillDispatchComplete;
	bool bMovedDuringDeployment = false;

	/** 按单位索引复用行军剩余位移，零向量表示本步无主动移动。 */
	TArray<FVector2f> MarchScratch;

	/** 本步受战时军令约束的成员，含跟随领袖的侧翼。零位移也可能是等待入槽，不能用方向推断。 */
	TBitArray<> CombatMarchUnits;
	bool IsCombatMarching(int32 Index) const { return CombatMarchUnits.IsValidIndex(Index) && CombatMarchUnits[Index]; }

	/** 使用移动后的空间索引结算普通攻击与在途投射物。 */
	void StepUnitCombatAndProjectiles(float FixedDt);

	/** 每步只读一次规则和风。每名攻击者按原单位顺序完成索敌、命中或发射。 */
	struct FCombatStep;
	struct FAttackSource;
	void StepUnitAttack(int32 UnitIdx, const FCombatStep& Step);
	void TryMeleeAttack(const FAttackSource& Source, const FCombatStep& Step);
	void TryRangedAttack(const FAttackSource& Source, const FCombatStep& Step);
	void FireAtTarget(const FAttackSource& Source, const FCombatStep& Step, int32 ChosenTarget, float ChosenRange);
	void ApplyCombatDamageToUnit(const FCombatStep& Step, int32 AttackerIdx, FWSFFactionId AttackerFaction,
		FVector2f AttackSourcePos, int32 TargetIdx, float RawDamage, bool bIsRangedHit, bool bObservedImpact = false);

	/** 发射结束后再按弹丸数组顺序遍历，包括本步刚发射的弹丸。 */
	void StepProjectiles(const FCombatStep& Step);
	void AdvanceProjectile(FWSFProjectileInstance& Proj, const FCombatStep& Step, FVector2f FieldMin, FVector2f FieldMax);
	int32 SweepProjectileUnits(const FWSFProjectileInstance& Proj, const FWSFSpatialRayHit3D& RayHit, float& FirstFraction);
	bool IsProjectileMarginBlocked(int32 Unit, const FVector3f& Point) const;
	void ResolveProjectileHit(const FWSFProjectileInstance& Proj, const FCombatStep& Step,
		int32 HitEnemyIdx, bool bObservedImpact);
	bool ResolveIceImpact(FVector2f ImpactXY, float ShatterRadius, TFunctionRef<void(int32, float)> OnFall);

	/** 在本步伤亡落定后判定胜负、追击与超时。 */
	void EvaluatePhaseTransitions(float FixedDt);

	/** 按阵营与终局原因生成交给宿主的结算快照。 */
	void BuildSettlementResult(FWSFFactionId WinnerId, EWSFBattleEndReason Reason);

private:
	/** 当前战局阶段，决定可接受的指令和本步需要执行的子系统。 */
	EWSFBattlePhase CurrentPhase = EWSFBattlePhase::None;

	/** 战场左侧阵营句柄。 */
	FWSFFactionId LeftFactionId;

	/** 战场右侧阵营句柄。 */
	FWSFFactionId RightFactionId;

	/** 将来路换算为场内坐标。朝内向量为零时，完全保留原有横轴布阵、行军与撤离规则。 */
	struct FRetreatZone
	{
		FVector2f Inward = FVector2f::ZeroVector;
		FVector2f Border = FVector2f::ZeroVector;
		FVector2f Point = FVector2f::ZeroVector;
		float Depth = 0.f;
		float HalfWidth = 0.f;

		bool Prepare(const FWSFRetreatExit& Exit, const FWSFBattleField25D& Field);
		bool IsSet() const { return Depth > 0.f; }
		FVector2f Lateral() const { return {-Inward.Y, Inward.X}; }
		FVector2f AdvanceGoal(const FWSFBattleField25D& Field, FVector2f From, float Margin) const;
		FVector2f Target(const FWSFBattleField25D& Field, float Radius) const;
		bool Contains(FVector2f Position, float Radius) const;
	};
	FRetreatZone LeftExit, RightExit;
	const FRetreatZone& ExitFor(bool bLeft) const { return bLeft ? LeftExit : RightExit; }
	FVector2f AdvanceAxis(bool bLeft) const
	{
		return ExitFor(bLeft).IsSet() ? ExitFor(bLeft).Inward : FVector2f(bLeft ? 1.f : -1.f, 0.f);
	}
	bool UsesRetreatExit(int32 Unit) const;
	bool ReachedRetreatExit(int32 Unit) const;
	FVector2f RetreatDirection(int32 Unit);

	/** 战斗判定使用的随机流，与环境演进分离。 */
	FWSFDeterministicRng RandomStream;

	/** 火势蔓延单独取样，避免战斗索敌次数改变天气演进的随机序列。 */
	FWSFDeterministicRng EnvironmentRandomStream;

	/** 本局独立的可变高度场。 */
	FWSFBattleField25D BattleField;

	/** 与当前高度场配套的连续障碍场。 */
	FWSFObstacleField25D ObstacleField;

	/** 只在本局首次新增焦土时检查清单。战局外和无可燃物的场地不分配。 */
	TArray<FWSFObstacleId> CombustibleObstacles;

	/** 本局时刻、天气和能见度参数。 */
	FWSFBattleEnvironmentState Environment;

	/** 按环境步长推进的地表与水文状态。 */
	FWSFEnvironmentSimulator EnvironmentSimulator;

	/** 按战场格索引的光照快照，跨逻辑帧复用。 */
	TArray<float> CellLight;

	/** 上次生成光照时的在场持炬单位位置（厘米）。 */
	TArray<FVector2f> TorchPositions;

	/** 生成光照时使用的地表光源修订号。 */
	uint32 CachedLightSourceRevision = 0;

	/** 同一批次每格最多一条即时反应，沿用地表遍历顺序，按格号二分查找。 */
	TArray<FWSFElementReactionEvent> ReactionEvents;

	/** 固定步执行期间拒绝重入，避免同一步重复推进。 */
	bool bInFixedTick = false;

	/** 对手决策策略，允许为空。 */
	TUniquePtr<IWSFBattleAIDirector> OpponentAIDirector;
	bool bOpponentOrdersEnabled = true;

	/** 当前战局的可调规则资产。 */
	TObjectPtr<UWSFBattleRuleConfig> ActiveRuleConfig = nullptr;

	/** 用于解析地表元素相互作用的反应矩阵。 */
	TObjectPtr<const UWSFElementReactionMatrix> ReactionMatrix = nullptr;

	/** 格子按索引引用的地表配置。 */
	TArray<TObjectPtr<UWSFTerrainProfile>> TerrainPalette;
	TArray<FWSFSurfaceProperties> SurfaceSources;
	TArray<FWSFSurfaceProperties> MixedSurfaces;
	bool bCheckSurfaceChanges = false;
	void RefreshSurfaceProperties();

	/** 士兵和武将共用的分列单位数据。 */
	FWSFUnitSoA Units;

	/** 按军团索引访问的战术状态。 */
	TArray<FWSFSquadRuntime> Squads;

	/** 按武将运行时索引访问的资源和技能状态。 */
	TArray<FWSFHeroBattleRuntime> Heroes;

	/** 当前战局的投射物实例。 */
	TArray<FWSFProjectileInstance> Projectiles;
	FWSFCombatTrace CombatTrace;
	uint32 ObservationSerial = 0;
	int64 ObservationFrame = 0;
	bool bDisableScatter = false;

	/** 按载荷结构类型查找的宿主扩展处理器。 */
	TMap<FObjectKey, FPayloadHandler> PayloadHandlers;

	/** 派发技能效果时阻止递归施放。 */
	bool bDispatchingSkill = false;

	/** 尚待推进的技能时间轴。 */
	TArray<FWSFActiveSkillExecution> ActiveSkills;

	/** 按单位位置与半径重建的近邻查询索引。 */
	FWSFSpatialHash2D SpatialHash;

	/** 完成入场部署时记录的重叠单位对数。 */
	int32 InitialOverlapCount = 0;

	/** 溃兵与仍在交战的同兵种可以并存。只在首次撤退时生成独立流场，不覆盖索敌流场。 */
	struct FRetreatFlow
	{
		FWSFFlowField25D Flow;
		uint64 GeometryRevision = MAX_uint64;
		uint64 HazardRevision = MAX_uint64;
		uint64 PaletteRevision = MAX_uint64;
	};

	/** 按首次出现顺序分组。只持有数组，查询时才构造视图，避免重建后留下悬垂引用。 */
	struct FNavigationGroup
	{
		/** 用于地形代价查询的移动类型。 */
		FGameplayTag MoveType;

		/** 本组允许跨越的基础高差（厘米）。 */
		float MaxClimb = 150.0f;

		/** 与实体最终写入的半径完全一致。零半径仅用于默认调试流场。 */
		float Radius = 0.0f;

		/** 按地表配置索引排列的通行代价。 */
		TArray<float> PaletteCosts;

		/** 每轮双向建场共用的通行代价。行军重规划可以提前修改上面的实时表。 */
		TArray<float> SideFlowCosts;

		/** 每个方向只保留一套解。非空覆盖区表示局部解，补全时在写锁内释放它。
		 * 默认调试组无需先建局部解，空覆盖区且待补全表示只保存了种子与代价。 */
		struct FDirection
		{
			mutable FWSFLocalFlowField25D Local;
			mutable FIntRect Coverage = FIntRect(0, 0, 0, 0);
			mutable FWSFFlowField25D Full;
			mutable bool bFullPending = false;

			void ReleaseLocal() const
			{
				Local = FWSFLocalFlowField25D();
				Coverage = FIntRect(0, 0, 0, 0);
			}
		};
		FDirection ToRight, ToLeft;

		/** 两个阵营可能走同一侧的不同出口，不能以世界轴方向作为缓存键。 */
		FRetreatFlow LeftRetreat, RightRetreat;

		/** 周期刷新只重算种子变化的一侧。任一通行条件变化都必须使双向缓存失效。 */
		TArray<FIntPoint> RightSeeds;
		TArray<FIntPoint> LeftSeeds;
		uint64 GeometryRevision = MAX_uint64;
		uint64 HazardRevision = MAX_uint64;
		uint64 PaletteRevision = MAX_uint64;

		/** 根据出发阵营选取行军方向。 */
		const FDirection& Flow(bool bLeft) const { return bLeft ? ToRight : ToLeft; }
	};

	/** 按移动类型、可跨高差和半径共享的导航数据。 */
	TArray<FNavigationGroup> NavigationGroups;

	/** 仅保护同一稳定快照上的采样和按需补全。固定步与建场仍由世界线程统一调度。 */
	mutable FRWLock FullFlowLock;
	/** 危险代价与抓地力也可能在两次建场之间改变。只按版本复制，全组共用一份。 */
	TArray<float> SideFlowHazards;
	TArray<float> SideFlowClimbScales;
	uint64 SideFlowClimbHash = 0;
	FWSFFlowFieldCostParams GetSideFlowParams(const FNavigationGroup& Group) const;
	const FWSFFlowField25D& CompleteSideFlow(int32 GroupIndex, bool bToRight) const;
	FVector2f SampleSideFlow(int32 GroupIndex, bool bToRight, FVector2f Position) const;

	/** 按地表索引排列的攀爬能力倍率。 */
	TArray<float> PaletteClimbScales;

	/** 当前完整抓地力表内容的指纹。每个通行组的战术寻路共享，只有实际地表属性更新时重算。 */
	uint64 PaletteClimbHash = 0;

	/** 复用参数相同的通行组，返回稳定的组索引。 */
	int32 RegisterNavigationGroup(FGameplayTag MoveType, float MaxClimb, float Radius);

	/** 按当前地表配置更新各组的通行代价。 */
	void RefreshNavigationCosts(bool bReserveFlowFields = true);

	/** 构造引用当前数组的通行视图，重建后必须重新获取。 */
	FWSFNavTerrainCostProfile GetNavigationCosts(int32 GroupIndex) const;

	/** 近邻查询共用的临时索引数组，下一次查询会覆盖结果。 */
	TArray<int32> QueryNeighborScratch;
	/** 只在同一轮军团感知中共享近战触及距离，武器、能力或军令更新后不得沿用。 */
	TArray<float> DecisionMeleeReach;
	/** 首次破冰后按战局复用，不为无破冰弹体的帧分配内存。 */
	TArray<FIntPoint> ShatteredIceCellsScratch;

	/** 本帧主动位移裁剪后的圆心，只有被推挤改变的单位才需要再次扫掠。 */
	TArray<FVector2f> BeforePushPositions;

	/** 左侧当前生效的军令。 */
	EWSFMacroCommandType LeftMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;

	/** 右侧当前生效的军令。 */
	EWSFMacroCommandType RightMacroCommand = EWSFMacroCommandType::AdvanceAndEngage;

	/** 初始推进仅为默认行军方向。收到显式军令后，移动纪律才可覆盖战术阶段的待命规则。 */
	bool bLeftCommandIssued = false;
	bool bRightCommandIssued = false;

	/** 左侧军令剩余冷却时间（秒）。 */
	float LeftCommandCooldown = 0.0f;

	/** 右侧军令剩余冷却时间（秒）。 */
	float RightCommandCooldown = 0.0f;

	/** 正式交战用时（秒）。双精度累积避免默认 30 Hz 下第 2700 步仍未达到 90 秒。 */
	double ElapsedCombatSeconds = 0.0;

	/** 仅当前场次免除交战倒计时。 */
	bool bUnlimitedCombat = false;

	/** 追击阶段单独累计的用时（秒）。 */
	double PursuitElapsedSeconds = 0.0;

	/** 尚未凑够一个环境步长的余量（秒）。 */
	float EnvironmentStepAccumulator = 0.0f;

	/** 距上次重建流场的累计时间（秒）。 */
	float FlowFieldRefreshAccumulator = 0.0f;

	/** 地形或障碍变化后提前触发流场重建。 */
	bool bFlowFieldsDirty = true;
	/** 视野变化只要求立即重查双方目标。几何、地表代价等变更仍按全部通行组失效处理。 */
	bool bReviewFlowGoals = false;

	/** 供表现层识别地形与障碍变更的修订号。 */
	uint32 TerrainRenderRevision = 1;
	/** 不参与仿真指纹。通过可写网格入口或实际形变递增，换局时重置。 */
	uint32 GroundHeightRevision = 1;

	/** 动态生成军团句柄时使用的下一候选序号。 */
	int32 NextDynamicSquadSerial = 1000;

	/** 由表现层读取的瞬时反馈。 */
	FWSFBattleFeelFeedback FeelFeedback;

	/** 追击时记录胜方，终局时补全各军团结算结果。 */
	FWSFBattleResult FinalResult;
};
