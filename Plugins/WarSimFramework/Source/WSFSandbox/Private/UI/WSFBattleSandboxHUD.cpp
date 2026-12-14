// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFBattleSandboxHUD.h"

#include "BattleField/WSFBattleField25D.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "CanvasItem.h"
#include "Debug/WSFBattleVisualDebugger.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Styling/CoreStyle.h"
#include "UI/SWSFBattleTacticalOverlay.h"
#include "Widgets/SWeakWidget.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleSandboxHUD)

AWSFBattleSandboxHUD::AWSFBattleSandboxHUD()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
}

void AWSFBattleSandboxHUD::BeginPlay()
{
	Super::BeginPlay();

	EnsureRestartDelegateForwarding(Cast<AWSFBattlePlayerController>(GetOwningPlayerController()));

	if (GEngine && GEngine->GameViewport && !TacticalOverlayWidget.IsValid())
	{
		TacticalOverlayWidget = SNew(SWSFBattleTacticalOverlay)
			.OwningHUD(this);
		ViewportWeakContainer = SNew(SWeakWidget)
			.PossiblyNullContent(TacticalOverlayWidget);
		GEngine->GameViewport->AddViewportWidgetContent(ViewportWeakContainer.ToSharedRef(), 10);
	}
}

void AWSFBattleSandboxHUD::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnbindRestartDelegateForwarding();

	if (ViewportWeakContainer.IsValid())
	{
		if (GEngine && GEngine->GameViewport)
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(ViewportWeakContainer.ToSharedRef());
		}
		ViewportWeakContainer.Reset();
	}
	TacticalOverlayWidget.Reset();

	Super::EndPlay(EndPlayReason);
}

void AWSFBattleSandboxHUD::EnsureRestartDelegateForwarding(AWSFBattlePlayerController* BattlePC)
{
	if (!BattlePC)
	{
		return;
	}

	if (BoundBattlePC.Get() == BattlePC && BoundRestartDelegateHandle.IsValid())
	{
		return;
	}

	UnbindRestartDelegateForwarding();
	BoundBattlePC = BattlePC;
	BoundRestartDelegateHandle = BattlePC->OnRequestRestartScenario.AddWeakLambda(this, [this]()
	{
		OnRequestRestartScenario.Broadcast();
	});
}

void AWSFBattleSandboxHUD::UnbindRestartDelegateForwarding()
{
	if (BoundBattlePC.IsValid() && BoundRestartDelegateHandle.IsValid())
	{
		BoundBattlePC->OnRequestRestartScenario.Remove(BoundRestartDelegateHandle);
	}
	BoundRestartDelegateHandle.Reset();
	BoundBattlePC.Reset();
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
	bool bCenterHorizontally)
{
	if (!Canvas || TextToDraw.IsEmpty())
	{
		return;
	}

	const FSlateFontInfo FontInfo = FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", FontSize);
	FCanvasTextItem TextItem(ScreenPos, TextToDraw, FontInfo, TextColor);
	TextItem.EnableShadow(FLinearColor(0.0f, 0.0f, 0.0f, 0.88f), FVector2D(1.0f, 1.0f));
	TextItem.bCentreX = bCenterHorizontally;
	Canvas->DrawItem(TextItem);
}

void AWSFBattleSandboxHUD::DrawTerrainCircle3D(
	const FWSFBattleSimulation& Simulation,
	FVector2f Center2D,
	float Radius,
	const FLinearColor& LineColor,
	float Thickness,
	int32 NumSegments)
{
	if (!Canvas || Radius <= 1.0f || NumSegments < 6)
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
	EnsureRestartDelegateForwarding(BattlePC);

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
	DrawFloatingSquadPlates(Sim, BattlePC);
	DrawHeroCommanderPlates(Sim, InterpAlpha);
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

	// Subtle full-screen tactical tint + cinematic top/bottom vignette bars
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

	// Draw Left Faction deployment boundary line during PreBattleDeployment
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

	// Locate caster Hero 2D position
	FVector2f CasterPos2D = AimPos2D;
	bool bHasCasterPos = false;
	const FWSFUnitSoA& Units = Simulation.GetUnits();
	for (const FWSFHeroBattleRuntime& Hero : Simulation.GetHeroes())
	{
		if (Hero.HeroId == BattlePC->GetAimingHeroId()
			&& Hero.UnitSoAIndex >= 0
			&& Hero.UnitSoAIndex < Units.NumUnits
			&& Units.bAlive[Hero.UnitSoAIndex] != 0)
		{
			CasterPos2D = Units.Pos2D[Hero.UnitSoAIndex];
			bHasCasterPos = true;
			break;
		}
	}

	FVector2f ClampedAim2D = AimPos2D;
	if (Skill && !Skill->bInfiniteCastRange && Skill->CastRange > 1.0f && bHasCasterPos)
	{
		DrawTerrainCircle3D(
			Simulation,
			CasterPos2D,
			Skill->CastRange,
			FLinearColor(0.28f, 0.78f, 1.0f, 0.45f),
			1.5f,
			44);

		const FVector2f ToAim = AimPos2D - CasterPos2D;
		const float Dist = ToAim.Size();
		if (Dist > Skill->CastRange)
		{
			ClampedAim2D = CasterPos2D + (ToAim / Dist) * (Skill->CastRange * 0.98f);
		}
	}

	// Determine primary targeting shape & radius/extents from Skill timeline tracks
	EWSFSkillShape25D ReticleShape = EWSFSkillShape25D::Circle;
	float ShapeParamX = 360.0f;
	float ShapeParamY = 45.0f;

	if (Skill)
	{
		if (!Skill->HitboxTrack.IsEmpty())
		{
			ReticleShape = Skill->HitboxTrack[0].Shape;
			ShapeParamX = FMath::Max(120.0f, Skill->HitboxTrack[0].BoxExtentsOrRadiusAngle.X);
			ShapeParamY = FMath::Max(15.0f, Skill->HitboxTrack[0].BoxExtentsOrRadiusAngle.Y);
		}
		else if (!Skill->EnvironmentTrack.IsEmpty())
		{
			ReticleShape = Skill->EnvironmentTrack[0].AreaShape;
			ShapeParamX = FMath::Max(140.0f, Skill->EnvironmentTrack[0].Radius);
		}
	}

	const float Pulse = 0.85f + 0.15f * FMath::Sin(HudAnimTimeSeconds * 7.5f);
	const FLinearColor ReticleColor(1.0f, 0.78f * Pulse, 0.16f, 0.95f);

	FVector2f AimDir2D = (ClampedAim2D - CasterPos2D).GetSafeNormal();
	if (AimDir2D.IsNearlyZero())
	{
		AimDir2D = FVector2f(1.0f, 0.0f);
	}

	if (ReticleShape == EWSFSkillShape25D::SectorCone && bHasCasterPos)
	{
		const float ConeRadius = ShapeParamX;
		const float HalfAngleRad = FMath::DegreesToRadians(FMath::Clamp(ShapeParamY, 10.0f, 160.0f));
		const float CenterAngle = FMath::Atan2(AimDir2D.Y, AimDir2D.X);

		const float CasterZ = (Field.IsValidGrid() ? Simulation.SampleSurfaceHeight(CasterPos2D) : 0.0f) + 22.0f;
		FVector2D CasterScreen;
		const bool bCasterVis = ProjectWorldToHud(FVector(CasterPos2D.X, CasterPos2D.Y, CasterZ), CasterScreen);

		constexpr int32 ArcSegments = 20;
		FVector2D PrevArcScreen = FVector2D::ZeroVector;
		bool bPrevArcVis = false;

		for (int32 Seg = 0; Seg <= ArcSegments; ++Seg)
		{
			const float Alpha = static_cast<float>(Seg) / static_cast<float>(ArcSegments);
			const float Ang = CenterAngle + FMath::Lerp(-HalfAngleRad, HalfAngleRad, Alpha);
			const FVector2f ArcPt2D = CasterPos2D + FVector2f(FMath::Cos(Ang), FMath::Sin(Ang)) * ConeRadius;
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
			ClampedAim2D - AimDir2D * ShapeParamX - RightDir2D * ShapeParamY,
			ClampedAim2D + AimDir2D * ShapeParamX - RightDir2D * ShapeParamY,
			ClampedAim2D + AimDir2D * ShapeParamX + RightDir2D * ShapeParamY,
			ClampedAim2D - AimDir2D * ShapeParamX + RightDir2D * ShapeParamY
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
	else
	{
		const float EffectiveRadius = (ReticleShape == EWSFSkillShape25D::GlobalField) ? 750.0f : ShapeParamX;
		DrawTerrainCircle3D(Simulation, ClampedAim2D, EffectiveRadius, ReticleColor, 2.6f, 36);
		DrawTerrainCircle3D(Simulation, ClampedAim2D, EffectiveRadius * 0.24f, ReticleColor, 1.6f, 16);
	}

	// Ground Wind-Direction Arrow projected right onto the aiming reticle during 0.1x Bullet-Time!
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();
	if (Env.WindStrength > 0.04f)
	{
		const FVector2f WindDir = Env.WindDirection.GetSafeNormal();
		const FVector2f PerpDir(-WindDir.Y, WindDir.X);
		const float ArrowLen = 220.0f + 260.0f * Env.WindStrength;

		const FVector2f Start2D = ClampedAim2D;
		const FVector2f Tip2D = ClampedAim2D + WindDir * ArrowLen;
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

void AWSFBattleSandboxHUD::DrawFloatingSquadPlates(
	const FWSFBattleSimulation& Simulation,
	const AWSFBattlePlayerController* BattlePC)
{
	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();
	const FWSFUnitSoA& Units = Simulation.GetUnits();
	const FWSFFactionId LeftFaction = Simulation.GetLeftFactionId();
	const FWSFSquadId SelectedSquadId = BattlePC ? BattlePC->GetSelectedSquadId() : FWSFSquadId::Invalid();
	const bool bIsNight = Env.IsNightBattle();

	for (const FWSFSquadRuntime& Squad : Simulation.GetSquads())
	{
		if (Squad.AliveCount <= 0)
		{
			continue;
		}

		const bool bIsLeft = (Squad.FactionId == LeftFaction);

		// Midnight "Light = Vision": hide distant unilluminated enemy squad plates
		if (bIsNight && !bIsLeft && !Squad.bVisibleToEnemy && !Simulation.IsWorldPosIlluminated(Squad.AnchorPos2D, 6.5f))
		{
			continue;
		}

		const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(Squad.AnchorPos2D) : 0.0f;
		FVector2D ScreenAnchor;
		if (!ProjectWorldToHud(FVector(Squad.AnchorPos2D.X, Squad.AnchorPos2D.Y, GroundZ + 445.0f), ScreenAnchor))
		{
			continue;
		}

		if (ScreenAnchor.X < -120.0f || ScreenAnchor.X > Canvas->SizeX + 120.0f
			|| ScreenAnchor.Y < 45.0f || ScreenAnchor.Y > Canvas->SizeY - 80.0f)
		{
			continue;
		}

		// Compute squad aggregate health ratio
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

		constexpr float PlateW = 114.0f;
		constexpr float PlateH = 34.0f;
		const float LeftX = ScreenAnchor.X - PlateW * 0.5f;
		const float TopY = ScreenAnchor.Y - PlateH * 0.5f;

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

		const FText TitleLine = FText::FromString(FString::Printf(TEXT("%s %d%s"), *BaseName, Squad.AliveCount, *StatusSuffix));
		const FLinearColor TitleColor = Squad.bIsRouting
			? FLinearColor(1.0f, 0.42f, 0.38f, 1.0f)
			: (Squad.bIsBracing ? FLinearColor(0.55f, 0.95f, 1.0f, 1.0f) : FLinearColor(0.96f, 0.94f, 0.88f, 1.0f));
		DrawCanvasSlateText(TitleLine, FVector2D(LeftX + 7.0f, TopY + 2.0f), 9, TitleColor, true, false);

		// Health Bar
		const float BarW = PlateW - 12.0f;
		DrawRect(FLinearColor(0.12f, 0.12f, 0.14f, 0.9f), LeftX + 7.0f, TopY + 19.0f, BarW, 5.0f);
		DrawRect(
			bIsLeft ? FLinearColor(0.22f, 0.82f, 0.45f, 0.95f) : FLinearColor(0.94f, 0.30f, 0.22f, 0.95f),
			LeftX + 7.0f, TopY + 19.0f, BarW * HpRatio, 5.0f);

		// Morale Bar
		DrawRect(FLinearColor(0.10f, 0.10f, 0.12f, 0.9f), LeftX + 7.0f, TopY + 26.0f, BarW, 4.0f);
		DrawRect(
			Squad.bIsRouting ? FLinearColor(0.55f, 0.55f, 0.58f, 0.9f) : FLinearColor(0.96f, 0.78f, 0.24f, 0.95f),
			LeftX + 7.0f, TopY + 26.0f, BarW * MoraleRatio, 4.0f);
	}
}

void AWSFBattleSandboxHUD::DrawHeroCommanderPlates(const FWSFBattleSimulation& Simulation, float InterpAlpha)
{
	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();
	const FWSFUnitSoA& Units = Simulation.GetUnits();
	const FWSFFactionId LeftFaction = Simulation.GetLeftFactionId();
	const bool bIsNight = Env.IsNightBattle();

	for (const FWSFHeroBattleRuntime& Hero : Simulation.GetHeroes())
	{
		if (Hero.UnitSoAIndex < 0 || Hero.UnitSoAIndex >= Units.NumUnits || Units.bAlive[Hero.UnitSoAIndex] == 0)
		{
			continue;
		}

		const FVector2f HeroPos2D = Units.GetInterpolatedPos2D(Hero.UnitSoAIndex, InterpAlpha);
		const bool bIsLeft = (Hero.FactionId == LeftFaction);

		if (bIsNight && !bIsLeft && !Simulation.IsWorldPosIlluminated(HeroPos2D, 7.0f))
		{
			continue;
		}

		const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(HeroPos2D) : 0.0f;
		FVector2D ScreenPos;
		if (!ProjectWorldToHud(FVector(HeroPos2D.X, HeroPos2D.Y, GroundZ + 430.0f), ScreenPos))
		{
			continue;
		}

		const float HpRatio = FMath::Clamp(
			Units.Health[Hero.UnitSoAIndex] / FMath::Max(1.0f, Units.MaxHealth[Hero.UnitSoAIndex]),
			0.0f, 1.0f);
		const float ManaRatio = FMath::Clamp(Hero.CurrentMana / FMath::Max(1.0f, Hero.MaxMana), 0.0f, 1.0f);
		const float RageRatio = FMath::Clamp(Hero.CurrentRage / FMath::Max(1.0f, Hero.MaxRage), 0.0f, 1.0f);
		const bool bIsSurrounded = (Hero.SurroundingEnemyCount >= Hero.SurroundPenaltyThreshold)
			|| (Hero.CurrentSurroundSpeedRatio < 0.82f);

		constexpr float PlateW = 136.0f;
		constexpr float PlateH = 50.0f;
		const float LeftX = ScreenPos.X - PlateW * 0.5f;
		const float TopY = ScreenPos.Y - PlateH - 8.0f;

		const FLinearColor GoldTrim = bIsLeft
			? FLinearColor(0.95f, 0.78f, 0.25f, 0.98f)
			: FLinearColor(1.00f, 0.34f, 0.18f, 0.98f);

		DrawRect(GoldTrim, LeftX - 1.5f, TopY - 1.5f, PlateW + 3.0f, PlateH + 3.0f);
		DrawRect(FLinearColor(0.020f, 0.024f, 0.038f, 0.92f), LeftX, TopY, PlateW, PlateH);

		const FString HeroName = Hero.DisplayName.IsEmpty() ? Hero.HeroRowName.ToString() : Hero.DisplayName.ToString();
		const FString HeaderStr = bIsSurrounded
			? FString::Printf(TEXT("★ %s [被围!]"), *HeroName)
			: FString::Printf(TEXT("★ %s"), *HeroName);

		const FLinearColor HeaderColor = bIsSurrounded
			? FLinearColor(1.0f, 0.28f + 0.35f * FMath::Abs(FMath::Sin(HudAnimTimeSeconds * 8.0f)), 0.18f, 1.0f)
			: FLinearColor(1.0f, 0.90f, 0.52f, 1.0f);
		DrawCanvasSlateText(FText::FromString(HeaderStr), FVector2D(LeftX + 6.0f, TopY + 3.0f), 10, HeaderColor, true, false);

		const float BarX = LeftX + 30.0f;
		const float BarW = PlateW - 36.0f;

		// HP Row
		DrawCanvasSlateText(FText::FromString(TEXT("体力")), FVector2D(LeftX + 5.0f, TopY + 19.0f), 7, FLinearColor(0.82f, 0.86f, 0.84f, 1.0f), false, false);
		DrawRect(FLinearColor(0.12f, 0.12f, 0.14f, 0.95f), BarX, TopY + 21.0f, BarW, 6.0f);
		DrawRect(
			bIsLeft ? FLinearColor(0.20f, 0.88f, 0.42f, 1.0f) : FLinearColor(0.96f, 0.26f, 0.18f, 1.0f),
			BarX, TopY + 21.0f, BarW * HpRatio, 6.0f);

		// Mana (技力 MP) Blue Bar
		DrawCanvasSlateText(FText::FromString(TEXT("技力")), FVector2D(LeftX + 5.0f, TopY + 29.0f), 7, FLinearColor(0.45f, 0.78f, 1.0f, 1.0f), false, false);
		DrawRect(FLinearColor(0.10f, 0.12f, 0.18f, 0.95f), BarX, TopY + 31.0f, BarW, 5.5f);
		DrawRect(FLinearColor(0.18f, 0.62f, 1.0f, 1.0f), BarX, TopY + 31.0f, BarW * ManaRatio, 5.5f);

		// Rage (战意) Gold/Orange Bar
		DrawCanvasSlateText(FText::FromString(TEXT("战意")), FVector2D(LeftX + 5.0f, TopY + 39.0f), 7, FLinearColor(1.0f, 0.74f, 0.24f, 1.0f), false, false);
		DrawRect(FLinearColor(0.16f, 0.12f, 0.08f, 0.95f), BarX, TopY + 41.0f, BarW, 5.5f);
		DrawRect(FLinearColor(1.0f, 0.62f, 0.12f, 1.0f), BarX, TopY + 41.0f, BarW * RageRatio, 5.5f);
	}
}

void AWSFBattleSandboxHUD::DrawTopRightWindCompass(const FWSFBattleSimulation& Simulation)
{
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();

	// Position neatly to the left of the Right Collapsible Sandbox Drawer when expanded
	const float RightOffset = IsSandboxDrawerOpen() ? 364.0f : 72.0f;
	const FVector2D Center(static_cast<float>(Canvas->SizeX) - RightOffset, 98.0f);
	constexpr float Radius = 34.0f;

	// Background plaque
	DrawRect(FLinearColor(0.025f, 0.032f, 0.048f, 0.85f), Center.X - 48.0f, Center.Y - 44.0f, 96.0f, 98.0f);
	DrawRect(FLinearColor(0.72f, 0.56f, 0.22f, 0.85f), Center.X - 48.0f, Center.Y - 44.0f, 96.0f, 2.0f);

	// Dial ring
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

	// Transform 3D wind vector into camera-aligned screen 2D axes (matching AWSFBattlePawn BroadsideYawDegrees = -90 deg)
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

	// Screen +X is CamRight, Screen -Y (up) is CamForward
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
