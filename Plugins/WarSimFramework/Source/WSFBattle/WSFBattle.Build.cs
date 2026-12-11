// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFBattle : ModuleRules
{
	public WSFBattle(ReadOnlyTargetRules Target) : base(Target)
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
			"WSFEnvironment",
			"WSFUnit",
		});
	}
}
