// Copyright WarSim Team. All Rights Reserved.

using UnrealBuildTool;

public class WSFBattleView : ModuleRules
{
	public WSFBattleView(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"GeometryCore",
			"GeometryFramework",
			"GameplayTags",
			"WSFCore",
			"WSFSpatial",
			"WSFEnvironment",
			"WSFUnit",
			"WSFBattle",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// 无宿主模型时，用一次性构造的低多边形模型复用相同的实例化路径。
			"MeshDescription",
			"StaticMeshDescription",
			"Projects",
			"RHI",
			"RenderCore",
			"Renderer",
			"Slate",
			"SlateCore",
		});
	}
}
