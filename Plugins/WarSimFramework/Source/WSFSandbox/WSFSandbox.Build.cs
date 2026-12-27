// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFSandbox : ModuleRules
{
	public WSFSandbox(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"GameplayTags",
			"WSFCore",
			"WSFSpatial",
			"WSFEnvironment",
			"WSFUnit",
			"WSFBattle",
			"WSFBattleView",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",
			"SlateCore",
			"WSFScenario",
		});
	}
}
