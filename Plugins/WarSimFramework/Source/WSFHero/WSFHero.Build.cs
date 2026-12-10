// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFHero : ModuleRules
{
	public WSFHero(ReadOnlyTargetRules Target) : base(Target)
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
