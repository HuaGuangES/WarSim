// Copyright WarSim Team. All Rights Reserved.

#include "WSFEditorModule.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "LevelEditorViewport.h"
#include "Modules/ModuleManager.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ToolMenus.h"
#include "Scenario/WSFFieldAuthoring.h"
#include "Scenario/WSFFormationAuthoring.h"
#include "Terrain/WSFTerrainActorFactory.h"
#include "Terrain/WSFTerrainComponentDetails.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFTerrainView.h"
#include "UI/SWSFValidationPanel.h"
#include "Widgets/Docking/SDockTab.h"

/**
 * @file WSFEditorModule.cpp
 * @brief 统一管理校验台入口，卸载时解除菜单委托并关闭仍在使用本模块的页签。
 */

DEFINE_LOG_CATEGORY(LogWSFEditor);

namespace WSFEditor
{
	static const FName ValidationTab(TEXT("WSF.AssetValidation"));

	/** 关卡与地形模式共用当前可见视口。直接读取投影参数，避免每帧再创建一份场景视图。 */
	static bool ReadLevelView(const UWorld& World, FVector& Eye, FWSFTerrainView& View)
	{
		if (!GEditor) { return false; }
		const auto& Clients = GEditor->GetLevelViewportClients();
		auto Visible = [&World](FLevelEditorViewportClient* Client)
		{
			return Client && Client->Viewport && Client->GetWorld() == &World && Client->IsVisible();
		};
		auto* Client = GCurrentLevelEditingViewportClient;
		if (!Clients.Contains(Client) || !Visible(Client))
		{
			const auto* Other = Clients.FindByPredicate(Visible);
			if (!Other) { return false; }
			Client = *Other;
		}
		FIntPoint Origin, Size;
		Client->GetViewportDimensions(Origin, Size);
		if (Size.X <= 0 || Size.Y <= 0) { return false; }
		Eye = Client->GetViewLocation();
		const FVector Forward = Client->GetForwardVector();
		if (Client->IsOrtho())
		{
			View = FWSFTerrainView::Orthographic(Forward, Client->GetOrthoUnitsPerPixel(Client->Viewport), Size);
			return true;
		}
		// 编辑器存储水平视角。固定纵向视角时，按参考宽高比换回等效水平像素宽度。
		const auto Axis = GetDefault<ULevelEditorViewportSettings>()->AspectRatioAxisConstraint;
		const bool bMaintainY = Axis == AspectRatio_MaintainYFOV || (Axis == AspectRatio_MajorAxisFOV && Size.X <= Size.Y);
		int32 Width = Size.X;
		if (Client->AspectRatio > 0.f && FMath::IsFinite(Client->AspectRatio))
		{
			const int32 Reference = FMath::RoundToInt(Size.Y * Client->AspectRatio);
			if (Client->IsAspectRatioConstrained())
			{
				Size.X = Width = FMath::Min(Width, Reference);
				Size.Y = FMath::RoundToInt(Width / Client->AspectRatio);
			}
			else if (bMaintainY) { Width = Reference; }
		}
		View = FWSFTerrainView::Perspective(Forward, Width, Client->ViewFOV, Size);
		return true;
	}

	static TSharedRef<SDockTab> SpawnValidationTab(const FSpawnTabArgs&)
	{
		return SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			[
				SNew(SWSFValidationPanel)
			];
	}
}

void FWSFEditorModule::StartupModule()
{
	if (IsRunningCommandlet() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	WSFFieldAuthoring::Register();
	WSFTerrainEditor::RegisterTerrainActorFactory();
	WSFTerrainEditor::RegisterComponentDetails();
	FWSFTerrainView::EditorViewProvider().BindStatic(&WSFEditor::ReadLevelView);
	WSFFormationAuthoring::Register();
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(WSFEditor::ValidationTab,
		FOnSpawnTab::CreateStatic(&WSFEditor::SpawnValidationTab))
		.SetDisplayName(NSLOCTEXT("WSFEditor", "Validation", "WSF 配表校验台"))
		.SetMenuType(ETabSpawnerMenuType::Hidden);
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FWSFEditorModule::RegisterMenus));
}

void FWSFEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped Owner(this);
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
	Menu->FindOrAddSection(TEXT("WSF")).AddMenuEntry(WSFEditor::ValidationTab,
		NSLOCTEXT("WSFEditor", "Validation", "WSF 配表校验台"),
		NSLOCTEXT("WSFEditor", "ValidationTip", "检查内容浏览器中选中的战场配置与关联资产"),
		FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([]
		{
			FGlobalTabmanager::Get()->TryInvokeTab(WSFEditor::ValidationTab);
		})));
}

void FWSFEditorModule::ShutdownModule()
{
	FWSFTerrainView::EditorViewProvider().Unbind();
	WSFTerrainEditor::StopTerrainMCP();
	if (IsRunningCommandlet() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	WSFFormationAuthoring::Unregister();
	WSFTerrainEditor::UnregisterComponentDetails();
	WSFTerrainEditor::UnregisterTerrainActorFactory();
	WSFFieldAuthoring::Unregister();
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	const TSharedRef<FGlobalTabmanager> Manager = FGlobalTabmanager::Get();
	if (const TSharedPtr<SDockTab> Tab = Manager->FindExistingLiveTab(WSFEditor::ValidationTab))
	{
		Tab->RequestCloseTab();
	}
	Manager->UnregisterNomadTabSpawner(WSFEditor::ValidationTab);
}

IMPLEMENT_MODULE(FWSFEditorModule, WSFEditor)
