// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "Battle/WSFScenarioAssets.h"
#include "Factories/Factory.h"
#include "IAssetTools.h"
#include "Misc/AssetCategoryPath.h"
#include "Misc/AutomationTest.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainAssetMenuTest, "WarSim.M2.Editor.TerrainAssetMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainAssetMenuTest::RunTest(const FString& Parameters)
{
	// 按内容浏览器实际使用的工厂清单、分类位和子菜单路径逐级核对，防止定义已注册但菜单不可见。
	auto& Tools = FAssetToolsModule::GetModule().Get();
	const auto Factories = Tools.GetNewAssetFactories();
	const FName Root(TEXT("WSF"));
	auto FindFactory = [&](UClass* Type, const TCHAR* Label, const TCHAR* Menu) -> UClass*
	{
		const auto Found = Factories.FilterByPredicate([Type](UFactory* Item) { return Item->GetSupportedClass() == Type; });
		if (!TestEqual(FString::Printf(TEXT("%s 仅有一个新建入口"), Label), Found.Num(), 1)) { return nullptr; }
		UFactory* Item = Found[0];
		// 首次查询工厂分类时，引擎才会为新的高级分类分配标志位。
		const uint32 Categories = Item->GetMenuCategories();
		const auto WSF = Tools.FindAdvancedAssetCategory(Root);
		TestTrue(FString::Printf(TEXT("%s 仅挂在 WSF 根分类"), Label),
			WSF != EAssetTypeCategories::Misc && Categories == uint32(WSF));
		const auto Paths = Item->GetAssetMenuPathsForCategory(Root);
		TArray<FCategoryPath> Children;
		if (Paths.Num() == 1) { Paths[0].GetSubCategoriesInfo(Children); }
		TestTrue(FString::Printf(TEXT("菜单 WSF → %s → %s"), Menu, Label),
			Children.Num() == 1 && Children[0].GetCategoryMenuType() == ECategoryMenuType::Menu
			&& Children[0].GetSubMenuName().BuildSourceString() == Menu && Item->GetDisplayName().BuildSourceString() == Label);
		return Item->GetClass();
	};
	FindFactory(UWSFSkillDataAsset::StaticClass(), TEXT("战场技能"), TEXT("战场配置"));

	// 从菜单工厂的类创建独立实例，不改工厂默认对象，也不向内容浏览器注册或保存测试资产。
	auto Create = [&](UClass* Type, const TCHAR* Label) -> UObject*
	{
		UClass* FactoryType = FindFactory(Type, Label, TEXT("地形"));
		if (!FactoryType) { return nullptr; }
		auto* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryType);
		UObject* Asset = Factory->FactoryCreateNew(Type, GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn);
		TestTrue(FString::Printf(TEXT("%s 可创建且支持撤销"), Label),
			Asset && Asset->GetClass() == Type && Asset->HasAnyFlags(RF_Transactional));
		return Asset;
	};
	auto* Field = Cast<UWSFBattleFieldAsset>(Create(UWSFBattleFieldAsset::StaticClass(), TEXT("战术地形模板")));
	auto* Library = Cast<UWSFTerrainPalette>(Create(UWSFTerrainPalette::StaticClass(), TEXT("共享地表库")));
	Create(UWSFTerrainProfile::StaticClass(), TEXT("地表配置"));
	Create(UWSFTerrainSurfaceStyle::StaticClass(), TEXT("地表外观"));
	auto* Type = Cast<UWSFVegetationType>(Create(UWSFVegetationType::StaticClass(), TEXT("植被类型")));
	auto* Plants = Cast<UWSFVegetationLibrary>(Create(UWSFVegetationLibrary::StaticClass(), TEXT("植被库")));
	FString Validation;
	TestTrue(TEXT("独立植被类型使用初始资产名作稳定标识"), Type && Type->Id == Type->GetFName() && Type->Validate(Validation));
	TestTrue(TEXT("植被库含可试用的草丛、灌木和实体树"), Plants && Plants->Validate(Validation)
		&& Plants->Find(TEXT("Grass")) && Plants->Find(TEXT("Shrub")) && Plants->Find(TEXT("Tree")));
	TArray<FAdvancedAssetCategory> Roots;
	Tools.GetAllAdvancedAssetCategories(Roots);
	TestEqual(TEXT("右键菜单仅有一个 WSF 顶级入口"), Roots.FilterByPredicate([](const FAdvancedAssetCategory& Item)
	{
		return Item.CategoryName.BuildSourceString() == TEXT("WSF");
	}).Num(), 1);
	if (!Field || !Library) { return false; }

	FString Error;
	TestTrue(TEXT("默认场地可直接编辑"), Field->Field.GridWidth == 64 && Field->Field.GridHeight == 32
		&& Field->Palette.Num() == 3 && Field->ValidateField(Error));
	TestTrue(TEXT("地表库包含三种可跨包引用的默认配置"), Library->Entries.Num() == 3
		&& !Library->Entries.ContainsByPredicate([](const FWSFTerrainEntry& Entry)
		{
			return !IsValid(Entry.Profile) || !Entry.Profile->HasAnyFlags(RF_Public);
		}));
	TestTrue(TEXT("默认地表库可直接绑定到新场地"), Field->ApplyPalette(Library, Error)
		&& Field->PaletteLibrary == Library && Field->PaletteIds.Num() == 3 && Field->ValidateField(Error));
	return true;
}

#endif
