// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFCityGrid2D.generated.h"

/** 按行优先顺序返回第一个阻止矩形落位的原因。 */
enum class EWSFGridPlacement : uint8 { Allowed, Invalid, Bounds, Occupied, Terrain };

/**
 * @file WSFCityGrid2D.h
 * @brief 题材无关的单层 2D 离散城池内政建设网格（占地校验、90 度离散旋转、地形掩码约束与 Chebyshev 邻接加成查询）。
 */

/**
 * 2D 离散网格单格可放置属性通用位标志（题材无关）：
 * 仅定义基础可放置位、禁放位与 6 个由上层业务模块自由解释语义的自定义层位，避免在纯空间层硬编码具体历史/农业词汇。
 */
UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EWSFGridTerrainMask : uint8
{
	None       = 0 UMETA(Hidden),
	/** 默认可放置基础地块。 */
	Buildable  = 1 << 0,
	/** 业务自定义地块属性位 1（上层可映射为水域、资源点、防御槽等）。 */
	CustomBit1 = 1 << 1,
	/** 业务自定义地块属性位 2。 */
	CustomBit2 = 1 << 2,
	/** 业务自定义地块属性位 3。 */
	CustomBit3 = 1 << 3,
	/** 业务自定义地块属性位 4。 */
	CustomBit4 = 1 << 4,
	/** 业务自定义地块属性位 5。 */
	CustomBit5 = 1 << 5,
	/** 业务自定义地块属性位 6。 */
	CustomBit6 = 1 << 6,
	/** 绝对不可放置阻挡格。 */
	Blocked    = 1 << 7
};
ENUM_CLASS_FLAGS(EWSFGridTerrainMask);

/**
 * 2D 城建棋盘单格运行期状态。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCityGridCell
{
	GENERATED_BODY()

	/** EWSFGridTerrainMask 通用地块属性位掩码。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CityGrid", Meta = (Bitmask, BitmaskEnum = "/Script/WSFSpatial.EWSFGridTerrainMask"))
	uint8 TerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Buildable);

	/** 可选的地块视觉调色板索引（供城建表现层渲染不同地砖材质）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CityGrid")
	uint8 TerrainPaletteIndex = 0;

	/** 当前占据该格的建筑实例唯一 ID（INDEX_NONE = -1 表示空地）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CityGrid")
	int32 BuildingInstanceId = INDEX_NONE;

	FORCEINLINE bool IsOccupied() const
	{
		return BuildingInstanceId != INDEX_NONE;
	}
};

/**
 * 已落位矩形建筑的占地元数据记录（按 BuildingInstanceId 升序存储于确定性有序数组中）。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCityPlacedFootprint
{
	GENERATED_BODY()

	/** 建筑实例唯一非负 ID。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CityGrid")
	int32 BuildingInstanceId = INDEX_NONE;

	/** 旋转后矩形占地覆盖的最小 (X, Y) 网格角点。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CityGrid")
	FIntPoint AnchorCell = FIntPoint::ZeroValue;

	/** 未旋转前的原始占地宽高格数 (Width, Height)。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CityGrid")
	FIntPoint BaseSize = FIntPoint(1, 1);

	/** 离散 90 度顺时针旋转步数 ∈ {0, 1, 2, 3}（奇数步自动转置宽高 Width <-> Height）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CityGrid")
	uint8 RotationQuarterTurns = 0;

	/** 计算应用 RotationQuarterTurns 后的实际占地宽高 (Width, Height)。 */
	FORCEINLINE FIntPoint GetRotatedSize() const
	{
		return ((RotationQuarterTurns & 1u) != 0u) ? FIntPoint(BaseSize.Y, BaseSize.X) : BaseSize;
	}
};

/**
 * 单层 2D 离散城池内政建造棋盘：
 * - 放弃无序哈希表 TMap，采用按 BuildingInstanceId 严格升序维护的确定性连续数组 PlacedBuildings（O(log N) 二分查找 + 100% 确定性存档与指纹）；
 * - 支持地形掩码校验、O(1) 单格占用查询、带 90 度旋转的矩形建筑落位与拆除，以及按行优先顺序去重的 4 邻域 / 8 邻域 / Chebyshev 半径扫描。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCityGrid2D
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CityGrid")
	int32 GridWidth = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CityGrid")
	int32 GridHeight = 0;

	/** 行优先扁平格子数组（线性下标 Index = Y * GridWidth + X）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CityGrid")
	TArray<FWSFCityGridCell> Cells;

	/** 按 BuildingInstanceId 严格升序排列的已放置建筑占地清单（替代非确定性 TMap）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CityGrid")
	TArray<FWSFCityPlacedFootprint> PlacedBuildings;

public:
	/** 将任意正负整数 90 度旋转步数环绕归一化至 {0, 1, 2, 3}。 */
	static FORCEINLINE uint8 NormalizeQuarterTurns(int32 RotationQuarterTurns)
	{
		return static_cast<uint8>(((RotationQuarterTurns % 4) + 4) % 4);
	}

	/** 计算给定原始尺寸经 90 度离散旋转后的实际占地尺寸 (Width, Height)。 */
	static FORCEINLINE FIntPoint GetRotatedFootprintSize(FIntPoint BaseFootprintSize, int32 RotationQuarterTurns)
	{
		const uint8 NormalizedRot = NormalizeQuarterTurns(RotationQuarterTurns);
		return ((NormalizedRot & 1u) != 0u)
			? FIntPoint(BaseFootprintSize.Y, BaseFootprintSize.X)
			: BaseFootprintSize;
	}

	/** 初始化指定宽高的新 2D 占位棋盘。尺寸非正或总格数超出 int32 索引范围时重置为空棋盘。 */
	void Initialize(
		int32 InWidth,
		int32 InHeight,
		uint8 DefaultTerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Buildable));

	/** 清空所有格子与已放置建筑记录。 */
	void Reset();

	FORCEINLINE bool IsValidGrid() const
	{
		return GridWidth > 0 && GridHeight > 0 && Cells.Num() == static_cast<int64>(GridWidth) * GridHeight;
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

	FORCEINLINE const FWSFCityGridCell& GetCell(int32 CellX, int32 CellY) const
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	FORCEINLINE FWSFCityGridCell& GetCellMutable(int32 CellX, int32 CellY)
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	void SetCellTerrainMask(int32 CellX, int32 CellY, uint8 NewTerrainMask);
	int32 GetBuildingAtCell(int32 CellX, int32 CellY) const;
	const FWSFCityPlacedFootprint* FindPlacedBuilding(int32 BuildingInstanceId) const;

	/**
	 * 校验以 AnchorCell 为最小角点、旋转 RotationQuarterTurns 后的矩形占地是否完全落在棋盘内、
	 * 未与其他建筑重叠（可忽略自身 IgnoreBuildingInstanceId 以支持搬迁预览），且所有覆盖格均满足地形必需/禁用位掩码。
	 */
	bool CanPlaceBuilding(
		FIntPoint AnchorCell,
		FIntPoint BaseFootprintSize,
		int32 RotationQuarterTurns = 0,
		uint8 RequiredTerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Buildable),
		uint8 ForbiddenTerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Blocked),
		int32 IgnoreBuildingInstanceId = INDEX_NONE) const;

	/** 与实际落位共用同一次占地扫描。 */
	EWSFGridPlacement CheckPlacement(
		FIntPoint AnchorCell,
		FIntPoint BaseFootprintSize,
		int32 RotationQuarterTurns = 0,
		uint8 RequiredTerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Buildable),
		uint8 ForbiddenTerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Blocked),
		int32 IgnoreBuildingInstanceId = INDEX_NONE) const;

	/**
	 * 校验并在棋盘上正式落位建筑实例（若位置非法或 BuildingInstanceId 已存在，返回 false 且绝不污染棋盘状态）。
	 */
	bool PlaceBuilding(
		int32 BuildingInstanceId,
		FIntPoint AnchorCell,
		FIntPoint BaseFootprintSize,
		int32 RotationQuarterTurns = 0,
		uint8 RequiredTerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Buildable),
		uint8 ForbiddenTerrainMask = static_cast<uint8>(EWSFGridTerrainMask::Blocked));

	/** 拆除并清理指定建筑实例占据的网格与元数据记录。 */
	bool RemoveBuilding(int32 BuildingInstanceId);

	/** 查询与指定建筑占地正交紧邻（上下左右 4 邻域）的所有不重复相邻建筑 ID（按扫描顺序确定性输出）。 */
	void QueryAdjacentBuildings4Way(int32 BuildingInstanceId, TArray<int32>& OutUniqueBuildingIds) const;

	/** 查询与指定建筑占地 8 方向紧邻（含对角接触，Chebyshev 半径 = 1）的所有不重复相邻建筑 ID。 */
	void QueryAdjacentBuildings8Way(int32 BuildingInstanceId, TArray<int32>& OutUniqueBuildingIds) const;

	/** 查询指定建筑占地外扩 ChebyshevRadius（切比雪夫 L-无穷距离 >= 1）范围内的所有不重复相邻建筑 ID。 */
	void QueryAdjacentBuildingsChebyshev(
		int32 BuildingInstanceId,
		int32 ChebyshevRadius,
		TArray<int32>& OutUniqueBuildingIds) const;

	/**
	 * 支持落位前悬停预览。允许占地跨越地图边界，只扫描外扩矩形与地图的交集。
	 * 按行优先首次遇到建筑的顺序输出。小邻域复用输出数组，大邻域另按不同建筑数分配临时查重表。
	 * 当 bIncludeCorners == false 且 ChebyshevRadius == 1 时执行严格正交 4 邻域外框扫描。
	 */
	void QueryUniqueBuildingsAroundFootprint(
		FIntPoint AnchorCell,
		FIntPoint BaseFootprintSize,
		int32 RotationQuarterTurns,
		int32 ChebyshevRadius,
		bool bIncludeCorners,
		TArray<int32>& OutUniqueBuildingIds,
		int32 IgnoreBuildingInstanceId = INDEX_NONE) const;

	/** 将整张城建棋盘与有序建筑清单写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};
