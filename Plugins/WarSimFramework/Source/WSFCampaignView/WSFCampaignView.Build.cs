// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFCampaignView : ModuleRules
{
	public WSFCampaignView(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// 当前入口只声明日志与模块类型。实际接入战略表现时，再按实现引入私有依赖。
		PublicDependencyModuleNames.Add("Core");
	}
}
