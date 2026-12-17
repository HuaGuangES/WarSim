// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFMarchSandbox.h"

#include "UI/WSFMarchReadout.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"

/**
 * @file WSFMarchSandboxHUD.cpp
 * @brief 绘制场景当前的表行、活动门、采样和路线。显示与交互都使用实际战局坐标。
 */
namespace WSFMarchUI
{
	static const FLinearColor Ink(0.009f, 0.024f, 0.037f);
	static const FLinearColor Tile(0.028f, 0.066f, 0.092f);
	static const FLinearColor Muted(0.47f, 0.66f, 0.73f);
	static const FLinearColor Paper(0.92f, 0.95f, 0.89f);
	static const FLinearColor Jade(0.19f, 0.91f, 0.64f);
	static const FLinearColor Gold(1.0f, 0.69f, 0.20f);
	static const FLinearColor Coral(1.0f, 0.29f, 0.17f);
}

void AWSFMarchSandboxHUD::Label(const FString& Text, float X, float Y, float Height, FLinearColor Tint, bool bCenter, float MaxWidth)
{
	auto* Font = GEngine->GetMediumFont();
	float Width = 0, Line = 0;
	GetTextSize(Text, Width, Line, Font);
	const float Ratio = Height / FMath::Max(1.0f, Line);
	const float Factor = MaxWidth > 0 && Width > 0 ? FMath::Min(Ratio, MaxWidth / Width) : Ratio;
	DrawText(Text, Tint, X - (bCenter ? Width * Factor * 0.5f : 0), Y - Line * Factor * 0.5f, Font, Factor);
}

void AWSFMarchSandboxHUD::DrawField(const WSFMarchSandbox::FReadout& Lab, bool bFlow)
{
	using namespace WSFMarchUI;
	const auto& Field = Lab.Field;
	const auto& View = Lab.Navigation;
	auto Screen = [&](FVector2f P)
	{
		return FVector2D(Project(FVector(P.X, P.Y, Field.SampleGroundHeight(P) + 8)));
	};
	auto Line = [this](FVector2D A, FVector2D B, FLinearColor Color, float Width)
	{
		DrawLine(A.X, A.Y, B.X, B.Y, Color, Width * Scale);
	};
	auto Ring = [&](FVector2f Center, float Radius, FLinearColor Color)
	{
		FVector2D Last = Screen(Center + FVector2f(Radius, 0));
		for (int32 I = 1; I <= 24; ++I)
		{
			const float Angle = I * UE_TWO_PI / 24;
			const auto Next = Screen(Center + Radius * FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)));
			Line(Last, Next, Color, 2);
			Last = Next;
		}
	};

	if (bFlow)
	{
		using namespace WSFSandboxNavigation;
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				const auto Center = Field.CellToWorldCenter(X, Y);
				const auto P = Screen(Center);
				if (P.X < 0 || P.X > Canvas->SizeX || P.Y < 80 * Scale || P.Y > Canvas->SizeY - 142 * Scale)
				{
					continue;
				}
				const auto State = View.Sample(X, Y);
				if (State == ECellState::Unknown)
				{
					continue;
				}
				if (State != ECellState::Reachable)
				{
					const float R = 2.5f * Scale;
					DrawRect(State == ECellState::Blocked ? Coral : Gold, P.X - R, P.Y - R, 2 * R, 2 * R);
					continue;
				}
				// 全景只取隔格方向，净空与不可达格仍逐格标注。
				if ((X & 1) || (Y & 1))
				{
					continue;
				}
				const auto Dir = View.Flow.GetCellFlowVector(X, Y);
				const FVector2f Side(-Dir.Y, Dir.X);
				const auto Tip = Screen(Center + Dir * Field.CellSize * 0.48f);
				Line(Screen(Center - Dir * Field.CellSize * 0.42f), Tip, Ink, 1.2f);
				Line(Tip, Screen(Center + Side * Field.CellSize * 0.24f), Ink, 1.4f);
				Line(Tip, Screen(Center - Side * Field.CellSize * 0.24f), Ink, 1.4f);
			}
		}
	}

	if (!bFlow)
	{
		// 标记取自玩家实际能点到的格子，切换兵种、调节代价或缩放后不保留旧读数。
		auto TerrainLabel = [&](FVector2f Point, bool bSlope)
		{
			const FVector2D P = Screen(Point);
			if (P.Y < 102 * Scale || P.Y > Canvas->SizeY - 160 * Scale)
			{
				return;
			}
			const auto Cell = Field.WorldToCell(Point);
			if (!Field.IsValidCell(Cell))
			{
				return;
			}
			const FString Caption = bSlope
				? FString::Printf(TEXT("坡度 %.0f°"), Lab.SlopeDegrees(Point))
				: FString::Printf(TEXT("%s ×%.1f"), *Lab.GroundName(Cell), Lab.GroundCost(Cell));
			DrawRect(FLinearColor(0.018f, 0.045f, 0.049f, 0.83f), P.X - 45 * Scale, P.Y - 11 * Scale, 90 * Scale, 22 * Scale);
			Label(Caption, P.X, P.Y, 14 * Scale, Paper, true, 86 * Scale);
		};
		for (const auto& Sample : Lab.Scenario.GetActivePreset()->TerrainSamples)
		{
			TerrainLabel(FVector2f(Sample), false);
		}
		for (const auto& Sample : Lab.Scenario.GetActivePreset()->SlopeSamples)
		{
			TerrainLabel(FVector2f(Sample), true);
		}
	}

	if (View.March && !View.bPending)
	{
		for (const auto& Member : View.March->GetMembers())
		{
			if (bFlow || Member.bPushed || Member.IsBlocked())
			{
				Ring(Member.Position, View.Body.Radius, Member.IsBlocked() ? Coral : Member.bPushed ? Gold : Jade);
			}
		}
		View.VisitRoute([&](FVector2f A, FVector2f B)
		{
			const auto From = Screen(A);
			const auto To = Screen(B);
			Line(From, To, Ink, 4);
			Line(From, To, Jade, 2);
		});
		const auto Goal = View.March->GetGoal();
		Ring(Goal, Field.CellSize * 1.4f, Ink);
		Ring(Goal, Field.CellSize * 1.3f, Gold);
		Ring(Goal, Field.CellSize * 0.4f, Gold);
	}

	// 任何数量和朝向的门都使用场景返回的实际开口。点击标注与快捷键走同一命令。
	const auto& Gates = Lab.Scenario.GetGates();
	for (int32 I = 0; I < Gates.Num(); ++I)
	{
		const auto& Gate = Gates[I];
		const FVector2f Center(Gate.Center);
		const FVector2f Axis(Gate.Axis);
		const FVector2f Side = Axis * Gate.Width * 0.5f;
		const auto Color = Gate.bClosed ? Coral : Jade;
		Line(Screen(Center - Side), Screen(Center + Side), Color, 3);
		const auto P = Screen(Center - Side - Axis * Field.CellSize * 0.85f);
		if (P.Y < 97 * Scale || P.Y > Canvas->SizeY - 158 * Scale)
		{
			continue;
		}
		DrawRect(Ink, P.X - 51 * Scale, P.Y - 14 * Scale, 102 * Scale, 28 * Scale);
		const FName Id(*FString::Printf(TEXT("Gate%d"), I));
		AddHitBox(P - FVector2D(51, 14) * Scale, FVector2D(102, 28) * Scale, Id, true, 5);
		const FString Name = (I < 9 ? FString::Printf(TEXT("%d  "), I + 1) : FString())
			+ (Gate.Label.IsEmpty() ? Gate.Key.ToString() : Gate.Label.ToString());
		Label(Name + (Gate.bClosed ? TEXT("  关") : TEXT("  开")), P.X, P.Y, 16 * Scale, Color, true, 98 * Scale);
	}
}

void AWSFMarchSandboxHUD::DrawPanel(const WSFMarchSandbox::FReadout& Lab, bool bFlow)
{
	using namespace WSFMarchUI;
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;
	const float U = Scale;
	const auto& Scene = Lab.Scenario;
	const auto& View = Lab.Navigation;
	const auto& Options = Scene.Options;
	auto* Player = CastChecked<AWSFMarchSandboxController>(PlayerOwner);
	const auto Progress = Scene.GetMarchProgress(Scene.GetPrimarySquad());
	const auto& Preset = *Scene.GetActivePreset();
	DrawRect(Ink, 0, 0, W, 82 * U);
	DrawRect(Jade, 24 * U, 15 * U, 4 * U, 23 * U);
	Label(Preset.Title.IsEmpty() ? TEXT("行军实验") : Preset.Title.ToString(), 42 * U, 26 * U, 22 * U, Paper, false, 255 * U);
	Label(FString::Printf(TEXT("帧 %04lld     路线 %02d     到达 %d / %d     受阻 %d     推挤 %d 帧"),
		Lab.Battle.GetStepAccumulator().CurrentTickIndex, Scene.Revision, Progress.Arrived, Progress.Total,
		Progress.Stranded, Scene.PushFrames), W * 0.5f, 25 * U, 17 * U, Progress.Stranded ? Gold : Paper, true, 580 * U);
	Label(Player->GetFeedback(), W - 174 * U, 25 * U, 16 * U, Gold, true, 320 * U);

	// 每页四个兵种。翻页不触发部署，键盘轮换或外部改令时跟随当前选项。
	const auto Names = Scene.GetTroopNames();
	const int32 Selected = Names.IndexOfByKey(Scene.GetTroopName());
	PageCount = FMath::Max(1, FMath::DivideAndRoundUp(Names.Num(), 4));
	if (LastSelectedTroop != Scene.GetTroopName() || TroopPage >= PageCount)
	{
		LastSelectedTroop = Scene.GetTroopName();
		TroopPage = FMath::Max(Selected, 0) / 4;
	}
	const bool bPaged = PageCount > 1;
	if (bPaged)
	{
		auto PageButton = [&](FName Id, float Left, const TCHAR* Text)
		{
			AddHitBox(FVector2D(Left, 45) * U, FVector2D(26, 29) * U, Id, true, 10);
			DrawRect(Tile, Left * U, 45 * U, 26 * U, 29 * U);
			Label(Text, (Left + 13) * U, 59 * U, 16 * U, Jade, true);
		};
		PageButton(TEXT("PreviousPage"), 24, TEXT("<"));
		PageButton(TEXT("NextPage"), 302, TEXT(">"));
		Label(FString::Printf(TEXT("%d/%d"), TroopPage + 1, PageCount), 313 * U, 26 * U, 15 * U, Muted, true, 48 * U);
	}
	const int32 First = TroopPage * 4;
	const float ChoiceWidth = (bPaged ? 56 : 68) * U;
	for (int32 I = First; I < FMath::Min(First + 4, Names.Num()); ++I)
	{
		const bool bActive = I == Selected;
		const float X = (bPaged ? 55 : 24) * U + (I - First) * (ChoiceWidth + 6 * U);
		AddHitBox(FVector2D(X, 45 * U), FVector2D(ChoiceWidth, 29 * U), FName(*FString::Printf(TEXT("Troop%d"), I)), true, 10);
		DrawRect(bActive ? Jade : Tile, X, 45 * U, ChoiceWidth, 29 * U);
		Label(Lab.TroopLabel(Names[I]), X + ChoiceWidth * 0.5f, 59 * U, 16 * U, bActive ? Ink : Paper, true, ChoiceWidth - 4 * U);
	}

	const auto& Field = Lab.Field;
	if (View.March && !View.March->GetMembers().IsEmpty())
	{
		const auto& Lead = View.March->GetMembers()[0];
		const auto Current = Field.WorldToCell(Lead.Position);
		if (Field.IsValidCell(Current))
		{
			Label(FString::Printf(TEXT("1 号    %s ×%.1f     高 %.1f m     坡 %.0f°     速度 %.2f m/s"),
				*Lab.GroundName(Current), Lab.GroundCost(Current), Field.SampleGroundHeight(Lead.Position) * 0.01f,
				Lab.SlopeDegrees(Lead.Position), Lead.ActualSpeed * 0.01f), W * 0.5f, 59 * U, 16 * U, Paper, true, 580 * U);
		}
	}
	if (!Preset.SlopeSamples.IsEmpty())
	{
		const FVector2f Probe(Preset.SlopeSamples[0]);
		const bool bClimb = Lab.CanClimb(Probe);
		Label(FString::Printf(TEXT("测点坡度 %.0f°    %s"), Lab.SlopeDegrees(Probe),
			bClimb ? TEXT("可爬坡") : TEXT("超出爬坡上限")), W - 174 * U, 59 * U, 16 * U, bClimb ? Jade : Coral, true, 320 * U);
	}

	const float Top = H - 142 * U;
	DrawRect(Ink, 0, Top, W, H - Top);
	DrawRect(Tile, 0, Top, W, 2 * U);
	const FString Legend = View.bPending ? TEXT("流场待刷新，仅显示禁行格")
		: View.March ? TEXT("箭头 集结流场    青线 槽位路线") : TEXT("箭头 交战流场");
	FString Hint = bFlow ? TEXT("F3    红格 禁行     黄格 无路     圆环 净空    ") + Legend
		: TEXT("点击场地改目标    ·    滚轮缩放    ·    金圈提示推挤    ·    点击门标记切换通行");
	FIntPoint Cell;
	float PointerX, PointerY;
	if (Player->GetMousePosition(PointerX, PointerY) && PointerY > 82 * U && PointerY < Top
		&& Player->ResolveCell(FVector2D(PointerX, PointerY), Cell))
	{
		using namespace WSFSandboxNavigation;
		const auto State = View.Sample(Cell.X, Cell.Y);
		const FString Cost = State == ECellState::Reachable
			? FString::Printf(TEXT("可达   积分 %.1f"), View.Flow.GetCellIntegrationCost(Cell.X, Cell.Y))
			: State == ECellState::Blocked ? TEXT("禁行") : State == ECellState::Unknown ? TEXT("等待流场") : TEXT("可站立，无路可达");
		Hint = FString::Printf(TEXT("格 (%d, %d)    %s ×%.1f    高 %.1f m    坡 %.0f°    %s    |    %s"),
			Cell.X, Cell.Y, *Lab.GroundName(Cell), Lab.GroundCost(Cell), Field.GetCell(Cell).BaseHeight * 0.01f,
			Lab.SlopeDegrees(Field.CellToWorldCenter(Cell.X, Cell.Y)), *Cost, bFlow ? *Legend : TEXT("滚轮缩放    金圈 推挤"));
	}
	Label(Hint, 24 * U, Top + 21 * U, 15 * U, Muted, false, W - 270 * U);
	Label(TEXT("切换兵种或参数会重新部署"), W - 226 * U, Top + 21 * U, 15 * U, Muted);

	const auto& Gates = Scene.GetGates();
	const int32 QuickGates = FMath::Min(Gates.Num(), 9);
	const int32 CostIndex = Preset.CostPaletteIndex;
	const bool bWithCost = View.Costs.PaletteTraversalCosts.IsValidIndex(CostIndex);
	const float Gap = 7 * U;
	const float Left = 22 * U;
	int32 Col = 0;
	using WSFMarchSandbox::EAction;
	auto Button = [&](EAction Action, int32 Row, const FString& Text, FLinearColor Tint, int32 Gate = INDEX_NONE)
	{
		const int32 Columns = Row == 0 ? 5 + QuickGates : 4 + !Gates.IsEmpty() + bWithCost;
		const float Width = (W - 2 * Left + Gap) / Columns - Gap;
		const float X = Left + Col++ * (Width + Gap);
		const float Y = Top + (40 + Row * 47) * U;
		const float Height = 39 * U;
		const bool bAccent = Action == EAction::March;
		const FName Id = Gate >= 0 ? FName(*FString::Printf(TEXT("Quick%d"), Gate))
			: FName(*FString::FromInt(1 + static_cast<int32>(Action)));
		AddHitBox(FVector2D(X, Y), FVector2D(Width, Height), Id, true, 10);
		float MouseX, MouseY;
		const bool bHover = PlayerOwner->GetMousePosition(MouseX, MouseY)
			&& MouseX >= X && MouseX < X + Width && MouseY >= Y && MouseY < Y + Height;
		DrawRect(bAccent ? Jade : bHover ? FLinearColor(0.07f, 0.15f, 0.19f) : Tile, X, Y, Width, Height);
		Label(Text, X + Width * 0.5f, Y + Height * 0.5f, 17 * U, bAccent ? Ink : Tint, true, Width - 8 * U);
	};

	const bool bArrived = Progress.Status == EWSFMarchStatus::Arrived && Player->AwaitingDestination();
	Button(EAction::March, 0, bArrived ? TEXT("已到达  请改目标")
		: Lab.Battle.IsBattlePaused() ? TEXT("空格  行军") : TEXT("空格  暂停"), Paper);
	for (int32 I = 0; I < QuickGates; ++I)
	{
		const auto& Gate = Gates[I];
		const FString Name = Gate.Label.IsEmpty() ? Gate.Key.ToString() : Gate.Label.ToString();
		Button(EAction::ToggleGate, 0, FString::Printf(TEXT("%d  %s%s"), I + 1,
			Gate.bClosed ? TEXT("开") : TEXT("关"), *Name), Paper, I);
	}
	Button(EAction::Flow, 0, bFlow ? TEXT("F3  隐藏流场") : TEXT("F3  查看流场"), bFlow ? Jade : Paper);
	Button(EAction::Step, 0, TEXT("N  单步"), bArrived ? Muted : Paper);
	Button(EAction::Speed, 0, FString::Printf(TEXT("V  %.1f 倍速"), Lab.Battle.GetUserBattleTimeScale()), Paper);
	Button(EAction::Reset, 0, TEXT("R  重置"), Gold);

	Col = 0;
	Button(EAction::Troop, 1, FString::Printf(TEXT("T  切换兵种  ·  %s"), *Lab.TroopLabel(Scene.GetTroopName())), Jade);
	Button(EAction::Radius, 1, FString::Printf(TEXT("B  半径 %.0f cm"), View.Body.Radius), Options.CollisionRadius >= 0 ? Gold : Paper);
	const FString Slope = View.Body.MaxClimbHeightDelta < 0 ? TEXT("S  爬坡不限")
		: FString::Printf(TEXT("S  爬坡上限 %.0f°"), FMath::RadiansToDegrees(FMath::Atan(View.Body.MaxClimbHeightDelta / Field.CellSize)));
	Button(EAction::Slope, 1, Slope, Options.MaxSlopeDegrees >= 0 ? Gold : Paper);
	if (!Gates.IsEmpty())
	{
		Button(EAction::Narrow, 1, FString::Printf(TEXT("W  门宽 %.1f m"), Gates[0].Width * 0.01f), Options.GateWidth >= 0 ? Gold : Paper);
	}
	if (bWithCost)
	{
		Button(EAction::Cost, 1, FString::Printf(TEXT("C  %s ×%.1f"), *Lab.TerrainName(CostIndex),
			View.Costs.PaletteTraversalCosts[CostIndex]), !Options.bUniformCost && Options.TerrainCost >= 0 ? Gold : Paper);
	}
	Button(EAction::Ground, 1, Options.bUniformCost ? TEXT("G  统一代价 ×1") : TEXT("G  地表代价开启"),
		Options.bUniformCost ? Gold : Paper);
	AddHitBox(FVector2D(0, 82 * U), FVector2D(W, Top - 82 * U), TEXT("Field"), true);
}

void AWSFMarchSandboxHUD::DrawHUD()
{
	using namespace WSFMarchUI;
	Super::DrawHUD();
	if (!Canvas)
	{
		return;
	}
	Scale = FMath::Min(Canvas->SizeX / 1280.0f, Canvas->SizeY / 720.0f);
	const auto* Player = Cast<AWSFMarchSandboxController>(PlayerOwner);
	const auto* Scene = Player ? Player->GetScenario() : nullptr;
	if (!Scene || !Scene->IsReady())
	{
		const FString Message = Scene ? Scene->LastMessage : TEXT("请放置唯一的战术场景入口");
		Label(Message + TEXT("    ·    R 重试"), Canvas->SizeX * 0.5f, 42 * Scale, 20 * Scale,
			Coral, true, Canvas->SizeX * 0.95f);
		return;
	}
	const WSFMarchSandbox::FReadout Readout(*Scene);
	DrawField(Readout, Player->ShowFlow());
	DrawPanel(Readout, Player->ShowFlow());
}

void AWSFMarchSandboxHUD::NotifyHitBoxClick(FName BoxName)
{
	using WSFMarchSandbox::EAction;
	auto* Player = Cast<AWSFMarchSandboxController>(PlayerOwner);
	if (!Player)
	{
		return;
	}
	if (BoxName == TEXT("PreviousPage") || BoxName == TEXT("NextPage"))
	{
		TroopPage = (TroopPage + (BoxName == TEXT("NextPage") ? 1 : PageCount - 1)) % PageCount;
		return;
	}
	if (BoxName == TEXT("Field"))
	{
		float X, Y;
		if (Player->GetMousePosition(X, Y))
		{
			Player->PickDestination(FVector2D(X, Y));
		}
		return;
	}
	FString Id = BoxName.ToString();
	if (Id.RemoveFromStart(TEXT("Gate")) || Id.RemoveFromStart(TEXT("Quick")))
	{
		Player->ExecuteAction(EAction::ToggleGate, FCString::Atoi(*Id));
	}
	else if (Id.RemoveFromStart(TEXT("Troop")))
	{
		Player->ExecuteAction(EAction::ChooseTroop, FCString::Atoi(*Id));
	}
	else
	{
		const int32 Value = FCString::Atoi(*Id) - 1;
		if (Value >= 0 && Value <= static_cast<int32>(EAction::Speed))
		{
			Player->ExecuteAction(static_cast<EAction>(Value));
		}
	}
}
