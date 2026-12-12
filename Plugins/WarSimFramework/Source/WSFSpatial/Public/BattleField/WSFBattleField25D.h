// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFBattleField25D.generated.h"

/**
 * @file WSFBattleField25D.h
 * @brief 战术单局 2.5D 可形变战场高度场空间底座（连续高程 + 星际 2 离散悬崖/斜坡 + 空间阻挡掩码 + 精确网格 DDA 3D 射线遮挡）。
 */

/**
 * 2.5D 战场单格空间阻挡、承载与视线遮蔽位标志。
 * 保持纯几何与空间通行/可见性语义，零具体元素反应逻辑耦合。
 */
UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EWSFCellObstacleFlags : uint8
{
	None               = 0 UMETA(Hidden),
	/** 静态不可通行硬阻挡（如山体岩壁、永久城墙）。 */
	StaticBlock        = 1 << 0,
	/** 动态可交互/可摧毁硬阻挡（如城门、拒马、鹿角、落石堆）。 */
	DynamicBlock       = 1 << 1,
	/** 半身掩体（不阻断步兵通行，但可为远程平射与防御判定提供掩护参考）。 */
	PartialCover       = 1 << 2,
	/** 静态光源锚点（如战场固定篝火、烽火台，供上层夜战照明场采集）。 */
	LightSource        = 1 << 3,
	/** 蓄水水坝阻挡（既阻挡单位通行，也在水文模拟中拦截上游水体，决堤清除后触发洪水漫灌）。 */
	WaterDam           = 1 << 4,
	/** 水面固体承载桥面（如严寒冻结的冰层或浮桥，使单位直接踏冰/过桥通行，绕过液态涉水减速与深水禁行）。 */
	SolidSurfaceBridge = 1 << 5,
	/** 空间视线遮蔽标志（如水火相激生成的浓烟区或局部迷雾，由上层环境系统同步，供视线射线遮挡检测）。 */
	VisionObscured     = 1 << 6
};
ENUM_CLASS_FLAGS(EWSFCellObstacleFlags);

/**
 * 2.5D 战术战场高度场紧凑缓存友好单格记录（每格仅 12 字节）。
 * 融合连续地表高程、动态水深、星际争霸 2 式离散悬崖层级（CliffLevel）与斜坡（bIsRamp）、地形调色板索引与空间阻挡掩码。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFBattleCell
{
	GENERATED_BODY()

	/** 地表基础高程（单位：UE 厘米 cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	float BaseHeight = 0.0f;

	/** 地表之上的积水/流水深度（单位：UE 厘米 cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	float WaterDepth = 0.0f;

	/** 星际争霸 2 式离散悬崖层级（不同层级之间仅允许通过 bIsRamp 斜坡格跨越）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	uint8 CliffLevel = 0;

	/** 指向当前战局 TerrainPalette 地形配置资产数组的紧凑 O(1) 索引。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	uint8 TerrainPaletteIndex = 0;

	/** EWSFCellObstacleFlags 位掩码组合。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField", Meta = (Bitmask, BitmaskEnum = "/Script/WSFSpatial.EWSFCellObstacleFlags"))
	uint8 ObstacleFlags = 0;

	/** 是否为连接相邻悬崖层级的斜坡通行格。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	uint8 bIsRamp : 1;

	FWSFBattleCell()
		: bIsRamp(0)
	{
	}

	/** 包含水柱厚度在内的表面总高程（BaseHeight + WaterDepth）。 */
	FORCEINLINE float GetSurfaceHeight() const
	{
		return BaseHeight + WaterDepth;
	}

	/** 默认硬阻挡掩码（静态墙体 | 动态路障 | 完好水坝）。 */
	static constexpr uint8 DefaultBlockingMask = static_cast<uint8>(EWSFCellObstacleFlags::StaticBlock)
		| static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock)
		| static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);

	/** 当前格子是否被硬阻挡占据（按默认阻挡掩码判断）。 */
	FORCEINLINE bool IsBlocked() const
	{
		return (ObstacleFlags & DefaultBlockingMask) != 0;
	}

	/** 按自定义阻挡位掩码判断当前格子是否阻挡（例如攻城冲车可定制忽略 DynamicBlock 的掩码）。 */
	FORCEINLINE bool IsBlockedByMask(uint8 CustomBlockingMask) const
	{
		return (ObstacleFlags & CustomBlockingMask) != 0;
	}

	/** 当前格子是否存在大于零的水体。 */
	FORCEINLINE bool HasWater() const
	{
		return WaterDepth > KINDA_SMALL_NUMBER;
	}

	/** 当前格子是否表现为液态涉水（存在水深且表面未被冰层/浮桥 SolidSurfaceBridge 覆盖）。 */
	FORCEINLINE bool HasLiquidWater() const
	{
		return HasWater() && !HasObstacleFlag(EWSFCellObstacleFlags::SolidSurfaceBridge);
	}

	/** 检查是否包含指定的阻挡/空间属性位标志。 */
	FORCEINLINE bool HasObstacleFlag(EWSFCellObstacleFlags Flag) const
	{
		return (ObstacleFlags & static_cast<uint8>(Flag)) != 0;
	}

	/** 将单格几何与空间状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const
	{
		Checksum.AddFloat(BaseHeight);
		Checksum.AddFloat(WaterDepth);
		Checksum.AddUInt8(CliffLevel);
		Checksum.AddUInt8(TerrainPaletteIndex);
		Checksum.AddUInt8(ObstacleFlags);
		Checksum.AddBool(bIsRamp != 0);
	}
};

/**
 * 连续内存行优先 2.5D 战术战场空间高度场。
 * 提供 O(1) 网格寻址、双线性地表/水面高程与坡度梯度采样、星际 2 悬崖斜坡邻接通行判定、
 * 战时弹坑/土垒高程形变、动态矩形阻挡改写，以及基于精确 2D 网格 DDA 步进的零漏检 3D 地形/障碍射线遮挡查询。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFBattleField25D
{
	GENERATED_BODY()

public:
	/** 行优先连续网格数组（线性下标 Index = Y * GridWidth + X）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	TArray<FWSFBattleCell> Cells;

	/** X 轴方向网格列数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|BattleField")
	int32 GridWidth = 0;

	/** Y 轴方向网格行数。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|BattleField")
	int32 GridHeight = 0;

	/** 单个正方形格子的世界边长（单位 cm，默认 100.0f = 1 米）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|BattleField")
	float CellSize = 100.0f;

	/** 网格 (0, 0) 最小角点对应的世界 XY 坐标（按 UE 5.9 UHT 铁律，FVector2f 不标记 BlueprintRead*）。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|BattleField")
	FVector2f Origin2D = FVector2f::ZeroVector;

public:
	/** 分配并以给定默认格数据初始化 2.5D 高度场。 */
	void Initialize(
		int32 InGridWidth,
		int32 InGridHeight,
		float InCellSize = 100.0f,
		FVector2f InOrigin2D = FVector2f::ZeroVector,
		const FWSFBattleCell& DefaultCell = FWSFBattleCell());

	/** 清空网格尺寸与底层存储。 */
	void Reset();

	FORCEINLINE bool IsValidGrid() const
	{
		return GridWidth > 0 && GridHeight > 0 && CellSize > KINDA_SMALL_NUMBER && Cells.Num() == (GridWidth * GridHeight);
	}

	FORCEINLINE int32 GetNumCells() const
	{
		return Cells.Num();
	}

	/** 将 2D 世界坐标转换为离散网格整数坐标（不裁剪越界，供调用方配合 IsValidCell 判断）。 */
	FORCEINLINE FIntPoint WorldToCell(FVector2f WorldPos2D) const
	{
		const float InvCellSize = (CellSize > KINDA_SMALL_NUMBER) ? (1.0f / CellSize) : 0.0f;
		const int32 CellX = FMath::FloorToInt((WorldPos2D.X - Origin2D.X) * InvCellSize);
		const int32 CellY = FMath::FloorToInt((WorldPos2D.Y - Origin2D.Y) * InvCellSize);
		return FIntPoint(CellX, CellY);
	}

	/** 获取格子 (CellX, CellY) 中心点的 2D 世界坐标。 */
	FORCEINLINE FVector2f CellToWorldCenter(int32 CellX, int32 CellY) const
	{
		return FVector2f(
			Origin2D.X + (static_cast<float>(CellX) + 0.5f) * CellSize,
			Origin2D.Y + (static_cast<float>(CellY) + 0.5f) * CellSize);
	}

	FORCEINLINE FVector2f CellToWorldCenter(FIntPoint CellCoord) const
	{
		return CellToWorldCenter(CellCoord.X, CellCoord.Y);
	}

	FORCEINLINE bool IsValidCell(int32 CellX, int32 CellY) const
	{
		return CellX >= 0 && CellX < GridWidth && CellY >= 0 && CellY < GridHeight;
	}

	FORCEINLINE bool IsValidCell(FIntPoint CellCoord) const
	{
		return IsValidCell(CellCoord.X, CellCoord.Y);
	}

	FORCEINLINE int32 GetCellIndex(int32 CellX, int32 CellY) const
	{
		return CellY * GridWidth + CellX;
	}

	FORCEINLINE int32 GetCellIndex(FIntPoint CellCoord) const
	{
		return GetCellIndex(CellCoord.X, CellCoord.Y);
	}

	FORCEINLINE const FWSFBattleCell& GetCell(int32 CellX, int32 CellY) const
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	FORCEINLINE const FWSFBattleCell& GetCell(FIntPoint CellCoord) const
	{
		return GetCell(CellCoord.X, CellCoord.Y);
	}

	FORCEINLINE FWSFBattleCell& GetCellMutable(int32 CellX, int32 CellY)
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	FORCEINLINE FWSFBattleCell& GetCellMutable(FIntPoint CellCoord)
	{
		return GetCellMutable(CellCoord.X, CellCoord.Y);
	}

	/** 基于周围 4 个格子中心点双线性插值采样地表基础高程 BaseHeight。 */
	float SampleGroundHeight(FVector2f WorldPos2D) const;

	/** 基于周围 4 个格子中心点双线性插值采样表面高程（BaseHeight + WaterDepth）。 */
	float SampleSurfaceHeight(FVector2f WorldPos2D) const;

	/** 采样给定 2D 世界位置处的地表二维坡度偏导梯度 (dh/dx, dh/dy)。 */
	FVector2f SampleSlopeGradient(FVector2f WorldPos2D) const;

	/**
	 * 星际争霸 2 式相邻格（含对角邻格）悬崖/斜坡通行判定：
	 * - 若任一格命中 BlockingMask 硬阻挡，返回 false；
	 * - 若两格 CliffLevel 差值 > 1，或差值 == 1 但两端均非斜坡（!bIsRamp），返回 false；
	 * - 若 |To.BaseHeight - From.BaseHeight| > MaxClimbHeightDelta（>=0 时启用），返回 false。
	 */
	bool CanTraverseBetweenAdjacentCells(
		int32 FromX,
		int32 FromY,
		int32 ToX,
		int32 ToY,
		float MaxClimbHeightDelta,
		uint8 BlockingMask = FWSFBattleCell::DefaultBlockingMask) const;

	/**
	 * 在圆形区域内按 SmoothStep 径向平滑抬升或下陷地表 BaseHeight（如巨石砸坑、土垒隆起），
	 * 当 CliffStepHeight > 0 时自动同步更新非斜坡格的离散 CliffLevel。
	 * @return 若至少有 1 个格子的高程或悬崖层级发生实质改变，返回 true（供上层触发动态网格与流场脏刷新）。
	 */
	bool DeformHeightCircle(
		FVector2f WorldCenter,
		float WorldRadius,
		float HeightDelta,
		float CliffStepHeight = 200.0f);

	/**
	 * 对世界空间轴对齐矩形 [WorldMin, WorldMax] 覆盖的所有网格批量置位或清除 ObstacleFlags。
	 * @return 若至少有 1 个格子的 ObstacleFlags 位掩码发生改变，返回 true。
	 */
	bool SetDynamicObstacleRect(
		FVector2f WorldMin,
		FVector2f WorldMax,
		uint8 FlagsToSet,
		uint8 FlagsToClear);

	FORCEINLINE bool SetDynamicObstacleRect(
		FVector2f WorldMin,
		FVector2f WorldMax,
		EWSFCellObstacleFlags FlagsToSet,
		EWSFCellObstacleFlags FlagsToClear = EWSFCellObstacleFlags::None)
	{
		return SetDynamicObstacleRect(WorldMin, WorldMax, static_cast<uint8>(FlagsToSet), static_cast<uint8>(FlagsToClear));
	}

	/**
	 * 基于精确 2D 网格 DDA（Amanatides & Woo Fast Voxel Traversal）的三维线段 [Start3D -> End3D] 地形与障碍遮挡射线检测：
	 * - 逐格精确步进射线穿过的每一个网格（无最大采样步数截断，任意超远射程下绝不漏检 1 格宽薄墙、浓烟区或对角拼接墙缝）；
	 * - 在每格进入/中点/离开处校验三维射线高度是否低于 `SampleGroundHeight + RidgeClearanceCm` 山脊棱线；
	 * - 命中阻挡时返回 true，并输出精确归一化命中比例 OutHitFraction ∈ [0..1] 与首个阻挡格坐标 OutBlockedCell。
	 */
	bool RaycastHeightField25D(
		const FVector3f& Start3D,
		const FVector3f& End3D,
		float RidgeClearanceCm,
		uint8 BlockingObstacleMask,
		float& OutHitFraction,
		FIntPoint& OutBlockedCell) const;

	/** 将整张高度场的尺寸、原点与全部网格状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};
