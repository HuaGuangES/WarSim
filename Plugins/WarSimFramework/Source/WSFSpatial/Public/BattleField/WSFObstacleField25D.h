// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/WSFGenerationalArena.h"
#include "Determinism/WSFChecksum.h"
#include "Navigation/WSFNavCostProfile.h"
#include "Types/WSFHandleTypes.h"
#include "WSFObstacleField25D.generated.h"

/**
 * @file WSFObstacleField25D.h
 * @brief 战术单局 2.5D 亚格级三维基本形状障碍与连续悬崖屏障几何约束层（100% 纯空间几何，零环境/水文业务概念）。
 */

/**
 * 战术战场上动态可交互/可摧毁空间障碍物（城门、水坝实体、拒马、鹿角、落石堆、土墙）强类型世代句柄。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFObstacleId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFObstacleId)
};

/**
 * 亚格三维形状物理碰撞通道位标志（取代旧的网格级 EWSFCellObstacleFlags，与地形底板彻底解耦）。
 */
UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EWSFObstacleCollisionLayer : uint8
{
	None             = 0 UMETA(Hidden),
	/** 静态刚体结构（永久城墙、不可摧毁巨石、门楼门楣、岩柱）。 */
	StaticStructure  = 1 << 0,
	/** 动态可交互/可摧毁刚体（城门、蓄水坝实体、土墙、落石堆）。 */
	DynamicStructure = 1 << 1,
	/** 轻型可破障路障（拒马、鹿角、木栅，重型冲车/攻城巨兽可按掩码忽略或碾毁）。 */
	LightBarricade   = 1 << 2,
	/** 仅弹道/视线遮挡体（如不阻碍地面行军的特殊半透屏障）。 */
	ProjectileOnly   = 1 << 3
};
ENUM_CLASS_FLAGS(EWSFObstacleCollisionLayer);

/** 默认地面实体碰撞通道掩码（静态刚体 | 动态刚体 | 轻型路障）。 */
inline constexpr uint8 WSFDefaultSolidObstacleMask =
	static_cast<uint8>(EWSFObstacleCollisionLayer::StaticStructure)
	| static_cast<uint8>(EWSFObstacleCollisionLayer::DynamicStructure)
	| static_cast<uint8>(EWSFObstacleCollisionLayer::LightBarricade);

/** 默认三维弹道/视线碰撞通道掩码（静态刚体 | 动态刚体 | 轻型路障 | 弹道遮挡体）。 */
inline constexpr uint8 WSFDefaultProjectileObstacleMask =
	WSFDefaultSolidObstacleMask
	| static_cast<uint8>(EWSFObstacleCollisionLayer::ProjectileOnly);

/**
 * 亚格三维基本形状障碍几何类别。
 */
UENUM(BlueprintType)
enum class EWSFObstacleShapeKind : uint8
{
	/** 三维有限高直立圆柱体（由 Center2D + Radius + [BottomZ, TopZ] 定义）。 */
	Circle      = 0,
	/** 三维有限高轴对齐或任意水平偏航角旋转箱体（由 Center2D + HalfExtents2D + YawRadians + [BottomZ, TopZ] 定义）。 */
	OrientedBox = 1
};

/**
 * 带三维高度区间 [BottomZ, TopZ] 的亚格空间基本形状障碍定义。
 * 注意：严格遵守 UE 5.9 UHT 反射规范，FVector2f 成员仅标记 EditAnywhere / SaveGame，不标记 BlueprintRead*。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFObstacleShape25D
{
	GENERATED_BODY()

	/** 基本几何形状类型（圆柱或有向箱体）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	EWSFObstacleShapeKind Kind = EWSFObstacleShapeKind::Circle;

	/** 形状在世界 XY 平面的中心坐标（单位 cm）。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Obstacle")
	FVector2f Center2D = FVector2f::ZeroVector;

	/** 当 Kind == Circle 时的水平半径（单位 cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float Radius = 50.0f;

	/** 当 Kind == OrientedBox 时的局部 X（朝向轴）与局部 Y（侧向轴）半尺寸（单位 cm）。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Obstacle")
	FVector2f HalfExtents2D = FVector2f(50.0f, 50.0f);

	/** 当 Kind == OrientedBox 时的水平偏航角（单位：弧度，0 表示与世界 XY 轴对齐的标准 AABB）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float YawRadians = 0.0f;

	/** 障碍底部世界 Z 高程（单位 cm，例如城门门楣底部可悬空在地面上方 250cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float BottomZ = 0.0f;

	/** 障碍顶部世界 Z 高程（单位 cm，例如矮拒马顶部在地面上方 110cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float TopZ = 300.0f;

	/** 所属纯物理碰撞通道掩码（EWSFObstacleCollisionLayer，默认 DynamicStructure）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle", Meta = (Bitmask, BitmaskEnum = "/Script/WSFSpatial.EWSFObstacleCollisionLayer"))
	uint8 CollisionLayerMask = static_cast<uint8>(EWSFObstacleCollisionLayer::DynamicStructure);

	/** 是否参与地面单位运动与推挤阻挡（IsFree / IsCorridorClear / ClipMotion / CanInteractLocally）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	bool bBlocksMovement = true;

	/** 是否参与三维弹道与视线射线阻挡（RaycastShapes3D / RaycastBattleFieldAndShapes3D）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	bool bBlocksProjectiles = true;

	/** 当前是否处于激活生效状态（例如城门开启时可置为 false，关闭时置为 true，无需反复销毁句柄）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	bool bEnabled = true;

	/** 由 WSFFloatMath::SinCosRad(YawRadians) 预计算的确定性局部 X 单位轴。 */
	FVector2f CachedAxisX = FVector2f(1.0f, 0.0f);

	/** 由 CachedAxisX 正交旋转得到的局部 Y 单位轴 (-Sin, Cos)。 */
	FVector2f CachedAxisY = FVector2f(0.0f, 1.0f);

public:
	/** 根据当前 YawRadians 使用跨平台确定性 WSFFloatMath::SinCosRad 刷新局部正交基并规范化尺寸区间。 */
	void RefreshDerivedGeometry();

	/** 计算形状在世界 XY 平面上的紧密外接轴对齐包围盒 [OutMin, OutMax]。 */
	void ComputeWorldAABB2D(FVector2f& OutMin, FVector2f& OutMax) const;

	/** 判断给定世界 Z 区间 [QueryBottomZ, QueryTopZ] 是否与本形状的 [BottomZ, TopZ] 存在有效垂直交集。 */
	FORCEINLINE bool OverlapsVerticalRange(float QueryBottomZ, float QueryTopZ) const
	{
		return (QueryTopZ > BottomZ) && (QueryBottomZ < TopZ);
	}

	/** 快速构造相对于战场当地地面高程 [LocalBottomOffsetCm, LocalTopOffsetCm] 的圆柱形障碍定义。 */
	static FWSFObstacleShape25D MakeGroundRelativeCircle(
		const FWSFBattleField25D& Field,
		FVector2f InCenter2D,
		float InRadius,
		float LocalBottomOffsetCm = 0.0f,
		float LocalTopOffsetCm = 300.0f,
		uint8 InCollisionLayerMask = static_cast<uint8>(EWSFObstacleCollisionLayer::DynamicStructure));

	/** 快速构造相对于战场当地地面高程 [LocalBottomOffsetCm, LocalTopOffsetCm] 的有向箱体（AABB / OBB）障碍定义。 */
	static FWSFObstacleShape25D MakeGroundRelativeBox(
		const FWSFBattleField25D& Field,
		FVector2f InCenter2D,
		FVector2f InHalfExtents2D,
		float InYawRadians = 0.0f,
		float LocalBottomOffsetCm = 0.0f,
		float LocalTopOffsetCm = 300.0f,
		uint8 InCollisionLayerMask = static_cast<uint8>(EWSFObstacleCollisionLayer::DynamicStructure));

	/** 将形状语义字段写入确定性状态指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

/**
 * 地面运动实体的三维物理碰撞与通行能力规格（纯空间几何，不含水文/元素概念）。
 */
struct WSFSPATIAL_API FWSFMovementBodySpec
{
	/** 单位在水平 XY 平面上的圆形碰撞净空半径（单位 cm，0 表示点查询）。 */
	float Radius = 35.0f;

	/** 单位顶部相对于脚下地表的身高（单位 cm，<= 0 表示无限高，与任意高度障碍相交）。 */
	float BodyHeight = 180.0f;

	/** 单位底部相对于脚下地表的离地净空（单位 cm，默认 0）。 */
	float BottomClearance = 0.0f;

	/** 判定为硬阻挡的 EWSFObstacleCollisionLayer 位掩码（默认 WSFDefaultSolidObstacleMask）。 */
	uint8 BlockingLayerMask = WSFDefaultSolidObstacleMask;

	/** 相邻格步进允许的最大地表高程阶跃差（单位 cm，< 0 表示不限制连续坡度高差）。 */
	float MaxClimbHeightDelta = 150.0f;

	/**
	 * 可选绑定的地形通行代价契约：
	 * 若非空，IsFree / IsCorridorClear 将同步校验单位圆盘/扫掠走廊是否踏入 PaletteTraversalCosts <= 0（静态禁行地形）
	 * 或 ExternalCellCostPenalties < 0（如未结冰深水、封锁危险区等外部动态禁行格）。
	 */
	const FWSFNavTerrainCostProfile* TerrainCostProfile = nullptr;
};

/**
 * 从 2.5D 高度场提取的连续不可跨越屏障线段（地图外框、星际 2 悬崖断层边、静态禁行地形边界）。
 */
struct WSFSPATIAL_API FWSFBarrierSegment25D
{
	FVector2f PointA = FVector2f::ZeroVector;
	FVector2f PointB = FVector2f::ZeroVector;
};

/**
 * 三维综合射线检测（2.5D 地表高程棱线 + 亚格三维形状障碍）命中结果。
 */
struct WSFSPATIAL_API FWSFSpatialRayHit3D
{
	/** 是否发生阻挡命中。 */
	bool bBlocked = false;

	/** 沿线段 [Start3D -> End3D] 的归一化命中比例 ∈ [0.0, 1.0]。 */
	float HitFraction = 1.0f;

	/** 世界空间精确命中点坐标。 */
	FVector3f HitLocation = FVector3f::ZeroVector;

	/** 世界空间命中表面外法线。 */
	FVector3f HitNormal = FVector3f(0.0f, 0.0f, 1.0f);

	/** 若命中亚格三维形状，记录对应的强类型障碍句柄；若命中地表高程棱线，则为无效句柄。 */
	FWSFObstacleId HitObstacleId;

	/** 命中位置所在的网格坐标。 */
	FIntPoint BlockedCell = FIntPoint(INDEX_NONE, INDEX_NONE);
};

/**
 * 2.5D 战场亚格三维形状与连续屏障几何约束场。
 * 查询期 100% 无可变状态写入，安全支持 ParallelFor 多线程并发只读调用。
 */
class WSFSPATIAL_API FWSFObstacleField25D
{
public:
	FWSFObstacleField25D() = default;

	/** 清空所有动态形状、屏障线段与空间加速索引，并将版本号归零。 */
	void Reset();

	/**
	 * 绑定目标高度场尺寸并全量重建地图边界屏障、星际 2 悬崖断层屏障、静态禁行地形屏障、形状分桶索引与二维局部交互前缀和表。
	 * @param OptionalImpassablePaletteFlags 可选数组（按 TerrainPaletteIndex 下标索引，非 0 表示该静态地形全局不可通行，自动沿其边界生成连续碰撞屏障线段）。
	 */
	void RebuildFromField(
		const FWSFBattleField25D& Field,
		TConstArrayView<uint8> OptionalImpassablePaletteFlags = {});

	FORCEINLINE bool IsSynchronizedWithField(const FWSFBattleField25D& Field) const
	{
		return Field.IsValidGrid()
			&& GridWidth == Field.GridWidth
			&& GridHeight == Field.GridHeight
			&& FMath::IsNearlyEqual(CellSize, Field.CellSize, 1.0e-4f)
			&& Origin2D.Equals(Field.Origin2D, 1.0e-4f)
			&& InteractionPrefixSum.Num() == (GridWidth + 1) * (GridHeight + 1);
	}

	FORCEINLINE uint64 GetGeometryRevision() const { return GeometryRevision; }
	FORCEINLINE int32 GetNumObstacles() const { return Obstacles.NumAlive(); }
	FORCEINLINE TConstArrayView<FWSFBarrierSegment25D> GetBarriers() const { return Barriers; }

	// -------------------------------------------------------------------------
	// 亚格三维形状动态增删查改（自动刷新局部空间桶与交互前缀和，并递增 GeometryRevision）
	// -------------------------------------------------------------------------

	FWSFObstacleId AddObstacle(const FWSFBattleField25D& Field, const FWSFObstacleShape25D& InShape);
	bool RemoveObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId);
	bool SetObstacleEnabled(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId, bool bNewEnabled);
	bool UpdateObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId, const FWSFObstacleShape25D& NewShape);
	const FWSFObstacleShape25D* FindObstacle(FWSFObstacleId ObstacleId) const;

	/** 按确定性槽位升序只读遍历所有存活的亚格三维形状障碍（100% ParallelFor 多线程只读安全）。 */
	template <typename TFunc>
	void ForEachObstacle(TFunc&& Visitor) const
	{
		for (const FWSFObstacleId Handle : AliveObstacleHandles)
		{
			if (const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(Handle))
			{
				Visitor(Handle, *ShapePtr);
			}
		}
	}

	// -------------------------------------------------------------------------
	// 连续几何导航与物理约束四原语（100% 确定性且多线程只读安全）
	// -------------------------------------------------------------------------

	bool IsFree(
		const FWSFBattleField25D& Field,
		FVector2f WorldPos2D,
		const FWSFMovementBodySpec& BodySpec,
		const FWSFObstacleShape25D* ExtraCandidateShape = nullptr) const;

	bool IsCorridorClear(
		const FWSFBattleField25D& Field,
		FVector2f Start2D,
		FVector2f End2D,
		const FWSFMovementBodySpec& BodySpec,
		const FWSFObstacleShape25D* ExtraCandidateShape = nullptr) const;

	FVector2f ClipMotion(
		const FWSFBattleField25D& Field,
		FVector2f Position2D,
		FVector2f DesiredMotion2D,
		const FWSFMovementBodySpec& BodySpec) const;

	bool CanInteractLocally(
		const FWSFBattleField25D& Field,
		FVector2f PosA,
		FVector2f PosB,
		float VerticalProbeHeightCm = 180.0f,
		uint8 BlockingLayerMask = WSFDefaultSolidObstacleMask) const;

	bool IsCellCenterBlockedByShapes(
		const FWSFBattleField25D& Field,
		int32 CellX,
		int32 CellY,
		float ProbeRadiusCm,
		float UnitBottomClearanceCm,
		float UnitBodyHeightCm,
		uint8 BlockingLayerMask) const;

	bool IsCellStepBlockedByShapes(
		const FWSFBattleField25D& Field,
		int32 FromX,
		int32 FromY,
		int32 ToX,
		int32 ToY,
		float ProbeRadiusCm,
		float UnitBottomClearanceCm,
		float UnitBodyHeightCm,
		uint8 BlockingLayerMask) const;

	// -------------------------------------------------------------------------
	// 三维弹道与视线精确射线检测
	// -------------------------------------------------------------------------

	bool RaycastShapes3D(
		const FVector3f& Start3D,
		const FVector3f& End3D,
		uint8 BlockingLayerMask,
		FWSFSpatialRayHit3D& OutHit) const;

	bool RaycastBattleFieldAndShapes3D(
		const FWSFBattleField25D& Field,
		const FVector3f& Start3D,
		const FVector3f& End3D,
		float TerrainRidgeClearanceCm,
		uint8 ShapeBlockingLayerMask,
		FWSFSpatialRayHit3D& OutHit) const;

	void AppendChecksum(FWSFChecksum& Checksum) const;

	static bool DoesShapeBlockDisc25D(
		const FWSFObstacleShape25D& Shape,
		FVector2f WorldPos2D,
		float Radius,
		float AgentBottomZ,
		float AgentTopZ,
		bool bInfiniteAgentHeight,
		uint8 BlockingLayerMask);

	static bool DoesShapeBlockCapsule25D(
		const FWSFObstacleShape25D& Shape,
		FVector2f Start2D,
		FVector2f End2D,
		float Radius,
		float SegmentMinBottomZ,
		float SegmentMaxTopZ,
		bool bInfiniteAgentHeight,
		uint8 BlockingLayerMask);

private:
	int32 GridWidth = 0;
	int32 GridHeight = 0;
	float CellSize = 100.0f;
	FVector2f Origin2D = FVector2f::ZeroVector;
	uint64 GeometryRevision = 0;

	TWSFGenerationalArena<FWSFObstacleShape25D, FWSFObstacleId> Obstacles;
	TArray<FWSFObstacleId> AliveObstacleHandles;
	TArray<FWSFBarrierSegment25D> Barriers;
	TArray<int32> BarrierCellOffsets;
	TArray<int32> BarrierCellIndices;
	TArray<int32> ShapeCellOffsets;
	TArray<FWSFObstacleId> ShapeCellHandles;
	TArray<int32> InteractionPrefixSum;

private:
	void RefreshAliveHandleCache();
	void BuildBarriersFromField(const FWSFBattleField25D& Field, TConstArrayView<uint8> ImpassablePaletteFlags);
	void RebuildShapeSpatialIndexAndPrefixSum();
	bool HasUnobstructedInteractionRect(FVector2f PosA, FVector2f PosB) const;

	bool FindClosestBlockingNormalAtPosition(
		const FWSFBattleField25D& Field,
		FVector2f ProbePos2D,
		const FWSFMovementBodySpec& BodySpec,
		FVector2f& OutNormal2D) const;
};
