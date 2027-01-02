// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFEditor : ModuleRules
{
	public WSFEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// 模块公开入口只暴露模块生命周期，资产定义、校验与 Slate 均为编辑器私有实现。
		PublicDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			// 传统视口组合键回归会构造 FDummyViewport，其虚表继承 FRenderResource。
			"RenderCore",
			"GameplayTags",
			"AssetRegistry",
			"AssetTools",
			"EditorFramework",
			"InteractiveToolsFramework",
			"AssetDefinition",
			"EngineAssetDefinitions",
			"DataValidation",
			"ContentBrowser",
			"UnrealEd",
			"LevelEditor",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"InputCore",
			"ToolMenus",
			"ToolWidgets",
			"DesktopPlatform",
			"Json",
			"ImageWrapper",
			"ImageCore",
			"WSFCore",
			"WSFSpatial",
			"WSFEnvironment",
			"WSFUnit",
			"WSFBattle",
			"WSFBattleView",
			"WSFScenario"
		});
	}
}
