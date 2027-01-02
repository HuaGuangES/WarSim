// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainComponentDetails.h"

#include "Battle/WSFScenarioAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "IDetailCustomization.h"
#include "LevelEditor.h"
#include "Materials/MaterialInterface.h"
#include "PropertyEditorModule.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

namespace WSFTerrainEditor
{
	static FDelegateHandle ComponentsChangedHandle;

	static void RefreshComponentTree()
	{
		if (auto* Level = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
		{
			Level->BroadcastComponentsEdited();
		}
	}

	// 列表只保存分块索引。滚动到可见区域时再读取当前网格，不保留组件、材质或实例变换。
	// 由列表的行生成委托持有索引数组，弹窗关闭后即可释放。
	static TSharedRef<SWidget> BlockList(int32 Count, TFunction<FText(int32)> Describe)
	{
		if (Count <= 0) { return SNew(STextBlock).Text(FText::FromString(TEXT("暂无分块"))); }
		using FIndex = TSharedPtr<int32>;
		auto Items = MakeShared<TArray<FIndex>>();
		Items->Reserve(Count);
		for (int32 I = 0; I < Count; ++I) { Items->Add(MakeShared<int32>(I)); }
		return SNew(SBox).WidthOverride(510.f).HeightOverride(FMath::Min(Count, 8) * 50.f + 4.f)
		[
			SNew(SListView<FIndex>)
			.ListItemsSource(&Items.Get())
			.SelectionMode(ESelectionMode::None)
			.OnGenerateRow_Lambda([Items, Describe = MoveTemp(Describe)](FIndex Index, const TSharedRef<STableViewBase>& Owner)
			{
				const FText Label = Describe(*Index);
				return SNew(STableRow<FIndex>, Owner).Padding(FMargin(8.f, 5.f))
				[
					SNew(STextBlock).Text(Label).ToolTipText(Label).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				];
			})
		];
	}

	static TSharedRef<SWidget> GroundBlocks(TWeakObjectPtr<UWSFTerrainSurfaceComponent> Surface)
	{
		const int32 Count = Surface.IsValid() ? Surface->GetTerrainRenderStats().Chunks : 0;
		return BlockList(Count, [Surface](int32 I)
		{
			const auto* Mesh = Surface.IsValid() ? Surface->GetDisplayChunk(I) : nullptr;
			if (!IsValid(Mesh)) { return FText::FromString(TEXT("分块已撤下")); }
			const auto Levels = Surface->GetDisplayLODLevels();
			const auto Counts = Surface->GetDisplayChunkCounts(I);
			return FText::FromString(FString::Printf(TEXT("#%d   LOD %d   ·   %d 顶点   ·   %d 三角形\n%s   ·   %s"),
				I, Levels.IsValidIndex(I) ? int32(Levels[I]) : INDEX_NONE, Counts.X, Counts.Y,
				*Mesh->GetName(), *GetNameSafe(Mesh->GetMaterial(0))));
		});
	}

	static TSharedRef<SWidget> PlantBlocks(TWeakObjectPtr<UWSFVegetationRenderer> Plants)
	{
		// 块键按类型、行、列稳定排序。只读取实例计数，密度变化不会增加单行的查询开销。
		using FKey = TPair<FName, FIntPoint>;
		TArray<FKey> Keys;
		if (Plants.IsValid()) { Plants->GetDisplayBlockKeys(Keys); }
		Keys.Sort([](const FKey& A, const FKey& B)
		{
			if (A.Key != B.Key) { return A.Key.LexicalLess(B.Key); }
			return A.Value.Y != B.Value.Y ? A.Value.Y < B.Value.Y : A.Value.X < B.Value.X;
		});
		const int32 Count = Keys.Num();
		return BlockList(Count, [Plants, Keys = MoveTemp(Keys)](int32 I)
		{
			const auto& Key = Keys[I];
			const auto* Mesh = Plants.IsValid() ? Plants->GetDisplayBlock(Key.Key, Key.Value) : nullptr;
			if (!IsValid(Mesh)) { return FText::FromString(TEXT("分块已撤下")); }
			return FText::FromString(FString::Printf(TEXT("%s   ·   格块 (%d, %d)   ·   %d 实例\n%s   ·   %s"),
				*Key.Key.ToString(), Key.Value.X, Key.Value.Y, Mesh->GetInstanceCount(),
				*Mesh->GetName(), *GetNameSafe(Mesh->GetStaticMesh())));
		});
	}

	class FTerrainComponentDetails final : public IDetailCustomization
	{
	public:
		virtual void CustomizeDetails(IDetailLayoutBuilder& Builder) override
		{
			TArray<TWeakObjectPtr<UObject>> Objects;
			Builder.GetObjectsBeingCustomized(Objects);
			if (Objects.Num() != 1 || !Objects[0].IsValid()) { return; }
			UObject* Object = Objects[0].Get();
			auto* Actor = Cast<AWSFTerrainActor>(Object);
			auto* Surface = Actor ? Actor->GetTerrainSurfaceComponent() : Cast<UWSFTerrainSurfaceComponent>(Object);
			auto* Plants = Actor ? Actor->FindComponentByClass<UWSFVegetationRenderer>() : Cast<UWSFVegetationRenderer>(Object);
			if (!Actor)
			{
				const auto* Component = Cast<UActorComponent>(Object);
				if (!Component || !Cast<AWSFTerrainActor>(Component->GetOwner())) { return; }
			}
			// 直接编辑关卡内嵌的配置。派生的临时组件继续只读，避免出现两份互相覆盖的水文参数。
			if (Actor && Actor->OwnsField() && !Actor->GetWorld()->IsGameWorld())
			{
				auto& Water = Builder.EditCategory(TEXT("WSFMapWater"), FText::FromString(TEXT("地图水文")));
				const TArray<UObject*> Source{ Actor->FieldAsset.Get() };
				Water.AddExternalObjectProperty(Source, GET_MEMBER_NAME_CHECKED(UWSFBattleFieldAsset, WaterCycle));
				Water.AddExternalObjectProperty(Source, GET_MEMBER_NAME_CHECKED(UWSFBattleFieldAsset, WaterMaterial));
				Water.AddExternalObjectProperty(Source, GET_MEMBER_NAME_CHECKED(UWSFBattleFieldAsset, WaterRegions));
			}
			if (!Surface && !Plants) { return; }

			auto& Category = Builder.EditCategory(TEXT("WSFTerrainDisplay"), FText::FromString(TEXT("地形组件（只读）")), ECategoryPriority::Important);
			if (Surface)
			{
				const TWeakObjectPtr<UWSFTerrainSurfaceComponent> Weak = Surface;
				AddRow(Category, TEXT("WSFTerrainBlocks"), TEXT("地表"), [Weak]()
				{
					if (!Weak.IsValid()) { return FText::FromString(TEXT("已撤下")); }
					const auto& Stats = Weak->GetTerrainRenderStats();
					FString Text = FString::Printf(TEXT("%d 分块   ·   %s"), Stats.Chunks, Stats.bGPU ? TEXT("GPU") : TEXT("无图形资源"));
					if (Stats.Deferred > 0) { Text += FString::Printf(TEXT("   ·   %d 延后"), Stats.Deferred); }
					return FText::FromString(MoveTemp(Text));
				}, FOnGetContent::CreateStatic(&GroundBlocks, Weak));
			}
			if (Plants)
			{
				const TWeakObjectPtr<UWSFVegetationRenderer> Weak = Plants;
				AddRow(Category, TEXT("WSFVegetationBlocks"), TEXT("植被"), [Weak]()
				{
					if (!Weak.IsValid()) { return FText::FromString(TEXT("已撤下")); }
					return FText::FromString(FString::Printf(TEXT("%d 分块   ·   %d 实例%s"),
						Weak->GetBlockCount(), Weak->GetInstanceCount(), Weak->HasClippedTrees() ? TEXT("   ·   已截断") : TEXT("")));
				}, FOnGetContent::CreateStatic(&PlantBlocks, Weak));
			}
		}

	private:
		static void AddRow(IDetailCategoryBuilder& Category, FName Tag, const TCHAR* Name, TFunction<FText()> Summary, FOnGetContent Blocks)
		{
			const FText Label = FText::FromString(Name);
			Category.AddCustomRow(Label).WholeRowContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 18, 0)
				[
					SNew(STextBlock).Font(IDetailLayoutBuilder::GetDetailFont()).Text(Label)
				]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SComboButton).Tag(Tag).OnGetMenuContent(Blocks)
					.ToolTipText(FText::FromString(TEXT("展开查看各分块的网格信息")))
					.ButtonContent()
					[
						SNew(STextBlock).Font(IDetailLayoutBuilder::GetDetailFont()).Text_Lambda(MoveTemp(Summary))
					]
				]
			];
		}
	};

	void RegisterComponentDetails()
	{
		auto& Properties = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		for (auto* Class : { AWSFTerrainActor::StaticClass(), UWSFTerrainSurfaceComponent::StaticClass(), UWSFVegetationRenderer::StaticClass() })
		{
			Properties.RegisterCustomClassLayout(Class->GetFName(),
				FOnGetDetailCustomizationInstance::CreateLambda([]() { return MakeShared<FTerrainComponentDetails>(); }));
		}
		ComponentsChangedHandle = AWSFTerrainActor::OnDisplayComponentsChanged().AddStatic(&RefreshComponentTree);
	}

	void UnregisterComponentDetails()
	{
		AWSFTerrainActor::OnDisplayComponentsChanged().Remove(ComponentsChangedHandle);
		if (auto* Properties = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
		{
			for (auto* Class : { AWSFTerrainActor::StaticClass(), UWSFTerrainSurfaceComponent::StaticClass(), UWSFVegetationRenderer::StaticClass() })
			{
				Properties->UnregisterCustomClassLayout(Class->GetFName());
			}
		}
	}
}
