// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

#include "Elements/WSFElementReactionMatrix.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Internationalization/Internationalization.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Weather/WSFWeatherSystem.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


bool FWSFBattleSimulation::CanCastHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex, FString* OutFailReason) const
{
	auto SetReason = [OutFailReason](const TCHAR* Msg)
	{
		if (OutFailReason != nullptr)
		{
			*OutFailReason = Msg;
		}
		return false;
	};

	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::CombatActive)
	{
		return SetReason(TEXT("Skills can only be cast during PreBattleDeployment or CombatActive."));
	}

	const FWSFHeroBattleRuntime* FoundHero = nullptr;
	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.HeroId == HeroId)
		{
			FoundHero = &Hero;
			break;
		}
	}
	if (FoundHero == nullptr)
	{
		return SetReason(TEXT("Hero not found in active battle."));
	}

	if (!Units.bAlive.IsValidIndex(FoundHero->UnitSoAIndex) || !Units.bAlive[FoundHero->UnitSoAIndex])
	{
		return SetReason(TEXT("Hero has fallen in battle."));
	}

	if (!FoundHero->Skills.IsValidIndex(SkillSlotIndex) || FoundHero->Skills[SkillSlotIndex] == nullptr)
	{
		return SetReason(TEXT("Invalid skill slot index."));
	}

	const UWSFSkillDataAsset* Skill = FoundHero->Skills[SkillSlotIndex];

	// Evaluate phase permission combining RuleConfig policy and Skill asset phase/category tags
	bool bPhasePermitted = true;
	if (ActiveRuleConfig != nullptr && Skill->SkillCategoryTag.IsValid())
	{
		const FGameplayTagContainer& ConfiguredContainer = (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
			? ActiveRuleConfig->PreBattleAllowedSkillCategories
			: ActiveRuleConfig->CombatAllowedSkillCategories;

		if (!ConfiguredContainer.IsEmpty())
		{
			bPhasePermitted = ActiveRuleConfig->IsSkillCategoryAllowedInPhase(CurrentPhase, Skill->SkillCategoryTag);
		}
	}

	if (bPhasePermitted && !Skill->AllowedPhaseTags.IsEmpty())
	{
		bool bMatchedPhaseTag = false;
		for (const FGameplayTag& AllowedTag : Skill->AllowedPhaseTags)
		{
			if (WSFBattleSimInternal::DoesPhaseTagMatchBattlePhase(AllowedTag, CurrentPhase))
			{
				bMatchedPhaseTag = true;
				break;
			}
		}
		bPhasePermitted = bMatchedPhaseTag;
	}
	else if (bPhasePermitted
		&& CurrentPhase == EWSFBattlePhase::PreBattleDeployment
		&& (ActiveRuleConfig == nullptr || ActiveRuleConfig->PreBattleAllowedSkillCategories.IsEmpty()))
	{
		// When using an unconfigured default RuleConfig during PreBattleDeployment, allow Advisor Stratagems
		// and environment-setup skills while holding combat-only HeroActive skills for CombatActive.
		if (Skill->SkillCategoryTag.IsValid())
		{
			const bool bIsStratagem = WSFBattleSimInternal::IsAdvisorStratagemSkillCategory(Skill->SkillCategoryTag);
			const bool bIsHeroCombatOnly = WSFBattleSimInternal::IsHeroActiveCombatSkillCategory(Skill->SkillCategoryTag);
			if (bIsHeroCombatOnly && !bIsStratagem)
			{
				bPhasePermitted = false;
			}
		}
		else if (Skill->RageCost > KINDA_SMALL_NUMBER || (Skill->EnvironmentTrack.IsEmpty() && !Skill->HitboxTrack.IsEmpty()))
		{
			bPhasePermitted = false;
		}
	}

	if (!bPhasePermitted)
	{
		return SetReason(TEXT("Skill is not permitted in the current battle phase."));
	}

	const int32 UsesSoFar = FoundHero->SkillUsesCount.IsValidIndex(SkillSlotIndex) ? FoundHero->SkillUsesCount[SkillSlotIndex] : 0;
	if (Skill->MaxUsesPerBattle > 0 && UsesSoFar >= Skill->MaxUsesPerBattle)
	{
		return SetReason(TEXT("Maximum uses per battle reached for this skill."));
	}

	const float RemainingCD = FoundHero->SkillCooldownRemaining.IsValidIndex(SkillSlotIndex) ? FoundHero->SkillCooldownRemaining[SkillSlotIndex] : 0.0f;
	if (RemainingCD > KINDA_SMALL_NUMBER)
	{
		return SetReason(TEXT("Skill is on cooldown."));
	}

	if (FoundHero->CurrentMana + KINDA_SMALL_NUMBER < Skill->ManaCost)
	{
		return SetReason(TEXT("Insufficient Mana."));
	}

	if (FoundHero->CurrentRage + KINDA_SMALL_NUMBER < Skill->RageCost)
	{
		return SetReason(TEXT("Insufficient Rage."));
	}

	return true;
}

bool FWSFBattleSimulation::TryCastHeroSkill(
	FWSFHeroId HeroId,
	int32 SkillSlotIndex,
	FVector2f TargetWorldPos2D,
	FString* OutFailReason)
{
	if (!CanCastHeroSkill(HeroId, SkillSlotIndex, OutFailReason))
	{
		return false;
	}

	int32 HeroRuntimeIdx = INDEX_NONE;
	for (int32 Idx = 0; Idx < Heroes.Num(); ++Idx)
	{
		if (Heroes[Idx].HeroId == HeroId)
		{
			HeroRuntimeIdx = Idx;
			break;
		}
	}
	if (HeroRuntimeIdx == INDEX_NONE)
	{
		return false;
	}

	FWSFHeroBattleRuntime& Hero = Heroes[HeroRuntimeIdx];
	if (Hero.SkillCooldownRemaining.Num() < Hero.Skills.Num())
	{
		Hero.SkillCooldownRemaining.SetNumZeroed(Hero.Skills.Num());
	}
	if (Hero.SkillUsesCount.Num() < Hero.Skills.Num())
	{
		Hero.SkillUsesCount.SetNumZeroed(Hero.Skills.Num());
	}

	const UWSFSkillDataAsset* Skill = Hero.Skills[SkillSlotIndex];
	Hero.CurrentMana = FMath::Max(0.0f, Hero.CurrentMana - Skill->ManaCost);
	Hero.CurrentRage = FMath::Max(0.0f, Hero.CurrentRage - Skill->RageCost);
	Hero.SkillCooldownRemaining[SkillSlotIndex] = Skill->CooldownSeconds;
	Hero.SkillUsesCount[SkillSlotIndex] += 1;

	const int32 CasterUnitIdx = Hero.UnitSoAIndex;
	const FVector2f OriginPos = Units.Pos2D[CasterUnitIdx];

	FVector2f ClampedTarget = TargetWorldPos2D;
	if (!Skill->bInfiniteCastRange)
	{
		if (Skill->CastRange > KINDA_SMALL_NUMBER)
		{
			const FVector2f Delta = TargetWorldPos2D - OriginPos;
			const float DistSq = Delta.SizeSquared();
			if (DistSq > (Skill->CastRange * Skill->CastRange))
			{
				ClampedTarget = OriginPos + (Delta / FMath::Sqrt(DistSq)) * Skill->CastRange;
			}
		}
		else
		{
			ClampedTarget = OriginPos;
		}
	}

	FVector2f AimDir = ClampedTarget - OriginPos;
	if (AimDir.SizeSquared() > KINDA_SMALL_NUMBER)
	{
		AimDir.Normalize();
		Units.FacingRad[CasterUnitIdx] = WSFFloatMath::Atan2Rad(AimDir.Y, AimDir.X);
	}
	else
	{
		float SinFace = 0.0f;
		float CosFace = 1.0f;
		WSFFloatMath::SinCosRad(Units.FacingRad[CasterUnitIdx], SinFace, CosFace);
		AimDir = FVector2f(CosFace, SinFace);
	}
	Units.AnimState[CasterUnitIdx] = EWSFUnitAnimState::Attack;

	const FText SkillLabel = Skill->DisplayName.IsEmpty() ? FText::FromString(TEXT("Stratagem")) : Skill->DisplayName;
	AnnounceBanner(FText::Format(NSLOCTEXT("WSFBattle", "HeroCastCallout", "{0}: {1}!"), Hero.DisplayName, SkillLabel), 2.8f);

	FWSFActiveSkillExecution Exec;
	Exec.SkillAsset = Skill;
	Exec.CasterHeroRuntimeIndex = HeroRuntimeIdx;
	Exec.CasterFactionId = Hero.FactionId;
	Exec.OriginPos2D = OriginPos;
	Exec.TargetPos2D = ClampedTarget;
	Exec.AimDir2D = AimDir;
	Exec.PrevTimeSeconds = -0.001f;
	Exec.ElapsedTimeSeconds = 0.0f;
	Exec.bFinished = false;

	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
	{
		// Execute Pre-Battle Stratagems immediately so wind shifts, oil spills, frozen rivers, or barricades appear right away
		ActiveSkills.Add(Exec);
		StepActiveSkillTimelines(FMath::Max(1.0f, Skill->TotalDuration + 0.1f));
	}
	else
	{
		// Fire t=0 keys immediately and queue timeline for subsequent fixed steps
		const int32 ExecIdx = ActiveSkills.Add(Exec);
		FWSFActiveSkillExecution& QueuedExec = ActiveSkills[ExecIdx];

		for (const FWSFSkillFeelTrackKey& FeelKey : Skill->FeelTrack)
		{
			if (FeelKey.TimeSeconds > QueuedExec.PrevTimeSeconds && FeelKey.TimeSeconds <= 0.0f)
			{
				FeelFeedback.HitStopRemainingSeconds = FMath::Max(FeelFeedback.HitStopRemainingSeconds, FeelKey.HitStopDuration);
				FeelFeedback.EnvironmentDimmingWeight = FMath::Max(FeelFeedback.EnvironmentDimmingWeight, FeelKey.EnvironmentDimmingWeight);
				FeelFeedback.CameraZoomDelta = FeelKey.CameraZoomDelta;
				FeelFeedback.CameraShakeIntensity = FMath::Max(FeelFeedback.CameraShakeIntensity, FeelKey.ShakeIntensity);
			}
		}
		for (const FWSFSkillEnvironmentTrackKey& EnvKey : Skill->EnvironmentTrack)
		{
			if (EnvKey.TimeSeconds > QueuedExec.PrevTimeSeconds && EnvKey.TimeSeconds <= 0.0f)
			{
				ExecuteSkillEnvironmentKey(QueuedExec, EnvKey);
			}
		}
		for (const FWSFSkillHitboxTrackKey& HitKey : Skill->HitboxTrack)
		{
			if (HitKey.TimeSeconds > QueuedExec.PrevTimeSeconds && HitKey.TimeSeconds <= 0.0f)
			{
				ExecuteSkillHitboxKey(QueuedExec, HitKey);
			}
		}

		QueuedExec.PrevTimeSeconds = 0.0f;
		if (Skill->TotalDuration <= 0.0f)
		{
			QueuedExec.bFinished = true;
		}
	}

	return true;
}

void FWSFBattleSimulation::StepActiveSkillTimelines(float FixedDt)
{
	if (ActiveSkills.IsEmpty())
	{
		return;
	}

	for (FWSFActiveSkillExecution& Exec : ActiveSkills)
	{
		if (Exec.bFinished || Exec.SkillAsset == nullptr)
		{
			Exec.bFinished = true;
			continue;
		}

		// Keep caster origin updated for melee cone/cleave skills if caster is alive
		if (Heroes.IsValidIndex(Exec.CasterHeroRuntimeIndex))
		{
			const int32 CasterUnitIdx = Heroes[Exec.CasterHeroRuntimeIndex].UnitSoAIndex;
			if (Units.bAlive.IsValidIndex(CasterUnitIdx) && Units.bAlive[CasterUnitIdx])
			{
				Exec.OriginPos2D = Units.Pos2D[CasterUnitIdx];
			}
		}

		const float WindowStart = Exec.PrevTimeSeconds;
		Exec.ElapsedTimeSeconds += FixedDt;
		const float WindowEnd = Exec.ElapsedTimeSeconds;

		const UWSFSkillDataAsset* Skill = Exec.SkillAsset;

		for (const FWSFSkillFeelTrackKey& FeelKey : Skill->FeelTrack)
		{
			if (FeelKey.TimeSeconds > WindowStart && FeelKey.TimeSeconds <= WindowEnd)
			{
				FeelFeedback.HitStopRemainingSeconds = FMath::Max(FeelFeedback.HitStopRemainingSeconds, FeelKey.HitStopDuration);
				FeelFeedback.EnvironmentDimmingWeight = FMath::Max(FeelFeedback.EnvironmentDimmingWeight, FeelKey.EnvironmentDimmingWeight);
				FeelFeedback.CameraZoomDelta = FeelKey.CameraZoomDelta;
				FeelFeedback.CameraShakeIntensity = FMath::Max(FeelFeedback.CameraShakeIntensity, FeelKey.ShakeIntensity);
			}
		}

		for (const FWSFSkillEnvironmentTrackKey& EnvKey : Skill->EnvironmentTrack)
		{
			if (EnvKey.TimeSeconds > WindowStart && EnvKey.TimeSeconds <= WindowEnd)
			{
				ExecuteSkillEnvironmentKey(Exec, EnvKey);
			}
		}

		for (const FWSFSkillHitboxTrackKey& HitKey : Skill->HitboxTrack)
		{
			if (HitKey.TimeSeconds > WindowStart && HitKey.TimeSeconds <= WindowEnd)
			{
				ExecuteSkillHitboxKey(Exec, HitKey);
			}
		}

		Exec.PrevTimeSeconds = WindowEnd;
		if (Exec.ElapsedTimeSeconds >= Skill->TotalDuration)
		{
			Exec.bFinished = true;
		}
	}

	ActiveSkills.RemoveAllSwap([](const FWSFActiveSkillExecution& Item)
	{
		return Item.bFinished;
	}, EAllowShrinking::No);
}

void FWSFBattleSimulation::ExecuteSkillHitboxKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillHitboxTrackKey& Key)
{
	const FVector2f Forward = Exec.AimDir2D.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : Exec.AimDir2D.GetSafeNormal();
	const FVector2f Right(-Forward.Y, Forward.X);
	const FVector2f WorldOffset = Forward * Key.LocalOffset2D.X + Right * Key.LocalOffset2D.Y;

	const FVector2f BaseAnchor = (Key.Shape == EWSFSkillShape25D::SectorCone)
		? Exec.OriginPos2D
		: Exec.TargetPos2D;
	const FVector2f ShapeCenter = BaseAnchor + WorldOffset;

	float ScaledDamage = Key.BaseDamage;
	if (Key.ScalingAttributeTag.IsValid() && Heroes.IsValidIndex(Exec.CasterHeroRuntimeIndex))
	{
		const float AttrVal = Heroes[Exec.CasterHeroRuntimeIndex].EvaluatedAttributes.GetBaseValue(Key.ScalingAttributeTag, 0.0f);
		ScaledDamage += AttrVal * Key.ScalingCoefficient;
	}
	ScaledDamage = FMath::Max(0.0f, ScaledDamage);

	const uint8 ElementIdx = FWSFElementalSurfaceSolver::ResolveElementTagToIndex(Key.ElementTagToApply);
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 24.0f;

	TMap<int32, int32> HitCountBySquad;

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx] || Units.FactionId[UnitIdx] == Exec.CasterFactionId)
		{
			continue;
		}

		const FVector2f UnitPos = Units.Pos2D[UnitIdx];
		if (!WSFBattleSimInternal::IsPointInSkillShape25D(UnitPos, ShapeCenter, Forward, Key.Shape, Key.BoxExtentsOrRadiusAngle))
		{
			continue;
		}

		const float ArmorMitigation = 100.0f / (100.0f + FMath::Max(0.0f, Units.Armor[UnitIdx]) * 1.5f);
		const float FinalDamage = ScaledDamage * ArmorMitigation;
		Units.Health[UnitIdx] -= FinalDamage;
		Units.HitFlashTimer[UnitIdx] = 0.20f;

		if (Key.KnockbackImpulse > KINDA_SMALL_NUMBER)
		{
			FVector2f PushDir = UnitPos - Exec.OriginPos2D;
			if (PushDir.SizeSquared() <= KINDA_SMALL_NUMBER)
			{
				PushDir = Forward;
			}
			else
			{
				PushDir.Normalize();
			}
			const float MassResistance = FMath::Clamp(90.0f / FMath::Max(30.0f, Units.BaseMass[UnitIdx]), 0.25f, 1.35f);
			Units.Vel2D[UnitIdx] += PushDir * (Key.KnockbackImpulse * MassResistance);
			Units.StaggerTimer[UnitIdx] = FMath::Max(Units.StaggerTimer[UnitIdx], 0.35f);
		}

		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		if (Squads.IsValidIndex(SqIdx) && Key.MoraleDamage > 0.0f)
		{
			HitCountBySquad.FindOrAdd(SqIdx) += 1;
		}

		if (ElementIdx != 0)
		{
			const FIntPoint HitCell = BattleField.WorldToCell(UnitPos);
			if (BattleField.IsValidCell(HitCell))
			{
				ApplySurfaceElementCircle(
					BattleField.CellToWorldCenter(HitCell),
					BattleField.CellSize * 0.75f,
					static_cast<EWSFBuiltinElementType>(ElementIdx),
					50);
			}
		}

		if (Units.Health[UnitIdx] <= 0.0f)
		{
			Units.Health[UnitIdx] = 0.0f;
			Units.bAlive[UnitIdx] = 0;
			Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::Dead;
			Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;

			if (Squads.IsValidIndex(SqIdx))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[SqIdx].InitialCount));
				Squads[SqIdx].AliveCount = FMath::Max(0, Squads[SqIdx].AliveCount - 1);
				Squads[SqIdx].CurrentMorale = FMath::Max(0.0f, Squads[SqIdx].CurrentMorale - 58.0f * InvInitialSize);
			}
			else if (Units.bIsHero[UnitIdx] != 0)
			{
				const FWSFFactionId FallenFaction = Units.FactionId[UnitIdx];
				for (FWSFSquadRuntime& AlliedSquad : Squads)
				{
					if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
					{
						AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
					}
				}
			}
		}
	}

	// Apply bounded per-squad skill morale shock proportional to hit coverage (capped at 1.0x Key.MoraleDamage)
	if (Key.MoraleDamage > 0.0f)
	{
		for (const TPair<int32, int32>& Pair : HitCountBySquad)
		{
			if (Squads.IsValidIndex(Pair.Key))
			{
				FWSFSquadRuntime& ShockedSquad = Squads[Pair.Key];
				const float Coverage = FMath::Clamp(
					static_cast<float>(Pair.Value) / static_cast<float>(FMath::Max(1, ShockedSquad.InitialCount)),
					0.25f,
					1.0f);
				ShockedSquad.CurrentMorale = FMath::Max(0.0f, ShockedSquad.CurrentMorale - Key.MoraleDamage * Coverage);
			}
		}
	}
}

bool FWSFBattleSimulation::TryPlaceObstacle(const FWSFObstacleShape25D& Candidate)
{
	// 先在旧场上规划，全部成功后一次提交。只检查与本次形状真实相交的单位，
	// 防止地图另一端的既有嵌入或边界净空不足被误当作本次造墙造成的问题。
	FWSFObstacleShape25D Shape = Candidate;
	Shape.RefreshDerivedGeometry();
	TArray<int32> Affected;
	TArray<FWSFOccupiedDisc2D> Occupied;
	Occupied.Reserve(Units.NumUnits);
	for (int32 Idx = 0; Idx < Units.NumUnits; ++Idx)
	{
		if (!Units.bAlive[Idx])
		{
			continue;
		}
		const FVector2f Pos = Units.Pos2D[Idx];
		const float Ground = BattleField.SampleGroundHeight(Pos);
		FWSFNavTerrainCostProfile Costs;
		const FWSFMovementBodySpec Body = GetMovementBody(Idx, Costs);
		if (FWSFObstacleField25D::DoesShapeBlockDisc25D(Shape, Pos, Body.Radius, Ground,
			Ground + Body.BodyHeight, false, Body.BlockingLayerMask))
		{
			Affected.Add(Idx);
		}
		else
		{
			Occupied.Add(FWSFOccupiedDisc2D{Pos, Body.Radius});
		}
	}

	// 原地合法的单位先占位，受影响单位按稳定下标依次预留出口，避免叠在同一格。
	const int32 FirstExit = Occupied.Num();
	FWSFTacticalPathfinder25D Pathfinder;
	for (const int32 Idx : Affected)
	{
		FWSFNavTerrainCostProfile Costs;
		const FWSFMovementBodySpec Body = GetMovementBody(Idx, Costs);
		FWSFEscapePlan25D Plan;
		if (Pathfinder.PlanEscapeFromShape(BattleField, ObstacleField, Shape, Units.Pos2D[Idx], Body,
			Occupied, Plan) != EWSFEscapeOutcome::EscapeRouteFound
			|| !ObstacleField.IsFree(BattleField, Plan.Route.Goal2D, Body, &Shape))
		{
			return false;
		}
		Occupied.Add(FWSFOccupiedDisc2D{Plan.Route.Goal2D, Body.Radius});
	}

	ObstacleField.AddObstacle(BattleField, Shape);
	for (int32 Offset = 0; Offset < Affected.Num(); ++Offset)
	{
		const int32 Idx = Affected[Offset];
		// 同步上一帧，避免后续运动裁剪以已被封堵的旧坐标为起点。
		Units.Pos2D[Idx] = Units.PrevPos2D[Idx] = Occupied[FirstExit + Offset].Position2D;
		Units.Vel2D[Idx] = FVector2f::ZeroVector;
	}
	if (!Affected.IsEmpty())
	{
		SpatialHash.Rebuild(Units.Pos2D);
	}
	++TerrainRenderRevision;
	bFlowFieldsDirty = true;
	return true;
}

void FWSFBattleSimulation::ExecuteSkillEnvironmentKey(const FWSFActiveSkillExecution& Exec, const FWSFSkillEnvironmentTrackKey& Key)
{
	const FVector2f Forward = Exec.AimDir2D.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : Exec.AimDir2D.GetSafeNormal();
	const FVector2f Right(-Forward.Y, Forward.X);
	const FVector2f Center = Exec.TargetPos2D + Forward * Key.LocalOffset2D.X + Right * Key.LocalOffset2D.Y;
	const float EffectiveRadius = FMath::Max(BattleField.CellSize * 0.5f, Key.Radius);

	switch (Key.Operation)
	{
	case EWSFEnvironmentMutationOp::ApplyElementSurface:
	{
		if (!BattleField.IsValidGrid() || !EnvironmentSimulator.Toggles.bEnableElements)
		{
			break;
		}

		const bool bFreezeTag = WSFBattleSimInternal::IsFreezeIceElementTag(Key.TargetElementOrWeatherTag);
		const uint8 ElemIdx = FWSFElementalSurfaceSolver::ResolveElementTagToIndex(Key.TargetElementOrWeatherTag);
		const EWSFBuiltinElementType BuiltinElem = static_cast<EWSFBuiltinElementType>(ElemIdx);

		EnvironmentSimulator.EnsureSized(BattleField.GetNumCells());
		// 1. Built-in surface elements (Fire, FlammableOil, DenseSmoke, MudBog): delegate directly to ElementalSolver + ReactionMatrix
		if (!bFreezeTag && BuiltinElem != EWSFBuiltinElementType::None)
		{
			bool bModified = false;
			if (Key.AreaShape == EWSFSkillShape25D::Circle)
			{
				bModified = EnvironmentSimulator.ElementalSolver.ApplySurfaceElementCircle(
					BattleField,
					EnvironmentSimulator.GetWaterDepthCells(),
					EnvironmentSimulator.GetElementCellsMutable(),
					Center,
					EffectiveRadius,
					BuiltinElem,
					Key.DurationTicks,
					ReactionMatrix,
					TerrainPalette);
			}
			else
			{
				const FVector2f ShapeParam(EffectiveRadius, 60.0f);
				for (int32 CellY = 0; CellY < BattleField.GridHeight; ++CellY)
				{
					for (int32 CellX = 0; CellX < BattleField.GridWidth; ++CellX)
					{
						const FVector2f CellPos = BattleField.CellToWorldCenter(CellX, CellY);
						if (WSFBattleSimInternal::IsPointInSkillShape25D(CellPos, Center, Forward, Key.AreaShape, ShapeParam))
						{
							bModified |= EnvironmentSimulator.ElementalSolver.ApplySurfaceElementCircle(
								BattleField,
								EnvironmentSimulator.GetWaterDepthCells(),
								EnvironmentSimulator.GetElementCellsMutable(),
								CellPos,
								BattleField.CellSize * 0.6f,
								BuiltinElem,
								Key.DurationTicks,
								ReactionMatrix,
								TerrainPalette);
						}
					}
				}
			}

			if (bModified)
			{
				EnvironmentSimulator.RefreshHazardCosts(BattleField, WSFBattleSimInternal::DeepWaterImpassableDepth, 1.0f, false);
				++TerrainRenderRevision;
				bFlowFieldsDirty = true;
			}
			break;
		}

		// 2. Freeze-ice or custom non-builtin element tags: evaluate ReactionMatrix rules first, then physical freeze-ice fallback
		bool bModifiedAnyCell = false;
		const FVector2f ShapeParam(EffectiveRadius, 90.0f);

		for (int32 CellY = 0; CellY < BattleField.GridHeight; ++CellY)
		{
			for (int32 CellX = 0; CellX < BattleField.GridWidth; ++CellX)
			{
				const FVector2f CellPos = BattleField.CellToWorldCenter(CellX, CellY);
				if (!WSFBattleSimInternal::IsPointInSkillShape25D(CellPos, Center, Forward, Key.AreaShape, ShapeParam))
				{
					continue;
				}

				FWSFBattleCell& Cell = BattleField.GetCellMutable(CellX, CellY);
				FWSFCellElementState& Elem = GetCellElementMutable(CellX, CellY);
				bool bHandledByMatrix = false;

				if (ReactionMatrix != nullptr && Key.TargetElementOrWeatherTag.IsValid())
				{
					const FWSFElementReactionRule* MatchedRule = nullptr;
					if (Elem.HasActiveElement())
					{
						const FGameplayTag ActiveElemTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(
							static_cast<EWSFBuiltinElementType>(Elem.ElementIndex));
						if (ActiveElemTag.IsValid())
						{
							MatchedRule = ReactionMatrix->FindMatchingRule(Key.TargetElementOrWeatherTag, ActiveElemTag);
						}
					}

					if (MatchedRule == nullptr
						&& TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex)
						&& TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
					{
						const FGameplayTag& SurfaceTag = TerrainPalette[Cell.TerrainPaletteIndex]->TerrainTag;
						if (SurfaceTag.IsValid())
						{
							MatchedRule = ReactionMatrix->FindMatchingRule(Key.TargetElementOrWeatherTag, SurfaceTag);
						}
					}

					if (MatchedRule != nullptr)
					{
						bHandledByMatrix = true;
						bModifiedAnyCell = true;

						const uint8 ResultElemIdx = FWSFElementalSurfaceSolver::ResolveElementTagToIndex(MatchedRule->ResultingElementTag);
						const float CellWaterDepth = EnvironmentSimulator.GetWaterDepth(BattleField, CellX, CellY);
						if (MatchedRule->bFreezesWater && CellWaterDepth > 5.0f)
						{
							Elem.bFrozenSurface = 1;
						}
						if (MatchedRule->bBreaksFrozenIce)
						{
							Elem.bFrozenSurface = 0;
						}
						if (ResultElemIdx != 0)
						{
							Elem.ElementIndex = ResultElemIdx;
							Elem.Intensity = 220;
							Elem.RemainingTicks = static_cast<uint16>(FMath::Clamp(MatchedRule->ResultDurationTicks, 1, 65535));
							Elem.bEmitsLight = (ResultElemIdx == static_cast<uint8>(EWSFBuiltinElementType::Fire)) ? 1 : 0;
						}
						if (MatchedRule->bCreatesSmokeOcclusion)
						{
							Elem.bObscuredBySmoke = 1;
						}
						if (MatchedRule->bScorchesTerrainOnBurnout && ResultElemIdx == 0)
						{
							Elem.bScorchedInert = 1;
						}
					}
				}

				if (!bHandledByMatrix && bFreezeTag && EnvironmentSimulator.GetWaterDepth(BattleField, CellX, CellY) > 5.0f)
				{
					Elem.bFrozenSurface = 1;
					if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
					{
						Elem.ClearActiveElement();
						Elem.bObscuredBySmoke = 0;
					}
					bModifiedAnyCell = true;
				}
			}
		}

		if (bModifiedAnyCell)
		{
			EnvironmentSimulator.RefreshHazardCosts(BattleField, WSFBattleSimInternal::DeepWaterImpassableDepth, 1.0f, false);
			++TerrainRenderRevision;
			bFlowFieldsDirty = true;
		}
		break;
	}

	case EWSFEnvironmentMutationOp::DeformTerrainHeight:
	{
		DeformTerrainCircle(Center, EffectiveRadius, Key.HeightDelta);
		break;
	}

	case EWSFEnvironmentMutationOp::SpawnDynamicObstacle:
	{
		if (!EnvironmentSimulator.Toggles.bEnableTerrainDeform)
		{
			break;
		}

		const FVector2f HalfExt(EffectiveRadius, EffectiveRadius);
		const FWSFObstacleShape25D DynamicShape = FWSFObstacleShape25D::MakeGroundRelativeBox(
			BattleField,
			Center,
			HalfExt,
			0.0f,
			0.0f,
			220.0f,
			WSFDefaultFullObstacleLayers | WSFBattleSimInternal::DestructibleObstacleLayerBit);
		if (!TryPlaceObstacle(DynamicShape))
		{
			// 无合法出口时取消这次地形变更，也不写入水坝和光源等附属状态。
			break;
		}

		if (WSFBattleSimInternal::IsWaterDamSemanticTag(Key.TargetElementOrWeatherTag))
		{
			EnvironmentSimulator.SetWaterDamRect(BattleField, Center - HalfExt, Center + HalfExt, true);
		}
		if (WSFBattleSimInternal::IsLightSourceSemanticTag(Key.TargetElementOrWeatherTag))
		{
			const FIntPoint CenterCell = BattleField.WorldToCell(Center);
			EnvironmentSimulator.SetStaticLightSource(BattleField, CenterCell.X, CenterCell.Y, true);
		}

		break;
	}

	case EWSFEnvironmentMutationOp::BreachObstacleOrDam:
	{
		const FVector2f HalfExt(EffectiveRadius, EffectiveRadius);
		BreachObstacleRect(Center - HalfExt, Center + HalfExt);
		break;
	}

	case EWSFEnvironmentMutationOp::ChangeWindVector:
	{
		const float RawMag = Key.NewWindVector.Size();
		Environment.WindDirection = (RawMag > KINDA_SMALL_NUMBER) ? (Key.NewWindVector / RawMag) : FVector2f(1.0f, 0.0f);
		Environment.WindStrength = FMath::Clamp(RawMag, 0.0f, 1.0f);
		break;
	}

	case EWSFEnvironmentMutationOp::ChangeWeather:
	{
		if (EnvironmentSimulator.Toggles.bEnableWeather)
		{
			EnvironmentSimulator.WeatherSystem.ApplyWeatherTagTransition(Environment, Key.TargetElementOrWeatherTag);
		}
		break;
	}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
