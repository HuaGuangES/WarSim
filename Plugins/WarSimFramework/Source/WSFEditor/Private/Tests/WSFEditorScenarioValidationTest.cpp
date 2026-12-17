// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Validation/WSFAssetValidation.h"

/**
 * @file WSFEditorScenarioValidationTest.cpp
 * @brief 校验台单独选择剧本、数据表或表现资产时，都能指出实际缺失的字段。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorScenarioVisualTest, "WarSim.M2.Editor.ScenarioVisual",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorScenarioVisualTest::RunTest(const FString&)
{
	auto* Preset = NewObject<UWSFBattleScenarioAsset>();
	Preset->bAllowFallbackVisuals = true;
	Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
	Preset->FieldAsset->Field.Initialize(12, 12, 100, FVector2f(-600, -600));
	Preset->FieldAsset->Palette.Add(NewObject<UWSFTerrainProfile>(Preset));
	Preset->TroopTable = NewObject<UDataTable>(Preset);
	Preset->TroopTable->RowStruct = FWSFTroopTableRow::StaticStruct();
	Preset->TroopTable->AddRow(TEXT("Main"), FWSFTroopTableRow());
	auto* Troop = NewObject<UWSFTroopVisualAsset>(Preset);
	FWSFTroopTableRow Row;
	Row.VisualAsset = Troop;
	Preset->TroopTable->AddRow(TEXT("Reserve"), Row);
	Preset->TroopChoices = { TEXT("Main"), TEXT("Reserve") };
	auto* Hero = NewObject<UWSFHeroVisualAsset>(Preset);

	UObject* Assets[] = { Troop, Hero, Preset->TroopTable.Get() };
	const auto Report = WSFAssetValidation::Check(MakeArrayView(Assets));
	const auto HasIssue = [&](const UObject* Asset, const TCHAR* Field)
	{
		return Report.Issues.ContainsByPredicate([&](const FWSFAssetIssue& Issue)
		{
			return Issue.Source.ResolveObject() == Asset && Issue.Location == Field && Issue.bError;
		});
	};
	TestTrue(TEXT("兵种表现分别指出模型和材质"), HasIssue(Troop, TEXT("VATStaticMesh")) && HasIssue(Troop, TEXT("VATMaterial")));
	TestTrue(TEXT("表行可定位到缺失的表现"), HasIssue(Preset->TroopTable.Get(), TEXT("Reserve.VisualAsset")));
	TestTrue(TEXT("武将需网格，动画蓝图可选"), HasIssue(Hero, TEXT("HeroSkeletalMesh"))
		&& !HasIssue(Hero, TEXT("AnimBlueprintClass")));
	TestEqual(TEXT("共享表现只检查一次"), Report.NumErrors, 4);

	// 已有网格但缺少材质。仅选择剧本也应定位到候选表行和具体子资源。
	Troop->VATStaticMesh = NewObject<UStaticMesh>(Troop);
	UObject* Selection[] = { Preset };
	const auto Issues = WSFAssetValidation::Check(MakeArrayView(Selection));
	TestTrue(TEXT("剧本预检包含候选兵种与具体字段"), Issues.NumErrors == 1
		&& Issues.Issues[0].Message.Contains(TEXT("Reserve")) && Issues.Issues[0].Message.Contains(TEXT("VATMaterial")));
	return true;
}

#endif
