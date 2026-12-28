// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFBattleSandboxHUD.h"

#include "BattleField/WSFBattleField25D.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Components/InputComponent.h"
#include "Debug/WSFBattleVisualDebugger.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Simulation/WSFBattleRoster.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "UI/SWSFBattleTacticalOverlay.h"
#include "UI/WSFSandboxPreview.h"
#include "UI/WSFBattlePlateLayout.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Widgets/SWeakWidget.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleSandboxHUD)

AWSFBattleSandboxHUD::AWSFBattleSandboxHUD()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	DebugInput = CreateDefaultSubobject<UInputComponent>(TEXT("SandboxDebugInput"));
}

void AWSFBattleSandboxHUD::BeginPlay()
{
	Super::BeginPlay();

	SetBoundController(Cast<AWSFBattlePlayerController>(GetOwningPlayerController()));

	if (auto* Viewport = GetWorld()->GetGameViewport(); Viewport && !TacticalOverlayWidget.IsValid())
	{
		TacticalOverlayWidget = SNew(SWSFBattleTacticalOverlay)
			.OwningHUD(this);
		ViewportWeakContainer = SNew(SWeakWidget)
			// Canvas 和 Slate 共同遵循 HUD 显隐，错误页折叠整棵树以取消点击命中。
			.Visibility_Lambda([Weak = TWeakObjectPtr<AWSFBattleSandboxHUD>(this)]()
			{
				return Weak.IsValid() && Weak->bShowHUD ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
			})
			.PossiblyNullContent(TacticalOverlayWidget);
		OverlayViewport = Viewport;
		Viewport->AddViewportWidgetContent(ViewportWeakContainer.ToSharedRef(), 10);
	}
}

void AWSFBattleSandboxHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	SetBoundController(nullptr);

	if (ViewportWeakContainer.IsValid())
	{
		if (auto* Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(ViewportWeakContainer.ToSharedRef());
		}
		ViewportWeakContainer.Reset();
		OverlayViewport.Reset();
	}
	TacticalOverlayWidget.Reset();

	Super::EndPlay(EndPlayReason);
}

void AWSFBattleSandboxHUD::SetOwner(AActor* NewOwner)
{
	Super::SetOwner(NewOwner);
	// AHUD 在初始化时缓存控制器。运行中转交 HUD 时立即同步，不能等下一次绘制才释放旧玩家的热键。
	PlayerOwner = Cast<APlayerController>(GetOwner());
	if (HasActorBegunPlay())
	{
		SetBoundController(Cast<AWSFBattlePlayerController>(GetOwningPlayerController()));
	}
}

void AWSFBattleSandboxHUD::SetBoundController(AWSFBattlePlayerController* BattlePC)
{
	AWSFBattlePlayerController* Previous = BoundBattlePC.Get();
	if (Previous == BattlePC && !BoundBattlePC.IsStale())
	{
		return;
	}

	if (Previous)
	{
		Previous->PopInputComponent(DebugInput);
		Previous->OnRequestRestartScenario.Remove(BoundRestartDelegateHandle);
	}
	// 旧玩家可能已随世界销毁。即使弱引用已失效，也要丢弃旧委托，避免下一位玩家重复响应。
	for (FInputKeyBinding& Binding : DebugInput->KeyBindings)
	{
		Binding.KeyDelegate.Unbind();
	}
	DebugInput->KeyBindings.Reset();
	BoundRestartDelegateHandle.Reset();
	BoundBattlePC.Reset();
	if (!IsValid(BattlePC))
	{
		return;
	}

	BoundBattlePC = BattlePC;
	// UE 的普通按键绑定也匹配带修饰键的输入。IE_Pressed 只限制图层切换时机，
	// bConsumeInput 则让低优先级组件收不到这个键的按下、松开和组合键事件。
	auto BindLayer = [this, BattlePC](FKey Key, EWSFBattleDebugLayerFlags Layer)
	{
		auto& Binding = DebugInput->KeyBindings.Emplace_GetRef(FInputChord(Key), IE_Pressed);
		Binding.bExecuteWhenPaused = true;
		Binding.bConsumeInput = true;
		Binding.KeyDelegate.GetDelegateForManualSet().BindUObject(BattlePC, &AWSFBattlePlayerController::ToggleDebugLayer, Layer);
	};
	BindLayer(EKeys::F1, EWSFBattleDebugLayerFlags::F1_CollisionAndMass);
	BindLayer(EKeys::F2, EWSFBattleDebugLayerFlags::F2_FormationAndSlots);
	BindLayer(EKeys::F3, EWSFBattleDebugLayerFlags::F3_FlowFieldAndCliffs);
	BindLayer(EKeys::F4, EWSFBattleDebugLayerFlags::F4_BallisticsAndSight);
	BindLayer(EKeys::F5, EWSFBattleDebugLayerFlags::F5_NightIllumination);
	BattlePC->PushInputComponent(DebugInput);
	BoundRestartDelegateHandle = BattlePC->OnRequestRestartScenario.AddWeakLambda(this, [this]()
	{
		OnRequestRestartScenario.Broadcast();
	});
}

bool AWSFBattleSandboxHUD::IsSandboxDrawerOpen() const
{
	return TacticalOverlayWidget.IsValid() && TacticalOverlayWidget->IsSandboxDrawerExpanded();
}

bool AWSFBattleSandboxHUD::ProjectWorldToHud(const FVector& WorldLocation, FVector2D& OutScreenPos) const
{
	if (!Canvas)
	{
		return false;
	}

	const FVector Projected = Canvas->Project(WorldLocation);
	if (Projected.Z <= 0.0f)
	{
		return false;
	}

	OutScreenPos = FVector2D(Projected.X, Projected.Y);
	return true;
}

void AWSFBattleSandboxHUD::DrawCanvasSlateText(
	const FText& TextToDraw,
	const FVector2D& ScreenPos,
	int32 FontSize,
	const FLinearColor& TextColor,
	bool bBold,
	bool bCenterHorizontally,
	float MaxWidth)
{
	if (!Canvas || TextToDraw.IsEmpty())
	{
		return;
	}

	// HUD 在游戏画布中绘制，不能依赖编辑器的 Slate 字体缓存。按运行时字体的实际行高
	// 换算字号，保证空白宿主也能显示武将技力、军团名称与施放失败原因。
	auto* Font = bBold ? GEngine->GetLargeFont() : GEngine->GetMediumFont();
	const FString Label = TextToDraw.ToString();
	float Width = 0, Height = 0;
	GetTextSize(Label, Width, Height, Font);
	float Scale = FontSize * 1.4f / FMath::Max(Height, 1.f);
	if (MaxWidth > 0 && Width > 0) { Scale = FMath::Min(Scale, MaxWidth / Width); }
	DrawText(Label, TextColor, ScreenPos.X - (bCenterHorizontally ? Width * Scale * .5f : 0.f),
		ScreenPos.Y, Font, Scale);
}

void AWSFBattleSandboxHUD::DrawTerrainCircle3D(
	const FWSFBattleSimulation& Simulation,
	FVector2f Center2D,
	float Radius,
	const FLinearColor& LineColor,
	float Thickness,
	int32 NumSegments)
{
	if (!Canvas || Radius <= 0.0f || NumSegments < 6)
	{
		return;
	}

	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	FVector2D PrevScreen = FVector2D::ZeroVector;
	bool bPrevValid = false;

	for (int32 SegIdx = 0; SegIdx <= NumSegments; ++SegIdx)
	{
		const float AngleRad = (static_cast<float>(SegIdx) / static_cast<float>(NumSegments)) * UE_TWO_PI;
		const FVector2f Pt2D(
			Center2D.X + FMath::Cos(AngleRad) * Radius,
			Center2D.Y + FMath::Sin(AngleRad) * Radius);
		const float SurfaceZ = (Field.IsValidGrid() ? Simulation.SampleSurfaceHeight(Pt2D) : 0.0f) + 18.0f;

		FVector2D CurrScreen = FVector2D::ZeroVector;
		const bool bCurrValid = ProjectWorldToHud(FVector(Pt2D.X, Pt2D.Y, SurfaceZ), CurrScreen);

		if (bPrevValid && bCurrValid)
		{
			DrawLine(PrevScreen.X, PrevScreen.Y, CurrScreen.X, CurrScreen.Y, LineColor, Thickness);
		}

		PrevScreen = CurrScreen;
		bPrevValid = bCurrValid;
	}
}

void AWSFBattleSandboxHUD::DrawHUD()
{
	Super::DrawHUD();

	if (!Canvas)
	{
		return;
	}

	HudAnimTimeSeconds += static_cast<float>(FApp::GetDeltaTime());

	AWSFBattlePlayerController* BattlePC = Cast<AWSFBattlePlayerController>(GetOwningPlayerController());
	SetBoundController(BattlePC);

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const float InterpAlpha = FMath::Clamp(BattleSubsystem->GetRenderInterpolationAlpha(), 0.0f, 1.0f);

	DrawEnvironmentDimmingVignette(Sim, BattlePC);
	FWSFBattleVisualDebugger::DrawActiveLayers(Canvas, BattlePC, Sim, InterpAlpha);
	DrawPreBattleAndSelectionRings(Sim, BattlePC);
	DrawSkillAimingGroundReticle(Sim, BattlePC);
	DrawBattlePlates(Sim, BattlePC, InterpAlpha);
	DrawTopRightWindCompass(Sim);
	DrawCenterDramaticBanner(Sim);
}

void AWSFBattleSandboxHUD::DrawEnvironmentDimmingVignette(
	const FWSFBattleSimulation& Simulation,
	const AWSFBattlePlayerController* BattlePC)
{
	const float FeelDim = Simulation.GetFeelFeedback().EnvironmentDimmingWeight;
	const float AimDim = (BattlePC && BattlePC->IsSkillAiming()) ? 0.24f : 0.0f;
	const float CombinedDim = FMath::Clamp(FMath::Max(FeelDim, AimDim), 0.0f, 0.85f);

	if (CombinedDim <= 0.01f)
	{
		return;
	}

	const float ScreenW = static_cast<float>(Canvas->SizeX);
	const float ScreenH = static_cast<float>(Canvas->SizeY);

	// 压暗环境并叠加上下遮幅，保留战场主体的辨识度。
	DrawRect(FLinearColor(0.015f, 0.025f, 0.050f, CombinedDim * 0.42f), 0.0f, 0.0f, ScreenW, ScreenH);

	const float EdgeBandH = ScreenH * 0.09f;
	DrawRect(FLinearColor(0.01f, 0.015f, 0.03f, CombinedDim * 0.55f), 0.0f, 0.0f, ScreenW, EdgeBandH);
	DrawRect(FLinearColor(0.01f, 0.015f, 0.03f, CombinedDim * 0.55f), 0.0f, ScreenH - EdgeBandH, ScreenW, EdgeBandH);
}

void AWSFBattleSandboxHUD::DrawPreBattleAndSelectionRings(
	const FWSFBattleSimulation& Simulation,
	const AWSFBattlePlayerController* BattlePC)
{
	if (!BattlePC)
	{
		return;
	}

	const FWSFBattleField25D& Field = Simulation.GetBattleField();

	// 只在布阵阶段绘制己方部署边界。
	if (Simulation.GetPhase() == EWSFBattlePhase::PreBattleDeployment && Field.IsValidGrid())
	{
		const float MinY = Field.Origin2D.Y + Field.CellSize;
		const float MaxY = Field.Origin2D.Y + static_cast<float>(Field.GridHeight - 1) * Field.CellSize;
		const float DeployBoundaryX = Field.Origin2D.X + static_cast<float>(Field.GridWidth) * Field.CellSize * 0.42f;

		constexpr int32 NumSteps = 20;
		for (int32 StepIdx = 0; StepIdx < NumSteps; ++StepIdx)
		{
			if ((StepIdx & 1) != 0)
			{
				continue;
			}
			const float Y0 = FMath::Lerp(MinY, MaxY, static_cast<float>(StepIdx) / static_cast<float>(NumSteps));
			const float Y1 = FMath::Lerp(MinY, MaxY, static_cast<float>(StepIdx + 1) / static_cast<float>(NumSteps));
			const float Z0 = Simulation.SampleSurfaceHeight(FVector2f(DeployBoundaryX, Y0)) + 22.0f;
			const float Z1 = Simulation.SampleSurfaceHeight(FVector2f(DeployBoundaryX, Y1)) + 22.0f;

			FVector2D S0, S1;
			if (ProjectWorldToHud(FVector(DeployBoundaryX, Y0, Z0), S0)
				&& ProjectWorldToHud(FVector(DeployBoundaryX, Y1, Z1), S1))
			{
				DrawLine(S0.X, S0.Y, S1.X, S1.Y, FLinearColor(0.25f, 0.68f, 1.0f, 0.65f), 2.0f);
			}
		}
	}

	const FWSFSquadId SelectedId = BattlePC->GetSelectedSquadId();
	if (!SelectedId.IsValid())
	{
		return;
	}

	for (const FWSFSquadRuntime& Squad : Simulation.GetSquads())
	{
		if (Squad.SquadId == SelectedId && Squad.AliveCount > 0)
		{
			const float RingRadius = FMath::Clamp(FMath::Sqrt(static_cast<float>(Squad.AliveCount)) * 42.0f, 180.0f, 440.0f);
			DrawTerrainCircle3D(
				Simulation,
				Squad.AnchorPos2D,
				RingRadius,
				FLinearColor(1.0f, 0.82f, 0.24f, 0.88f),
				2.2f,
				28);
			break;
		}
	}
}

bool WSFSandboxPreview::CanShowHeroPlate(const FWSFBattleSimulation& Sim, const FWSFHeroBattleRuntime& Hero)
{
	const auto& Units = Sim.GetUnits();
	const int32 Index = Hero.UnitSoAIndex;
	return Units.bAlive.IsValidIndex(Index) && Units.bAlive[Index]
		&& (Hero.FactionId == Sim.GetLeftFactionId()
			|| Sim.IsPositionVisibleToFaction(Units.Pos2D[Index], Sim.GetLeftFactionId()));
}

bool WSFSandboxPreview::BuildReticle(const UWSFSkillDataAsset& Skill, FVector2f Origin, float FacingRad,
	FVector2f Cursor, float CellSize, FReticle& Out)
{
	// 与施放时相同，零射程固定在自身，方向退回当前朝向。偏移始终在裁剪落点之后计算。
	FVector2f Target = Cursor;
	if (!Skill.bInfiniteCastRange)
	{
		const FVector2f Delta = Cursor - Origin;
		if (Skill.CastRange <= KINDA_SMALL_NUMBER)
		{
			Target = Origin;
		}
		else if (Delta.SizeSquared() > FMath::Square(Skill.CastRange))
		{
			Target = Origin + Delta / FMath::Sqrt(Delta.SizeSquared()) * Skill.CastRange;
		}
	}
	Out.Forward = Target - Origin;
	if (Out.Forward.SizeSquared() > KINDA_SMALL_NUMBER)
	{
		Out.Forward.Normalize();
	}
	else
	{
		WSFFloatMath::SinCosRad(FacingRad, Out.Forward.Y, Out.Forward.X);
	}
	const FVector2f Right(-Out.Forward.Y, Out.Forward.X);

	// 判定轨优先，同一轨道选择最早有效键，同刻保留资产顺序。无范围的纯表现技能不画虚构圆圈。
	auto FirstKey = [&Skill](const auto& Track)
	{
		const typename std::decay_t<decltype(Track)>::ElementType* First = nullptr;
		for (const auto& Key : Track)
		{
			if (Key.TimeSeconds >= 0.0f && Key.TimeSeconds <= Skill.TotalDuration
				&& (!First || Key.TimeSeconds < First->TimeSeconds))
			{
				First = &Key;
			}
		}
		return First;
	};
	if (const auto* Hit = FirstKey(Skill.HitboxTrack))
	{
		Out.Shape = Hit->Shape;
		Out.Center = (Hit->Shape == EWSFSkillShape25D::SectorCone ? Origin : Target)
			+ Out.Forward * Hit->LocalOffset2D.X + Right * Hit->LocalOffset2D.Y;
		Out.Extents = Hit->BoxExtentsOrRadiusAngle;
		if (Out.Shape == EWSFSkillShape25D::OrientedBox)
		{
			Out.Extents.X = FMath::Max(1.0f, Out.Extents.X);
			Out.Extents.Y = FMath::Max(1.0f, Out.Extents.Y);
		}
		return true;
	}
	const auto* Key = FirstKey(Skill.EnvironmentTrack);
	if (!Key)
	{
		return false;
	}
	Out.Center = Target + Out.Forward * Key->LocalOffset2D.X + Right * Key->LocalOffset2D.Y;
	const float Radius = FMath::Max(CellSize * 0.5f, Key->Radius);
	Out.Extents = FVector2f(Radius, Radius);
	switch (Key->Operation)
	{
	case EWSFEnvironmentMutationOp::ApplyElementSurface:
		Out.Shape = Key->AreaShape;
		Out.Extents.Y = Key->TargetElementOrWeatherTag.MatchesTag(WSFTags::Element::FreezeIce)
			|| FWSFElementalSurfaceSolver::ResolveElementTagToIndex(Key->TargetElementOrWeatherTag) == 0 ? 90.0f : 60.0f;
		break;
	case EWSFEnvironmentMutationOp::ShatterIce:
	case EWSFEnvironmentMutationOp::DeformTerrainHeight:
		Out.Shape = EWSFSkillShape25D::Circle;
		break;
	case EWSFEnvironmentMutationOp::SpawnDynamicObstacle:
	case EWSFEnvironmentMutationOp::BreachObstacleOrDam:
		Out.Shape = EWSFSkillShape25D::OrientedBox;
		Out.Forward = FVector2f(1.0f, 0.0f);
		break;
	default:
		Out.Shape = EWSFSkillShape25D::GlobalField;
		break;
	}
	return true;
}

void AWSFBattleSandboxHUD::DrawSkillAimingGroundReticle(
	const FWSFBattleSimulation& Simulation,
	const AWSFBattlePlayerController* BattlePC)
{
	if (!BattlePC || !BattlePC->IsSkillAiming())
	{
		return;
	}

	const UWSFSkillDataAsset* Skill = BattlePC->GetActiveAimingSkillAsset();
	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const FVector2f AimPos2D = BattlePC->GetAimWorldPos2D();

	const auto& Units = Simulation.GetUnits();
	const auto* Hero = Simulation.GetHeroes().FindByPredicate([BattlePC](const FWSFHeroBattleRuntime& Item)
	{
		return Item.HeroId == BattlePC->GetAimingHeroId();
	});
	if (!Skill || !Hero || !Units.bAlive.IsValidIndex(Hero->UnitSoAIndex) || !Units.bAlive[Hero->UnitSoAIndex])
	{
		return;
	}

	const FVector2f Origin = Units.Pos2D[Hero->UnitSoAIndex];
	if (!Skill->bInfiniteCastRange && Skill->CastRange > KINDA_SMALL_NUMBER)
	{
		DrawTerrainCircle3D(Simulation, Origin, Skill->CastRange, FLinearColor(0.28f, 0.78f, 1.0f, 0.45f), 1.5f, 44);
	}
	WSFSandboxPreview::FReticle Preview;
	if (!WSFSandboxPreview::BuildReticle(*Skill, Origin, Units.FacingRad[Hero->UnitSoAIndex], AimPos2D, Field.CellSize, Preview))
	{
		return;
	}
	const FVector2f Center = Preview.Center;
	const FVector2f AimDir2D = Preview.Forward;
	const float ShapeParamX = Preview.Extents.X;
	const float ShapeParamY = Preview.Extents.Y;
	const EWSFSkillShape25D ReticleShape = Preview.Shape;
	const float Pulse = 0.85f + 0.15f * FMath::Sin(HudAnimTimeSeconds * 7.5f);
	const FLinearColor ReticleColor(1.0f, 0.78f * Pulse, 0.16f, 0.95f);

	if (ReticleShape == EWSFSkillShape25D::SectorCone)
	{
		const float ConeRadius = ShapeParamX;
		const float HalfAngleRad = FMath::DegreesToRadians(FMath::Clamp(ShapeParamY, 1.0f, 180.0f));
		const float CenterAngle = FMath::Atan2(AimDir2D.Y, AimDir2D.X);

		const float CasterZ = (Field.IsValidGrid() ? Simulation.SampleSurfaceHeight(Center) : 0.0f) + 22.0f;
		FVector2D CasterScreen;
		const bool bCasterVis = ProjectWorldToHud(FVector(Center.X, Center.Y, CasterZ), CasterScreen);

		constexpr int32 ArcSegments = 20;
		FVector2D PrevArcScreen = FVector2D::ZeroVector;
		bool bPrevArcVis = false;

		for (int32 Seg = 0; Seg <= ArcSegments; ++Seg)
		{
			const float Alpha = static_cast<float>(Seg) / static_cast<float>(ArcSegments);
			const float Ang = CenterAngle + FMath::Lerp(-HalfAngleRad, HalfAngleRad, Alpha);
			const FVector2f ArcPt2D = Center + FVector2f(FMath::Cos(Ang), FMath::Sin(Ang)) * ConeRadius;
			const float ArcZ = (Field.IsValidGrid() ? Simulation.SampleSurfaceHeight(ArcPt2D) : 0.0f) + 22.0f;

			FVector2D CurrArcScreen;
			const bool bCurrVis = ProjectWorldToHud(FVector(ArcPt2D.X, ArcPt2D.Y, ArcZ), CurrArcScreen);

			if ((Seg == 0 || Seg == ArcSegments) && bCasterVis && bCurrVis)
			{
				DrawLine(CasterScreen.X, CasterScreen.Y, CurrArcScreen.X, CurrArcScreen.Y, ReticleColor, 2.5f);
			}
			if (bPrevArcVis && bCurrVis)
			{
				DrawLine(PrevArcScreen.X, PrevArcScreen.Y, CurrArcScreen.X, CurrArcScreen.Y, ReticleColor, 2.5f);
			}

			PrevArcScreen = CurrArcScreen;
			bPrevArcVis = bCurrVis;
		}
	}
	else if (ReticleShape == EWSFSkillShape25D::OrientedBox)
	{
		const FVector2f RightDir2D(-AimDir2D.Y, AimDir2D.X);
		const FVector2f Corners[4] = {
			Center - AimDir2D * ShapeParamX - RightDir2D * ShapeParamY,
			Center + AimDir2D * ShapeParamX - RightDir2D * ShapeParamY,
			Center + AimDir2D * ShapeParamX + RightDir2D * ShapeParamY,
			Center - AimDir2D * ShapeParamX + RightDir2D * ShapeParamY
		};

		FVector2D ScreenCorners[4];
		bool bValidCorners[4];
		for (int32 Idx = 0; Idx < 4; ++Idx)
		{
			const float Z = (Field.IsValidGrid() ? Simulation.SampleSurfaceHeight(Corners[Idx]) : 0.0f) + 22.0f;
			bValidCorners[Idx] = ProjectWorldToHud(FVector(Corners[Idx].X, Corners[Idx].Y, Z), ScreenCorners[Idx]);
		}
		for (int32 Idx = 0; Idx < 4; ++Idx)
		{
			const int32 NextIdx = (Idx + 1) % 4;
			if (bValidCorners[Idx] && bValidCorners[NextIdx])
			{
				DrawLine(ScreenCorners[Idx].X, ScreenCorners[Idx].Y, ScreenCorners[NextIdx].X, ScreenCorners[NextIdx].Y, ReticleColor, 2.5f);
			}
		}
	}
	else if (ReticleShape == EWSFSkillShape25D::Circle)
	{
		const float EffectiveRadius = ShapeParamX;
		DrawTerrainCircle3D(Simulation, Center, EffectiveRadius, ReticleColor, 2.6f, 36);
		DrawTerrainCircle3D(Simulation, Center, EffectiveRadius * 0.24f, ReticleColor, 1.6f, 16);
	}

	// 顺风蔓延只对施加火焰的轨道有意义。普通震击、冰冻等技能不能暗示落点会被风吹偏。
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();
	if (Env.WindStrength > 0.04f && (Skill->EnvironmentTrack.ContainsByPredicate([](const auto& Key)
		{
			return Key.Operation == EWSFEnvironmentMutationOp::ApplyElementSurface
				&& Key.TargetElementOrWeatherTag.MatchesTag(WSFTags::Element::Fire);
		}) || Skill->HitboxTrack.ContainsByPredicate([](const auto& Key)
		{
			return Key.ElementTagToApply.MatchesTag(WSFTags::Element::Fire);
		})))
	{
		const FVector2f WindDir = Env.WindDirection.GetSafeNormal();
		const FVector2f PerpDir(-WindDir.Y, WindDir.X);
		const float ArrowLen = 220.0f + 260.0f * Env.WindStrength;

		const FVector2f Start2D = Center;
		const FVector2f Tip2D = Center + WindDir * ArrowLen;
		const FVector2f WingL2D = Tip2D - WindDir * 85.0f + PerpDir * 58.0f;
		const FVector2f WingR2D = Tip2D - WindDir * 85.0f - PerpDir * 58.0f;

		const float StartZ = (Field.IsValidGrid() ? Simulation.SampleSurfaceHeight(Start2D) : 0.0f) + 32.0f;
		const float TipZ = (Field.IsValidGrid() ? Simulation.SampleSurfaceHeight(Tip2D) : 0.0f) + 32.0f;

		FVector2D SStart, STip, SWingL, SWingR;
		if (ProjectWorldToHud(FVector(Start2D.X, Start2D.Y, StartZ), SStart)
			&& ProjectWorldToHud(FVector(Tip2D.X, Tip2D.Y, TipZ), STip))
		{
			const FLinearColor WindArrowColor(0.32f, 0.94f, 1.0f, 0.92f);
			DrawLine(SStart.X, SStart.Y, STip.X, STip.Y, WindArrowColor, 2.8f);
			if (ProjectWorldToHud(FVector(WingL2D.X, WingL2D.Y, TipZ), SWingL))
			{
				DrawLine(STip.X, STip.Y, SWingL.X, SWingL.Y, WindArrowColor, 2.6f);
			}
			if (ProjectWorldToHud(FVector(WingR2D.X, WingR2D.Y, TipZ), SWingR))
			{
				DrawLine(STip.X, STip.Y, SWingR.X, SWingR.Y, WindArrowColor, 2.6f);
			}

			DrawCanvasSlateText(
				FText::FromString(TEXT("顺风火势方向")),
				STip + FVector2D(8.0f, -10.0f),
				9,
				WindArrowColor,
				true,
				false);
		}
	}
}

void AWSFBattleSandboxHUD::DrawBattlePlates(const FWSFBattleSimulation& Simulation,
	const AWSFBattlePlayerController* BattlePC, float InterpAlpha)
{
	using namespace WSFBattlePlates;
	if (Simulation.GetPhase() == EWSFBattlePhase::Settlement) { return; }
	const auto& Field = Simulation.GetBattleField();
	const auto& Units = Simulation.GetUnits();
	const auto LeftFaction = Simulation.GetLeftFactionId();
	const auto SelectedSquadId = BattlePC ? BattlePC->GetSelectedSquadId() : FWSFSquadId::Invalid();
	const bool bLimited = Simulation.GetEnvironment().IsNightBattle() || Simulation.IsDayVisionLimited();

	FColumn Left, Right;
	auto Collect = [&](FVector2f Position, int32 Index, bool bLeft, bool bHero, bool bSelected)
	{
		const float Ground = Field.IsValidGrid() ? Field.SampleGroundHeight(Position) : 0.0f;
		FVector2D Anchor;
		if (ProjectWorldToHud(FVector(Position.X, Position.Y, Ground + (bHero ? 430.f : 445.f)), Anchor)
			&& Anchor.X >= 0 && Anchor.X < Canvas->SizeX && Anchor.Y >= 0 && Anchor.Y < Canvas->SizeY)
		{
			(bLeft ? Left : Right).Add(FPlate{Anchor, Index, bHero, bSelected});
		}
	};
	const auto& Squads = Simulation.GetSquads();
	for (int32 I = 0; I < Squads.Num(); ++I)
	{
		const auto& Squad = Squads[I];
		const bool bLeft = Squad.FactionId == LeftFaction;
		if (Squad.AliveCount > 0 && (!bLimited || bLeft || Squad.bVisibleToEnemy))
		{
			Collect(Squad.AnchorPos2D, I, bLeft, false, Squad.SquadId == SelectedSquadId);
		}
	}
	const auto& Heroes = Simulation.GetHeroes();
	for (int32 I = 0; I < Heroes.Num(); ++I)
	{
		const auto& Hero = Heroes[I];
		if (WSFSandboxPreview::CanShowHeroPlate(Simulation, Hero))
		{
			Collect(Units.GetInterpolatedPos2D(Hero.UnitSoAIndex, InterpAlpha), I, Hero.FactionId == LeftFaction, true, false);
		}
	}

	if (Arrange(Left, Right, Canvas->SizeX, Canvas->SizeY, IsSandboxDrawerOpen()))
	{
		// 引线在名牌底层统一绘制，不穿过文字。被选中的军团单独高亮。
		for (auto* Column : { &Left, &Right })
		{
			const bool bLeft = Column == &Left;
			const FLinearColor Accent = bLeft ? FLinearColor(.2f, .68f, 1.f, .8f) : FLinearColor(1.f, .4f, .2f, .8f);
			for (const auto& Plate : *Column)
			{
				const auto Tint = Plate.bSelected ? FLinearColor(1.f, .85f, .3f) : Accent;
				DrawLine(Plate.Corner.X + (bLeft ? Plate.Width() : 0), Plate.Corner.Y + Plate.Height() * .5,
					Plate.Anchor.X, Plate.Anchor.Y, Tint, Plate.bSelected || Plate.bHero ? 2.f : 1.f);
				DrawRect(Tint, Plate.Anchor.X - 2, Plate.Anchor.Y - 2, 4, 4);
			}
		}
	}

	auto DrawSquad = [&](const FPlate& Plate, bool bIsLeft)
	{
		const auto& Squad = Squads[Plate.Index];
		// 按军团成员汇总当前生命值与上限。
		float CurrentHpSum = 0.0f;
		float MaxHpSum = 0.0f;
		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (UnitIdx >= 0 && UnitIdx < Units.NumUnits)
			{
				MaxHpSum += Units.MaxHealth[UnitIdx];
				if (Units.bAlive[UnitIdx] != 0)
				{
					CurrentHpSum += FMath::Max(0.0f, Units.Health[UnitIdx]);
				}
			}
		}
		const float HpRatio = (MaxHpSum > 1.0f)
			? FMath::Clamp(CurrentHpSum / MaxHpSum, 0.0f, 1.0f)
			: FMath::Clamp(static_cast<float>(Squad.AliveCount) / static_cast<float>(FMath::Max(1, Squad.InitialCount)), 0.0f, 1.0f);
		const float MoraleRatio = FMath::Clamp(Squad.CurrentMorale / FMath::Max(1.0f, Squad.MaxMorale), 0.0f, 1.0f);

		const float PlateW = Plate.Width(), PlateH = Plate.Height();
		const float LeftX = Plate.Corner.X, TopY = Plate.Corner.Y;

		const bool bIsSelected = (Squad.SquadId == SelectedSquadId);
		const FLinearColor FactionAccent = bIsLeft
			? FLinearColor(0.18f, 0.58f, 1.0f, 0.95f)
			: FLinearColor(0.95f, 0.24f, 0.16f, 0.95f);
		const FLinearColor BorderColor = bIsSelected
			? FLinearColor(1.0f, 0.84f, 0.25f, 1.0f)
			: FactionAccent;

		DrawRect(BorderColor, LeftX - 1.0f, TopY - 1.0f, PlateW + 2.0f, PlateH + 2.0f);
		DrawRect(FLinearColor(0.025f, 0.030f, 0.045f, 0.86f), LeftX, TopY, PlateW, PlateH);
		DrawRect(FactionAccent, LeftX, TopY, 4.0f, PlateH);

		const FString BaseName = Squad.DisplayName.IsEmpty() ? Squad.TroopRowName.ToString() : Squad.DisplayName.ToString();
		FString StatusSuffix;
		if (Squad.bIsRouting)
		{
			StatusSuffix = TEXT(" [溃逃]");
		}
		else if (Squad.bIsBracing)
		{
			StatusSuffix = TEXT(" [驻定]");
		}

		const FText TitleLine = FText::FromString(FString::Printf(TEXT("#%d %s %d%s"),
			Squad.SquadId.GetIndex(), *BaseName, Squad.AliveCount, *StatusSuffix));
		const FLinearColor TitleColor = Squad.bIsRouting
			? FLinearColor(1.0f, 0.42f, 0.38f, 1.0f)
			: (Squad.bIsBracing ? FLinearColor(0.55f, 0.95f, 1.0f, 1.0f) : FLinearColor(0.96f, 0.94f, 0.88f, 1.0f));
		DrawCanvasSlateText(TitleLine, FVector2D(LeftX + 7.0f, TopY + 2.0f), 9, TitleColor, true, false, PlateW - 11);

		// 生命条。
		const float BarW = PlateW - 12.0f;
		DrawRect(FLinearColor(0.12f, 0.12f, 0.14f, 0.9f), LeftX + 7.0f, TopY + 19.0f, BarW, 5.0f);
		DrawRect(
			bIsLeft ? FLinearColor(0.22f, 0.82f, 0.45f, 0.95f) : FLinearColor(0.94f, 0.30f, 0.22f, 0.95f),
			LeftX + 7.0f, TopY + 19.0f, BarW * HpRatio, 5.0f);

		// 士气条。
		DrawRect(FLinearColor(0.10f, 0.10f, 0.12f, 0.9f), LeftX + 7.0f, TopY + 26.0f, BarW, 4.0f);
		DrawRect(
			Squad.bIsRouting ? FLinearColor(0.55f, 0.55f, 0.58f, 0.9f) : FLinearColor(0.96f, 0.78f, 0.24f, 0.95f),
			LeftX + 7.0f, TopY + 26.0f, BarW * MoraleRatio, 4.0f);
	};
	auto DrawHero = [&](const FPlate& Plate, bool bIsLeft)
	{
		const auto& Hero = Heroes[Plate.Index];
		const float HpRatio = FMath::Clamp(
			Units.Health[Hero.UnitSoAIndex] / FMath::Max(1.0f, Units.MaxHealth[Hero.UnitSoAIndex]),
			0.0f, 1.0f);
		const float ManaRatio = FMath::Clamp(Hero.CurrentMana / FMath::Max(1.0f, Hero.MaxMana), 0.0f, 1.0f);
		const float RageRatio = FMath::Clamp(Hero.CurrentRage / FMath::Max(1.0f, Hero.MaxRage), 0.0f, 1.0f);
		const bool bIsSurrounded = (Hero.SurroundingEnemyCount >= Hero.SurroundPenaltyThreshold)
			|| (Hero.CurrentSurroundSpeedRatio < 0.82f);

		const float PlateW = Plate.Width(), PlateH = Plate.Height();
		const float LeftX = Plate.Corner.X, TopY = Plate.Corner.Y;

		const FLinearColor GoldTrim = bIsLeft
			? FLinearColor(0.95f, 0.78f, 0.25f, 0.98f)
			: FLinearColor(1.00f, 0.34f, 0.18f, 0.98f);

		DrawRect(GoldTrim, LeftX - 1.5f, TopY - 1.5f, PlateW + 3.0f, PlateH + 3.0f);
		DrawRect(FLinearColor(0.020f, 0.024f, 0.038f, 0.92f), LeftX, TopY, PlateW, PlateH);

		const FString HeroName = Hero.DisplayName.IsEmpty() ? Hero.HeroRowName.ToString() : Hero.DisplayName.ToString();
		const FString HeaderStr = FString::Printf(TEXT("★ %s%s  技力 %d"), *HeroName,
			bIsSurrounded ? TEXT(" [被围]") : TEXT(""), FMath::FloorToInt(Hero.CurrentMana));

		const FLinearColor HeaderColor = bIsSurrounded
			? FLinearColor(1.0f, 0.28f + 0.35f * FMath::Abs(FMath::Sin(HudAnimTimeSeconds * 8.0f)), 0.18f, 1.0f)
			: FLinearColor(1.0f, 0.90f, 0.52f, 1.0f);
		DrawCanvasSlateText(FText::FromString(HeaderStr), FVector2D(LeftX + 6.0f, TopY + 3.0f), 10, HeaderColor, true, false, PlateW - 11);

		const float BarX = LeftX + 30.0f;
		const float BarW = PlateW - 36.0f;

		// 武将生命条。
		DrawCanvasSlateText(FText::FromString(TEXT("体力")), FVector2D(LeftX + 5.0f, TopY + 19.0f), 7, FLinearColor(0.82f, 0.86f, 0.84f, 1.0f), false, false);
		DrawRect(FLinearColor(0.12f, 0.12f, 0.14f, 0.95f), BarX, TopY + 21.0f, BarW, 6.0f);
		DrawRect(
			bIsLeft ? FLinearColor(0.20f, 0.88f, 0.42f, 1.0f) : FLinearColor(0.96f, 0.26f, 0.18f, 1.0f),
			BarX, TopY + 21.0f, BarW * HpRatio, 6.0f);

		// 技力条。
		DrawCanvasSlateText(FText::FromString(TEXT("技力")), FVector2D(LeftX + 5.0f, TopY + 29.0f), 7, FLinearColor(0.45f, 0.78f, 1.0f, 1.0f), false, false);
		DrawRect(FLinearColor(0.10f, 0.12f, 0.18f, 0.95f), BarX, TopY + 31.0f, BarW, 5.5f);
		DrawRect(FLinearColor(0.18f, 0.62f, 1.0f, 1.0f), BarX, TopY + 31.0f, BarW * ManaRatio, 5.5f);

		// 战意条。
		DrawCanvasSlateText(FText::FromString(TEXT("战意")), FVector2D(LeftX + 5.0f, TopY + 39.0f), 7, FLinearColor(1.0f, 0.74f, 0.24f, 1.0f), false, false);
		DrawRect(FLinearColor(0.16f, 0.12f, 0.08f, 0.95f), BarX, TopY + 41.0f, BarW, 5.5f);
		DrawRect(FLinearColor(1.0f, 0.62f, 0.12f, 1.0f), BarX, TopY + 41.0f, BarW * RageRatio, 5.5f);
	};
	for (auto* Column : { &Left, &Right })
	{
		for (const auto& Plate : *Column)
		{
			if (Plate.bHero) { DrawHero(Plate, Column == &Left); }
			else { DrawSquad(Plate, Column == &Left); }
		}
	}
}

void AWSFBattleSandboxHUD::DrawTopRightWindCompass(const FWSFBattleSimulation& Simulation)
{
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();

	// 展开调试抽屉时将风向盘左移，避免与按钮重叠。
	const float RightOffset = IsSandboxDrawerOpen() ? 364.0f : 72.0f;
	const FVector2D Center(static_cast<float>(Canvas->SizeX) - RightOffset, 98.0f);
	constexpr float Radius = 34.0f;

	// 风向盘底板。
	DrawRect(FLinearColor(0.025f, 0.032f, 0.048f, 0.85f), Center.X - 48.0f, Center.Y - 44.0f, 96.0f, 98.0f);
	DrawRect(FLinearColor(0.72f, 0.56f, 0.22f, 0.85f), Center.X - 48.0f, Center.Y - 44.0f, 96.0f, 2.0f);

	// 刻度环。
	constexpr int32 Segs = 24;
	for (int32 Seg = 0; Seg < Segs; ++Seg)
	{
		const float A0 = (static_cast<float>(Seg) / static_cast<float>(Segs)) * UE_TWO_PI;
		const float A1 = (static_cast<float>(Seg + 1) / static_cast<float>(Segs)) * UE_TWO_PI;
		DrawLine(
			Center.X + FMath::Cos(A0) * Radius,
			Center.Y + FMath::Sin(A0) * Radius,
			Center.X + FMath::Cos(A1) * Radius,
			Center.Y + FMath::Sin(A1) * Radius,
			FLinearColor(0.72f, 0.64f, 0.42f, 0.85f),
			1.5f);
	}

	// 将世界风向转换到战场镜头的屏幕坐标系。
	float CamYawDeg = -90.0f;
	if (const APlayerController* PC = GetOwningPlayerController())
	{
		if (const AWSFBattlePawn* BattlePawn = Cast<AWSFBattlePawn>(PC->GetPawn()))
		{
			CamYawDeg = BattlePawn->GetBroadsideYawDegrees();
		}
	}

	const FRotationMatrix CamYawMat(FRotator(0.0f, CamYawDeg, 0.0f));
	const FVector CamForward = CamYawMat.GetScaledAxis(EAxis::X);
	const FVector CamRight = CamYawMat.GetScaledAxis(EAxis::Y);

	const FVector2f WindNorm = Env.WindDirection.GetSafeNormal();
	const FVector WindWorld3D(WindNorm.X, WindNorm.Y, 0.0f);

	// 镜头右向对应屏幕正 X，前向对应屏幕负 Y。
	FVector2D ScreenDir(
		FVector::DotProduct(WindWorld3D, CamRight),
		-FVector::DotProduct(WindWorld3D, CamForward));
	if (!ScreenDir.Normalize())
	{
		ScreenDir = FVector2D(1.0f, 0.0f);
	}

	if (Env.WindStrength > 0.02f)
	{
		const float NeedleLen = Radius * FMath::Lerp(0.45f, 0.88f, FMath::Clamp(Env.WindStrength, 0.0f, 1.0f));
		const FVector2D Tip = Center + ScreenDir * NeedleLen;
		const FVector2D Tail = Center - ScreenDir * (NeedleLen * 0.45f);
		const FVector2D Perp(-ScreenDir.Y, ScreenDir.X);

		const FLinearColor NeedleColor = (Env.WindStrength >= 0.7f)
			? FLinearColor(1.0f, 0.52f, 0.16f, 1.0f)
			: FLinearColor(0.35f, 0.92f, 1.0f, 1.0f);

		DrawLine(Tail.X, Tail.Y, Tip.X, Tip.Y, NeedleColor, 2.6f);
		DrawLine(Tip.X, Tip.Y, Tip.X - ScreenDir.X * 9.0f + Perp.X * 6.0f, Tip.Y - ScreenDir.Y * 9.0f + Perp.Y * 6.0f, NeedleColor, 2.4f);
		DrawLine(Tip.X, Tip.Y, Tip.X - ScreenDir.X * 9.0f - Perp.X * 6.0f, Tip.Y - ScreenDir.Y * 9.0f - Perp.Y * 6.0f, NeedleColor, 2.4f);
	}

	const int32 WindPct = FMath::RoundToInt(Env.WindStrength * 100.0f);
	DrawCanvasSlateText(
		FText::FromString(FString::Printf(TEXT("风向 %d%%"), WindPct)),
		FVector2D(Center.X, Center.Y + Radius + 4.0f),
		8,
		FLinearColor(0.92f, 0.88f, 0.76f, 1.0f),
		true,
		true);
}

void AWSFBattleSandboxHUD::DrawCenterDramaticBanner(const FWSFBattleSimulation& Simulation)
{
	const FWSFBattleFeelFeedback& Feel = Simulation.GetFeelFeedback();
	if (Feel.BannerAnnouncementRemainingSeconds <= 0.01f || Feel.LastBannerAnnouncement.IsEmpty())
	{
		return;
	}

	const float FadeAlpha = FMath::Clamp(Feel.BannerAnnouncementRemainingSeconds * 2.2f, 0.0f, 1.0f);
	const float CenterX = static_cast<float>(Canvas->SizeX) * 0.5f;
	const float BannerY = static_cast<float>(Canvas->SizeY) * 0.145f;
	constexpr float BannerW = 460.0f;
	constexpr float BannerH = 44.0f;

	DrawRect(
		FLinearColor(0.025f, 0.020f, 0.018f, 0.88f * FadeAlpha),
		CenterX - BannerW * 0.5f,
		BannerY,
		BannerW,
		BannerH);
	DrawRect(
		FLinearColor(0.96f, 0.76f, 0.24f, 0.95f * FadeAlpha),
		CenterX - BannerW * 0.5f,
		BannerY,
		BannerW,
		2.5f);
	DrawRect(
		FLinearColor(0.96f, 0.76f, 0.24f, 0.95f * FadeAlpha),
		CenterX - BannerW * 0.5f,
		BannerY + BannerH - 2.5f,
		BannerW,
		2.5f);

	DrawCanvasSlateText(
		Feel.LastBannerAnnouncement,
		FVector2D(CenterX, BannerY + 10.0f),
		15,
		FLinearColor(1.0f, 0.88f, 0.42f, FadeAlpha),
		true,
		true);
}
