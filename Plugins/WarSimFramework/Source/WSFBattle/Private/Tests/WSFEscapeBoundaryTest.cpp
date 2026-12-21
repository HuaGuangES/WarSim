// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 截取同一份军令复演第 2300 帧的六人局部关系。固定领袖只提供槽位参考，不参与交战。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEscapeBoundaryTest, "WarSim.M2.Battle.Tactics.EscapeBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEscapeBoundaryTest::RunTest(const FString&)
{
	const FVector2f Origin(385.95f, 631.32f);
	const FVector2f Slot(420.94f, 59.36f);
	const FVector2f Threats[] = {
		{676.65f, 599.99f}, {637.99f, 670.03f}, {624.25f, 748.84f},
		{238.92f, 579.15f}, {271.37f, 506.02f}
	};
	const FWSFSquadId Shooter(1), Leader(2);
	const FWSFFactionId Left(1), Right(2);
	for (const bool bClosed : {false, true})
	{
		FWSFBattleField25D Field;
		Field.Initialize(41, 41, 100, {-2050, -2050});
		FWSFBattleInitContext Context;
		Context.RandomSeed = 102;
		Context.LeftSideFactionId = Left;
		Context.RightSideFactionId = Right;
		Context.ParticipatingSquads.Add({Shooter, Left, TEXT("Ranged"), 1, Origin, 0});
		Context.ParticipatingSquads.Add({Leader, Left, TEXT("Anchor"), 1, Slot - FVector2f(0, 1000), 0});
		for (int32 I = 0; I < UE_ARRAY_COUNT(Threats); ++I)
		{
			Context.ParticipatingSquads.Add({FWSFSquadId(3 + I), Right, TEXT("Threat"), 1, Threats[I], 180});
		}

		FWSFTroopTableRow Ranged, Anchor, Threat;
		Ranged.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Ranged.AttackRange = 1800;
		Ranged.CollisionRadius = 40;
		auto* Profile = NewObject<UWSFBehaviorProfile>();
		Profile->SetupRanged();
		Profile->AvoidDistance = 300;
		Profile->SafeDistance = 700;
		Profile->Discipline.FreeRadius = 300;
		Profile->Discipline.Limit = 600;
		Profile->Discipline.ReleaseRadius = 200;
		auto* Plan = NewObject<UWSFTactic>();
		Plan->Name = TEXT("自保");
		auto& Stage = Plan->Stages.AddDefaulted_GetRef();
		Stage.Name = TEXT("受压");
		Stage.Rules = Profile->Rules;
		Profile->Tactics.Add(Plan);
		Ranged.BehaviorProfile = Profile;
		auto* Guard = NewObject<UWSFBehaviorProfile>();
		Guard->SetupEscort();
		Anchor.BehaviorProfile = Guard;
		// 原始坐标只保留到百分之一厘米，略收敌方半径避免取整后两人初始重叠。
		Threat.CollisionRadius = 39.9f;
		Threat.AttackRange = 120;
		Anchor.MoveSpeed = Threat.MoveSpeed = Threat.AttackDamage = 0;

		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("装配受压对照"), Sim.InitializeBattle(Context, Field,
			{{TEXT("Ranged"), Ranged}, {TEXT("Anchor"), Anchor}, {TEXT("Threat"), Threat}}, {})))
		{
			return false;
		}
		Sim.SetOpponentAIDirector(nullptr);
		auto* Group = NewObject<UWSFGroupDefinition>();
		Group->LeaderSquadNumber = Leader.Value;
		auto* Line = NewObject<UWSFFormationProfile>();
		Line->Layout = EWSFSlotLayout::Line;
		Line->bCompressAtObstacles = false;
		Group->Squads.Add({Leader.Value, FVector2D::ZeroVector, Line});
		Group->Squads.Add({Shooter.Value, FVector2D(0, 1000), Line});
		FString Reason;
		if (!Sim.ConfigureGroup(*Group, Reason))
		{
			AddError(Reason);
			return false;
		}
		if (bClosed)
		{
			// 只让右侧试探落点的身体碰墙。墙角避开五条中心连线，保留相同的近战压力合力。
			Sim.GetObstacleFieldMutable().AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
				Field, Origin + FVector2f(76, 58), {6, 10}, 0, 0, 300, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)));
		}

		// 开战先确定纪律圈，再以正式授权操作固定领袖，同时让整组在同一帧重算。期间无人移动。
		if (!TestTrue(TEXT("原地确定纪律圈"), Sim.StartCombat()
			&& Sim.ChangeCapability(Leader, 0, WSFTags::Capability::Move, EWSFCapabilityChange::Disable)))
		{
			return false;
		}
		FWSFTacticalStatus State;
		const auto& Units = Sim.GetUnits();
		const int32 Unit = Sim.GetSquads()[0].MemberUnitIndices[0];
		const int32 Nearest = Sim.GetSquads()[5].MemberUnitIndices[0];
		const auto Exit = Origin + FVector2f(79.24f, 10.98f);
		FWSFNavTerrainCostProfile Costs;
		const auto Body = Sim.GetMovementBody(Unit, Costs);
		if (!TestTrue(TEXT("受压者已在外沿，斜退一个身位仍在圈内且能拉开间距"),
			Sim.GetTacticalStatus(Shooter, 0, State) && State.bUnderMeleePressure && State.TargetUnit == Nearest
			&& FVector2f(State.Slot).Equals(Slot, 0.1f) && Units.Pos2D[Unit].Equals(Origin, 0.1f)
			&& (Origin - Slot).Size() >= State.Discipline.Limit * 0.95f
			&& FVector2f::DotProduct(Exit - Origin, Origin - Slot) > 0 && (Exit - Slot).Size() < State.Discipline.Limit
			&& (Exit - Threats[3]).Size() > (Origin - Threats[3]).Size()
			&& Sim.GetObstacleField().IsCorridorClear(Field, Origin, Exit, Body) == !bClosed))
		{
			return false;
		}
		TestTrue(TEXT("外沿首次决策保持驻留，禁止立即向外试探"), State.Move == EWSFBehaviorMove::Hold);
		// 持续无净收益达到受困阈值后还要等待重试。记录第一次请求脱离和真实位移，
		// 防止每一步沿边游走、只改变意图却没有移动，或因硬墙强行穿过。
		int32 FirstWithdraw = INDEX_NONE;
		float BestGain = 0.0f;
		float MaxStepFromOrigin = 0.0f;
		float MaxDrift = 0.0f;
		bool bHeldInitially = true;
		bool bPressedShot = false;
		bool bMovedRight = false;
		for (int32 Frame = 1; Frame <= 48; ++Frame)
		{
			Sim.StepFixedTick(1.0f / 30.0f);
			if (!TestTrue(TEXT("逐帧记录受压成员"), Sim.GetTacticalStatus(Shooter, 0, State) && State.bAlive))
			{
				return false;
			}
			const auto Position = Units.Pos2D[Unit];
			const float Moved = (Position - Origin).Size();
			MaxStepFromOrigin = FMath::Max(MaxStepFromOrigin, Moved);
			MaxDrift = FMath::Max(MaxDrift, (Position - Slot).Size());
			if (Frame <= 24)
			{
				bHeldInitially &= State.bUnderMeleePressure && Moved < 0.5f
					&& State.Move != EWSFBehaviorMove::Withdraw;
			}
			bPressedShot |= State.bUnderMeleePressure && State.ExecutedAttack == EWSFBehaviorAttack::Ranged;
			if (State.Move == EWSFBehaviorMove::Withdraw && FirstWithdraw == INDEX_NONE)
			{
				FirstWithdraw = Frame;
			}
			if (FirstWithdraw != INDEX_NONE && Position.X > Origin.X + 1)
			{
				bMovedRight = true;
				BestGain = FMath::Max(BestGain, (Position - Units.Pos2D[Nearest]).Size() - (Origin - Threats[3]).Size());
			}
		}
		AddInfo(FString::Printf(TEXT("侧退对照 封口 %d 首次脱离 %d 最大位移 %.2f 最大离槽 %.2f 间距增益 %.2f"),
			int32(bClosed), FirstWithdraw, MaxStepFromOrigin, MaxDrift, BestGain));
		TestTrue(TEXT("先受困后重试，受压期间不能隔人出手"), bHeldInitially && !bPressedShot);
		if (bClosed)
		{
			TestTrue(TEXT("硬墙封死斜退口，重试也不能穿墙"), FirstWithdraw == INDEX_NONE && MaxStepFromOrigin < 0.5f);
		}
		else
		{
			TestTrue(TEXT("受困重试时实际侧退，拉开近敌间距且不越界"),
				FirstWithdraw > 24 && bMovedRight && BestGain > 5.0f && MaxDrift <= State.Discipline.Limit);
		}
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
