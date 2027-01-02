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
			// 调试器接收军团句柄与战局引用，HUD 复用战场控制器的重开委托。
			"WSFUnit",
			"WSFBattle",
			"WSFBattleView",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"InputCore",
			"GameplayTags",
			"Slate",
			"SlateCore",
			"WSFCore",
			"WSFSpatial",
			"WSFEnvironment",
			"WSFScenario",
			"WSFCampaign",
		});
	}
}
