// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "AssetCompilingManager.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Tags/WSFUnitTags.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tests/AutomationCommon.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "UI/WSFBattleSandboxMode.h"
#include "UnrealClient.h"

namespace WSFSkillTests
{
	/** 渲染帧只用来等待镜头、鼠标和按键。判定时间以暂停时实际推进的固定步计量。 */
	class FPlaySkills final : public IAutomationLatentCommand
	{
	public:
		explicit FPlaySkills(FAutomationTestBase& InTest) : Test(InTest) {}
		~FPlaySkills() { AHUD::OnHUDPostRender.Remove(DrawHandle); }

		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? Cast<AWSFBattlePlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = World ? AWSFBattleScenario::Find(World) : nullptr;
			if (!PC || !Scene || !Scene->IsReady() || !Cast<AWSFBattleSandboxHUD>(PC->GetHUD()))
			{
				Test.AddError(TEXT("实战控制器、剧本或沙盒界面未完成装配"));
				return true;
			}
			auto& Battle = *Scene->GetBattle();
			// 编辑器可能在首次绘制前连续执行多次潜伏命令。等待本局视口实际提交，
			// 避免在相机尚未刷新时定位鼠标，或把下一张地图的画面当成施法截图。
			if (!DrawHandle.IsValid())
			{
				Battle.SetBattlePaused(true);
				FAssetCompilingManager::Get().FinishAllCompilation();
				DrawHandle = AHUD::OnHUDPostRender.AddLambda([this, HUD = PC->GetHUD()](AHUD* Owner, UCanvas*)
				{
					if (Owner == HUD) { bDrawn = true; }
				});
			}
			if (!bDrawn)
			{
				if (++Wait > 600) { Test.AddError(TEXT("未收到实战视口绘制通知")); return true; }
				return false;
			}
			Wait = 0;
			bDrawn = false;
			auto& Sim = Battle.GetSimulation();
			const auto& Units = Sim.GetUnits();
			if (Sim.GetHeroes().Num() != 1 || Sim.GetHeroes()[0].Skills.Num() != 4 || !Scene->GetActivePreset()->SkillMontage)
			{
				Test.AddError(TEXT("应装配一名武将、四个技能槽与施法动作"));
				return true;
			}
			const auto& Hero = Sim.GetHeroes()[0];
			const auto Id = Hero.HeroId;
			const FVector2f NearTarget(300, 0);
			const FVector2f Forest(900, -500);
			auto Input = [&](EInputEvent Event, FKey Key)
			{
				PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					Key, Event, FPlatformTime::Cycles64()));
			};
			auto Capture = [](const TCHAR* Name)
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFSkillCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / Name, true, false);
				}
			};

			switch (++Frame)
			{
			case 14:
			{
				Test.TestTrue(TEXT("正式镜头接管全景相机"), PC->GetViewTarget() == PC->GetPawn());
				FVector2D Left, Right;
				Test.TestTrue(TEXT("近靶在武将右侧，双方沿屏幕横轴展开"),
					PC->ProjectWorldLocationToScreen(FVector(-300, 0, 0), Left)
					&& PC->ProjectWorldLocationToScreen(FVector(300, 0, 0), Right)
					&& Right.X > Left.X && FMath::Abs(Right.Y - Left.Y) < 1);
				Test.TestTrue(TEXT("战前拒绝战中技能且未扣费"), !Sim.TryCastHeroSkill(Id, 0, NearTarget)
					&& Hero.CurrentMana == Hero.MaxMana && !Battle.IsSlowMoActive());
				Capture(TEXT("SkillDeployment.png"));
				break;
			}
			case 18:
			{
				Test.TestTrue(TEXT("起风即时生效且仅扣一次"), Sim.TryCastHeroSkill(Id, 2, NearTarget)
					&& Sim.GetEnvironment().GetWindVector().Equals(FVector2f(.8f, 0))
					&& !Sim.TryCastHeroSkill(Id, 2, NearTarget) && Hero.CurrentMana == Hero.MaxMana - 15);
				Test.TestTrue(TEXT("开战后拒绝军师技"), Battle.BeginCombatPhase()
					&& !Sim.TryCastHeroSkill(Id, 3, NearTarget) && Hero.CurrentMana == Hero.MaxMana - 15);
				Battle.SetBattleTimeScale(2.0f);
				Test.TestTrue(TEXT("瞄准覆盖二倍速"), PC->ArmSkillAiming(Id, 0)
					&& FMath::IsNearlyEqual(Battle.GetEffectiveBattleTimeScale(), .1f));
				PC->CancelSkillAiming();
				Test.TestTrue(TEXT("取消恢复二倍速，无消耗"), !Battle.IsSlowMoActive()
					&& Battle.GetEffectiveBattleTimeScale() == 2 && Hero.CurrentMana == Hero.MaxMana - 15
					&& Hero.SkillUsesCount[0] == 0 && Hero.SkillCooldownRemaining[0] == 0);
				Battle.SetBattlePaused(true);
				FVector2D Pixel;
				if (!Test.TestTrue(TEXT("近靶可投影并进入瞄准"), PC->ProjectWorldLocationToScreen(FVector(300, 0, 0), Pixel)
					&& PC->ArmSkillAiming(Id, 0))) { return true; }
				PC->SetMouseLocation(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
				break;
			}
			case 22:
				Capture(TEXT("SkillAiming.png"));
				break;
			case 24:
			{
				// 入场镜头仍可能在平滑收束。提交前用当前镜头重投影同一世界点。
				FVector2D Pixel;
				if (!Test.TestTrue(TEXT("提交前近靶仍可投影"), PC->ProjectWorldLocationToScreen(FVector(300, 0, 0), Pixel))) { return true; }
				// 窗口帧率与切图后的首帧耗时不固定。等近靶连续四次绘制的投影稳定后再点，
				// 仍由控制器处理真实鼠标输入，提交后沿用原来的世界坐标误差判定。
				StableFrames = Pixel.Equals(PreviousPixel, .5) ? StableFrames + 1 : 0;
				PreviousPixel = Pixel;
				if (++AimWait > 180) { Test.AddError(TEXT("近靶屏幕投影持续移动")); return true; }
				PC->SetMouseLocation(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
				if (StableFrames < 4) { --Frame; }
				break;
			}
			case 26:
				Test.AddInfo(FString::Printf(TEXT("技能对照 | 瞄准 %d 落点 %.1f %.1f"),
					PC->IsSkillAiming(), PC->GetAimWorldPos2D().X, PC->GetAimWorldPos2D().Y));
				Input(IE_Pressed, EKeys::LeftMouseButton);
				break;
			case 27:
				Input(IE_Released, EKeys::LeftMouseButton);
				break;
			case 30:
			{
				Test.AddInfo(FString::Printf(TEXT("技能对照 | 提交后 瞄准 %d 慢放 %d 次数 %d 技力 %.1f 冷却 %.3f 活动技能 %d"),
					PC->IsSkillAiming(), Battle.IsSlowMoActive(), Hero.SkillUsesCount[0], Hero.CurrentMana,
					Hero.SkillCooldownRemaining[0], Sim.GetActiveSkills().Num()));
				if (!Test.TestTrue(TEXT("左键提交一次，退出瞄准，冷却开始"), !PC->IsSkillAiming()
					&& !Battle.IsSlowMoActive() && Hero.SkillUsesCount[0] == 1 && Hero.CurrentMana == Hero.MaxMana - 35
					&& Hero.SkillCooldownRemaining[0] == 6 && Sim.GetActiveSkills().Num() == 1)) { return true; }
				const auto Point = Sim.GetActiveSkills()[0].TargetPos2D;
				Test.TestTrue(TEXT("落点与近靶吻合"), Point.Equals(NearTarget, 35));
				Test.TestTrue(TEXT("冷却中拒绝重施且未扣费"), !Sim.TryCastHeroSkill(Id, 0, NearTarget)
					&& Hero.CurrentMana == Hero.MaxMana - 35 && Hero.SkillUsesCount[0] == 1);
				const int64 Start = Battle.GetStepAccumulator().CurrentTickIndex;
				for (int32 Step = 1; Step <= 9; ++Step)
				{
					if (!Test.TestTrue(TEXT("暂停下逐步推进"), Battle.StepPausedBattle())) { return true; }
					int32 Hit = 0;
					for (int32 I = 0; I < Units.NumUnits; ++I)
					{
						if (Units.Health[I] < Units.MaxHealth[I])
						{
							++Hit;
							Test.TestTrue(TEXT("仅近处敌军受伤"), Units.FactionId[I] != Hero.FactionId && Units.Pos2D[I].X < 700);
						}
					}
					Test.TestEqual(TEXT("判定前无人受伤，第九步命中近靶三人"), Hit, Step < 9 ? 0 : 3);
					if (Step == 9)
					{
						Test.AddInfo(FString::Printf(TEXT("技能对照 | 震慑 +%lld 步 命中 %d 技力 %.1f 冷却 %.3f"),
							Battle.GetStepAccumulator().CurrentTickIndex - Start, Hit, Hero.CurrentMana, Hero.SkillCooldownRemaining[0]));
					}
				}
				break;
			}
			case 34:
			{
				// 独立地表取样，避免把命中闪光或动画当作火焰生效的依据。
				if (!Test.TestTrue(TEXT("施放引燃"), Sim.TryCastHeroSkill(Id, 1, Forest))) { return true; }
				const auto Cell = Sim.GetBattleField().WorldToCell(Forest);
				for (int32 Step = 1; Step <= 12; ++Step)
				{
					if (!Battle.StepPausedBattle()) { Test.AddError(TEXT("引燃期间未能单步")); return true; }
					Test.TestEqual(TEXT("第十二步林地点燃"), Sim.GetCellElement(Cell).ElementIndex == uint8(EWSFBuiltinElementType::Fire), Step == 12);
				}
				Test.AddInfo(FString::Printf(TEXT("技能对照 | 引燃 +12 步 燃烧剩余 %d 技力 %.1f"),
					Sim.GetCellElement(Cell).RemainingTicks, Hero.CurrentMana));
				break;
			}
			case 38:
				PC->RequestRestartScenario();
				break;
			case 42:
				Test.TestTrue(TEXT("重开恢复布阵、技力、冷却与地表"), Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment
					&& Hero.CurrentMana == Hero.MaxMana && Hero.SkillCooldownRemaining[0] == 0
					&& Sim.GetActiveSkills().IsEmpty() && !Battle.IsSlowMoActive()
					&& Sim.GetCellElement(Sim.GetBattleField().WorldToCell(Forest)).RemainingTicks == 0);
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		FDelegateHandle DrawHandle;
		bool bDrawn = false;
		FVector2D PreviousPixel = FVector2D::ZeroVector;
		int32 StableFrames = 0, AimWait = 0;
		int32 Wait = 0;
		int32 Frame = 0;
	};

	/** 编组与施法边界 复用场景实际装配和输入接口，测试不修改共享蓝图或资产。 */
	class FPlayRoster final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayRoster(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Mode = World ? World->GetAuthGameMode<AWSFBattleSandboxMode>() : nullptr;
			auto* PC = World ? Cast<AWSFBattlePlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = World ? AWSFBattleScenario::Find(World) : nullptr;
			if (!Mode || !Mode->HasRoster() || !PC || !Scene)
			{
				Test.AddError(TEXT("实战沙盒未就绪"));
				return true;
			}
			using A = EWSFRosterAction;
			auto& Battle = *Scene->GetBattle();
			auto& Sim = Battle.GetSimulation();
			const FVector2f Far(1200, 0);
			switch (++Frame)
			{
			case 1:
				// 原武将保持模板。副将用同一引燃覆盖第一槽，得到两个相同技能槽。
				if (!Test.TestTrue(TEXT("增将与换装"), Mode->Compare(A::Add) && Mode->Compare(A::Equip)
					&& Sim.GetHeroes().Num() == 2 && Sim.GetHeroes()[1].Skills.Num() == 4)) { return true; }
				Test.TestTrue(TEXT("模板及原主将技能未被改写"), Sim.GetHeroes()[0].Skills[0] != Sim.GetHeroes()[1].Skills[0]
					&& Sim.GetHeroes()[1].Skills[0] == Sim.GetHeroes()[1].Skills[1]);
				break;
			case 4:
				if (!Test.TestTrue(TEXT("近队换兵与增员，远队独立"), Mode->Compare(A::Troop) && Mode->Compare(A::More)
					&& Sim.GetSquads().Num() == 3 && Sim.GetSquads()[1].InitialCount == 4
					&& Sim.GetSquads()[1].TroopRowName != Sim.GetSquads()[2].TroopRowName && Sim.GetSquads()[2].InitialCount == 1))
				{
					Test.AddError(Mode->Describe().ToString());
					return true;
				}
				Test.TestTrue(TEXT("切换远队，拒绝减至零"), Mode->Compare(A::Target) && !Mode->Compare(A::Fewer));
				break;
			case 7:
			{
				if (!Battle.BeginCombatPhase()) { Test.AddError(TEXT("无法开战")); return true; }
				Battle.SetBattlePaused(true);
				const auto& One = Sim.GetHeroes()[0];
				const auto& Two = Sim.GetHeroes()[1];
				Test.TestTrue(TEXT("交战中不能改编"), !Mode->Compare(A::Remove));
				Test.TestTrue(TEXT("切将撤销慢放，保留暂停"), PC->ArmSkillAiming(Two.HeroId, 0) && Mode->Compare(A::Hero)
					&& !PC->IsSkillAiming() && !Battle.IsSlowMoActive() && Battle.IsBattlePaused() && Mode->SelectedHero() == One.HeroId);
				const auto& Field = Sim.GetBattleField();
				FString Error;
				FVector2f Miss;
				FVector WorldHit;
				Test.TestTrue(TEXT("未拾取到地面，不提交旧目标"), PC->ArmSkillAiming(One.HeroId, 0)
					&& !PC->TraceScreenToBattleGround(FVector2D(-50000, -50000), Miss, WorldHit)
					&& PC->IsSkillAiming() && One.CurrentMana == One.MaxMana);
				PC->CancelSkillAiming();
				Test.TestTrue(TEXT("越出场地与无效身份拒绝且无扣费"),
					!Sim.TryCastHeroSkill(One.HeroId, 0, Field.Origin2D - FVector2f(1, 0), &Error) && !Error.IsEmpty()
					&& !Sim.TryCastHeroSkill(One.HeroId, 0, Field.Origin2D + FVector2f(Field.GridWidth * Field.CellSize, 0))
					&& !Sim.TryCastHeroSkill(FWSFHeroId(), 0, Far) && One.CurrentMana == One.MaxMana && One.SkillUsesCount[0] == 0);
				if (!Test.TestTrue(TEXT("场内超距向射程边缘裁剪"), Sim.TryCastHeroSkill(One.HeroId, 0, Far)
					&& Sim.GetActiveSkills().Num() == 1 && Sim.GetActiveSkills()[0].TargetPos2D.Equals(FVector2f(450, 0), .01f))) { return true; }
				// 外部指令抢先占用鼠标正在瞄准的槽位，下一次控制器更新必须退出慢放。
				Test.TestTrue(TEXT("同技能跨将独立，同将重复槽共享次数和冷却"), PC->ArmSkillAiming(One.HeroId, 1)
					&& Sim.TryCastHeroSkill(Two.HeroId, 0, Far) && !Sim.TryCastHeroSkill(Two.HeroId, 1, Far)
					&& Two.SkillUsesCount[1] == 1 && Two.SkillCooldownRemaining[1] == Two.SkillCooldownRemaining[0]
					&& Sim.TryCastHeroSkill(One.HeroId, 1, Far) && Two.CurrentMana == 80 && One.CurrentMana == 60);
				Test.AddInfo(FString::Printf(TEXT("技能编组 | 两将技力 %.0f / %.0f 共享槽冷却 %.1f 近队 %d 远队 %d"),
					One.CurrentMana, Two.CurrentMana, Two.SkillCooldownRemaining[1], Sim.GetSquads()[1].InitialCount, Sim.GetSquads()[2].InitialCount));
				break;
			}
			case 12:
				Test.TestTrue(TEXT("资格失效不残留瞄准、慢放，暂停保持"), !PC->IsSkillAiming() && !Battle.IsSlowMoActive() && Battle.IsBattlePaused());
				Test.TestTrue(TEXT("重开保留编组与装备"), Mode->Compare(A::Retry) && Sim.GetHeroes().Num() == 2
					&& Sim.GetHeroes()[1].Skills[0] == Sim.GetHeroes()[1].Skills[1] && Sim.GetHeroes()[0].CurrentMana == 100);
				Test.TestTrue(TEXT("还原移除副将与目标覆盖"), Mode->Compare(A::Restore) && Sim.GetHeroes().Num() == 1
					&& Sim.GetSquads()[1].InitialCount == 3 && Sim.GetSquads()[1].TroopRowName == Sim.GetSquads()[2].TroopRowName);
				break;
			case 15:
				Test.TestTrue(TEXT("瞄准中重开释放暂停与慢放"), PC->ArmSkillAiming(Mode->SelectedHero(), 2)
					&& Mode->Compare(A::Retry) && !PC->IsSkillAiming() && !Battle.IsSlowMoActive() && !Battle.IsBattlePaused());
				return true;
			}
			return false;
		}

	private:
		int32 Frame = 0;
		FAutomationTestBase& Test;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRosterTest, "WarSim.Interactive.SkillsRoster",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FRosterTest::RunTest(const FString&)
	{
		const auto* Map = WSFMarchTests::FindMap(TEXT("WSF.SkillComparison"), AWSFBattleSandboxMode::StaticClass());
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayRoster>(*this));
		return true;
	}

	/** 时间轴与状态 复用场景实际装配和输入接口，测试不修改共享蓝图或资产。 */
	class FPlayEffects final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayEffects(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Mode = World ? World->GetAuthGameMode<AWSFBattleSandboxMode>() : nullptr;
			auto* PC = World ? Cast<AWSFBattlePlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = World ? AWSFBattleScenario::Find(World) : nullptr;
			if (!Mode || !Mode->HasRoster() || !PC || !Scene)
			{
				Test.AddError(TEXT("实战沙盒未就绪"));
				return true;
			}
			using A = EWSFRosterAction;
			auto& Battle = *Scene->GetBattle();
			auto& Sim = Battle.GetSimulation();
			const auto& History = Mode->GetHistory();
			auto Advance = [&](int32 Steps)
			{
				for (int32 I = 0; I < Steps; ++I)
				{
					if (!Battle.StepPausedBattle()) { Test.AddError(TEXT("无法推进技能判定")); return false; }
				}
				return true;
			};
			auto Last = [&](EWSFSkillMoment Kind, int32 Count)
			{
				return History.Num() && History.Recent(0).Kind == Kind && History.Recent(0).Count == Count
					&& History.Recent(0).Frame == Battle.GetStepAccumulator().CurrentTickIndex;
			};
			switch (++Frame)
			{
			case 4:
			{
				if (!Test.TestTrue(TEXT("切换武将模板"), Mode->Compare(A::Template)
					&& Sim.GetHeroes().Num() == 1 && Sim.GetHeroes()[0].Skills.Num() == 5)) { return true; }
				Battle.SetBattlePaused(true);
				const auto& Hero = Sim.GetHeroes()[0];
				auto Layers = [&]() { return Hero.SkillStatuses.GetTagCount(WSFTags::Status::Empowered); };
				auto Boost = [&]() { return Sim.TryCastHeroSkill(Hero.HeroId, 0, FVector2f::ZeroVector); };
				const auto& Units = Sim.GetUnits();
				const int32 Target = Units.FactionId.IndexOfByKey(Sim.GetRightFactionId());
				if (!Test.TestTrue(TEXT("激励立即生效后施放震慑"), Target != INDEX_NONE && Battle.BeginCombatPhase()
					&& Boost() && Layers() == 1 && Sim.TryCastHeroSkill(Hero.HeroId, 1, FVector2f(300, 0)))) { return true; }
				bool bPlaying = false;
				for (TActorIterator<ACharacter> It(World); It; ++It)
				{
					if (It->GetOwner() != Scene->GetCrowd()) { continue; }
					auto* Anim = It->GetMesh()->GetAnimInstance();
					bPlaying |= Anim && Anim->Montage_GetCurrentSection(Scene->GetActivePreset()->SkillMontage) == TEXT("Attack");
				}
				Test.TestTrue(TEXT("当前战局角色实际播放 Attack 段落"), bPlaying);
				const float Health = Units.Health[Target];
				if (!Advance(9)) { return true; }
				const float Damage = Health - Units.Health[Target];
				Test.TestTrue(TEXT("命中按判定时武力和目标护甲折算"), FMath::IsNearlyEqual(Damage,
					50.f * 100.f / (100.f + 1.5f * Units.Armor[Target]), .001f));
				Test.TestTrue(TEXT("施放、获得、动作与三人命中均有记录"), History.Num() == 6
					&& History.Recent(5).Kind == EWSFSkillMoment::Cast && History.Recent(4).Kind == EWSFSkillMoment::Granted
					&& History.Recent(1).Name == TEXT("Attack") && Last(EWSFSkillMoment::Hit, 3));
				Test.AddInfo(FString::Printf(TEXT("状态复验 | 动作 %d +9 步 命中 3 实伤 %.2f 护甲 %.2f"), bPlaying, Damage, Units.Armor[Target]));
				break;
			}
			case 9:
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFSkillCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("SkillHistory.png"), true, false);
				}
				break;
			}
			case 12:
			{
				const auto& Hero = Sim.GetHeroes()[0];
				auto Layers = [&]() { return Hero.SkillStatuses.GetTagCount(WSFTags::Status::Empowered); };
				if (!Test.TestTrue(TEXT("第 61 步叠加，90 和 151 步分别移除一层"),
					Advance(52) && Sim.TryCastHeroSkill(Hero.HeroId, 0, FVector2f::ZeroVector) && Layers() == 2
					&& Advance(28) && Layers() == 2 && Advance(1) && Layers() == 1 && Last(EWSFSkillMoment::Expired, 1)
					&& Advance(60) && Layers() == 1 && Advance(1) && Layers() == 0 && Hero.SkillModifiers.IsEmpty()
					&& Last(EWSFSkillMoment::Expired, 0))) { return true; }
				Test.AddInfo(TEXT("状态复验 | +61 步双层 +90 步单层 +151 步清空"));
				break;
			}
			case 15:
			{
				if (!Test.TestTrue(TEXT("重开清空记录"), Mode->Compare(A::Retry) && !History.Num())) { return true; }
				Battle.SetBattlePaused(true);
				const auto Id = Mode->SelectedHero();
				const FVector2f Hill(-900, -600), Lake(0, 700);
				const auto& Field = Sim.GetBattleField();
				const auto Cell = Field.WorldToCell(Lake);
				const float Ground = Field.SampleGroundHeight(Hill);
				if (!Test.TestTrue(TEXT("筑台第六步升高"), Battle.BeginCombatPhase() && Sim.TryCastHeroSkill(Id, 2, Hill)
					&& Advance(5) && Field.SampleGroundHeight(Hill) == Ground && Advance(1)
					&& Field.SampleGroundHeight(Hill) > Ground)) { return true; }
				Test.AddInfo(FString::Printf(TEXT("环境复验 | 初始寒冷度 %.2f 水深 %.2f cm"), Sim.GetEnvironment().AmbientColdness,
					Sim.GetEnvironmentSimulator().GetWaterDepth(Field, Cell.X, Cell.Y)));
				if (!Test.TestTrue(TEXT("第六步凝冰"), !Sim.GetCellElement(Cell).bFrozenSurface
					&& Sim.TryCastHeroSkill(Id, 3, Lake) && Advance(6) && Sim.GetCellElement(Cell).bFrozenSurface)) { return true; }
				if (!Test.TestTrue(TEXT("保持冰面到破冰键"), Sim.TryCastHeroSkill(Id, 4, Lake)
					&& Advance(5) && Sim.GetCellElement(Cell).bFrozenSurface)) { return true; }
				if (!Test.TestTrue(TEXT("第六步破冰"), Advance(1) && !Sim.GetCellElement(Cell).bFrozenSurface)) { return true; }
				Test.AddInfo(FString::Printf(TEXT("环境复验 | 筑台升高 %.2f cm 水面 0 → 1 → 0"), Field.SampleGroundHeight(Hill) - Ground));
				Test.TestTrue(TEXT("关闭记录不影响施放，重启记录从空开始"), Mode->Compare(A::Record)
					&& !History.IsRecording() && Sim.TryCastHeroSkill(Id, 0, Lake)
					&& Mode->Compare(A::Record) && History.IsRecording() && History.Num() == 0);
				return true;
			}
			}
			return false;
		}

	private:
		int32 Frame = 0;
		FAutomationTestBase& Test;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEffectsTest, "WarSim.Interactive.SkillsEffects",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FEffectsTest::RunTest(const FString&)
	{
		const auto* Map = WSFMarchTests::FindMap(TEXT("WSF.SkillComparison"), AWSFBattleSandboxMode::StaticClass());
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayEffects>(*this));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillPlayTest, "WarSim.Interactive.Skills",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FSkillPlayTest::RunTest(const FString&)
	{
		const auto* Map = WSFMarchTests::FindMap(TEXT("WSF.SkillComparison"), AWSFBattleSandboxMode::StaticClass());
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlaySkills>(*this));
		return true;
	}
}

#endif
