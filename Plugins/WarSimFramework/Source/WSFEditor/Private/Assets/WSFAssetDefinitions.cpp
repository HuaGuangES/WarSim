// Copyright WarSim Team. All Rights Reserved.

#include "Assets/WSFAssetDefinitions.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Behavior/WSFTactic.h"
#include "Battle/WSFScenarioAssets.h"
#include "WSFBattleContracts.h"
#include "Timeline/WSFSkillEditor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFAssetDefinitions)

#define LOCTEXT_NAMESPACE "WSFAssetDefinitions"

namespace
{
	/** 所有入口使用同一个分类，避免在内容浏览器中重复创建菜单。 */
	TConstArrayView<FAssetCategoryPath> GetWSFCategories()
	{
		static const FAssetCategoryPath Categories[] = { FAssetCategoryPath(LOCTEXT("Category", "WSF 战场配置")) };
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
	return GetWSFCategories();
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
	return GetWSFCategories();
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
	return LOCTEXT("BattleField", "战术场地");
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
	return GetWSFCategories();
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
	return NewObject<UWSFBattleFieldAsset>(InParent, InClass, InName, Flags | RF_Transactional);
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
	return GetWSFCategories();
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
	return GetWSFCategories();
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
	return GetWSFCategories();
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
	return GetWSFCategories();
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
	return GetWSFCategories();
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
