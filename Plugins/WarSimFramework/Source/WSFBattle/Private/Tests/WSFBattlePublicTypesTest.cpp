// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

// 故意只包含按用途拆出的公共头，避免汇总头替它们补齐依赖。
#include "WSFBattleResult.h"
#include "WSFBattleOrders.h"
#include "Simulation/WSFSkillExecution.h"
#include "Simulation/WSFCombatTrace.h"
#include "Simulation/WSFBattleRoster.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include <initializer_list>

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattlePublicTypesTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReflectedTypes, "WarSim.M2.Battle.Contracts.ReflectedTypes",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FReflectedTypes::RunTest(const FString& Parameters)
	{
		// 蓝图保存的是脚本路径和枚举值。文件移动后仍须能用原来的名字解析类型与属性。
		const auto CheckStruct = [this](UScriptStruct* Type, const TCHAR* Path, FName Property)
		{
			TestEqual(Path, Type->GetPathName(), FString(Path));
			TestNotNull(*FString::Printf(TEXT("%s 保留字段 %s"), Path, *Property.ToString()),
				Type->FindPropertyByName(Property));
		};
		CheckStruct(FWSFSquadRuntime::StaticStruct(), TEXT("/Script/WSFBattle.WSFSquadRuntime"), TEXT("SquadId"));
		CheckStruct(FWSFHeroBattleRuntime::StaticStruct(), TEXT("/Script/WSFBattle.WSFHeroBattleRuntime"), TEXT("Skills"));
		CheckStruct(FWSFSquadBattleOutcome::StaticStruct(), TEXT("/Script/WSFBattle.WSFSquadBattleOutcome"), TEXT("SquadId"));
		CheckStruct(FWSFBattleResult::StaticStruct(), TEXT("/Script/WSFBattle.WSFBattleResult"), TEXT("SquadOutcomes"));

		const auto CheckEnum = [this](UEnum* Type, const TCHAR* Path, std::initializer_list<const TCHAR*> Names)
		{
			TestEqual(Path, Type->GetPathName(), FString(Path));
			int64 Value = 0;
			for (const TCHAR* Name : Names)
			{
				TestEqual(*FString::Printf(TEXT("%s 的编号 %lld"), Path, Value),
					Type->GetNameStringByValue(Value), FString(Name));
				++Value;
			}
		};
		CheckEnum(StaticEnum<EWSFBattlePhase>(), TEXT("/Script/WSFBattle.EWSFBattlePhase"),
			{ TEXT("None"), TEXT("EnvironmentSetup"), TEXT("PreBattleDeployment"), TEXT("CombatActive"), TEXT("Pursuit"), TEXT("Settlement") });
		CheckEnum(StaticEnum<EWSFMacroCommandType>(), TEXT("/Script/WSFBattle.EWSFMacroCommandType"),
			{ TEXT("HoldAndBrace"), TEXT("AdvanceAndEngage"), TEXT("AllOutCharge"), TEXT("FlankManeuver"), TEXT("HeroSoloAssault"), TEXT("SoundRetreat") });
		CheckEnum(StaticEnum<EWSFFormationType>(), TEXT("/Script/WSFBattle.EWSFFormationType"),
			{ TEXT("CloseLine"), TEXT("ChargeWedge"), TEXT("LooseSkirmish") });
		CheckEnum(StaticEnum<EWSFUnitAnimState>(), TEXT("/Script/WSFBattle.EWSFUnitAnimState"),
			{ TEXT("Idle"), TEXT("March"), TEXT("Charge"), TEXT("Brace"), TEXT("Attack"), TEXT("Stagger"), TEXT("Routing"), TEXT("Dead") });
		CheckEnum(StaticEnum<EWSFBattleEndReason>(), TEXT("/Script/WSFBattle.EWSFBattleEndReason"),
			{ TEXT("None"), TEXT("Timeout"), TEXT("MutualDefeat"), TEXT("Elimination"), TEXT("Rout"), TEXT("PursuitEnded") });
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
