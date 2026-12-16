// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFCampaign : ModuleRules
{
	public WSFCampaign(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// 战略快照持有空间与武将数据。战斗桥接只在实现文件中展开入战及结算契约。
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"WSFCore",
			"WSFSpatial",
			"WSFUnit"
		});
		PrivateDependencyModuleNames.AddRange(new string[] { "WSFBattle", "WSFEnvironment" });
	}
}
