// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Editor.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "Terrain/WSFTerrainSwatches.h"
#include "Terrain/WSFVegetation.h"
#include "ToolContextInterfaces.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

/** 只读检查当前地表或植被层。取样和视口圆点都来自同一份权重，不必单独绘制检查图。 */
namespace WSFTerrainInspection
{
	using WSFTerrainEditor::EPanelTab;
	using FMode = TWeakObjectPtr<UWSFTerrainEdMode>;

	static const UWSFVegetationType* Plant(const UWSFTerrainEdMode& Mode)
	{
		const auto* Asset = Mode.GetField();
		const auto* Library = IsValid(Asset) ? Asset->Vegetation.Library.Get() : nullptr;
		return IsValid(Library) ? Library->Find(Mode.GetVegetationId()) : nullptr;
	}

	/**
	 * 吸管和面板读数在笔尖的连续坐标取样。权重图可以比地形格子更细，不能先吸附到格心，
	 * 也不能先量化到 8 位。指定槽位时查询该层，传 INDEX_NONE 时选择合并后占比最高的地表。
	 */
	TPair<int32, float> SampleSurface(const UWSFBattleFieldAsset& Asset, FVector2f Position, int32 SelectedSlot)
	{
		const auto& Field = Asset.Field;
		const FVector2f Local = Position - Field.Origin2D;
		float Channels[8];
		Asset.Layers.SampleWeights(Local.X / (Field.GridWidth * Field.CellSize),
			Local.Y / (Field.GridHeight * Field.CellSize), Channels);

		// 地表编号为单字节。按编号直接累计重复通道和底色，无需分配或排序，同权时取较小编号。
		float Slots[MAX_uint8 + 1] = {};
		int32 Best = 0;
		auto Add = [&](uint8 Slot, float Weight)
		{
			Slots[Slot] += Weight;
			if (Slots[Slot] > Slots[Best] || (Slots[Slot] == Slots[Best] && Slot < Best)) { Best = Slot; }
		};
		float Total = 0.f;
		for (int32 K = 0; K < 8; ++K)
		{
			Add(Asset.Layers.Slot(K), Channels[K]);
			Total += Channels[K];
		}
		if (Total < 1.f)
		{
			// 与地形着色保持一致，缺少的覆盖率按四个格心的底色双线性补齐，边缘半格钳制。
			const float X = FMath::Clamp(Local.X / Field.CellSize - .5f, 0.f, float(Field.GridWidth - 1));
			const float Y = FMath::Clamp(Local.Y / Field.CellSize - .5f, 0.f, float(Field.GridHeight - 1));
			const int32 X0 = int32(X), Y0 = int32(Y);
			const int32 X1 = FMath::Min(X0 + 1, Field.GridWidth - 1), Y1 = FMath::Min(Y0 + 1, Field.GridHeight - 1);
			const float U = X - X0, V = Y - Y0, Base = 1.f - Total;
			Add(Field.GetCell(X0, Y0).VisualBase(), Base * (1.f - U) * (1.f - V));
			Add(Field.GetCell(X1, Y0).VisualBase(), Base * U * (1.f - V));
			Add(Field.GetCell(X0, Y1).VisualBase(), Base * (1.f - U) * V);
			Add(Field.GetCell(X1, Y1).VisualBase(), Base * U * V);
		}
		const int32 Layer = SelectedSlot >= 0 && SelectedSlot <= MAX_uint8 ? SelectedSlot : Best;
		return { Layer, Slots[Layer] / FMath::Max(1.f, Total) };
	}

	/** 格心热图保留烘焙后的覆盖率，圆点与地形格一一对应。 */
	static float SurfaceWeight(const FWSFSurfaceRecipe& Recipe, int32 Slot)
	{
		for (int32 K = 0; K < Recipe.Count; ++K)
		{
			if (Recipe.Slots[K] == Slot) { return Recipe.Weights[K] / 255.f; }
		}
		return 0.f;
	}

	/** 每帧在笔心投影一次格距。远景限制点径，给道路与笔刷轮廓留出空隙，近景仍以像素限制上限。 */
	static float GridSpacing(const FSceneView* View, const FVector& Center, float CellSize)
	{
		FVector2D Origin, X, Y;
		if (!View || !View->WorldToPixel(Center, Origin)
			|| !View->WorldToPixel(Center + FVector(CellSize, 0., 0.), X)
			|| !View->WorldToPixel(Center + FVector(0., CellSize, 0.), Y))
		{
			return 12.f;
		}
		return float(FMath::Min((X - Origin).Size(), (Y - Origin).Size()));
	}

	static float Rise(const FWSFBattleField25D& Field, FIntPoint Cell)
	{
		const float Center = Field.GetCell(Cell).BaseHeight;
		float Maximum = 0.f;
		for (const FIntPoint Offset : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
		{
			if (Field.IsValidCell(Cell + Offset))
			{
				Maximum = FMath::Max(Maximum, FMath::Abs(Field.GetCell(Cell + Offset).BaseHeight - Center));
			}
		}
		return Maximum;
	}

	static FString PlantSample(const UWSFBattleFieldAsset& Asset, const UWSFVegetationType& Type, FIntPoint Cell, float MaxRise)
	{
		const auto& Field = Asset.Field;
		const auto* Layer = Asset.Vegetation.FindLayer(Type.Id);
		const int32 Density = Layer ? Layer->Density[Field.GetCellIndex(Cell)] : 0;
		FString Message = FString::Printf(TEXT("密度 %.1f%%   ·   "), Density * (100. / 255.));
		if (!Type.AllowedSurfaces.IsEmpty() && !Type.AllowedSurfaces.Contains(Asset.Layers.SurfaceAt(Field, Field.GetCellIndex(Cell)).Slots[0]))
		{
			return Message + TEXT("这种植被不适合当前地表");
		}
		if (Type.MaxSlopeDegrees < 90.f)
		{
			float Sin, Cos;
			WSFFloatMath::SinCosRad(Type.MaxSlopeDegrees * (WSFFloatMath::Pi / 180.f), Sin, Cos);
			if (Cos > 0.f && MaxRise > Field.CellSize * (Sin / Cos)) { return Message + TEXT("坡度过大"); }
		}
		if (!Density) { return Message + TEXT("尚未绘制"); }
		if (!Type.DensityPerCell) { return Message + TEXT("未设置种植数量"); }
		// 复用正式撒点过程，不用格心高度代替抖动后的根部高度。区间内若可能跨越阈值，不能断言因高程被拒。
		TArray<FWSFVegetationInstance> Items;
		if (!WSFVegetation::Generate(Asset, Type, FIntRect(Cell, Cell + FIntPoint(1, 1)), Items))
		{
			return Message + TEXT("请检查类型配置");
		}
		if (!Items.IsEmpty()) { return Message + FString::Printf(TEXT("生成 %d 株"), Items.Num()); }
		float Low = MAX_flt, High = -MAX_flt;
		for (int32 Row = FMath::Max(0, Cell.Y - 1); Row <= FMath::Min(Field.GridHeight - 1, Cell.Y + 1); ++Row)
		{
			for (int32 Col = FMath::Max(0, Cell.X - 1); Col <= FMath::Min(Field.GridWidth - 1, Cell.X + 1); ++Col)
			{
				const float Z = Field.GetCell(Col, Row).BaseHeight;
				Low = FMath::Min(Low, Z);
				High = FMath::Max(High, Z);
			}
		}
		if (High < Type.MinHeightCm || Low > Type.MaxHeightCm) { return Message + TEXT("超出种植高度"); }
		return Message + (Low >= Type.MinHeightCm && High <= Type.MaxHeightCm
			? TEXT("未长出植被，试试增加密度") : TEXT("未长出植被，请检查高度与密度"));
	}

	static TSharedRef<SWidget> Option(FMode Mode, const TCHAR* Label, const TCHAR* Hint,
		TFunction<bool(const UWSFTerrainEdMode&)> Read, TFunction<void(UWSFTerrainEdMode&, bool)> Set)
	{
		return SNew(SCheckBox)
			.ToolTipText(FText::FromString(Hint))
			.IsChecked_Lambda([Mode, Read]()
			{
				return Mode.IsValid() && Read(*Mode.Get()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([Mode, Set](ECheckBoxState State)
			{
				if (!Mode.IsValid() || !Mode->IsReady() || !Mode->CanAutoSave()) { return; }
				Mode->ClearBrushNotice();
				Set(*Mode.Get(), State == ECheckBoxState::Checked);
				GEditor->RedrawLevelEditingViewports();
			})
			[SNew(STextBlock).Text(FText::FromString(Label))];
	}
}

TSharedRef<SWidget> WSFTerrainEditor::BrushLayerTools(TWeakObjectPtr<UWSFTerrainEdMode> Mode, EPanelTab Tab)
{
	using namespace WSFTerrainInspection;
	if (Tab != EPanelTab::Vegetation && Tab != EPanelTab::Paint) { return SNullWidget::NullWidget; }
	const bool bPlants = Tab == EPanelTab::Vegetation;
	auto Tools = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(12, 4))
		.Visibility_Lambda([Mode, bPlants]()
		{
			return Mode.IsValid() && (!bPlants || Plant(*Mode.Get())) ? EVisibility::Visible : EVisibility::Collapsed;
		});
	Tools->AddSlot()
	[
		Option(Mode, TEXT("锁定本层"), TEXT("保护本层，避免误刷或清空。切换关卡后解除，导入数据时不生效。"),
			[](const auto& M) { return M.IsBrushLayerLocked(); },
			[bPlants](auto& M, bool bLock)
			{
				if (bPlants)
				{
					if (bLock) { M.LockedPlants.Add(M.GetVegetationId()); }
					else { M.LockedPlants.Remove(M.GetVegetationId()); }
				}
				else
				{
					if (bLock) { M.LockedSurfaces.Add(M.Brush.PaletteIndex); }
					else { M.LockedSurfaces.Remove(M.Brush.PaletteIndex); }
				}
			})
	];
	Tools->AddSlot()
	[
		Option(Mode, bPlants ? TEXT("显示密度") : TEXT("显示权重"), TEXT("在笔尖附近显示当前层的分布，蓝色较低，橙色较高。"),
			[](const auto& M) { return M.bShowLayerWeight; },
			[](auto& M, bool bOn) { M.bShowLayerWeight = bOn; })
	];
	if (bPlants)
	{
		Tools->AddSlot()
		[
			Option(Mode, TEXT("独显"), TEXT("只显示当前植被类型。离开植被页时恢复全部类型。"),
				[](const auto& M) { return M.bSoloVegetation; },
				[](auto& M, bool bOn) { M.bSoloVegetation = bOn; })
		];
	}
	else
	{
		Tools->AddSlot()
		[
			Option(Mode, TEXT("吸管"), TEXT("左键吸取当前位置占比最高的地表，Esc 取消。按住 I 可以临时取样。"),
				[](const auto& M) { return M.bPickSurface || M.bHoldPicker; },
				[](auto& M, bool bOn) { M.bPickSurface = bOn; })
		];
	}
	return Tools;
}

bool UWSFTerrainEdMode::IsBrushLayerLocked() const
{
	using WSFTerrainEditor::EPanelTab;
	if (PanelTab == EPanelTab::Vegetation) { return LockedPlants.Contains(GetVegetationId()); }
	return PanelTab == EPanelTab::Paint && LockedSurfaces.Contains(Brush.PaletteIndex);
}

void UWSFTerrainEdMode::SelectSurfaceAtCursor()
{
	if (!IsReady() || !bOverField || Transaction || PanelTab != WSFTerrainEditor::EPanelTab::Paint) { return; }
	bPickSurface = false;
	const auto Cell = Target->Field.WorldToCell(Cursor);
	if (!Target->Field.IsValidCell(Cell)) { return; }
	Brush.PaletteIndex = WSFTerrainInspection::SampleSurface(*Target, Cursor, INDEX_NONE).Key;
	Status.Reset();
	GEditor->RedrawLevelEditingViewports();
}

FText UWSFTerrainEdMode::GetHoverText() const
{
	using namespace WSFTerrainInspection;
	if (!IsReady() || PanelTab == EPanelTab::Config) { return FText::GetEmpty(); }
	if (!bOverField)
	{
		if (PanelTab == EPanelTab::Paint) { return FText::FromString(TEXT("移到地形上查看所选层权重")); }
		if (PanelTab == EPanelTab::Vegetation) { return FText::FromString(TEXT("移到地形上查看植被密度")); }
		return FText::FromString(TEXT("移到地形上查看高度与坡度"));
	}
	const auto& Field = Target->Field;
	const auto Cell = Field.WorldToCell(Cursor);
	if (!Field.IsValidCell(Cell)) { return FText::GetEmpty(); }
	if (PanelTab == EPanelTab::Paint)
	{
		const auto Visual = SampleSurface(*Target, Cursor, bPickSurface || bHoldPicker ? INDEX_NONE : Brush.PaletteIndex);
		return FText::FromString(FString::Printf(TEXT("%s   ·   权重 %.1f%%"),
			*WSFTerrainPanel::SurfaceLabel(*this, Visual.Key).ToString(), Visual.Value * 100.));
	}
	const float MaxRise = Rise(Field, Cell);
	if (PanelTab == EPanelTab::Vegetation)
	{
		const auto* Type = Plant(*this);
		return Type ? FText::FromString(PlantSample(*Target, *Type, Cell, MaxRise)) : FText::GetEmpty();
	}
	return FText::FromString(FString::Printf(TEXT("高度 %.1f cm   ·   坡度 %.1f°"),
		Field.SampleGroundHeight(Cursor), FMath::RadiansToDegrees(FMath::Atan2(MaxRise, Field.CellSize))));
}

void UWSFTerrainEdMode::DrawBrushOverlay(IToolsContextRenderAPI* API)
{
	using namespace WSFTerrainInspection;
	if (!bShowLayerWeight || !bOverField || !API || !IsReady()) { return; }
	const bool bPlants = PanelTab == EPanelTab::Vegetation;
	if (!bPlants && PanelTab != EPanelTab::Paint) { return; }
	auto* PDI = API->GetPrimitiveDrawInterface();
	if (!PDI) { return; }
	const auto& Field = Target->Field;
	const FIntPoint Cell = Field.WorldToCell(Cursor);
	const auto* Type = bPlants ? Plant(*this) : nullptr;
	const auto* Layer = Type ? Target->Vegetation.FindLayer(Type->Id) : nullptr;
	if (bPlants && !Layer) { return; }
	FIntRect Area(Cell - FIntPoint(16, 16), Cell + FIntPoint(17, 17));
	Area.Clip(FIntRect(0, 0, Field.GridWidth, Field.GridHeight));
	if (Area.IsEmpty()) { return; }
	const FVector Center(Cursor.X, Cursor.Y, Field.SampleGroundHeight(Cursor));
	const float Spacing = GridSpacing(API->GetSceneView(), Center, Field.CellSize);
	const float HeatLimit = FMath::Clamp(.6f * Spacing, 1.f, 7.f);
	for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
	{
		for (int32 X = Area.Min.X; X < Area.Max.X; ++X)
		{
			const int32 Index = Field.GetCellIndex(X, Y);
			const FVector2f Point = Field.CellToWorldCenter(X, Y);
			const FVector Position(Point.X, Point.Y, Field.Cells[Index].BaseHeight + 2.f);
			const float Amount = bPlants ? Layer->Density[Index] / 255.f
				: SurfaceWeight(Target->Layers.SurfaceAt(Field, Index), Brush.PaletteIndex);
			if (Amount <= 0.f) { continue; }
			const FLinearColor Color = FMath::Lerp(FLinearColor(.04f, .4f, 1.f), FLinearColor(1.f, .32f, .01f), Amount);
			PDI->DrawPoint(Position, Color, FMath::Min(HeatLimit, 3.f + 4.f * Amount), SDPG_Foreground);
		}
	}
}
