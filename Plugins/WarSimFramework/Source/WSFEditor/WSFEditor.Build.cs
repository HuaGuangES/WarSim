// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFEditor : ModuleRules
{
	public WSFEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayTags",
			"WSFCore",
			"WSFSpatial",
			"WSFHero",
			"WSFBattle",
			"WSFCampaign",
			"WSFPresentation",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",
			"SlateCore",
			"UnrealEd",
			"ToolMenus",
			"PropertyEditor",
			"InputCore",
		});
	}
}
