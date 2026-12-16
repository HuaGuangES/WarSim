// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFCampaignView : ModuleRules
{
	public WSFCampaignView(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// 战略表现从 Campaign 读取状态，通过命令提交改动，不直接依赖战场表现或沙盒。
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"WSFCore",
			"WSFSpatial",
			"WSFUnit",
			"WSFCampaign"
		});
		PrivateDependencyModuleNames.Add("InputCore");
	}
}
