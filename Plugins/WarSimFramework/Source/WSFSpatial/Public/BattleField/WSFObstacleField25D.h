// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/WSFGenerationalArena.h"
#include "Determinism/WSFChecksum.h"
#include "Types/WSFHandleTypes.h"
#include "WSFSpatialTypes.h"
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

	/** 对象池槽位或静态编号，INDEX_NONE 表示无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Value = INDEX_NONE;

	/** 静态编号使用第 0 代，动态槽位从第 1 代起，每次回收后递增。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Generation = 0;

	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFObstacleId)
};

/**
 * 亚格三维基本形状障碍几何类别（2.5D 直立有限高柱体黄金完备集）。
 * - Circle：直立圆柱（Center2D + Radius + [BottomZ, TopZ]）；
 * - Box：轴对齐或任意偏航角旋转箱体（Center2D + HalfExtents2D + YawRadians + [BottomZ, TopZ]）；
 *   当 Radius > 0 时自然表现为圆角矩形（内芯 HalfExtents2D 向外膨胀 Radius，外轮廓半尺寸 = HalfExtents2D + Radius）；
 * - Capsule：有限高圆角胶囊体/圆角墙段（Center2D + HalfExtents2D.X 作为半轴长 + Radius 作为端帽半径 + YawRadians + [BottomZ, TopZ]），
 *   拼接折线城墙、木栅或倒木时拐角天然圆滑无 V 型缝隙。
 */
UENUM(BlueprintType)
enum class EWSFObstacleShapeKind : uint8
{
	/** 三维有限高直立圆柱体。 */
	Circle  = 0,
	/** 三维有限高箱体（YawRadians == 0 为 AABB，非 0 为 OBB；Radius > 0 时自动成为圆角矩形）。 */
	Box     = 1,
	/** 三维有限高圆角胶囊体（线段膨胀体，适合折线城墙、木栅栏、拒马排与倒木）。 */
	Capsule = 2
};

/**
 * 带三维高度区间 [BottomZ, TopZ] 的亚格空间基本形状障碍定义。
 * 注意：严格遵守 UE 5.9 UHT 反射规范，FVector2f 成员仅标记 EditAnywhere / SaveGame，不标记 BlueprintRead*。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFObstacleShape25D
{
	GENERATED_BODY()

	/** 基本几何形状类型（Circle / Box / Capsule）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	EWSFObstacleShapeKind Kind = EWSFObstacleShapeKind::Circle;

	/** 形状在世界 XY 平面的中心坐标（单位 cm）。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Obstacle")
	FVector2f Center2D = FVector2f::ZeroVector;

	/**
	 * 水平半径（单位 cm）：
	 * - Circle：圆柱半径；
	 * - Capsule：胶囊端帽与壁厚半宽半径；
	 * - Box：可选圆角膨胀半径（0 = 标准直角矩形；> 0 = 内芯 HalfExtents2D 向外均匀膨胀形成圆角矩形）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float Radius = 50.0f;

	/**
	 * 局部内芯半尺寸（单位 cm）：
	 * - Box：局部 X（朝向轴）与局部 Y（侧向轴）内芯半尺寸（外轮廓半尺寸 = HalfExtents2D + Radius）；
	 * - Capsule：X 为胶囊中轴半长（两端点距中心距离），Y 固定视为 0；
	 * - Circle：不使用。
	 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Obstacle")
	FVector2f HalfExtents2D = FVector2f(50.0f, 50.0f);

	/** 当 Kind == Box 或 Capsule 时的水平偏航角（单位：弧度，0 表示局部 X 轴对齐世界 +X）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float YawRadians = 0.0f;

	/** 障碍底部世界 Z 高程（单位 cm，例如城门门楣底部可悬空在地面上方 250cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float BottomZ = 0.0f;

	/** 障碍顶部世界 Z 高程（单位 cm，例如矮拒马顶部在地面上方 110cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	float TopZ = 300.0f;

	/** 所属纯物理碰撞通道掩码（EWSFObstacleCollisionLayer 的单一真相源，默认同时开启 Movement | Projectile | Vision）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle", Meta = (Bitmask, BitmaskEnum = "/Script/WSFSpatial.EWSFObstacleCollisionLayer"))
	uint8 CollisionLayerMask = WSFDefaultFullObstacleLayers;

	/** 当前是否处于激活生效状态（例如城门开启时可置为 false，关闭时置为 true，无需反复销毁句柄）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	bool bEnabled = true;

	/** 正值表示障碍底面始终贴合中心点地表，重建后保持指定垂直厚度。默认零值沿用固定世界高程。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Obstacle", meta=(ClampMin="0", Units="cm"))
	float GroundHeightCm = 0.f;

	/** 已有独立外观的障碍无需再用地形抬高来表示。此标志只供表现查询过滤，不改变碰撞和仿真指纹。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Obstacle")
	bool bHasOwnVisual = false;

	/** 由 WSFFloatMath::SinCosRad(YawRadians) 预计算的确定性局部 X 单位轴。 */
	FVector2f CachedAxisX = FVector2f(1.0f, 0.0f);

	/** 由 CachedAxisX 正交旋转得到的局部 Y 单位轴 (-Sin, Cos)。 */
	FVector2f CachedAxisY = FVector2f(0.0f, 1.0f);

public:
	/** 根据当前 YawRadians 使用跨平台确定性 WSFFloatMath::SinCosRad 刷新局部正交基并规范化尺寸区间。 */
	void RefreshDerivedGeometry();

	/** 预检、逃逸规划与入场共用的规范化入口。刷新局部轴和尺寸后，按中心点地表更新贴地形状的世界高程。 */
	void RefreshForField(const FWSFBattleField25D& Field);

	/** 计算形状在世界 XY 平面上的紧密外接轴对齐包围盒 [OutMin, OutMax]。 */
	void ComputeWorldAABB2D(FVector2f& OutMin, FVector2f& OutMax) const;

	/**
	 * 将任意形状（Circle / Box / RoundedBox / Capsule）统一归一化为“内芯矩形 + 膨胀圆半径”的 Minkowski 表达：
	 * - Circle  -> CoreHalfExtents = (0, 0), InflationRadius = Radius
	 * - Capsule -> CoreHalfExtents = (HalfExtents2D.X, 0), InflationRadius = Radius
	 * - Box     -> CoreHalfExtents = HalfExtents2D, InflationRadius = Radius（0 为直角矩形，> 0 为圆角矩形）
	 */
	FORCEINLINE void GetEffectiveCoreBoxAndRadius(FVector2f& OutCoreHalfExtents, float& OutInflationRadius) const
	{
		OutInflationRadius = FMath::Max(0.0f, Radius);
		if (Kind == EWSFObstacleShapeKind::Circle)
		{
			OutCoreHalfExtents = FVector2f::ZeroVector;
		}
		else if (Kind == EWSFObstacleShapeKind::Capsule)
		{
			OutCoreHalfExtents = FVector2f(FMath::Max(0.0f, HalfExtents2D.X), 0.0f);
		}
		else
		{
			OutCoreHalfExtents = FVector2f(FMath::Max(0.0f, HalfExtents2D.X), FMath::Max(0.0f, HalfExtents2D.Y));
		}
	}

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
		uint8 InCollisionLayerMask = WSFDefaultFullObstacleLayers);

	/** 快速构造相对于战场当地地面高程 [LocalBottomOffsetCm, LocalTopOffsetCm] 的标准直角箱体（AABB / OBB）障碍定义。 */
	static FWSFObstacleShape25D MakeGroundRelativeBox(
		const FWSFBattleField25D& Field,
		FVector2f InCenter2D,
		FVector2f InHalfExtents2D,
		float InYawRadians = 0.0f,
		float LocalBottomOffsetCm = 0.0f,
		float LocalTopOffsetCm = 300.0f,
		uint8 InCollisionLayerMask = WSFDefaultFullObstacleLayers);

	/**
	 * 快速构造相对于战场当地地面高程的圆角矩形障碍定义（按外部总半尺寸 OuterHalfExtents2D 与圆角半径 CornerRadius 直观配置，
	 * 内部自动拆分为内芯 HalfExtents2D = OuterHalfExtents2D - CornerRadius 与膨胀半径 Radius = CornerRadius）。
	 */
	static FWSFObstacleShape25D MakeGroundRelativeRoundedBox(
		const FWSFBattleField25D& Field,
		FVector2f InCenter2D,
		FVector2f InOuterHalfExtents2D,
		float InCornerRadius,
		float InYawRadians = 0.0f,
		float LocalBottomOffsetCm = 0.0f,
		float LocalTopOffsetCm = 300.0f,
		uint8 InCollisionLayerMask = WSFDefaultFullObstacleLayers);

	/**
	 * 快速构造以两端点 [EndpointA -> EndpointB] 为中轴、端帽半径为 InRadius 的有限高圆角胶囊体障碍定义
	 * （使用跨架构确定性 WSFFloatMath::Atan2Rad 计算偏航角，适合首尾零缝隙拼接折线城墙、木栅与倒木）。
	 */
	static FWSFObstacleShape25D MakeGroundRelativeCapsule(
		const FWSFBattleField25D& Field,
		FVector2f EndpointA,
		FVector2f EndpointB,
		float InRadius,
		float LocalBottomOffsetCm = 0.0f,
		float LocalTopOffsetCm = 300.0f,
		uint8 InCollisionLayerMask = WSFDefaultFullObstacleLayers);

	/** 将形状语义字段写入确定性状态指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

/**
 * 从 2.5D 高度场提取的连续屏障线段（地图外框、静态禁行地形边界，以及带高差/地表元数据供按兵种动态滤坡的潜在陡坡边）。
 */
struct WSFSPATIAL_API FWSFBarrierSegment25D
{
	FVector2f PointA = FVector2f::ZeroVector;
	FVector2f PointB = FVector2f::ZeroVector;

	/**
	 * 屏障物理高差元数据：
	 * - `<= 0.0f`：绝对硬屏障（地图外边界、静态禁行地形边界），对所有兵种一律阻挡；
	 * - `> 0.0f`：相邻两格地表高程差 |HeightA - HeightB|（cm），运行时按兵种 MaxClimbHeightDelta × 地表 ClimbScale 动态判定是否放行。
	 */
	float HeightStepCm = 0.0f;

	/** 陡坡边两侧的主地表。仅提供原始调色板的兵种仍按主编号查询。 */
	uint8 PaletteA = 0;
	uint8 PaletteB = 0;

	/** 战局混合索引。碰撞检测与寻路必须按同一张抓地力表判坡，不能把 256 以上的编号截成字节。 */
	uint16 SurfaceA = 0;
	uint16 SurfaceB = 0;

	/** 判定该屏障边是否阻挡给定的运动实体规格（一套 ObstacleField 零重建支持全兵种差异化爬坡角与地表抓地系数）。 */
	FORCEINLINE bool DoesBlockBodySpec(const FWSFMovementBodySpec& BodySpec) const
	{
		if (HeightStepCm <= 0.0f)
		{
			return true;
		}
		if (BodySpec.MaxClimbHeightDelta < 0.0f)
		{
			return false;
		}
		if (!BodySpec.TerrainCostProfile) { return HeightStepCm > BodySpec.MaxClimbHeightDelta; }
		const int32 NumScales = BodySpec.TerrainCostProfile->PaletteMaxClimbScales.Num();
		const float EffectiveMaxClimb = BodySpec.TerrainCostProfile->ComputeEffectiveMaxClimb(BodySpec.MaxClimbHeightDelta,
			SurfaceA >= 256 && SurfaceA < NumScales ? SurfaceA : PaletteA,
			SurfaceB >= 256 && SurfaceB < NumScales ? SurfaceB : PaletteB);
		return HeightStepCm > EffectiveMaxClimb;
	}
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
	 * 绑定目标高度场尺寸并全量重建地图边界屏障、带高差/地表元数据的潜在陡坡屏障、静态禁行地形屏障、形状分桶索引与二维局部交互前缀和表。
	 * @param MinSlopeBarrierHeightStep 纳入屏障桶的最小相邻格高差基准（默认 25cm ≈ 14°，平地与微缓坡不入桶保持空桶 O(1)；< 0 禁用自动陡坡屏障）。
	 *                                  运行时各兵种在查询期按自身 MaxClimbHeightDelta 与地表 PaletteMaxClimbScales 精确动态滤坡！
	 * @param OptionalImpassablePaletteFlags 可选数组（按混合索引或主地表索引，非 0 代表全局静态禁行并生成硬屏障线段）。
	 */
	void RebuildFromField(
		const FWSFBattleField25D& Field,
		float MinSlopeBarrierHeightStep = 25.0f,
		TConstArrayView<uint8> OptionalImpassablePaletteFlags = {});

	FORCEINLINE float GetMinSlopeBarrierHeightStep() const { return CachedMinSlopeBarrierHeightStep; }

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

	/** 仅供地表显示失效判断。坡度屏障单独重建时保持，显式形状编辑和借用地表显示的障碍升降时推进。 */
	FORCEINLINE uint64 GetShapeRevision() const { return ShapeRevision; }
	/** 净空缓存按几何内容区分同版本的不同场景。地形高程或调色板变化后须调用 RebuildFromField。 */
	FORCEINLINE uint64 GetClearanceGeometryHash() const { return ClearanceGeometryHash; }
	FORCEINLINE int32 GetNumObstacles() const { return Obstacles.NumAlive(); }
	/** 当前是否可能有指定通道的形状。索引未建立时保守返回，避免遗漏场外障碍。 */
	FORCEINLINE bool HasActiveShapeLayers(uint8 Mask) const
	{
		return !AliveObstacleHandles.IsEmpty() && (ActiveShapeLayers & Mask) != 0;
	}
	FORCEINLINE TConstArrayView<FWSFBarrierSegment25D> GetBarriers() const { return Barriers; }

	// -------------------------------------------------------------------------
	// 亚格三维形状动态增删查改（自动刷新局部空间桶与交互前缀和，并递增 GeometryRevision）
	// -------------------------------------------------------------------------

	FWSFObstacleId AddObstacle(const FWSFBattleField25D& Field, const FWSFObstacleShape25D& InShape);
	/**
	 * 按输入顺序分配，返回句柄、世代、版本与逐个 AddObstacle 一致，只重建一次索引。
	 * 用于场地批量装配，每批不超过 131072 个形状，目标网格内新旧形状合计不超过 8388608 条桶引用。
	 * 无效网格、非有限几何、索引容量超限时清空 Out 且不改动本场。
	 */
	bool AddObstacles(const FWSFBattleField25D& Field, TConstArrayView<FWSFObstacleShape25D> Shapes,
		TArray<FWSFObstacleId>& Out);
	bool RemoveObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId);
	/** 跳过重复和失效项，返回实际释放数量。批量回收后的世代与空闲槽位顺序等同逐个释放。 */
	int32 RemoveObstacles(const FWSFBattleField25D& Field, TConstArrayView<FWSFObstacleId> Handles);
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
		uint8 BlockingLayerMask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement),
		float MaxInteractClimbHeightDelta = 150.0f) const;

	/** 地形表现可跳过已有独立外观的形状。所有通行和碰撞查询默认保留它们。 */
	bool IsCellCenterBlockedByShapes(
		const FWSFBattleField25D& Field,
		int32 CellX,
		int32 CellY,
		float ProbeRadiusCm,
		float UnitBottomClearanceCm,
		float UnitBodyHeightCm,
		uint8 BlockingLayerMask,
		bool bSkipOwnVisual = false) const;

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
	float CachedMinSlopeBarrierHeightStep = 25.0f;
	FVector2f Origin2D = FVector2f::ZeroVector;
	uint64 GeometryRevision = 0;
	/** 派生显示缓存标记，不参与仿真指纹。 */
	uint64 ShapeRevision = 0;
	/** 全量重建时记录地形指纹。仅增删障碍时复用该值，无需再次扫描高度场。 */
	uint64 ClearanceTerrainHash = 0;
	uint64 ClearanceGeometryHash = 0;

	TWSFGenerationalArena<FWSFObstacleShape25D, FWSFObstacleId> Obstacles;
	TArray<FWSFObstacleId> AliveObstacleHandles;
	TArray<FWSFBarrierSegment25D> Barriers;
	TArray<int32> BarrierCellOffsets;
	TArray<int32> BarrierCellIndices;
	// 流场批量读取已同步的桶范围，避免为每条邻边重复判断几何版本。具体碰撞仍走本类。
	friend class FWSFFlowField25D;
	TArray<int32> ShapeCellOffsets;
	TArray<FWSFObstacleId> ShapeCellHandles;
	TArray<int32> InteractionPrefixSum;
	uint8 ActiveShapeLayers = 0;

private:
	void RefreshAliveHandleCache();
	void RefreshShapeIndex(const FWSFBattleField25D& Field);
	void BuildBarriersFromField(
		const FWSFBattleField25D& Field,
		float MinSlopeBarrierHeightStep,
		TConstArrayView<uint8> ImpassablePaletteFlags);
	void RebuildShapeSpatialIndexAndPrefixSum();
	bool HasUnobstructedInteractionRect(FVector2f PosA, FVector2f PosB, FIntRect* OutBounds = nullptr) const;

	bool FindClosestBlockingNormalAtPosition(
		const FWSFBattleField25D& Field,
		FVector2f ProbePos2D,
		const FWSFMovementBodySpec& BodySpec,
		FVector2f& OutNormal2D) const;
};
