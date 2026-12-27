// Copyright WarSim Team. All Rights Reserved.

#include "Behavior/WSFTactic.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Tags/WSFUnitTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTactic)

/**
 * @file WSFTactic.cpp
 * @brief 使用同一次采样裁决策略和阶段，固定步计时，不按单位数量或显示帧率重复推进。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool UWSFTactic::Validate(FString& OutError) const
{
	if (!Discipline.Validate(OutError))
	{
		return false;
	}
	const auto Invalid = [](const FWSFTacticFilter& Filter)
	{
		const auto Bad = [](const FWSFTacticCondition& Item)
		{
			return Item.Fact > EWSFTacticFact::OutsideRatio || !FMath::IsFinite(Item.Threshold)
				|| Item.Threshold < 0.0f || (((Item.Fact >= EWSFTacticFact::TargetRatio && Item.Fact <= EWSFTacticFact::LeaderInMelee)
					|| Item.Fact == EWSFTacticFact::OutsideRatio) && Item.Threshold > 1.0f);
		};
		return Filter.All.ContainsByPredicate(Bad) || Filter.Any.ContainsByPredicate(Bad);
	};
	if (Name.IsNone() || Stages.IsEmpty() || MinimumFrames < 0 || Invalid(Enter) || Invalid(Sustain))
	{
		OutError = TEXT("策略未命名、缺少入口阶段或选择条件无效");
		return false;
	}
	TSet<FName> Names;
	for (const auto& Step : Stages)
	{
		if (Step.Name.IsNone() || Names.Contains(Step.Name) || Step.Rules.IsEmpty() || Step.SupportLimit < 0)
		{
			OutError = FString::Printf(TEXT("策略 %s 的阶段为空、重名、缺少规则或支援人数无效"), *Name.ToString());
			return false;
		}
		Names.Add(Step.Name);
		if (!UWSFBehaviorProfile::ValidateRules(Step.Rules, OutError))
		{
			return false;
		}
		for (const auto& Edge : Step.Transitions)
		{
			if (Edge.MinimumFrames < 0 || Invalid(Edge.When) || Edge.Next == Step.Name
				|| !Stages.ContainsByPredicate([&](const auto& Item) { return Item.Name == Edge.Next; }))
			{
				OutError = FString::Printf(TEXT("策略 %s 阶段 %s 的出口无效"), *Name.ToString(), *Step.Name.ToString());
				return false;
			}
		}
	}
	OutError.Reset();
	return true;
}

float FWSFTacticFacts::Read(EWSFTacticFact Fact) const
{
	const float Count = static_cast<float>(FMath::Max(1, Alive));
	switch (Fact)
	{
	case EWSFTacticFact::Outside:       return Outside;
	case EWSFTacticFact::OutsideRatio:  return Alive > 0 ? static_cast<float>(Outside) / Alive : 0.0f;
	case EWSFTacticFact::Shooters:      return Shooters;
	case EWSFTacticFact::Avoiding:      return Avoiding;
	case EWSFTacticFact::Alive:         return Alive;
	case EWSFTacticFact::Targets:       return Targets;
	case EWSFTacticFact::Contacts:      return Contacts;
	case EWSFTacticFact::LeftContacts:  return LeftContacts;
	case EWSFTacticFact::RightContacts: return RightContacts;
	case EWSFTacticFact::Incoming:      return Incoming;
	case EWSFTacticFact::Charging:      return Charging;
	case EWSFTacticFact::Staggered:     return Staggered;
	case EWSFTacticFact::TargetRatio:   return Targets / Count;
	case EWSFTacticFact::ContactRatio:  return Contacts / Count;
	case EWSFTacticFact::FormedRatio:   return Formed / Count;
	case EWSFTacticFact::ReadyRatio:    return Ready / Count;
	case EWSFTacticFact::MoraleRatio:   return MoraleRatio;
	case EWSFTacticFact::LeaderActive:  return bLeaderActive ? 1.0f : 0.0f;
	case EWSFTacticFact::LeaderInMelee: return bLeaderInMelee ? 1.0f : 0.0f;
	default:                            return 0.0f;
	}
}

bool FWSFTacticStatus::Update(const UWSFBehaviorProfile& Profile, const FWSFCapabilitySet& Capabilities, int64 Frame, bool bAdvance)
{
	const auto Pass = [this](const FWSFTacticCondition& Condition)
	{
		const float Value = Facts.Read(Condition.Fact);
		return Condition.bBelow ? Value < Condition.Threshold : Value >= Condition.Threshold;
	};
	const auto Matches = [&](const FWSFTacticFilter& Filter)
	{
		for (const auto& Condition : Filter.All)
		{
			if (!Pass(Condition))
			{
				return false;
			}
		}
		return Filter.Any.IsEmpty() || Filter.Any.ContainsByPredicate(Pass);
	};
	const auto& Choices = Profile.Tactics;
	const auto Allowed = [&](int32 Index)
	{
		if (!Choices.IsValidIndex(Index) || !Choices[Index] || Choices[Index]->Stages.IsEmpty())
		{
			return false;
		}
		for (const FGameplayTag& Tag : Choices[Index]->RequiredCapabilities)
		{
			if (!Capabilities.IsEnabled(Tag)
				|| (Tag == WSFTags::Capability::MovingFire && !Capabilities.IsEnabled(WSFTags::Capability::Ranged)))
			{
				return false;
			}
		}
		return Facts.Alive > 0 && !(bStationary && Choices[Index]->bRequiresMovement);
	};

	// 先检查原策略的维持门槛。最短承诺期只能挡住同级或更低的候选，授权变化立即生效。
	int32 Best = INDEX_NONE;
	bool bHolding = false;
	if (Allowed(StrategyIndex) && Choices[StrategyIndex]->Stages.IsValidIndex(StageIndex))
	{
		const auto& Current = *Choices[StrategyIndex];
		bHolding = Frame - SinceFrame < Current.MinimumFrames;
		if (bHolding || Matches(Current.Sustain.IsEmpty() ? Current.Enter : Current.Sustain))
		{
			Best = StrategyIndex;
		}
	}
	for (int32 Index = 0; Index < Choices.Num(); ++Index)
	{
		if (!Allowed(Index))
		{
			continue;
		}
		const auto& Candidate = *Choices[Index];
		if (Best != INDEX_NONE && (Candidate.Priority < Choices[Best]->Priority
			|| (Candidate.Priority == Choices[Best]->Priority && (bHolding || Index >= Best))))
		{
			continue;
		}
		// 现行策略只按维持条件续任。若它刚刚失效，本次不能再靠入口条件立即抢回原位。
		if (Index != StrategyIndex && Matches(Candidate.Enter))
		{
			Best = Index;
			bHolding = false;
		}
	}

	if (Best != StrategyIndex)
	{
		StrategyIndex = Best;
		StageIndex = Best == INDEX_NONE ? INDEX_NONE : 0;
		Strategy = Best == INDEX_NONE ? NAME_None : Choices[Best]->Name;
		Stage = Best == INDEX_NONE ? NAME_None : Choices[Best]->Stages[0].Name;
		EntryFacts = Facts;
		SinceFrame = StageFrame = Frame;
		return true;
	}
	if (Best == INDEX_NONE || !bAdvance)
	{
		return false;
	}

	// 一次决策至多跨越一条边。即使两个阶段的条件同时成立也不会在本步来回跳转。
	const auto& Stages = Choices[Best]->Stages;
	for (const auto& Edge : Stages[StageIndex].Transitions)
	{
		if (Frame - StageFrame >= Edge.MinimumFrames && Matches(Edge.When))
		{
			const int32 Next = Stages.IndexOfByPredicate([&](const auto& Item) { return Item.Name == Edge.Next; });
			if (Next != INDEX_NONE)
			{
				StageIndex = Next;
				Stage = Edge.Next;
				StageFrame = Frame;
				return true;
			}
		}
	}
	return false;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
