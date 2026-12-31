// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainProfile.h"
#include <limits>

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCombatDynamicsTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;
	using EPath = EWSFProjectileTrajectory;
	using ELayer = EWSFObstacleCollisionLayer;
	constexpr float Dt = 1.0f / 30.0f;

	/** 固定射手，靶方只接收整队行军令。用实际出手帧标定相对操作时机，避开开局随机冷却差异。 */
	struct FTrial
	{
		FWSFBattleSimulation Sim;
		const FWSFSquadId TargetId{2};
		int32 Frame = 0;
		int32 Shots = 0;
		int32 FirstShot = INDEX_NONE;

		bool Start(FAutomationTestBase& Test, EPath Path, FVector2f Position, float Range, float Interval,
			int32 Seed = 703, float Evasion = 0)
		{
			FWSFBattleField25D Field;
			Field.Initialize(51, 33, 100, FVector2f(-2550, -1650));
			FWSFBattleInitContext Context;
			Context.RandomSeed = Seed;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("A"), 1, {-600, 0}, 0});
			Context.ParticipatingSquads.Add({TargetId, Context.RightSideFactionId, TEXT("B"), 1, Position, 180});
			if (Evasion > 0)
			{
				// 使用正式地形闪避配置，随机数、提前量与散布均由战斗系统生成。
				auto* Cover = NewObject<UWSFTerrainProfile>();
				Cover->RangedEvasionBonus = Evasion;
				Context.TerrainPalette.Add(Cover);
			}
			FWSFTroopTableRow Attacker, Target;
			Attacker.MoveSpeed = 0;
			Attacker.TrajectoryType = Path;
			Attacker.ProjectileSpeed = 1200;
			Attacker.AttackArcDegrees = 360;
			Attacker.AttackRange = Range;
			Attacker.AttackInterval = Interval;
			Attacker.AttackDamage = 20;
			Target.MoveSpeed = 520;
			Target.MaxHealth = 10000;
			Target.bUseAttackModes = true;
			if (!Test.TestTrue(TEXT("建立动态射击对照"), Sim.InitializeBattle(Context, Field,
				{{TEXT("A"), Attacker}, {TEXT("B"), Target}}, {})))
			{
				return false;
			}
			Sim.SetOpponentAIDirector(nullptr);
			Sim.ObserveCombat(0);
			return Test.TestTrue(TEXT("开战并让目标原地待命"), Sim.StartCombat()
				&& Sim.IssueMacroCommand(Context.RightSideFactionId, EWSFMacroCommandType::HoldAndBrace, true));
		}

		// 射手固定在 -600，所有实验都向 +X 发射。只数第一段，避免误将跨步在途弹重复计数。
		const FWSFProjectileInstance* Step()
		{
			Sim.StepFixedTick(Dt);
			++Frame;
			for (const auto& Shot : Sim.GetProjectiles())
			{
				if (Shot.SourceUnitIndex == 0 && Shot.PrevPos3D.X == Sim.GetUnits().Pos2D[0].X)
				{
					++Shots;
					if (FirstShot == INDEX_NONE)
					{
						FirstShot = Frame;
					}
					return &Shot;
				}
			}
			return nullptr;
		}

		void Advance(int32 Steps)
		{
			for (int32 I = 0; I < Steps; ++I)
			{
				Step();
			}
		}

		bool AwaitShot()
		{
			for (int32 I = 0; I < 90; ++I)
			{
				if (Step())
				{
					return true;
				}
			}
			return false;
		}

		FWSFObstacleId Screen(FVector2f Center, float HalfWidth, uint8 Mask)
		{
			const auto& Field = Sim.GetBattleField();
			return Sim.GetObstacleFieldMutable().AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
				Field, Center, {1, HalfWidth}, 0, 0, 800, Mask));
		}

		float Damage() const { return Sim.GetUnits().MaxHealth[1] - Sim.GetUnits().Health[1]; }
	};

	/** 以真实出手记录校验间隔，排除首发随机相位和弹丸飞行时间。不改写仿真内部状态。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatCountdownTest, "WarSim.M2.Battle.Combat.Countdown", Flags)

	bool FCombatCountdownTest::RunTest(const FString&)
	{
		struct FInterval
		{
			float Seconds;
			int32 Steps;
		};
		const FInterval Intervals[] = {{0.2f, 6}, {0.5f, 15}, {0.50005f, 16}, {0.85f, 26}, {1.2f, 36}, {1.5f, 45}, {2.f, 60}};
		for (const auto Path : {EPath::None, EPath::DirectFlat})
		{
			const bool bMelee = Path == EPath::None;
			for (const auto& Interval : Intervals)
			{
				FTrial Trial;
				if (!Trial.Start(*this, Path, {bMelee ? -440.f : 300.f, 0}, bMelee ? 200.f : 1200.f, Interval.Seconds))
				{
					return false;
				}
				int64 Previous = -1;
				int32 Released = 0;
				for (int32 I = 0; I < 3 * Interval.Steps + 12 && Released < 3; ++I)
				{
					Trial.Step();
					const int64 Frame = Trial.Sim.GetCombatTrace().Launch;
					if (Frame <= Previous) { continue; }
					if (Previous >= 0 && Frame - Previous != Interval.Steps)
					{
						AddError(FString::Printf(TEXT("%s %.5f 秒间隔应为 %d 步，实际在 %lld、%lld 步出手"),
							bMelee ? TEXT("近战") : TEXT("远射"), Interval.Seconds, Interval.Steps, Previous, Frame));
						return false;
					}
					Previous = Frame;
					++Released;
				}
				if (!TestEqual(TEXT("同一目标实际连续出手三次"), Released, 3)) { return false; }
			}
		}
		AddInfo(TEXT("冷却边界 | 近战与远射 0.2/0.5/0.50005/0.85/1.2/1.5/2 秒 | 6/15/16/26/36/45/60 步"));
		return true;
	}

	/** 验证布阵不扣时，跨过多个环境步的独立变步长仍按秒推进，非法时间不得写入当前战局。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatTimeBoundaryTest, "WarSim.M2.Battle.Combat.TimeBoundary", Flags)

	bool FCombatTimeBoundaryTest::RunTest(const FString&)
	{
		FWSFBattleField25D Field;
		Field.Initialize(51, 33, 100, FVector2f(-2550, -1650));
		FWSFBattleInitContext Context;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("A"), 1, {-900, 0}, 0});
		Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("A"), 1, {900, 0}, 180});
		auto& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.HeroId = FWSFHeroId(1);
		Hero.FactionId = Context.LeftSideFactionId;
		Hero.HeroRowName = TEXT("Officer");
		auto* Skill = NewObject<UWSFSkillDataAsset>();
		Skill->ManaCost = 0;
		Skill->CooldownSeconds = 0.5f;
		Skill->bInfiniteCastRange = true;
		FWSFHeroTableRow Officer;
		Officer.InitialSkills.Emplace(Skill);
		Officer.InitialSkills.Emplace(Skill);
		FWSFBattleSimulation Sim;
		FWSFTroopTableRow Troop;
		if (!TestTrue(TEXT("建立计时对照"), Sim.InitializeBattle(Context, Field, {{TEXT("A"), Troop}},
			{{Hero.HeroRowName, Officer}}) && Sim.TryCastHeroSkill(Hero.HeroId, 0, FVector2f::ZeroVector))) { return false; }
		Sim.SetOpponentAIDirector(nullptr);
		const auto& Slots = Sim.GetHeroes()[0].SkillCooldownRemaining;
		const auto Initial = Sim.GetUnits().AttackCooldown;
		for (int32 Step = 0; Step < 20; ++Step) { Sim.StepFixedTick(Dt); }
		TestTrue(TEXT("布阵不消耗首发相位和技能冷却"), Sim.GetUnits().AttackCooldown == Initial
			&& Slots.Num() == 2 && Slots[0] == 0.5f && Slots[1] == 0.5f);
		if (!TestTrue(TEXT("开始交战"), Sim.StartCombat())) { return false; }
		Sim.GetRuleConfigMutable()->MacroCommandGlobalCooldown = 0.50005f;
		auto Order = [&]() { return Sim.IssueMacroCommand(Hero.FactionId, EWSFMacroCommandType::HoldAndBrace); };
		TestTrue(TEXT("首次命令可提交"), Order());
		for (float Bad : {0.f, -1.f, 8388608.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
		{
			Sim.StepFixedTick(Bad);
		}
		TestTrue(TEXT("异常时间不推进战斗或改变初值"), Sim.GetElapsedCombatSeconds() == 0 && Slots[0] == 0.5f
			&& Sim.GetUnits().AttackCooldown == Initial && Sim.GetFactionCommandCooldown(Hero.FactionId) == 0.50005f);
		for (int32 Step = 0; Step < 14; ++Step) { Sim.StepFixedTick(Dt); }
		TestFalse(TEXT("第十四步仍在冷却"), Sim.CanCastHeroSkill(Hero.HeroId, 1));
		Sim.StepFixedTick(Dt);
		TestTrue(TEXT("两槽同时到期，非整步军令仍需等待"), Slots[0] == 0 && Slots[1] == 0 && !Order()
			&& Sim.TryCastHeroSkill(Hero.HeroId, 1, FVector2f::ZeroVector));
		Sim.StepFixedTick(Dt);
		TestTrue(TEXT("第十六步接受军令"), Order());
		Sim.StepFixedTick(0.45f);
		TestTrue(TEXT("跨环境步仍按实际秒数扣除"), FMath::IsNearlyEqual(Slots[1], 0.5f - Dt - 0.45f, 0.00001f));
		Sim.StepFixedTick(Dt);
		TestTrue(TEXT("恢复固定步后按新余量到期"), Slots[0] == 0 && Slots[1] == 0);
		return true;
	}

	/** 先在射程外待命，再进、出、再进射程。出射程后允许之前的弹丸继续运动，禁止新出手与旧锁定。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRangeCrossing, "WarSim.M2.Battle.Combat.RangeCrossing", Flags)

	bool FRangeCrossing::RunTest(const FString&)
	{
		for (const auto Path : {EPath::DirectFlat, EPath::ParabolicArc})
		{
			FTrial Trial;
			if (!Trial.Start(*this, Path, {950, 0}, 1200, 0.4f))
			{
				return false;
			}
			auto& Sim = Trial.Sim;
			const auto& Units = Sim.GetUnits();
			Trial.Advance(30);
			TestTrue(TEXT("射程外不锁定也不发射"), Trial.Shots == 0 && Units.LastTargetUnitIndex[0] == INDEX_NONE);
			int32 OutsideFlight = 0;
			for (float GoalX : {300.0f, 950.0f, 300.0f})
			{
				if (!TestTrue(TEXT("靶队受理行军令"), Sim.RequestSquadMarch(Trial.TargetId, {GoalX, 0})))
				{
					return false;
				}
				const int32 From = Trial.Frame;
				const int32 Previous = Trial.Shots;
				int32 Crossing = INDEX_NONE;
				const bool bEnter = GoalX < 600;
				for (int32 I = 0; I < 120; ++I)
				{
					const bool bReleased = Trial.Step() != nullptr;
					const bool bInside = FVector2f::DistSquared(Units.Pos2D[0], Units.Pos2D[1])
						<= FMath::Square(Sim.GetAttackRangeAgainst(0, 1));
					if (bInside == bEnter && Crossing == INDEX_NONE)
					{
						Crossing = Trial.Frame;
					}
					if (!bInside)
					{
						if (bReleased || Units.LastTargetUnitIndex[0] != INDEX_NONE)
						{
							AddError(FString::Printf(TEXT("第 %d 帧射程外仍锁定或发射"), Trial.Frame));
							return false;
						}
						OutsideFlight += !Sim.GetProjectiles().IsEmpty();
					}
				}
				AddInfo(FString::Printf(TEXT("往返 种子 703 弹道 %d 指令帧 %d 目标 X %.0f 跨界帧 %d 期间发射 %d"),
					int32(Path), From, GoalX, Crossing, Trial.Shots - Previous));
				TestTrue(TEXT("按令跨越边界，入射程可再次发射，出射程后保持脱锁"), Crossing > From
					&& (bEnter ? Trial.Shots > Previous : Units.LastTargetUnitIndex[0] == INDEX_NONE));
			}
			TestTrue(TEXT("目标离开射程不会同步回收已发出的弹丸"), OutsideFlight > 0);
		}
		return true;
	}

	/** 只改变弹丸经过屏障与屏障生效的先后关系，另以视野单通道对照实际拦截。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInFlightCover, "WarSim.M2.Battle.Combat.InFlightCover", Flags)

	bool FInFlightCover::RunTest(const FString&)
	{
		enum class ETiming { Before, Ahead, Behind };
		for (const auto Path : {EPath::DirectFlat, EPath::ParabolicArc})
		{
			for (const auto Timing : {ETiming::Before, ETiming::Ahead, ETiming::Behind})
			{
				for (const auto Layer : {ELayer::Vision, ELayer::Projectile})
				{
					FTrial Trial;
					if (!Trial.Start(*this, Path, {600, 0}, 1800, 4.0f))
					{
						return false;
					}
					if (Timing != ETiming::Before && !TestTrue(TEXT("先发射首发"), Trial.AwaitShot()))
					{
						return false;
					}
					if (Timing == ETiming::Behind)
					{
						for (int32 I = 0; I < 30 && !Trial.Sim.GetProjectiles().IsEmpty()
							&& Trial.Sim.GetProjectiles()[0].Pos3D.X <= 1; ++I)
						{
							Trial.Step();
						}
						if (!TestTrue(TEXT("弹丸已穿过拟放置的墙面"), Trial.Sim.GetProjectiles().Num() == 1
							&& Trial.Sim.GetProjectiles()[0].Pos3D.X > 1))
						{
							return false;
						}
					}
					const int32 Raised = Trial.Frame;
					const auto Wall = Trial.Screen({0, 0}, 200, WSFToObstacleMask(Layer));
					const bool bBlind = Layer == ELayer::Vision;
					const bool bFired = !bBlind || Timing != ETiming::Before;
					const bool bHit = bFired && (bBlind || Timing == ETiming::Behind);
					// 开局随机冷却不超过 42 步，两轨飞行都少于 40 步。总共 100 步，早于第二次出手。
					Trial.Advance(100 - Trial.Frame);
					AddInfo(FString::Printf(TEXT("掩体 种子 703 弹道 %d 通道 %d 遮挡帧 %d 首发帧 %d 实伤 %.2f"),
						int32(Path), int32(Layer), Raised, Trial.FirstShot, Trial.Damage()));
					TestTrue(TEXT("视野控制出手，飞行中的弹丸只受前方投射物屏障拦截"), Wall.IsValid()
						&& Trial.Shots == (bFired ? 1 : 0) && (Trial.Damage() > 0) == bHit
						&& Trial.Sim.GetProjectiles().IsEmpty());
					const auto& Trace = Trial.Sim.GetCombatTrace();
					if (!bFired)
					{
						TestTrue(TEXT("从未出手不留下假轨迹"), Trace.Launch < 0 && Trace.Path.IsEmpty());
					}
					else
					{
						TestTrue(TEXT("轨迹与实际命中对象、结算一致"), Trace.End > Trace.Launch
							&& Trace.Target == 1 && Trace.HitUnit == (bHit ? 1 : INDEX_NONE)
							&& FMath::IsNearlyEqual(Trace.Damage, Trial.Damage(), 0.001f)
							&& (bHit ? !Trace.Obstacle.IsValid() : Trace.Obstacle == Wall
								&& !Trace.Path.IsEmpty() && FMath::Abs(Trace.Path.Last().X + 1) < 0.01f));
					}
					if (bBlind)
					{
						Trial.Advance(90);
						TestTrue(TEXT("冷却结束仍被遮挡时不发射，移走屏障可恢复"), Trial.Shots == (bFired ? 1 : 0)
							&& Trial.Sim.GetObstacleFieldMutable().RemoveObstacle(Trial.Sim.GetBattleField(), Wall)
							&& Trial.AwaitShot());
					}
				}
			}
		}
		return true;
	}

	/** 固定遮挡区，只有靶队横向移动。对比开局就在掩体后和离弦后才进入掩体。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovingCover, "WarSim.M2.Battle.Combat.MovingCover", Flags)

	bool FMovingCover::RunTest(const FString&)
	{
		for (const auto Path : {EPath::DirectFlat, EPath::ParabolicArc})
		{
			for (const bool bStartHidden : {true, false})
			{
				FTrial Trial;
				if (!Trial.Start(*this, Path, {600, bStartHidden ? 600.0f : 0.0f}, 1800, 4.0f))
				{
					return false;
				}
				const auto Mask = WSFToObstacleMask(ELayer::Vision) | WSFToObstacleMask(ELayer::Projectile);
				const auto Wall = Trial.Screen({300, 320}, 240, Mask);
				auto& Sim = Trial.Sim;
				if (!bStartHidden && (!TestTrue(TEXT("先向空旷处的靶发射"), Trial.AwaitShot())
					|| !TestTrue(TEXT("靶队向掩体行军"), Sim.RequestSquadMarch(Trial.TargetId, {600, 600}))))
				{
					return false;
				}
				Trial.Advance(180);
				TestTrue(TEXT("靶队在掩体内且仍在射程，冷却结束也没有新攻击"), Wall.IsValid()
					&& Sim.GetUnits().Pos2D[1].Y > 500 && Sim.GetUnits().AttackCooldown[0] <= 0
					&& Sim.GetUnits().LastTargetUnitIndex[0] == INDEX_NONE && Trial.Shots == (bStartHidden ? 0 : 1)
					&& Trial.Damage() == 0);
				if (!bStartHidden)
				{
					const auto& Trace = Sim.GetCombatTrace();
					bool bStraight = Trace.Path.Num() > 2 && Trace.End > Trace.Launch
						&& Trace.HitUnit == INDEX_NONE && !Trace.Obstacle.IsValid();
					for (const FVector3f& Point : Trace.Path)
					{
						bStraight &= FMath::Abs(Point.Y) < 0.01f;
					}
					TestTrue(TEXT("目标转移后弹丸沿发射方向飞行，不能追随目标拐弯"), bStraight);
				}
				const int32 Expose = Trial.Frame;
				TestTrue(TEXT("返回开阔处后重新出手"), Sim.RequestSquadMarch(Trial.TargetId, {600, 0})
					&& Trial.AwaitShot() && Sim.GetUnits().LastTargetUnitIndex[0] == 1);
				AddInfo(FString::Printf(TEXT("横移 种子 703 弹道 %d 初始隐藏 %d 首发帧 %d 返回令 %d 恢复射击帧 %d"),
					int32(Path), int32(bStartHidden), Trial.FirstShot, Expose, Trial.Frame));
			}
		}
		return true;
	}

	/** 贴墙时，命中圆盘的容差不能伸到墙前抢先结算。目标圆心距墙面 46 厘米，身体半径 40 厘米。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCoverMargin, "WarSim.M2.Battle.Combat.CoverMargin", Flags)

	bool FCoverMargin::RunTest(const FString&)
	{
		for (const auto Path : {EPath::DirectFlat, EPath::ParabolicArc})
		{
			FTrial Trial;
			if (!Trial.Start(*this, Path, {600, 0}, 1800, 4.0f))
			{
				return false;
			}
			const auto Wall = Trial.Screen({555, 0}, 200, WSFToObstacleMask(ELayer::Projectile));
			Trial.Advance(95);
			const auto& Trace = Trial.Sim.GetCombatTrace();
			TestTrue(TEXT("先遇墙再碰身体时，不能凭借触碰余量穿墙伤敌"), Wall.IsValid() && Trial.Shots == 1
				&& Trace.Obstacle == Wall && Trace.HitUnit == INDEX_NONE && Trial.Damage() == 0);
		}
		return true;
	}

	/** 同种子同条件逐发对照实际初速度和扣血。零散布、恢复散布与改种子相互隔离。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDispersion, "WarSim.M2.Battle.Combat.Dispersion", Flags)

	bool FDispersion::RunTest(const FString&)
	{
		for (const auto Path : {EPath::DirectFlat, EPath::ParabolicArc})
		{
			struct FVolley
			{
				TArray<FVector3f> Velocities;
				int32 Deflected = 0;
				float Damage = 0;
			};
			auto Fire = [&](FVolley& Out, int32 Seed, float Evasion, bool bObserve)
			{
				FTrial Trial;
				if (!Trial.Start(*this, Path, {600, 0}, 1800, 0.2f, Seed, Evasion))
				{
					return false;
				}
				if (!bObserve)
				{
					Trial.Sim.ObserveCombat(INDEX_NONE);
				}
				for (int32 I = 0; I < 360; ++I)
				{
					if (const auto* Shot = Trial.Step())
					{
						Out.Velocities.Add(Shot->Vel3D);
						Out.Deflected += FMath::Abs(Shot->Vel3D.Y) > 0.01f;
					}
				}
				Out.Damage = Trial.Damage();
				AddInfo(FString::Printf(TEXT("散布 种子 %d 弹道 %d 地形闪避 %.2f 观察 %d 出手 %d 横偏 %d 实伤 %.2f"),
					Seed, int32(Path), Evasion, int32(bObserve), Trial.Shots, Out.Deflected, Out.Damage));
				return true;
			};
			FVolley Clear, Normal, Replay, ChangedSeed;
			if (!Fire(Clear, 703, 0, true) || !Fire(Normal, 703, 0.5f, true)
				|| !Fire(Replay, 703, 0.5f, false) || !Fire(ChangedSeed, 704, 0.5f, true))
			{
				return false;
			}
			TestTrue(TEXT("零散布直指目标，恢复地形闪避后可观测到偏射与脱靶"), Clear.Deflected == 0
				&& Normal.Velocities.Num() >= 30 && Normal.Deflected > 0 && Normal.Deflected < Normal.Velocities.Num()
				&& Clear.Damage > Normal.Damage && Normal.Damage > 0);
			TestTrue(TEXT("相同种子逐发复现，开关观察不改变战局，改种子才变化"), Normal.Velocities == Replay.Velocities
				&& Normal.Damage == Replay.Damage && Normal.Velocities != ChangedSeed.Velocities);
		}
		return true;
	}

	/** 对照同值的地表闪避。使用真实弹道、伤害和焦土标记，验证区域覆盖只参与瞄准时的散布。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVegetationDispersion, "WarSim.M2.Battle.Combat.VegetationDispersion", Flags)

	bool FVegetationDispersion::RunTest(const FString&)
	{
		for (const auto Path : {EPath::DirectFlat, EPath::ParabolicArc})
		{
			struct FVolley
			{
				TArray<FVector3f> Velocities;
				float Damage = 0.f;
			};
			auto Fire = [&](FVolley& Out, float TerrainEvasion, bool bVegetation, bool bScorched)
			{
				FTrial Trial;
				if (!Trial.Start(*this, Path, {600, 0}, 1800, 0.2f, 703, TerrainEvasion)) { return false; }
				if (bVegetation)
				{
					const auto& Field = Trial.Sim.GetBattleField();
					const int32 Index = Field.GetCellIndex(Field.WorldToCell(FVector2f(600, 0)));
					TArray<FWSFCellGroundCover> Cover;
					Cover.SetNum(Field.GetNumCells());
					Cover[Index].Coverage = 255;
					Cover[Index].Evasion = 128;
					auto& Environment = Trial.Sim.GetEnvironmentSimulator();
					if (!TestTrue(TEXT("为靶位设置区域掩护"), Environment.SetGroundCover(Cover))) { return false; }
					if (bScorched) { Environment.GetCellElementMutable(Index).bScorchedInert = 1; }
				}
				for (int32 I = 0; I < 360; ++I)
				{
					if (const auto* Shot = Trial.Step()) { Out.Velocities.Add(Shot->Vel3D); }
				}
				Out.Damage = Trial.Damage();
				return true;
			};
			FVolley Clear, Terrain, Vegetation, Scorched;
			if (!Fire(Clear, 0.f, false, false) || !Fire(Terrain, 128.f / 255.f, false, false)
				|| !Fire(Vegetation, 0.f, true, false) || !Fire(Scorched, 0.f, true, true)) { return false; }
			TestTrue(TEXT("地表闪避与同值区域掩护逐发等价，命中伤害低于裸地"), Vegetation.Velocities.Num() >= 30
				&& Terrain.Velocities == Vegetation.Velocities && Terrain.Damage == Vegetation.Damage
				&& Vegetation.Damage < Clear.Damage);
			TestTrue(TEXT("焦土散布恢复到裸地状态"), Clear.Velocities == Scorched.Velocities
				&& Clear.Damage == Scorched.Damage);
		}
		return true;
	}

	/** 双方引用同一兵种。固定受击者正朝 +X，只改变进攻方的相对方位并让其始终正对受击者。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeleeBearing, "WarSim.M2.Battle.Combat.MeleeBearing", Flags)

	bool FMeleeBearing::RunTest(const FString&)
	{
		using ESide = FWSFCombatTrace::ESide;
		struct FCase
		{
			FVector2f Origin;
			float Facing;
			ESide Side;
			float Damage;
			float Shock;
		};
		const FCase Cases[] = {
			{{150, 0}, 180, ESide::Front, 20, 0},
			{{0, 150}, -90, ESide::Flank, 22.4f, 0.825f},
			{{0, -150}, 90, ESide::Flank, 22.4f, 0.825f},
			{{-150, 0}, 0, ESide::Rear, 25, 1.21f}
		};
		for (const auto& Case : Cases)
		{
			FWSFBattleField25D Field;
			Field.Initialize(24, 16, 100, FVector2f(-1200, -800));
			FWSFBattleInitContext Context;
			Context.RandomSeed = 703;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Same"), 1, Case.Origin, Case.Facing});
			Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("Same"), 1, {0, 0}, 0});
			FWSFTroopTableRow Troop;
			Troop.MoveSpeed = 0;
			Troop.MaxAngularSpeed = 1;
			Troop.Armor = 0;
			Troop.AttackInterval = 0.1f;
			Troop.AttackDamage = 20;
			FWSFBattleSimulation Sim;
			if (!TestTrue(TEXT("建立同兵种近战对照"), Sim.InitializeBattle(Context, Field, {{TEXT("Same"), Troop}}, {})))
			{
				return false;
			}
			Sim.SetOpponentAIDirector(nullptr);
			Sim.ObserveCombat(0);
			if (!TestTrue(TEXT("开始一次近战"), Sim.StartCombat()))
			{
				return false;
			}
			for (int32 I = 0; I < 2 && Sim.GetUnits().Health[1] == Troop.MaxHealth; ++I)
			{
				Sim.StepFixedTick(Dt);
			}
			const auto& Trace = Sim.GetCombatTrace();
			const float Damage = Troop.MaxHealth - Sim.GetUnits().Health[1];
			const float Shock = Troop.BaseMorale - Sim.GetSquads()[1].CurrentMorale;
			AddInfo(FString::Printf(TEXT("近战 种子 703 来源 (%.0f, %.0f) 首击帧 %lld 伤害 %.2f 士气损失 %.3f"),
				Case.Origin.X, Case.Origin.Y, Trace.Launch, Damage, Shock));
			TestTrue(TEXT("首次命中方向、伤害与士气实扣值符合预期，并与可视化记录一致"),
				Trace.Direction == Case.Side && Trace.HitUnit == 1 && Trace.Victim == 1 && Trace.End == Trace.Launch
				&& FMath::IsNearlyEqual(Damage, Case.Damage, 0.001f) && FMath::IsNearlyEqual(Shock, Case.Shock, 0.001f)
				&& FMath::IsNearlyEqual(Trace.Multiplier, Case.Damage / Troop.AttackDamage, 0.001f)
				&& FMath::IsNearlyEqual(Trace.Damage, Damage, 0.001f) && FMath::IsNearlyEqual(Trace.MoraleLoss, Shock, 0.001f));
		}
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
