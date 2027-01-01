// Copyright WarSim Team. All Rights Reserved.

#include "Scenario/WSFFieldAuthoring.h"

#include "Battle/WSFScenarioAssets.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFGridDimensions.h"

/**
 * @file WSFFieldAuthoring.cpp
 * @brief 原点、地表索引和厘米单位沿用运行时场地契约。局部编辑只改变选区里的指定属性。
 */

FText WSFFieldAuthoring::RebuildWarning(const UWSFBattleFieldAsset& Asset)
{
	return FText::FromString(FString::Printf(TEXT("重建「%s」将替换全部高度和逻辑地表，清空%s视觉权重、通道映射及植被密度图（现有 %d 层）。\n地表库、植被库和种子会保留。要保留已有绘制，请改用地形编辑模式的「调整尺寸」。\n继续重建吗？"),
		*Asset.GetName(), Asset.Layers.DetailCm.IsEmpty() ? TEXT("") : TEXT("旧版高度细节、"), Asset.Vegetation.Layers.Num()));
}

void WSFFieldAuthoring::FBrush::Select(FIntPoint Cell, bool bExtend)
{
	if (Cell.X < 0 || Cell.Y < 0 || Cell.X == MAX_int32 || Cell.Y == MAX_int32)
	{
		return;
	}
	if (bExtend && First.X >= 0 && First.Y >= 0 && First.X < MAX_int32 && First.Y < MAX_int32)
	{
		Extent = FIntPoint(FMath::Abs(Cell.X - First.X) + 1, FMath::Abs(Cell.Y - First.Y) + 1);
		First = FIntPoint(FMath::Min(Cell.X, First.X), FMath::Min(Cell.Y, First.Y));
	}
	else
	{
		First = Cell;
		Extent = FIntPoint(1, 1);
	}
}

bool WSFFieldAuthoring::FBrush::Apply(UWSFBattleFieldAsset& Asset, EEdit Edit, FString& OutError) const
{
	OutError.Reset();
	auto& Field = Asset.Field;
	if (Edit == EEdit::Initialize || Edit == EEdit::Terrain)
	{
		if (PaletteIndex < 0 || PaletteIndex > MAX_uint8 || !Asset.Palette.IsValidIndex(PaletteIndex)
			|| !IsValid(Asset.Palette[PaletteIndex]))
		{
			OutError = TEXT("请先在 Palette 数组中配置对应的地表资产，编号从 0 开始");
			return false;
		}
	}

	if (Edit == EEdit::Initialize)
	{
		// 初始化会整体分配，并额外保留一次编辑器撤销快照。限制交互输入，避免误粘贴超大尺寸耗尽内存。
		const int32 Count = WSFGridDimensions::CheckedBattleCellCount(Dimensions.X, Dimensions.Y);
		// Initialize 会把小于 1 cm 的格长提升至 1 cm。必须在推算原点前拒绝，避免实际范围偏离中心。
		if (Count <= 0 || Count > 4096 * 4096 || !FMath::IsFinite(CellSize) || CellSize < 1.0f
			|| FMath::Max(Dimensions.X, Dimensions.Y) * double(CellSize) > MAX_flt || !FMath::IsFinite(NearHeight))
		{
			OutError = TEXT("格长至少为 1 cm，高度和尺寸必须有限，交互创建最多支持 16777216 格");
			return false;
		}
		const FVector2f Origin = FVector2f(-0.5f * Dimensions.X, -0.5f * Dimensions.Y) * CellSize;
		FWSFBattleCell Default;
		Default.BaseHeight = NearHeight;
		Default.TerrainPaletteIndex = static_cast<uint8>(PaletteIndex);
		Asset.Modify();
		Field.Initialize(Dimensions.X, Dimensions.Y, CellSize, Origin, Default);
		// 详情面板的初始化会替换整张场地，不得将旧图像拉伸覆盖新地面。
		Asset.Layers = FWSFTerrainLayers();
		// 清空与旧网格对齐的密度图，保留所选植被库和种子。
		Asset.Vegetation.Layers.Reset();
		return true;
	}

	// 以剩余长度为上界，避免 First + Extent 在检查前回绕。
	if (!Field.IsValidGrid() || !Field.IsValidCell(First) || Extent.X < 1 || Extent.Y < 1
		|| Extent.X > Field.GridWidth - First.X || Extent.Y > Field.GridHeight - First.Y)
	{
		OutError = TEXT("请先创建场地，选区的起点与全部格子都应在场地内");
		return false;
	}
	const int32 Steps = (Edit == EEdit::SlopeX ? Extent.X : Extent.Y) - 1;
	if (Edit != EEdit::Terrain && (!FMath::IsFinite(NearHeight) || !FMath::IsFinite(FarHeight)
		|| (Steps == 0 && NearHeight != FarHeight)))
	{
		OutError = TEXT("坡面首尾必须是有限高度，高度不同时沿坡向至少需要两格");
		return false;
	}
	Asset.Modify();
	for (int32 Y = 0; Y < Extent.Y; ++Y)
	{
		for (int32 X = 0; X < Extent.X; ++X)
		{
			auto& Cell = Field.Cells[Field.GetCellIndex(First.X + X, First.Y + Y)];
			if (Edit == EEdit::Terrain)
			{
				// 选区编辑明确指定玩法编号，与视口的手动覆盖保持相同语义。
				Cell.BaseSurfaceIndex = Cell.VisualBase();
				Cell.SurfaceMode = 2;
				Cell.TerrainPaletteIndex = static_cast<uint8>(PaletteIndex);
				continue;
			}

			// 以首尾格心为端点，升降坡共用一次线性插值。用双精度中间量避免大高差相减溢出。
			const int32 Offset = Edit == EEdit::SlopeX ? X : Y;
			const double Alpha = Steps > 0 ? static_cast<double>(Offset) / Steps : 0;
			Cell.BaseHeight = static_cast<float>(NearHeight * (1.0 - Alpha) + FarHeight * Alpha);
		}
	}
	return true;
}
