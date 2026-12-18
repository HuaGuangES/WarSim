// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

#include <limits>

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 兵种与独立武将共用度制约定。验证动态建表和导入回调对同一组字段采用相同边界。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFUnitFacingTest, "WarSim.M2.Unit.TurningAndAttackArc",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFUnitFacingTest::RunTest(const FString& Parameters)
{
	const auto CheckRow = [this](auto& Row, const FString& Name)
	{
		TArray<FString> Problems;
		Row.NormalizeParameters(&Problems);
		TestTrue(Name + TEXT("旧表缺列时沿用默认转身参数和普通攻击开角"), Problems.IsEmpty()
			&& Row.MaxAngularSpeed == 360.0f && Row.AngularAcceleration == 1440.0f && Row.AttackArcDegrees == 120.0f);

		Row.MaxAngularSpeed = 0.0f;
		Row.AngularAcceleration = std::numeric_limits<float>::quiet_NaN();
		Row.AttackArcDegrees = -90.0f;
		Row.NormalizeParameters(&Problems);
		TestTrue(Name + TEXT("零值、非有限值和负值按各自下限修正"), Problems.Num() == 3
			&& Row.MaxAngularSpeed == 1.0f && Row.AngularAcceleration == 1.0f && Row.AttackArcDegrees == 1.0f);

		// 兵种导入合并错误，武将按字段报告。两种提示均应包含原始列名。
		Problems.Reset();
		Row.MaxAngularSpeed = MAX_flt;
		Row.AngularAcceleration = MAX_flt;
		Row.AttackArcDegrees = 361.0f;
		Row.OnPostDataImport(nullptr, FName(*Name), Problems);
		const FString Report = FString::Join(Problems, TEXT("、"));
		TestTrue(Name + TEXT("导入按上限修正并提示全部列名"), Row.MaxAngularSpeed == 3600.0f
			&& Row.AngularAcceleration == 36000.0f && Row.AttackArcDegrees == 360.0f
			&& Report.Contains(TEXT("MaxAngularSpeed")) && Report.Contains(TEXT("AngularAcceleration"))
			&& Report.Contains(TEXT("AttackArcDegrees")));

		Problems.Reset();
		Row.NormalizeParameters(&Problems);
		TestTrue(Name + TEXT("转身上限和全向普攻均为合法配置"), Problems.IsEmpty());
	};

	FWSFTroopTableRow Troop;
	FWSFHeroTableRow Hero;
	CheckRow(Troop, TEXT("兵种"));
	CheckRow(Hero, TEXT("武将"));
	return true;
}

/** 旧兵种按字段继承战斗规则，单个损坏值不得把其他防区的覆盖一起清除。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTroopDefenseTest, "WarSim.M2.Unit.DirectionalDefense",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTroopDefenseTest::RunTest(const FString&)
{
	FWSFTroopTableRow Row;
	TArray<FString> Problems;
	Row.NormalizeParameters(&Problems);
	TestTrue(TEXT("旧表缺列时四项均继承全局规则"), Problems.IsEmpty()
		&& Row.FlankDamageMultiplier == -1 && Row.RearDamageMultiplier == -1
		&& Row.FlankMoraleShockMultiplier == -1 && Row.RearMoraleShockMultiplier == -1);
	Row.FlankDamageMultiplier = 0.8f;
	Row.RearDamageMultiplier = 1.2f;
	Row.FlankMoraleShockMultiplier = 0.0f;
	Row.RearMoraleShockMultiplier = std::numeric_limits<float>::quiet_NaN();
	Row.NormalizeParameters(&Problems);
	TestTrue(TEXT("仅无效项回退，免士气冲击与独立伤害设置保留"), Problems.Num() == 2
		&& Row.FlankDamageMultiplier == -1 && Row.RearDamageMultiplier == 1.2f
		&& Row.FlankMoraleShockMultiplier == 0 && Row.RearMoraleShockMultiplier == -1);
	return true;
}

/** 两项开角各自以身体轴线为中心。验证旧表、零宽防区、整圆和导入时过量分配的处理。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDefenseArcImport, "WarSim.M2.Unit.DefenseArcs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFDefenseArcImport::RunTest(const FString&)
{
	FWSFTroopTableRow Row;
	TArray<FString> Problems;
	Row.NormalizeParameters(&Problems);
	TestTrue(TEXT("旧表正面和背面各 120 度"), Problems.IsEmpty()
		&& Row.FrontDefenseArcDegrees == 120.0f && Row.RearDefenseArcDegrees == 120.0f);
	Row.FrontDefenseArcDegrees = 210.0f;
	Row.RearDefenseArcDegrees = 180.0f;
	Row.OnPostDataImport(nullptr, TEXT("Defense"), Problems);
	TestTrue(TEXT("前后重叠时保留正面，报告被收窄的背面列"), Problems.Num() == 1
		&& Problems[0].Contains(TEXT("RearDefenseArcDegrees")) && Row.FrontDefenseArcDegrees == 210.0f
		&& Row.RearDefenseArcDegrees == 150.0f);
	Problems.Reset();
	Row.FrontDefenseArcDegrees = std::numeric_limits<float>::quiet_NaN();
	Row.RearDefenseArcDegrees = 400.0f;
	Row.NormalizeParameters(&Problems);
	TestTrue(TEXT("非有限值及超整圆值分别修正"), Problems.Num() == 2
		&& Row.FrontDefenseArcDegrees == 0.0f && Row.RearDefenseArcDegrees == 360.0f);
	Problems.Reset();
	Row.NormalizeParameters(&Problems);
	TestTrue(TEXT("关闭正面且背面覆盖整圆可稳定保存"), Problems.IsEmpty());
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
