// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFCampaign : ModuleRules
{
	public WSFCampaign(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// 公开句柄只依赖反射、Core 句柄契约和 Spatial 图节点。
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"WSFCore",
			"WSFSpatial"
		});
	}
}
