// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Behavior/WSFTactic.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/DataTable.h"
#include "Tags/WSFUnitTags.h"

/**
 * @file WSFExampleTactics.cpp
 * @brief 构建可复用的军团策略和对应兵种表。只生产可编辑资产，运行时不按地图、兵种或策略名称分支。
 */

namespace WSFExamples
{
	namespace Tactics
	{
		using EFact = EWSFTacticFact;
		using ETest = EWSFBehaviorTest;
		using EMove = EWSFBehaviorMove;
		using EAttack = EWSFBehaviorAttack;

		static FWSFTacticCondition AtLeast(EFact Fact, float Value = 1.0f)
		{
			FWSFTacticCondition Condition;
			Condition.Fact = Fact;
			Condition.Threshold = Value;
			return Condition;
		}

		static FWSFTacticStage& Stage(UWSFTactic& Strategy, const TCHAR* Name)
		{
			auto& Item = Strategy.Stages.AddDefaulted_GetRef();
			Item.Name = Name;
			return Item;
		}

		static void Next(FWSFTacticStage& Step, const TCHAR* Name, int32 Frames, TArray<FWSFTacticCondition> All = {})
		{
			auto& Edge = Step.Transitions.AddDefaulted_GetRef();
			Edge.Next = Name;
			Edge.MinimumFrames = Frames;
			Edge.When.All = MoveTemp(All);
		}

		/** 按书写顺序从高到低尝试。没有本地目标的成员也必须能执行最后的守位规则。 */
		static void Rule(FWSFTacticStage& Step, const TCHAR* Name, TArray<ETest> Tests, EMove Move,
			EAttack Attack = EAttack::None, bool bFace = false)
		{
			auto& Item = Step.Rules.AddDefaulted_GetRef();
			Item.Name = Name;
			Item.Priority = 100 - Step.Rules.Num();
			Item.Move = Move;
			Item.Attack = Attack;
			Item.bFaceTarget = bFace;
			for (ETest Test : Tests)
			{
				Item.Enter.All.AddDefaulted_GetRef().Test = Test;
			}
		}

		static void Hold(FWSFTacticStage& Step)
		{
			Rule(Step, TEXT("保持阵心"), { ETest::LeaderSelf }, EMove::Hold);
			Rule(Step, TEXT("返回槽位"), { ETest::LeaderActive }, EMove::Slot);
			Rule(Step, TEXT("脱队归阵"), { ETest::LeaderSeparated }, EMove::Slot);
			Rule(Step, TEXT("原地待命"), {}, EMove::Hold);
		}

		static void Defense(UWSFTactic& Line, UWSFTactic& Support, UWSFTactic& Counter)
		{
			Line.Name = TEXT("阵线防御");
			Line.RequiredCapabilities.AddTag(WSFTags::Capability::Melee);
			auto& Watch = Stage(Line, TEXT("警戒"));
			Rule(Watch, TEXT("守位还击"), { ETest::InRange }, EMove::Hold, EAttack::Melee, true);
			Hold(Watch);

			Support.bRequiresMovement = true;
			Support.Name = TEXT("局部互援");
			Support.Priority = 40;
			Support.MinimumFrames = 12;
			Support.Enter.All = { AtLeast(EFact::Contacts) };
			Support.RequiredCapabilities.AddTag(WSFTags::Capability::Melee);
			auto& Assist = Stage(Support, TEXT("补防"));
			Assist.SupportLimit = 3;
			Assist.SupportCapabilities.AddTag(WSFTags::Capability::Melee);
			Assist.SupportCapabilities.AddTag(WSFTags::Capability::Turn);
			Rule(Assist, TEXT("接战还击"), { ETest::InRange }, EMove::Hold, EAttack::Melee, true);
			Rule(Assist, TEXT("邻近增援"), { ETest::Supporting }, EMove::Approach, EAttack::Melee, true);
			Rule(Assist, TEXT("迎敌自卫"), { ETest::InContact }, EMove::Approach, EAttack::Melee, true);
			Hold(Assist);

			// 先完成撞击判定，再恢复近身还击。不能刚进入普通攻击距离就收枪。
			Counter.Name = TEXT("反冲锋");
			Counter.Priority = 90;
			Counter.MinimumFrames = 18;
			Counter.RequiredCapabilities.AddTag(WSFTags::Capability::Brace);
			Counter.Enter.All = { AtLeast(EFact::Incoming) };
			auto& Brace = Stage(Counter, TEXT("架枪"));
			Rule(Brace, TEXT("正面架枪"), { ETest::IncomingCharge }, EMove::Hold, EAttack::Brace, true);
			Rule(Brace, TEXT("原地还击"), { ETest::InRange }, EMove::Hold, EAttack::Melee, true);
			Hold(Brace);
		}

		static void Assault(UWSFTactic& Wave, UWSFTactic& Melee)
		{
			Melee.bRequiresMovement = true;
			Melee.Name = TEXT("近战突击");
			Melee.RequiredCapabilities.AddTag(WSFTags::Capability::Melee);
			auto& Advance = Stage(Melee, TEXT("接近"));
			Rule(Advance, TEXT("近身突击"), { ETest::Target }, EMove::Approach, EAttack::Melee, true);
			Hold(Advance);

			Wave.bRequiresMovement = true;
			Wave.Name = TEXT("冲击脱离");
			Wave.Priority = 50;
			Wave.RequiredCapabilities.AddTag(WSFTags::Capability::Charge);
			Wave.RequiredCapabilities.AddTag(WSFTags::Capability::Melee);
			auto& Ready = Stage(Wave, TEXT("集结"));
			Hold(Ready);
			Next(Ready, TEXT("冲锋"), 6, { AtLeast(EFact::Targets), AtLeast(EFact::ReadyRatio, 0.8f), AtLeast(EFact::FormedRatio, 0.8f) });
			Next(Ready, TEXT("冲锋"), 30, { AtLeast(EFact::Targets) });

			// 未完成助跑者仍用自身的武器和碰撞规则，不让整队阶段强制产生击退。
			auto& Rush = Stage(Wave, TEXT("冲锋"));
			Rule(Rush, TEXT("向敌冲锋"), { ETest::Target }, EMove::Charge, EAttack::Melee, true);
			Rule(Rush, TEXT("近身接战"), { ETest::Target }, EMove::Approach, EAttack::Melee, true);
			Hold(Rush);
			Next(Rush, TEXT("接战"), 3, { AtLeast(EFact::Contacts) });
			Next(Rush, TEXT("集结"), 120);

			auto& Strike = Stage(Wave, TEXT("接战"));
			Strike.Rules = Wave.Stages[1].Rules;
			Next(Strike, TEXT("脱离"), 24);
			auto& Leave = Stage(Wave, TEXT("脱离"));
			Rule(Leave, TEXT("拉开距离"), { ETest::Target }, EMove::Withdraw);
			Rule(Leave, TEXT("就地掩护"), {}, EMove::Hold, EAttack::Melee);
			Next(Leave, TEXT("集结"), 30);
		}

		static void Fire(UWSFTactic& Salvo, UWSFTactic& Escape)
		{
			Salvo.Name = TEXT("协同齐射");
			Salvo.RequiredCapabilities.AddTag(WSFTags::Capability::Ranged);
			auto& Prepare = Stage(Salvo, TEXT("待射"));
			Rule(Prepare, TEXT("瞄准等待"), { ETest::Target }, EMove::Hold, EAttack::None, true);
			Hold(Prepare);
			Next(Prepare, TEXT("放箭"), 6, { AtLeast(EFact::Shooters), AtLeast(EFact::ReadyRatio, 0.8f) });
			Next(Prepare, TEXT("放箭"), 45, { AtLeast(EFact::Shooters) });
			auto& Volley = Stage(Salvo, TEXT("放箭"));
			Rule(Volley, TEXT("依阵射击"), { ETest::InRange }, EMove::Hold, EAttack::Ranged, true);
			Rule(Volley, TEXT("转向目标"), { ETest::Target }, EMove::Hold, EAttack::None, true);
			Hold(Volley);
			Next(Volley, TEXT("待射"), 12);

			Escape.bRequiresMovement = true;
			Escape.Name = TEXT("近敌退避");
			Escape.Priority = 60;
			Escape.MinimumFrames = 21;
			Escape.Enter.All = { AtLeast(EFact::Avoiding) };
			Escape.RequiredCapabilities.AddTag(WSFTags::Capability::Ranged);
			auto& Step = Stage(Escape, TEXT("自保"));
			Rule(Step, TEXT("背水还击"), { ETest::RetreatBlocked, ETest::InRange }, EMove::Hold, EAttack::Ranged, true);
			// 只有受威胁者退到安全距离。其他人保持射击位置，不因失去目标而向危险阵心折返。
			Rule(Step, TEXT("后撤避敌"), { ETest::Avoiding }, EMove::Withdraw);
			Rule(Step, TEXT("原地掩护"), { ETest::InRange }, EMove::Hold, EAttack::Ranged, true);
			Rule(Step, TEXT("警戒瞄准"), { ETest::Target }, EMove::Hold, EAttack::None, true);
			Rule(Step, TEXT("等待脱险"), {}, EMove::Hold);
		}
	}

	bool BuildTactics()
	{
		const FString Root = TEXT("Examples/Data/Tactics/");
		const auto* Source = Load<UDataTable>(TEXT("Examples/Data/DT_Troops"));
		auto* Table = Create<UDataTable>(Root + TEXT("DT_TacticalTroops"));
		auto* Line = Create<UWSFTactic>(Root + TEXT("DA_Tactic_Line"));
		auto* Support = Create<UWSFTactic>(Root + TEXT("DA_Tactic_Support"));
		auto* Counter = Create<UWSFTactic>(Root + TEXT("DA_Tactic_Counter"));
		auto* Wave = Create<UWSFTactic>(Root + TEXT("DA_Tactic_Wave"));
		auto* Melee = Create<UWSFTactic>(Root + TEXT("DA_Tactic_Melee"));
		auto* Salvo = Create<UWSFTactic>(Root + TEXT("DA_Tactic_Salvo"));
		auto* Escape = Create<UWSFTactic>(Root + TEXT("DA_Tactic_Escape"));
		if (!Source || !Table || !Line || !Support || !Counter || !Wave || !Melee || !Salvo || !Escape)
		{
			return false;
		}
		Tactics::Defense(*Line, *Support, *Counter);
		Tactics::Assault(*Wave, *Melee);
		Tactics::Fire(*Salvo, *Escape);
		// 以槽位为圆心配置自由、限制和解除距离。骑兵保留完整助跑和脱离空间。
		const auto SetRange = [](UWSFTactic& Strategy, float Free, float Limit, float Release)
		{
			Strategy.Discipline.FreeRadius = Free;
			Strategy.Discipline.Limit = Limit;
			Strategy.Discipline.ReleaseRadius = Release;
		};
		SetRange(*Line, 150, 300, 100);
		SetRange(*Support, 300, 600, 200);
		SetRange(*Counter, 100, 250, 80);
		SetRange(*Melee, 500, 1000, 300);
		SetRange(*Salvo, 150, 300, 100);
		SetRange(*Escape, 300, 600, 200);
		SetRange(*Wave, 800, 1600, 500);
		Escape->Discipline.RetreatRatio = 0.33f;
		Escape->Discipline.RetreatDistance = 600.0f;
		for (auto* Item : { Line, Support, Counter, Wave, Melee, Salvo, Escape })
		{
			if (!Save(Item))
			{
				return false;
			}
		}

		// 原表继续服务单兵行为对照。新表复用模型、兵种数值和授权，只有行为模式不同。
		Table->RowStruct = FWSFTroopTableRow::StaticStruct();
		for (const FName Name : Source->GetRowNames())
		{
			const auto* Original = Source->FindRow<FWSFTroopTableRow>(Name, TEXT("BuildTactics"));
			if (!Original)
			{
				return false;
			}
			auto Row = *Original;
			// 无领袖的对照兵种也使用独立模式，不修改原表共享的护卫资产。
			{
				auto* Profile = Create<UWSFBehaviorProfile>(Root + TEXT("DA_Command_") + Name.ToString());
				if (!Profile)
				{
					return false;
				}
				if (Name == TEXT("Cavalry"))
				{
					Profile->SetupAssault();
					Profile->Tactics = { Wave, Melee };
				}
				else if (Name == TEXT("Archer"))
				{
					Profile->SetupRanged();
					Profile->AvoidDistance = 300.0f;
					Profile->SafeDistance = 700.0f;
					Profile->Tactics = { Salvo, Escape };
				}
				else
				{
					Profile->SetupEscort();
					Profile->Tactics = { Line, Support };
					if (Name == TEXT("Guard"))
					{
						Profile->Tactics.Add(Counter);
					}
				}
				if (Name == TEXT("WoodenDummy"))
				{
					Profile->Tactics.Reset();
					Profile->Discipline = Melee->Discipline;
				}
				else
				{
					Profile->Discipline = Profile->Tactics[0]->Discipline;
				}
				FString Reason;
				if (!Profile->ValidateForTroop(Row, Reason))
				{
					UE_LOG(LogWSFEditor, Error, TEXT("%s 兵种的策略配置无效：%s"), *Name.ToString(), *Reason);
					return false;
				}
				if (!Save(Profile))
				{
					return false;
				}
				Row.BehaviorProfile = Profile;
			}
			Table->AddRow(Name, Row);
		}
		return Save(Table);
	}
}
