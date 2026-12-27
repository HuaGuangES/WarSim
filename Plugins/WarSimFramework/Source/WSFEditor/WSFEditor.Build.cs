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
			"GameplayTags",
			"AssetRegistry",
			"Json",
			"JsonUtilities",
			"MeshDescription",
			"StaticMeshDescription",
			"MaterialEditor",
			"AnimGraph",
			"AnimGraphRuntime",
			"BlueprintGraph",
			"KismetCompiler",
			"AssetDefinition",
			"EngineAssetDefinitions",
			"DataValidation",
			"ContentBrowser",
			"UnrealEd",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"InputCore",
			"ToolMenus",
			"WSFCore",
			"WSFSpatial",
			"WSFEnvironment",
			"WSFUnit",
			"WSFBattle",
			"WSFScenario"
		});
	}
}
