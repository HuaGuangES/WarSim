// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFPresentation : ModuleRules
{
	public WSFPresentation(ReadOnlyTargetRules Target) : base(Target)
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
			"Niagara",
			"GeometryCore",
			"GeometryFramework",
			"GameplayTags",
			"WSFCore",
			"WSFSpatial",
			"WSFHero",
			"WSFBattle",
			"WSFCampaign",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",
			"SlateCore",
		});
	}
}
