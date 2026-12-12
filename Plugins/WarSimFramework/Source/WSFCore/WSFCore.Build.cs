// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

/**
 * WSFCore 模块构建规则：
 * 作为 WarSimFramework 十模块依赖树的最底层根节点，仅依赖 UE 核心模块（Core / CoreUObject / GameplayTags），
 * 严禁引入 Engine、Slate、渲染或任何上层具体玩法模块依赖，确保可在纯命令行无头服务器或独立仿真器中极速编译运行。
 */
public class WSFCore : ModuleRules
{
	public WSFCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"GameplayTags",
		});
	}
}
