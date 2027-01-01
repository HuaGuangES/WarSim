// Copyright WarSim Team. All Rights Reserved.

#include "Assets/WSFAssetDefinitions.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Behavior/WSFTactic.h"
#include "Battle/WSFScenarioAssets.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"
#include "WSFBattleContracts.h"
#include "Timeline/WSFSkillEditor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFAssetDefinitions)

#define LOCTEXT_NAMESPACE "WSFAssetDefinitions"

namespace
{
	/** 共用一个原生一级分类。子级使用菜单路径，避免把分类名和资产名称拼成单个菜单项。 */
	const FAssetCategoryPath& GetWSFRoot()
	{
		static const FAssetCategoryPath Root(LOCTEXT("WSFRoot", "WSF"));
		return Root;
	}

	TConstArrayView<FAssetCategoryPath> GetBattleCategories()
	{
		static const FAssetCategoryPath Categories[] = { GetWSFRoot() / LOCTEXT("BattleCategory", "战场配置") };
		return Categories;
	}

	TConstArrayView<FAssetCategoryPath> GetTerrainCategories()
	{
		static const FAssetCategoryPath Categories[] = { GetWSFRoot() / LOCTEXT("TerrainCategory", "地形") };
		return Categories;
	}
}

EAssetCommandResult UAssetDefinition_WSFSkill::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	// 只读查看沿用引擎入口，避免通过时间轴命令绕过只读模式。
	if (OpenArgs.OpenMethod != EAssetOpenMethod::Edit)
	{
		return Super::OpenAssets(OpenArgs);
	}
	const auto Skills = OpenArgs.LoadObjects<UWSFSkillDataAsset>();
	for (UWSFSkillDataAsset* Skill : Skills)
	{
		MakeShared<FWSFSkillEditor>()->Open(*Skill, OpenArgs);
	}
	return Skills.IsEmpty() ? EAssetCommandResult::Unhandled : EAssetCommandResult::Handled;
}

FText UAssetDefinition_WSFSkill::GetAssetDisplayName() const
{
	return LOCTEXT("Skill", "战场技能");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFSkill::GetAssetClass() const
{
	return UWSFSkillDataAsset::StaticClass();
}

FLinearColor UAssetDefinition_WSFSkill::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(52, 159, 194));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFSkill::GetAssetCategories() const
{
	return GetBattleCategories();
}

UWSFSkillFactory::UWSFSkillFactory()
{
	SupportedClass = UWSFSkillDataAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFSkillFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UWSFSkillDataAsset>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UAssetDefinition_WSFBattleRule::GetAssetDisplayName() const
{
	return LOCTEXT("BattleRule", "战斗规则");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFBattleRule::GetAssetClass() const
{
	return UWSFBattleRuleConfig::StaticClass();
}

FLinearColor UAssetDefinition_WSFBattleRule::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(210, 147, 67));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFBattleRule::GetAssetCategories() const
{
	return GetBattleCategories();
}

UWSFBattleRuleFactory::UWSFBattleRuleFactory()
{
	SupportedClass = UWSFBattleRuleConfig::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFBattleRuleFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UWSFBattleRuleConfig>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UAssetDefinition_WSFBattleField::GetAssetDisplayName() const
{
	return LOCTEXT("BattleFieldTemplate", "战术地形模板");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFBattleField::GetAssetClass() const
{
	return UWSFBattleFieldAsset::StaticClass();
}

FLinearColor UAssetDefinition_WSFBattleField::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(117, 170, 102));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFBattleField::GetAssetCategories() const
{
	return GetTerrainCategories();
}

UWSFBattleFieldFactory::UWSFBattleFieldFactory()
{
	SupportedClass = UWSFBattleFieldAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFBattleFieldFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	auto* Field = NewObject<UWSFBattleFieldAsset>(InParent, InClass, InName, Flags | RF_Transactional);
	return WSFTerrainEditor::InitializeFlatField(*Field, InitialSize) ? Field : nullptr;
}

FText UAssetDefinition_WSFTerrainPalette::GetAssetDisplayName() const
{
	return LOCTEXT("TerrainPalette", "共享地表库");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFTerrainPalette::GetAssetClass() const
{
	return UWSFTerrainPalette::StaticClass();
}

FLinearColor UAssetDefinition_WSFTerrainPalette::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(130, 166, 75));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFTerrainPalette::GetAssetCategories() const
{
	return GetTerrainCategories();
}

UWSFTerrainPaletteFactory::UWSFTerrainPaletteFactory()
{
	SupportedClass = UWSFTerrainPalette::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFTerrainPaletteFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	auto* Library = NewObject<UWSFTerrainPalette>(InParent, InClass, InName, Flags | RF_Transactional);
	WSFTerrainEditor::InitializeDefaultPalette(*Library);
	return Library;
}

FText UAssetDefinition_WSFTerrainProfile::GetAssetDisplayName() const
{
	return LOCTEXT("TerrainProfile", "地表配置");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFTerrainProfile::GetAssetClass() const
{
	return UWSFTerrainProfile::StaticClass();
}

FLinearColor UAssetDefinition_WSFTerrainProfile::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(193, 139, 86));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFTerrainProfile::GetAssetCategories() const
{
	return GetTerrainCategories();
}

UWSFTerrainProfileFactory::UWSFTerrainProfileFactory()
{
	SupportedClass = UWSFTerrainProfile::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFTerrainProfileFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	auto* Profile = NewObject<UWSFTerrainProfile>(InParent, InClass, InName, Flags | RF_Transactional);
	// 名称留空时面板会使用最终的资产名，避免将内容浏览器重命名前的临时名写入配置。
	Profile->TerrainTag = WSFTags::Terrain::Plain;
	return Profile;
}

FText UAssetDefinition_WSFTerrainSurfaceStyle::GetAssetDisplayName() const
{
	return LOCTEXT("TerrainSurfaceStyle", "地表外观");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFTerrainSurfaceStyle::GetAssetClass() const
{
	return UWSFTerrainSurfaceStyle::StaticClass();
}

FLinearColor UAssetDefinition_WSFTerrainSurfaceStyle::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(70, 169, 154));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFTerrainSurfaceStyle::GetAssetCategories() const
{
	return GetTerrainCategories();
}

UWSFTerrainSurfaceStyleFactory::UWSFTerrainSurfaceStyleFactory()
{
	SupportedClass = UWSFTerrainSurfaceStyle::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFTerrainSurfaceStyleFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UWSFTerrainSurfaceStyle>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UAssetDefinition_WSFVegetationType::GetAssetDisplayName() const
{
	return LOCTEXT("VegetationType", "植被类型");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFVegetationType::GetAssetClass() const
{
	return UWSFVegetationType::StaticClass();
}

FLinearColor UAssetDefinition_WSFVegetationType::GetAssetColor() const
{
	return FLinearColor(0.22f, 0.58f, 0.28f);
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFVegetationType::GetAssetCategories() const
{
	return GetTerrainCategories();
}

UWSFVegetationTypeFactory::UWSFVegetationTypeFactory()
{
	SupportedClass = UWSFVegetationType::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFVegetationTypeFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	auto* Asset = NewObject<UWSFVegetationType>(InParent, InClass, InName, Flags | RF_Transactional);
	Asset->Id = Asset->GetFName();
	return Asset;
}

FText UAssetDefinition_WSFVegetationLibrary::GetAssetDisplayName() const
{
	return LOCTEXT("VegetationLibrary", "植被库");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFVegetationLibrary::GetAssetClass() const
{
	return UWSFVegetationLibrary::StaticClass();
}

FLinearColor UAssetDefinition_WSFVegetationLibrary::GetAssetColor() const
{
	return FLinearColor(0.07f, 0.42f, 0.27f);
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFVegetationLibrary::GetAssetCategories() const
{
	return GetTerrainCategories();
}

UWSFVegetationLibraryFactory::UWSFVegetationLibraryFactory()
{
	SupportedClass = UWSFVegetationLibrary::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFVegetationLibraryFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	auto* Asset = NewObject<UWSFVegetationLibrary>(InParent, InClass, InName, Flags | RF_Transactional);
	WSFVegetation::InitializeDefaultLibrary(*Asset);
	return Asset;
}

FText UAssetDefinition_WSFBattleScenario::GetAssetDisplayName() const
{
	return LOCTEXT("BattleScenario", "战术剧本");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFBattleScenario::GetAssetClass() const
{
	return UWSFBattleScenarioAsset::StaticClass();
}

FLinearColor UAssetDefinition_WSFBattleScenario::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(78, 146, 184));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFBattleScenario::GetAssetCategories() const
{
	return GetBattleCategories();
}

UWSFBattleScenarioFactory::UWSFBattleScenarioFactory()
{
	SupportedClass = UWSFBattleScenarioAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFBattleScenarioFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UWSFBattleScenarioAsset>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UAssetDefinition_WSFBehavior::GetAssetDisplayName() const
{
	return LOCTEXT("Behavior", "战术行为模式");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFBehavior::GetAssetClass() const
{
	return UWSFBehaviorProfile::StaticClass();
}

FLinearColor UAssetDefinition_WSFBehavior::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(63, 173, 149));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFBehavior::GetAssetCategories() const
{
	return GetBattleCategories();
}

UWSFBehaviorFactory::UWSFBehaviorFactory()
{
	SupportedClass = UWSFBehaviorProfile::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFBehaviorFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	auto* Profile = NewObject<UWSFBehaviorProfile>(InParent, InClass, InName, Flags | RF_Transactional);
	// 初始规则可直接预览，之后由作者按需替换或扩充。
	Profile->SetupEscort();
	return Profile;
}

FText UAssetDefinition_WSFTactic::GetAssetDisplayName() const
{
	return LOCTEXT("Tactic", "军团战术策略");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFTactic::GetAssetClass() const
{
	return UWSFTactic::StaticClass();
}

FLinearColor UAssetDefinition_WSFTactic::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(49, 143, 204));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFTactic::GetAssetCategories() const
{
	return GetBattleCategories();
}

UWSFTacticFactory::UWSFTacticFactory()
{
	SupportedClass = UWSFTactic::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFTacticFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	auto* Strategy = NewObject<UWSFTactic>(InParent, InClass, InName, Flags | RF_Transactional);
	Strategy->Name = Strategy->GetFName();
	auto& Stage = Strategy->Stages.AddDefaulted_GetRef();
	Stage.Name = TEXT("警戒");
	auto& Rule = Stage.Rules.AddDefaulted_GetRef();
	Rule.Name = TEXT("原地待命");
	Rule.Move = EWSFBehaviorMove::Hold;
	return Strategy;
}

FText UAssetDefinition_WSFFormation::GetAssetDisplayName() const
{
	return LOCTEXT("Formation", "战术阵型");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFFormation::GetAssetClass() const
{
	return UWSFFormationProfile::StaticClass();
}

FLinearColor UAssetDefinition_WSFFormation::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(94, 141, 226));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFFormation::GetAssetCategories() const
{
	return GetBattleCategories();
}

UWSFFormationFactory::UWSFFormationFactory()
{
	SupportedClass = UWSFFormationProfile::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFFormationFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UWSFFormationProfile>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UAssetDefinition_WSFGroup::GetAssetDisplayName() const
{
	return LOCTEXT("Group", "战术编组");
}

TSoftClassPtr<UObject> UAssetDefinition_WSFGroup::GetAssetClass() const
{
	return UWSFGroupDefinition::StaticClass();
}

FLinearColor UAssetDefinition_WSFGroup::GetAssetColor() const
{
	return FLinearColor::FromSRGBColor(FColor(204, 152, 83));
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WSFGroup::GetAssetCategories() const
{
	return GetBattleCategories();
}

UWSFGroupFactory::UWSFGroupFactory()
{
	SupportedClass = UWSFGroupDefinition::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UWSFGroupFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
	UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UWSFGroupDefinition>(InParent, InClass, InName, Flags | RF_Transactional);
}

#undef LOCTEXT_NAMESPACE
