// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFUnit : ModuleRules
{
	public WSFUnit(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayTags",
			"WSFCore",
		});
	}
}
