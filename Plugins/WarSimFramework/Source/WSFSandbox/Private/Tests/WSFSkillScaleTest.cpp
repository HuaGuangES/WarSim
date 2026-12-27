// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Behavior/WSFBehaviorProfile.h"
#include "Behavior/WSFTactic.h"
#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tags/WSFUnitTags.h"
#include "UI/WSFSkillHistory.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFSkillScaleTests
{
	constexpr int32 Lanes = 8;
	constexpr int32 Casters = 2 * Lanes;
	constexpr int32 Soldiers = 2 * Lanes * 100;
	constexpr int32 Warmup = 15;
	constexpr int32 Period = 30;
	constexpr int32 Waves = 4;
	constexpr int32 Samples = Period * Waves;
	constexpr float Cost = 10.f;
	constexpr float Cooldown = .5f;

	/** 每一轮开、关双方各自独立统计。峰值、分位数与超时仅用于诊断，不能决定仿真路径。 */
	struct FTiming
	{
		TArray<double, TInlineAllocator<Samples>> Times;
		double Total = 0;
		int32 Over = 0, Streak = 0, Longest = 0;

		void Add(double Seconds)
		{
			const double Ms = Seconds * 1000;
			Times.Add(Ms);
			Total += Ms;
			Streak = Ms > 1000.0 / 30 ? Streak + 1 : 0;
			Over += Streak > 0;
			Longest = FMath::Max(Longest, Streak);
		}

		FString Summary()
		{
			const int32 N = Times.Num();
			if (!N) { return TEXT("无采样"); }
			Times.Sort();
			return FString::Printf(TEXT("均值 %.3f P95 %.3f P99 %.3f 峰值 %.3f ms 超时 %d 最长连续 %d"),
				Total / N, Times[(N * 95 + 99) / 100 - 1], Times[(N * 99 + 99) / 100 - 1], Times.Last(), Over, Longest);
		}
	};

	/** 沿用千人短测场地与编制，提高耐久以避免伤亡造成负载下降。所有武将使用同一份技能模板。 */
	static bool Start(FAutomationTestBase& Test, FWSFBattleSimulation& Sim)
	{
		FWSFBattleField25D Field;
		Field.Initialize(64, 144, 100, FVector2f(-3200, -7200));
		FWSFBattleInitContext Context;
		Context.RandomSeed = 6106;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.TerrainPalette.Add(NewObject<UWSFTerrainProfile>());
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (int32 Lane = 0; Lane < Lanes; ++Lane)
			{
				const FName Row = Lane % 4 == Side ? TEXT("Ranged") : TEXT("Melee");
				const int32 Number = 1 + Side * Lanes + Lane;
				const FVector2f P(Side ? 560.f : -560.f, (Lane - 3.5f) * 1600.f);
				Context.ParticipatingSquads.Add({FWSFSquadId(Number), FWSFFactionId(Side + 1),
					Row, 100, P, Side ? 180.f : 0.f});
				auto& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
				Hero.HeroId = FWSFHeroId(Number);
				Hero.FactionId = FWSFFactionId(Side + 1);
				Hero.HeroRowName = TEXT("Caster");
			}
		}

		const auto Troop = [](bool bRanged)
		{
			FWSFTroopTableRow Row;
			Row.MaxHealth = 10000;
			Row.FormationSlotSpacing = 100;
			auto* Profile = NewObject<UWSFBehaviorProfile>();
			if (bRanged)
			{
				Profile->SetupRanged();
				Row.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
				Row.AttackRange = 1800;
			}
			else { Profile->SetupEscort(); }
			auto* Plan = NewObject<UWSFTactic>();
			Plan->Name = TEXT("混编");
			auto& Stage = Plan->Stages.AddDefaulted_GetRef();
			Stage.Name = TEXT("交战");
			Stage.Rules = Profile->Rules;
			Profile->Tactics.Add(Plan);
			Row.BehaviorProfile = Profile;
			return Row;
		};

		// 零时刻结算第一击。第九步二次命中并通知动作，第十二步改变地表，第十五步释放时间轴。
		auto* Skill = NewObject<UWSFSkillDataAsset>();
		Skill->DisplayName = FText::FromString(TEXT("范围冲击"));
		Skill->SkillCategoryTag = WSFTags::Skill::Category::HeroActive;
		Skill->AllowedPhaseTags.AddTag(WSFTags::Phase::CombatActive);
		Skill->bInfiniteCastRange = true;
		Skill->ManaCost = Cost;
		Skill->CooldownSeconds = Cooldown;
		Skill->TotalDuration = .5f;
		// 在旧层尚未消失时触发下一轮。每轮第二次命中恰逢上一层到期。
		auto& Effect = Skill->CustomPayloads.AddDefaulted_GetRef().InitializeAs<FWSFSkillScalingEffect>();
		Effect.Status = WSFTags::Status::Empowered;
		Effect.Attribute = WSFTags::Attr::Hero::Martial;
		Effect.Magnitude = 8;
		Effect.DurationSteps = 0;
		if (!Test.TestFalse(TEXT("无效增益时长在施放前拒绝"), Skill->HasValidCastParameters())) { return false; }
		Effect.DurationSteps = Period + 9;
		for (float Time : {0.f, .3f})
		{
			auto& Hit = Skill->HitboxTrack.AddDefaulted_GetRef();
			Hit.TimeSeconds = Time;
			Hit.BoxExtentsOrRadiusAngle = FVector2f(640.f, 0.f);
			Hit.BaseDamage = 12;
			Hit.ScalingAttributeTag = Effect.Attribute;
			Hit.ScalingCoefficient = .25f;
			Hit.KnockbackImpulse = 50;
			Hit.MoraleDamage = .5f;
		}
		auto& Anim = Skill->AnimTrack.AddDefaulted_GetRef();
		Anim.TimeSeconds = .3f;
		Anim.SectionOrSlotName = TEXT("Attack");
		auto& Smoke = Skill->EnvironmentTrack.AddDefaulted_GetRef();
		Smoke.TimeSeconds = .4f;
		Smoke.Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;
		Smoke.TargetElementOrWeatherTag = WSFTags::Element::DenseSmoke;
		Smoke.Radius = 300;
		Smoke.DurationTicks = 4;
		FWSFHeroTableRow Caster;
		Caster.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::MaxHealth, 10000);
		Caster.InitialSkills.Emplace(Skill);
		if (!Sim.InitializeBattle(Context, Field,
			{{TEXT("Melee"), Troop(false)}, {TEXT("Ranged"), Troop(true)}}, {{TEXT("Caster"), Caster}}))
		{
			Test.AddError(TEXT("并发施法压力场初始化失败"));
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
			FString Error;
			if (!Sim.ConfigureGroup(*Group, Error)) { Test.AddError(Error); return false; }
		}
		return Test.TestTrue(TEXT("远近混编和所有武将均入场"),
			Sim.GetUnits().NumUnits == Soldiers + Casters && Sim.GetHeroes().Num() == Casters
			&& Sim.GetSquads().Num() == Casters && Sim.StartCombat());
	}

	/** 指纹排除界面、计时和对象地址。除部队、弹丸与地表外，逐步核对资源、朝向与轨道游标。 */
	static uint64 Snapshot(const FWSFBattleSimulation& Sim)
	{
		FWSFChecksum Sum;
		Sum.AddInt32(int32(Sim.GetPhase()));
		const auto& Units = Sim.GetUnits();
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			Sum.AddBool(Units.bAlive[I] != 0);
			Sum.AddVector2f(Units.Pos2D[I]);
			Sum.AddVector2f(Units.Vel2D[I]);
			Sum.AddFloat(Units.FacingRad[I]);
			Sum.AddFloat(Units.Health[I]);
			Sum.AddFloat(Units.AttackCooldown[I]);
			Sum.AddFloat(Units.StaggerTimer[I]);
			Sum.AddInt32(Units.LastTargetUnitIndex[I]);
		}
		for (const auto& Squad : Sim.GetSquads())
		{
			Sum.AddBool(Squad.bVisibleToEnemy);
			Sum.AddInt32(Squad.TargetEnemySquadIndex);
			Sum.AddFloat(Squad.CurrentMorale);
			Sum.AddVector2f(Squad.AnchorPos2D);
		}
		for (const auto& Hero : Sim.GetHeroes())
		{
			Sum.AddInt32(Hero.HeroId.Value);
			Sum.AddFloat(Hero.CurrentMana);
			Sum.AddFloat(Hero.CurrentRage);
			Sum.AddInt32(Hero.SkillStatuses.GetTagCount(WSFTags::Status::Empowered));
			Sum.AddInt32(Hero.SkillModifiers.Num());
			for (const auto& Mod : Hero.SkillModifiers)
			{
				Sum.AddInt64(Mod.ExpireAtTick);
				Sum.AddFloat(Mod.Magnitude);
			}
			for (int32 Uses : Hero.SkillUsesCount) { Sum.AddInt32(Uses); }
			for (float Time : Hero.SkillCooldownRemaining) { Sum.AddFloat(Time); }
		}
		Sum.AddInt32(Sim.GetActiveSkills().Num());
		for (const auto& Exec : Sim.GetActiveSkills())
		{
			Sum.AddInt32(Exec.CasterHeroRuntimeIndex);
			Sum.AddVector2f(Exec.OriginPos2D);
			Sum.AddVector2f(Exec.AimDir2D);
			Sum.AddVector2f(Exec.TargetPos2D);
			Sum.AddInt32(Exec.NextKey);
			Sum.AddInt64(Exec.ElapsedSteps);
		}
		Sum.AddInt32(Sim.GetProjectiles().Num());
		for (const auto& Shot : Sim.GetProjectiles())
		{
			Sum.AddVector3f(Shot.Pos3D);
			Sum.AddVector3f(Shot.Vel3D);
			Sum.AddInt32(Shot.SourceUnitIndex);
		}
		for (const auto& Cell : Sim.GetEnvironmentSimulator().GetElementCells()) { Cell.AppendChecksum(Sum); }
		return Sum.Finalize();
	}

	/** 目标只在一份战局中计算一次并向双方提交同一组命令，避免各自瞄准掩盖提前发生的分叉。 */
	struct FVolley
	{
		FVector2f Targets[Casters];
		void Aim(const FWSFBattleSimulation& Reference, int32 Wave)
		{
			for (int32 I = 0; I < Casters; ++I)
			{
				const int32 Opposite = I < Lanes ? Lanes : 0;
				// 第一轮锁定空角，第二、四轮分散覆盖全部军团，第三轮集中打击对方首将。
				if (Wave == 0) { Targets[I] = FVector2f(2750, 6800); }
				else if (Wave == 2)
				{
					Targets[I] = Reference.GetUnits().Pos2D[Reference.GetHeroes()[Opposite].UnitSoAIndex];
				}
				else { Targets[I] = Reference.GetSquads()[Opposite + I % Lanes].AnchorPos2D; }
			}
		}
	};

	struct FRun
	{
		FWSFBattleSimulation Sim;
		FTiming Timing;
		int32 Damaged[Waves] = {};
		double CommandsMs[Waves] = {};
		double HitPeakMs = 0, SurfacePeakMs = 0;
		int32 PeakSmoke = 0;

		bool Advance(FAutomationTestBase& Test, int32 Frame, const FVolley& Inputs)
		{
			const int32 Wave = Frame / Period;
			const int32 Step = Frame < 0 ? 0 : Frame % Period + 1;
			double Commands = 0;
			if (Step == 1)
			{
				const auto& Heroes = Sim.GetHeroes();
				float Mana[Casters];
				for (int32 I = 0; I < Casters; ++I) { Mana[I] = Heroes[I].CurrentMana; }
				const auto Before = Sim.GetUnits().Health;

				// 调用真实施放入口并同步结算零时刻。计时不包含快照、校验、构造输入和额外拒绝探针。
				const double StartCommands = FPlatformTime::Seconds();
				for (int32 I = 0; I < Casters; ++I)
				{
					FString Error;
					if (!Sim.TryCastHeroSkill(Heroes[I].HeroId, 0, Inputs.Targets[I], &Error))
					{
						Test.AddError(FString::Printf(TEXT("第 %d 轮武将 %d 未成功施放 %s"), Wave + 1, I, *Error));
						return false;
					}
				}
				Commands = FPlatformTime::Seconds() - StartCommands;
				CommandsMs[Wave] = Commands * 1000;

				for (int32 I = 0; I < Casters; ++I)
				{
					const auto& Hero = Heroes[I];
					if (Sim.TryCastHeroSkill(Hero.HeroId, 0, Inputs.Targets[I]) || Hero.SkillUsesCount[0] != Wave + 1
						|| Hero.SkillCooldownRemaining[0] != Cooldown || Hero.CurrentMana != Mana[I] - Cost)
					{
						Test.AddError(FString::Printf(TEXT("第 %d 轮武将 %d 的资源、冷却或重施拒绝不正确"), Wave + 1, I));
						return false;
					}
				}
				// 即时施放前后没有任何常规攻击或运动，直接按生命变化统计受击人数，重复命中只算一人。
				for (int32 I = 0; I < Sim.GetUnits().NumUnits; ++I)
				{
					Damaged[Wave] += Sim.GetUnits().Health[I] < Before[I];
				}
				if (Wave == 0 ? Damaged[Wave] != 0 : Damaged[Wave] == 0)
				{
					Test.AddError(FString::Printf(TEXT("第 %d 轮即时受击人数异常 %d"), Wave + 1, Damaged[Wave]));
					return false;
				}
			}

			const double Begin = FPlatformTime::Seconds();
			Sim.StepFixedTick(1.f / 30);
			const double Elapsed = FPlatformTime::Seconds() - Begin;
			if (Frame < 0) { return true; }
			Timing.Add(Commands + Elapsed);
			if (Step == 9) { HitPeakMs = FMath::Max(HitPeakMs, Elapsed * 1000); }
			if (Step == 12)
			{
				SurfacePeakMs = FMath::Max(SurfacePeakMs, Elapsed * 1000);
				int32 Smoke = 0;
				for (const auto& Cell : Sim.GetEnvironmentSimulator().GetElementCells())
				{
					Smoke += Cell.ElementIndex == uint8(EWSFBuiltinElementType::DenseSmoke);
				}
				PeakSmoke = FMath::Max(PeakSmoke, Smoke);
				if (!Smoke) { Test.AddError(TEXT("环境轨未实际落烟")); return false; }
			}

			if (Sim.GetActiveSkills().Num() != (Step < 15 ? Casters : 0))
			{
				Test.AddError(FString::Printf(TEXT("采样第 %d 步活动技能数异常"), Frame + 1));
				return false;
			}
			const int32 Layers = Wave > 0 && Step < 9 ? 2 : 1;
			for (const auto& Hero : Sim.GetHeroes())
			{
				if (Hero.SkillModifiers.Num() != Layers || Hero.SkillStatuses.GetTagCount(WSFTags::Status::Empowered) != Layers)
				{
					Test.AddError(FString::Printf(TEXT("第 %d 步武将增益到期顺序错误"), Frame + 1));
					return false;
				}
			}
			for (const auto& Exec : Sim.GetActiveSkills())
			{
				if (Exec.NextKey != (Step < 9 ? 1 : Step < 12 ? 3 : 4))
				{
					Test.AddError(FString::Printf(TEXT("采样第 %d 步关键帧进度异常"), Frame + 1));
					return false;
				}
			}
			return true;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillScale, "WarSim.M2.Sandbox.SkillScale",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FSkillScale::RunTest(const FString&)
	{
		auto Plain = MakeUnique<FRun>();
		auto Observed = MakeUnique<FRun>();
		if (!Start(*this, Plain->Sim) || !Start(*this, Observed->Sim)) { return false; }
		FWSFSkillHistory History;
		History.Bind(Observed->Sim);
		int32 Animations = 0;
		const auto Handle = Observed->Sim.OnSkillAnimation.AddLambda(
			[&Animations](FWSFHeroId, const FWSFSkillAnimTrackKey&) { ++Animations; });
		ON_SCOPE_EXIT
		{
			Observed->Sim.OnSkillAnimation.Remove(Handle);
			History.Unbind(Observed->Sim);
		};

		FWSFChecksum Timeline;
		FVolley Inputs;
		for (int32 Frame = -Warmup; Frame < Samples; ++Frame)
		{
			if (Frame >= 0 && Frame % Period == 0) { Inputs.Aim(Plain->Sim, Frame / Period); }
			// 逐步交换先后顺序，同帧齐射也轮换先行方。每一份仿真均完整执行一次。
			const bool bObservedFirst = ((Frame + Warmup + FMath::Max(Frame, 0) / Period) % 2) != 0;
			auto& First = bObservedFirst ? *Observed : *Plain;
			auto& Second = bObservedFirst ? *Plain : *Observed;
			if (!First.Advance(*this, Frame, Inputs) || !Second.Advance(*this, Frame, Inputs)) { return false; }
			const uint64 Hash = Snapshot(Plain->Sim);
			if (Hash != Snapshot(Observed->Sim))
			{
				AddError(FString::Printf(TEXT("开关技能记录后第 %d 步状态分叉（含预热）"), Frame + Warmup + 1));
				return false;
			}
			Timeline.AddUInt64(Hash);
			if (Frame >= 0 && Animations != Casters * (Frame / Period + (Frame % Period >= 8 ? 1 : 0)))
			{
				AddError(FString::Printf(TEXT("动作通知不在预期帧 %d，累计 %d 次"), Frame + 1, Animations));
				return false;
			}
		}
		TestTrue(TEXT("实际记录了技能事件，全部施法者已结束冷却"), History.Num() == FWSFSkillHistory::Capacity
			&& !Observed->Sim.GetHeroes().ContainsByPredicate([](const auto& Hero)
			{
				return Hero.SkillUsesCount[0] != Waves || Hero.SkillCooldownRemaining[0] > KINDA_SMALL_NUMBER;
			}));
		AddInfo(FString::Printf(TEXT("技能负载 | %d 兵 %d 将 %d 步预热 %d 步实测 | 施放 %d 动作 %d 历史 %d 烟峰值 %d | 逐帧一致 %016llx"),
			Soldiers, Casters, Warmup, Samples, Waves * Casters, Animations, History.Num(), Observed->PeakSmoke, Timeline.Finalize()));
		for (int32 I = 0; I < Waves; ++I)
		{
			TestEqual(TEXT("观测开关不改变即时命中人数"), Plain->Damaged[I], Observed->Damaged[I]);
			AddInfo(FString::Printf(TEXT("技能负载 | 第 %d 轮 即时受击 %d 人 | 施法含首击 关 %.3f 开 %.3f ms"),
				I + 1, Plain->Damaged[I], Plain->CommandsMs[I], Observed->CommandsMs[I]));
		}
		for (auto* Run : {Plain.Get(), Observed.Get()})
		{
			AddInfo(FString::Printf(TEXT("技能负载 | 记录%s 含施法 %s | 二次命中步峰值 %.3f 落烟步峰值 %.3f ms"),
				Run == Plain.Get() ? TEXT("关") : TEXT("开"), *Run->Timing.Summary(), Run->HitPeakMs, Run->SurfacePeakMs));
		}
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
