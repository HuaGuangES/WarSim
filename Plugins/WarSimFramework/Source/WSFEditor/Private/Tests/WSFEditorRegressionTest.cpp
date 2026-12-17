// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "AssetDefinitionRegistry.h"
#include "Assets/WSFAssetDefinitions.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "Engine/DataTable.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/DataValidation.h"
#include "ToolMenus.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFUnitTags.h"
#include <limits>
#include "UI/SWSFValidationPanel.h"
#include "WSFBattleContracts.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file WSFEditorRegressionTest.cpp
 * @brief 使用瞬态资产验证编辑器注册、只读诊断和跨资产规则，不依赖宿主工程内容。
 */

namespace WSFEditorTests
{
	static FWSFAssetReport Check(std::initializer_list<UObject*> Assets)
	{
		return WSFAssetValidation::Check(MakeArrayView(Assets.begin(), static_cast<int32>(Assets.size())));
	}

	static bool HasLocation(const FWSFAssetReport& Report, const FString& Location)
	{
		return Report.Issues.ContainsByPredicate([&](const FWSFAssetIssue& Issue)
		{
			return Issue.Location == Location;
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorAssetRegistrationTest, "WarSim.M2.Editor.AssetRegistration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorAssetRegistrationTest::RunTest(const FString& Parameters)
{
	auto* Registry = UAssetDefinitionRegistry::Get();
	TestNotNull(TEXT("技能有独立资产定义"), Cast<UAssetDefinition_WSFSkill>(
		Registry->GetAssetDefinitionForClass(UWSFSkillDataAsset::StaticClass())));
	TestNotNull(TEXT("规则有独立资产定义"), Cast<UAssetDefinition_WSFBattleRule>(
		Registry->GetAssetDefinitionForClass(UWSFBattleRuleConfig::StaticClass())));

	auto Create = [](UFactory* Factory, UClass* Type)
	{
		return Factory->FactoryCreateNew(Type, GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn);
	};
	UObject* Skill = Create(NewObject<UWSFSkillFactory>(), UWSFSkillDataAsset::StaticClass());
	UObject* Rules = Create(NewObject<UWSFBattleRuleFactory>(), UWSFBattleRuleConfig::StaticClass());
	TestTrue(TEXT("技能可撤销"), Cast<UWSFSkillDataAsset>(Skill) && Skill->HasAnyFlags(RF_Transactional));
	TestTrue(TEXT("规则可撤销"), Cast<UWSFBattleRuleConfig>(Rules) && Rules->HasAnyFlags(RF_Transactional));
	TestEqual(TEXT("新建资产默认配置兼容"), WSFEditorTests::Check({ Skill, Rules }).Issues.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorNativeValidationTest, "WarSim.M2.Editor.NativeValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorNativeValidationTest::RunTest(const FString& Parameters)
{
	UWSFAssetValidator* Validator = nullptr;
	GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>()->ForEachEnabledValidator([&](UEditorValidatorBase* Entry)
	{
		if (auto* Found = Cast<UWSFAssetValidator>(Entry))
		{
			Validator = Found;
		}
		return true;
	}, false);
	if (!TestNotNull(TEXT("原生校验子系统发现 WSF 校验器"), Validator))
	{
		return false;
	}
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = -1.0f;
	FDataValidationContext Warning;
	TestTrue(TEXT("越界只警告"), Validator->ValidateLoadedAsset(FAssetData(Skill), Skill, Warning) == EDataValidationResult::Valid);
	TestEqual(TEXT("原生上下文接收警告"), Warning.GetNumWarnings(), 1u);
	Skill->AnimTrack[0].PlayRate = 0.0f;
	FDataValidationContext Error;
	TestTrue(TEXT("非法倍率阻止通过"), Validator->ValidateLoadedAsset(FAssetData(Skill), Skill, Error) == EDataValidationResult::Invalid);
	TestEqual(TEXT("原生上下文接收错误"), Error.GetNumErrors(), 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorTrackWindowTest, "WarSim.M2.Editor.TrackWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorTrackWindowTest::RunTest(const FString& Parameters)
{
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = Skill->TotalDuration;
	Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = 0.0f;
	TestEqual(TEXT("首尾帧均有效"), WSFEditorTests::Check({ Skill }).Issues.Num(), 0);
	Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = -0.1f;
	Skill->FeelTrack.AddDefaulted_GetRef().TimeSeconds = Skill->TotalDuration + 1.0f;
	Skill->EnvironmentTrack.AddDefaulted_GetRef().TimeSeconds = -0.1f;
	Skill->HitboxTrack.AddDefaulted_GetRef().TimeSeconds = -0.1f;
	const auto Report = WSFEditorTests::Check({ Skill, Skill });
	TestEqual(TEXT("重复选择只检查一次"), Report.NumChecked, 1);
	TestEqual(TEXT("四轨各一个越界键"), Report.Issues.Num(), 4);
	TestEqual(TEXT("跳过键不阻止保存"), Report.NumErrors, 0);
	TestTrue(TEXT("保留原始索引"), WSFEditorTests::HasLocation(Report, TEXT("AnimTrack[2].TimeSeconds")));
	TestEqual(TEXT("不重排时间轴"), Skill->AnimTrack[0].TimeSeconds, Skill->TotalDuration);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorTrackFieldsTest, "WarSim.M2.Editor.TrackFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorTrackFieldsTest::RunTest(const FString& Parameters)
{
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->MaxUsesPerBattle = -1;
	Skill->EnvironmentTrack.AddDefaulted_GetRef().DurationTicks = -1;
	Skill->FeelTrack.AddDefaulted_GetRef().EnvironmentDimmingWeight = 1.1f;
	const auto Report = WSFEditorTests::Check({ Skill });
	TestEqual(TEXT("三个字段分别报告"), Report.NumErrors, 3);
	TestTrue(TEXT("使用次数下限"), WSFEditorTests::HasLocation(Report, TEXT("MaxUsesPerBattle")));
	TestTrue(TEXT("持续帧数下限"), WSFEditorTests::HasLocation(Report, TEXT("EnvironmentTrack[0].DurationTicks")));
	TestTrue(TEXT("压暗权重上限"), WSFEditorTests::HasLocation(Report, TEXT("FeelTrack[0].EnvironmentDimmingWeight")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorRuleBoundsTest, "WarSim.M2.Editor.RuleBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorRuleBoundsTest::RunTest(const FString& Parameters)
{
	auto* Rules = NewObject<UWSFBattleRuleConfig>();
	Rules->AimingBulletTimeScale = 2.0f;
	const auto Report = WSFEditorTests::Check({ Rules });
	TestTrue(TEXT("上限错误定位到字段"), WSFEditorTests::HasLocation(Report, TEXT("AimingBulletTimeScale")));
	TestEqual(TEXT("不改写原始倍率"), Rules->AimingBulletTimeScale, 2.0f);
	Rules->AimingBulletTimeScale = 0.01f;
	TestEqual(TEXT("下限合法"), WSFEditorTests::Check({ Rules }).NumErrors, 0);
	Rules->AimingBulletTimeScale = std::numeric_limits<float>::quiet_NaN();
	TestEqual(TEXT("拒绝非有限值"), WSFEditorTests::Check({ Rules }).NumErrors, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorTableReadOnlyTest, "WarSim.M2.Editor.TableReadOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorTableReadOnlyTest::RunTest(const FString& Parameters)
{
	auto* Troops = NewObject<UDataTable>();
	Troops->RowStruct = FWSFTroopTableRow::StaticStruct();
	FWSFTroopTableRow Troop;
	Troop.DefaultSquadSize = 0;
	Troops->AddRow(TEXT("Troop"), Troop);

	auto* Heroes = NewObject<UDataTable>();
	Heroes->RowStruct = FWSFHeroTableRow::StaticStruct();
	FWSFHeroTableRow Hero;
	Hero.MaxMana = -1.0f;
	Heroes->AddRow(TEXT("Hero"), Hero);

	const auto Report = WSFEditorTests::Check({ nullptr, NewObject<UDataTable>(), Troops, Heroes });
	TestEqual(TEXT("仅识别两种业务表"), Report.NumChecked, 2);
	TestTrue(TEXT("两种导表边界均生效"), Report.NumErrors >= 2);
	TestEqual(TEXT("兵种原始值保留"), Troops->FindRow<FWSFTroopTableRow>(TEXT("Troop"), TEXT(""))->DefaultSquadSize, 0);
	TestEqual(TEXT("武将原始值保留"), Heroes->FindRow<FWSFHeroTableRow>(TEXT("Hero"), TEXT(""))->MaxMana, -1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorSharedReferencesTest, "WarSim.M2.Editor.SharedReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorSharedReferencesTest::RunTest(const FString& Parameters)
{
	auto* Heroes = NewObject<UDataTable>();
	Heroes->RowStruct = FWSFHeroTableRow::StaticStruct();
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->AnimTrack.AddDefaulted_GetRef().PlayRate = 0.0f;
	FWSFHeroTableRow Row;
	Row.InitialSkills.AddDefaulted();
	Row.InitialSkills.Emplace(Skill);
	Heroes->AddRow(TEXT("B"), Row);
	Heroes->AddRow(TEXT("A"), Row);
	const auto Report = WSFEditorTests::Check({ Heroes, Skill });
	TestEqual(TEXT("共享技能一次错误与两处引用，空槽不报错"), Report.NumErrors, 3);
	TestTrue(TEXT("第一处关联"), WSFEditorTests::HasLocation(Report, TEXT("A.InitialSkills[1]")));
	TestTrue(TEXT("第二处关联"), WSFEditorTests::HasLocation(Report, TEXT("B.InitialSkills[1]")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorBrokenReferencesTest, "WarSim.M2.Editor.BrokenReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorBrokenReferencesTest::RunTest(const FString& Parameters)
{
	auto* Table = NewObject<UDataTable>();
	Table->RowStruct = FWSFHeroTableRow::StaticStruct();
	FWSFHeroTableRow Row;
	Row.InitialSkills.Emplace(FSoftObjectPath(TEXT("/WSFMissing/Skill.Skill")));
	auto* Visual = NewObject<UWSFHeroVisualAsset>();
	Visual->HeroSkeletalMesh = FSoftObjectPath(TEXT("/WSFMissing/Mesh.Mesh"));
	Row.VisualAsset = Visual;
	Table->AddRow(TEXT("Row"), Row);
	const auto Report = WSFEditorTests::Check({ Table });
	TestTrue(TEXT("缺失技能定位到槽位"), WSFEditorTests::HasLocation(Report, TEXT("Row.InitialSkills[0]")));
	TestTrue(TEXT("缺失网格定位到表现资产"), WSFEditorTests::HasLocation(Report, TEXT("HeroSkeletalMesh")));
	TestTrue(TEXT("表现错误回溯到武将行"), WSFEditorTests::HasLocation(Report, TEXT("Row.VisualAsset")));
	auto* Troops = NewObject<UDataTable>();
	Troops->RowStruct = FWSFTroopTableRow::StaticStruct();
	Troops->AddRow(TEXT("Prototype"), FWSFTroopTableRow());
	TestEqual(TEXT("表行可未指定表现，回退由剧本决定"), WSFEditorTests::Check({ Troops }).NumErrors, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorPhaseCompatibilityTest, "WarSim.M2.Editor.PhaseCompatibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorPhaseCompatibilityTest::RunTest(const FString& Parameters)
{
	auto* Table = NewObject<UDataTable>();
	Table->RowStruct = FWSFHeroTableRow::StaticStruct();
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->AllowedPhaseTags.AddTag(WSFTags::Phase::CombatActive);
	FWSFHeroTableRow Row;
	Row.InitialSkills.Emplace(Skill);
	Table->AddRow(TEXT("Hero"), Row);
	auto* Rules = NewObject<UWSFBattleRuleConfig>();
	Rules->CombatAllowedSkillCategories.AddTag(WSFTags::Skill::Category::HeroActive);
	TestEqual(TEXT("未选择规则时不推断类别限制"), WSFEditorTests::Check({ Table }).Issues.Num(), 0);
	const auto Report = WSFEditorTests::Check({ Rules, Table });
	TestEqual(TEXT("白名单拒绝空类别"), Report.Issues.Num(), 1);
	TestEqual(TEXT("与特定规则不兼容只警告"), Report.NumErrors, 0);
	Skill->SkillCategoryTag = WSFTags::Skill::Category::HeroActive;
	TestEqual(TEXT("匹配类别后可用"), WSFEditorTests::Check({ Table, Rules }).Issues.Num(), 0);
	Skill->AllowedPhaseTags.Reset();
	Skill->AllowedPhaseTags.AddTag(WSFTags::Phase::Pursuit);
	TestEqual(TEXT("追击阶段无法主动施放"), WSFEditorTests::Check({ Skill }).NumErrors, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorPanelTest, "WarSim.M2.Editor.Panel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorPanelTest::RunTest(const FString& Parameters)
{
	// 直接构建面板只能验证列表刷新，还需检查用户实际进入工具的菜单与页签入口。
	if (!IsRunningCommandlet())
	{
		const FName TabId(TEXT("WSF.AssetValidation"));
		TestTrue(TEXT("配表校验页签已注册"), FGlobalTabmanager::Get()->HasTabSpawner(TabId));
		UToolMenu* Menu = UToolMenus::Get()->FindMenu(TEXT("LevelEditor.MainMenu.Tools"));
		const FToolMenuSection* Section = Menu ? Menu->FindSection(TEXT("WSF")) : nullptr;
		TestTrue(TEXT("工具菜单包含校验入口"), Section && Section->FindEntry(TabId));
	}

	const auto Panel = SNew(SWSFValidationPanel);
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->AnimTrack.AddDefaulted_GetRef().PlayRate = 0.0f;
	Panel->ShowReport(WSFEditorTests::Check({ Skill }));
	TestEqual(TEXT("显示问题行"), Panel->Items.Num(), 1);
	TestTrue(TEXT("保留来源路径"), Panel->Items.Num() == 1 && Panel->Items[0]->Source.ResolveObject() == Skill);
	Panel->ShowReport(WSFEditorTests::Check({}));
	TestTrue(TEXT("空选择清除旧诊断"), Panel->Items.IsEmpty());
	TestTrue(TEXT("空选择有明确提示"), Panel->Summary->GetText().ToString().Contains(TEXT("未选中")));
	return true;
}

#endif
