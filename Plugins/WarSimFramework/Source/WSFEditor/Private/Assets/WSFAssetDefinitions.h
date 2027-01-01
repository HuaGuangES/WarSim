// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetDefinition_DataAsset.h"
#include "Factories/Factory.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "WSFAssetDefinitions.generated.h"

/**
 * @file WSFAssetDefinitions.h
 * @brief 通过 UE 原生资产定义注册地形与战场配置，沿用数据资产的详情编辑、比较与合并流程。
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

/** 独立战术地形模板的名称与筛选分类。 */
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

/** 从内容浏览器创建可复用的模板。地形面板新建平地时直接写入关卡。 */
UCLASS()
class UWSFBattleFieldFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFBattleFieldFactory();
	/** 右键直接创建默认平地。面板先填入用户选择的尺寸，两个入口都只初始化一次。 */
	WSFTerrainEditor::FFieldSize InitialSize;
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 共享地表库在内容浏览器中的名称、类型颜色和地形子菜单。 */
UCLASS()
class UAssetDefinition_WSFTerrainPalette final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 在选中目录直接创建共享地表库，无需再选择数据资产子类。 */
UCLASS()
class UWSFTerrainPaletteFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFTerrainPaletteFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 地表配置在内容浏览器中的名称、类型颜色和地形子菜单。 */
UCLASS()
class UAssetDefinition_WSFTerrainProfile final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 在选中目录直接创建地表配置，无需再选择数据资产子类。 */
UCLASS()
class UWSFTerrainProfileFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFTerrainProfileFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 地表外观在内容浏览器中的名称、类型颜色和地形子菜单。 */
UCLASS()
class UAssetDefinition_WSFTerrainSurfaceStyle final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

/** 在选中目录直接创建地表外观，无需再选择数据资产子类。 */
UCLASS()
class UWSFTerrainSurfaceStyleFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFTerrainSurfaceStyleFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 植被类型与战术地形模板共用地形子菜单，详情页可直接编辑。 */
UCLASS()
class UAssetDefinition_WSFVegetationType final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

UCLASS()
class UWSFVegetationTypeFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFVegetationTypeFactory();
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags,
		UObject* Context, FFeedbackContext* Warn) override;
};

/** 植被库与战术地形模板共用地形子菜单，详情页可直接编辑。 */
UCLASS()
class UAssetDefinition_WSFVegetationLibrary final : public UAssetDefinition_DataAsset
{
	GENERATED_BODY()

public:
	virtual FText GetAssetDisplayName() const override;
	virtual FText GetAssetDisplayName(const FAssetData& AssetData) const override { return GetAssetDisplayName(); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
};

UCLASS()
class UWSFVegetationLibraryFactory final : public UFactory
{
	GENERATED_BODY()

public:
	UWSFVegetationLibraryFactory();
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
