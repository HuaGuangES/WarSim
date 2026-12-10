// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFCore : ModuleRules
{
	public WSFCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"GameplayTags",
		});
	}
}
