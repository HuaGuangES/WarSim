// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WarSim : ModuleRules
{
	public WarSim(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// 空白宿主只提供工程入口。开发测试使用公开仿真接口，运行时不引入演示模式和测试界面。
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		if (Target.bBuildEditor || Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateDependencyModuleNames.AddRange(new[]
			{
				"GameplayTags", "WSFCore", "WSFSpatial", "WSFEnvironment", "WSFUnit", "WSFBattle", "WSFCampaign"
			});
		}
	}
}
