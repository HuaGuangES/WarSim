// Copyright WarSim Team. All Rights Reserved.

#include "Scenario/WSFFormationAuthoring.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailCustomization.h"
#include "InputCoreTypes.h"
#include "Misc/MessageDialog.h"
#include "Organization/WSFGroupDefinition.h"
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
 * @file WSFFormationDetails.cpp
 * @brief 阵型数据资产的二维排布。局部 +X 向上、+Y 向右，旋转和拾取互为逆变换。
 */

namespace WSFFormationAuthoring
{
	// 仅限制详情面板每次绘制的图元数量，游戏编制和运行时槽位生成不受预览上限影响。
	constexpr int32 PreviewLimit = 1024;

	bool FPreview::Build(const UWSFFormationProfile& Asset, TArray<FVector2f>& Out) const
	{
		Out.Reset();
		return Count > 0 && Count <= PreviewLimit && Asset.BuildSlots(Count, Leader, Out);
	}

	bool FPreview::Apply(UWSFFormationProfile& Asset, EEdit Edit, FVector2D Point, double HitRadius)
	{
		if (Point.ContainsNaN() || !FMath::IsFinite(HitRadius) || HitRadius <= 0)
		{
			return false;
		}

		TArray<FVector2D> Slots;
		TArray<float> Angles;
		if (Edit == EEdit::Bake)
		{
			TArray<FVector2f> Built;
			if (Asset.Layout == EWSFSlotLayout::Custom || !Build(Asset, Built))
			{
				return false;
			}
			for (int32 Index = 0; Index < Built.Num(); ++Index)
			{
				if (Index != Leader)
				{
					Slots.Emplace(Built[Index]);
					// 环阵烘焙到自定义槽表后不再动态计算径向，须把当时的警戒方向一并保存。
					if (Asset.Layout == EWSFSlotLayout::Ring && Asset.bRingFacesOutward)
					{
						const auto Offset = Built[Index];
						Angles.Add(Offset.IsNearlyZero() ? 0.0f : FMath::RadiansToDegrees(FMath::Atan2(Offset.Y, Offset.X)));
					}
				}
			}
		}
		else
		{
			if (Asset.Layout != EWSFSlotLayout::Custom)
			{
				return false;
			}

			// 删除按当前视图中的拾取半径选择最近槽位。添加和移动领袖按厘米吸附，禁止制造重叠中心。
			Slots = Asset.CustomSlots;
			Angles = Asset.CustomFacingDegrees;
			if (!Angles.IsEmpty() && Angles.Num() != Slots.Num())
			{
				return false;
			}
			if (Edit == EEdit::Remove)
			{
				int32 Nearest = INDEX_NONE;
				double Best = FMath::Square(HitRadius);
				for (int32 Index = 0; Index < Slots.Num(); ++Index)
				{
					const double Score = FVector2D::DistSquared(Slots[Index], Point);
					if (Score <= Best)
					{
						Nearest = Index;
						Best = Score;
					}
				}
				if (Nearest == INDEX_NONE)
				{
					return false;
				}
				Slots.RemoveAt(Nearest);
				if (!Angles.IsEmpty())
				{
					Angles.RemoveAt(Nearest);
				}
			}
			else
			{
				Point = FVector2D(FMath::RoundToDouble(Point.X), FMath::RoundToDouble(Point.Y));
				if ((Leader != INDEX_NONE && Point.IsNearlyZero()) || Slots.ContainsByPredicate(
					[Point](const FVector2D& Slot) { return Slot.Equals(Point, 0.5); }))
				{
					return false;
				}
				if (Edit == EEdit::Add)
				{
					Slots.Add(Point);
					if (!Angles.IsEmpty())
					{
						Angles.Add(0.0f);
					}
				}
				else if (Edit == EEdit::MoveLeader && Leader != INDEX_NONE)
				{
					for (FVector2D& Slot : Slots)
					{
						Slot -= Point;
					}
				}
				else
				{
					return false;
				}
			}
		}

		// 自定义阵型至少需要一个普通槽位，删除最后一个槽位时仍保留可用的原资产。
		if (Slots.IsEmpty() || Slots.Num() > PreviewLimit - (Leader != INDEX_NONE ? 1 : 0)
			|| Slots.ContainsByPredicate([](const FVector2D& Slot) { return FVector2f(Slot).ContainsNaN(); }))
		{
			return false;
		}
		Asset.Modify();
		Asset.Layout = EWSFSlotLayout::Custom;
		Asset.CustomSlots = MoveTemp(Slots);
		Asset.CustomFacingDegrees = MoveTemp(Angles);
		Count = Asset.CustomSlots.Num() + (Leader != INDEX_NONE ? 1 : 0);
		Leader = FMath::Min(Leader, Count - 1);
		return true;
	}

	/** 显示和鼠标命中共用同一次布局换算。改变预览朝向时绝不改写局部槽位。 */
	struct FProjection
	{
		FVector2f Center;
		float Scale = 0.0f;
		float Degrees = 0.0f;

		FProjection(FVector2f Size, const FPreview& View, const UWSFFormationProfile& Asset)
			: Center(Size * 0.5f), Degrees(static_cast<float>(View.Yaw))
		{
			// 用双精度计算包围半径，避免极大但有限的局部位置在取长度前先溢出。
			double Radius = 600.0;
			if (View.Build(Asset, Slots))
			{
				for (const FVector2f& Slot : Slots)
				{
					Radius = FMath::Max(Radius, FVector2D(Slot).Size());
				}
			}
			Scale = static_cast<float>(FMath::Max(0.0f, FMath::Min(Center.X, Center.Y) - 15.0f) / Radius);
		}

		FVector2f ToScreen(FVector2f Point) const
		{
			const FVector2f Offset = (Point * Scale).GetRotated(Degrees);
			return Center + FVector2f(Offset.Y, -Offset.X);
		}

		FVector2D ToLocal(FVector2f Point) const
		{
			const FVector2f Offset = Point - Center;
			return FVector2D(FVector2f(-Offset.Y, Offset.X).GetRotated(-Degrees)) / Scale;
		}

		TArray<FVector2f> Slots;
	};

	class SFormationPreview final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SFormationPreview) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&, TWeakObjectPtr<UWSFFormationProfile> InAsset, TSharedRef<FPreview> InView)
		{
			Asset = InAsset;
			View = InView;
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(250, 236);
		}

		FReply Apply(EEdit Edit, FVector2D Point, double HitRadius)
		{
			auto* Target = Asset.Get();
			if (!Target || !IsEnabled())
			{
				return FReply::Unhandled();
			}
			if (Edit == EEdit::Bake && !Target->CustomSlots.IsEmpty() && FMessageDialog::Open(EAppMsgType::YesNo,
				FText::FromString(TEXT("以当前预览替换已有自定义槽位？"))) != EAppReturnType::Yes)
			{
				return FReply::Handled();
			}
			FScopedTransaction Transaction(FText::FromString(TEXT("编辑战术阵型槽位")));
			if (!View->Apply(*Target, Edit, Point, HitRadius))
			{
				Transaction.Cancel();
				return FReply::Handled();
			}
			Invalidate(EInvalidateWidgetReason::Paint);
			Target->PostEditChange();
			return FReply::Handled();
		}

		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
		{
			const auto* Target = Asset.Get();
			const bool bRemove = Event.GetEffectingButton() == EKeys::RightMouseButton;
			if (!Target || Target->Layout != EWSFSlotLayout::Custom
				|| (!bRemove && Event.GetEffectingButton() != EKeys::LeftMouseButton))
			{
				return FReply::Unhandled();
			}
			const FProjection Layout(Geometry.GetLocalSize(), *View, *Target);
			if (Layout.Scale <= 0)
			{
				return FReply::Unhandled();
			}
			const FVector2D Point = Layout.ToLocal(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
			return Apply(bRemove ? EEdit::Remove : Event.IsShiftDown() ? EEdit::MoveLeader : EEdit::Add,
				Point, 10.0 / Layout.Scale);
		}

		virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
			FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override
		{
			const auto* Target = Asset.Get();
			if (!Target)
			{
				return Layer;
			}
			const FVector2f Size = Geometry.GetLocalSize();
			const FProjection Layout(Size, *View, *Target);
			const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"));
			auto Box = [&](int32 Depth, FVector2f Center, FVector2f Span, FLinearColor Color)
			{
				FSlateDrawElement::MakeBox(Out, Layer + Depth, Geometry.ToPaintGeometry(Span,
					FSlateLayoutTransform(Center - Span * 0.5f)), White, ESlateDrawEffect::None, Color);
			};
			const FLinearColor Grid(0.1f, 0.16f, 0.21f);
			const FLinearColor Gold(1.0f, 0.63f, 0.13f);
			Box(0, Layout.Center, Size, FLinearColor(0.02f, 0.035f, 0.05f));
			Box(1, Layout.Center, FVector2f(Size.X, 1), Grid);
			Box(1, Layout.Center, FVector2f(1, Size.Y), Grid);
			if (Layout.Scale <= 0)
			{
				return Layer + 1;
			}

			// 金色短线指向阵型前方。领袖占据较大的金色方块，自定义槽位始终按编制顺序显示。
			const FVector2f Forward = FVector2f(0, -3).GetRotated(Layout.Degrees);
			for (int32 I = 2; I < 8; ++I)
			{
				Box(2, Layout.Center + Forward * I, FVector2f(2, 2), Gold);
			}
			for (int32 Index = 0; Index < Layout.Slots.Num(); ++Index)
			{
				const bool bLeader = Index == View->Leader;
				const FVector2f Span = bLeader ? FVector2f(13, 13) : FVector2f(9, 9);
				const auto Center = Layout.ToScreen(Layout.Slots[Index]);
				const FLinearColor Tint = bLeader ? Gold : FLinearColor(0.08f, 0.72f, 0.88f);
				Box(3, Center, Span, Tint);
				if (!bLeader)
				{
					// 偏角只在阵型局部坐标中编辑。改变预览角度、移动参考点都不改写已指定的朝向。
					const int32 Rank = Index - (View->Leader != INDEX_NONE && Index > View->Leader ? 1 : 0);
					FVector2f Axis = Forward;
					if (Target->Layout == EWSFSlotLayout::Ring && Target->bRingFacesOutward && !Layout.Slots[Index].IsNearlyZero())
					{
						Axis = (Center - Layout.Center).GetSafeNormal() * 3.0f;
					}
					else if (Target->Layout == EWSFSlotLayout::Custom && Target->CustomFacingDegrees.IsValidIndex(Rank))
					{
						Axis = Forward.GetRotated(Target->CustomFacingDegrees[Rank]);
					}
					for (int32 Step = 2; Step <= 4; ++Step)
					{
						Box(3, Center + Axis * Step, FVector2f(2, 2), Tint);
					}
				}
			}
			return Layer + 3;
		}

	private:
		TWeakObjectPtr<UWSFFormationProfile> Asset;
		TSharedPtr<FPreview> View;
	};

	class FFormationDetails final : public IDetailCustomization
	{
	public:
		static TSharedRef<IDetailCustomization> Make()
		{
			return MakeShared<FFormationDetails>();
		}

		virtual void CustomizeDetails(IDetailLayoutBuilder& Details) override
		{
			TArray<TWeakObjectPtr<UObject>> Objects;
			Details.GetObjectsBeingCustomized(Objects);
			auto* Asset = Objects.Num() == 1 ? Cast<UWSFFormationProfile>(Objects[0].Get()) : nullptr;
			if (!Asset)
			{
				return;
			}
			if (Asset->Layout == EWSFSlotLayout::Custom)
			{
				View->Count = FMath::Min(PreviewLimit - 1, Asset->CustomSlots.Num()) + 1;
			}
			const FText Title = FText::FromString(TEXT("阵型槽位预览"));
			auto& Panel = Details.EditCategory(TEXT("WSFFormationPreview"), Title, ECategoryPriority::Important);
			Panel.AddCustomRow(Title).WholeRowContent()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).AutoWrapText(true)
					.Text(FText::FromString(TEXT("金色表示领袖与前方，蓝色表示成员。调整人数模拟减员。转为自定义阵型后，左键加人、右键移除、Shift + 左键移动领袖。")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
				[
					SAssignNew(Preview, SFormationPreview, TWeakObjectPtr<UWSFFormationProfile>(Asset), View)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SButton).HAlign(HAlign_Center)
					.Text(FText::FromString(TEXT("以当前排布生成自定义槽位")))
					.IsEnabled_Lambda([Weak = TWeakObjectPtr<UWSFFormationProfile>(Asset)]()
					{
						return Weak.IsValid() && Weak->Layout != EWSFSlotLayout::Custom;
					})
					.OnClicked_Lambda([Widget = Preview]()
					{
						return Widget->Apply(EEdit::Bake, FVector2D::ZeroVector, 1.0);
					})
				]
			];
			AddControl(Panel, TEXT("预览人数"), &FPreview::Count, 1, PreviewLimit);
			AddControl(Panel, TEXT("领袖序号（-1 无领袖）"), &FPreview::Leader, INDEX_NONE, PreviewLimit - 1);
			AddControl(Panel, TEXT("朝向（度）"), &FPreview::Yaw, -180, 180);
		}

	private:
		TSharedRef<FPreview> View = MakeShared<FPreview>();
		TSharedPtr<SFormationPreview> Preview;

		void AddControl(IDetailCategoryBuilder& Panel, const TCHAR* Label, int32 FPreview::* Field, int32 Min, int32 Max)
		{
			const auto Text = FText::FromString(Label);
			const auto Update = [Data = View, Field, Widget = Preview, Min, Max](int32 Value)
			{
				Data.Get().*Field = FMath::Clamp(Value, Min, Max);
				Data->Leader = FMath::Min(Data->Leader, Data->Count - 1);
				Widget->Invalidate(EInvalidateWidgetReason::Paint);
			};
			Panel.AddCustomRow(Text).NameContent()[SNew(STextBlock).Text(Text)]
			.ValueContent()
			[
				SNew(SNumericEntryBox<int32>).AllowSpin(true).MinValue(Min).MaxValue(Max)
				.Value_Lambda([Data = View, Field]() { return TOptional<int32>(Data.Get().*Field); })
				.OnValueChanged_Lambda(Update)
				.OnValueCommitted_Lambda([Update](int32 Value, ETextCommit::Type) { Update(Value); })
			];
		}
	};

	void Register()
	{
		auto& Properties = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		Properties.RegisterCustomClassLayout(UWSFFormationProfile::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FFormationDetails::Make));
	}

	void Unregister()
	{
		if (auto* Properties = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
		{
			Properties->UnregisterCustomClassLayout(UWSFFormationProfile::StaticClass()->GetFName());
		}
	}
}
