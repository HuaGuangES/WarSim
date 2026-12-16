// Copyright WarSim Team. All Rights Reserved.

#include "Demo/WSFExampleBattleGameMode.h"

#include "Animation/AnimMontage.h"
#include "Camera/CameraActor.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/Canvas.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Tags/WSFEnvironmentTags.h"
#include "TimerManager.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleWorldSubsystem.h"

namespace WSFExampleBattle
{
	/** 所有加载都限定在插件挂载点，路径按内容浏览器中的相对包名书写。 */
	template<typename T>
	static T* Load(const FString& Path)
	{
		const FString Name = TEXT("/WarSimFramework/") + Path + TEXT(".") + FPaths::GetCleanFilename(Path);
		return LoadObject<T>(nullptr, *Name);
	}
}

AWSFExampleBattleGameMode::AWSFExampleBattleGameMode()
{
	DefaultPawnClass = nullptr;
	HUDClass = AWSFExampleBattleHUD::StaticClass();
}

AWSFBattleCrowdRendererActor* AWSFExampleBattleGameMode::StartExample(UWorld& World)
{
	using namespace WSFExampleBattle;
	auto* Battle = World.GetSubsystem<UWSFBattleWorldSubsystem>();
	auto* Troops = Load<UDataTable>(TEXT("Examples/Data/DT_Troops"));
	auto* Heroes = Load<UDataTable>(TEXT("Examples/Data/DT_Heroes"));
	auto* Rules = Load<UWSFBattleRuleConfig>(TEXT("Battle/DA_BattleRules"));
	auto* Matrix = Load<UWSFElementReactionMatrix>(TEXT("Environment/DA_Reactions"));
	auto* Plain = Load<UWSFTerrainProfile>(TEXT("Environment/Terrain/DA_Plain"));
	auto* Montage = Load<UAnimMontage>(TEXT("Units/Animations/AM_Hero"));
	if (!Battle || Battle->IsBattleActive() || !Troops || !Heroes || !Rules || !Matrix || !Plain || !Montage)
	{
		return nullptr;
	}

	const FName Commander(TEXT("Commander"));
	const auto* Template = Heroes->FindRow<FWSFHeroTableRow>(Commander, TEXT("WSFExampleBattle"));
	const auto* Visual = Template ? Template->VisualAsset.LoadSynchronous() : nullptr;
	if (!Visual)
	{
		return nullptr;
	}
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	Context.RuleConfigOverride = Rules;
	Context.TerrainPalette.Add(Plain);
	TMap<FName, FWSFTroopTableRow> Rows;

	// 推演只覆盖中央平地，地图两端的旗帜和后方城门均为装饰。对称编制共享同一套配置。
	struct FDeployment
	{
		FName Row;
		int32 Count;
		float X;
		float Y;
	};
	const FDeployment Lines[] = {
		{ TEXT("Infantry"), 20, 940, -275 }, { TEXT("Guard"), 20, 940, 275 },
		{ TEXT("Archer"), 12, 1440, 0 }, { TEXT("Cavalry"), 6, 1050, 730 }
	};
	for (const auto& Line : Lines)
	{
		const auto* Row = Troops->FindRow<FWSFTroopTableRow>(Line.Row, TEXT("WSFExampleBattle"));
		if (!Row || !Row->VisualAsset.LoadSynchronous())
		{
			return nullptr;
		}
		Rows.Add(Line.Row, *Row);
	}
	int32 NextSquad = 1;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		auto& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.HeroId = FWSFHeroId(Side + 1);
		Hero.HeroRowName = Commander;
		Hero.FactionId = Side == 0 ? Context.LeftSideFactionId : Context.RightSideFactionId;
		for (const auto& Line : Lines)
		{
			Context.ParticipatingSquads.Add({ FWSFSquadId(NextSquad++), Hero.FactionId, Line.Row,
				Line.Count, FVector2f(Side == 0 ? -Line.X : Line.X, Line.Y), Side == 0 ? 0.0f : 180.0f });
		}
	}

	FWSFBattleField25D Field;
	Field.Initialize(36, 20, 100.0f, FVector2f(-1800, -1000));
	if (!Battle->StartNewBattleSession(Context, Field, Rows, {{Commander, *Template}}, Matrix))
	{
		return nullptr;
	}
	auto* Crowd = World.SpawnActor<AWSFBattleCrowdRendererActor>();
	if (!Crowd)
	{
		return nullptr;
	}
	for (const auto& Line : Lines)
	{
		if (!Crowd->BindTroopVisual(Line.Row, *Rows.FindChecked(Line.Row).VisualAsset.LoadSynchronous()))
		{
			Crowd->Destroy();
			return nullptr;
		}
	}
	auto* Stage = World.SpawnActor<AWSFExampleBattleStage>();
	if (!Stage || !Stage->Initialize())
	{
		if (Stage)
		{
			Stage->Destroy();
		}
		Crowd->Destroy();
		return nullptr;
	}
	for (int32 I = 0; I < Context.ParticipatingHeroes.Num(); ++I)
	{
		const auto& Hero = Context.ParticipatingHeroes[I];
		auto* Character = Crowd->BindHeroVisual(Hero.HeroId, *Visual, Montage);
		if (!Character)
		{
			Stage->Destroy();
			Crowd->Destroy();
			return nullptr;
		}
		// 范例骨骼沿本地 +X 朝前，无需角色默认的轴向补偿。
		Character->GetMesh()->SetRelativeRotation(FRotator::ZeroRotator);
		Stage->RegisterLeader(Character, Battle->GetSimulation().GetUnits().HeroRuntimeIndex.IndexOfByKey(I));
	}
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("WSF.Preview")))
		{
			It->SetActorHiddenInGame(true);
		}
	}
	return Crowd;
}

void AWSFExampleBattleGameMode::StartPlay()
{
	Super::StartPlay();
	auto* Player = GetWorld()->GetFirstPlayerController();
	if (!Player || !StartExample(*GetWorld()))
	{
		UE_LOG(LogTemp, Error, TEXT("无法启动范例战局，请检查插件内容和本地玩家。"));
		return;
	}
	for (TActorIterator<ACameraActor> Camera(GetWorld()); Camera; ++Camera)
	{
		if (Camera->GetAutoActivatePlayerIndex() == 0)
		{
			Player->SetViewTarget(*Camera);
			break;
		}
	}
	EnableInput(Player);
	InputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &ThisClass::StartOrPause);
	InputComponent->BindKey(EKeys::One, IE_Pressed, this, &ThisClass::Charge);
	InputComponent->BindKey(EKeys::Two, IE_Pressed, this, &ThisClass::Brace);
	InputComponent->BindKey(EKeys::Q, IE_Pressed, this, &ThisClass::Sweep);
	InputComponent->BindKey(EKeys::E, IE_Pressed, this, &ThisClass::Ignite);
	InputComponent->BindKey(EKeys::Z, IE_Pressed, this, &ThisClass::Wind);
	InputComponent->BindKey(EKeys::X, IE_Pressed, this, &ThisClass::Rain);
	if (FParse::Param(FCommandLine::Get(), TEXT("WSFAutoBattle")))
	{
		StartOrPause();
		GetWorldTimerManager().SetTimer(AutoCastHandle, this, &ThisClass::AutoCast, 0.25f, true, 2.2f);
	}
}

void AWSFExampleBattleGameMode::StartOrPause()
{
	auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (Battle->GetSimulation().GetPhase() == EWSFBattlePhase::PreBattleDeployment)
	{
		if (Battle->BeginCombatPhase())
		{
			Charge();
			Battle->GetSimulation().IssueMacroCommand(FWSFFactionId(2), EWSFMacroCommandType::AllOutCharge);
		}
	}
	else if (Battle->GetSimulation().GetPhase() != EWSFBattlePhase::Settlement)
	{
		Battle->ToggleBattlePaused();
	}
}

void AWSFExampleBattleGameMode::Charge()
{
	GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>()->GetSimulation().IssueMacroCommand(
		FWSFFactionId(1), EWSFMacroCommandType::AllOutCharge);
}

void AWSFExampleBattleGameMode::Brace()
{
	GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>()->GetSimulation().IssueMacroCommand(
		FWSFFactionId(1), EWSFMacroCommandType::HoldAndBrace);
}

bool AWSFExampleBattleGameMode::CastExampleSkill(UWorld& World, int32 Slot)
{
	auto* Battle = World.GetSubsystem<UWSFBattleWorldSubsystem>();
	const FWSFHeroId Commander(1);
	if (!Battle || !Battle->IsBattleActive() || Battle->IsBattlePaused() || Slot < 0 || Slot >= 4
		|| !Battle->GetSimulation().CanCastHeroSkill(Commander, Slot))
	{
		return false;
	}
	auto& Simulation = Battle->GetSimulation();
	if (Simulation.GetPhase() == EWSFBattlePhase::PreBattleDeployment)
	{
		return Simulation.TryCastHeroSkill(Commander, Slot, FVector2f::ZeroVector);
	}

	// 固定编制中左方主将排在首位。按单位下标打破等距离平局，倒地目标不参与选择。
	const auto& Units = Simulation.GetUnits();
	const int32 Leader = Units.HeroRuntimeIndex.IndexOfByKey(0);
	if (Leader == INDEX_NONE || !Units.bAlive[Leader])
	{
		return false;
	}
	int32 Target = INDEX_NONE;
	float Best = TNumericLimits<float>::Max();
	for (int32 I = 0; I < Units.Pos2D.Num(); ++I)
	{
		if (Units.bAlive[I] && Units.FactionId[I] == Simulation.GetRightFactionId())
		{
			const float Distance = (Units.Pos2D[I] - Units.Pos2D[Leader]).SizeSquared();
			if (Distance < Best)
			{
				Best = Distance;
				Target = I;
			}
		}
	}
	return Target != INDEX_NONE && Simulation.TryCastHeroSkill(Commander, Slot, Units.Pos2D[Target]);
}

void AWSFExampleBattleGameMode::Sweep()
{
	RequestSkill(0);
}

void AWSFExampleBattleGameMode::Ignite()
{
	RequestSkill(1);
}

void AWSFExampleBattleGameMode::Wind()
{
	RequestSkill(2);
}

void AWSFExampleBattleGameMode::Rain()
{
	RequestSkill(3);
}

void AWSFExampleBattleGameMode::RequestSkill(int32 Slot)
{
	static const TCHAR* Names[] = { TEXT("震慑"), TEXT("引燃"), TEXT("起风"), TEXT("暴雨") };
	Notice = FString(Names[Slot]) + (CastExampleSkill(*GetWorld(), Slot)
		? TEXT("  已施放") : TEXT("  当前不可用，请检查阶段、距离和冷却"));
	NoticeUntil = GetWorld()->GetTimeSeconds() + 1.5f;
}

void AWSFExampleBattleGameMode::AutoCast()
{
	// 无人值守审片沿用玩家的目标选择、距离和冷却检查。只尝试首轮接敌，避免长期轮询。
	const auto& Sim = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>()->GetSimulation();
	if (Sim.GetPhase() != EWSFBattlePhase::CombatActive || Sim.GetElapsedCombatSeconds() > 12.0f)
	{
		GetWorldTimerManager().ClearTimer(AutoCastHandle);
		return;
	}
	if ((AutoSlot == 1 || Sim.GetElapsedCombatSeconds() > 5.0f) && CastExampleSkill(*GetWorld(), AutoSlot))
	{
		if (--AutoSlot < 0)
		{
			GetWorldTimerManager().ClearTimer(AutoCastHandle);
		}
	}
}

void AWSFExampleBattleHUD::DrawHUD()
{
	Super::DrawHUD();
	const auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!Canvas || !Battle || !Battle->IsBattleActive())
	{
		return;
	}
	const auto& Sim = Battle->GetSimulation();
	const bool bDeploy = Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment;
	const auto& Environment = Sim.GetEnvironment();
	const TCHAR* Weather = Environment.WeatherTag == WSFTags::Weather::HeavyRain ? TEXT("暴雨") : TEXT("晴");
	const FString Status = FString::Printf(TEXT("青方  %02d     /     %02d  赤方     |     %s    风力 %.1f"),
		Sim.GetTotalAliveSoldiers(Sim.GetLeftFactionId()), Sim.GetTotalAliveSoldiers(Sim.GetRightFactionId()),
		Weather, Environment.GetWindVector().Size());
	const TCHAR* Hint = bDeploy ? TEXT("空格  开战      Z  起风      X  暴雨")
		: TEXT("空格  暂停      1  冲锋      2  固守      Q  震慑      E  引燃");
	if (Battle->IsBattlePaused())
	{
		Hint = TEXT("战局暂停      空格  继续");
	}
	if (Sim.GetPhase() == EWSFBattlePhase::Settlement)
	{
		Hint = TEXT("战斗结束");
	}
	const float Scale = FMath::Clamp(Canvas->SizeX / 1280.0f, 0.75f, 1.5f);
	auto DrawLabel = [this, Scale](const FString& Text, float Y)
	{
		float Width = 0;
		float Height = 0;
		UFont* Font = GEngine->GetMediumFont();
		GetTextSize(Text, Width, Height, Font, Scale);
		const float X = (Canvas->SizeX - Width) * 0.5f;
		DrawRect(FLinearColor(0.008f, 0.026f, 0.04f, 0.88f), X - 18, Y - 7, Width + 36, Height + 14);
		DrawText(Text, FLinearColor(1.0f, 0.91f, 0.69f), X, Y, Font, Scale);
	};
	const auto* Mode = GetWorld()->GetAuthGameMode<AWSFExampleBattleGameMode>();
	if (Mode && Mode->GetNoticeUntil() > GetWorld()->GetTimeSeconds())
	{
		DrawLabel(Mode->GetNotice(), 61);
	}
	DrawLabel(Status, 21);
	DrawLabel(Hint, Canvas->SizeY - 46);
}
