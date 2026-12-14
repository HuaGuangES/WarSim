// Copyright WarSim Team. All Rights Reserved.

#include "Debug/WSFBattleVisualDebugger.h"

#include "BattleField/WSFBattleField25D.h"
#include "Camera/WSFBattlePlayerController.h"
#include "CanvasItem.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/Canvas.h"
#include "Misc/App.h"
#include "Navigation/WSFFlowField25D.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Styling/CoreStyle.h"
#include "WSFBattleContracts.h"

namespace WSFVisualDebugInternal
{
	struct FPrecomputedUnitCircle
	{
		static constexpr int32 FastUnitSegs = 12;
		static constexpr int32 MedRingSegs = 24;
		static constexpr int32 LargeRingSegs = 36;

		FVector2f Unit12[FastUnitSegs + 1];
		FVector2f Ring24[MedRingSegs + 1];
		FVector2f Ring36[LargeRingSegs + 1];

		FPrecomputedUnitCircle()
		{
			for (int32 Idx = 0; Idx <= FastUnitSegs; ++Idx)
			{
				const float Angle = (static_cast<float>(Idx) / static_cast<float>(FastUnitSegs)) * UE_TWO_PI;
				Unit12[Idx] = FVector2f(FMath::Cos(Angle), FMath::Sin(Angle));
			}
			for (int32 Idx = 0; Idx <= MedRingSegs; ++Idx)
			{
				const float Angle = (static_cast<float>(Idx) / static_cast<float>(MedRingSegs)) * UE_TWO_PI;
				Ring24[Idx] = FVector2f(FMath::Cos(Angle), FMath::Sin(Angle));
			}
			for (int32 Idx = 0; Idx <= LargeRingSegs; ++Idx)
			{
				const float Angle = (static_cast<float>(Idx) / static_cast<float>(LargeRingSegs)) * UE_TWO_PI;
				Ring36[Idx] = FVector2f(FMath::Cos(Angle), FMath::Sin(Angle));
			}
		}
	};

	static const FPrecomputedUnitCircle GCircleLUT;

	FORCEINLINE FVector2f RotateLocal2D(const FVector2f& LocalOffset, float CosAngle, float SinAngle)
	{
		return FVector2f(
			LocalOffset.X * CosAngle - LocalOffset.Y * SinAngle,
			LocalOffset.X * SinAngle + LocalOffset.Y * CosAngle);
	}

	FORCEINLINE bool ProjectToCanvas(UCanvas* Canvas, const FVector& WorldPos, FVector2D& OutScreen)
	{
		const FVector Proj = Canvas->Project(WorldPos);
		if (Proj.Z <= 0.0f)
		{
			return false;
		}
		OutScreen.X = Proj.X;
		OutScreen.Y = Proj.Y;
		return true;
	}

	FORCEINLINE bool IsWithinViewportMargin(const FVector2D& ScreenPt, float ScreenW, float ScreenH, float Margin)
	{
		return ScreenPt.X >= -Margin
			&& ScreenPt.X <= (ScreenW + Margin)
			&& ScreenPt.Y >= -Margin
			&& ScreenPt.Y <= (ScreenH + Margin);
	}

	FORCEINLINE void DrawLine2D(
		UCanvas* Canvas,
		const FVector2D& ScreenA,
		const FVector2D& ScreenB,
		const FLinearColor& Color,
		float Thickness)
	{
		FCanvasLineItem LineItem(ScreenA, ScreenB);
		LineItem.SetColor(Color);
		LineItem.LineThickness = Thickness;
		Canvas->DrawItem(LineItem);
	}

	static void DrawLine3D(
		UCanvas* Canvas,
		const FVector& WorldA,
		const FVector& WorldB,
		const FLinearColor& Color,
		float Thickness)
	{
		FVector2D ScreenA, ScreenB;
		if (ProjectToCanvas(Canvas, WorldA, ScreenA) && ProjectToCanvas(Canvas, WorldB, ScreenB))
		{
			DrawLine2D(Canvas, ScreenA, ScreenB, Color, Thickness);
		}
	}

	static void DrawArrow3D(
		UCanvas* Canvas,
		const FVector& Start3D,
		const FVector& End3D,
		const FLinearColor& Color,
		float Thickness,
		float HeadSizeCm = 36.0f)
	{
		FVector2D SStart, SEnd;
		if (!ProjectToCanvas(Canvas, Start3D, SStart) || !ProjectToCanvas(Canvas, End3D, SEnd))
		{
			return;
		}

		DrawLine2D(Canvas, SStart, SEnd, Color, Thickness);

		const FVector Delta = End3D - Start3D;
		const float LenSq = static_cast<float>(Delta.SizeSquared());
		if (LenSq < 16.0f)
		{
			return;
		}

		const FVector Forward = Delta / FMath::Sqrt(LenSq);
		FVector Side(-Forward.Y, Forward.X, 0.0);
		if (!Side.Normalize())
		{
			Side = FVector(0.0, 1.0, 0.0);
		}

		const FVector WingL = End3D - Forward * HeadSizeCm + Side * (HeadSizeCm * 0.62f);
		const FVector WingR = End3D - Forward * HeadSizeCm - Side * (HeadSizeCm * 0.62f);

		FVector2D SWingL, SWingR;
		if (ProjectToCanvas(Canvas, WingL, SWingL))
		{
			DrawLine2D(Canvas, SEnd, SWingL, Color, Thickness);
		}
		if (ProjectToCanvas(Canvas, WingR, SWingR))
		{
			DrawLine2D(Canvas, SEnd, SWingR, Color, Thickness);
		}
	}

	static void DrawFlatCircle3D(
		UCanvas* Canvas,
		FVector2f Center2D,
		float PlaneZ,
		float Radius,
		const FLinearColor& Color,
		float Thickness,
		const FVector2f* UnitCirclePts,
		int32 NumSegs)
	{
		FVector2D PrevScreen = FVector2D::ZeroVector;
		bool bPrevValid = false;

		for (int32 Seg = 0; Seg <= NumSegs; ++Seg)
		{
			const FVector WorldPt(
				Center2D.X + UnitCirclePts[Seg].X * Radius,
				Center2D.Y + UnitCirclePts[Seg].Y * Radius,
				PlaneZ);
			FVector2D CurrScreen;
			const bool bCurrValid = ProjectToCanvas(Canvas, WorldPt, CurrScreen);
			if (bPrevValid && bCurrValid)
			{
				DrawLine2D(Canvas, PrevScreen, CurrScreen, Color, Thickness);
			}
			PrevScreen = CurrScreen;
			bPrevValid = bCurrValid;
		}
	}

	static void DrawTerrainCircle3D(
		UCanvas* Canvas,
		const FWSFBattleSimulation& Sim,
		FVector2f Center2D,
		float Radius,
		float HeightOffsetZ,
		const FLinearColor& Color,
		float Thickness,
		const FVector2f* UnitCirclePts,
		int32 NumSegs)
	{
		const bool bValidGrid = Sim.GetBattleField().IsValidGrid();
		FVector2D PrevScreen = FVector2D::ZeroVector;
		bool bPrevValid = false;

		for (int32 Seg = 0; Seg <= NumSegs; ++Seg)
		{
			const FVector2f Pt2D(
				Center2D.X + UnitCirclePts[Seg].X * Radius,
				Center2D.Y + UnitCirclePts[Seg].Y * Radius);
			const float Z = (bValidGrid ? Sim.SampleSurfaceHeight(Pt2D) : 0.0f) + HeightOffsetZ;
			FVector2D CurrScreen;
			const bool bCurrValid = ProjectToCanvas(Canvas, FVector(Pt2D.X, Pt2D.Y, Z), CurrScreen);
			if (bPrevValid && bCurrValid)
			{
				DrawLine2D(Canvas, PrevScreen, CurrScreen, Color, Thickness);
			}
			PrevScreen = CurrScreen;
			bPrevValid = bCurrValid;
		}
	}

	static void DrawDebugText(
		UCanvas* Canvas,
		const FString& Str,
		const FVector2D& ScreenPos,
		int32 FontSize,
		const FLinearColor& Color)
	{
		const FSlateFontInfo FontInfo = FCoreStyle::GetDefaultFontStyle("Bold", FontSize);
		FCanvasTextItem TextItem(ScreenPos, FText::FromString(Str), FontInfo, Color);
		TextItem.EnableShadow(FLinearColor(0.0f, 0.0f, 0.0f, 0.90f), FVector2D(1.0f, 1.0f));
		Canvas->DrawItem(TextItem);
	}

	static FLinearColor EvaluateFlowCostHeatmapColor(float NormalizedCost)
	{
		const float T = FMath::Clamp(NormalizedCost, 0.0f, 1.0f);
		if (T < 0.5f)
		{
			return FMath::Lerp(
				FLinearColor(0.15f, 0.96f, 1.00f, 0.90f),
				FLinearColor(0.75f, 0.96f, 0.22f, 0.90f),
				T * 2.0f);
		}
		return FMath::Lerp(
			FLinearColor(0.75f, 0.96f, 0.22f, 0.90f),
			FLinearColor(1.00f, 0.30f, 0.42f, 0.90f),
			(T - 0.5f) * 2.0f);
	}

	// ========================================================================
	// Layer F1: Collision Circles & Bracing / Charge / Surround Mass States
	// ========================================================================
	static void DrawLayerF1_CollisionAndMass(
		UCanvas* Canvas,
		const AWSFBattlePlayerController* BattlePC,
		const FWSFBattleSimulation& Sim,
		float InterpAlpha,
		float PulseAlpha)
	{
		const FWSFBattleField25D& Field = Sim.GetBattleField();
		const FWSFUnitSoA& Units = Sim.GetUnits();
		const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();
		const TArray<FWSFHeroBattleRuntime>& Heroes = Sim.GetHeroes();
		const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
		const FWSFSquadId SelectedSquadId = BattlePC->GetSelectedSquadId();
		const float GlobalBraceScale = Sim.GetRuleConfig() ? Sim.GetRuleConfig()->GlobalBracingMassScale : 1.0f;

		const float ScreenW = static_cast<float>(Canvas->SizeX);
		const float ScreenH = static_cast<float>(Canvas->SizeY);
		const bool bValidGrid = Field.IsValidGrid();

		// Adaptive stride keeps 1,600~3,000+ regular soldiers >90 FPS while drawing 100% of Heroes & Selected Squad
		const int32 RegularStride = (Units.NumUnits > 850)
			? FMath::Max(2, (Units.NumUnits + 749) / 750)
			: 1;

		for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
		{
			if (Units.bAlive[UnitIdx] == 0 || Units.AnimState[UnitIdx] == EWSFUnitAnimState::Dead)
			{
				continue;
			}

			const bool bIsHero = (Units.bIsHero[UnitIdx] != 0);
			const int32 SquadIdx = Units.SquadIndex[UnitIdx];
			const FWSFSquadRuntime* ParentSquad = Squads.IsValidIndex(SquadIdx) ? &Squads[SquadIdx] : nullptr;
			const bool bInSelectedSquad = (ParentSquad && ParentSquad->SquadId == SelectedSquadId);

			if (!bIsHero && !bInSelectedSquad && RegularStride > 1 && (UnitIdx % RegularStride) != 0)
			{
				continue;
			}

			const FVector2f Pos2D = Units.GetInterpolatedPos2D(UnitIdx, InterpAlpha);
			const float GroundZ = (bValidGrid ? Sim.SampleSurfaceHeight(Pos2D) : 0.0f) + 12.0f;

			FVector2D CenterScreen;
			if (!ProjectToCanvas(Canvas, FVector(Pos2D.X, Pos2D.Y, GroundZ), CenterScreen)
				|| !IsWithinViewportMargin(CenterScreen, ScreenW, ScreenH, 96.0f))
			{
				continue;
			}

			const float Radius = FMath::Max(16.0f, Units.Radius[UnitIdx]);

			if (bIsHero)
			{
				const FWSFHeroBattleRuntime* HeroRuntime = nullptr;
				const int32 HeroRtIdx = Units.HeroRuntimeIndex.IsValidIndex(UnitIdx) ? Units.HeroRuntimeIndex[UnitIdx] : INDEX_NONE;
				if (Heroes.IsValidIndex(HeroRtIdx))
				{
					HeroRuntime = &Heroes[HeroRtIdx];
				}
				else
				{
					for (const FWSFHeroBattleRuntime& Candidate : Heroes)
					{
						if (Candidate.UnitSoAIndex == UnitIdx)
						{
							HeroRuntime = &Candidate;
							break;
						}
					}
				}

				const bool bSurrounded = HeroRuntime
					&& (HeroRuntime->SurroundingEnemyCount >= HeroRuntime->SurroundPenaltyThreshold);

				const FLinearColor HeroRingColor = bSurrounded
					? FLinearColor(1.0f, 0.10f + 0.25f * PulseAlpha, 0.88f, 0.98f) // Pulsing Magenta encirclement alert!
					: FLinearColor(1.0f, 0.82f, 0.14f, 0.98f);                     // Thick Gold commander ring

				DrawFlatCircle3D(
					Canvas,
					Pos2D,
					GroundZ + 4.0f,
					Radius,
					HeroRingColor,
					3.0f,
					GCircleLUT.Ring24,
					FPrecomputedUnitCircle::MedRingSegs);

				if (bSurrounded)
				{
					DrawFlatCircle3D(
						Canvas,
						Pos2D,
						GroundZ + 6.0f,
						Radius * (1.28f + 0.14f * PulseAlpha),
						HeroRingColor,
						2.0f,
						GCircleLUT.Ring24,
						FPrecomputedUnitCircle::MedRingSegs);
				}

				if (HeroRuntime)
				{
					DrawDebugText(
						Canvas,
						FString::Printf(TEXT("质量:%.0f 围:%d/%d"),
							Units.BaseMass[UnitIdx],
							HeroRuntime->SurroundingEnemyCount,
							HeroRuntime->SurroundPenaltyThreshold),
						CenterScreen + FVector2D(-42.0f, 10.0f),
						8,
						HeroRingColor);
				}
				continue;
			}

			// Regular unit collision ring colored by mass / kinematic state
			const EWSFUnitAnimState State = Units.AnimState[UnitIdx];
			const bool bBraced = (State == EWSFUnitAnimState::Brace)
				|| (ParentSquad && ParentSquad->bIsBracing && State != EWSFUnitAnimState::Routing && State != EWSFUnitAnimState::Stagger);

			FLinearColor RingColor;
			float Thickness = 1.4f;

			if (State == EWSFUnitAnimState::Stagger)
			{
				RingColor = FLinearColor(1.0f, 0.16f, 0.16f, 0.96f); // Red: Staggered
				Thickness = 2.3f;
			}
			else if (State == EWSFUnitAnimState::Routing || (ParentSquad && ParentSquad->bIsRouting))
			{
				RingColor = FLinearColor(0.48f, 0.50f, 0.54f, 0.58f); // Dim Grey: Routing
				Thickness = 1.2f;
			}
			else if (bBraced)
			{
				RingColor = FLinearColor(0.14f, 0.94f, 1.00f, 0.94f); // Cyan heavy ring: Bracing mass wall
				Thickness = 2.4f;
			}
			else if (State == EWSFUnitAnimState::Charge)
			{
				RingColor = FLinearColor(1.00f, 0.52f, 0.10f, 0.94f); // Orange: Charging momentum
				Thickness = 2.1f;
			}
			else
			{
				const bool bIsLeft = (Units.FactionId[UnitIdx] == LeftFaction);
				RingColor = bIsLeft
					? FLinearColor(0.30f, 0.80f, 0.56f, bInSelectedSquad ? 0.86f : 0.62f)
					: FLinearColor(0.92f, 0.44f, 0.36f, 0.62f);
				Thickness = bInSelectedSquad ? 1.8f : 1.3f;
			}

			DrawFlatCircle3D(
				Canvas,
				Pos2D,
				GroundZ,
				Radius,
				RingColor,
				Thickness,
				GCircleLUT.Unit12,
				FPrecomputedUnitCircle::FastUnitSegs);

			// Double inner ring when effective braced mass multiplier >= 2.2x
			if (bBraced && (Units.BracingMassMult[UnitIdx] * GlobalBraceScale) >= 2.2f)
			{
				DrawFlatCircle3D(
					Canvas,
					Pos2D,
					GroundZ + 2.0f,
					Radius * 0.68f,
					FLinearColor(0.55f, 0.98f, 1.0f, 0.80f),
					1.5f,
					GCircleLUT.Unit12,
					FPrecomputedUnitCircle::FastUnitSegs);
			}
		}
	}

	// ========================================================================
	// Layer F2: Formation Slots, Spring Tether Lines & Anchor Command Vectors
	// ========================================================================
	static void DrawLayerF2_FormationAndSlots(
		UCanvas* Canvas,
		const AWSFBattlePlayerController* BattlePC,
		const FWSFBattleSimulation& Sim,
		float InterpAlpha)
	{
		const FWSFBattleField25D& Field = Sim.GetBattleField();
		const FWSFUnitSoA& Units = Sim.GetUnits();
		const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();
		const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
		const FWSFSquadId SelectedSquadId = BattlePC->GetSelectedSquadId();
		const bool bValidGrid = Field.IsValidGrid();
		const float ScreenW = static_cast<float>(Canvas->SizeX);
		const float ScreenH = static_cast<float>(Canvas->SizeY);

		const int32 NonSelectedUnitStride = (Units.NumUnits > 1100) ? 2 : 1;

		for (const FWSFSquadRuntime& Squad : Squads)
		{
			if (Squad.AliveCount <= 0)
			{
				continue;
			}

			const bool bIsSelected = (Squad.SquadId == SelectedSquadId);
			const bool bIsLeft = (Squad.FactionId == LeftFaction);

			float SinF = 0.0f;
			float CosF = 1.0f;
			FMath::SinCos(&SinF, &CosF, Squad.FacingRad);

			// 1. AnchorPos2D -> TargetAnchorPos2D command vector
			const float AnchorZ = (bValidGrid ? Sim.SampleSurfaceHeight(Squad.AnchorPos2D) : 0.0f) + 26.0f;
			const float TargetZ = (bValidGrid ? Sim.SampleSurfaceHeight(Squad.TargetAnchorPos2D) : 0.0f) + 26.0f;
			const FVector Anchor3D(Squad.AnchorPos2D.X, Squad.AnchorPos2D.Y, AnchorZ);
			const FVector TargetAnchor3D(Squad.TargetAnchorPos2D.X, Squad.TargetAnchorPos2D.Y, TargetZ);

			const FLinearColor CommandColor = bIsSelected
				? FLinearColor(1.0f, 0.88f, 0.22f, 0.98f)
				: (bIsLeft ? FLinearColor(0.28f, 0.72f, 1.0f, 0.78f) : FLinearColor(1.0f, 0.36f, 0.26f, 0.78f));

			if (FVector2f::DistSquared(Squad.AnchorPos2D, Squad.TargetAnchorPos2D) > 25.0f)
			{
				DrawArrow3D(Canvas, Anchor3D, TargetAnchor3D, CommandColor, bIsSelected ? 2.8f : 1.9f, bIsSelected ? 58.0f : 42.0f);
			}

			// TargetAnchor diamond marker
			DrawFlatCircle3D(
				Canvas,
				Squad.TargetAnchorPos2D,
				TargetZ,
				bIsSelected ? 46.0f : 32.0f,
				CommandColor,
				bIsSelected ? 2.4f : 1.6f,
				GCircleLUT.Unit12,
				FPrecomputedUnitCircle::FastUnitSegs);

			// 2. World-space Formation Slot Markers
			const int32 NumSlots = Squad.LocalSlotOffsets.Num();
			const int32 SlotStride = (!bIsSelected && NumSlots > 56) ? 2 : 1;
			const float CrossHalf = bIsSelected ? 18.0f : 12.0f;
			const FLinearColor SlotColor = bIsSelected
				? FLinearColor(0.55f, 1.0f, 0.35f, 0.92f)
				: (bIsLeft ? FLinearColor(0.24f, 0.68f, 0.98f, 0.50f) : FLinearColor(0.96f, 0.38f, 0.28f, 0.50f));

			for (int32 SlotIdx = 0; SlotIdx < NumSlots; SlotIdx += SlotStride)
			{
				const FVector2f WorldSlot2D = Squad.TargetAnchorPos2D + RotateLocal2D(Squad.LocalSlotOffsets[SlotIdx], CosF, SinF);
				const float SlotZ = (bValidGrid ? Sim.SampleSurfaceHeight(WorldSlot2D) : 0.0f) + 15.0f;

				FVector2D SlotScreen;
				if (!ProjectToCanvas(Canvas, FVector(WorldSlot2D.X, WorldSlot2D.Y, SlotZ), SlotScreen)
					|| !IsWithinViewportMargin(SlotScreen, ScreenW, ScreenH, 48.0f))
				{
					continue;
				}

				DrawLine3D(
					Canvas,
					FVector(WorldSlot2D.X - CrossHalf, WorldSlot2D.Y, SlotZ),
					FVector(WorldSlot2D.X + CrossHalf, WorldSlot2D.Y, SlotZ),
					SlotColor,
					bIsSelected ? 1.8f : 1.2f);
				DrawLine3D(
					Canvas,
					FVector(WorldSlot2D.X, WorldSlot2D.Y - CrossHalf, SlotZ),
					FVector(WorldSlot2D.X, WorldSlot2D.Y + CrossHalf, SlotZ),
					SlotColor,
					bIsSelected ? 1.8f : 1.2f);
			}

			// 3. Unit-to-Slot Spring Tether Lines
			for (int32 MemberListIdx = 0; MemberListIdx < Squad.MemberUnitIndices.Num(); ++MemberListIdx)
			{
				if (!bIsSelected && NonSelectedUnitStride > 1 && (MemberListIdx % NonSelectedUnitStride) != 0)
				{
					continue;
				}

				const int32 UnitIdx = Squad.MemberUnitIndices[MemberListIdx];
				if (UnitIdx < 0 || UnitIdx >= Units.NumUnits || Units.bAlive[UnitIdx] == 0)
				{
					continue;
				}

				const int32 SlotIdx = Units.SlotIndexInSquad.IsValidIndex(UnitIdx) ? Units.SlotIndexInSquad[UnitIdx] : INDEX_NONE;
				if (!Squad.LocalSlotOffsets.IsValidIndex(SlotIdx))
				{
					continue;
				}

				const FVector2f UnitPos2D = Units.GetInterpolatedPos2D(UnitIdx, InterpAlpha);
				const FVector2f WorldSlot2D = Squad.TargetAnchorPos2D + RotateLocal2D(Squad.LocalSlotOffsets[SlotIdx], CosF, SinF);
				const float StretchDist = FVector2f::Distance(UnitPos2D, WorldSlot2D);
				if (StretchDist < 6.0f)
				{
					continue;
				}

				const float UnitZ = (bValidGrid ? Sim.SampleSurfaceHeight(UnitPos2D) : 0.0f) + 20.0f;
				const float SlotZ = (bValidGrid ? Sim.SampleSurfaceHeight(WorldSlot2D) : 0.0f) + 15.0f;

				const float StretchAlpha = FMath::Clamp(StretchDist / 450.0f, 0.0f, 1.0f);
				FLinearColor TetherColor = FMath::Lerp(
					FLinearColor(0.32f, 0.96f, 0.58f, bIsSelected ? 0.85f : 0.42f),
					FLinearColor(1.00f, 0.56f, 0.16f, bIsSelected ? 0.92f : 0.55f),
					StretchAlpha);

				DrawLine3D(
					Canvas,
					FVector(UnitPos2D.X, UnitPos2D.Y, UnitZ),
					FVector(WorldSlot2D.X, WorldSlot2D.Y, SlotZ),
					TetherColor,
					bIsSelected ? 1.8f : 1.1f);
			}
		}
	}

	// ========================================================================
	// Layer F3: 2.5D Flow-Field Directional Arrows, SC2 Ramps & Blocked/Dam Cells
	// ========================================================================
	static void DrawLayerF3_FlowFieldAndCliffs(
		UCanvas* Canvas,
		const AWSFBattlePlayerController* BattlePC,
		const FWSFBattleSimulation& Sim)
	{
		const FWSFBattleField25D& Field = Sim.GetBattleField();
		if (!Field.IsValidGrid())
		{
			return;
		}

		// Select active side flow field (defaults to LeftToRight, switches to RightToLeft if inspecting a Right-side squad)
		bool bUseRightToLeft = false;
		const FWSFSquadId SelectedSquadId = BattlePC->GetSelectedSquadId();
		if (SelectedSquadId.IsValid())
		{
			for (const FWSFSquadRuntime& Squad : Sim.GetSquads())
			{
				if (Squad.SquadId == SelectedSquadId && Squad.FactionId == Sim.GetRightFactionId())
				{
					bUseRightToLeft = true;
					break;
				}
			}
		}

		const FWSFFlowField25D& FlowField = bUseRightToLeft ? Sim.GetRightToLeftFlowField() : Sim.GetLeftToRightFlowField();
		const bool bFlowValid = FlowField.IsValidForField(Field);

		float MaxReachableCost = 1.0f;
		if (bFlowValid)
		{
			for (float Cost : FlowField.IntegrationCost)
			{
				if (Cost < (FWSFFlowField25D::UnreachableCost * 0.5f))
				{
					MaxReachableCost = FMath::Max(MaxReachableCost, Cost);
				}
			}
		}

		const float ScreenW = static_cast<float>(Canvas->SizeX);
		const float ScreenH = static_cast<float>(Canvas->SizeY);
		const float HalfCell = Field.CellSize * 0.46f;
		const float ArrowHalfLen = Field.CellSize * 0.62f;

		for (int32 Cy = 0; Cy < Field.GridHeight; ++Cy)
		{
			for (int32 Cx = 0; Cx < Field.GridWidth; ++Cx)
			{
				const FWSFBattleCell& Cell = Field.GetCell(Cx, Cy);
				const FWSFCellElementState& CellElem = Sim.GetCellElement(Cx, Cy);
				const bool bCellBlocked = Sim.IsCellBlockedForGround(Cx, Cy);
				const float CellSlope = Field.SampleSlopeGradient(Field.CellToWorldCenter(Cx, Cy)).Size();
				const bool bIsWalkableSlope = !bCellBlocked && (CellSlope > 0.35f && CellSlope <= 1.50f);
				const bool bDrawCellOutline = bIsWalkableSlope || bCellBlocked;
				const bool bSampleFlowArrow = bFlowValid && ((Cx & 1) == 0) && ((Cy & 1) == 0);

				if (!bDrawCellOutline && !bSampleFlowArrow)
				{
					continue;
				}

				const FVector2f Center2D = Field.CellToWorldCenter(Cx, Cy);
				const float SurfaceZ = Cell.BaseHeight + Sim.GetEnvironmentSimulator().GetWaterDepth(Field, Cx, Cy) + 18.0f;

				FVector2D CenterScreen;
				if (!ProjectToCanvas(Canvas, FVector(Center2D.X, Center2D.Y, SurfaceZ), CenterScreen)
					|| !IsWithinViewportMargin(CenterScreen, ScreenW, ScreenH, 110.0f))
				{
					continue;
				}

				// 1. Walkable Slope (Green) and Blocked / WaterDam (Red) Cell Outlines
				if (bDrawCellOutline)
				{
					FLinearColor OutlineColor(0.96f, 0.16f, 0.14f, 0.84f);
					float OutlineThickness = 1.7f;
					float OutlineZ = SurfaceZ;

					if (bIsWalkableSlope)
					{
						OutlineColor = FLinearColor(0.16f, 0.96f, 0.38f, 0.86f);
						OutlineThickness = 1.9f;
					}
					else if (CellElem.bWaterDamBarrier != 0)
					{
						OutlineColor = FLinearColor(1.00f, 0.28f, 0.08f, 0.94f);
						OutlineThickness = 2.3f;
						OutlineZ = Cell.BaseHeight + 175.0f;
					}
					else if (CellElem.bHydraulicWall != 0)
					{
						OutlineZ = Cell.BaseHeight + 190.0f;
					}
					else if (bCellBlocked)
					{
						OutlineZ = Cell.BaseHeight + 120.0f;
					}

					const FVector C0(Center2D.X - HalfCell, Center2D.Y - HalfCell, OutlineZ);
					const FVector C1(Center2D.X + HalfCell, Center2D.Y - HalfCell, OutlineZ);
					const FVector C2(Center2D.X + HalfCell, Center2D.Y + HalfCell, OutlineZ);
					const FVector C3(Center2D.X - HalfCell, Center2D.Y + HalfCell, OutlineZ);

					DrawLine3D(Canvas, C0, C1, OutlineColor, OutlineThickness);
					DrawLine3D(Canvas, C1, C2, OutlineColor, OutlineThickness);
					DrawLine3D(Canvas, C2, C3, OutlineColor, OutlineThickness);
					DrawLine3D(Canvas, C3, C0, OutlineColor, OutlineThickness);
				}

				// 2. Strided 2.5D Flow-Field Directional Arrows colored by Integration Cost
				if (bSampleFlowArrow && FlowField.IsCellReachable(Cx, Cy))
				{
					const FVector2f FlowVec = FlowField.GetCellFlowVector(Cx, Cy);
					if (FlowVec.SizeSquared() > 0.01f)
					{
						const float CostNorm = FlowField.GetCellIntegrationCost(Cx, Cy) / MaxReachableCost;
						const FLinearColor ArrowColor = EvaluateFlowCostHeatmapColor(CostNorm);

						const FVector2f Tail2D = Center2D - FlowVec * (ArrowHalfLen * 0.45f);
						const FVector2f Tip2D = Center2D + FlowVec * (ArrowHalfLen * 0.85f);
						const float TailZ = Sim.SampleSurfaceHeight(Tail2D) + 20.0f;
						const float TipZ = Sim.SampleSurfaceHeight(Tip2D) + 20.0f;

						DrawArrow3D(
							Canvas,
							FVector(Tail2D.X, Tail2D.Y, TailZ),
							FVector(Tip2D.X, Tip2D.Y, TipZ),
							ArrowColor,
							1.6f,
							Field.CellSize * 0.28f);
					}
				}
			}
		}
	}

	// ========================================================================
	// Layer F4: Dual-Track 3D Ballistics, Target Engagement Lines & 3D AttackRange
	// ========================================================================
	static void DrawLayerF4_BallisticsAndSight(
		UCanvas* Canvas,
		const AWSFBattlePlayerController* BattlePC,
		const FWSFBattleSimulation& Sim,
		float InterpAlpha)
	{
		const FWSFBattleField25D& Field = Sim.GetBattleField();
		const FWSFUnitSoA& Units = Sim.GetUnits();
		const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();
		const FWSFSquadId SelectedSquadId = BattlePC->GetSelectedSquadId();
		const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
		const bool bValidGrid = Field.IsValidGrid();

		// 1. Live Dual-Track 3D Projectiles (Cyan = DirectFlat, Warm Gold = ParabolicArc)
		for (const FWSFProjectileInstance& Proj : Sim.GetProjectiles())
		{
			if (!Proj.bActive)
			{
				continue;
			}

			const FVector3f Interp3f = FMath::Lerp(Proj.PrevPos3D, Proj.Pos3D, InterpAlpha);
			const FVector Curr3D(Interp3f.X, Interp3f.Y, Interp3f.Z);
			const FVector Vel3D(Proj.Vel3D.X, Proj.Vel3D.Y, Proj.Vel3D.Z);

			const bool bDirectFlat = (Proj.TrajectoryType == EWSFProjectileTrajectory::DirectFlat);
			const FLinearColor ProjColor = bDirectFlat
				? FLinearColor(0.18f, 0.95f, 1.00f, 0.96f)  // Cyan: DirectFlat bolt/gun
				: FLinearColor(1.00f, 0.78f, 0.18f, 0.96f); // Warm Gold: ParabolicArc arrow/boulder

			const FVector TrailTail3D = FVector(Proj.PrevPos3D.X, Proj.PrevPos3D.Y, Proj.PrevPos3D.Z) - Vel3D * 0.045;
			const FVector VelTip3D = Curr3D + Vel3D * 0.095;

			DrawLine3D(Canvas, TrailTail3D, Curr3D, ProjColor * FLinearColor(1.0f, 1.0f, 1.0f, 0.72f), 2.0f);
			DrawArrow3D(Canvas, Curr3D, VelTip3D, ProjColor, 2.3f, 28.0f);

			if (Proj.SplashRadius >= 60.0f && bValidGrid)
			{
				const float GroundZ = Sim.SampleSurfaceHeight(FVector2f(Interp3f.X, Interp3f.Y)) + 10.0f;
				DrawLine3D(
					Canvas,
					Curr3D,
					FVector(Curr3D.X, Curr3D.Y, GroundZ),
					FLinearColor(1.0f, 0.52f, 0.16f, 0.48f),
					1.2f);
			}
		}

		// 2. Engaged Unit -> LastTargetUnitIndex Combat Sightlines
		const int32 SightlineStride = (Units.NumUnits > 850) ? 3 : 1;
		for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
		{
			if (Units.bAlive[UnitIdx] == 0 || !Units.LastTargetUnitIndex.IsValidIndex(UnitIdx))
			{
				continue;
			}

			const int32 TargetIdx = Units.LastTargetUnitIndex[UnitIdx];
			if (TargetIdx < 0 || TargetIdx >= Units.NumUnits || Units.bAlive[TargetIdx] == 0)
			{
				continue;
			}

			const bool bIsHero = (Units.bIsHero[UnitIdx] != 0);
			const int32 SquadIdx = Units.SquadIndex[UnitIdx];
			const bool bInSelectedSquad = Squads.IsValidIndex(SquadIdx) && (Squads[SquadIdx].SquadId == SelectedSquadId);

			if (!bIsHero && !bInSelectedSquad && SightlineStride > 1 && (UnitIdx % SightlineStride) != 0)
			{
				continue;
			}

			const FVector2f From2D = Units.GetInterpolatedPos2D(UnitIdx, InterpAlpha);
			const FVector2f To2D = Units.GetInterpolatedPos2D(TargetIdx, InterpAlpha);

			const float MaxDisplayRange = FMath::Max(Units.AttackRange[UnitIdx] * 1.45f, 360.0f);
			if (FVector2f::DistSquared(From2D, To2D) > FMath::Square(MaxDisplayRange))
			{
				continue;
			}

			const float FromZ = (bValidGrid ? Sim.SampleSurfaceHeight(From2D) : 0.0f) + (bIsHero ? 160.0f : 96.0f);
			const float ToZ = (bValidGrid ? Sim.SampleSurfaceHeight(To2D) : 0.0f) + 96.0f;

			const bool bIsLeft = (Units.FactionId[UnitIdx] == LeftFaction);
			const FLinearColor SightColor = (bIsHero || bInSelectedSquad)
				? FLinearColor(1.0f, 0.86f, 0.25f, 0.85f)
				: (bIsLeft ? FLinearColor(0.26f, 0.76f, 1.0f, 0.42f) : FLinearColor(1.0f, 0.30f, 0.22f, 0.42f));

			DrawLine3D(
				Canvas,
				FVector(From2D.X, From2D.Y, FromZ),
				FVector(To2D.X, To2D.Y, ToZ),
				SightColor,
				(bIsHero || bInSelectedSquad) ? 1.9f : 1.1f);
		}

		// 3. Selected Squad's Effective 3D AttackRange Ring (including SC2 High-Ground Cliff Elevation Bonus!)
		if (SelectedSquadId.IsValid())
		{
			for (const FWSFSquadRuntime& Squad : Squads)
			{
				if (Squad.SquadId != SelectedSquadId || Squad.AliveCount <= 0)
				{
					continue;
				}

				float BaseRange = 0.0f;
				int32 SampledMembers = 0;
				for (int32 MemberIdx : Squad.MemberUnitIndices)
				{
					if (MemberIdx >= 0 && MemberIdx < Units.NumUnits && Units.bAlive[MemberIdx] != 0)
					{
						BaseRange += Units.AttackRange[MemberIdx];
						++SampledMembers;
					}
				}
				if (SampledMembers > 0)
				{
					BaseRange /= static_cast<float>(SampledMembers);
				}

				if (BaseRange > 20.0f)
				{
					float ElevBonusTiers = 0.0f;
					if (bValidGrid)
					{
						const float AnchorHeight = Field.SampleGroundHeight(Squad.AnchorPos2D);
						ElevBonusTiers = FMath::Clamp(AnchorHeight / 200.0f, 0.0f, 3.0f);
					}

					const float HighGroundBonusPerCliff = Sim.GetRuleConfig()
						? Sim.GetRuleConfig()->HighGroundRangeBonusPerCliff
						: 0.15f;
					const float EffectiveRange3D = BaseRange * (1.0f + ElevBonusTiers * HighGroundBonusPerCliff);

					const FLinearColor RangeRingColor = (Squad.TrajectoryType == EWSFProjectileTrajectory::DirectFlat)
						? FLinearColor(0.20f, 0.95f, 1.00f, 0.92f)
						: ((Squad.TrajectoryType == EWSFProjectileTrajectory::ParabolicArc)
							? FLinearColor(1.00f, 0.80f, 0.22f, 0.92f)
							: FLinearColor(0.45f, 0.96f, 0.55f, 0.82f));

					DrawTerrainCircle3D(
						Canvas,
						Sim,
						Squad.AnchorPos2D,
						EffectiveRange3D,
						24.0f,
						RangeRingColor,
						2.5f,
						GCircleLUT.Ring36,
						FPrecomputedUnitCircle::LargeRingSegs);

					if (ElevBonusTiers > 0.05f && EffectiveRange3D > BaseRange + 10.0f)
					{
						DrawTerrainCircle3D(
							Canvas,
							Sim,
							Squad.AnchorPos2D,
							BaseRange,
							20.0f,
							RangeRingColor * FLinearColor(1.0f, 1.0f, 1.0f, 0.38f),
							1.3f,
							GCircleLUT.Ring36,
							FPrecomputedUnitCircle::LargeRingSegs);
					}
				}
				break;
			}
		}
	}

	// ========================================================================
	// Layer F5: Night Illumination Radius Rings & Player Night-Vision Boundaries
	// ========================================================================
	static void DrawLayerF5_NightIllumination(
		UCanvas* Canvas,
		const AWSFBattlePlayerController* BattlePC,
		const FWSFBattleSimulation& Sim,
		float InterpAlpha)
	{
		const FWSFBattleField25D& Field = Sim.GetBattleField();
		const FWSFBattleEnvironmentState& Env = Sim.GetEnvironment();
		const FWSFUnitSoA& Units = Sim.GetUnits();
		const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();
		const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
		const FWSFSquadId SelectedSquadId = BattlePC->GetSelectedSquadId();

		const float CellSize = Field.IsValidGrid() ? Field.CellSize : 100.0f;
		const float IlluminationRadius = 6.0f * CellSize;

		const FLinearColor BrazierAmber(1.00f, 0.62f, 0.12f, 0.92f);
		const FLinearColor FireGlowAmber(1.00f, 0.48f, 0.10f, 0.72f);
		const FLinearColor TorchSquadAmber(1.00f, 0.76f, 0.26f, 0.84f);
		const FLinearColor NightVisionBlue(0.24f, 0.74f, 1.00f, 0.90f);

		// 1. Static LightSource Braziers + Clustered Active bEmitsLight Burning Cells
		if (Field.IsValidGrid())
		{
			for (int32 Cy = 0; Cy < Field.GridHeight; ++Cy)
			{
				for (int32 Cx = 0; Cx < Field.GridWidth; ++Cx)
				{
					const FWSFBattleCell& Cell = Field.GetCell(Cx, Cy);
					const FWSFCellElementState& CellElem = Sim.GetCellElement(Cx, Cy);
					if (CellElem.bStaticLightSource != 0)
					{
						const FVector2f BrazierPos = Field.CellToWorldCenter(Cx, Cy);
						DrawTerrainCircle3D(
							Canvas,
							Sim,
							BrazierPos,
							IlluminationRadius,
							24.0f,
							BrazierAmber,
							2.4f,
							GCircleLUT.Ring36,
							FPrecomputedUnitCircle::LargeRingSegs);
						DrawFlatCircle3D(
							Canvas,
							BrazierPos,
							Cell.BaseHeight + Sim.GetEnvironmentSimulator().GetWaterDepth(Field, Cx, Cy) + 26.0f,
							45.0f,
							BrazierAmber,
							2.2f,
							GCircleLUT.Unit12,
							FPrecomputedUnitCircle::FastUnitSegs);
					}
				}
			}

			// Cluster burning light-emitting cells on 3x3 blocks so large wildfires stay crisp & >90 FPS
			constexpr int32 ClusterSize = 3;
			int32 DrawnFireClusters = 0;
			for (int32 BlockY = 0; BlockY < Field.GridHeight && DrawnFireClusters < 56; BlockY += ClusterSize)
			{
				for (int32 BlockX = 0; BlockX < Field.GridWidth && DrawnFireClusters < 56; BlockX += ClusterSize)
				{
					FVector2f EmittingCentroid = FVector2f::ZeroVector;
					int32 EmittingCount = 0;

					const int32 EndY = FMath::Min(Field.GridHeight, BlockY + ClusterSize);
					const int32 EndX = FMath::Min(Field.GridWidth, BlockX + ClusterSize);
					for (int32 Cy = BlockY; Cy < EndY; ++Cy)
					{
						for (int32 Cx = BlockX; Cx < EndX; ++Cx)
						{
							const FWSFCellElementState& CellElem = Sim.GetCellElement(Cx, Cy);
							const bool bFire = CellElem.HasActiveElement()
								&& CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire);
							if (CellElem.bStaticLightSource == 0
								&& (CellElem.bEmitsLight || bFire))
							{
								EmittingCentroid += Field.CellToWorldCenter(Cx, Cy);
								++EmittingCount;
							}
						}
					}

					if (EmittingCount > 0)
					{
						EmittingCentroid /= static_cast<float>(EmittingCount);
						DrawTerrainCircle3D(
							Canvas,
							Sim,
							EmittingCentroid,
							IlluminationRadius,
							20.0f,
							FireGlowAmber,
							1.7f,
							GCircleLUT.Ring24,
							FPrecomputedUnitCircle::MedRingSegs);
						++DrawnFireClusters;
					}
				}
			}
		}

		// 2. Hero Torchlight Pools
		for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
		{
			if (Units.bAlive[UnitIdx] != 0 && Units.bIsHero[UnitIdx] != 0)
			{
				const FVector2f HeroPos = Units.GetInterpolatedPos2D(UnitIdx, InterpAlpha);
				DrawTerrainCircle3D(
					Canvas,
					Sim,
					HeroPos,
					IlluminationRadius,
					22.0f,
					TorchSquadAmber,
					2.0f,
					GCircleLUT.Ring24,
					FPrecomputedUnitCircle::MedRingSegs);
			}
		}

		// 3. Torch-Bearing Squad Centers & Cool Blue Player Night-Vision Rings
		for (const FWSFSquadRuntime& Squad : Squads)
		{
			if (Squad.AliveCount <= 0)
			{
				continue;
			}

			FVector2f TorchSum = FVector2f::ZeroVector;
			int32 TorchBearerCount = 0;
			for (int32 MemberIdx : Squad.MemberUnitIndices)
			{
				if (MemberIdx >= 0
					&& MemberIdx < Units.NumUnits
					&& Units.bAlive[MemberIdx] != 0
					&& Units.bCarriesTorch[MemberIdx] != 0)
				{
					TorchSum += Units.GetInterpolatedPos2D(MemberIdx, InterpAlpha);
					++TorchBearerCount;
				}
			}

			if (TorchBearerCount > 0)
			{
				const FVector2f TorchCenter = TorchSum / static_cast<float>(TorchBearerCount);
				DrawTerrainCircle3D(
					Canvas,
					Sim,
					TorchCenter,
					IlluminationRadius,
					20.0f,
					TorchSquadAmber,
					1.8f,
					GCircleLUT.Ring24,
					FPrecomputedUnitCircle::MedRingSegs);
			}

			// Cool blue NightVisionRadius * GlobalVisionMultiplier ring around player squads
			if (Squad.FactionId == LeftFaction)
			{
				const float EffectiveVisionRadius = FMath::Max(120.0f, Squad.NightVisionRadius * Env.GlobalVisionMultiplier);
				const bool bIsSelected = (Squad.SquadId == SelectedSquadId);
				DrawTerrainCircle3D(
					Canvas,
					Sim,
					Squad.AnchorPos2D,
					EffectiveVisionRadius,
					26.0f,
					bIsSelected ? FLinearColor(0.38f, 0.86f, 1.0f, 0.96f) : NightVisionBlue,
					bIsSelected ? 2.6f : 1.8f,
					GCircleLUT.Ring36,
					FPrecomputedUnitCircle::LargeRingSegs);
			}
		}
	}

	static void DrawActiveLayersLegendBadge(UCanvas* Canvas, uint8 ActiveMask)
	{
		FString ActiveList = TEXT("【透视调试层】");
		if (ActiveMask & static_cast<uint8>(EWSFBattleDebugLayerFlags::F1_CollisionAndMass))   { ActiveList += TEXT(" [F1:碰撞/驻定质量]"); }
		if (ActiveMask & static_cast<uint8>(EWSFBattleDebugLayerFlags::F2_FormationAndSlots))  { ActiveList += TEXT(" [F2:阵型槽位牵引]"); }
		if (ActiveMask & static_cast<uint8>(EWSFBattleDebugLayerFlags::F3_FlowFieldAndCliffs)) { ActiveList += TEXT(" [F3:2.5D流场/斜坡]"); }
		if (ActiveMask & static_cast<uint8>(EWSFBattleDebugLayerFlags::F4_BallisticsAndSight)) { ActiveList += TEXT(" [F4:双轨弹道/索敌]"); }
		if (ActiveMask & static_cast<uint8>(EWSFBattleDebugLayerFlags::F5_NightIllumination))  { ActiveList += TEXT(" [F5:夜战火光视野]"); }

		FCanvasTileItem BgTile(
			FVector2D(14.0f, 54.0f),
			FVector2D(FMath::Min(static_cast<float>(ActiveList.Len()) * 11.5f + 22.0f, 680.0f), 24.0f),
			FLinearColor(0.02f, 0.03f, 0.05f, 0.82f));
		BgTile.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(BgTile);

		DrawDebugText(Canvas, ActiveList, FVector2D(22.0f, 58.0f), 9, FLinearColor(0.45f, 1.0f, 0.65f, 1.0f));
	}
}

void FWSFBattleVisualDebugger::DrawActiveLayers(
	UCanvas* Canvas,
	const AWSFBattlePlayerController* BattlePC,
	const FWSFBattleSimulation& Sim,
	float InterpAlpha)
{
	if (!Canvas || !BattlePC)
	{
		return;
	}

	const uint8 ActiveMask = BattlePC->GetActiveDebugLayerMask();
	if (ActiveMask == 0)
	{
		return;
	}

	using namespace WSFVisualDebugInternal;

	const float ClampedAlpha = FMath::Clamp(InterpAlpha, 0.0f, 1.0f);
	const float PulseAlpha = 0.5f + 0.5f * FMath::Sin(static_cast<float>(FApp::GetCurrentTime()) * 9.5f);

	if (BattlePC->IsDebugLayerEnabled(EWSFBattleDebugLayerFlags::F3_FlowFieldAndCliffs))
	{
		DrawLayerF3_FlowFieldAndCliffs(Canvas, BattlePC, Sim);
	}
	if (BattlePC->IsDebugLayerEnabled(EWSFBattleDebugLayerFlags::F5_NightIllumination))
	{
		DrawLayerF5_NightIllumination(Canvas, BattlePC, Sim, ClampedAlpha);
	}
	if (BattlePC->IsDebugLayerEnabled(EWSFBattleDebugLayerFlags::F2_FormationAndSlots))
	{
		DrawLayerF2_FormationAndSlots(Canvas, BattlePC, Sim, ClampedAlpha);
	}
	if (BattlePC->IsDebugLayerEnabled(EWSFBattleDebugLayerFlags::F1_CollisionAndMass))
	{
		DrawLayerF1_CollisionAndMass(Canvas, BattlePC, Sim, ClampedAlpha, PulseAlpha);
	}
	if (BattlePC->IsDebugLayerEnabled(EWSFBattleDebugLayerFlags::F4_BallisticsAndSight))
	{
		DrawLayerF4_BallisticsAndSight(Canvas, BattlePC, Sim, ClampedAlpha);
	}

	DrawActiveLayersLegendBadge(Canvas, ActiveMask);
}
