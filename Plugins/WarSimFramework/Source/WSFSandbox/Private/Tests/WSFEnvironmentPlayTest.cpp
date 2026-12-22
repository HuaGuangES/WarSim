// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "UI/WSFMarchSandbox.h"
#include "AssetCompilingManager.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

namespace WSFMarchTests
{
	static void CaptureEnvironment(const TCHAR* Name)
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
		{
			const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation");
			IFileManager::Get().MakeDirectory(*Directory, true);
			FScreenshotRequest::RequestScreenshot(Directory / FString::Printf(TEXT("L05_%s.png"), Name), false, false);
		}
	}

	/** 同一布阵两次夜战，在开启和关闭 F5 的视口分别推进。截图等待不计入仿真时间。 */
	class FPlayVisibility final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayVisibility(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || Scene->GetActivePreset()->InspectionLightCells.IsEmpty())
			{
				Test.AddError(TEXT("视野对照场景未完成装配"));
				return true;
			}
			const auto& Sim = Scene->GetBattle()->GetSimulation();
			const auto& Units = Sim.GetUnits();
			const auto& Shot = Sim.GetCombatTrace();
			const auto Button = [&](EAction Action)
			{
				const FName Name(*FString::FromInt(1 + static_cast<int32>(Action)));
				if (!HUD->GetHitBoxWithName(Name)) { Test.AddError(FString::Printf(TEXT("未找到按钮 %s"), *Name.ToString())); }
				HUD->NotifyHitBoxClick(Name);
			};
			const auto Step = [&](int32 Count)
			{
				for (int32 I = 0; I < Count; ++I)
				{
					if (!Scene->StepOnce()) { Test.AddError(Scene->LastMessage); return false; }
				}
				return true;
			};
			const auto Check = [&](const TCHAR* Stage, bool bExpectedVisible, bool bExpectedSight)
			{
				const bool bVisible = Sim.IsPositionVisibleToFaction(Units.Pos2D[1], Units.FactionId[0]);
				const bool bSight = Sim.HasUnitSight(0, 1);
				Test.AddInfo(FString::Printf(TEXT("视野对照 | %s F5=%d 可见=%d 视线=%d 发射=%lld 伤害=%.2f 距离=%.1f"),
					Stage, Player->ShowIllumination(), bVisible, bSight, Shot.Launch, Shot.Damage,
					FVector2f::Distance(Units.Pos2D[0], Units.Pos2D[1])));
				Test.TestTrue(Stage, bVisible == bExpectedVisible && bSight == bExpectedSight
					&& Units.Pos2D[0] == FVector2f(-800, 0) && Units.Pos2D[1] == FVector2f(800, 0));
			};
			if (++Frame == 1) { FAssetCompilingManager::Get().FinishAllCompilation(); }
			if (Frame < 10) { return false; }
			if (Units.NumUnits != 2 || Shot.Source != 0)
			{
				Test.AddError(TEXT("需要一对一观察主队成员"));
				return true;
			}
			switch (Frame)
			{
			case 10:
				Test.TestTrue(TEXT("白昼、暂停、定位交战"), !Sim.GetEnvironment().IsNightBattle() && Player->FixedDeployment()
					&& Scene->GetBattle()->IsBattlePaused() && Shot.Launch < 0);
				Check(TEXT("晴昼"), true, true);
				Button(EAction::Fog);
				Check(TEXT("雾中"), false, false);
				break;
			case 13:
				Button(EAction::Combat);
				if (!Step(60)) { return true; }
				Test.TestTrue(TEXT("雾中超出视距不出手"), Shot.Launch < 0);
				Button(EAction::Fog);
				if (!Step(60)) { return true; }
				Check(TEXT("雾散"), true, true);
				Test.TestTrue(TEXT("放晴后恢复出手并命中"), Shot.Launch >= 60 && Shot.Damage > 0);
				Button(EAction::Reset);
				break;
			case 16:
			case 36:
				Button(EAction::DayNight);
				Button(EAction::Illumination);
				if (Frame == 36) { Button(EAction::Inspect); }
				Test.TestEqual(TEXT("第二次关闭检查面板"), Player->ShowInspector(), Frame == 16);
				Test.TestEqual(TEXT("切换 F5"), Player->ShowIllumination(), Frame == 16);
				Check(TEXT("子夜"), false, false);
				Button(EAction::Combat);
				// 绕过按钮禁用状态，直接验证战中热键也不能改时辰。
				Player->ExecuteAction(EAction::DayNight);
				if (!Step(60)) { return true; }
				Test.TestTrue(TEXT("子夜锁定，暗处未发射"), Sim.GetEnvironment().IsNightBattle() && Shot.Launch < 0);
				break;
			case 19:
				CaptureEnvironment(TEXT("Dark"));
				break;
			case 20:
			case 40:
				Button(EAction::Campfire);
				Check(TEXT("点亮"), true, true);
				Test.TestFalse(TEXT("观察者仍在暗处"), Sim.IsWorldPosIlluminated(Units.Pos2D[0]));
				break;
			case 23:
				CaptureEnvironment(TEXT("Night"));
				break;
			case 24:
			case 44:
				Button(EAction::Smoke);
				if (!Step(48)) { return true; }
				Check(TEXT("烟中"), true, false);
				Test.TestTrue(TEXT("目标受照但烟中无实弹"), Shot.Launch < 0 && Sim.GetProjectiles().IsEmpty());
				break;
			case 27:
				CaptureEnvironment(TEXT("Smoke"));
				break;
			case 28:
			case 48:
				// 在最后一个烟幕步结束前与结束后分别核验，避免只看最后一发而遗漏提前开火。
				if (!Step(41)) { return true; }
				Test.TestTrue(TEXT("烟幕持续期间不得提前出手"), !Sim.HasUnitSight(0, 1) && Shot.Launch < 0);
				if (!Step(61)) { return true; }
				Check(TEXT("烟散"), true, true);
				Test.TestTrue(TEXT("烟散后恢复射击并造成伤害"), Shot.Launch >= 150 && Shot.Damage > 0);
				if (Frame == 28)
				{
					Launch = Shot.Launch;
					Health = Units.Health[1];
				}
				else
				{
					Test.TestTrue(TEXT("关闭透视层后发射帧和目标生命完全一致"), Launch == Shot.Launch && Health == Units.Health[1]);
				}
				Button(EAction::Campfire);
				Check(TEXT("熄灯"), false, false);
				if (!Step(90)) { return true; }
				Test.TestTrue(TEXT("熄灯后未再次出手或受伤"), Shot.Launch == Launch && Units.Health[1] == Health);
				Button(EAction::Reset);
				break;
			case 51:
				Test.TestTrue(TEXT("重置后恢复晴昼和初始生命"), !Sim.GetEnvironment().IsNightBattle()
					&& !Sim.IsDayVisionLimited() && Units.Health == Units.MaxHealth && Shot.Launch < 0);
				Player->ExecuteAction(EAction::Troop);
				Button(EAction::DayNight);
				Test.TestTrue(TEXT("换装持炬兵种，只照亮自己附近"), Sim.GetUnits().bCarriesTorch[0]
					&& Sim.IsWorldPosIlluminated(Sim.GetUnits().Pos2D[0]) && !Sim.IsWorldPosIlluminated(Sim.GetUnits().Pos2D[1]));
				return true;
			}
			return false;
		}

	private:


		FAutomationTestBase& Test;
		int32 Frame = 0;
		int64 Launch = -1;
		float Health = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVisibilityTest, "WarSim.Interactive.Visibility",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FVisibilityTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.VisibilityComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayVisibility>(*this));
		return true;
	}
	/** 用视口投影落笔，依次核验地表反应、照明与同种子反向风。每个试验都从原剧本重开。 */
	class FPlaySurface final : public IAutomationLatentCommand
	{
	public:
		explicit FPlaySurface(FAutomationTestBase& InTest, bool bRain = false) : Test(InTest), bRainTrial(bRain) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			using EType = EWSFBuiltinElementType;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || Scene->GetActivePreset()->InspectionLightCells.IsEmpty())
			{
				Test.AddError(TEXT("地表对照场景未完成装配"));
				return true;
			}
			if (++Frame == 1) { FAssetCompilingManager::Get().FinishAllCompilation(); }
			if (Frame < 10) { return false; }
			auto& Battle = *Scene->GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto& Field = Sim.GetBattleField();
			const auto& Weather = Sim.GetEnvironment();
			const auto Button = [&](EAction Action)
			{
				const FName Name(*FString::FromInt(1 + static_cast<int32>(Action)));
				if (!HUD->GetHitBoxWithName(Name)) { Test.AddError(FString::Printf(TEXT("缺少地表操作按钮 %s"), *Name.ToString())); }
				HUD->NotifyHitBoxClick(Name);
			};
			const auto Paint = [&](EAction Tool, FVector2f P)
			{
				FVector2D Screen;
				FIntPoint Cell;
				Button(Tool);
				if (!Player->IsTool(Tool) || !Player->ProjectWorldLocationToScreen(FVector(P.X, P.Y, Field.SampleGroundHeight(P)), Screen)
					|| !Player->ResolveCell(Screen, Cell) || Cell != Field.WorldToCell(P))
				{
					Test.AddError(TEXT("地表工具未生效或拾取格不匹配"));
					return false;
				}
				Player->PickDestination(Screen);
				return Test.TestTrue(TEXT("单次落笔结束后保留观察格"), !Player->IsTool(Tool)
					&& Player->GetSurfaceSample().IsSet() && Player->GetSurfaceSample().GetValue() == Cell);
			};
			const auto Step = [&](int32 Count)
			{
				for (int32 I = 0; I < Count; ++I)
				{
					if (!Scene->StepOnce()) { Test.AddError(Scene->LastMessage); return false; }
				}
				return true;
			};
			const auto At = [&](FVector2f P) -> const FWSFCellElementState& { return Sim.GetCellElement(Field.WorldToCell(P)); };
			if (bRainTrial)
			{
				// 两个相邻格共享天气，只有蓄水格应立即化为蒸汽。计数以环境步为准，暂停落笔不耗时。
				const FVector2f Bank(0, 700), Pool(0, 800);
				const auto& Env = Sim.GetEnvironmentSimulator();
				const auto Depth = [&]() { return Env.GetWaterDepth(Field.GetCellIndex(Field.WorldToCell(Pool))); };
				const auto FireCount = [&]()
				{
					int32 Count = 0;
					for (const auto& Elem : Env.GetElementCells()) { Count += Elem.ElementIndex == uint8(EType::Fire); }
					return Count;
				};
				switch (Frame)
				{
				case 10:
					Button(EAction::DayNight);
					Button(EAction::Fog);
					Button(EAction::Rain);
					Test.TestTrue(TEXT("夜雾转暴雨按新天气重算视距"), Weather.IsNightBattle()
						&& Weather.GlobalVisionMultiplier == .4f && Weather.AmbientWetness >= .85f);
					Button(EAction::Fog);
					Test.TestTrue(TEXT("切换浓雾不残留雨水湿度"), Weather.GlobalVisionMultiplier == .35f && Weather.AmbientWetness == 0);
					Button(EAction::Rain);
					Button(EAction::Combat);
					break;
				case 13:
					if (!Step(6)) { return true; }
					Test.TestTrue(TEXT("低地转泥，蓄水区不被覆盖"), At(Bank).ElementIndex == uint8(EType::MudBog)
						&& !At(Pool).HasActiveElement() && Depth() > Env.HydrologyConfig.FireQuenchWaterDepth);
					if (!Paint(EAction::Ignite, Bank) || !Paint(EAction::Ignite, Pool)) { return true; }
					Test.TestTrue(TEXT("岸边燃烧，积水格当场起雾且不自发光"), At(Bank).IsLuminous() && At(Bank).RemainingTicks == 45
						&& At(Pool).IsSmokeObscured() && At(Pool).ElementIndex == uint8(EType::DenseSmoke)
						&& At(Pool).RemainingTicks == 20 && !At(Pool).IsLuminous() && !At(Pool).bScorchedInert);
					if (!Step(30)) { return true; }
					if (!Paint(EAction::Ignite, Bank) || !Paint(EAction::Ignite, Bank)) { return true; }
					Test.AddInfo(FString::Printf(TEXT("水火对照 | 湿度 %.2f 水深 %.2f cm 第 5 环境步 重复点火后岸边燃料 %d 水中蒸汽 %d"),
						Weather.AmbientWetness, Depth(), At(Bank).RemainingTicks, At(Pool).RemainingTicks));
					Test.TestTrue(TEXT("重复点火不凭空补充燃料"), At(Bank).RemainingTicks == 30 && At(Pool).RemainingTicks == 15);
					break;
				case 16:
					CaptureEnvironment(TEXT("Rain"));
					break;
				case 17:
					if (!Step(60)) { return true; }
					Test.TestTrue(TEXT("第十五步岸火烧尽，水格未被邻火点燃"), At(Bank).bScorchedInert && !At(Bank).IsLuminous()
						&& At(Pool).RemainingTicks == 5 && !At(Pool).IsLuminous());
					if (!Paint(EAction::Ignite, Bank) || !Step(29)) { return true; }
					Test.TestTrue(TEXT("焦土不能复燃，蒸汽不提前消失"), !At(Bank).HasActiveElement()
						&& At(Pool).IsSmokeObscured() && At(Pool).RemainingTicks == 1);
					if (!Step(1)) { return true; }
					Test.TestTrue(TEXT("蒸汽如期消散，未生成焦土"), !At(Pool).IsSmokeObscured() && !At(Pool).bScorchedInert);
					Test.AddInfo(FString::Printf(TEXT("水火对照 | 第 20 环境步 岸边焦土 %d 水中烟雾 %d 水中焦土 %d"),
						int32(At(Bank).bScorchedInert), int32(At(Pool).IsSmokeObscured()), int32(At(Pool).bScorchedInert)));
					Button(EAction::Rain);
					Test.TestTrue(TEXT("放晴后时辰不变，恢复基础夜视"), Weather.AmbientWetness == 0 && Weather.IsNightBattle()
						&& Weather.GlobalVisionMultiplier == .45f);
					Button(EAction::Reset);
					break;
				case 20:
					Button(EAction::Combat);
					break;
				case 23:
					if (!Paint(EAction::Ignite, FVector2f::ZeroVector) || !Step(60)) { return true; }
					DryCount = FireCount();
					Button(EAction::Reset);
					break;
				case 26:
					Button(EAction::Rain);
					Button(EAction::Combat);
					break;
				case 29:
					if (!Paint(EAction::Ignite, FVector2f::ZeroVector) || !Step(60)) { return true; }
					Test.AddInfo(FString::Printf(TEXT("水火对照 | 同种子静风 第 60 帧 晴天 %d 格 暴雨 %d 格"), DryCount, FireCount()));
					Test.TestTrue(TEXT("固定样本中暴雨抑制蔓延，点火仍有燃料消耗"), DryCount > FireCount()
						&& At(FVector2f::ZeroVector).RemainingTicks == 15);
					return true;
				}
				return false;
			}
			const FVector2f Grass(800, 400), Forest(1200, -700), Oil(1300, 500);
			switch (Frame)
			{
			case 10:
				Button(EAction::DayNight);
				Button(EAction::Illumination);
				Button(EAction::Combat);
				break;
			case 13:
				// 三处落点均在观察者下风侧，保持其存活直到第一处燃尽。末轮另测上风侧引火造成的伤亡。
				Button(EAction::WindStrength);
				Button(EAction::WindStrength);
				if (!Step(24)) { return true; }
				Test.TestTrue(TEXT("初始目标隐藏"), !Sim.HasUnitSight(0, 1) && Sim.GetCombatTrace().Launch < 0);
				if (!Paint(EAction::Ignite, Grass)) { return true; }
				Test.TestTrue(TEXT("暂停落笔立即照亮目标并恢复视线"), At(Grass).RemainingTicks == 45
					&& Sim.HasUnitSight(0, 1) && Sim.IsPositionVisibleToFaction(Sim.GetUnits().Pos2D[1], Sim.GetLeftFactionId()));
				if (!Paint(EAction::Ignite, Forest) || !Paint(EAction::Oil, Oil)) { return true; }
				Test.TestEqual(TEXT("油料尚未着火"), int32(At(Oil).ElementIndex), int32(EType::FlammableOil));
				if (!Paint(EAction::Ignite, Oil)) { return true; }
				Test.AddInfo(FString::Printf(TEXT("风火对照 | 草地 %d 林地 %d 油料 %d 环境步"), At(Grass).RemainingTicks,
					At(Forest).RemainingTicks, At(Oil).RemainingTicks));
				Test.TestTrue(TEXT("地表与矩阵决定燃料时长"), At(Forest).RemainingTicks == 90 && At(Oil).RemainingTicks == 100
					&& At(Oil).ElementIndex == uint8(EType::Fire));
				if (!Step(30)) { return true; }
				Test.TestTrue(TEXT("火光下真实出手"), Sim.GetCombatTrace().Launch >= 24);
				break;
			case 16:
				CaptureEnvironment(TEXT("Fuel"));
				break;
			case 17:
				if (!Step(240)) { return true; }
				Test.TestTrue(TEXT("草地先燃尽，林地及油料仍在燃烧"), At(Grass).bScorchedInert && !At(Grass).HasActiveElement()
					&& At(Forest).RemainingTicks == 45 && At(Oil).RemainingTicks == 55);
				if (!Paint(EAction::Ignite, Grass)) { return true; }
				Test.TestTrue(TEXT("焦土不得直接复燃"), !At(Grass).HasActiveElement());
				Button(EAction::Reset);
				break;
			case 20:
			case 30:
			case 40:
				Test.TestTrue(TEXT("重开后无地表残留"), !Player->GetSurfaceSample().IsSet() && !At(Grass).bScorchedInert
					&& !At(Oil).HasActiveElement() && !At(Forest).HasActiveElement());
				Button(EAction::WindStrength);
				Test.TestEqual(TEXT("半风力"), Weather.WindStrength, .5f);
				Button(EAction::WindStrength);
				Test.TestEqual(TEXT("满风力"), Weather.WindStrength, 1.f);
				if (Frame == 30)
				{
					Button(EAction::WindDirection);
					Button(EAction::WindDirection);
				}
				if (Frame == 40)
				{
					Button(EAction::WindStrength);
					Test.TestEqual(TEXT("静风"), Weather.WindStrength, 0.f);
				}
				Button(EAction::Combat);
				break;
			case 23:
			case 33:
			case 43:
			{
				const FVector2f Center(0, 0);
				if (!Paint(EAction::Ignite, Center) || !Step(60)) { return true; }
				int32 Count = 0, Offset = 0;
				for (int32 Y = 0; Y < Field.GridHeight; ++Y)
				{
					for (int32 X = 0; X < Field.GridWidth; ++X)
					{
						if (Sim.GetCellElement(X, Y).ElementIndex != uint8(EType::Fire)) { continue; }
						++Count;
						Offset += X - Field.WorldToCell(Center).X;
					}
				}
				Test.AddInfo(FString::Printf(TEXT("风火对照 | 横风 %.1f 第 60 帧 燃烧 %d 格 横向重心偏移 %.2f 格"),
					Weather.WindDirection.X * Weather.WindStrength, Count, float(Offset) / FMath::Max(Count, 1)));
				Test.TestTrue(TEXT("风向反转后火势重心反向偏移"), Count > 1 && (Frame == 43 || (Frame == 23 ? Offset > 0 : Offset < 0)));
				break;
			}
			case 26:
				CaptureEnvironment(TEXT("Wind"));
				break;
			case 27:
			case 37:
				Button(EAction::Reset);
				break;
			case 46:
				Button(EAction::Reset);
				break;
			case 49:
				Button(EAction::DayNight);
				Button(EAction::Combat);
				break;
			case 52:
				if (!Step(24) || !Paint(EAction::Ignite, Grass) || !Paint(EAction::Ignite, FVector2f(-1200, -700))
					|| !Paint(EAction::Oil, Oil) || !Paint(EAction::Ignite, Oil)) { return true; }
				for (int32 I = 0; I < 270 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I)
				{
					if (!Step(1)) { return true; }
				}
				Test.AddInfo(FString::Printf(TEXT("风火对照 | 静风双侧点火 第 %lld 帧 观察者存活 %d 结算 %d"),
					Battle.GetStepAccumulator().CurrentTickIndex, int32(Sim.GetUnits().bAlive[0]), Sim.GetPhase() == EWSFBattlePhase::Settlement));
				Test.TestTrue(TEXT("定位不豁免火焰伤害，火势波及观察者后正常结算"),
					!Sim.GetUnits().bAlive[0] && Sim.GetPhase() == EWSFBattlePhase::Settlement);
				return true;
			}
			return false;
		}
	private:
		FAutomationTestBase& Test;
		int32 Frame = 0;
		bool bRainTrial = false;
		int32 DryCount = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRainSurfaceTest, "WarSim.Interactive.RainSurface",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FRainSurfaceTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.VisibilityComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlaySurface>(*this, true));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSurfaceTest, "WarSim.Interactive.SurfaceElements",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FSurfaceTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.VisibilityComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlaySurface>(*this));
		return true;
	}
}

#endif
