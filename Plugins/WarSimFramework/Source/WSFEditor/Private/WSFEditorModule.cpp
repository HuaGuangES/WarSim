// Copyright WarSim Team. All Rights Reserved.

#include "WSFEditorModule.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "ToolMenus.h"
#include "Scenario/WSFFieldAuthoring.h"
#include "Scenario/WSFFormationAuthoring.h"
#include "Terrain/WSFTerrainActorFactory.h"
#include "Terrain/WSFTerrainService.h"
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
	WSFTerrainEditor::RegisterTerrainMCP();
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
	WSFTerrainEditor::UnregisterTerrainMCP();
	if (IsRunningCommandlet() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	WSFFormationAuthoring::Unregister();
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
