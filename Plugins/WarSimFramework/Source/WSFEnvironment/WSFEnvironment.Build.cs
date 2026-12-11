// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFEnvironment : ModuleRules
{
	public WSFEnvironment(ReadOnlyTargetRules Target) : base(Target)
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
		});
	}
}
