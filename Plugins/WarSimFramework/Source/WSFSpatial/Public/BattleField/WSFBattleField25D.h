// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFBattleField25D.generated.h"

/**
 * @file WSFBattleField25D.h
 * @brief 战术单局纯空间 2.5D 可形变战场高度场底座（仅包含连续地表高程、星际 2 离散悬崖/斜坡、地形调色板索引与精确 2D 网格 DDA 棱线射线检测）。
 *
 * 架构纯洁性契约：
 * - 本文件零水文（水深/水坝/结冰）、零环境照明（篝火）、零元素（浓烟）、零动态障碍标志位污染；
 * - 静态地形不可通行由地形调色板代价（<= 0）与 CliffLevel 悬崖层级表达；
 * - 动态/亚格三维障碍体由 FWSFObstacleField25D（带 [BottomZ, TopZ]）统一管理；
 * - 水深、冰面、火光、浓烟等自然环境图层全部归由 WSFEnvironment 以平行 SoA 数组托管。
 */

/**
 * 2.5D 战术战场高度场极致紧凑单格记录（仅 8 字节，单个 64B 缓存行可容纳 8 个格子）。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFBattleCell
{
	GENERATED_BODY()

	/** 地表基础高程（单位：UE 厘米 cm）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	float BaseHeight = 0.0f;

	/** 星际争霸 2 式离散悬崖层级（不同层级之间仅允许通过 bIsRamp 斜坡格跨越）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	uint8 CliffLevel = 0;

	/** 指向当前战局 TerrainPalette 地形配置资产数组的紧凑 O(1) 索引（静态通行代价与不可通行岩壁均由此驱动）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	uint8 TerrainPaletteIndex = 0;

	/** 是否为连接相邻悬崖层级的斜坡通行格。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	uint8 bIsRamp : 1;

	FWSFBattleCell()
		: bIsRamp(0)
	{
	}

	/** 将单格纯空间几何状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const
	{
		Checksum.AddFloat(BaseHeight);
		Checksum.AddUInt8(CliffLevel);
		Checksum.AddUInt8(TerrainPaletteIndex);
		Checksum.AddBool(bIsRamp != 0);
	}
};

/**
 * 连续内存行优先 2.5D 战术战场空间高度场。
 * 提供 O(1) 网格寻址、双线性地表高程与坡度梯度采样、星际 2 悬崖斜坡邻接通行判定、
 * 战时弹坑/土垒平滑高程形变，以及基于精确 2D 网格 DDA 步进的零漏检 3D 地表棱线射线遮挡查询。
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

	/** 采样给定 2D 世界位置处的地表二维坡度偏导梯度 (dh/dx, dh/dy)。 */
	FVector2f SampleSlopeGradient(FVector2f WorldPos2D) const;

	/**
	 * 星际争霸 2 式相邻格（含对角邻格）悬崖/斜坡通行判定：
	 * - 若两格 CliffLevel 差值 > 1，或差值 == 1 但两端均非斜坡（!bIsRamp），返回 false；
	 * - 若 |To.BaseHeight - From.BaseHeight| > MaxClimbHeightDelta（>=0 时启用），返回 false。
	 */
	bool CanTraverseBetweenAdjacentCells(
		int32 FromX,
		int32 FromY,
		int32 ToX,
		int32 ToY,
		float MaxClimbHeightDelta) const;

	/**
	 * 在圆形区域内按 SmoothStep 径向平滑抬升或下陷地表 BaseHeight（如巨石砸坑、土垒隆起），
	 * 当 CliffStepHeight > 0 时自动同步更新非斜坡格的离散 CliffLevel。
	 * @return 若至少有 1 个格子的高程或悬崖层级发生实质改变，返回 true（供上层触发动态网格、障碍屏障与流场脏刷新）。
	 */
	bool DeformHeightCircle(
		FVector2f WorldCenter,
		float WorldRadius,
		float HeightDelta,
		float CliffStepHeight = 200.0f);

	/**
	 * 基于精确 2D 网格 DDA（Amanatides & Woo Fast Voxel Traversal）的三维线段 [Start3D -> End3D] 纯地表高程棱线遮挡射线检测：
	 * - 逐格精确步进射线穿过的每一个网格（无最大采样步数截断，任意超远射程下绝不漏检单格山脊/陡崖棱线）；
	 * - 在每格进入/中点/离开处校验三维射线高度是否低于 `SampleGroundHeight + RidgeClearanceCm`；
	 * - 城墙、矮拒马、门楣等立体实体障碍的精确三维求交交由 FWSFObstacleField25D::RaycastShapes3D / RaycastBattleFieldAndShapes3D 处理。
	 */
	bool RaycastHeightField25D(
		const FVector3f& Start3D,
		const FVector3f& End3D,
		float RidgeClearanceCm,
		float& OutHitFraction,
		FIntPoint& OutBlockedCell) const;

	/** 将整张高度场的尺寸、原点与全部网格状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};
