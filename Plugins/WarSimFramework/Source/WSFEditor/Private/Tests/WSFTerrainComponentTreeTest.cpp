// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Kismet2/ComponentEditorUtils.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "Toolkits/IToolkitHost.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SWindow.h"

namespace WSFTerrainComponentTreeTest
{
	// 截图专项才遍历真实布局。正常无头回归允许关卡编辑器关闭详情页或折叠分类。
	static TSharedPtr<SWidget> FindWidget(const TSharedRef<SWidget>& Widget, FName Type, FName Tag = NAME_None)
	{
		if (!Widget->GetVisibility().IsVisible()) { return nullptr; }
		if (Widget->GetType() == Type && (Tag.IsNone() || Widget->GetTag() == Tag)) { return Widget; }
		auto* Children = Widget->GetChildren();
		for (int32 I = 0; Children && I < Children->Num(); ++I)
		{
			if (auto Found = FindWidget(Children->GetChildAt(I), Type, Tag)) { return Found; }
		}
		return nullptr;
	}

	static bool Capture(TSharedPtr<SWidget> Widget, const FString& Name)
	{
		TArray<FColor> Pixels;
		FIntVector Size = FIntVector::ZeroValue;
		if (!Widget || !FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty()) { return false; }
		TArray64<uint8> Bytes;
		for (auto& Pixel : Pixels) { Pixel.A = 255; }
		FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("TerrainT20");
		return IFileManager::Get().MakeDirectory(*Folder, true)
			&& FFileHelper::SaveArrayToFile(Bytes, *(Folder / (Name + TEXT(".png"))));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainComponentTreeTest, "WarSim.M2.Editor.TerrainComponentTree",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainComponentTreeTest::RunTest(const FString& Parameters)
{
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("组件树回归仅在无人值守关卡编辑器运行"));
		return true;
	}
	auto& Modes = GLevelEditorModeTools();
	auto* World = Modes.GetWorld();
	if (!TestTrue(TEXT("空关卡支持地形选择与详情检查"), GEditor && !GEditor->PlayWorld && World
		&& Modes.GetToolkitHost().IsValid() && !TActorIterator<AWSFTerrainActor>(World))) { return false; }
	const bool bCapture = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainComponentCapture"));
	if (bCapture && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
	{
		if (auto Window = FSlateApplication::Get().FindWidgetWindow(Modes.GetToolkitHost()->GetParentWidget()))
		{
			// UE 默认只给组件树分配约六分之一的详情高度。拉高离屏窗口，同时显示两个管理节点。
			Window->Resize(FVector2D(1680, 1740));
		}
	}

	auto* Template = NewObject<UWSFBattleFieldAsset>();
	if (!WSFTerrainEditor::InitializeFlatField(*Template, {128, 128, 100.f})) { return false; }
	const bool bWasDirty = World->GetPackage()->IsDirty();
	const TWeakObjectPtr<AWSFTerrainActor> Placed = World->SpawnActor<AWSFTerrainActor>();
	if (!TestTrue(TEXT("放置正式地形"), Placed.IsValid() && !Placed->HasAnyFlags(RF_Transient))) { return false; }
	// 先选中再等待编辑器下一帧建网。整个流程不重新选择，避免掩盖延迟创建后组件树未更新的问题。
	GEditor->SelectNone(false, true, false);
	GEditor->SelectActor(Placed.Get(), true, true);
	TestTrue(TEXT("初次选中时尚未生成地表组件"), Placed->IsSelected() && Placed->AdoptFieldTemplate(*Template)
		&& !Placed->GetTerrainSurfaceComponent());

	auto CheckTree = [this, Placed](bool bWithPlants)
	{
		if (!TestTrue(TEXT("正式地形保持选中"), Placed.IsValid() && Placed->IsSelected() && Placed->OwnsField())) { return false; }
		const auto* Tags = UActorComponent::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UActorComponent, ComponentTags));
		auto IsReadOnlyNode = [Tags](const UActorComponent* Component)
		{
			if (!IsValid(Component) || !Component->IsRegistered() || Component->CreationMethod != EComponentCreationMethod::Native)
			{
				return false;
			}
			// 关卡组件树按原生属性筛选节点，详情能否写入由组件的 CanEditChange 单独决定。
			const auto* Property = FComponentEditorUtils::GetPropertyForEditableNativeComponent(Component);
			return Property && Property->HasAllPropertyFlags(CPF_EditConst | CPF_Transient)
				&& !Component->IsVisualizationComponent() && Tags && !Component->CanEditChange(Tags);
		};
		const auto* Surface = Placed->GetTerrainSurfaceComponent();
		const auto* Plants = Placed->FindComponentByClass<UWSFVegetationRenderer>();
		TestTrue(TEXT("原生地表节点可见且不可编辑"), IsReadOnlyNode(Surface));
		TestTrue(TEXT("原生植被节点按需出现且不可编辑"), bWithPlants ? IsReadOnlyNode(Plants) : !Plants);
		const int32 Chunks = Surface ? Surface->GetTerrainRenderStats().Chunks : 0;
		TestTrue(TEXT("对应分块可按索引只读查看"), Chunks > 1 && Surface->GetDisplayChunk(Chunks - 1)
			&& Surface->GetDisplayChunkCounts(0).Y > 0 && Surface->GetDisplayLODLevels().Num() == Chunks
			&& !Surface->GetDisplayChunk(Chunks));
		if (bWithPlants && Plants)
		{
			TArray<TPair<FName, FIntPoint>> Keys;
			Plants->GetDisplayBlockKeys(Keys);
			auto* Mesh = Keys.Num() == 2 ? Plants->GetDisplayBlock(Keys[0].Key, Keys[0].Value) : nullptr;
			TestTrue(TEXT("植被按类型与分块定位，失效键返回空"), Mesh && Mesh->GetInstanceCount() == 1 && Plants->GetInstanceCount() == 2
				&& !Plants->GetDisplayBlock(NAME_None, FIntPoint::ZeroValue));
		}
		const TInlineComponentArray<UMeshComponent*> Meshes(Placed.Get());
		TestTrue(TEXT("分块和植被实例参与显示但不占用组件树节点"), Meshes.Num() == Chunks + (bWithPlants ? 2 : 0)
			&& !Meshes.ContainsByPredicate([](const UMeshComponent* Mesh)
			{
				return FComponentEditorUtils::CanEditComponentInstance(Mesh, Mesh->GetAttachParent(), false);
			}));
		const auto* Hidden = AActor::StaticClass()->FindPropertyByName(AActor::GetHiddenPropertyName());
		TestTrue(TEXT("所属地形的游戏内隐藏设置仍可编辑"), Hidden && Placed->CanEditChange(Hidden));
		return true;
	};
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([Placed, CheckTree]()
	{
		if (!CheckTree(false)) { return; }
		// 两个分块各放一棵实体树，不受质量抽稀影响。只刷新地形数据，详情面板应自行更新。
		auto& Plants = Placed->FieldAsset->Vegetation;
		Plants.Library = WSFVegetation::CreateDefaultLibrary(Placed->FieldAsset);
		Plants.Library->Find(TEXT("Tree"))->DensityPerCell = 1.f;
		auto& Layer = Plants.Layers.AddDefaulted_GetRef();
		Layer.TypeId = TEXT("Tree");
		Layer.Density.SetNumZeroed(128 * 128);
		Layer.Density[32 * 128 + 32] = 255;
		Layer.Density[96 * 128 + 96] = 255;
		Placed->RefreshTerrain();
	}, .25f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, CheckTree, bCapture]()
	{
		if (!CheckTree(true)) { return; }
		if (bCapture)
		{
			const auto Host = GLevelEditorModeTools().GetToolkitHost();
			TestTrue(TEXT("截取包含植被节点的真实关卡组件树"), Host.IsValid() && WSFTerrainComponentTreeTest::Capture(
				WSFTerrainComponentTreeTest::FindWidget(Host->GetParentWidget(), TEXT("SActorDetails")), TEXT("Components")));
		}
	}, .5f));
	if (bCapture)
	{
		for (FName Tag : {FName(TEXT("WSFTerrainBlocks")), FName(TEXT("WSFVegetationBlocks"))})
		{
			const auto OpenButton = MakeShared<TWeakPtr<SComboButton>>();
			ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Tag, OpenButton]()
			{
				const auto Host = GLevelEditorModeTools().GetToolkitHost();
				if (!Host.IsValid()) { AddError(TEXT("找不到关卡编辑器")); return; }
				auto Button = StaticCastSharedPtr<SComboButton>(WSFTerrainComponentTreeTest::FindWidget(Host->GetParentWidget(), TEXT("SComboButton"), Tag));
				if (!TestTrue(Tag.ToString() + TEXT(" 可展开"), Button && Button->IsEnabled())) { return; }
				*OpenButton = Button;
				Button->SetIsOpen(true, false);
			}, .1f));
			ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Tag, OpenButton]()
			{
				auto Button = OpenButton->Pin();
				TestTrue(Tag.ToString() + TEXT(" 显示只读分块列表"), Button && Button->IsOpen());
				if (Button)
				{
					TestTrue(Tag.ToString() + TEXT(" 分块截图"), WSFTerrainComponentTreeTest::Capture(Button->GetMenuWindow(), Tag.ToString()));
					Button->SetIsOpen(false);
				}
			}, .2f));
		}
	}
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Placed]()
	{
		if (!Placed.IsValid()) { return; }
		Placed->SetEditorPreviewState(false, true);
		TestTrue(TEXT("临时撤下地形时清除两个节点及所有派生网格"), !Placed->GetTerrainSurfaceComponent()
			&& !Placed->FindComponentByClass<UWSFTerrainSurfaceComponent>() && !Placed->FindComponentByClass<UWSFVegetationRenderer>()
			&& !Placed->FindComponentByClass<UMeshComponent>());
		Placed->SetEditorPreviewState(false, false);
	}, .1f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([Placed, CheckTree, bWasDirty]()
	{
		CheckTree(true);
		if (Placed.IsValid())
		{
			auto* LevelWorld = Placed->GetWorld();
			GEditor->SelectNone(false, true, false);
			LevelWorld->EditorDestroyActor(Placed.Get(), false);
			LevelWorld->GetPackage()->SetDirtyFlag(bWasDirty);
		}
	}, .25f));
	return true;
}

#endif
