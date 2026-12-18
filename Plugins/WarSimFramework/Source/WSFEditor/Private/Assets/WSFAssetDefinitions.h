// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetDefinition_DataAsset.h"
#include "Factories/Factory.h"
#include "WSFAssetDefinitions.generated.h"

/**
 * @file WSFAssetDefinitions.h
 * @brief 通过 UE 原生资产定义注册技能、战斗规则、场地、剧本、编组、行为模式和阵型，沿用数据资产的详情编辑、比较与合并流程。
 */

/** 战场技能的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFSkill final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual EAssetCommandResult OpenAssets(const FAssetOpenArgs& OpenArgs) const override;
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建战场技能，无需手动查找数据资产子类。 */
UCLASS()
class UWSFSkillFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFSkillFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 战斗规则的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFBattleRule final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建战斗规则，无需手动查找数据资产子类。 */
UCLASS()
class UWSFBattleRuleFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFBattleRuleFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 战术场地的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFBattleField final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建战术场地，无需手动查找数据资产子类。 */
UCLASS()
class UWSFBattleFieldFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFBattleFieldFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 战术剧本的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFBattleScenario final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建战术剧本，无需手动查找数据资产子类。 */
UCLASS()
class UWSFBattleScenarioFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFBattleScenarioFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 战术行为模式的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFBehavior final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建战术行为模式，无需手动查找数据资产子类。 */
UCLASS()
class UWSFBehaviorFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFBehaviorFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 军团战术策略的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFTactic final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建军团战术策略，无需手动查找数据资产子类。 */
UCLASS()
class UWSFTacticFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFTacticFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 战术阵型的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFFormation final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建战术阵型，无需手动查找数据资产子类。 */
UCLASS()
class UWSFFormationFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFFormationFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 战术编组的资产类型、名称与筛选分类。 */
UCLASS()
class UAssetDefinition_WSFGroup final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 从内容浏览器直接创建战术编组，无需手动查找数据资产子类。 */
UCLASS()
class UWSFGroupFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFGroupFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};
