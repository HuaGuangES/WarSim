// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/WSFGenerationalArena.h"
#include "Determinism/WSFChecksum.h"
#include "Types/WSFHandleTypes.h"
#include "WSFObstacleField25D.generated.h"

/**
 * @file WSFObstacleField25D.h
 * @brief 战术单局 2.5D 亚格级三维基本形状障碍与连续悬崖屏障几何约束层。
 *
 * 架构职责：
 * 1. 弥补纯网格 EWSFCellObstacleFlags 颗粒度过粗的短板，支持带三维世界高度区间 [BottomZ, TopZ] 的亚格圆形（Circle）与任意偏航角矩形（OrientedBox）障碍体；
 * 2. 自动从 FWSFBattleField25D 提取地图外边界、离散悬崖断层（CliffLevel）与硬阻挡格边为连续屏障线段桶（BarrierCells）；
 * 3. 吸收星际 2 / RTSMovement 连续导航几何四原语：
 *    - IsFree（亚格圆盘真实距离净空，相切合法）；
 *    - IsCorridorClear（扫掠胶囊体走廊无阻挡快检，支撑开阔地免寻路直达与折线拉直）；
 *    - ClipMotion（轴向/切向滑墙 + 二分前缀位移硬裁剪，保证推挤绝不掉下悬崖或穿入障碍）；
 *    - CanInteractLocally（基于二维前缀和 O(1) 快筛 + 零半径连线精检，杜绝隔墙/隔断崖单位隔空互相推挤）；
 * 4. 提供精确的 3D 线段对三维圆柱/旋转箱体障碍求交，实现“矮拒马挡骑兵不挡箭、高门楣过步骑不过井阑/高抛弹道”的演义写实物理规则。
 */

/**
 * 战术战场上动态可交互/可摧毁空间障碍物（城门、水坝、拒马、鹿角、落石堆、土墙）强类型世代句柄。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFObstacleId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFObstacleId)
};

/**
 * 亚格三维基本形状障碍几何类别。
 */
UENUM(BlueprintType)
enum class EWSFObstacleShapeKind : uint8
{
	/** 三维有限高直立圆柱体（由 Center2D + Radius + [BottomZ, TopZ] 定义，如巨石、烽火台、箭塔立柱）。 */
	Circle      = 0,
	/** 三维有限高轴对齐或任意水平偏航角旋转箱体（由 Center2D + HalfExtents2D + YawRadians + [BottomZ, TopZ] 定义，如拒马排、城门、门楣横梁、斜向盾墙）。 */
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

	/** 空间阻挡属性位掩码（对应 EWSFCellObstacleFlags，默认 DynamicBlock，供特定兵种按掩码过滤）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle", Meta = (Bitmask, BitmaskEnum = "/Script/WSFSpatial.EWSFCellObstacleFlags"))
	uint8 ObstacleFlags = static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock);

	/** 是否参与地面单位运动与推挤阻挡（IsFree / IsCorridorClear / ClipMotion / CanInteractLocally）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	bool bBlocksMovement = true;

	/** 是否参与三维弹道与视线射线阻挡（RaycastShapes3D / RaycastBattleFieldAndShapes3D）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	bool bBlocksProjectiles = true;

	/** 当前是否处于激活生效状态（例如城门开启时可置为 false，关闭时置为 true，无需反复销毁句柄）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Obstacle")
	bool bEnabled = true;

	/** 由 WSFFloatMath::SinCosRad(YawRadians) 预计算的确定性局部 X 单位轴（仅供几何内核高速变换使用）。 */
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

	/** 快速构造相对于战场当地地面高程 [LocalBottomOffset, LocalTopOffset] 的圆柱形障碍定义。 */
	static FWSFObstacleShape25D MakeGroundRelativeCircle(
		const FWSFBattleField25D& Field,
		FVector2f InCenter2D,
		float InRadius,
		float LocalBottomOffsetCm = 0.0f,
		float LocalTopOffsetCm = 300.0f,
		uint8 InObstacleFlags = static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock));

	/** 快速构造相对于战场当地地面高程 [LocalBottomOffset, LocalTopOffset] 的有向箱体（AABB / OBB）障碍定义。 */
	static FWSFObstacleShape25D MakeGroundRelativeBox(
		const FWSFBattleField25D& Field,
		FVector2f InCenter2D,
		FVector2f InHalfExtents2D,
		float InYawRadians = 0.0f,
		float LocalBottomOffsetCm = 0.0f,
		float LocalTopOffsetCm = 300.0f,
		uint8 InObstacleFlags = static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock));

	/** 将形状语义字段写入确定性状态指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

/**
 * 地面运动实体的三维物理碰撞与通行能力规格（供 IsFree / IsCorridorClear / ClipMotion / 战术 A* 统一消费）。
 */
struct WSFSPATIAL_API FWSFMovementBodySpec
{
	/** 单位在水平 XY 平面上的圆形碰撞净空半径（单位 cm，0 表示点查询）。 */
	float Radius = 35.0f;

	/** 单位顶部相对于脚下地表的身高（单位 cm，例如步兵 180，骑兵 230，高大攻城井阑 380；<= 0 表示无限高，与任意高度障碍相交）。 */
	float BodyHeight = 180.0f;

	/** 单位底部相对于脚下地表的离地净空（单位 cm，默认 0）。 */
	float BottomClearance = 0.0f;

	/** 判定为硬阻挡的 EWSFCellObstacleFlags 位掩码（默认 StaticBlock | DynamicBlock | WaterDam）。 */
	uint8 BlockingMask = FWSFBattleCell::DefaultBlockingMask;

	/** 相邻格步进允许的最大地表高程阶跃差（单位 cm，< 0 表示不限制连续坡度高差）。 */
	float MaxClimbHeightDelta = 150.0f;

	/** 判定为深水的液态水深阈值（单位 cm，默认 120.0f）。 */
	float DeepWaterThreshold = 120.0f;

	/** 是否允许进入水深 >= DeepWaterThreshold 的液态深水区（普通陆军为 false，水师船只为 true）。 */
	bool bAllowDeepWater = false;
};

/**
 * 从 2.5D 高度场提取的连续不可跨越屏障线段（地图外边界、离散悬崖断层边、整格硬阻挡边界）。
 */
struct WSFSPATIAL_API FWSFBarrierSegment25D
{
	/** 屏障线段世界 2D 起点。 */
	FVector2f PointA = FVector2f::ZeroVector;

	/** 屏障线段世界 2D 终点。 */
	FVector2f PointB = FVector2f::ZeroVector;

	/**
	 * 若为 0，表示无条件物理边界（地图外框或不可跨越的星际 2 悬崖断层边，任何地面兵种均不可跨越）；
	 * 若非 0，表示由网格 ObstacleFlags 产生的阻挡边，仅当 (ObstacleFlags & BodySpec.BlockingMask) != 0 时生效。
	 */
	uint8 ObstacleFlags = 0;
};

/**
 * 三维综合射线检测（2.5D 高度场地形棱线 + 亚格三维形状障碍）命中结果。
 */
struct WSFSPATIAL_API FWSFSpatialRayHit3D
{
	/** 是否发生阻挡命中。 */
	bool bBlocked = false;

	/** 沿线段 [Start3D -> End3D] 的归一化命中比例 ∈ [0.0, 1.0]。 */
	float HitFraction = 1.0f;

	/** 世界空间精确命中点坐标。 */
	FVector3f HitLocation = FVector3f::ZeroVector;

	/** 世界空间命中表面外法线（地形棱线命中时近似朝上或朝射线反向，形状命中时为精确圆柱/箱体表面法线）。 */
	FVector3f HitNormal = FVector3f(0.0f, 0.0f, 1.0f);

	/** 若命中亚格三维形状，记录对应的强类型障碍句柄；若命中地形高度场/网格阻挡，则为无效句柄。 */
	FWSFObstacleId HitObstacleId;

	/** 若命中网格阻挡或地形棱线（或形状所在网格），记录对应网格坐标。 */
	FIntPoint BlockedCell = FIntPoint(INDEX_NONE, INDEX_NONE);
};

/**
 * 2.5D 战场亚格三维形状与连续屏障几何约束场。
 *
 * 多线程安全性契约：
 * - 修改期（RebuildFromField / AddObstacle / UpdateObstacle / SetObstacleEnabled / RemoveObstacle）：主仿真线程串行调用；
 * - 查询期（IsFree / IsCorridorClear / ClipMotion / CanInteractLocally / Raycast*）：所有成员完全只读（无可变内部状态），
 *   100% 安全支持在 ParallelFor 多线程运动学推挤与弹道射线阶段并发调用！
 */
class WSFSPATIAL_API FWSFObstacleField25D
{
public:
	FWSFObstacleField25D() = default;

	/** 清空所有动态形状、屏障线段与空间加速索引，并将版本号归零。 */
	void Reset();

	/**
	 * 绑定目标高度场尺寸并全量重建地图边界屏障、悬崖断层屏障、形状分桶索引与二维局部交互前缀和表。
	 * 在战场初始化、地形弹坑高程形变（DeformHeightCircle）或网格级矩形阻挡变更（SetDynamicObstacleRect）后调用。
	 */
	void RebuildFromField(const FWSFBattleField25D& Field);

	/** 当前空间几何场是否已与给定高度场维度同步构建就绪。 */
	FORCEINLINE bool IsSynchronizedWithField(const FWSFBattleField25D& Field) const
	{
		return Field.IsValidGrid()
			&& GridWidth == Field.GridWidth
			&& GridHeight == Field.GridHeight
			&& FMath::IsNearlyEqual(CellSize, Field.CellSize, 1.0e-4f)
			&& Origin2D.Equals(Field.Origin2D, 1.0e-4f)
			&& InteractionPrefixSum.Num() == (GridWidth + 1) * (GridHeight + 1);
	}

	/** 获取单调递增的几何修订版本号（任何地形重建或动态障碍增删改均会递增，供上层战术路径缓存自动失效）。 */
	FORCEINLINE uint64 GetGeometryRevision() const { return GeometryRevision; }

	/** 获取当前存活的亚格形状障碍总数。 */
	FORCEINLINE int32 GetNumObstacles() const { return Obstacles.NumAlive(); }

	/** 获取当前提取的连续屏障线段只读视图（供 WSFSandbox 可视化调试绘制）。 */
	FORCEINLINE TConstArrayView<FWSFBarrierSegment25D> GetBarriers() const { return Barriers; }

	// -------------------------------------------------------------------------
	// 亚格三维形状动态增删查改（自动刷新局部空间桶与交互前缀和，并递增 GeometryRevision）
	// -------------------------------------------------------------------------

	/** 注册一个新的亚格三维形状障碍（结合给定 Field 立即同步空间索引），返回强类型世代句柄。 */
	FWSFObstacleId AddObstacle(const FWSFBattleField25D& Field, const FWSFObstacleShape25D& InShape);

	/** 移除指定句柄的亚格障碍（结合给定 Field 同步刷新空间索引）；若句柄无效或已过期则返回 false。 */
	bool RemoveObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId);

	/** 原地切换指定障碍的激活开关（如城门开启/关闭），若状态发生实质变化则刷新索引并递增 GeometryRevision。 */
	bool SetObstacleEnabled(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId, bool bNewEnabled);

	/** 替换更新既有句柄对应的形状几何参数（如可变形/升降机关），成功返回 true。 */
	bool UpdateObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId, const FWSFObstacleShape25D& NewShape);

	/** 按世代句柄只读查询障碍形状指针（无效返回 nullptr）。 */
	const FWSFObstacleShape25D* FindObstacle(FWSFObstacleId ObstacleId) const;

	/** 按确定性槽位升序只读遍历所有存活的亚格三维形状障碍（读取预构建的只读句柄表，不触碰任何 mutable 计数，100% ParallelFor 安全）。 */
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

	/**
	 * 【原语 1：Free】亚格级三维包络圆盘净空测试：
	 * 校验以 WorldPos2D 为中心、符合 BodySpec（水平半径 Radius + 相对地表高度区间 [BottomClearance, BodyHeight]）的实体是否完全合法无碰撞。
	 * - 包含地图外框安全边距、底层网格阻挡/深水校验、到悬崖/阻挡屏障线段的精确欧氏距离（相切合法），以及到所有垂直高度相交的亚格三维形状的精确距离。
	 * - ExtraCandidateShape 可选传入一个“尚未正式提交”的候选形状（供动态障碍生成前的冲突检测与逃逸搜索零拷贝复用）。
	 */
	bool IsFree(
		const FWSFBattleField25D& Field,
		FVector2f WorldPos2D,
		const FWSFMovementBodySpec& BodySpec,
		const FWSFObstacleShape25D* ExtraCandidateShape = nullptr) const;

	/**
	 * 【原语 2：Clear】扫掠胶囊体连续走廊无阻挡测试：
	 * 校验符合 BodySpec 的实体从 Start2D 沿直线平移至 End2D 的完整扫掠胶囊体走廊是否全程通畅无阻挡（含沿途深水/爬坡高差、悬崖屏障与垂直重叠的亚格三维形状）。
	 */
	bool IsCorridorClear(
		const FWSFBattleField25D& Field,
		FVector2f Start2D,
		FVector2f End2D,
		const FWSFMovementBodySpec& BodySpec,
		const FWSFObstacleShape25D* ExtraCandidateShape = nullptr) const;

	/**
	 * 【原语 3：Clip】连续位移硬裁剪与光滑滑墙（防推下悬崖/防穿模终极安全阀）：
	 * - 若当前位置已非法，返回零位移以阻止进一步穿透；
	 * - 若 DesiredMotion 全程通畅，原样返回 DesiredMotion；
	 * - 若受阻：依次尝试正交轴向滑移（Axis Slide）与最近碰撞表面切向滑墙（Tangent Slide，适配圆形巨石与斜向 45° 拒马墙），
	 *   若均无法滑移，则通过固定 16 步精确二分查找返回最大合法前进前缀位移。
	 */
	FVector2f ClipMotion(
		const FWSFBattleField25D& Field,
		FVector2f Position2D,
		FVector2f DesiredMotion2D,
		const FWSFMovementBodySpec& BodySpec) const;

	/**
	 * 【原语 4：Interacts】局部物理接触与避障交互资格判定：
	 * - 第一级：通过 (GridWidth+1)x(GridHeight+1) 二维前缀和表执行 O(1) 闭合包围盒无阻挡证明（开阔地 4 次整数加减直接放行）；
	 * - 第二级：若包围盒内存在悬崖或障碍，回退至精确零半径三维高度包络连线遮挡测试；
	 * - 作用：彻底防止一墙之隔或悬崖上下两层的士兵在 SpatialHash 搜索半径内隔空互相推挤！
	 */
	bool CanInteractLocally(
		const FWSFBattleField25D& Field,
		FVector2f PosA,
		FVector2f PosB,
		float VerticalProbeHeightCm = 180.0f,
		uint8 BlockingMask = FWSFBattleCell::DefaultBlockingMask) const;

	/**
	 * 判断给定网格单元 (CellX, CellY) 的中心点是否被当前激活且垂直重叠的亚格三维形状阻挡。
	 */
	bool IsCellCenterBlockedByShapes(
		const FWSFBattleField25D& Field,
		int32 CellX,
		int32 CellY,
		float ProbeRadiusCm,
		float UnitBottomClearanceCm,
		float UnitBodyHeightCm,
		uint8 BlockingMask) const;

	/**
	 * 判断相邻两格中心连线 [(FromX, FromY) -> (ToX, ToY)] 是否被垂直重叠的亚格三维形状拦截
	 * （防止恰好处在两格交界线上的薄城门、薄盾墙或悬空门楣因未覆盖任一格中心而在宏观流场中漏检）。
	 */
	bool IsCellStepBlockedByShapes(
		const FWSFBattleField25D& Field,
		int32 FromX,
		int32 FromY,
		int32 ToX,
		int32 ToY,
		float ProbeRadiusCm,
		float UnitBottomClearanceCm,
		float UnitBodyHeightCm,
		uint8 BlockingMask) const;

	// -------------------------------------------------------------------------
	// 三维弹道与视线精确射线检测
	// -------------------------------------------------------------------------

	/**
	 * 仅针对所有激活且 bBlocksProjectiles == true 的亚格三维形状（有限高圆柱体 + 有限高有向箱体）执行精确三维线段求交。
	 * @return 若命中任一满足 BlockingMask 的三维形状则返回 true，并输出最近命中参数。
	 */
	bool RaycastShapes3D(
		const FVector3f& Start3D,
		const FVector3f& End3D,
		uint8 BlockingMask,
		FWSFSpatialRayHit3D& OutHit) const;

	/**
	 * 综合 2.5D 高度场（地形双线性棱线 + 网格离散掩码 DDA）与亚格三维形状（[BottomZ, TopZ] 圆柱/有向箱体）的统一 3D 射线遮挡查询：
	 * 自动比较地形命中与亚格三维形状命中的先后顺序，返回最先拦截射线的精确结果。
	 */
	bool RaycastBattleFieldAndShapes3D(
		const FWSFBattleField25D& Field,
		const FVector3f& Start3D,
		const FVector3f& End3D,
		float TerrainRidgeClearanceCm,
		uint8 CellBlockingMask,
		uint8 ShapeBlockingMask,
		FWSFSpatialRayHit3D& OutHit) const;

	/** 将所有激活障碍物、屏障与几何版本号写入确定性状态指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;

	/** 测试给定单个三维形状在指定垂直区间 [AgentBottomZ, AgentTopZ] 下是否阻挡二维圆盘 (WorldPos2D, Radius)。 */
	static bool DoesShapeBlockDisc25D(
		const FWSFObstacleShape25D& Shape,
		FVector2f WorldPos2D,
		float Radius,
		float AgentBottomZ,
		float AgentTopZ,
		bool bInfiniteAgentHeight,
		uint8 BlockingMask);

	/** 测试给定单个三维形状在指定垂直包络 [SegmentMinBottomZ, SegmentMaxTopZ] 下是否阻挡二维扫掠胶囊体 ([Start2D -> End2D], Radius)。 */
	static bool DoesShapeBlockCapsule25D(
		const FWSFObstacleShape25D& Shape,
		FVector2f Start2D,
		FVector2f End2D,
		float Radius,
		float SegmentMinBottomZ,
		float SegmentMaxTopZ,
		bool bInfiniteAgentHeight,
		uint8 BlockingMask);

private:
	int32 GridWidth = 0;
	int32 GridHeight = 0;
	float CellSize = 100.0f;
	FVector2f Origin2D = FVector2f::ZeroVector;
	uint64 GeometryRevision = 0;

	/** 确定性世代对象池管理的亚格三维形状集合。 */
	TWSFGenerationalArena<FWSFObstacleShape25D, FWSFObstacleId> Obstacles;

	/** 按物理槽位升序缓存的存活形状句柄表（使全部 const 查询路径零 mutable 状态写入，100% 多线程只读安全）。 */
	TArray<FWSFObstacleId> AliveObstacleHandles;

	/** 从高度场提取的连续屏障线段表。 */
	TArray<FWSFBarrierSegment25D> Barriers;

	/** 扁平化 CSR 网格分桶：每格关联的屏障线段下标范围 [BarrierCellOffsets[Cell], BarrierCellOffsets[Cell + 1])。 */
	TArray<int32> BarrierCellOffsets;
	TArray<int32> BarrierCellIndices;

	/** 扁平化 CSR 网格分桶：每格关联的活跃形状句柄列表 [ShapeCellOffsets[Cell], ShapeCellOffsets[Cell + 1])。 */
	TArray<int32> ShapeCellOffsets;
	TArray<FWSFObstacleId> ShapeCellHandles;

	/**
	 * (GridWidth + 1) x (GridHeight + 1) 二维前缀和表：
	 * 统计任意矩形网格区间内包含屏障、整格硬阻挡或运动阻挡形状的格子数量，实现 CanInteractLocally 的 O(1) 无阻挡证明。
	 */
	TArray<int32> InteractionPrefixSum;

private:
	void RefreshAliveHandleCache();
	void BuildBarriersFromField(const FWSFBattleField25D& Field);
	void RebuildShapeSpatialIndexAndPrefixSum(const FWSFBattleField25D& Field);
	bool HasUnobstructedInteractionRect(FVector2f PosA, FVector2f PosB) const;

	bool FindClosestBlockingNormalAtPosition(
		const FWSFBattleField25D& Field,
		FVector2f ProbePos2D,
		const FWSFMovementBodySpec& BodySpec,
		FVector2f& OutNormal2D) const;
};
