// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetDefinitionRegistry.h"
#include "Assets/WSFAssetDefinitions.h"
#include "Behavior/WSFTactic.h"
#include "Battle/WSFScenarioAssets.h"
#include "Scenario/WSFFormationAuthoring.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorFormationTest, "WarSim.M2.Editor.Formation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorFormationTest::RunTest(const FString&)
{
	using namespace WSFFormationAuthoring;
	// 编辑器注册与内容浏览器创建共用正式资产，不需要测试地图或者预先导入范例。
	auto* Registry = UAssetDefinitionRegistry::Get();
	TestNotNull(TEXT("阵型创建入口"), Cast<UAssetDefinition_WSFFormation>(
		Registry->GetAssetDefinitionForClass(UWSFFormationProfile::StaticClass())));
	TestNotNull(TEXT("行为创建入口"), Cast<UAssetDefinition_WSFBehavior>(
		Registry->GetAssetDefinitionForClass(UWSFBehaviorProfile::StaticClass())));
	TestNotNull(TEXT("策略创建入口"), Cast<UAssetDefinition_WSFTactic>(
		Registry->GetAssetDefinitionForClass(UWSFTactic::StaticClass())));
	TestNotNull(TEXT("编组创建入口"), Cast<UAssetDefinition_WSFGroup>(
		Registry->GetAssetDefinitionForClass(UWSFGroupDefinition::StaticClass())));

	auto* Formation = CastChecked<UWSFFormationProfile>(NewObject<UWSFFormationFactory>()->FactoryCreateNew(
		UWSFFormationProfile::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn));
	auto* Behavior = CastChecked<UWSFBehaviorProfile>(NewObject<UWSFBehaviorFactory>()->FactoryCreateNew(
		UWSFBehaviorProfile::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn));
	auto* Group = CastChecked<UWSFGroupDefinition>(NewObject<UWSFGroupFactory>()->FactoryCreateNew(
		UWSFGroupDefinition::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn));
	auto& Member = Group->Squads.AddDefaulted_GetRef();
	Member.SquadNumber = 3;
	Member.Formation = Formation;
	Group->LeaderSquadNumber = 3;
	FPreview View;
	View.Leader = 2;
	TArray<FVector2f> Before, After;
	if (!TestTrue(TEXT("预览保留领袖槽位，生成自定义阵型后位置不变"), View.Build(*Formation, Before)
		&& Before.Num() == 6 && Before[2].IsNearlyZero() && View.Apply(*Formation, EEdit::Bake, FVector2D::ZeroVector, 1)
		&& Formation->CustomSlots.Num() == 5 && View.Build(*Formation, After) && Before == After))
	{
		return false;
	}
	const auto Angles = Formation->CustomFacingDegrees;
	TestTrue(TEXT("环阵烘焙保留五个径向偏角，跳过中间的领袖"), Angles.Num() == 5
		&& FMath::IsNearlyZero(Angles[0]) && FMath::IsNearlyEqual(Angles[2], 144.0f, 0.01f));
	View.Count = 4;
	TestTrue(TEXT("预览减员不改写配置"), View.Build(*Formation, After) && After.Num() == 4 && Formation->CustomSlots.Num() == 5);
	const FVector2D NewSlot(380, 200);
	const FVector2D Shift(120, -140);
	TestTrue(TEXT("布点时为领袖留空并拒绝重复中心"), !View.Apply(*Formation, EEdit::Add, FVector2D::ZeroVector, 1)
		&& View.Apply(*Formation, EEdit::Add, NewSlot, 1) && !View.Apply(*Formation, EEdit::Add, NewSlot, 1));
	TestTrue(TEXT("移动领袖时所有相对位置反向平移"), View.Apply(*Formation, EEdit::MoveLeader, Shift, 1)
		&& Formation->CustomSlots.Last() == NewSlot - Shift && View.Count == 7);
	TestTrue(TEXT("按当前拾取半径删除最近槽位"), !View.Apply(*Formation, EEdit::Remove, NewSlot, 1)
		&& View.Apply(*Formation, EEdit::Remove, NewSlot - Shift + FVector2D(1, 0), 2)
		&& Formation->CustomSlots.Num() == 5);
	TestTrue(TEXT("增删普通槽位与平移参考点均保留原槽朝向"), Angles == Formation->CustomFacingDegrees);

	auto* Strategy = CastChecked<UWSFTactic>(NewObject<UWSFTacticFactory>()->FactoryCreateNew(
		UWSFTactic::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn));
	UObject* Plans[] = { Strategy };
	const auto Created = WSFAssetValidation::Check(MakeArrayView(Plans));
	TestTrue(TEXT("新策略独立通过资产校验"), Created.NumChecked == 1 && Created.NumErrors == 0);
	// 延时较短的后续出口仍有机会执行。完全遮蔽时同时报告出口和不可达阶段。
	Strategy->Stages.SetNum(3);
	for (int32 I = 1; I < 3; ++I)
	{
		Strategy->Stages[I] = Strategy->Stages[0];
		Strategy->Stages[I].Name = I == 1 ? TEXT("左") : TEXT("右");
	}
	auto& Edges = Strategy->Stages[0].Transitions;
	Edges.AddDefaulted_GetRef().Next = TEXT("左");
	Edges.AddDefaulted_GetRef().Next = TEXT("右");
	Edges[0].MinimumFrames = 6;
	Edges[1].MinimumFrames = 9;
	const auto Warnings = WSFAssetValidation::Check(MakeArrayView(Plans));
	TestTrue(TEXT("遮蔽与不可达分别警告"), Warnings.NumErrors == 0 && Warnings.Issues.Num() == 2);
	Edges[1].MinimumFrames = 3;
	TestTrue(TEXT("较早开放的出口有效"), WSFAssetValidation::Check(MakeArrayView(Plans)).Issues.IsEmpty());
	Edges.Reset();
	Strategy->Stages.SetNum(1);
	Strategy->Stages[0].Transitions.AddDefaulted_GetRef().Next = TEXT("不存在");
	TestEqual(TEXT("未绑定兵种前也能发现悬空出口"), WSFAssetValidation::Check(MakeArrayView(Plans)).NumErrors, 1);
	UObject* Assets[] = { Formation, Behavior, Group };
	const auto Report = WSFAssetValidation::Check(MakeArrayView(Assets));
	TestTrue(TEXT("编组、阵型和行为均进入原生校验"), Report.NumChecked == 3 && Report.NumErrors == 0);
	// 同一份突击行为可复用于多行。校验应逐行比较实际能力，不能复用上一行的相容性结果。
	auto* Table = NewObject<UDataTable>();
	Table->RowStruct = FWSFTroopTableRow::StaticStruct();
	Behavior->SetupAssault();
	FWSFTroopTableRow Row;
	Row.BehaviorProfile = Behavior;
	Row.bIsMountedCavalry = true;
	Table->AddRow(TEXT("Mounted"), Row);
	Row.bOverrideCapabilities = true;
	Row.Capabilities.AddTag(WSFTags::Capability::Melee);
	Table->AddRow(TEXT("Restricted"), Row);
	Table->AddRow(TEXT("Legacy"), FWSFTroopTableRow());
	UObject* Selection[] = { Table };
	const auto Issues = WSFAssetValidation::Check(MakeArrayView(Selection));
	TestTrue(TEXT("仅缺少冲锋授权的兵种报告准确字段"), Issues.NumErrors == 1 && Issues.Issues.Num() == 1
		&& Issues.Issues[0].Location == TEXT("Restricted.BehaviorProfile"));
	Formation->CustomSlots.Reset();
	TestEqual(TEXT("空槽位同时报告阵型和引用编组错误"), WSFAssetValidation::Check(MakeArrayView(Assets)).NumErrors, 2);
	return true;
}

#endif
