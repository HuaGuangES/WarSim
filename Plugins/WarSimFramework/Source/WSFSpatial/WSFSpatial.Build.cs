// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFSpatial : ModuleRules
{
	public WSFSpatial(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"GameplayTags",
			"WSFCore",
		});
	}
}
