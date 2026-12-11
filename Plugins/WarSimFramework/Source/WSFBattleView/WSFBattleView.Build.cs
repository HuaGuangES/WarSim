// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFBattleView : ModuleRules
{
	public WSFBattleView(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"GeometryCore",
			"GeometryFramework",
			"Niagara",
			"GameplayTags",
			"WSFCore",
			"WSFSpatial",
			"WSFEnvironment",
			"WSFUnit",
			"WSFBattle",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",
			"SlateCore",
		});
	}
}
