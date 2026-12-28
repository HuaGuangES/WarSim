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
		// 入战快照直接写入环境时辰，战报回写只需结算类型。两者都不经战略公共头展开。
		PrivateDependencyModuleNames.AddRange(new string[] { "WSFBattle", "WSFEnvironment" });
	}
}
