// Copyright WarSim Team. All Rights Reserved.

#include "Scenario/WSFFieldAuthoring.h"

#include "Battle/WSFScenarioAssets.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailCustomization.h"
#include "InputCoreTypes.h"
#include "Misc/MessageDialog.h"
#include "PropertyEditorModule.h"
#include "Rendering/DrawElements.h"
#include "ScopedTransaction.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file WSFFieldDetails.cpp
 * @brief 模板详情仅负责创建平地和铺坡。地表绘制与自动推导统一由关卡地形模式管理。
 */

namespace WSFFieldAuthoring
{
	/** 详情预览以颜色区分地表，以亮度区分高程。大图采样显示，避免展开整个格子数组。 */
	class SFieldPreview final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SFieldPreview) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&, TWeakObjectPtr<UWSFBattleFieldAsset> InAsset, TSharedRef<FBrush> InBrush)
		{
			Asset = InAsset;
			Selection = InBrush;
		}

		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			const auto* Target = Asset.Get();
			if (!Target || !Target->Field.IsValidGrid() || Event.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return FReply::Unhandled();
			}
			const auto& Field = Target->Field;
			const FLayout Layout(Field, Geometry.GetLocalSize());
			const FVector2f Local = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
			if (Layout.Scale <= 0)
			{
				return FReply::Unhandled();
			}
			const FVector2f Point = (Local - Layout.Base) / Layout.Scale;
			const FIntPoint Cell(FMath::FloorToInt(Point.X), FMath::FloorToInt(Point.Y));
			if (!Field.IsValidCell(Cell))
			{
				return FReply::Unhandled();
			}
			Selection->Select(Cell, Event.IsShiftDown());
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled();
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(240, 160);
		}

		virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
			FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override
		{
			const auto* Target = Asset.Get();
			if (!Target || !Target->Field.IsValidGrid())
			{
				return Layer;
			}
			const auto& Field = Target->Field;
			const int32 Columns = FMath::Min(Field.GridWidth, 96);
			const int32 Rows = FMath::Min(Field.GridHeight, 64);
			const FLayout Layout(Field, Geometry.GetLocalSize());
			const FVector2f Tile(Layout.Bounds.X / Columns, Layout.Bounds.Y / Rows);
			const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
			for (int32 Row = 0; Row < Rows; ++Row)
			{
				for (int32 Col = 0; Col < Columns; ++Col)
				{
					const int32 X = static_cast<int32>(int64(Col) * Field.GridWidth / Columns);
					const int32 Y = static_cast<int32>(int64(Row) * Field.GridHeight / Rows);
					const auto& Cell = Field.GetCell(X, Y);
					const uint8 Hue = static_cast<uint8>(84 + 97 * Cell.TerrainPaletteIndex);
					const float Brightness = FMath::Clamp(120.0f + Cell.BaseHeight * 0.2f, 35.0f, 250.0f);
					const FLinearColor Color = Target->Palette.IsValidIndex(Cell.TerrainPaletteIndex)
						&& Target->Palette[Cell.TerrainPaletteIndex] && FMath::IsFinite(Cell.BaseHeight)
						? FLinearColor::MakeFromHSV8(Hue, 142, static_cast<uint8>(Brightness)) : FLinearColor::Red;
					const auto Origin = Layout.Base + FVector2f(Col * Tile.X, Row * Tile.Y);
					FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(Tile, FSlateLayoutTransform(Origin)),
						White, ESlateDrawEffect::None, Color);
				}
			}
			const FIntPoint First = Selection->First;
			const FIntPoint Extent = Selection->Extent;
			if (Field.IsValidCell(First) && Extent.X > 0 && Extent.Y > 0
				&& Extent.X <= Field.GridWidth - First.X && Extent.Y <= Field.GridHeight - First.Y)
			{
				const FVector2f Start = Layout.Base + FVector2f(First.X, First.Y) * Layout.Scale;
				const FVector2f Span = FVector2f(Extent.X, Extent.Y) * Layout.Scale;
				FSlateDrawElement::MakeGeometryOutline(Out, Layer + 1,
					Geometry.ToPaintGeometry(Span, FSlateLayoutTransform(Start)));
				return Layer + 1;
			}
			return Layer;
		}

	private:
		/** 采样图只限于绘制。选区与拾取均使用完整分辨率，不能将缩略图下标直接当作格坐标。 */
		struct FLayout
		{
			float Scale;
			FVector2f Bounds;
			FVector2f Base;

			FLayout(const FWSFBattleField25D& Field, FVector2f Size)
				: Scale(FMath::Min(Size.X / Field.GridWidth, Size.Y / Field.GridHeight))
				, Bounds(Field.GridWidth * Scale, Field.GridHeight * Scale)
				, Base((Size - Bounds) * 0.5f)
			{
			}
		};

		TWeakObjectPtr<UWSFBattleFieldAsset> Asset;
		TSharedPtr<FBrush> Selection;
	};

	class FFieldDetails final : public IDetailCustomization
	{
	public:
		static TSharedRef<IDetailCustomization> Make()
		{
			return MakeShared<FFieldDetails>();
		}

		virtual void CustomizeDetails(IDetailLayoutBuilder& Details) override
		{
			TArray<TWeakObjectPtr<UObject>> Objects;
			Details.GetObjectsBeingCustomized(Objects);
			// 多选时不允许整批替换不同尺寸的场地。绑定共享库后快照只由同步操作更新。
			Details.HideProperty(GET_MEMBER_NAME_CHECKED(UWSFBattleFieldAsset, Field));
			// 图层映射由地形绘制和图像交换维护，避免从详情面板绕过地表同步直接改写。
			Details.HideProperty(GET_MEMBER_NAME_CHECKED(UWSFBattleFieldAsset, Layers));
			if (Objects.ContainsByPredicate([](const auto& Item)
				{
					const auto* Field = Cast<UWSFBattleFieldAsset>(Item.Get());
					return Field && Field->PaletteLibrary != nullptr;
				}))
			{
				Details.HideProperty(GET_MEMBER_NAME_CHECKED(UWSFBattleFieldAsset, Palette));
				Details.HideProperty(GET_MEMBER_NAME_CHECKED(UWSFBattleFieldAsset, PaletteColors));
			}
			auto* Asset = Objects.Num() == 1 ? Cast<UWSFBattleFieldAsset>(Objects[0].Get()) : nullptr;
			if (!Asset)
			{
				return;
			}
			Target = Asset;
			if (Asset->Field.IsValidGrid())
			{
				Brush->Dimensions = FIntPoint(Asset->Field.GridWidth, Asset->Field.GridHeight);
				Brush->CellSize = Asset->Field.CellSize;
			}
			const FText Title = FText::FromString(TEXT("地形模板 · 高度与坡面"));
			auto& Panel = Details.EditCategory(TEXT("WSFFieldAuthoring"), Title, ECategoryPriority::Important);
			Panel.AddCustomRow(Title).WholeRowContent()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).AutoWrapText(true)
					.Text(FText::FromString(TEXT("这里编辑独立模板。将模板拖入关卡后，请在地形模式中编辑该关卡的副本。\n示意图左上格为 (0,0)，向右为 X，向下为 Y。颜色表示地表，高处较亮，红色表示无效数据。单击选择起点，按住 Shift 单击另一角扩选。")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
				[
					SAssignNew(Preview, SFieldPreview, Target, Brush)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).AutoWrapText(true).Text_Lambda([Weak = Target]()
					{
						const auto* Current = Weak.Get();
						if (!Current || !Current->Field.IsValidGrid())
						{
							return FText::FromString(TEXT("模板中尚无有效地形"));
						}
						const auto& Field = Current->Field;
						return FText::FromString(FString::Printf(TEXT("当前 %d × %d 格，格长 %g cm，原点 (%g, %g)"),
							Field.GridWidth, Field.GridHeight, Field.CellSize, Field.Origin2D.X, Field.Origin2D.Y));
					})
				]
			];

			AddPair(Panel, TEXT("模板宽、高（格）"), Brush->Dimensions.X, Brush->Dimensions.Y);
			const FText SizeLabel = FText::FromString(TEXT("格长（cm）"));
			Panel.AddCustomRow(SizeLabel)
			.NameContent()[SNew(STextBlock).Text(SizeLabel)]
			.ValueContent()[Number(Brush->CellSize)];
			AddPair(Panel, TEXT("起点格 X、Y"), Brush->First.X, Brush->First.Y);
			AddPair(Panel, TEXT("选区宽、高（格）"), Brush->Extent.X, Brush->Extent.Y);
			AddPair(Panel, TEXT("首尾高度（cm）"), Brush->NearHeight, Brush->FarHeight);
			Panel.AddCustomRow(Title).WholeRowContent()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)[Action(TEXT("创建平地"), EEdit::Initialize)]
					+ SHorizontalBox::Slot().FillWidth(1)[Action(TEXT("沿 X 铺坡"), EEdit::SlopeX)]
					+ SHorizontalBox::Slot().FillWidth(1)[Action(TEXT("沿 Y 铺坡"), EEdit::SlopeY)]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
				[
					SNew(STextBlock).AutoWrapText(true)
					.Text(FText::FromString(TEXT("创建平地使用首高度和地表列表的第一项。铺坡只改变选区高度。绘制地表请在关卡的地形模式中操作。")))
				]
			];
		}

	private:
		TWeakObjectPtr<UWSFBattleFieldAsset> Target;
		TSharedRef<FBrush> Brush = MakeShared<FBrush>();
		TSharedPtr<SFieldPreview> Preview;

		template<typename T>
		TSharedRef<SWidget> Number(T& Value)
		{
			// 控件可能比详情布局存活更久，两个回调共同持有数值所属的临时编辑参数。
			return SNew(SNumericEntryBox<T>)
				.MinDesiredValueWidth(56)
				.Value_Lambda([Keep = Brush, &Value]() { return TOptional<T>(Value); })
				.OnValueCommitted_Lambda([View = Preview, &Value](T NewValue, ETextCommit::Type)
				{
					Value = NewValue;
					View->Invalidate(EInvalidateWidgetReason::Paint);
				});
		}

		template<typename A, typename B>
		void AddPair(IDetailCategoryBuilder& Category, const TCHAR* Name, A& First, B& Last)
		{
			const FText Label = FText::FromString(Name);
			Category.AddCustomRow(Label)
			.NameContent()[SNew(STextBlock).Text(Label)]
			.ValueContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[Number(First)]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)[Number(Last)]
			];
		}

		TSharedRef<SWidget> Action(const TCHAR* Caption, EEdit Edit)
		{
			const FText Label = FText::FromString(Caption);
			return SNew(SButton).Text(Label).HAlign(HAlign_Center)
				.OnClicked_Lambda([Weak = Target, Data = Brush, View = Preview, Edit, Label]()
				{
					auto* Asset = Weak.Get();
					if (!Asset || (Edit == EEdit::Initialize && (!Asset->Field.Cells.IsEmpty() || Asset->Layers.HasImages()
						|| !Asset->Vegetation.Layers.IsEmpty()) && FMessageDialog::Open(EAppMsgType::YesNo,
							RebuildWarning(*Asset)) != EAppReturnType::Yes) || !Weak.IsValid())
					{
						return FReply::Handled();
					}

					FString Error;
					FScopedTransaction Transaction(Label);
					if (!Data->Apply(*Asset, Edit, Error))
					{
						Transaction.Cancel();
						FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
						return FReply::Handled();
					}
					View->Invalidate(EInvalidateWidgetReason::Paint);
					Asset->PostEditChange();
					return FReply::Handled();
				});
		}
	};

	void Register()
	{
		auto& Properties = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		Properties.RegisterCustomClassLayout(UWSFBattleFieldAsset::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FFieldDetails::Make));
	}

	void Unregister()
	{
		if (auto* Properties = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
		{
			Properties->UnregisterCustomClassLayout(UWSFBattleFieldAsset::StaticClass()->GetFName());
		}
	}
}
