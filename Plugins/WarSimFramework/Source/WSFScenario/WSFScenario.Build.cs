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

		// 装配测试读取顶点色，大图专项采集 GPU 帧计时。正式入口只调用战场表现接口。
		if (Target.WithAutomationTests)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "GeometryCore", "GeometryFramework", "RHI" });
		}
	}
}
