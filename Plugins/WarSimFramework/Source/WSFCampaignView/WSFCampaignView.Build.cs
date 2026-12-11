// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFCampaignView : ModuleRules
{
	public WSFCampaignView(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"UMG",
			"CommonUI",
			"GameplayTags",
			"WSFCore",
			"WSFSpatial",
			"WSFEnvironment",
			"WSFUnit",
			"WSFCampaign",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",
			"SlateCore",
		});
	}
}
