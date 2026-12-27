// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFScenario : ModuleRules
{
	public WSFScenario(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// 场景层只组合正式能力。表现后端是实现细节，调用方无需依赖沙盒或编辑器。
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "GameplayTags",
			"WSFCore", "WSFSpatial", "WSFUnit", "WSFEnvironment", "WSFBattle"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"WSFBattleView", "WSFCampaign", "WSFCampaignView", "InputCore"
		});
	}
}
