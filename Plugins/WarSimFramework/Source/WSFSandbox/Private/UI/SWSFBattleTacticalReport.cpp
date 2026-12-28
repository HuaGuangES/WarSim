// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Simulation/WSFBattleRoster.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Styling/CoreStyle.h"
#include "UI/WSFTacticalOverlayColors.h"
#include "WSFBattleResult.h"
#include "WSFBattleWorldSubsystem.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFBattleTacticalReport.cpp
 * @brief 各军团按句柄归集伤亡与溃散。顶部兵力和战报读取同一统计口径，结算明细由逻辑步通知生成。
 */

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildSettlementPanel()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	auto MakeColumn = [this](bool bLeft)
	{
		return SNew(STextBlock)
			.Text_Lambda([this, bLeft]() { return bLeft ? LeftReport : RightReport; })
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
			.ColorAndOpacity(WSFSandboxUIColors::TextParchment)
			.AutoWrapText(true);
	};
	return SNew(SBorder)
		.Visibility(this, &SWSFBattleTacticalOverlay::GetSettlementVisibility)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(FLinearColor(0.020f, 0.024f, 0.036f, 0.94f))
		.Padding(FMargin(32.0f, 24.0f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			.Padding(0.0f, 0.0f, 0.0f, 12.0f)
			[
				SNew(STextBlock)
				.Text(this, &SWSFBattleTacticalOverlay::GetSettlementHeadlineText)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
				.ColorAndOpacity(this, &SWSFBattleTacticalOverlay::GetSettlementHeadlineColor)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			.Padding(0.0f, 0.0f, 0.0f, 20.0f)
			[
				SNew(STextBlock)
				.Text(this, &SWSFBattleTacticalOverlay::GetSettlementDetailsText)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
				.ColorAndOpacity(WSFSandboxUIColors::TextParchment)
				.Justification(ETextJustify::Center)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return EventReport; })
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
				.ColorAndOpacity(WSFSandboxUIColors::TextGold)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0, 12)
			[
				SNew(SBox)
				.WidthOverride(670.f)
				.MaxDesiredHeight(215.f)
				[
					SAssignNew(ReportScroll, SScrollBox)
					+ SScrollBox::Slot()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().Padding(6, 0)[ MakeColumn(true) ]
						+ SHorizontalBox::Slot().Padding(6, 0)[ MakeColumn(false) ]
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				MakeStyledActionButton(
					FText::FromString(TEXT("【再来一局】")),
					FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickRestartScenario),
					FSlateColor(WSFSandboxUIColors::BtnWarDrumCrimson),
					FVector2D(168.0f, 42.0f), 13, /*bRequiresEdit=*/false)
			]
		];
}

namespace WSFSandboxOutcome
{
	/** 士兵按去向互斥统计。溃散记录的是军团数，不能再次从存留人数中扣除。 */
	struct FSide
	{
		int32 Surviving = 0;
		int32 Killed = 0;
		int32 Captured = 0;
		int32 RoutedSquads = 0;
	};

	/** 结算快照按军团句柄关联，找不到归属的记录不能直接算到敌方。 */
	struct FSummary
	{
		FSide Left;
		FSide Right;

		explicit FSummary(const FWSFBattleSimulation& Sim, FString* LeftRows = nullptr, FString* RightRows = nullptr)
		{
			// 仿真按军团顺序生成战报。常规刷新只需一次线性扫描，不在 Slate 属性求值时重建哈希表。
			const auto& Squads = Sim.GetSquads();
			const auto& Outcomes = Sim.GetSettlementResult().SquadOutcomes;
			for (int32 Index = 0; Index < Outcomes.Num(); ++Index)
			{
				const auto& Outcome = Outcomes[Index];
				const auto* Squad = Squads.IsValidIndex(Index) && Squads[Index].SquadId == Outcome.SquadId
					? &Squads[Index]
					: Squads.FindByPredicate([&Outcome](const FWSFSquadRuntime& Item)
					{
						return Item.SquadId == Outcome.SquadId;
					});
				if (!Squad || (Squad->FactionId != Sim.GetLeftFactionId() && Squad->FactionId != Sim.GetRightFactionId()))
				{
					continue;
				}
				FSide& Side = Squad->FactionId == Sim.GetLeftFactionId() ? Left : Right;
				Side.Surviving += Outcome.SurvivingCount;
				Side.Killed += Outcome.KilledCount;
				Side.Captured += Outcome.CapturedCount;
				Side.RoutedSquads += Outcome.bRouted ? 1 : 0;
				if (auto* Rows = Squad->FactionId == Sim.GetLeftFactionId() ? LeftRows : RightRows)
				{
					const FString Name = Squad->DisplayName.IsEmpty() ? Squad->TroopRowName.ToString() : Squad->DisplayName.ToString();
					Rows->Appendf(TEXT("\n#%d %s　存%d  亡%d  俘%d  士气%.0f%s"),
						Outcome.SquadId.GetIndex(), *Name, Outcome.SurvivingCount, Outcome.KilledCount,
						Outcome.CapturedCount, Squad->CurrentMorale, Outcome.bRouted ? TEXT(" · 溃") : TEXT(""));
				}
			}
		}
	};

	/** 结算前沿用战场存活口径，结算后顶部人数和兵力条均显示扣除俘虏后的存留人数。 */
	static int32 Count(const FWSFBattleSimulation& Sim, FWSFFactionId Id)
	{
		if (Sim.GetPhase() == EWSFBattlePhase::Settlement)
		{
			const FSummary Summary(Sim);
			return Id == Sim.GetLeftFactionId() ? Summary.Left.Surviving : Summary.Right.Surviving;
		}
		return Sim.GetTotalAliveSoldiers(Id);
	}
}

FText SWSFBattleTacticalOverlay::GetLeftTroopCountText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("我军 0"));
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	return FText::FromString(FString::Printf(TEXT("我军 %d"), WSFSandboxOutcome::Count(Sim, Sim.GetLeftFactionId())));
}

FText SWSFBattleTacticalOverlay::GetRightTroopCountText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("0 敌军"));
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	return FText::FromString(FString::Printf(TEXT("%d 敌军"), WSFSandboxOutcome::Count(Sim, Sim.GetRightFactionId())));
}

TOptional<float> SWSFBattleTacticalOverlay::GetLeftTroopBalanceRatio() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return 0.5f;
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const int32 LeftAlive = WSFSandboxOutcome::Count(Sim, Sim.GetLeftFactionId());
	const int32 RightAlive = WSFSandboxOutcome::Count(Sim, Sim.GetRightFactionId());
	const int32 Total = LeftAlive + RightAlive;
	return (Total > 0) ? (static_cast<float>(LeftAlive) / static_cast<float>(Total)) : 0.5f;
}

FText SWSFBattleTacticalOverlay::GetSettlementHeadlineText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("战役结束"));
	}

	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleResult& Res = Sim.GetSettlementResult();
	if (Res.EndReason == EWSFBattleEndReason::MutualDefeat)
	{
		return FText::FromString(TEXT("【两败俱伤 · 双方溃败】"));
	}
	if (Res.EndReason == EWSFBattleEndReason::Timeout)
	{
		return FText::FromString(TEXT("【时限已至 · 势均力敌】"));
	}
	if (!Res.WinnerFactionId.IsValid())
	{
		return FText::FromString(TEXT("【战役结束】"));
	}
	if (Res.WinnerFactionId == Sim.GetLeftFactionId())
	{
		return FText::FromString(TEXT("【大获全胜 · 破敌凯旋】"));
	}
	return FText::FromString(TEXT("【兵败受挫 · 重整旗鼓】"));
}

FSlateColor SWSFBattleTacticalOverlay::GetSettlementHeadlineColor() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive())
	{
		const FWSFBattleSimulation& Sim = Sub->GetSimulation();
		const FWSFBattleResult& Res = Sim.GetSettlementResult();
		if (!Res.bIsDrawTimeout && Res.WinnerFactionId == Sim.GetLeftFactionId())
		{
			return FSlateColor(WSFSandboxUIColors::TextGold);
		}
		if (!Res.bIsDrawTimeout && Res.WinnerFactionId == Sim.GetRightFactionId())
		{
			return FSlateColor(FLinearColor(1.0f, 0.36f, 0.28f, 1.0f));
		}
	}
	return FSlateColor(WSFSandboxUIColors::TextParchment);
}

void SWSFBattleTacticalOverlay::ObserveBattleStep()
{
	const auto* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive()) { return; }
	const auto& Sim = Sub->GetSimulation();
	if (ReportSession != Sub->GetSessionRevision())
	{
		ReportSession = Sub->GetSessionRevision();
		bRecordedLoss = false;
		bRecordedRout = false;
		bRecordedPursuit = false;
		Milestones.Reset();
		LeftReport = FText::GetEmpty();
		RightReport = FText::GetEmpty();
		EventReport = FText::GetEmpty();
	}
	const auto Phase = Sim.GetPhase();
	if (Phase == EWSFBattlePhase::PreBattleDeployment) { return; }

	// 撤离同样会减少在场人数，故只记录“减员”，人数去向以最终战报为准。
	auto Record = [&](const TCHAR* Event)
	{
		if (!Milestones.IsEmpty()) { Milestones += TEXT("　·　"); }
		Milestones.Appendf(TEXT("%.1f 秒 %s"), Sim.GetElapsedCombatSeconds(), Event);
	};
	if (!bRecordedLoss || !bRecordedRout)
	{
		bool bLoss = false;
		bool bRout = false;
		for (const auto& Squad : Sim.GetSquads())
		{
			bLoss |= Squad.AliveCount < Squad.InitialCount;
			bRout |= Squad.bIsRouting;
		}
		if (bLoss && !bRecordedLoss)
		{
			Record(TEXT("首次减员"));
			bRecordedLoss = true;
		}
		if (bRout && !bRecordedRout)
		{
			Record(TEXT("首团溃退"));
			bRecordedRout = true;
		}
	}
	if (Phase == EWSFBattlePhase::Pursuit && !bRecordedPursuit)
	{
		Record(TEXT("开始追击"));
		bRecordedPursuit = true;
	}
	if (Phase != EWSFBattlePhase::Settlement) { return; }
	FString Left;
	FString Right;
	const WSFSandboxOutcome::FSummary Summary(Sim, &Left, &Right);
	LeftReport = FText::FromString(FString::Printf(TEXT("我军　损失 %d 人"), Summary.Left.Killed + Summary.Left.Captured) + Left);
	RightReport = FText::FromString(FString::Printf(TEXT("敌军　损失 %d 人"), Summary.Right.Killed + Summary.Right.Captured) + Right);
	const TCHAR* Reason = TEXT("战斗结束");
	switch (Sim.GetSettlementResult().EndReason)
	{
	case EWSFBattleEndReason::Rout:
		Reason = TEXT("溃败");
		break;
	case EWSFBattleEndReason::Elimination:
		Reason = TEXT("全灭");
		break;
	case EWSFBattleEndReason::PursuitEnded:
		Reason = TEXT("追击结束");
		break;
	case EWSFBattleEndReason::Timeout:
		Reason = TEXT("时限已至");
		break;
	case EWSFBattleEndReason::MutualDefeat:
		Reason = TEXT("双方失去战力");
		break;
	default: break;
	}
	EventReport = FText::FromString(Milestones.IsEmpty() ? FString(Reason) : Milestones + TEXT("　·　") + Reason);
	if (ReportScroll) { ReportScroll->ScrollToStart(); }
}

FText SWSFBattleTacticalOverlay::GetSettlementDetailsText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::GetEmpty();
	}

	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleResult& Res = Sim.GetSettlementResult();
	const WSFSandboxOutcome::FSummary Summary(Sim);
	const auto& Left = Summary.Left;
	const auto& Right = Summary.Right;
	return FText::FromString(FString::Printf(
		TEXT("交战历时 %.1f 秒\n我军  存留 %d 人 | 阵亡 %d 人 | 被俘 %d 人 | 溃散 %d 队\n")
		TEXT("敌军  存留 %d 人 | 阵亡 %d 人 | 被俘 %d 人 | 溃散 %d 队"),
		Res.ElapsedBattleSeconds,
		Left.Surviving, Left.Killed, Left.Captured, Left.RoutedSquads,
		Right.Surviving, Right.Killed, Right.Captured, Right.RoutedSquads));
}
