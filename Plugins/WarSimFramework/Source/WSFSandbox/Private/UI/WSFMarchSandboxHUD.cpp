// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFMarchSandbox.h"
#include "Debug/WSFBattleVisualDebugger.h"
#include "Tags/WSFEnvironmentTags.h"

#include "UI/WSFMarchReadout.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "SceneView.h"

namespace WSFMarchSandbox
{
	/** 每个 HUD 独享值快照，不保存仿真指针、视口或对象引用。热区、选中高亮和军令线仍按帧更新。 */
	struct FMarchDisplay
	{
		struct FBadge
		{
			FWSFSquadId Id;
			FString Title;
			int32 Alive = 0;
			double Left = 0;
			FVector Point = FVector::ZeroVector;
		};

		FTacticalSnapshot Tactics;
		TArray<FBadge> Badges;
		uint64 Session = MAX_uint64;
		int64 Tick = INDEX_NONE;
		int32 Revision = INDEX_NONE;
		uint32 Terrain = 0;
		int32 Units = 0;
		FWSFFactionId Faction;
		FMatrix Projection = FMatrix::Identity;
		FVector2D Clip = FVector2D::ZeroVector;
	};
}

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
	static const FLinearColor Sky(0.34f, 0.81f, 1.0f);

	/** 军团行动和策略内部的阶段各自有名称。军团行动说明阵线在做什么，不能按个人武器或姿态推断。 */
	static const TCHAR* SquadActionName(EWSFSquadAction Action)
	{
		switch (Action)
		{
		case EWSFSquadAction::March:    return TEXT("行军");
		case EWSFSquadAction::Watch:    return TEXT("警戒");
		case EWSFSquadAction::Close:    return TEXT("接近");
		case EWSFSquadAction::Deploy:   return TEXT("展开");
		case EWSFSquadAction::Engage:   return TEXT("交战");
		case EWSFSquadAction::Withdraw: return TEXT("脱离");
		case EWSFSquadAction::Pursue:   return TEXT("追击");
		case EWSFSquadAction::Regroup:  return TEXT("重整");
		default: return TEXT("待决策");
		}
	}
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

	const bool bDeploying = Lab.Battle.GetSimulation().GetPhase() == EWSFBattlePhase::PreBattleDeployment;
	const auto& Gates = Lab.Scenario.GetGates();
	auto GateLabel = [&](const auto& Gate)
	{
		return Screen(FVector2f(Gate.Center) - FVector2f(Gate.Axis) * (Gate.Width * 0.5f + Field.CellSize * 0.85f));
	};
	if (!bFlow)
	{
		// 标记取自玩家实际能点到的格子，切换兵种、调节代价或缩放后不保留旧读数。
		auto TerrainLabel = [&](FVector2f Point, bool bSlope)
		{
			FVector2D P = Screen(Point);
			// 全景给调试栏留出空间后，地表采样标注可能挨着门控按钮。只让开文字，取样仍使用原坐标。
			if (bDeploying && Lab.Scenario.GetActivePreset()->WaterRegions.IsEmpty())
			{
				for (const auto& Gate : Gates)
				{
					const auto Button = GateLabel(Gate);
					const double Gap = 100 * Scale;
					if (FMath::Abs(P.Y - Button.Y) < 28 * Scale && FMath::Abs(P.X - Button.X) < Gap)
					{
						P.X = Button.X + (P.X < Button.X ? -Gap : Gap);
					}
				}
			}
			if (P.X < 45 * Scale || P.X > Canvas->SizeX - 45 * Scale || P.Y < 102 * Scale || P.Y > Canvas->SizeY - 160 * Scale)
			{
				return;
			}
			const auto Cell = Field.WorldToCell(Point);
			if (!Field.IsValidCell(Cell))
			{
				return;
			}
			// 水区沿用剧本采样点，读取当前逻辑格。冰面与液态深水分开显示，实际可达性由 F3 判断。
			if (!bSlope && !Lab.Scenario.GetActivePreset()->WaterRegions.IsEmpty())
			{
				const auto& Sim = Lab.Battle.GetSimulation();
				const auto& Env = Sim.GetEnvironmentSimulator();
				const int32 Index = Field.GetCellIndex(Cell);
				const bool bDeep = Env.IsCellDeepLiquidWater(Index);
				const TCHAR* State = Sim.GetCellElement(Cell).bFrozenSurface ? TEXT("冰面") : bDeep ? TEXT("深水")
					: Env.HasLiquidWater(Index) ? TEXT("浅水") : TEXT("干地");
				// 交战后上方策略条会遮住高处采样点，沿引线下移文字，仍采样原格。
				if (!bDeploying && P.Y < 202 * Scale)
				{
					const auto Anchor = P;
					P.Y = 202 * Scale;
					Line(Anchor, P, Paper, 1);
				}
				const float Depth = Env.GetWaterDepth(Index);
				const auto Text = Depth > 0 && Depth < 1 ? FString::Printf(TEXT("%s <1 cm"), State)
					: FString::Printf(TEXT("%s %.0f cm"), State, Depth);
				DrawRect(FLinearColor(0.018f, 0.045f, 0.049f, 0.90f), P.X - 51 * Scale, P.Y - 11 * Scale, 102 * Scale, 22 * Scale);
				Label(Text, P.X, P.Y, 14 * Scale, bDeep ? Coral : Jade, true, 98 * Scale);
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

	// 点击位置与最终落点分开绘制。拒绝时保留旧军令，叉号确保不依赖颜色也能辨认。
	FVector2f Click;
	bool bAccepted;
	const auto* Controller = Cast<AWSFMarchSandboxController>(PlayerOwner);
	FVector2D Start, End;
	if (Controller && Controller->GetOrderDrag(Start, End))
	{
		const FVector2D Back = (Start - End).GetSafeNormal() * 14.0;
		const FVector2D Wing(-Back.Y * 0.5, Back.X * 0.5);
		Line(Start, End, Gold, 3);
		Line(End, End + Back + Wing, Gold, 3);
		Line(End, End + Back - Wing, Gold, 3);
	}
	if (Controller && Controller->GetClickFeedback(Click, bAccepted))
	{
		const FVector2D Center = Screen(Click);
		if (bAccepted)
		{
			Ring(Click, Field.CellSize * 0.8f, Jade);
			if (View.March && !Click.Equals(View.March->GetGoal()))
			{
				Line(Center, Screen(View.March->GetGoal()), Jade, 2);
			}
		}
		else
		{
			for (float Sign : {-1.0f, 1.0f})
			{
				const FVector2D Arm(10 * Scale, Sign * 10 * Scale);
				Line(Center - Arm, Center + Arm, Ink, 5);
				Line(Center - Arm, Center + Arm, Coral, 3);
			}
		}
	}

	if (Lab.Tactics.Profile)
	{
		DrawTactics(Lab);
	}
	if (!bDeploying || Lab.Scenario.GetActivePreset()->bCombatInspection)
	{
		return;
	}

	// 任何数量和朝向的门都使用场景返回的实际开口。点击标注与快捷键走同一命令。
	for (int32 I = 0; I < Gates.Num(); ++I)
	{
		const auto& Gate = Gates[I];
		// 底栏已显示一次性坝口的操作，场内不再绘制可反复切换的开关。
		if (I < 9 && Lab.Scenario.GetActivePreset()->WaterRegions.ContainsByPredicate([&](const auto& R) { return R.DamGate == Gate.Key; }))
		{
			continue;
		}
		const FVector2f Center(Gate.Center);
		const FVector2f Axis(Gate.Axis);
		const FVector2f Side = Axis * Gate.Width * 0.5f;
		const auto Color = Gate.bClosed ? Coral : Jade;
		Line(Screen(Center - Side), Screen(Center + Side), Color, 3);
		const auto P = GateLabel(Gate);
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

void AWSFMarchSandboxHUD::DrawTactics(const WSFMarchSandbox::FReadout& Lab)
{
	using namespace WSFMarchUI;
	const auto& Team = Lab.Tactics;
	const auto* Focus = Team.Focus();
	if (!Focus)
	{
		return;
	}

	const auto& Units = Lab.Battle.GetSimulation().GetUnits();
	const float Alpha = Lab.Battle.GetRenderInterpolationAlpha();
	auto Screen = [&](FVector2f Point)
	{
		return FVector2D(Project(FVector(Point.X, Point.Y, Lab.Field.SampleGroundHeight(Point) + 8)));
	};
	auto UnitPoint = [&](int32 Index)
	{
		return Screen(Units.GetInterpolatedPos2D(Index, Alpha));
	};
	auto Line = [&](FVector2D A, FVector2D B, FLinearColor Color, float Width)
	{
		DrawLine(A.X, A.Y, B.X, B.Y, Color, Width * Scale);
	};
	auto Diamond = [&](FVector2D Center, float Width, FLinearColor Color)
	{
		// 屏幕恒定大小的菱形标出期望槽位。标记不会随地形坡度拉长，也不暗示碰撞半径。
		const FVector2D Side(Width * Scale, 0);
		const FVector2D Up(0, Width * Scale * 0.75f);
		for (float Sign : { -1.0f, 1.0f })
		{
			const FVector2D End = Center + Side * Sign;
			Line(Center + Up, End, Ink, 3);
			Line(Center - Up, End, Ink, 3);
			Line(Center + Up, End, Color, 1.6f);
			Line(Center - Up, End, Color, 1.6f);
		}
	};

	TArray<FVector2D, TInlineAllocator<7>> Feet;
	for (const auto& Member : Team.Members)
	{
		// 折叠时即使还保留了用于自动回退的普通成员，也只标出观察者的槽位。
		if (!Team.Sample.bExpanded && Member.Member != Focus->Member)
		{
			continue;
		}
		const FVector2D From = UnitPoint(Team.Squad->MemberUnitIndices[Member.Member]);
		if (Member.Member / MembersPerPage == MemberPage || Member.Member == Focus->Member)
		{
			Feet.Add(From);
		}
		if (!Member.bLeaderSelf)
		{
			const FVector2D To = Screen(FVector2f(Member.Slot));
			if (!From.Equals(To, 5 * Scale))
			{
				Line(From, To, FLinearColor(0.0f, 0.14f, 0.13f, 0.8f), 2);
				Line(From, To, Jade, 1);
			}
			Diamond(To, 5, Jade);
			// 槽位朝向投影到同一视口，短线只说明待命方向，不随单兵索敌而摆动。
			const float Angle = FMath::DegreesToRadians(Member.SlotFacingDegrees);
			const FVector2f Facing(FMath::Cos(Angle), FMath::Sin(Angle));
			const auto Axis = (Screen(FVector2f(Member.Slot) + Facing * 100.0f) - To).GetSafeNormal();
			Line(To + Axis * (5 * Scale), To + Axis * (11 * Scale), Jade, 1.5f);
		}
	}

	// 只画焦点成员的活动范围。按世界坐标投影圆周，俯仰和镜头缩放不会改变判读距离。
	if (Focus->Discipline.Limit > 0)
	{
		Diamond(Screen(FVector2f(Focus->CombatAnchor)), 9, Jade);
		for (float Radius : { Focus->Discipline.FreeRadius, Focus->Discipline.Limit })
		{
			const auto Tint = Radius == Focus->Discipline.Limit ? FLinearColor(1, 0.45f, 0.1f) : Jade;
			FVector2D Previous = Screen(FVector2f(Focus->Slot) + FVector2f(Radius, 0));
			for (int32 I = 1; I <= 40; ++I)
			{
				const float Angle = I * (2.0f * UE_PI / 40.0f);
				const auto Next = Screen(FVector2f(Focus->Slot) + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
				Line(Previous, Next, Tint, 1);
				Previous = Next;
			}
		}
	}

	// 只连接观察成员的当前敌人，避免混战时大量重叠的索敌线遮挡模型和归队路线。
	const auto Source = UnitPoint(Team.Squad->MemberUnitIndices[Focus->Member]);
	const auto* Player = CastChecked<AWSFMarchSandboxController>(PlayerOwner);
	const int32 Enemy = Focus->ExecutedTarget == INDEX_NONE ? Focus->TargetUnit : Focus->ExecutedTarget;
	if (Units.bAlive.IsValidIndex(Enemy) && Units.bAlive[Enemy])
	{
		const auto Target = UnitPoint(Enemy);
		Line(Source, Target, Ink, 3);
		Line(Source, Target, Coral, 1.5f);
		Diamond(Target, 9, Coral);
		if (Player->ShowInspector())
		{
			DrawRect(Ink, Target.X + 13 * Scale, Target.Y - 10 * Scale, 36 * Scale, 20 * Scale);
			Label(FString::Printf(TEXT("#%d"), Enemy + 1), Target.X + 31 * Scale, Target.Y, 14 * Scale, Coral, true, 34 * Scale);
		}
	}
	if (Player->ShowInspector())
	{
		// 将当前页编号沿队伍外缘排开。先让选中成员占位，近距离推挤时其他编号逐层外移。
		const auto Anchor = Screen(Team.Squad->AnchorPos2D);
		TArray<FVector2D, TInlineAllocator<7>> Placed;
		auto Mark = [&](const FWSFTacticalStatus& Member)
		{
			const auto Point = UnitPoint(Team.Squad->MemberUnitIndices[Member.Member]);
			const auto Direction = Member.bLeaderSelf ? FVector2D(0, -1)
				: (Point - Anchor).GetSafeNormal();
			const auto Out = Direction.IsNearlyZero() ? FVector2D(0, 1) : Direction;
			FVector2D At = Point + Out * (Out.Y < -0.1 ? 40 : 24) * Scale;
			for (int32 Attempt = 0; Attempt < 6; ++Attempt)
			{
				const bool bOverlap = Placed.ContainsByPredicate([&](const auto& Other) { return Other.Equals(At, 24 * Scale); });
				if (!bOverlap && !Feet.ContainsByPredicate([&](const auto& Foot)
				{
					return FMath::Abs(At.X - Foot.X) < 18 * Scale && At.Y > Foot.Y - 33 * Scale && At.Y < Foot.Y + 12 * Scale;
				}))
				{
					break;
				}
				At += Out * (26 * Scale);
			}
			Placed.Add(At);
			const bool bSelected = Member.Member == Focus->Member;
			const auto Color = Member.bLeaderSelf ? Gold : Jade;
			Line(Point, At, Ink, 2);
			Line(Point, At, Color, 1);
			DrawRect(bSelected ? Color : Ink, At.X - 12 * Scale, At.Y - 10 * Scale, 24 * Scale, 20 * Scale);
			Label(FString::Printf(TEXT("%02d"), Member.Member + 1), At.X, At.Y, 14 * Scale, bSelected ? Ink : Color, true, 22 * Scale);
		};
		Mark(*Focus);
		for (const auto& Member : Team.Members)
		{
			if (Member.Member != Focus->Member && Member.Member / MembersPerPage == MemberPage)
			{
				Mark(Member);
			}
		}
	}
	else if (!Focus->bLeaderSelf)
	{
		DrawRect(Ink, Source.X - 12 * Scale, Source.Y + 5 * Scale, 24 * Scale, 19 * Scale);
		Label(FString::FromInt(Focus->Member + 1), Source.X, Source.Y + 14 * Scale, 14 * Scale, Jade, true, 22 * Scale);
	}
	if (Focus->Leader == EWSFLeaderState::Active || Focus->Leader == EWSFLeaderState::Separated)
	{
		const FVector2D Center = Team.Leader == INDEX_NONE ? Screen(FVector2f(Focus->LeaderPosition))
			: UnitPoint(Team.Squad->MemberUnitIndices[Team.Members[Team.Leader].Member]);
		Diamond(Center, 9, Gold);
		if (Player->ShowInspector() && Team.Leader != INDEX_NONE)
		{
			return;
		}
		const FVector2D P = Center + FVector2D(41, -52) * Scale;
		Line(Center, P, Ink, 3);
		Line(Center, P, Gold, 1);
		DrawRect(Ink, P.X - 6 * Scale, P.Y - 11 * Scale, 91 * Scale, 22 * Scale);
		Label(Team.LeaderLabel(), P.X + 39 * Scale, P.Y, 15 * Scale, Gold, true, 85 * Scale);
	}
}

void AWSFMarchSandboxHUD::DrawBallistics(const WSFMarchSandbox::FReadout& Lab)
{
	using namespace WSFMarchUI;
	const auto& Sim = Lab.Battle.GetSimulation();
	const auto& Shot = Sim.GetCombatTrace();
	const auto& Units = Sim.GetUnits();
	const float U = Scale;
	const float Left = Canvas->SizeX - 338 * U;
	const float Width = 326 * U;
	AddHitBox(FVector2D(Left, 92 * U), FVector2D(Width, 475 * U), TEXT("Inspector"), true, 15);

	// 只连接仿真已经走过的线段。相机投影、侧视图和落点读数共用一份记录。
	for (int32 I = 1; I < Shot.Path.Num(); ++I)
	{
		const auto Start = Project(FVector(Shot.Path[I - 1]));
		const auto End = Project(FVector(Shot.Path[I]));
		DrawLine(Start.X, Start.Y, End.X, End.Y, Gold, 2 * U);
		if (I == Shot.Path.Num() - 1)
		{
			DrawRect(Ink, End.X - 6 * U, End.Y - 6 * U, 12 * U, 12 * U);
			DrawRect(Shot.Obstacle.IsValid() ? Coral : Gold, End.X - 4 * U, End.Y - 4 * U, 8 * U, 8 * U);
		}
	}
	DrawRect(FLinearColor(Ink.R, Ink.G, Ink.B, 0.97f), Left, 92 * U, Width, 475 * U);
	DrawRect(Jade, Left, 92 * U, Width, 2 * U);
	auto Row = [&](float Y, const FString& Text, FLinearColor Color, float Size = 16)
	{
		Label(Text, Left + 16 * U, Y * U, Size * U, Color, false, 294 * U);
	};
	const bool bEnvironment = !Lab.Scenario.GetActivePreset()->InspectionLightCells.IsEmpty();
	Row(116, bEnvironment ? TEXT("F4    视野与出手") : TEXT("F4    战斗与弹道"), Jade, 20);
	if (!Units.bAlive.IsValidIndex(Shot.Source))
	{
		Row(152, TEXT("选择一名在场成员"), Paper);
		return;
	}
	const int32 Source = Shot.Source;
	const int32 Locked = Units.LastTargetUnitIndex[Source];
	const bool bSetup = Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment;
	// 只对面板中的一名成员检查直达净空。失去锁定时明确标为参照，绝不把参照写回索敌。
	const int32 Target = WSFMarchSandbox::ReferenceEnemy(Units, Source);
	const auto Smoke = CastChecked<AWSFMarchSandboxController>(PlayerOwner)->GetSmokePoint();
	if (Smoke.IsSet() && Sim.GetCellElement(Lab.Field.WorldToCell(Smoke.GetValue())).IsSmokeObscured())
	{
		const auto Point = Smoke.GetValue();
		const auto At = Project(FVector(Point.X, Point.Y, Sim.SampleSurfaceHeight(Point) + 190.0f));
		DrawRect(Tile, At.X - 54 * U, At.Y - 12 * U, 108 * U, 24 * U);
		Label(TEXT("浓烟遮蔽"), At.X, At.Y, 16 * U, Paper, true);
	}
	using ECheck = FWSFCombatTrace::ECheck;
	const auto Weapon = Sim.GetUnitTrajectory(Source);
	const TCHAR* Mode = Weapon == EWSFProjectileTrajectory::None ? TEXT("近战")
		: Weapon == EWSFProjectileTrajectory::DirectFlat ? TEXT("平射") : TEXT("抛射");
	FString Reason;
	switch (Shot.Check)
	{
	case ECheck::Unarmed: Reason = TEXT("未配备武器"); break;
	case ECheck::Switching: Reason = TEXT("切换武器中"); break;
	case ECheck::Orders: Reason = TEXT("当前战术未下达攻击意图"); break;
	case ECheck::WithoutGrant: Reason = TEXT("攻击或索敌能力不可用"); break;
	case ECheck::Routing: Reason = TEXT("已溃退"); break;
	case ECheck::Stagger: Reason = FString::Printf(TEXT("硬直 %.2f s"), Units.StaggerTimer[Source]); break;
	case ECheck::Stationary: Reason = TEXT("需要驻定"); break;
	case ECheck::Cooling: Reason = FString::Printf(TEXT("冷却 %.2f s"), Units.AttackCooldown[Source]); break;
	case ECheck::NoTarget: Reason = TEXT("没有合法目标"); break;
	case ECheck::Space: Reason = TEXT("受压，射击空间不足"); break;
	case ECheck::Turning: Reason = TEXT("目标在攻击扇区外"); break;
	case ECheck::Preparing: Reason = TEXT("攻击准备中"); break;
	case ECheck::Released: Reason = TEXT("本步已出手"); break;
	case ECheck::Inactive: Reason = TEXT("已离场"); break;
	default: Reason = bSetup ? TEXT("Enter 开战后暂停") : TEXT("等待下一步"); break;
	}
	const bool bSee = Target != INDEX_NONE && Sim.HasUnitSight(Source, Target);
	if (Target != INDEX_NONE)
	{
		const auto A = Units.Pos2D[Source], B = Units.Pos2D[Target];
		const bool bMelee = Weapon == EWSFProjectileTrajectory::None;
		const float Gap = FMath::Max(0.0f, FVector2f::Distance(A, B) - (bMelee ? Units.Radius[Source] + Units.Radius[Target] : 0.0f));
		const float Range = Sim.GetAttackRangeAgainst(Source, Target);
		FWSFNavTerrainCostProfile Costs;
		const auto Body = Sim.GetMovementBody(Source, Costs);
		const bool bClear = Sim.GetObstacleField().IsCorridorClear(Lab.Field, A, B, Body);
		Row(146, FString::Printf(TEXT("观察 #%d    %s #%d    %s"), Source + 1, Locked == Target ? TEXT("锁定") : TEXT("未锁 · 参照"), Target + 1, Mode), Paper);
		Row(172, FString::Printf(TEXT("%s    直达%s    %s %.2f m"), bEnvironment ? TEXT("地面") : bSee ? TEXT("视线通") : TEXT("视线断"), bClear ? TEXT("通") : TEXT("阻"),
			bMelee ? TEXT("间隙") : TEXT("距离"), Gap * 0.01f), (bEnvironment || bSee) && bClear ? Muted : Gold);
		const float Inner = Sim.GetMinimumRange(Source);
		const TCHAR* Limit = Gap > Range ? TEXT("超距") : Gap < Inner ? TEXT("过近") : TEXT("范围内");
		Row(198, FString::Printf(TEXT("有效 %.1f–%.1f m    %s"), Inner * 0.01f, Range * 0.01f, Limit), Paper);
		if (!bSetup && (Shot.Check == ECheck::NoTarget || Shot.Check == ECheck::Orders) && !bMelee && !bSee && Locked < 0)
		{
			Reason = TEXT("未锁定 · 个人视线受限");
		}
	}
	else
	{
		Row(151, TEXT("没有在场的敌方成员"), Muted);
	}
	// 左侧来自军团最近一次采样，右侧始终显示当前成员本步的正式检查结果。
	Row(225, bSetup ? Reason : FString::Printf(TEXT("单兵 · %s"), *Reason), Jade);
	if (bEnvironment)
	{
		// 阵营情报、个人视线和上次实际出手来自三个独立读数，切换开关后旧弹丸仍可继续飞行。
		const auto& State = Sim.GetEnvironment();
		const bool bNight = State.IsNightBattle();
		const bool bFog = State.WeatherTag.MatchesTag(WSFTags::Weather::DenseFog);
		DrawRect(Tile, Left + 12 * U, 247 * U, 302 * U, 104 * U);
		if (Target != INDEX_NONE)
		{
			const auto P = Units.Pos2D[Target];
			const bool bVisible = Sim.IsPositionVisibleToFaction(P, Units.FactionId[Source]);
			Row(269, FString::Printf(TEXT("阵营情报    %s"), bVisible ? TEXT("可见") : TEXT("不可见")), bVisible ? Jade : Gold, 18);
			Row(298, FString::Printf(TEXT("个人视线    %s"), bSee ? TEXT("畅通") : TEXT("受限")), bSee ? Jade : Gold, 18);
		}
		else { Row(269, TEXT("没有存活的参照目标"), Muted); }
		Row(329, Shot.Launch < 0 ? FString(TEXT("尚未出手")) : FString::Printf(TEXT("上次出手    第 %lld 帧"), Shot.Launch), Paper);
		const bool bRain = State.WeatherTag.MatchesTag(WSFTags::Weather::HeavyRain);
		Row(380, FString::Printf(TEXT("%s   %s   湿度 %.0f%%   视距 ×%.2f"), bNight ? TEXT("子夜") : TEXT("白昼"),
			bRain ? TEXT("暴雨") : bFog ? TEXT("浓雾") : TEXT("晴朗"), State.AmbientWetness * 100, State.GlobalVisionMultiplier), Sky, 17);
		if (bNight)
		{
			Row(411, FString::Printf(TEXT("自身持炬 %s    参照目标 %s"), Units.bCarriesTorch[Source] ? TEXT("是") : TEXT("否"),
				Target == INDEX_NONE ? TEXT("—") : Sim.IsWorldPosIlluminated(Units.Pos2D[Target]) ? TEXT("受照") : TEXT("暗处")), Paper);
		}
		else
		{
			Row(411, Sim.IsDayVisionLimited() ? FString::Printf(TEXT("当前视距    %.1f m"), Sim.GetDayVisionRadius() * .01f)
				: FString(TEXT("晴昼不限制可视距离")), Paper);
		}
		int32 Remaining = 0;
		if (Smoke.IsSet())
		{
			const auto& Element = Sim.GetCellElement(Lab.Field.WorldToCell(Smoke.GetValue()));
			Remaining = FMath::Max(Element.SmokeOverlayTicks, Element.bObscuredBySmoke ? Element.RemainingTicks : uint16(0));
		}
		Row(443, FString::Printf(TEXT("烟幕中心    剩余 %d 环境步"), Remaining), Remaining ? Gold : Muted);
		const auto Revision = Sim.GetTerrainRenderRevision();
		if (SurfaceSession != Lab.Battle.GetSessionRevision() || SurfaceRevision != Revision)
		{
			SurfaceSession = Lab.Battle.GetSessionRevision();
			SurfaceRevision = Revision;
			BurningCells = OilCells = AshCells = 0;
			for (const auto& Cell : Sim.GetEnvironmentSimulator().GetElementCells())
			{
				BurningCells += Cell.ElementIndex == uint8(EWSFBuiltinElementType::Fire);
				OilCells += Cell.ElementIndex == uint8(EWSFBuiltinElementType::FlammableOil);
				AshCells += Cell.bScorchedInert;
			}
		}
		Row(471, FString::Printf(TEXT("燃烧 %d    铺油 %d    焦土 %d 格"), BurningCells, OilCells, AshCells), Gold);
		const auto Sample = CastChecked<AWSFMarchSandboxController>(PlayerOwner)->GetSurfaceSample();
		if (Sample.IsSet())
		{
			const auto Cell = Sample.GetValue();
			const auto& Elem = Sim.GetCellElement(Cell);
			const auto Type = static_cast<EWSFBuiltinElementType>(Elem.ElementIndex);
			Row(500, FString::Printf(TEXT("落点 (%d,%d)   %s   %s %d 步"), Cell.X, Cell.Y,
				Elem.bScorchedInert ? TEXT("焦土") : *Lab.GroundName(Cell),
				Type == EWSFBuiltinElementType::DenseSmoke ? TEXT("烟雾") : Type == EWSFBuiltinElementType::Fire ? TEXT("燃料")
				: Type == EWSFBuiltinElementType::FlammableOil ? TEXT("油料") : TEXT("剩余"), int32(Elem.RemainingTicks)), Paper);
		}
		else { Row(500, TEXT("指向地表查看燃料与水深"), Muted); }
		Row(531, bNight ? TEXT("F5    金线照明    蓝圈我方夜视") : TEXT("布阵时按逗号切换昼夜"), Sky);
		return;
	}
	DrawRect(Tile, Left + 14 * U, 245 * U, 298 * U, 110 * U);
	if (Shot.Launch < 0)
	{
		Row(278, TEXT("等待首次出手"), Paper, 18);
		Row(312, TEXT("N 单步    空格 连续推进"), Muted);
	}
	else
	{
		const TCHAR* Type = Shot.Trajectory == EWSFProjectileTrajectory::None ? TEXT("近战")
			: Shot.Trajectory == EWSFProjectileTrajectory::DirectFlat ? TEXT("平射") : TEXT("抛射");
		Row(265, FString::Printf(TEXT("%s    第 %lld 帧    瞄准 #%d"), Type, Shot.Launch, Shot.Target + 1), Paper);
		if (!Shot.Path.IsEmpty())
		{
			const auto Origin = Shot.Path[0];
			float Range = 1.0f, Low = Origin.Z, High = Origin.Z;
			for (const auto& Point : Shot.Path)
			{
				Range = FMath::Max(Range, FVector3f::Dist2D(Origin, Point));
				Low = FMath::Min(Low, Point.Z);
				High = FMath::Max(High, Point.Z);
			}
			const float Ratio = FMath::Min(266.0f / Range, 52.0f / FMath::Max(1.0f, High - Low));
			FVector2D Last = FVector2D::ZeroVector;
			for (int32 I = 0; I < Shot.Path.Num(); ++I)
			{
				const auto Point = Shot.Path[I];
				const FVector2D Next(Left + (28 + FVector3f::Dist2D(Origin, Point) * Ratio) * U, (340 - (Point.Z - Low) * Ratio) * U);
				if (I > 0)
				{
					DrawLine(Last.X, Last.Y, Next.X, Next.Y, Gold, 2.5f * U);
				}
				Last = Next;
			}
			DrawRect(Coral, Last.X - 3 * U, Last.Y - 3 * U, 6 * U, 6 * U);
			const auto Point = Shot.Path.Last();
			Row(410, FString::Printf(TEXT("坐标   %.2f   %.2f   %.2f m"), Point.X * 0.01f, Point.Y * 0.01f, Point.Z * 0.01f), Muted);
		}
		const auto* Gate = Lab.Scenario.FindGateByObstacle(Shot.Obstacle);
		FString Contact = Shot.End < 0 ? TEXT("飞行中") : Shot.bExpired ? TEXT("越界或到期")
			: Gate ? Gate->Label.ToString()
			: Shot.Obstacle.IsValid() ? FString::Printf(TEXT("障碍 #%d"), Shot.Obstacle.GetIndex())
			: Shot.HitUnit >= 0 ? FString::Printf(TEXT("单位 #%d"), Shot.HitUnit + 1) : TEXT("地表");
		if (Shot.End >= 0)
		{
			Contact = FString::Printf(TEXT("第 %lld 帧    %s"), Shot.End, *Contact);
		}
		Row(381, Contact, Shot.Obstacle.IsValid() ? Coral : Gold, 18);
		if (Shot.Victim >= 0)
		{
			using ESide = FWSFCombatTrace::ESide;
			const TCHAR* Side = Shot.Direction == ESide::Rear ? TEXT("背面") : Shot.Direction == ESide::Flank ? TEXT("侧面")
				: Shot.Direction == ESide::Front ? TEXT("正面") : TEXT("无方向");
			Row(441, FString::Printf(TEXT("受击 #%d    %s    修正 ×%.2f"), Shot.Victim + 1, Side, Shot.Multiplier), Paper);
			Row(470, FString::Printf(TEXT("伤害 %.2f    士气损失 %.2f"), Shot.Damage, Shot.MoraleLoss), Paper);
		}
	}
	Row(518, FString::Printf(TEXT("种子 %d   ·   F4 切换队伍详情"), Lab.Scenario.GetActivePreset()->RandomSeed), Muted, 15);
	Row(544, bSetup ? TEXT("布阵按 Shift+M 重开主队单人定位") : TEXT("射击初筛未计阶段许可和攻击准备"), Muted, 14);
}

void AWSFMarchSandboxHUD::DrawInspector(const WSFMarchSandbox::FReadout& Lab)
{
	using namespace WSFMarchUI;
	const auto& Team = Lab.Tactics;
	const auto* Focus = Team.Focus();
	const auto& Units = Lab.Battle.GetSimulation().GetUnits();
	const float U = Scale;
	const float W = Canvas->SizeX;
	const float Left = W - (WSFMarchSandbox::InspectorWidth - 12) * U;
	const float Width = 326 * U;
	const float Top = 92 * U;
	const float Height = 475 * U;
	// 背板挡住下方的地面右键和门标注，列表行与翻页热区优先级更高。
	AddHitBox(FVector2D(Left, Top), FVector2D(Width, Height), TEXT("Inspector"), true, 15);
	DrawRect(FLinearColor(Ink.R, Ink.G, Ink.B, 0.96f), Left, Top, Width, Height);
	DrawRect(Jade, Left, Top, Width, 2 * U);
	auto Text = [&](const FString& Caption, float X, float Y, float Span, FLinearColor Tint, float Size = 15)
	{
		Label(Caption, Left + X * U, Y * U, Size * U, Tint, false, Span * U);
	};
	auto Tool = [&](FName Name, const TCHAR* Caption, float X, float Span)
	{
		AddHitBox(FVector2D(Left + X * U, 99 * U), FVector2D(Span, 24) * U, Name, true, 20);
		DrawRect(Tile, Left + X * U, 99 * U, Span * U, 24 * U);
		Label(Caption, Left + (X + Span * 0.5f) * U, 111 * U, 14 * U, Muted, true, (Span - 3) * U);
	};
	const int32 Count = Team.Squad ? Team.Squad->MemberUnitIndices.Num() : 0;
	// 同局增援和阵亡保留原编制编号及当前页，只有重开才返回首页。
	const auto* Player = CastChecked<AWSFMarchSandboxController>(PlayerOwner);
	if (MemberSession != Lab.Battle.GetSessionRevision() || PageSquad != Player->GetFocusSquad())
	{
		MemberSession = Lab.Battle.GetSessionRevision();
		PageSquad = Player->GetFocusSquad();
		MemberPage = 0;
	}
	MemberPageCount = FMath::Max(1, FMath::DivideAndRoundUp(Count, MembersPerPage));
	MemberPage = FMath::Min(MemberPage, MemberPageCount - 1);
	const FString Profile = Team.Profile->DisplayName.IsEmpty() ? Team.Profile->GetName() : Team.Profile->DisplayName.ToString();
	Text(TEXT("队伍调试  ·  ") + Profile, 13, 111, 158, Paper, 17);
	if (MemberPageCount > 1)
	{
		Tool(TEXT("PreviousMembers"), TEXT("<"), 174, 21);
		Text(FString::Printf(TEXT("%d/%d"), MemberPage + 1, MemberPageCount), 200, 111, 29, Muted, 14);
		Tool(TEXT("NextMembers"), TEXT(">"), 232, 21);
	}
	Tool(TEXT("CollapseInspector"), TEXT("Q 收起"), 258, 57);
	Text(TEXT("编号"), 13, 137, 34, Muted, 14);
	Text(TEXT("命中规则"), 57, 137, 83, Muted, 14);
	Text(TEXT("本步执行"), 151, 137, 102, Muted, 14);
	Text(TEXT("目标"), 273, 137, 43, Muted, 14);

	// 以入场时的编制号排版。离场者保留灰色记录，补位或换帅都不应使同一行指向另一名士兵。
	for (int32 Row = 0; Row < MembersPerPage; ++Row)
	{
		const int32 Number = MemberPage * MembersPerPage + Row;
		if (Number >= Count)
		{
			break;
		}
		const auto* Status = Team.Members.FindByPredicate([Number](const auto& Item) { return Item.Member == Number; });
		const float Y = 163 + 27 * Row;
		const bool bSelected = Status && Status == Focus;
		const FLinearColor Accent = Status && Status->bLeaderSelf ? Gold : Status && Status->bSupporting ? Coral : Jade;
		DrawRect(bSelected ? FLinearColor(0.04f, 0.16f, 0.16f) : Tile, Left + 8 * U, (Y - 12) * U, Width - 16 * U, 24 * U);
		if (bSelected)
		{
			DrawRect(Accent, Left + 8 * U, (Y - 12) * U, 3 * U, 24 * U);
		}
		Text(FString::Printf(TEXT("%02d%s"), Number + 1, Status && Status->bSupporting ? TEXT("援") : TEXT("")), 18, Y, 33, Status ? Accent : Muted);
		if (!Status)
		{
			const bool bWithdrawn = Units.bWithdrawn[Team.Squad->MemberUnitIndices[Number]] != 0;
			Text(bWithdrawn ? TEXT("已撤出") : TEXT("已阵亡"), 57, Y, 83, Muted);
			continue;
		}
		AddHitBox(FVector2D(Left + 8 * U, (Y - 12) * U), FVector2D(310, 24) * U,
			FName(*FString::Printf(TEXT("Member%d"), Number)), true, 20);
		Text(Status->Rule.IsNone() ? TEXT("待决策") : Status->Rule.ToString(), 57, Y, 84, Paper);
		Text(Team.ExecutionLabel(*Status), 151, Y, 111, bSelected ? Jade : Paper);
		const int32 Enemy = Status->ExecutedTarget != INDEX_NONE ? Status->ExecutedTarget : Status->TargetUnit;
		Text(Enemy == INDEX_NONE ? TEXT("—") : FString::Printf(TEXT("#%d"), Enemy + 1),
			276, Y, 37, Enemy == INDEX_NONE ? Muted : Coral);
	}

	DrawRect(Tile, Left + 12 * U, 317 * U, Width - 24 * U, U);
	if (!Focus)
	{
		Text(TEXT("主队已离场"), 13, 342, 294, Muted);
		return;
	}

	const FString Rule = Focus->Rule.IsNone() ? TEXT("待决策") : Focus->Rule.ToString();
	Text(FString::Printf(TEXT("%02d 号  ·  %s"), Focus->Member + 1, *Rule), 13, 335, 148, Jade, 16);
	Text(FString::Printf(TEXT("起始 %lld    求值 %lld"), Focus->SinceFrame, Focus->DecisionFrame),
		171, 335, 142, Muted, 14);
	auto Detail = [&](const TCHAR* Key, const FString& Value, float Y, FLinearColor Tint)
	{
		Text(Key, 13, Y, 56, Muted, 14);
		Text(Value, 76, Y, 238, Tint);
	};
	FString All, Any;
	Team.DescribeConditions(All, Any);
	Detail(Focus->bUsedSustain ? TEXT("持续全部") : TEXT("进入全部"), All.IsEmpty() ? TEXT("不限制") : All, 361, Paper);
	Detail(TEXT("任一命中"), Any.IsEmpty() ? TEXT("无候选条件") : Any, 385, Any.IsEmpty() ? Muted : Paper);
	Detail(TEXT("行为意图"), Team.IntentLabel(), 409, Paper);
	const auto Command = Lab.Battle.GetSimulation().GetFactionMacroCommand(Team.Squad->FactionId);
	const FString Override = Focus->bStaggered ? TEXT("硬直") : Focus->bRouting ? TEXT("溃逃")
		: Focus->bMarchOrdered ? TEXT("军令") : Command == EWSFMacroCommandType::HoldAndBrace ? TEXT("全军驻守")
		: Command == EWSFMacroCommandType::SoundRetreat ? TEXT("全军撤退") : TEXT("自主");
	const FString Result = Focus->ExecutedTarget != INDEX_NONE
		? FString::Printf(TEXT(" → #%d"), Focus->ExecutedTarget + 1) : FString();
	Detail(TEXT("本步执行"), Override + TEXT(" · ") + Team.ExecutionLabel() + Result, 433, Jade);
	const FString Target = Focus->TargetDistance < 0 || Focus->TargetUnit == INDEX_NONE
		? TEXT("无目标") : FString::Printf(TEXT("#%d  %.1f m"), Focus->TargetUnit + 1, Focus->TargetDistance * 0.01f);
	const int32 Observed = Team.Squad->MemberUnitIndices[Focus->Member];
	const float Arc = 2.0f * FMath::RadiansToDegrees(FMath::Acos(Units.AttackArcCos[Observed]));
	Detail(TEXT("目标距离"), Target + FString::Printf(TEXT("    射程 %.1f m / %.0f°"), Focus->AttackRange * 0.01f, Arc), 457, Paper);
	Detail(TEXT("攻击冷却"), FString::Printf(TEXT("%.2f s    离槽 %.1f m    %s"), Focus->AttackCooldown,
		Focus->SlotDistance * 0.01f, Focus->bRegrouping ? TEXT("纪律归队") : Focus->bLimited ? TEXT("限制离阵")
			: Focus->bFallingBack ? TEXT("整队后撤") : Focus->bMoving ? TEXT("有位移") : TEXT("静止")), 481, Paper);
	Detail(TEXT("编队状态"), Team.LeaderLabel() + (Focus->bCompressed ? TEXT(" · 收阵") : TEXT(""))
		+ (Focus->bReturning ? TEXT(" · 归队中") : TEXT("")), 505, Gold);
	DrawRect(Tile, Left + 12 * U, 524 * U, Width - 24 * U, U);
	Text(FString::Printf(TEXT("朝向 %.0f°    槽位 %.0f°    转速 %+.0f°/s"),
		Focus->FacingDegrees, Focus->SlotFacingDegrees, Focus->AngularSpeedDegrees), 13, 545, 302, Jade, 14);
}

void AWSFMarchSandboxHUD::DrawSquadSelection(const WSFMarchSandbox::FReadout& Lab)
{
	using namespace WSFMarchUI;
	auto* Player = CastChecked<AWSFMarchSandboxController>(PlayerOwner);
	const auto& Sim = Lab.Battle.GetSimulation();
	const auto& Team = Lab.Tactics;
	const auto& Decision = Team.Tactic;
	const auto& Facts = Decision.Facts;
	const bool bShowSituation = Player->ShowInspector() && Player->ShowBallistics() && Team.Profile
		&& !Team.Profile->Tactics.IsEmpty() && Team.Squad && Sim.GetPhase() == EWSFBattlePhase::CombatActive;
	if (!Player->HasMultipleSquads() && !bShowSituation)
	{
		return;
	}
	const float U = Scale;
	const float Available = Canvas->SizeX - (Player->ShowInspector() ? WSFMarchSandbox::InspectorWidth : 0.0f) * U;
	// 复用策略条的高度。F4 开启时沿用右侧单兵弹道读数，在左上角并排显示整队态势，不添加热区。
	const float Span = FMath::Min(Available - 36 * U, (bShowSituation ? 888.0f : 550.0f) * U);
	const float StrategyWidth = bShowSituation ? Span * 0.49f : Span;
	if (!Decision.Strategy.IsNone() || bShowSituation)
	{
		DrawRect(Ink, 18 * U, 124 * U, Span, 54 * U);
		const FString Head = Decision.Strategy.IsNone() ? FString(TEXT("当前未启用策略阶段"))
			: FString::Printf(TEXT("%s  /  %s     %s    阶段 %lld 帧"),
				*Decision.Strategy.ToString(), *Decision.Stage.ToString(), *Team.TacticReason(),
				Decision.SampleFrame - Decision.StageFrame);
		Label(Head, 30 * U, 139 * U, 16 * U, Gold, false, StrategyWidth - 24 * U);
		const FString Body = Facts.Alive > 0
			? FString::Printf(TEXT("有目标 %d    接敌 %d    受冲锋 %d    支援 %d    归槽 %d/%d    就绪 %d"),
				Facts.Targets, Facts.Contacts, Facts.Incoming, Decision.SupportCount, Facts.Formed, Facts.Alive, Facts.Ready)
			: FString(TEXT("暂无本队采样"));
		Label(Body, 30 * U, 163 * U, 15 * U, Paper, false, StrategyWidth - 24 * U);
	}
	if (bShowSituation)
	{
		const float Divider = 18 * U + StrategyWidth;
		DrawRect(Tile, Divider, 128 * U, U, 46 * U);
		auto Row = [&](float Y, const FString& Text, FLinearColor Color)
		{
			Label(Text, Divider + 12 * U, Y * U, 14 * U, Color, false, Span - StrategyWidth - 24 * U);
		};
		if (Facts.Alive <= 0)
		{
			// 强制调动或溃退会撤销策略。不能把清零快照解释成真实的零距离或持续追踪。
			const auto* Focus = Team.Focus();
			const TCHAR* State = Team.Squad->bIsRouting ? TEXT("溃逃")
				: Sim.GetFactionMacroCommand(Team.Squad->FactionId) == EWSFMacroCommandType::SoundRetreat ? TEXT("鸣金")
				: Focus && Focus->bMarchOrdered ? TEXT("军令行军") : TEXT("待决策");
			Row(151, FString::Printf(TEXT("%s    无主敌    暂无射程覆盖数据"), State), Muted);
		}
		else
		{
			const auto& Sight = Facts.Situation;
			const bool bSeen = Sight.Distance >= 0 && Sight.ObservedUnit != INDEX_NONE;
			FString Enemy = TEXT("无主敌");
			if (bSeen)
			{
				// 内部下标和场景队号可能不同。独立武将没有军团队号，保留本次目视的单位编号即可。
				Enemy = Sim.GetSquads().IsValidIndex(Sight.EnemySquad)
					? FString::Printf(TEXT("主敌 %d 队 · #%d"), Sim.GetSquads()[Sight.EnemySquad].SquadId.GetIndex(), Sight.ObservedUnit + 1)
					: FString::Printf(TEXT("主敌 #%d"), Sight.ObservedUnit + 1);
				Enemy += FString::Printf(TEXT("  %.1f m"), Sight.Distance * 0.01f);
				// 只标记采样时确认的位置。四角留空给单兵索敌菱形和弹道，绝不跟随已失去视野的实时坐标。
				const auto Point = Project(FVector(Sight.Position.X, Sight.Position.Y, Lab.Field.SampleGroundHeight(Sight.Position) + 8));
				if (Point.X > 14 * U && Point.X < Available - 14 * U && Point.Y > 192 * U && Point.Y < Canvas->SizeY - 156 * U)
				{
					for (float X : {-1.0f, 1.0f})
					{
						for (float Y : {-1.0f, 1.0f})
						{
							const auto A = Point.X + X * 13 * U, B = Point.Y + Y * 13 * U;
							DrawLine(A, B, A - X * 6 * U, B, Sky, 2 * U);
							DrawLine(A, B, A, B - Y * 5 * U, Sky, 2 * U);
						}
					}
				}
			}
			Row(134, FString::Printf(TEXT("%s    %s    目击主敌 %d 人    采样帧 %lld"),
				SquadActionName(Sight.Action), *Enemy, Sight.Observers, Decision.SampleFrame), Sky);
			Row(151, FString::Printf(TEXT("报告人数  前%d  左%d  右%d  后%d    感知 %.1f m    接战 %.1f m"),
				Sight.Front, Sight.Left, Sight.Right, Sight.Rear, Sight.DetectionDistance * 0.01f, Sight.EngagementDistance * 0.01f), Paper);
			const FString Band = Sight.FarDistance > 0
				? FString::Printf(TEXT("%.1f–%.1f m"), Sight.NearDistance * 0.01f, Sight.FarDistance * 0.01f) : FString(TEXT("—"));
			// 初筛只统计采样时的射界、冷却与移动条件等。不能等同于本步有攻击意图或已经完成准备。
			Row(168, FString::Printf(TEXT("理想间距 %s    射程覆盖 %d/%d    射击初筛 %d"),
				*Band, Sight.Coverage, Sight.Available, Facts.Shooters), Jade);
		}
	}
	if (!Player->HasMultipleSquads())
	{
		return;
	}
	const auto& Units = Sim.GetUnits();
	auto& D = *Display;
	const auto Faction = Player->GetCommandFaction();
	const int64 Tick = Lab.Battle.GetStepAccumulator().CurrentTickIndex;
	const FVector2D Clip(Canvas->ClipX, Canvas->ClipY);
	const auto Matrix = Canvas->SceneView ? Canvas->SceneView->ViewMatrices.GetWorldToClip() : FMatrix::Identity;
	const bool bNew = D.Session != Lab.Battle.GetSessionRevision();
	// 徽标依赖队员的实时位置和地表。仅当同一逻辑帧连镜头也未变时，才能复用屏幕左缘与重心。
	if (bNew || D.Tick != Tick || D.Revision != Lab.Scenario.Revision || D.Terrain != Sim.GetTerrainRenderRevision()
		|| D.Units != Units.NumUnits || D.Faction != Faction || D.Clip != Clip || D.Projection != Matrix)
	{
		D.Session = Lab.Battle.GetSessionRevision();
		D.Tick = Tick;
		D.Revision = Lab.Scenario.Revision;
		D.Terrain = Sim.GetTerrainRenderRevision();
		D.Units = Units.NumUnits;
		D.Faction = Faction;
		D.Clip = Clip;
		D.Projection = Matrix;
		int32 Count = 0;
		for (const auto& Squad : Sim.GetSquads())
		{
			if (Squad.FactionId != Faction || Squad.AliveCount <= 0)
			{
				continue;
			}
			if (Count == D.Badges.Num())
			{
				D.Badges.AddDefaulted();
			}
			auto& Badge = D.Badges[Count++];
			if (bNew || Badge.Id != Squad.SquadId || Badge.Alive != Squad.AliveCount)
			{
				Badge.Id = Squad.SquadId;
				Badge.Alive = Squad.AliveCount;
				Badge.Title = FString::Printf(TEXT("%d   %s   %d 人"), Badge.Id.GetIndex(),
					*Squad.DisplayName.ToString(), Badge.Alive);
			}
			FVector2f Center = FVector2f::ZeroVector;
			Badge.Left = MAX_dbl;
			for (int32 Unit : Squad.MemberUnitIndices)
			{
				if (Units.bAlive[Unit])
				{
					const auto P = Units.Pos2D[Unit];
					Center += P;
					Badge.Left = FMath::Min(Badge.Left, Project(FVector(P.X, P.Y, Lab.Field.SampleGroundHeight(P) + 80.0f)).X);
				}
			}
			Center /= Squad.AliveCount;
			Badge.Point = Project(FVector(Center.X, Center.Y, Lab.Field.SampleGroundHeight(Center) + 225.0f));
#if WITH_DEV_AUTOMATION_TESTS
			DrawSample.BadgeProjections += Squad.AliveCount + 1;
#endif
		}
		D.Badges.SetNum(Count, EAllowShrinking::No);
	}
	const auto Focus = Player->GetFocusSquad();
	const float Width = FMath::Min(192.0f * U, (Available - 36 * U) / FMath::Max(1, D.Badges.Num()));
	for (int32 I = 0; I < D.Badges.Num(); ++I)
	{
		const auto& Badge = D.Badges[I];
		const auto Id = Badge.Id;
		const bool bSelected = Player->GetSelection().Contains(Id);
		const auto Tint = Id == Focus ? Gold : bSelected ? Jade : Paper;
		const float X = 18 * U + Width * I;
		const auto& Title = Badge.Title;
		DrawRect(Ink, X, 88 * U, Width - 4 * U, 31 * U);
		DrawRect(Tint, X, 117 * U, Width - 4 * U, (bSelected ? 3 : 1) * U);
		Label(Title, X + Width * 0.5f, 103 * U, 17 * U, Tint, true, Width - 12 * U);
		AddHitBox(FVector2D(X, 88 * U), FVector2D(Width - 4 * U, 32 * U),
			FName(*FString::Printf(TEXT("Squad%d"), Id.GetIndex())), true, 12);

		// 编号贴在队伍左侧，避免遮住密集队形中的领袖和调试连线。
		const auto& Point = Badge.Point;
		const double BadgeX = FMath::Min(static_cast<double>(Available), Badge.Left) - 25 * U;
		if (Point.Y > 134 * U && Point.Y < Canvas->SizeY - 158 * U && BadgeX > 13 * U && Point.X < Available)
		{
			DrawRect(Ink, BadgeX - 13 * U, Point.Y - 13 * U, 26 * U, 26 * U);
			Label(FString::FromInt(Id.GetIndex()), BadgeX, Point.Y, 19 * U, Tint, true);
			AddHitBox(FVector2D(BadgeX - 13 * U, Point.Y - 13 * U), FVector2D(26 * U, 26 * U),
				FName(*FString::Printf(TEXT("Badge%d"), Id.GetIndex())), true, 4);
		}
		if (bSelected)
		{
			if (const auto* March = Sim.GetSquadMarch(Id))
			{
				const auto Goal = March->GetGoal();
				const auto Marker = Project(FVector(Goal.X, Goal.Y, Lab.Field.SampleGroundHeight(Goal) + 12.0f));
				DrawLine(Point.X, Point.Y, Marker.X, Marker.Y, Tint.CopyWithNewOpacity(0.5f), U);
				Label(FString::Printf(TEXT("◎ %d"), Id.GetIndex()), Marker.X, Marker.Y, 16 * U, Tint, true);
			}
		}
	}

	FVector2D A, B;
	if (Player->GetSelectionBox(A, B))
	{
		const auto Min = A.ComponentMin(B);
		const auto Size = A.ComponentMax(B) - Min;
		DrawRect(Jade.CopyWithNewOpacity(0.12f), Min.X, Min.Y, Size.X, Size.Y);
		DrawRect(Jade, Min.X, Min.Y, Size.X, U);
		DrawRect(Jade, Min.X, Min.Y + Size.Y, Size.X, U);
		DrawRect(Jade, Min.X, Min.Y, U, Size.Y);
		DrawRect(Jade, Min.X + Size.X, Min.Y, U, Size.Y);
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
	const auto Progress = Scene.GetMarchProgress(Player->GetFocusSquad());
	const auto& Preset = *Scene.GetActivePreset();
	const bool bTactics = Lab.Tactics.Profile != nullptr;
	const auto Phase = Lab.Battle.GetSimulation().GetPhase();
	const bool bDeployment = Phase == EWSFBattlePhase::PreBattleDeployment;
	const bool bFinished = Phase == EWSFBattlePhase::Settlement;
	const bool bCanAdjust = bDeployment || Phase == EWSFBattlePhase::CombatActive;
	const auto Primary = Player->GetFocusSquad();
	const auto* Focus = Lab.Tactics.Focus();
	const auto& Team = Lab.Tactics;
	DrawRect(Ink, 0, 0, W, 82 * U);
	DrawRect(Jade, 24 * U, 15 * U, 4 * U, 23 * U);
	Label(Preset.Title.IsEmpty() ? TEXT("行军实验") : Preset.Title.ToString(), 42 * U, 26 * U, 22 * U, Paper, false, 151 * U);

	// 人数按钮只改变本局在场人数，点中间的数字可通过同一增援或阵亡流程恢复摆放人数。
	using WSFMarchSandbox::EAction;
	const int32 Roster = Team.Squad ? Team.Squad->AliveCount : 0;
	auto SizeButton = [&](EAction Action, float X, float Width, const FString& Title, FLinearColor Tint)
	{
		const FName Id(*FString::FromInt(1 + static_cast<int32>(Action)));
		AddHitBox(FVector2D(X, 10) * U, FVector2D(Width, 29) * U, Id, true, 10);
		DrawRect(Tile, X * U, 10 * U, Width * U, 29 * U);
		Label(Title, (X + Width * 0.5f) * U, 24 * U, 17 * U, Tint, true, (Width - 4) * U);
	};
	SizeButton(EAction::FewerMembers, 197, 31, TEXT("−"), Roster > 1 ? Jade : Muted);
	SizeButton(EAction::DefaultMembers, 231, 68, FString::Printf(TEXT("%d 人"), Roster), Options.PrimarySquadSize > 0 ? Gold : Paper);
	SizeButton(EAction::MoreMembers, 302, 31, TEXT("+"), Jade);
	const int64 Frame = Lab.Battle.GetStepAccumulator().CurrentTickIndex;
	const bool bAutoCombat = bTactics && Preset.TacticalContactDistance > 0.0f;
	const TCHAR* PhaseText = bDeployment ? (bAutoCombat ? TEXT("接敌前行军") : TEXT("战术布阵"))
		: bFinished ? TEXT("战斗结束") : Phase == EWSFBattlePhase::Pursuit ? TEXT("追击")
		: Player->IsFixedCombat() ? TEXT("定位交战 · 禁止移动")
		: Progress.Status == EWSFMarchStatus::Blocked ? TEXT("移动受阻")
		: Progress.Status == EWSFMarchStatus::Marching ? TEXT("交战中移动") : TEXT("自主交战");
	const FString Summary = bTactics
		? FString::Printf(TEXT("%s    帧 %04lld    %s    在场 %d / %d"), PhaseText, Frame, *Team.LeaderLabel(),
			Roster, Team.Squad ? Team.Squad->InitialCount : 0)
		: FString::Printf(TEXT("帧 %04lld     路线 %02d     到达 %d / %d     受阻 %d     推挤 %d 帧"),
			Frame, Scene.Revision, Progress.Arrived, Progress.Total, Progress.Stranded, Scene.PushFrames);
	Label(Summary, W * 0.5f, 25 * U, 17 * U, Progress.Stranded ? Gold : Paper, true, 580 * U);
	Label(Player->GetFeedback(), W - 174 * U, 25 * U, 16 * U, Gold, true, 320 * U);

	// 每页四个兵种。翻页不触发部署，键盘轮换或外部改令时跟随当前选项。
	const auto Names = Scene.GetTroopNames();
	const FName Troop = Team.Squad ? Team.Squad->TroopRowName : NAME_None;
	const int32 Selected = Names.IndexOfByKey(Troop);
	PageCount = FMath::Max(1, FMath::DivideAndRoundUp(Names.Num(), 4));
	if (LastSelectedTroop != Troop || TroopPage >= PageCount)
	{
		LastSelectedTroop = Troop;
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
	int32 FirstCapability = INDEX_NONE;
	const auto Capabilities = WSFMarchSandbox::CombatCapabilities();
	if (bTactics)
	{
		// 状态变化时保留行军、推挤和地表读数。行为详情由独立面板展示，收起后仍可观察脚下地形。
		FString Detail = Progress.Total > 0
			? FString::Printf(TEXT("到达 %d / %d    受阻 %d    "), Progress.Arrived, Progress.Total, Progress.Stranded)
			: FString();
		Detail += FString::Printf(TEXT("推挤 %d 帧"), Scene.PushFrames);
		if (Focus)
		{
			const auto& Units = Lab.Battle.GetSimulation().GetUnits();
			const int32 Unit = Team.Squad->MemberUnitIndices[Focus->Member];
			const auto Point = Units.Pos2D[Unit];
			const auto Cell = Field.WorldToCell(Point);
			if (Field.IsValidCell(Cell))
			{
				Detail += FString::Printf(TEXT("    %d 号  %s ×%.1f    坡 %.0f°    %.2f m/s"),
					Focus->Member + 1, *Lab.GroundName(Cell), Lab.GroundCost(Cell),
					Lab.SlopeDegrees(Point), Units.Vel2D[Unit].Size() * 0.01f);
			}
		}
		// 多军团对抗复用本次已采集的战术快照。主动离槽接战也会增大偏差，不能当作纯击退距离。
		if (Player->HasMultipleSquads() && Team.Squad)
		{
			if (RecoverySession != Lab.Battle.GetSessionRevision() || RecoverySquad != Primary)
			{
				RecoverySession = Lab.Battle.GetSessionRevision();
				RecoverySquad = Primary;
				Recovery = {};
			}
			const int32 Close = Team.Sample.Close;
			const float Distance = Team.Sample.Distance;
			if (!bDeployment)
			{
				Recovery.Sample(Frame, Team.Sample.bStaggered, Close, Roster, Distance);
				Detail = FString::Printf(TEXT("士气 %.0f   归槽 %d/%d   最大偏离 %.1f m"),
					Team.Squad->CurrentMorale, Close, Roster, Distance * 0.01f);
				if (Recovery.Hit != INDEX_NONE)
				{
					const bool bDone = Recovery.Recovered != INDEX_NONE;
					const int64 Elapsed = (bDone ? Recovery.Recovered : Frame) - Recovery.Hit;
					Detail += FString::Printf(TEXT("   峰值 %.1f m   %s %.1f s"), Recovery.Peak * 0.01f,
						bDone ? TEXT("已恢复") : TEXT("恢复中"), Elapsed / 30.0);
				}
			}
		}
		Label(Detail, W * 0.5f, 59 * U, 16 * U, Paper, true, 580 * U);
		// 观察成员的内置战斗能力逐个列出。编号始终相对于完整能力表，隐藏项目不会改变按钮所指的标签。
		TArray<int32, TInlineAllocator<6>> Visible;
		for (int32 I = 0; Focus && I < Capabilities.Num(); ++I)
		{
			if (Player->IsSuppressed(Capabilities[I].Tag) || Scene.HasCapability(Primary, Focus->Member, Capabilities[I].Tag))
			{
				Visible.Add(I);
			}
		}
		if (!Visible.IsEmpty())
		{
			const float Width = FMath::Min(85.0f, 252.0f / Visible.Num()) * U;
			float X = W - 23 * U - Visible.Num() * Width;
			Label(TEXT("能力"), X - 26 * U, 59 * U, 15 * U, Muted, true, 42 * U);
			for (int32 I : Visible)
			{
				const bool bDisabled = Player->IsSuppressed(Capabilities[I].Tag);
				const bool bEnabled = Scene.IsCapabilityEnabled(Primary, Focus->Member, Capabilities[I].Tag);
				// 其他系统暂时封禁的能力仍可见，只有本实验施加的禁用可以从这里解除。
				if (bDisabled || bEnabled)
				{
					if (FirstCapability == INDEX_NONE)
					{
						FirstCapability = I;
					}
					if (bCanAdjust)
					{
						const FName Id(*FString::Printf(TEXT("Ability%d"), I));
						AddHitBox(FVector2D(X, 45 * U), FVector2D(Width - 4 * U, 29 * U), Id, true, 10);
					}
				}
				DrawRect(Tile, X, 45 * U, Width - 4 * U, 29 * U);
				Label(Capabilities[I].Name, X + Width * 0.5f - 2 * U, 59 * U, 16 * U,
					bDisabled ? Coral : bEnabled ? Jade : Muted, true, Width - 6 * U);
				if (bDisabled)
				{
					DrawRect(Coral, X + 4 * U, 59 * U, Width - 12 * U, 1.5f * U);
				}
				X += Width;
			}
		}
	}
	else if (View.March && !View.March->GetMembers().IsEmpty())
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
	if (!bTactics && !Preset.SlopeSamples.IsEmpty())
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
		: TEXT("右键移动    ·    滚轮缩放    ·    金圈提示推挤    ·    点击门标记切换通行");
	FIntPoint Cell = FIntPoint::ZeroValue;
	float PointerX, PointerY;
	if (bTactics && !bFlow)
	{
		Hint = TEXT("金标 领袖    青框 槽位    红线 索敌    ·    点右上角能力禁用或恢复    ·    ");
		Hint += !bCanAdjust ? TEXT("R 重置") : !bDeployment ? TEXT("右键整队移动，到位后自主交战")
			: bAutoCombat ? TEXT("右键整队移动，接敌自动开战") : TEXT("右键整队移动，回车开战");
	}
	if (!Preset.WaterRegions.IsEmpty() && !bFlow)
	{
		Hint = bDeployment ? TEXT("Enter 开战后水流开始演算    数字键开闸    右键移动")
			: TEXT("数字键开闸    右键移动    F3 查看通行    R 恢复初始水位");
	}
	bool bHoverCell = false;
	if (Player->GetMousePosition(PointerX, PointerY) && PointerY > 82 * U && PointerY < Top
		&& (!bTactics || !Player->ShowInspector() || PointerX < W - WSFMarchSandbox::InspectorWidth * U)
		&& Player->ResolveCell(FVector2D(PointerX, PointerY), Cell))
	{
		bHoverCell = true;
		using namespace WSFSandboxNavigation;
		const auto State = View.Sample(Cell.X, Cell.Y);
		const FString Cost = State == ECellState::Reachable
			? FString::Printf(TEXT("可达   积分 %.1f"), View.Flow.GetCellIntegrationCost(Cell.X, Cell.Y))
			: State == ECellState::Blocked ? TEXT("禁行") : State == ECellState::Unknown ? TEXT("等待流场") : TEXT("可站立，无路可达");
		Hint = FString::Printf(TEXT("格 (%d, %d)    %s ×%.1f    高 %.1f m    坡 %.0f°    %s    |    %s"),
			Cell.X, Cell.Y, *Lab.GroundName(Cell), Lab.GroundCost(Cell), Field.GetCell(Cell).BaseHeight * 0.01f,
			Lab.SlopeDegrees(Field.CellToWorldCenter(Cell.X, Cell.Y)), *Cost, bFlow ? *Legend : TEXT("右键移动    滚轮缩放    金圈 推挤"));
		if (!Preset.WaterRegions.IsEmpty())
		{
			const auto& Env = Lab.Battle.GetSimulation().GetEnvironmentSimulator();
			Hint = FString::Printf(TEXT("格 (%d, %d)    高程 %.0f cm    %s %.1f cm    深水线 %.0f cm    %s    %s"),
				Cell.X, Cell.Y, Field.GetCell(Cell).BaseHeight, Lab.Battle.GetSimulation().GetCellElement(Cell).bFrozenSurface ? TEXT("冰下") : TEXT("水深"), Env.GetWaterDepth(Field.GetCellIndex(Cell)),
				Env.DefaultDeepWaterThreshold, *Cost, bDeployment ? TEXT("Enter 开战后水流开始演算") : TEXT("右键移动"));
		}
	}
	if (Player->HasMultipleSquads() && !bFlow && Preset.WaterRegions.IsEmpty())
	{
		Hint = FString::Printf(TEXT("%s   Y 换边   P 对手前出   右键移动 %d 队，拖出朝向   主选 %d"),
			Player->IsOpponent() ? TEXT("对手") : TEXT("我方"),
			Player->GetSelection().Num(), Primary.GetIndex());
	}
	if (Preset.bCombatInspection && !bFlow)
	{
		const TCHAR* Motion = !bCanAdjust ? TEXT("R 重新布阵")
			: Player->IsFixedCombat() ? TEXT("定位禁止移动，R 重置后按 M 切换")
			: Player->FixedDeployment() ? TEXT("右键布阵，开战后禁止移动") : TEXT("右键移动或拖出朝向");
		Hint = FString::Printf(TEXT("%s   Y 换边   %s   数字键切换障碍   %s"), Player->IsOpponent() ? TEXT("对手") : TEXT("我方"), Motion,
			bDeployment ? TEXT("Shift+M 重开主队单人定位") : TEXT("改弹道、散布会重开"));
	}
	const bool bEnvironment = Preset.bCombatInspection && !Preset.InspectionLightCells.IsEmpty();
	if (bEnvironment && !bFlow)
	{
		Hint = bDeployment ? FString::Printf(TEXT("布阵时选择昼夜    M %s    T 换兵    Enter 开战并锁定时辰"),
			Player->FixedDeployment() ? TEXT("定位交战") : TEXT("自由交战"))
			: TEXT("点铺油或点火后右键落笔    方括号调风    F4 切换详情    R 重新布阵");
		if (bHoverCell)
		{
			const auto& Sim = Lab.Battle.GetSimulation();
			const auto& Surface = Sim.GetCellElement(Cell);
			const auto Type = static_cast<EWSFBuiltinElementType>(Surface.ElementIndex);
			const TCHAR* Status = Type == EWSFBuiltinElementType::Fire ? TEXT("燃烧")
				: Type == EWSFBuiltinElementType::FlammableOil ? TEXT("油料")
				: Type == EWSFBuiltinElementType::DenseSmoke ? TEXT("烟雾")
				: Type == EWSFBuiltinElementType::MudBog ? TEXT("泥泞")
				: Surface.bScorchedInert ? TEXT("焦土") : TEXT("无附着");
			Hint = FString::Printf(TEXT("格 (%d,%d)  %s  %s  剩余 %d 步  水深 %.1f cm"), Cell.X, Cell.Y,
				*Lab.GroundName(Cell), Status, int32(Surface.RemainingTicks), Sim.GetEnvironmentSimulator().GetWaterDepth(Field.GetCellIndex(Cell)));
		}
		if (Player->IsTool(EAction::Oil) || Player->IsTool(EAction::Ignite))
		{
			Hint = FString(Player->IsTool(EAction::Oil) ? TEXT("右键铺油    ") : TEXT("右键点火    "))
				+ (bHoverCell ? Hint : FString(TEXT("再按工具取消")));
		}
	}
	if (Player->IsTool(EAction::Impact)) { Hint = TEXT("右键重击单格冰面    破冰后自动暂停    回暖后按空格继续"); }
	if (Player->IsTool(EAction::RaiseBed)) { Hint = TEXT("右键选择河床中心    再按一次按钮取消"); }
	if (Player->IsTool(EAction::Levee))
	{
		const auto Start = Player->GetLeveeStart();
		Hint = Start.IsSet() ? FString::Printf(TEXT("起点 (%d,%d)    右键选终点，沿横轴或纵轴筑堤    再按按钮取消"), Start->X, Start->Y)
			: TEXT("右键选择堤坝起点    再按一次按钮取消");
	}
	Label(TEXT("WASD 平移    ·    ") + Hint, 24 * U, Top + 21 * U, 15 * U, Muted, false, W - 270 * U);
	Label(Player->HasMultipleSquads() ? TEXT("Shift+R 恢复初始剧本") : TEXT("调人数保留战局，换兵种重开"), W - 226 * U, Top + 21 * U, 15 * U, Muted);

	const auto& Gates = Scene.GetGates();
	const int32 QuickGates = (bDeployment || ((Preset.bCombatInspection || !Preset.WaterRegions.IsEmpty()) && bCanAdjust)) ? FMath::Min(Gates.Num(), 9) : 0;
	const int32 CostIndex = Preset.CostPaletteIndex;
	const bool bWithCost = View.Costs.PaletteTraversalCosts.IsValidIndex(CostIndex);
	const float Gap = 7 * U;
	const float Left = 22 * U;
	int32 Col = 0;
	const bool bCommand = Player->HasMultipleSquads() && bTactics;
	const bool bAdjustWidth = !Gates.IsEmpty() && !Preset.WaterRegions.ContainsByPredicate([](const auto& R) { return !R.DamGate.IsNone(); });
	const bool bHydrology = !Preset.WaterRegions.IsEmpty() && !Preset.bCombatInspection;
	const int32 LowerColumns = bEnvironment ? 11 : Preset.bCombatInspection ? 6 : bHydrology ? 7 : bCommand ? 5 + bAdjustWidth : (bTactics ? 7 : 4) + !Gates.IsEmpty() + bWithCost;
	auto Button = [&](EAction Action, int32 Row, const FString& Text, FLinearColor Tint, int32 Gate = INDEX_NONE, bool bEnabled = true)
	{
		const int32 Columns = Row == 0 ? 5 + QuickGates + (bTactics ? 2 : 0) : LowerColumns;
		const float Width = (W - 2 * Left + Gap) / Columns - Gap;
		const float X = Left + Col++ * (Width + Gap);
		const float Y = Top + (40 + Row * 47) * U;
		const float Height = 39 * U;
		const bool bAccent = bEnabled && Action == EAction::March;
		const FName Id = Gate >= 0 ? FName(*FString::Printf(TEXT("Quick%d"), Gate))
			: FName(*FString::FromInt(1 + static_cast<int32>(Action)));
		if (bEnabled)
		{
			AddHitBox(FVector2D(X, Y), FVector2D(Width, Height), Id, true, 10);
		}
		float MouseX, MouseY;
		const bool bHover = bEnabled && PlayerOwner->GetMousePosition(MouseX, MouseY)
			&& MouseX >= X && MouseX < X + Width && MouseY >= Y && MouseY < Y + Height;
		DrawRect(bAccent ? Jade : bHover ? FLinearColor(0.07f, 0.15f, 0.19f) : Tile, X, Y, Width, Height);
		Label(Text, X + Width * 0.5f, Y + Height * 0.5f, 17 * U, bAccent ? Ink : bEnabled ? Tint : Muted, true, Width - 8 * U);
	};

	Button(EAction::March, 0, bFinished ? TEXT("战斗结束")
		: !Lab.Battle.IsBattlePaused() ? TEXT("空格  暂停") : bDeployment ? TEXT("空格  行军") : TEXT("空格  继续"),
		Paper, INDEX_NONE, !bFinished);
	for (int32 I = 0; I < QuickGates; ++I)
	{
		const auto& Gate = Gates[I];
		const FString Name = Gate.Label.IsEmpty() ? Gate.Key.ToString() : Gate.Label.ToString();
		if (Preset.WaterRegions.ContainsByPredicate([&](const auto& R) { return R.DamGate == Gate.Key; }))
		{
			Button(EAction::ToggleGate, 0, FString::Printf(TEXT("%d  %s%s"), I + 1, *Name,
				Gate.bClosed ? TEXT("放水") : TEXT("已开")), Gate.bClosed ? Gold : Muted, I, Gate.bClosed);
		}
		else if (Preset.bCombatInspection)
		{
			Button(EAction::ToggleGate, 0, FString::Printf(TEXT("%d  %s%s"), I + 1, *Name, Gate.bClosed ? TEXT(" ●") : TEXT("")), Gate.bClosed ? Gold : Paper, I);
		}
		else
		{
			Button(EAction::ToggleGate, 0, FString::Printf(TEXT("%d  %s%s"), I + 1,
				Gate.bClosed ? TEXT("开") : TEXT("关"), *Name), Paper, I);
		}
	}
	Button(EAction::Flow, 0, bFlow ? TEXT("F3  隐藏流场") : TEXT("F3  查看流场"), bFlow ? Jade : Paper);
	Button(EAction::Step, 0, TEXT("N  单步"), Paper, INDEX_NONE, !bFinished);
	Button(EAction::Speed, 0, FString::Printf(TEXT("V  %.1f 倍速"), Lab.Battle.GetUserBattleTimeScale()), Paper);
	Button(EAction::Reset, 0, TEXT("R  重置"), Gold);
	if (bTactics)
	{
		Button(EAction::Focus, 0, Player->IsTracking() ? TEXT("H  恢复全景") : TEXT("H  跟拍编队"), Jade);
		Button(EAction::Inspect, 0, Player->ShowInspector() ? TEXT("Q  收起调试") : TEXT("Q  查看队伍"), Jade);
	}

	if (bCanAdjust && (Preset.bAllowMarch || bEnvironment))
	{
		AddHitBox(FVector2D(0, 82 * U), FVector2D(W, Top - 82 * U), TEXT("Field"), true);
	}
	Col = 0;
	if (bHydrology)
	{
		const bool bLive = Phase == EWSFBattlePhase::CombatActive;
		Button(EAction::Troop, 1, FString::Printf(TEXT("T  换兵种 · %s"), *Lab.TroopLabel(Troop)), Jade);
		Button(EAction::RaiseBed, 1, Player->IsTool(EAction::RaiseBed) ? TEXT("U  取消抬升") : TEXT("U  抬升河床"), Jade, INDEX_NONE, bLive);
		Button(EAction::Levee, 1, Player->IsTool(EAction::Levee) ? TEXT("取消筑堤") : TEXT("筑堤导流"), Paper, INDEX_NONE, bLive);
		const bool bCold = Lab.Battle.GetSimulation().GetEnvironment().AmbientColdness
			>= Lab.Battle.GetSimulation().GetEnvironmentSimulator().HydrologyConfig.FreezingColdThreshold;
		Button(EAction::Freeze, 1, bCold ? TEXT("严寒中") : TEXT("降温结冰"), Jade, INDEX_NONE, bLive && !bCold);
		Button(EAction::Impact, 1, Player->IsTool(EAction::Impact) ? TEXT("取消重击") : TEXT("重击破冰"), Coral, INDEX_NONE, bLive);
		Button(EAction::Thaw, 1, TEXT("回暖解冻"), Gold, INDEX_NONE, bLive);
		Button(EAction::Combat, 1, bDeployment ? TEXT("Enter  开战") : PhaseText, Gold, INDEX_NONE, bDeployment && !bAutoCombat);
		return;
	}
	if (bEnvironment)
	{
		const auto& Sim = Lab.Battle.GetSimulation();
		const auto& State = Sim.GetEnvironment();
		const bool bNight = State.IsNightBattle();
		const bool bFog = State.WeatherTag.MatchesTag(WSFTags::Weather::DenseFog);
		const bool bLit = Sim.GetCellElement(Preset.InspectionLightCells[0]).bStaticLightSource;
		Button(EAction::DayNight, 1, bNight ? TEXT(",  子夜") : TEXT(",  白昼"), Sky, INDEX_NONE, bDeployment);
		const bool bRain = State.WeatherTag.MatchesTag(WSFTags::Weather::HeavyRain);
		Button(EAction::Fog, 1, bFog ? TEXT(".  散雾") : TEXT(".  起雾"), Sky, INDEX_NONE, bCanAdjust);
		Button(EAction::Rain, 1, bRain ? TEXT("停雨") : TEXT("降雨"), Sky, INDEX_NONE, bCanAdjust);
		Button(EAction::Campfire, 1, bLit ? TEXT("/  篝火亮") : TEXT("/  篝火灭"), bLit ? Gold : Paper, INDEX_NONE, bCanAdjust);
		Button(EAction::Smoke, 1, TEXT("O  施放浓烟"), Paper, INDEX_NONE, Player->ShowBallistics() && Phase == EWSFBattlePhase::CombatActive);
		const bool bLive = Phase == EWSFBattlePhase::CombatActive;
		const auto D = State.WindDirection;
		const TCHAR* Heading = FMath::Abs(D.X) >= FMath::Abs(D.Y) ? (D.X >= 0 ? TEXT("右") : TEXT("左"))
			: D.Y >= 0 ? TEXT("下") : TEXT("上");
		Button(EAction::WindDirection, 1, FString::Printf(TEXT("[  吹向%s"), Heading), Sky, INDEX_NONE, bCanAdjust);
		Button(EAction::WindStrength, 1, FString::Printf(TEXT("]  风力 %.0f%%"), State.WindStrength * 100), Sky, INDEX_NONE, bCanAdjust);
		Button(EAction::Oil, 1, Player->IsTool(EAction::Oil) ? TEXT("取消铺油") : TEXT("铺油"), Gold, INDEX_NONE, bLive);
		Button(EAction::Ignite, 1, Player->IsTool(EAction::Ignite) ? TEXT("取消点火") : TEXT("点火"), Coral, INDEX_NONE, bLive);
		Button(EAction::Illumination, 1, Player->ShowIllumination() ? TEXT("F5  夜视开") : TEXT("F5  夜视关"), Jade);
		Button(EAction::Combat, 1, bDeployment ? TEXT("Enter  开战") : PhaseText, Gold, INDEX_NONE, bDeployment && !bAutoCombat);
		return;
	}
	if (Preset.bCombatInspection)
	{
		Button(EAction::Trajectory, 1, Options.TrajectoryOverride == EWSFProjectileTrajectory::DirectFlat ? TEXT("Z  远程平射")
			: Options.TrajectoryOverride == EWSFProjectileTrajectory::ParabolicArc ? TEXT("Z  远程抛射") : TEXT("Z  原始弹道"), Jade);
		Button(EAction::Scatter, 1, Options.bDisableScatter ? TEXT("I  无散布") : TEXT("I  正常散布"), Paper);
		Button(EAction::Motion, 1, Player->FixedDeployment() ? TEXT("M  定位交战") : TEXT("M  自由交战"), Paper, INDEX_NONE, bDeployment);
		Button(EAction::Smoke, 1, TEXT("O  施放浓烟"), Paper, INDEX_NONE, Player->ShowBallistics() && Phase == EWSFBattlePhase::CombatActive);
		Button(EAction::Ballistics, 1, Player->ShowBallistics() ? TEXT("F4  战斗诊断") : TEXT("F4  队伍详情"), Jade);
		Button(EAction::Combat, 1, bDeployment ? TEXT("Enter  开战") : PhaseText, Gold, INDEX_NONE, bDeployment && !bAutoCombat);
		return;
	}
	if (bTactics)
	{
		const auto* Layout = Scene.GetFormationProfile(Primary);
		const FString LayoutName = Layout ? (Layout->DisplayName.IsEmpty() ? Layout->GetName() : Layout->DisplayName.ToString())
			: TEXT("未配置");
		const bool bActive = Focus && bCanAdjust;
		const bool bLeader = Focus && (Focus->Leader == EWSFLeaderState::Active || Focus->Leader == EWSFLeaderState::Separated);
		Button(EAction::Formation, 1, TEXT("F  ") + LayoutName, Jade,
			INDEX_NONE, bActive && !Preset.FormationChoices.IsEmpty());
		Button(EAction::ToggleLeader, 1, bLeader ? TEXT("L  卸任领袖") : TEXT("L  任命领袖"), Gold, INDEX_NONE, bActive);
		Button(EAction::NextLeader, 1, TEXT("K  轮换领袖"), Paper, INDEX_NONE, bActive && (!bLeader || Roster > 1));
		const bool bSwitch = Capabilities.IsValidIndex(FirstCapability);
		const bool bRestore = bSwitch && Player->IsSuppressed(Capabilities[FirstCapability].Tag);
		const FString Toggle = bSwitch ? FString::Printf(TEXT("J  %s%s"), bRestore ? TEXT("恢复") : TEXT("禁用"),
			Capabilities[FirstCapability].Name) : TEXT("暂无能力");
		Button(EAction::Capability, 1, Toggle, bRestore ? Coral : Paper, INDEX_NONE, bActive && bSwitch);
	}
	else
	{
		Button(EAction::Troop, 1, FString::Printf(TEXT("T  切换兵种  ·  %s"), *Lab.TroopLabel(Troop)), Jade);
	}
	if (bCommand)
	{
		if (bAdjustWidth)
		{
			Button(EAction::Narrow, 1, FString::Printf(TEXT("E  门宽 %.1f m"), Gates[0].Width * 0.01f), Paper);
		}
		Button(EAction::Combat, 1, bDeployment ? (bAutoCombat ? TEXT("接敌自动开战") : TEXT("Enter  开战"))
			: PhaseText, Gold, INDEX_NONE, bDeployment && !bAutoCombat);
		return;
	}
	Button(EAction::Radius, 1, FString::Printf(TEXT("B  半径 %.0f cm"), View.Body.Radius), Options.CollisionRadius >= 0 ? Gold : Paper);
	const FString Slope = View.Body.MaxClimbHeightDelta < 0 ? TEXT("X  爬坡不限")
		: FString::Printf(TEXT("X  爬坡上限 %.0f°"), FMath::RadiansToDegrees(FMath::Atan(View.Body.MaxClimbHeightDelta / Field.CellSize)));
	Button(EAction::Slope, 1, Slope, Options.MaxSlopeDegrees >= 0 ? Gold : Paper);
	if (!Gates.IsEmpty())
	{
		Button(EAction::Narrow, 1, FString::Printf(TEXT("E  门宽 %.1f m"), Gates[0].Width * 0.01f), Options.GateWidth >= 0 ? Gold : Paper);
	}
	if (bWithCost)
	{
		Button(EAction::Cost, 1, FString::Printf(TEXT("C  %s ×%.1f"), *Lab.TerrainName(CostIndex),
			View.Costs.PaletteTraversalCosts[CostIndex]), !Options.bUniformCost && Options.TerrainCost >= 0 ? Gold : Paper);
	}
	Button(EAction::Ground, 1, Options.bUniformCost ? TEXT("G  统一代价 ×1") : TEXT("G  地表代价开启"),
		Options.bUniformCost ? Gold : Paper);
}

void AWSFMarchSandboxHUD::DrawHUD()
{
	using namespace WSFMarchUI;
	Super::DrawHUD();
	if (!Canvas)
	{
		return;
	}
	Scale = WSFMarchSandbox::ViewScale(Canvas->SizeX, Canvas->SizeY);
	const auto* Player = Cast<AWSFMarchSandboxController>(PlayerOwner);
	const auto* Scene = Player ? Player->GetScenario() : nullptr;
	if (!Scene || !Scene->IsReady())
	{
		const FString Message = Scene ? Scene->LastMessage : TEXT("请放置唯一的战术场景入口");
		Label(Message + TEXT("    ·    R 重试"), Canvas->SizeX * 0.5f, 42 * Scale, 20 * Scale,
			Coral, true, Canvas->SizeX * 0.95f);
		return;
	}
#if WITH_DEV_AUTOMATION_TESTS
	const double Start = DrawSample.bEnabled ? FPlatformTime::Seconds() : 0;
	DrawSample.BadgeProjections = 0;
#endif
	if (!Display)
	{
		Display = MakeShared<WSFMarchSandbox::FMarchDisplay>();
	}
	const WSFMarchSandbox::FReadout Readout(*Scene, Player->GetObservedMember(), Player->GetFocusSquad(),
		&Display->Tactics, Player->ShowInspector(), Player->HasMultipleSquads());
	DrawField(Readout, Player->ShowFlow());
	const auto& Sim = Readout.Battle.GetSimulation();
	if (Player->ShowIllumination())
	{
		FWSFBattleVisualDebugger::DrawNightIllumination(Canvas, Sim, Player->GetFocusSquad());
	}
	if (Player->ShowInspector())
	{
		for (const FIntPoint Cell : Scene->GetActivePreset()->InspectionLightCells)
		{
			const auto P = Readout.Field.CellToWorldCenter(Cell.X, Cell.Y);
			const auto At = Project(FVector(P.X, P.Y, Sim.SampleSurfaceHeight(P) + 10));
			const bool bLit = Sim.GetCellElement(Cell).bStaticLightSource;
			DrawRect(Ink, At.X - 39 * Scale, At.Y - 11 * Scale, 78 * Scale, 22 * Scale);
			Label(bLit ? TEXT("篝火 · 亮") : TEXT("篝火 · 灭"), At.X, At.Y, 15 * Scale, bLit ? Gold : Muted, true);
		}
	}
	DrawSquadSelection(Readout);
	if (Player->ShowInspector() && Player->ShowBallistics())
	{
		DrawBallistics(Readout);
	}
	else if (Player->ShowInspector() && Readout.Tactics.Profile)
	{
		DrawInspector(Readout);
	}
	DrawPanel(Readout, Player->ShowFlow());
#if WITH_DEV_AUTOMATION_TESTS
	if (DrawSample.bEnabled)
	{
		DrawSample.Milliseconds = 1000 * (FPlatformTime::Seconds() - Start);
		++DrawSample.Serial;
		const auto& Team = Readout.Tactics;
		DrawSample.StatusQueries = Team.StatusQueries;
		DrawSample.bHit = Team.bCacheHit;
		DrawSample.Members = Team.Members.Num();
		DrawSample.Leader = Team.Leader == INDEX_NONE ? INDEX_NONE : Team.Members[Team.Leader].Member;
		DrawSample.MemberCapacity = Team.Members.Max();
		DrawSample.Badges = Display->Badges.Num();
	}
#endif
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
	// 面板和门使用命中框。地面框选和右键移动由控制器统一处理。
	if (BoxName == TEXT("PreviousMembers") || BoxName == TEXT("NextMembers"))
	{
		MemberPage = (MemberPage + (BoxName == TEXT("NextMembers") ? 1 : MemberPageCount - 1)) % MemberPageCount;
		return;
	}
	if (BoxName == TEXT("CollapseInspector"))
	{
		Player->ExecuteAction(EAction::Inspect);
		return;
	}
	if (BoxName == TEXT("Field") || BoxName == TEXT("Inspector"))
	{
		return;
	}
	FString Id = BoxName.ToString();
	if ((Id.RemoveFromStart(TEXT("Squad")) || Id.RemoveFromStart(TEXT("Badge"))) && Player->GetScenario())
	{
		Player->SelectSquad(Player->GetScenario()->GetSquadByNumber(FCString::Atoi(*Id)),
			Player->IsInputKeyDown(EKeys::LeftShift) || Player->IsInputKeyDown(EKeys::RightShift));
	}
	else if (Id.RemoveFromStart(TEXT("Gate")) || Id.RemoveFromStart(TEXT("Quick")))
	{
		Player->ExecuteAction(EAction::ToggleGate, FCString::Atoi(*Id));
	}
	else if (Id.RemoveFromStart(TEXT("Member")))
	{
		Player->ExecuteAction(EAction::Observe, FCString::Atoi(*Id));
	}
	else if (Id.RemoveFromStart(TEXT("Ability")))
	{
		Player->ExecuteAction(EAction::Capability, FCString::Atoi(*Id));
	}
	else if (Id.RemoveFromStart(TEXT("Troop")))
	{
		Player->ExecuteAction(EAction::ChooseTroop, FCString::Atoi(*Id));
	}
	else
	{
		const int32 Value = FCString::Atoi(*Id) - 1;
		if (Value >= 0 && Value < static_cast<int32>(EAction::Count))
		{
			Player->ExecuteAction(static_cast<EAction>(Value));
		}
	}
}
