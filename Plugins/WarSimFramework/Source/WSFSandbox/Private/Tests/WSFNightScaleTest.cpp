// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "Debug/WSFBattleVisualDebugger.h"
#include "Behavior/WSFBehaviorProfile.h"
#include "Behavior/WSFTactic.h"
#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/Canvas.h"
#include "GameFramework/HUD.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Tests/AutomationCommon.h"
#include "Weather/WSFWeatherSystem.h"

namespace WSFNightScaleTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIlluminationDiscs, "WarSim.M2.Environment.IlluminationDiscs",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	/** 不做行裁剪，直接按定义在全场采样。覆盖小半径、正好落在圆周、越界、重叠、非整数格距和跨块光盘。 */
	WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT
	bool FIlluminationDiscs::RunTest(const FString&)
	{
		FWSFBattleEnvironmentState Night;
		Night.FixedTimeOfDayNormalized = 0;
		for (float Size : {100.f, 37.125f})
		{
			FWSFBattleField25D Field;
			Field.Initialize(73, 39, Size, {-3107.25f, -815.5f});
			TArray<FWSFCellElementState> Elements;
			Elements.SetNum(Field.GetNumCells());
			const int32 Fixed = Field.GetCellIndex(2, 3);
			Elements[Fixed].bStaticLightSource = true;
			const TArray<FVector2f> Lights = {Field.CellToWorldCenter(35, 18), Field.CellToWorldCenter(0, 38),
				Field.CellToWorldCenter(58, 26) + FVector2f(14.25f, 4.375f), Field.Origin2D - FVector2f(Size, Size)};
			for (float Radius : {.2f * Size, Size, 5.f * Size, 520.f, 33.5f * Size})
			{
				TArray<float> Grid;
				FWSFWeatherSystem::BuildIlluminationGrid(Field, Elements, Night, Lights, 6, Radius, Grid);
				for (int32 Y = 0; Y < Field.GridHeight; ++Y)
				{
					for (int32 X = 0; X < Field.GridWidth; ++X)
					{
						const FVector2f P = Field.CellToWorldCenter(X, Y);
						const auto Disc = [&](FVector2f Origin, float R)
						{
							const float D2 = FVector2f::DistSquared(Origin, P);
							const float R2 = R * R;
							return D2 > R2 ? 0.f : FMath::Max(.1f, 1.f - (D2 * (1.f / R2)) * .9f);
						};
						float Expected = Disc(Field.CellToWorldCenter(2, 3), 6 * Size);
						for (const auto Light : Lights)
						{
							Expected = Field.WorldToCell(Light) == FIntPoint(X, Y) ? 1.f : FMath::Max(Expected, Disc(Light, Radius));
						}
						if (Grid[Field.GetCellIndex(X, Y)] != Expected)
						{
							AddError(FString::Printf(TEXT("格距 %.3f 半径 %.3f 在 (%d,%d) 偏离逐格参考值"), Size, Radius, X, Y));
							return false;
						}
					}
				}
			}
		}
		return true;
	}
	WSF_PRAGMA_END_DETERMINISTIC_FLOAT

	constexpr int32 Warmup = 15;
	constexpr int32 Samples = 120;
	constexpr int32 Lanes = 8;
	constexpr int32 Members = 100;
	constexpr int32 Population = 2 * Lanes * Members;

	enum class ELoad : uint8 { Torches, Fire, Smoke };

	/** 固定 16 支百人队，远近混编。三轮共享种子和布阵，只改变地表输入。 */
	static bool Start(FAutomationTestBase& Test, FWSFBattleSimulation& Sim, ELoad Load)
	{
		FWSFBattleField25D Field;
		Field.Initialize(64, 144, 100, FVector2f(-3200, -7200));
		FWSFBattleInitContext Context;
		Context.RandomSeed = 2718;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.Environment.FixedTimeOfDayNormalized = 0;
		Context.Environment.GlobalVisionMultiplier = .45f;
		auto* Ground = NewObject<UWSFTerrainProfile>();
		Ground->bFlammable = true;
		Ground->DefaultFuelTicks = 45;
		Context.TerrainPalette.Add(Ground);
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (int32 Lane = 0; Lane < Lanes; ++Lane)
			{
				const FName Row = Lane % 4 == Side ? TEXT("Ranged") : TEXT("Melee");
				const FVector2f P(Side ? 560.f : -560.f, (Lane - 3.5f) * 1600.f);
				Context.ParticipatingSquads.Add({FWSFSquadId(1 + Side * Lanes + Lane), FWSFFactionId(1 + Side),
					Row, Members, P, Side ? 180.f : 0.f});
			}
		}
		auto Troop = [](bool bRanged)
		{
			FWSFTroopTableRow Row;
			Row.bCarriesTorchAtNight = true;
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
			Plan->Name = TEXT("夜战");
			auto& Stage = Plan->Stages.AddDefaulted_GetRef();
			Stage.Name = TEXT("交战");
			Stage.Rules = Profile->Rules;
			Profile->Tactics.Add(Plan);
			Row.BehaviorProfile = Profile;
			return Row;
		};
		if (!Sim.InitializeBattle(Context, Field, {{TEXT("Melee"), Troop(false)}, {TEXT("Ranged"), Troop(true)}}, {}))
		{
			Test.AddError(TEXT("夜战压力场初始化失败"));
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
		if (!Test.TestTrue(TEXT("全员入场且处于夜战"), Sim.GetUnits().NumUnits == Population
			&& Sim.GetEnvironment().IsNightBattle() && Sim.StartCombat())) { return false; }

		// 四片火区持续外扩。烟幕轮在火区之间另放烟幕，覆盖部分射线，仍留出无烟接战带。
		if (Load != ELoad::Torches)
		{
			for (int32 I = 0; I < 4; ++I)
			{
				const float Y = (I - 1.5f) * 3200;
				Sim.ApplySurfaceElementCircle({0, Y}, 1050, EWSFBuiltinElementType::Fire, 0);
			}
		}
		if (Load == ELoad::Smoke)
		{
			for (int32 I = -1; I <= 1; ++I)
			{
				Sim.ApplySurfaceElementCircle({0, I * 3200.f}, 550, EWSFBuiltinElementType::DenseSmoke, 45);
			}
		}
		return true;
	}

	struct FTiming
	{
		TArray<double, TInlineAllocator<Samples>> Times;
		double Sum = 0;
		int32 Over = 0, Run = 0, Longest = 0;

		void Add(double Seconds)
		{
			const double Ms = Seconds * 1000;
			Times.Add(Ms);
			Sum += Ms;
			Run = Ms > 1000.0 / 30 ? Run + 1 : 0;
			Over += Run > 0;
			Longest = FMath::Max(Longest, Run);
		}

		FString Summary()
		{
			Times.Sort();
			const int32 N = Times.Num();
			return N ? FString::Printf(TEXT("均值 %.3f P95 %.3f P99 %.3f 峰值 %.3f ms"), Sum / N,
				Times[(N * 95 + 99) / 100 - 1], Times[(N * 99 + 99) / 100 - 1], Times.Last()) : TEXT("无采样");
		}
	};

	/** 可见性和光场逐格比较，战斗状态按稳定编号写入指纹。禁止将耗时、绘制次数混入仿真。 */
	static uint64 Snapshot(const FWSFBattleSimulation& Sim)
	{
		FWSFChecksum Sum;
		const auto& U = Sim.GetUnits();
		for (int32 I = 0; I < U.NumUnits; ++I)
		{
			Sum.AddBool(U.bAlive[I] != 0);
			Sum.AddVector2f(U.Pos2D[I]);
			Sum.AddVector2f(U.Vel2D[I]);
			Sum.AddFloat(U.Health[I]);
			Sum.AddFloat(U.AttackCooldown[I]);
			Sum.AddInt32(U.LastTargetUnitIndex[I]);
		}
		for (const auto& Squad : Sim.GetSquads())
		{
			Sum.AddBool(Squad.bVisibleToEnemy);
			Sum.AddInt32(Squad.TargetEnemySquadIndex);
			Sum.AddFloat(Squad.CurrentMorale);
		}
		for (const auto& Shot : Sim.GetProjectiles())
		{
			Sum.AddVector3f(Shot.Pos3D);
			Sum.AddInt32(Shot.SourceUnitIndex);
		}
		const auto Elements = Sim.GetEnvironmentSimulator().GetElementCells();
		for (int32 I = 0; I < Elements.Num(); ++I)
		{
			Sum.AddFloat(Sim.GetCellLight(I));
			Elements[I].AppendChecksum(Sum);
		}
		return Sum.Finalize();
	}

	/** 实际视口提供画布，测试局只复用 F5 绘制入口。每步必须收到一次绘制回调，再比较开关两份战局。 */
	class FPlayNightScale final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayNightScale(FAutomationTestBase& InTest, ELoad InLoad) : Test(InTest), Load(InLoad) {}
		~FPlayNightScale() { AHUD::OnHUDPostRender.Remove(DrawHandle); }

		virtual bool Update() override
		{
			if (!DrawHandle.IsValid())
			{
				auto* World = AutomationCommon::GetAnyGameWorld();
				auto* Player = World ? World->GetFirstPlayerController() : nullptr;
				HUD = Player ? Player->GetHUD() : nullptr;
				if (!HUD.IsValid()) { Test.AddError(TEXT("夜战负载缺少视口")); return true; }
				if (!Start(Test, Visible, Load) || !Start(Test, Hidden, Load)) { return true; }
				DrawHandle = AHUD::OnHUDPostRender.AddRaw(this, &FPlayNightScale::Render);
			}
			if (bPending)
			{
				if (++WaitFrames < 120) { return false; }
				Test.AddError(TEXT("未收到有效的 F5 视口绘制回调"));
				return true;
			}
			if (Frame > -Warmup)
			{
				const uint64 Hash = Snapshot(Visible);
				if (Hash != Snapshot(Hidden))
				{
					Test.AddError(FString::Printf(TEXT("开关 F5 后第 %d 步状态不一致"), Frame + Warmup));
					return true;
				}
				Timeline.AddUInt64(Hash);
			}
			if (Frame == Samples)
			{
				const TCHAR* Label = Load == ELoad::Torches ? TEXT("持炬") : Load == ELoad::Fire ? TEXT("持炬加火") : TEXT("持炬火烟");
				Test.AddInfo(FString::Printf(TEXT("光照负载 | %s %d 人 %d 步 火峰值 %d 烟峰值 %d 逐帧一致 %016llx"),
					Label, Population, Samples, PeakFire, PeakSmoke, Timeline.Finalize()));
				Test.AddInfo(FString::Printf(TEXT("光照负载 | %s 仿真 %s 超时 %d 最长连续 %d"), Label, *Step.Summary(), Step.Over, Step.Longest));
				Test.AddInfo(FString::Printf(TEXT("光照负载 | %s 独立重建 %s F5 提交 %s"), Label, *Light.Summary(), *Draw.Summary()));
				Test.TestTrue(TEXT("逐帧提交真实绘制，全部火把持续参与"), Draw.Times.Num() == Samples && Torches.Num() == Population);
				Test.TestTrue(TEXT("负载实际产生火和烟"), (Load == ELoad::Torches ? PeakFire == 0 : PeakFire > 1000)
					&& (Load == ELoad::Smoke ? PeakSmoke > 100 : PeakSmoke == 0));
				return true;
			}

			// 仿真计时只包含一次完整逻辑步。第二份相同输入只用于比较，校验与额外光照测量均在计时外。
			const double Begin = FPlatformTime::Seconds();
			Visible.StepFixedTick(1.f / 30);
			if (Frame >= 0) { Step.Add(FPlatformTime::Seconds() - Begin); }
			Hidden.StepFixedTick(1.f / 30);
			if (!ProbeLight()) { return true; }
			WaitFrames = 0;
			bPending = true;
			++Frame;
			return false;
		}
	private:
		void Render(AHUD* Owner, UCanvas* Canvas)
		{
			if (!bPending || Owner != HUD.Get() || !Canvas || !Canvas->Canvas || !Canvas->SceneView) { return; }
			const double Begin = FPlatformTime::Seconds();
			FWSFBattleVisualDebugger::DrawNightIllumination(Canvas, Visible, FWSFSquadId(1));
			if (Frame > 0) { Draw.Add(FPlatformTime::Seconds() - Begin); }
			bPending = false;
		}

		bool ProbeLight()
		{
			const auto& Field = Visible.GetBattleField();
			const auto& Units = Visible.GetUnits();
			const auto Elements = Visible.GetEnvironmentSimulator().GetElementCells();
			Torches.Reset();
			for (int32 I = 0; I < Units.NumUnits; ++I)
			{
				if (Units.bAlive[I] && Units.bCarriesTorch[I]) { Torches.Add(Units.Pos2D[I]); }
			}
			const double Begin = FPlatformTime::Seconds();
			FWSFWeatherSystem::BuildIlluminationGrid(Field, Elements, Visible.GetEnvironment(), Torches,
				FWSFBattleSimulation::StaticLightRadiusCells, FWSFBattleSimulation::TorchRadiusCm, LightGrid);
			if (Frame >= 0) { Light.Add(FPlatformTime::Seconds() - Begin); }
			int32 Burning = 0, Smoke = 0;
			for (int32 I = 0; I < Elements.Num(); ++I)
			{
				if (LightGrid[I] != Visible.GetCellLight(I))
				{
					Test.AddError(FString::Printf(TEXT("第 %d 步第 %d 格缓存与独立重建光照不一致"), Frame + Warmup, I));
					return false;
				}
				Burning += Elements[I].ElementIndex == uint8(EWSFBuiltinElementType::Fire);
				Smoke += Elements[I].ElementIndex == uint8(EWSFBuiltinElementType::DenseSmoke);
			}
			PeakFire = FMath::Max(PeakFire, Burning);
			PeakSmoke = FMath::Max(PeakSmoke, Smoke);
			return true;
		}

		FAutomationTestBase& Test;
		ELoad Load;
		FWSFBattleSimulation Visible, Hidden;
		FWSFChecksum Timeline;
		FTiming Step, Light, Draw;
		TArray<FVector2f> Torches;
		TArray<float> LightGrid;
		TWeakObjectPtr<AHUD> HUD;
		FDelegateHandle DrawHandle;
		int32 Frame = -Warmup, WaitFrames = 0, PeakFire = 0, PeakSmoke = 0;
		bool bPending = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNightScaleTest, "WarSim.Interactive.NightScale",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FNightScaleTest::RunTest(const FString&)
	{
		const auto* Map = WSFMarchTests::FindMap(TEXT("WSF.VisibilityComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		for (const ELoad Load : {ELoad::Torches, ELoad::Fire, ELoad::Smoke})
		{
			FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayNightScale>(*this, Load));
		}
		return true;
	}
}

#endif
