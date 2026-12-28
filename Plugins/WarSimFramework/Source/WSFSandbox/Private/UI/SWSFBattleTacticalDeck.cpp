// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Engine/World.h"
#include "Simulation/WSFBattleRoster.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Styling/CoreStyle.h"
#include "UI/WSFBattleSandboxMode.h"
#include "UI/WSFTacticalOverlayColors.h"
#include "WSFBattleWorldSubsystem.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFBattleTacticalDeck.cpp
 * @brief 底部布阵、军令与技能按钮。权限或槽位变化时重建按钮，冷却和瞄准状态按当前战局读取。
 */

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildBottomCommanderDeck()
{
	return SNew(SVerticalBox)
		.Visibility(EVisibility::SelfHitTestInvisible)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BuildPreBattleDeck()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BuildCombatDeck()
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildPreBattleDeck()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	const auto MakeFormationButton = [this](const TCHAR* Label, EWSFFormationType Formation)
	{
		return MakeStyledActionButton(
			FText::FromString(Label),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSetFormation, Formation),
			TAttribute<FSlateColor>::CreateSP(this, &SWSFBattleTacticalOverlay::GetFormationButtonTint, Formation),
			FVector2D(92.0f, 36.0f), 11);
	};

	return SNew(SBorder)
		.Visibility(this, &SWSFBattleTacticalOverlay::GetPreBattleDeckVisibility)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
		.Padding(FMargin(16.0f, 10.0f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 6.0f)
			[
				SNew(STextBlock)
				.Text(this, &SWSFBattleTacticalOverlay::GetSelectedSquadLabel)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
				.ColorAndOpacity(WSFSandboxUIColors::TextGold)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				// 选中军团的阵型预设。
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					MakeFormationButton(TEXT("严整方阵"), EWSFFormationType::CloseLine)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
				[
					MakeFormationButton(TEXT("锋矢冲阵"), EWSFFormationType::ChargeWedge)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f, 14.0f, 0.0f)
				[
					MakeFormationButton(TEXT("散开疏阵"), EWSFFormationType::LooseSkirmish)
				]

				// 战前可用的军师技。
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f, 16.0f, 0.0f)
				[
					SAssignNew(PreBattleSkillsContainer, SHorizontalBox)
				]

				// 擂鼓开战。
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("【擂鼓开战】")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickStartCombat),
						FSlateColor(WSFSandboxUIColors::BtnWarDrumCrimson),
						FVector2D(156.0f, 42.0f), 13)
				]
			]
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildCombatDeck()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	auto MakeDrumBtn = [this](const TCHAR* Title, EWSFMacroCommandType CmdType) -> TSharedRef<SWidget>
	{
		return MakeStyledActionButton(
			FText::FromString(Title),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickMacroCommand, CmdType),
			TAttribute<FSlateColor>::CreateSP(this, &SWSFBattleTacticalOverlay::GetMacroCommandButtonTint, CmdType),
			FVector2D(92.0f, 36.0f), 11);
	};

	return SNew(SBorder)
		.Visibility(this, &SWSFBattleTacticalOverlay::GetCombatDeckVisibility)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
		.Padding(FMargin(16.0f, 10.0f))
		[
			SNew(SVerticalBox)

			// 战鼓冷却与六种宏观军令。
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 8.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(this, &SWSFBattleTacticalOverlay::GetDrumCooldownText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
					.ColorAndOpacity(WSFSandboxUIColors::TextGold)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("驻定死守"), EWSFMacroCommandType::HoldAndBrace) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("全军推进"), EWSFMacroCommandType::AdvanceAndEngage) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("击鼓猛进"), EWSFMacroCommandType::AllOutCharge) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("两翼迂回"), EWSFMacroCommandType::FlankManeuver) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("武将出击"), EWSFMacroCommandType::HeroSoloAssault) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("鸣金收兵"), EWSFMacroCommandType::SoundRetreat) ]
			]

			// 武将技的实际瞄准倍率取自战斗规则，暂停时仍可确认落点。
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("武将技　点击瞄准 · 左键施放 · 右键取消")))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
					.ColorAndOpacity(WSFSandboxUIColors::TextMuted)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SAssignNew(CombatSkillsContainer, SHorizontalBox)
				]
			]
		];
}

FText SWSFBattleTacticalOverlay::GetSkillLabel(FWSFHeroId HeroId, int32 SlotIndex, bool bPreBattle) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::GetEmpty();
	}

	for (const FWSFHeroBattleRuntime& Hero : Sub->GetSimulation().GetHeroes())
	{
		if (Hero.HeroId != HeroId || !Hero.Skills.IsValidIndex(SlotIndex) || !Hero.Skills[SlotIndex])
		{
			continue;
		}
		const FText HeroName = Hero.DisplayName.IsEmpty() ? FText::FromName(Hero.HeroRowName) : Hero.DisplayName;
		const FText& Name = Hero.Skills[SlotIndex]->DisplayName;
		const FText SkillName = Name.IsEmpty() ? FText::FromString(bPreBattle ? TEXT("军师奇策") : TEXT("武将战法")) : Name;
		if (bPreBattle)
		{
			return FText::Format(FText::FromString(TEXT("军师技·{0} ({1})")), SkillName, HeroName);
		}
		if (Hero.SkillCooldownRemaining.IsValidIndex(SlotIndex) && Hero.SkillCooldownRemaining[SlotIndex] > 0.05f)
		{
			return FText::FromString(FString::Printf(TEXT("%s·%s (%.1fs)"),
				*HeroName.ToString(), *SkillName.ToString(), Hero.SkillCooldownRemaining[SlotIndex]));
		}
		return FText::Format(FText::FromString(TEXT("{0}·【{1}】")), HeroName, SkillName);
	}
	return FText::GetEmpty();
}

FSlateColor SWSFBattleTacticalOverlay::GetSkillButtonTint(FWSFHeroId HeroId, int32 SlotIndex, bool bPreBattle) const
{
	// 瞄准状态优先。只有可施放的技能按阶段区分颜色，冷却中和失效槽位共用禁用底色。
	const auto* Player = GetBattlePlayerController();
	if (Player && Player->IsSkillAiming() && Player->GetAimingHeroId() == HeroId && Player->GetAimingSkillSlotIndex() == SlotIndex)
	{
		return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
	}
	const auto* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().CanCastHeroSkill(HeroId, SlotIndex))
	{
		return FSlateColor(bPreBattle ? WSFSandboxUIColors::BtnStratagemAzure : WSFSandboxUIColors::BtnSkillReady);
	}
	return FSlateColor(WSFSandboxUIColors::BtnSkillCooldown);
}

void SWSFBattleTacticalOverlay::RefreshDynamicSkillButtonsIfNeeded()
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const EWSFBattlePhase Phase = Sim.GetPhase();
	const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();

	const auto* Mode = BattleSubsystem->GetWorld()->GetAuthGameMode<AWSFBattleSandboxMode>();
	const FWSFHeroId Selected = Mode ? Mode->SelectedHero() : FWSFHeroId();
	uint64 Signature = static_cast<uint64>(Phase) * 1099511628211ULL + BattleSubsystem->GetSessionRevision();
	for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
	{
		if (Hero.FactionId == LeftFaction && (!Selected.IsValid() || Hero.HeroId == Selected))
		{
			Signature ^= static_cast<uint64>(GetTypeHash(Hero.HeroId)) * 1469598103934665603ULL;
			Signature ^= static_cast<uint64>(GetTypeHash(Hero.HeroRowName)) * 1099511628211ULL;
			Signature ^= static_cast<uint64>(Hero.Skills.Num() + 17) * 16777619ULL;
			for (const TObjectPtr<UWSFSkillDataAsset>& SkillPtr : Hero.Skills)
			{
				// 槽位换序或规则热改时同步刷新按钮，重复技能不能互相抵消。
				Signature = (Signature ^ PointerHash(SkillPtr.Get())) * 1099511628211ULL;
				if (SkillPtr)
				{
					Signature = (Signature ^ static_cast<uint64>(Sim.IsSkillAllowedInPhase(*SkillPtr, Phase))) * 1099511628211ULL;
				}
			}
		}
	}

	if (Signature == CachedSkillListSignature && Phase == CachedSkillPhase)
	{
		return;
	}

	CachedSkillListSignature = Signature;
	CachedSkillPhase = Phase;

	// 两个按钮区沿用同一遍历顺序。委托只携带武将句柄、槽号和阶段，不持有会话内的数组地址。
	const auto Rebuild = [this, &Sim, LeftFaction, Selected](const TSharedPtr<SHorizontalBox>& Container, EWSFBattlePhase DeckPhase)
	{
		if (!Container)
		{
			return;
		}
		const bool bPreBattle = DeckPhase == EWSFBattlePhase::PreBattleDeployment;
		const FVector2D ButtonSize = bPreBattle ? FVector2D(138.0f, 36.0f) : FVector2D(142.0f, 34.0f);
		Container->ClearChildren();
		for (const auto& Hero : Sim.GetHeroes())
		{
			if (Hero.FactionId != LeftFaction || (Selected.IsValid() && Hero.HeroId != Selected))
			{
				continue;
			}
			for (int32 Slot = 0; Slot < Hero.Skills.Num(); ++Slot)
			{
				const auto* Skill = Hero.Skills[Slot].Get();
				if (!Skill || !Sim.IsSkillAllowedInPhase(*Skill, DeckPhase))
				{
					continue;
				}
				Container->AddSlot().AutoWidth().Padding(3.0f, 0.0f)
				[
					MakeStyledActionButton(
						TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetSkillLabel, Hero.HeroId, Slot, bPreBattle),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickHeroSkill, Hero.HeroId, Slot),
						TAttribute<FSlateColor>::CreateSP(this, &SWSFBattleTacticalOverlay::GetSkillButtonTint, Hero.HeroId, Slot, bPreBattle),
						ButtonSize, 10)
				];
			}
		}
	};
	Rebuild(PreBattleSkillsContainer, EWSFBattlePhase::PreBattleDeployment);
	Rebuild(CombatSkillsContainer, EWSFBattlePhase::CombatActive);
}
