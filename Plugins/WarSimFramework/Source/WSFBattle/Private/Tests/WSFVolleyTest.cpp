// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFVolleyTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;
	using EPath = EWSFProjectileTrajectory;
	constexpr uint8 Sight = WSFToObstacleMask(EWSFObstacleCollisionLayer::Vision);
	constexpr uint8 Shot = WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile);
	constexpr int32 Seed = 903;
	constexpr int32 Members = 100;
	constexpr float Dt = 1.0f / 30.0f;

	static FWSFObstacleId AddWall(FWSFBattleSimulation& Sim, FVector2f Position, float HalfLength, float Top, uint8 Mask)
	{
		const auto& Field = Sim.GetBattleField();
		return Sim.GetObstacleFieldMutable().AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field, Position, {2, HalfLength}, 0, 0, Top, Mask));
	}

	/** 视野闸使所有人的随机初始冷却自然结束。第 60 步后只撤掉视野闸，两种弹道各比较三档实体高度。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSingleVolley, "WarSim.M2.Battle.Volley.Single", Flags)

	bool FSingleVolley::RunTest(const FString&)
	{
		for (const auto Path : {EPath::DirectFlat, EPath::ParabolicArc})
		{
			for (float Top : {0.0f, 120.0f, 1200.0f})
			{
				FWSFBattleField25D Field;
				Field.Initialize(48, 24, 100, FVector2f(-2400, -1200));
				FWSFBattleInitContext Context;
				Context.RandomSeed = Seed;
				Context.LeftSideFactionId = FWSFFactionId(1);
				Context.RightSideFactionId = FWSFFactionId(2);
				Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Fire"), Members, {-1200, 0}, 0});
				Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("Target"), Members, {1200, 0}, 180});

				FWSFTroopTableRow Fire, Target;
				Fire.FormationSlotSpacing = Target.FormationSlotSpacing = 100;
				Fire.MoveSpeed = Target.MoveSpeed = 0;
				Fire.AttackRange = 4200;
				Fire.AttackInterval = 5;
				Fire.AttackArcDegrees = 360;
				Fire.AttackDamage = 20;
				Fire.ProjectileSpeed = 1800;
				Fire.TrajectoryType = Path;
				Target.bUseAttackModes = true;
				Target.MaxHealth = 10000;
				// 固定每发实伤 20，避免多支弹丸命中同一人时只统计到一次受击。
				Target.Armor = 0;
				Target.FrontDefenseArcDegrees = 360;
				Target.RearDefenseArcDegrees = 0;

				FWSFBattleSimulation Sim;
				if (!TestTrue(TEXT("百人齐射布阵"), Sim.InitializeBattle(Context, Field,
					{{TEXT("Fire"), Fire}, {TEXT("Target"), Target}}, {})))
				{
					return false;
				}
				Sim.SetOpponentAIDirector(nullptr);
				Sim.ObserveCombat(0);
				const auto Gate = AddWall(Sim, {-200, 0}, 1000, 800, Sight);
				const auto Wall = Top > 0 ? AddWall(Sim, {0, 0}, 1000, Top, Shot) : FWSFObstacleId::Invalid();
				if (!TestTrue(TEXT("安装独立视野闸与实体并开战"), Gate.IsValid() && (Top == 0 || Wall.IsValid()) && Sim.StartCombat()))
				{
					return false;
				}
				for (int32 I = 0; I < 60; ++I)
				{
					Sim.StepFixedTick(Dt);
					if (!Sim.GetProjectiles().IsEmpty())
					{
						AddError(TEXT("视野闸关闭时提前发射"));
						return false;
					}
				}
				if (!TestTrue(TEXT("撤掉视野闸"), Sim.GetObstacleFieldMutable().RemoveObstacle(Field, Gate)))
				{
					return false;
				}
				Sim.StepFixedTick(Dt);
				TSet<int32> Sources;
				for (const auto& Projectile : Sim.GetProjectiles())
				{
					Sources.Add(Projectile.SourceUnitIndex);
				}
				TestTrue(TEXT("同一逻辑步百名射手各发一弹"), Sim.GetProjectiles().Num() == Members && Sources.Num() == Members);
				int32 Last = 61;
				while (Last < 181 && !Sim.GetProjectiles().IsEmpty())
				{
					Sim.StepFixedTick(Dt);
					++Last;
				}
				const auto& Units = Sim.GetUnits();
				float Damage = 0;
				for (int32 Unit : Sim.GetSquads()[1].MemberUnitIndices)
				{
					Damage += Units.MaxHealth[Unit] - Units.Health[Unit];
				}
				const bool bHit = Top == 0 || (Top == 120 && Path == EPath::ParabolicArc);
				const auto& Trace = Sim.GetCombatTrace();
				TestTrue(TEXT("百发均按墙高和弹道结算，观察者与实测一致"), Sim.GetProjectiles().IsEmpty()
					&& Damage == (bHit ? Members * Fire.AttackDamage : 0.0f) && Trace.End > Trace.Launch
					&& (bHit ? Trace.HitUnit != INDEX_NONE : Trace.Obstacle == Wall));
				AddInfo(FString::Printf(TEXT("百人齐射 种子 %d 弹道 %d 墙高 %.0f cm 开闸后第 61 帧发射 %d，末弹结束 %d，实伤 %.0f"),
					Seed, int32(Path), Top, Sources.Num(), Last, Damage));
			}
		}
		return true;
	}

	constexpr int32 Rows = 8;
	constexpr int32 Population = Rows * Members * 2;
	constexpr int32 Warmup = 15;
	constexpr int32 Samples = 120;
	constexpr int32 LastStep = Warmup + Samples;
	enum class EMode : uint8 { Parallel, Serial, Observed };

	/** 16 支百人军团交错使用平射、抛射，以高耐久隔离伤亡降载。守点也走正式的编组策略和单兵规则。 */
	static FWSFTroopTableRow Shooter(EPath Path)
	{
		FWSFTroopTableRow Row;
		Row.FormationSlotSpacing = 100;
		Row.MoveSpeed = 0;
		Row.MaxHealth = 1000000;
		Row.AttackRange = 2100;
		Row.AttackInterval = 1;
		Row.AttackArcDegrees = 360;
		Row.AttackDamage = 20;
		Row.TrajectoryType = Path;
		Row.ProjectileSpeed = 1800;
		auto* Profile = NewObject<UWSFBehaviorProfile>();
		auto& Rule = Profile->Rules.AddDefaulted_GetRef();
		Rule.Name = TEXT("守点射击");
		Rule.Move = EWSFBehaviorMove::Hold;
		Rule.Attack = EWSFBehaviorAttack::Auto;
		auto* Plan = NewObject<UWSFTactic>();
		Plan->Name = TEXT("固守");
		auto& Stage = Plan->Stages.AddDefaulted_GetRef();
		Stage.Name = TEXT("对射");
		Stage.Rules = Profile->Rules;
		Profile->Tactics.Add(Plan);
		Row.BehaviorProfile = Profile;
		return Row;
	}

	struct FRun
	{
		FWSFBattleSimulation Sim;
		FWSFObstacleId Gate;
		TArray<double> Times;
		double Total = 0;
		int32 Flat = 0;
		int32 Arc = 0;
		int32 Peak = 0;
		int32 Over = 0;
		int32 Streak = 0;
		int32 Longest = 0;

		bool Start(FAutomationTestBase& Test, bool bDense, EMode Mode)
		{
			FWSFBattleField25D Field;
			Field.Initialize(64, 144, 100, FVector2f(-3200, -7200));
			FWSFBattleInitContext Context;
			Context.RandomSeed = Seed;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			for (int32 Side = 0; Side < 2; ++Side)
			{
				for (int32 Row = 0; Row < Rows; ++Row)
				{
					const FVector2f Origin(Side ? 700.0f : -700.0f, (Row - 3.5f) * 1600);
					const FName Name = Row % 2 == Side ? TEXT("Flat") : TEXT("Arc");
					Context.ParticipatingSquads.Add({FWSFSquadId(1 + Side * Rows + Row), FWSFFactionId(1 + Side),
						Name, Members, Origin, Side ? 180.0f : 0.0f});
				}
			}
			Times.Reserve(Samples);
			Sim.TestProbe.bForceSerialFlow = Mode == EMode::Serial;
			if (!Test.TestTrue(TEXT("建立 1600 人远程对射"), Sim.InitializeBattle(Context, Field,
				{{TEXT("Flat"), Shooter(EPath::DirectFlat)}, {TEXT("Arc"), Shooter(EPath::ParabolicArc)}}, {})))
			{
				return false;
			}
			Sim.SetOpponentAIDirector(nullptr);
			auto* Layout = NewObject<UWSFFormationProfile>();
			Layout->Layout = EWSFSlotLayout::Line;
			Layout->Columns = 14;
			Layout->Spacing = Layout->RowSpacing = 100;
			for (const auto& Squad : Sim.GetSquads())
			{
				auto* Group = NewObject<UWSFGroupDefinition>();
				Group->Squads.Add({Squad.SquadId.Value, FVector2D::ZeroVector, Layout});
				FString Reason;
				if (!Sim.ConfigureGroup(*Group, Reason))
				{
					Test.AddError(Reason);
					return false;
				}
			}
			if (bDense)
			{
				// 四列错开的屏障只覆盖部分射界，分别是高挡弹板、遮眼板、低挡弹板和双通道高墙。
				constexpr uint8 Masks[] = {Shot, Sight, Shot, Sight | Shot};
				for (int32 Band = -12; Band <= 12; ++Band)
				{
					for (int32 Col = 0; Col < 4; ++Col)
					{
						const FVector2f At((Col - 1.5f) * 150, Band * 500 + (Col - 1.5f) * 100);
						const auto Id = AddWall(Sim, At, 28, Col == 2 ? 100.0f : 800.0f, Masks[Col]);
						if (!Id.IsValid())
						{
							Test.AddError(TEXT("未能布满一百处屏障"));
							return false;
						}
						if (Band == 0 && Col == 3)
						{
							Gate = Id;
						}
					}
				}
			}
			Sim.TestProbe = {};
			Sim.TestProbe.bForceSerialFlow = Mode == EMode::Serial;
			return Test.TestTrue(TEXT("全部入场并开战"), Sim.GetUnits().NumUnits == Population && Sim.StartCombat());
		}

		/** 沿用整场长测的确定性指纹方式，补入弹道类型、上一步位置和伤害。
		 *  纯观察序号、调试路径和机器时间不应改变战局，也不混入指纹。 */
		bool Snapshot(int32 Frame, uint64& Out)
		{
			FWSFChecksum Sum;
			Sum.AddUInt8(static_cast<uint8>(Sim.GetPhase()));
			Sum.AddFloat(Sim.GetElapsedCombatSeconds());
			Sum.AddUInt64(Sim.GetObstacleField().GetGeometryRevision());
			Sim.GetSquadFlowField(FWSFSquadId(1)).AppendChecksum(Sum);
			Sim.GetSquadFlowField(FWSFSquadId(Rows + 1)).AppendChecksum(Sum);
			const auto& Units = Sim.GetUnits();
			int32 Alive = 0;
			for (const auto& Squad : Sim.GetSquads())
			{
				FWSFTacticStatus Plan;
				if (!Sim.GetSquadTactic(Squad.SquadId, Plan))
				{
					return false;
				}
				Sum.AddVector2f(Squad.AnchorPos2D);
				Sum.AddVector2f(Squad.TargetAnchorPos2D);
				Sum.AddFloat(Squad.CurrentMorale);
				Sum.AddInt32(Squad.TargetEnemySquadIndex);
				Sum.AddInt32(Plan.StrategyIndex);
				Sum.AddInt32(Plan.StageIndex);
				Sum.AddInt64(Plan.SampleFrame);
				for (int32 I = 0; I < Squad.MemberUnitIndices.Num(); ++I)
				{
					FWSFTacticalStatus Agent;
					if (!Sim.GetTacticalStatus(Squad.SquadId, I, Agent))
					{
						return false;
					}
					const int32 U = Squad.MemberUnitIndices[I];
					Alive += Agent.bAlive;
					if (Frame > Warmup && Agent.ExecutedAttack == EWSFBehaviorAttack::Ranged)
					{
						Flat += Squad.TrajectoryType == EPath::DirectFlat;
						Arc += Squad.TrajectoryType == EPath::ParabolicArc;
					}
					Sum.AddInt32(U);
					Sum.AddBool(Agent.bAlive);
					Sum.AddVector2f(Units.Pos2D[U]);
					Sum.AddVector2f(Units.Vel2D[U]);
					Sum.AddFloat(Units.FacingRad[U]);
					Sum.AddFloat(Units.Health[U]);
					Sum.AddFloat(Units.AttackCooldown[U]);
					Sum.AddInt32(Units.LastTargetUnitIndex[U]);
					Sum.AddInt32(Agent.TargetUnit);
					Sum.AddInt32(Agent.RuleIndex);
					Sum.AddInt64(Agent.DecisionFrame);
					Sum.AddUInt8(static_cast<uint8>(Agent.ExecutedAttack));
					Sum.AddUInt8(static_cast<uint8>(Agent.ExecutedMove));
					Sum.AddInt32(Agent.ExecutedTarget);
				}
			}
			Sum.AddInt32(Sim.GetProjectiles().Num());
			for (const auto& Projectile : Sim.GetProjectiles())
			{
				Sum.AddInt32(Projectile.SourceUnitIndex);
				Sum.AddUInt8(static_cast<uint8>(Projectile.TrajectoryType));
				Sum.AddVector3f(Projectile.PrevPos3D);
				Sum.AddVector3f(Projectile.Pos3D);
				Sum.AddVector3f(Projectile.Vel3D);
				Sum.AddFloat(Projectile.Damage);
				Sum.AddFloat(Projectile.RemainingLifetime);
				Sum.AddBool(Projectile.bActive);
			}
			Out = Sum.Finalize();
			return Alive == Population;
		}

		bool Tick(int32 Frame, EMode Mode, uint64& Hash)
		{
			// 密集场在计时段内撤掉、恢复同一块屏障，引发真实的双向流场重建。
			// 只计固定步，布障操作、状态读取、指纹比较与排序都在区间外。
			if (Gate.IsValid() && (Frame == 60 || Frame == 90)
				&& !Sim.GetObstacleFieldMutable().SetObstacleEnabled(Sim.GetBattleField(), Gate, Frame == 90))
			{
				return false;
			}
			if (Mode == EMode::Observed && Frame == Warmup + 1)
			{
				if (Sim.GetProjectiles().IsEmpty())
				{
					return false;
				}
				Sim.ObserveCombat(Sim.GetProjectiles()[0].SourceUnitIndex);
			}
			const double Begin = FPlatformTime::Seconds();
			Sim.StepFixedTick(Dt);
			const double Elapsed = (FPlatformTime::Seconds() - Begin) * 1000.0;
			if (Frame > Warmup)
			{
				Times.Add(Elapsed);
				Total += Elapsed;
				Peak = FMath::Max(Peak, Sim.GetProjectiles().Num());
				const bool bOver = Elapsed > 1000.0 / 30;
				Over += bOver;
				Streak = bOver ? Streak + 1 : 0;
				Longest = FMath::Max(Longest, Streak);
			}
			return Sim.GetPhase() == EWSFBattlePhase::CombatActive && Snapshot(Frame, Hash);
		}

		void Report(FAutomationTestBase& Test, const TCHAR* Scene, const TCHAR* Mode)
		{
			Times.Sort();
			const auto P = [&](int32 Rank) { return Times[(Samples * Rank + 99) / 100 - 1]; };
			double Damage = 0;
			const auto& Units = Sim.GetUnits();
			for (int32 U = 0; U < Population; ++U)
			{
				Damage += Units.MaxHealth[U] - Units.Health[U];
			}
			Test.AddInfo(FString::Printf(TEXT("1600 人对射 %s %s | 预热 %d，实测 %d | 均值 %.3f ms，P95 %.3f ms，P99 %.3f ms，峰值 %.3f ms | 超时 %d，最长连续 %d | 发射 %d（平 %d 抛 %d），在途峰值 %d，全程实伤 %.2f，双向流场 %lld"),
				Scene, Mode, Warmup, Samples, Total / Samples, P(95), P(99), Times.Last(), Over, Longest,
				Flat + Arc, Flat, Arc, Peak, Damage, Sim.TestProbe.FlowPairs));
			Test.TestTrue(TEXT("平抛两轨均持续出手并实际造成伤害，流场确有重算"),
				Flat > 0 && Arc > 0 && Peak > 0 && Damage > 0 && Sim.TestProbe.FlowPairs >= (Gate.IsValid() ? 3 : 1));
		}
	};

	/** 三份独立实例使用同一种子、部署和输入。每次分批推进，让引擎可处理消息与垃圾回收。 */
	class FCompare final : public IAutomationLatentCommand
	{
	public:
		FCompare(FAutomationTestBase& InTest, bool bDense)
			: Test(InTest), Scene(bDense ? TEXT("百障") : TEXT("空旷"))
		{
			bStarted = Parallel.Start(Test, bDense, EMode::Parallel)
				&& Serial.Start(Test, bDense, EMode::Serial) && Observed.Start(Test, bDense, EMode::Observed);
		}

		virtual bool Update() override
		{
			if (!bStarted)
			{
				return true;
			}
			const int32 End = FMath::Min(LastStep, Frame + 4);
			while (Frame < End)
			{
				++Frame;
				uint64 A = 0, B = 0, C = 0;
				if (!Parallel.Tick(Frame, EMode::Parallel, A) || !Serial.Tick(Frame, EMode::Serial, B)
					|| !Observed.Tick(Frame, EMode::Observed, C))
				{
					Test.AddError(FString::Printf(TEXT("%s 第 %d 帧未能保持满员、执行输入或读取状态"), Scene, Frame));
					return true;
				}
				if (A != B || A != C)
				{
					Test.AddError(FString::Printf(TEXT("%s 首次分歧在第 %d 帧，并行 %016llx，串行 %016llx，并行带观察 %016llx"),
						Scene, Frame, A, B, C));
					return true;
				}
				Timeline.AddUInt64(A);
			}
			if (Frame < LastStep)
			{
				return false;
			}
			Parallel.Report(Test, Scene, TEXT("并行"));
			Serial.Report(Test, Scene, TEXT("串行"));
			Observed.Report(Test, Scene, TEXT("并行带观察"));
			const auto& Trace = Observed.Sim.GetCombatTrace();
			Test.TestTrue(TEXT("第三组真正采到轨迹，前两组未采集"), Trace.Launch >= 0 && Trace.Path.Num() >= 2
				&& Parallel.Sim.GetCombatTrace().Path.IsEmpty() && Serial.Sim.GetCombatTrace().Path.IsEmpty());
			Test.AddInfo(FString::Printf(TEXT("1600 人对射 %s 种子 %d 串并行与观察开关逐帧一致，共 %d 步，序列指纹 %016llx"),
				Scene, Seed, Frame, Timeline.Finalize()));
			return true;
		}

	private:
		FAutomationTestBase& Test;
		const TCHAR* Scene;
		FRun Parallel;
		FRun Serial;
		FRun Observed;
		FWSFChecksum Timeline;
		int32 Frame = 0;
		bool bStarted = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOpen, "WarSim.M2.Battle.Volley.Open", Flags)
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDense, "WarSim.M2.Battle.Volley.Dense", Flags)

	bool FOpen::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCompare>(*this, false));
		return true;
	}

	bool FDense::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCompare>(*this, true));
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
