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
			"WSFSpatial",
			"WSFUnit",
			"WSFCampaign"
		});
		// 按键绑定和战略时钟读数仅用于视图实现。战报引用原样转交战略层，无需展开战斗类型。
		PrivateDependencyModuleNames.AddRange(new string[] { "InputCore", "WSFCore" });
	}
}
