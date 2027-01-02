// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "Misc/Crc.h"
#include "Serialization/StructuredArchive.h"
#include "WSFGridDimensions.h"
#include "WSFBattleField25D.generated.h"

/**
 * @file WSFBattleField25D.h
 * @brief 战术单局纯空间 2.5D 可形变连续高度场底座（仅包含连续地表高程、地形调色板索引、连续陡坡通行判定与精确 2D 网格 DDA 棱线射线检测）。
 *
 * 架构纯洁性契约：
 * - 本文件零离散阶梯平面束缚（无缝兼容任意 UE Landscape 自然起伏地形与人工高台斜坡），零水文/光照/烟雾/动态障碍污染；
 * - 静态地形不可通行由地形调色板代价（<= 0）与相邻格连续高差阈值（MaxClimbHeightDelta）共同驱动；
 * - 动态/亚格三维障碍体由 FWSFObstacleField25D（带 [BottomZ, TopZ] 与纯物理通道掩码）统一管理；
 * - 水深、冰面、火光、浓烟等自然环境图层全部归由 WSFEnvironment 以平行 SoA 数组托管。
 */

/**
 * 2.5D 战术战场连续高度场极致紧凑单格记录（仅 8 字节，单个 64B 缓存行可容纳 8 个格子）。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFBattleCell
{
	GENERATED_BODY()

	/** 地表基础高程（单位：UE 厘米 cm，支持任意连绵起伏与战时平滑形变）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	float BaseHeight = 0.0f;

	/** 主导地表的本地编号。纯地面直接查此编号，混合地面的连续属性另由场地配方索引。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|BattleField")
	uint8 TerrainPaletteIndex = 0;

	/** 首次改权重时固定的底色编号。透明部分始终补这个底层，避免主导地表反过来改变颜色。 */
	UPROPERTY(SaveGame)
	uint8 BaseSurfaceIndex = 0;

	/** 序列化兼容标记。0 表示主编号本身就是底色，1 表示已保存独立底色。历史值 2 只在读入时使用。 */
	UPROPERTY(SaveGame)
	uint8 SurfaceMode = 0;

	FORCEINLINE uint8 VisualBase() const { return SurfaceMode ? BaseSurfaceIndex : TerrainPaletteIndex; }

	/** 只能在创建底图或替换底色时调用。已有权重的区域随后统一推导主编号。 */
	void SetVisualBase(uint8 Slot)
	{
		BaseSurfaceIndex = TerrainPaletteIndex = Slot;
		SurfaceMode = 1;
	}

	/** 将单格纯空间几何状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const
	{
		Checksum.AddFloat(BaseHeight);
		Checksum.AddUInt8(TerrainPaletteIndex);
	}
};

static_assert(sizeof(FWSFBattleCell) == 8);

/** 战局装配生成的唯一配方。最多为八个权重通道加一个底色，合并相同编号后按固定顺序保存，总量为 255。 */
struct FWSFSurfaceRecipe
{
	uint8 Count = 0;
	uint8 Slots[9] = {};
	uint8 Weights[9] = {};

	/** 各槽紧凑排列，未使用部分保持零，便于相同覆盖率的格子共享一个表项。 */
	friend bool operator==(const FWSFSurfaceRecipe& A, const FWSFSurfaceRecipe& B)
	{
		return A.Count == B.Count && FMemory::Memcmp(A.Slots, B.Slots, sizeof(A.Slots)) == 0
			&& FMemory::Memcmp(A.Weights, B.Weights, sizeof(A.Weights)) == 0;
	}

	friend uint32 GetTypeHash(const FWSFSurfaceRecipe& Recipe)
	{
		const uint32 SlotHash = FCrc::MemCrc32(Recipe.Slots, sizeof(Recipe.Slots), Recipe.Count);
		return FCrc::MemCrc32(Recipe.Weights, sizeof(Recipe.Weights), SlotHash);
	}
};

/**
 * 连续内存行优先 2.5D 战术战场空间高度场。
 * 提供 O(1) 网格寻址、双线性地表高程与坡度梯度采样、连续陡坡邻接通行判定、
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

	/**
	 * 仅供运行中的战局查询，不写入关卡。纯图两表均为空。
	 * 有混合时按格存储完整索引，0～255 为主地表，256 起指向去重配方。场地与配方一起复制。
	 */
	TArray<uint16> SurfaceKeys;
	TArray<FWSFSurfaceRecipe> SurfaceRecipes;

	/** 未烘焙的二进制资产包使用带版本的紧凑布局。旧关卡、游戏存档和编辑器事务沿用原属性序列化。 */
	bool Serialize(FStructuredArchive::FSlot Slot);

	/** 扩展表将前 256 项留给主地表。未启用混合时按实际编号数存储，不为纯图预留空槽。 */
	FORCEINLINE int32 SurfaceTableSize(int32 PaletteSize) const
	{
		return SurfaceRecipes.IsEmpty() || PaletteSize == 0 ? PaletteSize : 256 + SurfaceRecipes.Num();
	}

	/** 调用方保证格子有效。纯格始终取实时主编号，让旧接口直接换号时不会读到装配时的原编号。 */
	FORCEINLINE uint16 SurfaceKey(int32 CellIndex) const
	{
		if (SurfaceKeys.IsValidIndex(CellIndex) && SurfaceKeys[CellIndex] >= 256) { return SurfaceKeys[CellIndex]; }
		return Cells[CellIndex].TerrainPaletteIndex;
	}

	/** 兼容只提供主地表配置的空间调用者。局部表没有对应的混合值时退回主编号。 */
	FORCEINLINE uint16 SurfaceKeyForTable(int32 CellIndex, int32 TableSize) const
	{
		if (TableSize > 256 && SurfaceKeys.IsValidIndex(CellIndex))
		{
			const uint16 Key = SurfaceKeys[CellIndex];
			if (Key >= 256 && Key < TableSize) { return Key; }
		}
		return Cells[CellIndex].TerrainPaletteIndex;
	}

	FORCEINLINE const FWSFSurfaceRecipe* SurfaceRecipe(int32 CellIndex) const
	{
		if (!SurfaceKeys.IsValidIndex(CellIndex)) { return nullptr; }
		const int32 Index = int32(SurfaceKeys[CellIndex]) - 256;
		return SurfaceRecipes.IsValidIndex(Index) ? &SurfaceRecipes[Index] : nullptr;
	}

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
		// 反射或读档可绕过 Initialize，不能仅以回绕后的乘积匹配数组长度。
		return !Cells.IsEmpty() && CellSize > KINDA_SMALL_NUMBER
			&& (SurfaceKeys.IsEmpty() || SurfaceKeys.Num() == Cells.Num())
			&& Cells.Num() == WSFGridDimensions::CheckedBattleCellCount(GridWidth, GridHeight);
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
	 * 相邻格（含对角邻格）纯连续坡度高差通行判定：
	 * - 若 |To.BaseHeight - From.BaseHeight| > MaxClimbHeightDelta（>=0 时启用），返回 false。
	 */
	bool CanTraverseBetweenAdjacentCells(
		int32 FromX,
		int32 FromY,
		int32 ToX,
		int32 ToY,
		float MaxClimbHeightDelta = 150.0f) const;

	/**
	 * 在圆形区域内按 SmoothStep 径向平滑抬升或下陷地表 BaseHeight（如巨石砸坑、土垒隆起）。
	 * @return 若至少有 1 个格子的高程发生实质改变，返回 true（供上层触发动态网格、陡坡屏障与流场脏刷新）。
	 */
	bool DeformHeightCircle(
		FVector2f WorldCenter,
		float WorldRadius,
		float HeightDelta);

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

template<>
struct TStructOpsTypeTraits<FWSFBattleField25D> : TStructOpsTypeTraitsBase2<FWSFBattleField25D>
{
	enum { WithStructuredSerializer = true };
};
