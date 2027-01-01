// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Editor.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "Styling/AppStyle.h"
#include "Tags/WSFUnitTags.h"
#include "Terrain/WSFSurfaceBlend.h"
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

	/** 使用和烘焙一致的合并、归一化与底色补足结果。同一槽位的多个通道只显示一个数值。 */
	static float SurfaceWeight(const FWSFSurfaceRecipe& Recipe, int32 Slot)
	{
		for (int32 K = 0; K < Recipe.Count; ++K)
		{
			if (Recipe.Slots[K] == Slot) { return Recipe.Weights[K] / 255.f; }
		}
		return 0.f;
	}

	static FGameplayTag Movement(WSFTerrainEditor::ETravelMode Travel)
	{
		using WSFTerrainEditor::ETravelMode;
		switch (Travel)
		{
		case ETravelMode::Cavalry: return WSFTags::MoveType::Cavalry;
		case ETravelMode::Aquatic: return WSFTags::MoveType::Aquatic;
		case ETravelMode::Siege: return WSFTags::MoveType::Siege;
		default: return WSFTags::MoveType::Infantry;
		}
	}

	/** 热力图单次绘制只查询一次各地表的兵种参数。格子只按配方混合，避免每格重复做标签查找。 */
	using FCosts = TArray<float, TInlineAllocator<16>>;
	static void ReadCosts(const UWSFTerrainEdMode& Mode, FCosts& Costs)
	{
		const FGameplayTag Tag = Movement(Mode.TravelMode);
		for (const UWSFTerrainProfile* Profile : Mode.GetProfiles())
		{
			Costs.Add(IsValid(Profile) ? Profile->GetTraversalCostForMoveType(Tag) : 1.f);
		}
	}

	static FLinearColor CostColor(float Cost)
	{
		if (Cost <= 0.f) { return FLinearColor(1.f, 0.f, .08f); }
		const FLinearColor Normal(.13f, .86f, .38f);
		if (Cost < 1.f) { return FMath::Lerp(FLinearColor(.05f, .46f, 1.f), Normal, Cost); }
		return FMath::Lerp(Normal, FLinearColor(1.f, .42f, .01f), FMath::Min(1.f, Cost - 1.f));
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
		SNew(SBox).Visibility_Lambda([Mode]()
		{
			return Mode.IsValid() && Mode->GetSurfacePreview() == ESurfacePreview::Cost ? EVisibility::Collapsed : EVisibility::Visible;
		})
		[
			Option(Mode, TEXT("热力图"), TEXT("鼠标附近 33 × 33 格，蓝色低、橙色高。显示当前层的权重或密度。主地表预览只标注该编号的格子。"),
				[](const auto& M) { return M.InspectLayer == Heat; },
				[](auto& M, bool bOn) { M.InspectLayer = bOn ? Heat : Off; })
		]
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
			Option(Mode, TEXT("吸管"), TEXT("左键取样，Esc 取消。外观取格心合并底色后的最强层，其他预览取实际主地表。"),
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
	Brush.PaletteIndex = SurfacePreview == WSFTerrainEditor::ESurfacePreview::Appearance
		? Target->Layers.SurfaceAt(Target->Field, Target->Field.GetCellIndex(Cell), true).Slots[0]
		: Target->Field.GetCell(Cell).TerrainPaletteIndex;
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
		const int32 Index = Field.GetCellIndex(Cell);
		const FWSFBattleCell& Ground = Field.Cells[Index];
		const auto Visual = Target->Layers.SurfaceAt(Field, Index, true);
		const TCHAR* Source = Ground.SurfaceMode == 2 ? TEXT("手动覆盖") : Ground.SurfaceMode == 1
			? TEXT("自动") : TEXT("原始地表");
		Text += FString::Printf(TEXT("\n所选层权重 %.1f%%   ·   外观主层 %d   ·   %s"),
			SurfaceWeight(Visual, Brush.PaletteIndex) * 100., int32(Visual.Slots[0]), Source);
		if (SurfacePreview == WSFTerrainEditor::ESurfacePreview::Cost)
		{
			FCosts Costs, Scales;
			ReadCosts(*this, Costs);
			for (const UWSFTerrainProfile* Profile : Profiles)
			{
				Scales.Add(IsValid(Profile) ? Profile->MaxClimbScale : 1.f);
			}
			const auto Recipe = Target->Layers.SurfaceAt(Field, Index);
			const float Cost = WSFSurfaceBlend::Traversal(Recipe, Costs);
			Text += Cost > 0.f ? FString::Printf(TEXT("\n通行代价 %.2f"), Cost) : TEXT("\n禁止通行");
			Text += FString::Printf(TEXT("   ·   抓地力 %.2f"), WSFSurfaceBlend::Climb(Recipe, Scales));
		}
	}
	return FText::FromString(Text);
}

void UWSFTerrainEdMode::DrawBrushOverlay(IToolsContextRenderAPI* API)
{
	using namespace WSFTerrainInspection;
	const bool bCosts = PanelTab == EPanelTab::Paint && SurfacePreview == WSFTerrainEditor::ESurfacePreview::Cost;
	if ((!bCosts && InspectLayer == Off) || !bOverField || !API || !IsReady()) { return; }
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
	FCosts Costs;
	if (bCosts) { ReadCosts(*this, Costs); }
	const auto Area = Bounds(16);
	if (Area.IsEmpty()) { return; }
	const FVector Center(Cursor.X, Cursor.Y, Field.SampleGroundHeight(Cursor));
	const float Spacing = GridSpacing(API->GetSceneView(), Center, Field.CellSize);
	const float Dot = FMath::Clamp(.52f * Spacing, 1.f, 6.f);
	const float BlockedDot = FMath::Clamp(.76f * Spacing, 1.5f, 9.f);
	const float HeatLimit = FMath::Clamp(.6f * Spacing, 1.f, 7.f);
	for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
	{
		for (int32 X = Area.Min.X; X < Area.Max.X; ++X)
		{
			const int32 Index = Field.GetCellIndex(X, Y);
			const FVector2f Point = Field.CellToWorldCenter(X, Y);
			const FVector Position(Point.X, Point.Y, Field.Cells[Index].BaseHeight + 2.f);
			if (bCosts)
			{
				const auto Recipe = Target->Layers.SurfaceAt(Field, Index);
				const float Cost = WSFSurfaceBlend::Traversal(Recipe, Costs);
				PDI->DrawPoint(Position, CostColor(Cost), Cost > 0.f ? Dot : BlockedDot, SDPG_Foreground);
				continue;
			}

			float Amount;
			if (bPlants) { Amount = Layer ? Layer->Density[Index] / 255.f : 0.f; }
			else if (ShowsLogicOnly()) { Amount = Field.Cells[Index].TerrainPaletteIndex == Brush.PaletteIndex ? 1.f : 0.f; }
			else { Amount = SurfaceWeight(Target->Layers.SurfaceAt(Field, Index, true), Brush.PaletteIndex); }
			if (Amount <= 0.f) { continue; }
			const FLinearColor Color = FMath::Lerp(FLinearColor(.04f, .4f, 1.f), FLinearColor(1.f, .32f, .01f), Amount);
			PDI->DrawPoint(Position, Color, FMath::Min(HeatLimit, 3.f + 4.f * Amount), SDPG_Foreground);
		}
	}
}
