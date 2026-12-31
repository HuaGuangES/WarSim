// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Editor.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"
#include "ToolContextInterfaces.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

/** 所有取样均只读。地表使用权重图自己的分辨率，植被筛选和树干阻挡使用逻辑高度场。 */
namespace WSFTerrainInspection
{
	using WSFTerrainEditor::EPanelTab;
	using FMode = TWeakObjectPtr<UWSFTerrainEdMode>;
	enum EOverlay : int32 { Off, Heat, Collision };

	static const UWSFVegetationType* Plant(const UWSFTerrainEdMode& Mode)
	{
		const auto* Asset = Mode.GetField();
		const auto* Library = IsValid(Asset) ? Asset->Vegetation.Library.Get() : nullptr;
		return IsValid(Library) ? Library->Find(Mode.GetVegetationId()) : nullptr;
	}

	/** 返回通道的原始线性权重。吸管取最大非零通道，相同权重使用编号最小的通道。 */
	struct FWeights
	{
		float Values[8] = {};
		int32 Strongest = INDEX_NONE;

		/** 以地表为单位显示所有映射通道的原始权重之和，避免已取到的第二组权重在热力图中消失。 */
		float SurfaceWeight(const FWSFTerrainLayers& Layers, int32 Slot) const
		{
			float Sum = 0.f;
			for (int32 K = 0; K < 8; ++K) { if (Layers.Slot(K) == Slot) { Sum += Values[K]; } }
			return Sum;
		}

		FWeights(const UWSFBattleFieldAsset& Asset, FVector2f Point)
		{
			const auto& Field = Asset.Field;
			const FVector2f Local = (Point - Field.Origin2D) / Field.CellSize;
			Asset.Layers.SampleWeights(Local.X / Field.GridWidth, Local.Y / Field.GridHeight, Values);
			for (int32 Channel = 0; Channel < 8; ++Channel)
			{
				if (Values[Channel] > 0.f && (Strongest == INDEX_NONE || Values[Channel] > Values[Strongest]))
				{
					Strongest = Channel;
				}
			}
		}
	};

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
		FString Message = FString::Printf(TEXT("%s 密度 %.1f%%   ·   "), *Type.Id.ToString(), Density * (100. / 255.));
		if (!Type.AllowedSurfaces.IsEmpty() && !Type.AllowedSurfaces.Contains(Field.GetCell(Cell).TerrainPaletteIndex))
		{
			return Message + TEXT("地表编号不在允许列表");
		}
		if (Type.MaxSlopeDegrees < 90.f)
		{
			float Sin, Cos;
			WSFFloatMath::SinCosRad(Type.MaxSlopeDegrees * (WSFFloatMath::Pi / 180.f), Sin, Cos);
			if (Cos > 0.f && MaxRise > Field.CellSize * (Sin / Cos)) { return Message + TEXT("坡度超限"); }
		}
		if (!Density) { return Message + TEXT("本格尚无密度"); }
		if (!Type.DensityPerCell) { return Message + TEXT("每格株数为零"); }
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
		if (High < Type.MinHeightCm || Low > Type.MaxHeightCm) { return Message + TEXT("高程超限"); }
		return Message + (Low >= Type.MinHeightCm && High <= Type.MaxHeightCm
			? TEXT("此种子与密度下为 0 株") : TEXT("0 株，受根部高程和种子抽样影响"));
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
	auto Tools = SNew(SHorizontalBox)
		.Visibility_Lambda([Mode, bPlants]()
		{
			return Mode.IsValid() && (!bPlants || Plant(*Mode.Get())) ? EVisibility::Visible : EVisibility::Collapsed;
		});
	Tools->AddSlot().AutoWidth().Padding(0, 5, 10, 0)
	[
		Option(Mode, TEXT("锁定本层"), TEXT("防止手工涂绘或清空此层。切换场地后解除，不影响整图操作或外部服务。"),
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
	Tools->AddSlot().AutoWidth().Padding(0, 5, 10, 0)
	[
		Option(Mode, TEXT("热力图"), TEXT("鼠标附近 33 × 33 格，蓝色低、橙色高。按当前层的格心权重或密度采样。"),
			[](const auto& M) { return M.InspectLayer == Heat; },
			[](auto& M, bool bOn) { M.InspectLayer = bOn ? Heat : Off; })
	];
	if (bPlants)
	{
		Tools->AddSlot().AutoWidth().Padding(0, 5, 10, 0)
		[
			Option(Mode, TEXT("独显"), TEXT("只显示当前植被类型。离开植被页时恢复全部类型。"),
				[](const auto& M) { return M.bSoloVegetation; },
				[](auto& M, bool bOn) { M.bSoloVegetation = bOn; })
		];
		Tools->AddSlot().AutoWidth().Padding(0, 5, 0, 0)
		[
			SNew(SBox).Visibility_Lambda([Mode]()
			{
				const auto* Type = Mode.IsValid() ? Plant(*Mode.Get()) : nullptr;
				return Type && Type->Kind == EWSFVegetationKind::Solid ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				Option(Mode, TEXT("阻挡"), TEXT("显示当前类型在鼠标附近 9 × 9 格内的逻辑阻挡圆柱，最多绘制最近 96 株。"),
					[](const auto& M) { return M.InspectLayer == Collision; },
					[](auto& M, bool bOn) { M.InspectLayer = bOn ? Collision : Off; })
			]
		];
	}
	else
	{
		Tools->AddSlot().AutoWidth().Padding(0, 5, 0, 0)
		[
			Option(Mode, TEXT("吸管"), TEXT("左键取样一次，Esc 取消。视觉模式取最大非零权重，逻辑模式或没有权重时取地表编号。"),
				[](const auto& M) { return M.bPickSurface; },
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
	const WSFTerrainInspection::FWeights Weights(*Target, Cursor);
	const bool bWeighted = Brush.bPaintWeights && !bLogicOnly && Weights.Strongest != INDEX_NONE;
	Brush.PaletteIndex = bWeighted ? Target->Layers.Slot(Weights.Strongest) : Target->Field.GetCell(Cell).TerrainPaletteIndex;
	Status.Reset();
}

FText UWSFTerrainEdMode::GetHoverText() const
{
	using namespace WSFTerrainInspection;
	if (!IsReady() || PanelTab == EPanelTab::Config) { return FText::GetEmpty(); }
	if (!bOverField) { return FText::FromString(TEXT("将鼠标移到场地上查看格号、高程和当前层。")); }
	const auto& Field = Target->Field;
	const auto Cell = Field.WorldToCell(Cursor);
	if (!Field.IsValidCell(Cell)) { return FText::GetEmpty(); }
	const int32 Slot = Field.GetCell(Cell).TerrainPaletteIndex;
	const float MaxRise = Rise(Field, Cell);
	const FString Name = Profiles.IsValidIndex(Slot) && IsValid(Profiles[Slot]) ? Profiles[Slot]->DisplayName.ToString() : FString();
	FString Text = FString::Printf(TEXT("格 (%d, %d)   ·   %d %s   ·   %.1f cm   ·   %.1f°"),
		Cell.X, Cell.Y, Slot, *Name, Field.SampleGroundHeight(Cursor), FMath::RadiansToDegrees(FMath::Atan2(MaxRise, Field.CellSize)));
	if (PanelTab == EPanelTab::Vegetation)
	{
		if (const auto* Type = Plant(*this)) { Text += TEXT("\n") + PlantSample(*Target, *Type, Cell, MaxRise); }
	}
	else if (PanelTab == EPanelTab::Paint)
	{
		const FWeights Weights(*Target, Cursor);
		const int32 Channel = WSFTerrainBrush::PaintChannel(*Target, Brush.PaletteIndex);
		if (Channel != INDEX_NONE)
		{
			Text += FString::Printf(TEXT("\n当前层 %d   ·   写入通道 %d   ·   合计权重 %.1f%%"),
				Brush.PaletteIndex, Channel, Weights.SurfaceWeight(Target->Layers, Brush.PaletteIndex) * 100.);
		}
		if (Weights.Strongest != INDEX_NONE)
		{
			Text += FString::Printf(TEXT("   ·   主层 %d (%.1f%%)"), int32(Target->Layers.Slot(Weights.Strongest)), Weights.Values[Weights.Strongest] * 100.);
		}
	}
	return FText::FromString(Text);
}

void UWSFTerrainEdMode::DrawBrushOverlay(IToolsContextRenderAPI* API)
{
	using namespace WSFTerrainInspection;
	if (InspectLayer == Off || !bOverField || !API || !IsReady()) { return; }
	const bool bPlants = PanelTab == EPanelTab::Vegetation;
	if (!bPlants && PanelTab != EPanelTab::Paint) { return; }
	auto* PDI = API->GetPrimitiveDrawInterface();
	if (!PDI) { return; }
	const auto& Field = Target->Field;
	const FIntPoint Cell = Field.WorldToCell(Cursor);
	auto Bounds = [&](int32 Radius)
	{
		FIntRect Area(Cell - FIntPoint(Radius, Radius), Cell + FIntPoint(Radius + 1, Radius + 1));
		Area.Clip(FIntRect(0, 0, Field.GridWidth, Field.GridHeight));
		return Area;
	};
	const auto* Type = bPlants ? Plant(*this) : nullptr;
	if (InspectLayer == Collision)
	{
		if (!Type || Type->Kind != EWSFVegetationKind::Solid) { return; }
		TArray<FWSFVegetationInstance> Items;
		if (!WSFVegetation::Generate(*Target, *Type, Bounds(4), Items)) { return; }
		// 优先显示靠近笔心的阻挡，尺寸取逻辑树干而非模型包围盒。固定上限避免高密度层拖慢视口。
		const FVector Focus(Cursor.X, Cursor.Y, 0.);
		if (Items.Num() > 96)
		{
			Items.Sort([Focus](const auto& A, const auto& B) { return FVector::DistSquaredXY(A.Location, Focus) < FVector::DistSquaredXY(B.Location, Focus); });
		}
		for (int32 I = 0; I < FMath::Min(Items.Num(), 96); ++I)
		{
			const auto& Item = Items[I];
			const double HalfHeight = Type->HeightCm * Item.Scale * .5;
			DrawWireCylinder(PDI, Item.Location + FVector(0., 0., HalfHeight), FVector::ForwardVector,
				FVector::RightVector, FVector::UpVector, FLinearColor(1.f, .45f, .05f),
				Type->RadiusCm * Item.Scale, HalfHeight, 10, SDPG_Foreground, 1.f, 0.f, true);
		}
		return;
	}
	const auto* Layer = Type ? Target->Vegetation.FindLayer(Type->Id) : nullptr;
	const int32 Channel = WSFTerrainBrush::PaintChannel(*Target, Brush.PaletteIndex);
	if (!bPlants && Brush.bPaintWeights && Channel == INDEX_NONE) { return; }
	const auto Area = Bounds(16);
	for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
	{
		for (int32 X = Area.Min.X; X < Area.Max.X; ++X)
		{
			const FVector2f Point = Field.CellToWorldCenter(X, Y);
			float Amount;
			if (bPlants) { Amount = Layer ? Layer->Density[Field.GetCellIndex(X, Y)] / 255.f : 0.f; }
			else if (Brush.bPaintWeights)
			{
				Amount = FMath::Min(1.f, FWeights(*Target, Point).SurfaceWeight(Target->Layers, Brush.PaletteIndex));
			}
			else { Amount = Field.GetCell(X, Y).TerrainPaletteIndex == Brush.PaletteIndex ? 1.f : 0.f; }
			if (Amount <= 0.f) { continue; }
			const FLinearColor Color = FMath::Lerp(FLinearColor(.04f, .4f, 1.f), FLinearColor(1.f, .32f, .01f), Amount);
			PDI->DrawPoint(FVector(Point.X, Point.Y, Field.GetCell(X, Y).BaseHeight + 2.f), Color, 3.f + 4.f * Amount, SDPG_Foreground);
		}
	}
}
