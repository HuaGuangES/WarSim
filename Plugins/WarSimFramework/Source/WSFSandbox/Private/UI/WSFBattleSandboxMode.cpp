// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFBattleSandboxMode.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFSkillExecution.h"
#include "Skills/WSFSkillDataAsset.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleSandboxMode)

AWSFBattleSandboxMode::AWSFBattleSandboxMode()
{
	HUDClass = AWSFBattleSandboxHUD::StaticClass();
}

void AWSFBattleSandboxMode::StartPlay()
{
	Super::StartPlay();
	Scene = AWSFBattleScenario::Find(this);
	if (Scene && Scene->IsReady())
	{
		InitialPreset = Scene->Preset;
		InitialOptions = Scene->Options;
		Scene->OnReady.AddDynamic(this, &AWSFBattleSandboxMode::ResetHistory);
		History.Bind(Scene->GetBattle()->GetSimulation());
		SelectFirst();
	}
}

void AWSFBattleSandboxMode::EndPlay(const EEndPlayReason::Type Reason)
{
	if (IsValid(Scene)) { Scene->OnReady.RemoveDynamic(this, &AWSFBattleSandboxMode::ResetHistory); }
	if (auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		History.Unbind(Battle->GetSimulation());
	}
	Super::EndPlay(Reason);
}

FText AWSFBattleSandboxMode::DescribeHistory() const
{
	if (!HasRoster()) { return FText::GetEmpty(); }
	if (!History.IsRecording()) { return FText::FromString(TEXT("记录已关闭")); }
	FString Lines = FString::Printf(TEXT("当前帧 %lld　最近事件"), Scene->GetBattle()->GetStepAccumulator().CurrentTickIndex);
	for (int32 I = 0; I < FMath::Min(History.Num(), 6); ++I)
	{
		const auto& Event = History.Recent(I);
		FString Detail;
		switch (Event.Kind)
		{
		case EWSFSkillMoment::Cast: Detail = TEXT("施放"); break;
		case EWSFSkillMoment::Animation: Detail = TEXT("动作"); break;
		case EWSFSkillMoment::Hit: Detail = FString::Printf(TEXT("命中 %d 人"), Event.Count); break;
		case EWSFSkillMoment::Environment: Detail = TEXT("环境键"); break;
		case EWSFSkillMoment::Granted: Detail = FString::Printf(TEXT("获得 · %d 层"), Event.Count); break;
		case EWSFSkillMoment::Expired: Detail = FString::Printf(TEXT("到期 · %d 层"), Event.Count); break;
		}
		FString Name = Event.Name.ToString();
		Name.RemoveFromStart(TEXT("DA_"));
		int32 Dot;
		if (Name.FindLastChar(TEXT('.'), Dot)) { Name.RightChopInline(Dot + 1); }
		Lines += FString::Printf(TEXT("\n%lld  #%d  %s  %s"), Event.Frame, Event.Hero.GetIndex(), *Detail, *Name);
	}
	return FText::FromString(Lines);
}

void AWSFBattleSandboxMode::SelectFirst()
{
	const auto& Sim = Scene->GetBattle()->GetSimulation();
	HeroIndex = Sim.GetHeroes().IndexOfByPredicate([&](const auto& H) { return H.FactionId == Sim.GetLeftFactionId(); });
	TargetIndex = Sim.GetSquads().IndexOfByPredicate([&](const auto& S) { return S.FactionId != Sim.GetLeftFactionId(); });
	Slot = 0;
}

bool AWSFBattleSandboxMode::HasRoster() const
{
	return IsValid(Scene) && InitialPreset && Scene->IsReady() && Scene->GetActivePreset()
		&& !Scene->GetActivePreset()->Heroes.IsEmpty();
}

FWSFHeroId AWSFBattleSandboxMode::SelectedHero() const
{
	if (HasRoster())
	{
		const auto& Sim = Scene->GetBattle()->GetSimulation();
		if (Sim.GetHeroes().IsValidIndex(HeroIndex) && Sim.GetHeroes()[HeroIndex].FactionId == Sim.GetLeftFactionId())
		{
			return Sim.GetHeroes()[HeroIndex].HeroId;
		}
	}
	return {};
}

FText AWSFBattleSandboxMode::Describe() const
{
	if (!HasRoster()) { return FText::GetEmpty(); }
	const auto& Sim = Scene->GetBattle()->GetSimulation();
	FString Text;
	if (SelectedHero().IsValid())
	{
		const auto& Hero = Sim.GetHeroes()[HeroIndex];
		const auto* Skill = Hero.Skills.IsValidIndex(Slot) ? Hero.Skills[Slot].Get() : nullptr;
		Text = FString::Printf(TEXT("%s #%d　技力 %.1f\n槽 %d　%s"), *Hero.DisplayName.ToString(),
			Hero.HeroId.GetIndex(), Hero.CurrentMana, Slot + 1, Skill ? *Skill->DisplayName.ToString() : TEXT("空"));
		if (Skill) { Text += FString::Printf(TEXT("　消耗 %.1f"), Skill->ManaCost); }
	}
	if (Sim.GetSquads().IsValidIndex(TargetIndex))
	{
		const auto& Target = Sim.GetSquads()[TargetIndex];
		Text += FString::Printf(TEXT("\n敌队 %d　%s　%d 人"), Target.SquadId.GetIndex(), *Target.DisplayName.ToString(), Target.InitialCount);
	}
	if (!Feedback.IsEmpty()) { Text += TEXT("\n") + Feedback; }
	return FText::FromString(Text);
}

bool AWSFBattleSandboxMode::Compare(EWSFRosterAction Action)
{
	using A = EWSFRosterAction;
	if (!HasRoster()) { return false; }
	auto& Battle = *Scene->GetBattle();
	const auto& Sim = Battle.GetSimulation();
	auto* PC = Cast<AWSFBattlePlayerController>(GetWorld()->GetFirstPlayerController());
	auto Reject = [&](FString Message) { Feedback = MoveTemp(Message); return false; };
	Feedback.Reset();
	if (Action == A::Record)
	{
		if (History.IsRecording()) { History.Unbind(Battle.GetSimulation()); }
		else { History.Bind(Battle.GetSimulation()); }
		return true;
	}
	if (Action == A::Step)
	{
		return Battle.StepPausedBattle() || Reject(TEXT("请先暂停，再单步推进"));
	}
	if (!SelectedHero().IsValid()) { SelectFirst(); }
	const auto& Heroes = Sim.GetHeroes();
	const auto& Squads = Sim.GetSquads();
	if (!SelectedHero().IsValid()) { return Reject(TEXT("未配置己方武将")); }
	const auto& Focus = Heroes[HeroIndex];
	if (Action == A::Hero)
	{
		if (PC) { PC->CancelSkillAiming(); }
		for (int32 I = 1; I <= Heroes.Num(); ++I)
		{
			const int32 Next = (HeroIndex + I) % Heroes.Num();
			if (Heroes[Next].FactionId == Sim.GetLeftFactionId()) { HeroIndex = Next; Slot = 0; break; }
		}
		return true;
	}
	if (Action == A::Slot)
	{
		Slot = (Slot + 1) % FMath::Max(1, Focus.Skills.Num());
		return true;
	}
	if (Action == A::Target)
	{
		for (int32 I = 1; I <= Squads.Num(); ++I)
		{
			const int32 Next = (TargetIndex + I) % Squads.Num();
			if (Squads[Next].FactionId != Sim.GetLeftFactionId()) { TargetIndex = Next; return true; }
		}
		return Reject(TEXT("本局没有敌队"));
	}
	const bool bRestore = Action == A::Restore;
	if (!bRestore && Action != A::Retry && Sim.GetPhase() != EWSFBattlePhase::PreBattleDeployment)
	{
		return Reject(TEXT("只可在布阵时改编，请先重开"));
	}

	// 只在明确编辑时创建一次候选副本。完整预检通过后再交接会话，原资产、表行和技能均保持原样。
	auto Options = bRestore ? InitialOptions : Scene->Options;
	auto* Source = bRestore ? InitialPreset.Get() : Scene->Preset.Get();
	if (!Source) { return Reject(TEXT("剧本已失效")); }
	auto* Candidate = NewObject<UWSFBattleScenarioAsset>(this, Source->GetClass(), NAME_None, RF_Transient, Source);
	int32 NextHero = HeroIndex;
	if (!Candidate->Heroes.IsValidIndex(HeroIndex) && !bRestore) { return Reject(TEXT("武将配置已变化")); }
	if (Action == A::Add)
	{
		auto Copy = Candidate->Heroes[HeroIndex];
		int32 Id = 1;
		while (Heroes.ContainsByPredicate([&](const auto& H) { return H.HeroId.GetIndex() == Id; })) { ++Id; }
		Copy.HeroId = FWSFHeroId(Id);
		NextHero = Candidate->Heroes.Add(MoveTemp(Copy));
	}
	else if (Action == A::Remove)
	{
		if (!Heroes.ContainsByPredicate([&](const auto& H) { return H.FactionId == Sim.GetLeftFactionId() && H.HeroId != Focus.HeroId; }))
		{
			return Reject(TEXT("至少保留一名己方武将"));
		}
		Candidate->Heroes.RemoveAt(HeroIndex);
		NextHero = INDEX_NONE;
	}
	else if (Action == A::Template)
	{
		auto Rows = Candidate->HeroTable->GetRowNames();
		Rows.Sort(FNameLexicalLess());
		if (Rows.IsEmpty()) { return Reject(TEXT("没有武将模板")); }
		auto& Person = Candidate->Heroes[HeroIndex];
		Person.HeroRowName = Rows[(Rows.IndexOfByKey(Person.HeroRowName) + 1) % Rows.Num()];
		Person.EquippedSkillIds.Reset();
	}
	else if (Action == A::Equip)
	{
		TArray<FPrimaryAssetId> Choices;
		const auto* Row = Candidate->HeroTable->FindRow<FWSFHeroTableRow>(Focus.HeroRowName, TEXT("Sandbox"));
		if (!Row) { return Reject(TEXT("武将模板失效")); }
		// 原始模板的技能可随时换回。剧本额外技能按资产配置顺序加入，最后一项是空槽。
		for (const auto& Link : Row->InitialSkills)
		{
			if (const auto* Asset = Link.LoadSynchronous()) { Choices.AddUnique(Asset->GetPrimaryAssetId()); }
		}
		for (const auto& Asset : Candidate->ExtraSkills)
		{
			if (Asset) { Choices.AddUnique(Asset->GetPrimaryAssetId()); }
		}
		if (Choices.IsEmpty()) { return Reject(TEXT("没有候选技能")); }
		Choices.AddDefaulted();
		auto& Slots = Candidate->Heroes[HeroIndex].EquippedSkillIds;
		Slots.Reset();
		for (const auto& Asset : Focus.Skills) { Slots.Add(Asset ? Asset->GetPrimaryAssetId() : FPrimaryAssetId()); }
		if (Slots.IsEmpty()) { Slots.AddDefaulted(); }
		if (!Slots.IsValidIndex(Slot)) { return Reject(TEXT("请选择有效技能槽")); }
		Slots[Slot] = Choices[(Choices.IndexOfByKey(Slots[Slot]) + 1) % Choices.Num()];
	}
	else if (Action == A::Troop || Action == A::More || Action == A::Fewer)
	{
		if (!Squads.IsValidIndex(TargetIndex) || Squads[TargetIndex].FactionId == Sim.GetLeftFactionId())
		{
			return Reject(TEXT("请选择敌队"));
		}
		const auto& Target = Squads[TargetIndex];
		const int32 Number = Target.SquadId.GetIndex();
		if (Action == A::Troop)
		{
			const auto Choices = Scene->GetTroopNames();
			if (Choices.IsEmpty()) { return Reject(TEXT("没有候选兵种")); }
			const FName Name = Choices[(Choices.IndexOfByKey(Target.TroopRowName) + 1) % Choices.Num()];
			if (Target.SquadId == Scene->GetPrimarySquad()) { Options.TroopRow = Name; }
			else { Options.SquadTroops.Add(Number, Name); }
		}
		else
		{
			const int32 Count = Target.InitialCount + (Action == A::More ? 1 : -1);
			if (Count < 1) { return Reject(TEXT("至少保留一名成员")); }
			if (Target.SquadId == Scene->GetPrimarySquad()) { Options.PrimarySquadSize = Count; }
			else { Options.SquadSizes.Add(Number, Count); }
		}
	}

	TStrongObjectPtr<UWSFBattleScenarioAsset> Previous(Scene->Preset.Get());
	Scene->Preset = Candidate;
	if (!Scene->RestartScenario(Options))
	{
		Scene->Preset = Previous.Get();
		return Reject(Scene->LastMessage);
	}
	if (bRestore || NextHero == INDEX_NONE) { SelectFirst(); }
	else
	{
		HeroIndex = NextHero;
		if (Action != A::Equip && Action != A::Retry && Action != A::Troop && Action != A::More && Action != A::Fewer) { Slot = 0; }
	}
	return true;
}
