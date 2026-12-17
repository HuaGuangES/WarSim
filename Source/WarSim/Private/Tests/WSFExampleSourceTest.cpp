// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/AnimSequence.h"
#include "EditorFramework/AssetImportData.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

/**
 * @file WSFExampleSourceTest.cpp
 * @brief 在保存美术源文件的工程中检查重新导入路径。生产副本和完整仓库都须解析到自身目录，
 *        避免引用其他工作站或上次重建留下的同名文件。独立安装的插件只使用已导入的动画。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFExampleSourceTest, "WarSim.M3.Examples.ReimportSources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFExampleSourceTest::RunTest(const FString& Parameters)
{
	const FString Folder = FPaths::ProjectDir() / TEXT("Tools/Art/Source/Figures");
	for (const FString Name : { TEXT("Hero"), TEXT("Idle"), TEXT("March"), TEXT("Charge") })
	{
		const FString Path = FString::Printf(TEXT("/WarSimFramework/Units/Animations/A_%s.A_%s"), *Name, *Name);
		const auto* Animation = LoadObject<UAnimSequence>(nullptr, *Path);
		if (!TestTrue(Name + TEXT(" 可读取动画的导入记录"), Animation && Animation->AssetImportData))
		{
			continue;
		}
		const FString Source = Animation->AssetImportData->GetFirstFilename();
		const FString Expected = Folder / (Name + TEXT(".fbx"));
		TestTrue(Name + TEXT(" 导入源可从本工程目录解析"),
			FPaths::FileExists(Source) && FPaths::IsSamePath(Source, Expected));
	}
	return true;
}

#endif
