// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/WSFSkillRehearsal.h"

#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Time/WSFFixedTickClock.h"
#include "UObject/StrongObjectPtr.h"

/**
 * @file WSFSkillRehearsal.cpp
 * @brief 在固定的小型平地战场复用 Battle 的时间轴、地表反应和命中逻辑。
 */

FWSFSkillRehearsal::FWSFSkillRehearsal() = default;
FWSFSkillRehearsal::~FWSFSkillRehearsal() = default;
FWSFSkillRehearsal::FWSFSkillRehearsal(FWSFSkillRehearsal&&) = default;
FWSFSkillRehearsal& FWSFSkillRehearsal::operator=(FWSFSkillRehearsal&&) = default;

bool FWSFSkillRehearsal::Start(UWSFSkillDataAsset& Source, float Distance)
{
	Battle.Reset();
	Frame = 0;
	Origin = FVector2f::ZeroVector;
	Message.Reset();
	if (!Source.HasValidCastParameters() || !FMath::IsFinite(Distance) || Distance < 0.0f)
	{
		Message = TEXT("施法参数无效，请先校验技能");
		return false;
	}

	// 自定义载荷需要宿主注册处理器。编辑器不调用宿主回调，仅试演原生轨道。
	TStrongObjectPtr<UWSFSkillDataAsset> Copy(DuplicateObject<UWSFSkillDataAsset>(&Source, GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), Source.GetClass(), TEXT("WSFPreviewSkill"))));
	Copy->ClearFlags(RF_Public | RF_Standalone | RF_Transactional);
	Copy->SetFlags(RF_Transient);
	Copy->CustomPayloads.Reset();

	FWSFBattleField25D Field;
	Field.Initialize(32, 24, 100.0f, FVector2f(-1600, -1200));
	FWSFBattleInitContext Context;
	Context.RandomSeed = 2718;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	FWSFHeroInstance& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
	Hero.FactionId = Context.LeftSideFactionId;
	Hero.HeroId = FWSFHeroId(1);
	Hero.HeroRowName = TEXT("PreviewHero");
	FWSFHeroTableRow Row;
	Row.InitialSkills.Emplace(Copy.Get());
	const FName TroopName(TEXT("PreviewTroop"));
	Context.ParticipatingSquads.Add({ FWSFSquadId(1), Hero.FactionId, TroopName, 3, FVector2f(-500, 0), 0.0f });
	Context.ParticipatingSquads.Add({ FWSFSquadId(2), Context.RightSideFactionId, TroopName, 9, FVector2f(300, 0), 180.0f });
	auto Simulation = MakeUnique<FWSFBattleSimulation>();
	if (!Simulation->InitializeBattle(Context, Field, {{TroopName, FWSFTroopTableRow()}}, {{Hero.HeroRowName, Row}})
		|| Simulation->GetHeroes().Num() != 1)
	{
		Message = TEXT("无法建立试演战场");
		return false;
	}
	Simulation->SetOpponentAIDirector(nullptr);
	const bool bCombat = Simulation->IsSkillAllowedInPhase(Source, EWSFBattlePhase::CombatActive);
	if ((!bCombat && !Simulation->IsSkillAllowedInPhase(Source, EWSFBattlePhase::PreBattleDeployment))
		|| (bCombat && !Simulation->StartCombat()))
	{
		Message = TEXT("当前技能没有可用的试演阶段");
		return false;
	}

	// 战斗默认从零怒气开始，免耗只影响副本，不能改变源资产或绕过原始阶段判定。
	Copy->ManaCost = 0.0f;
	Copy->RageCost = 0.0f;
	Origin = Simulation->GetUnits().Pos2D[Simulation->GetHeroes()[0].UnitSoAIndex];
	if (!Simulation->TryCastHeroSkill(Hero.HeroId, 0, Origin + FVector2f(Distance, 0), &Message))
	{
		return false;
	}
	Battle = MoveTemp(Simulation);
	Message = bCombat ? TEXT("交战") : TEXT("布阵");
	if (!Source.CustomPayloads.IsEmpty())
	{
		Message += TEXT("（仅原生轨道）");
	}
	return true;
}

int32 FWSFSkillRehearsal::FrameAt(float Seconds, bool bEnd)
{
	if (!FMath::IsFinite(Seconds) || Seconds <= 0.0f)
	{
		return 0;
	}
	const double Step = FWSFFixedStepAccumulator().FixedDeltaSeconds;
	const double Frames = static_cast<double>(Seconds) / Step;
	if (Frames >= MAX_int32)
	{
		return MAX_int32;
	}
	// 与 Battle 一致，先用双精度计算帧时刻，再转回资产使用的单精度比较。
	const int32 Lower = FMath::FloorToInt(Frames);
	if (static_cast<float>(Lower * Step) >= Seconds)
	{
		return Lower;
	}
	return bEnd || static_cast<float>((Lower + 1) * Step) <= Seconds ? Lower + 1 : Lower;
}

void FWSFSkillRehearsal::AdvanceTo(int32 TargetFrame, int32 Budget)
{
	if (Battle)
	{
		while (Frame < TargetFrame && Budget-- > 0 && Battle->GetPhase() != EWSFBattlePhase::Settlement)
		{
			Battle->StepFixedTick(FWSFFixedStepAccumulator().FixedDeltaSeconds);
			++Frame;
		}
	}
}
