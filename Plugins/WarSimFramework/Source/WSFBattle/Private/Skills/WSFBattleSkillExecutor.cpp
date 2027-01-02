// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "WSFBattleModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

#include "Elements/WSFElementReactionMatrix.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Internationalization/Internationalization.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Weather/WSFWeatherSystem.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFEnvironmentSkill
{
	/** 先按格心坐标二分出保守范围，再沿原顺序做精确形状判断。大世界原点下也与逐格取整一致。 */
	static FIntRect CandidateCells(const FWSFBattleField25D& Field, FVector2f Center, FVector2f Forward,
		EWSFSkillShape25D Shape, FVector2f Params)
	{
		const FIntRect Full(0, 0, Field.GridWidth, Field.GridHeight);
		if (Shape == EWSFSkillShape25D::GlobalField) { return Full; }
		float Radius = Params.X;
		if (Shape == EWSFSkillShape25D::OrientedBox)
		{
			// 技能方向已归一化。两个半轴之和包住任意转向矩形，留足浮点投影误差。
			if (Forward.SizeSquared() < 0.99f) { return Full; }
			Radius = FMath::Max(1.f, Params.X) + FMath::Max(1.f, Params.Y);
		}
		if (!FMath::IsFinite(Radius * Radius) || Center.ContainsNaN()) { return Full; }
		const float Limit = Radius * 1.01f + KINDA_SMALL_NUMBER;
		auto Boundary = [&](bool bX, bool bUpper)
		{
			int32 First = 0;
			int32 End = bX ? Field.GridWidth : Field.GridHeight;
			while (First < End)
			{
				const int32 Mid = First + (End - First) / 2;
				const float Delta = bX ? Field.CellToWorldCenter(Mid, 0).X - Center.X
					: Field.CellToWorldCenter(0, Mid).Y - Center.Y;
				if (bUpper ? Delta <= Limit : Delta < -Limit) { First = Mid + 1; }
				else { End = Mid; }
			}
			return First;
		};
		return FIntRect(Boundary(true, false), Boundary(false, false), Boundary(true, true), Boundary(false, true));
	}
}

void FWSFBattleSimulation::RegisterSkillPayloadHandler(const UScriptStruct* Type, FPayloadHandler Handler)
{
	if (!Type || bDispatchingSkill)
	{
		return;
	}
	if (Handler)
	{
		PayloadHandlers.Add(FObjectKey(Type), Handler);
	}
	else
	{
		PayloadHandlers.Remove(FObjectKey(Type));
	}
}

bool FWSFBattleSimulation::IsSkillAllowedInPhase(const UWSFSkillDataAsset& Skill, EWSFBattlePhase Phase) const
{
	const bool bPreBattle = Phase == EWSFBattlePhase::PreBattleDeployment;
	if (!bPreBattle && Phase != EWSFBattlePhase::CombatActive)
	{
		return false;
	}

	const FGameplayTag& PhaseTag = bPreBattle ? WSFTags::Phase::PreBattle.GetTag() : WSFTags::Phase::CombatActive.GetTag();
	if (!Skill.IsAllowedInPhase(PhaseTag))
	{
		return false;
	}
	if (ActiveRuleConfig)
	{
		const auto& Categories = bPreBattle
			? ActiveRuleConfig->PreBattleAllowedSkillCategories
			: ActiveRuleConfig->CombatAllowedSkillCategories;
		if (!Categories.IsEmpty())
		{
			// 白名单启用后，未填类别同样必须拒绝。
			return ActiveRuleConfig->IsSkillCategoryAllowedInPhase(Phase, Skill.SkillCategoryTag);
		}
	}
	if (!bPreBattle || !Skill.AllowedPhaseTags.IsEmpty())
	{
		return true;
	}
	// 兼容未配置阶段与白名单的旧模板，战前默认仅开放军师技和环境布置。
	if (Skill.SkillCategoryTag.IsValid())
	{
		return WSFBattleSimInternal::IsAdvisorStratagemSkillCategory(Skill.SkillCategoryTag)
			|| !WSFBattleSimInternal::IsHeroActiveCombatSkillCategory(Skill.SkillCategoryTag);
	}
	return Skill.RageCost <= KINDA_SMALL_NUMBER && (!Skill.EnvironmentTrack.IsEmpty() || Skill.HitboxTrack.IsEmpty());
}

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
		return SetReason(TEXT("只有布阵和交战阶段可以施放技能。"));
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
		return SetReason(TEXT("本场找不到该武将。"));
	}

	if (!Units.bAlive.IsValidIndex(FoundHero->UnitSoAIndex) || !Units.bAlive[FoundHero->UnitSoAIndex])
	{
		return SetReason(TEXT("武将已阵亡。"));
	}

	if (!FoundHero->Skills.IsValidIndex(SkillSlotIndex) || FoundHero->Skills[SkillSlotIndex] == nullptr)
	{
		return SetReason(TEXT("技能槽无效。"));
	}

	const UWSFSkillDataAsset* Skill = FoundHero->Skills[SkillSlotIndex];

	if (!Skill->HasValidCastParameters())
	{
		return SetReason(TEXT("技能施放参数无效。"));
	}

	if (!IsSkillAllowedInPhase(*Skill, CurrentPhase))
	{
		return SetReason(TEXT("当前阶段无法施放此技能。"));
	}

	const int32 UsesSoFar = FoundHero->SkillUsesCount.IsValidIndex(SkillSlotIndex)
		? FoundHero->SkillUsesCount[SkillSlotIndex]
		: 0;
	if (Skill->MaxUsesPerBattle > 0 && UsesSoFar >= Skill->MaxUsesPerBattle)
	{
		return SetReason(TEXT("本场施放次数已用完。"));
	}

	const float RemainingCD = FoundHero->SkillCooldownRemaining.IsValidIndex(SkillSlotIndex)
		? FoundHero->SkillCooldownRemaining[SkillSlotIndex]
		: 0.0f;
	if (RemainingCD > 0.0f)
	{
		return SetReason(TEXT("技能冷却中。"));
	}

	if (FoundHero->CurrentMana + KINDA_SMALL_NUMBER < Skill->ManaCost)
	{
		return SetReason(TEXT("技力不足。"));
	}

	if (FoundHero->CurrentRage + KINDA_SMALL_NUMBER < Skill->RageCost)
	{
		return SetReason(TEXT("战意不足。"));
	}

	return true;
}

bool FWSFBattleSimulation::TryCastHeroSkill(
	FWSFHeroId HeroId,
	int32 SkillSlotIndex,
	FVector2f TargetWorldPos2D,
	FString* OutFailReason)
{
	// 扩展处理器可能再次调用施法入口。先拦截重入，避免重复扣费或修改正在派发的时间轴。
	if (bDispatchingSkill || TargetWorldPos2D.ContainsNaN())
	{
		if (OutFailReason)
		{
			*OutFailReason = TEXT("目标无效或技能重复嵌套施放。");
		}
		return false;
	}
	// 直接调用也必须给出场内落点。采用与格号相同的半开区间，先比较坐标再换算，
	// 避免极大有限值进入整型格号转换。场内超出技能射程的落点仍按既有规则裁剪。
	const FVector2f MaxCorner = BattleField.Origin2D + FVector2f(BattleField.GridWidth, BattleField.GridHeight) * BattleField.CellSize;
	if (TargetWorldPos2D.X < BattleField.Origin2D.X || TargetWorldPos2D.Y < BattleField.Origin2D.Y
		|| TargetWorldPos2D.X >= MaxCorner.X || TargetWorldPos2D.Y >= MaxCorner.Y)
	{
		if (OutFailReason) { *OutFailReason = TEXT("技能落点超出战场。"); }
		return false;
	}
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
		SkillCountdowns[HeroRuntimeIdx].SetNum(Hero.Skills.Num());
	}
	if (Hero.SkillUsesCount.Num() < Hero.Skills.Num())
	{
		Hero.SkillUsesCount.SetNumZeroed(Hero.Skills.Num());
	}

	const UWSFSkillDataAsset* Skill = Hero.Skills[SkillSlotIndex];
	Hero.CurrentMana = FMath::Max(0.0f, Hero.CurrentMana - Skill->ManaCost);
	Hero.CurrentRage = FMath::Max(0.0f, Hero.CurrentRage - Skill->RageCost);
	// 同一武将的重复槽位共享技能额度，防止换槽绕过冷却或单局次数限制。
	for (int32 Slot = 0; Slot < Hero.Skills.Num(); ++Slot)
	{
		if (Hero.Skills[Slot] == Skill)
		{
			Hero.SkillCooldownRemaining[Slot] = Skill->CooldownSeconds;
			++Hero.SkillUsesCount[Slot];
		}
	}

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
		// 技能轨道锁定施放方向，身体朝向仍由固定步运动学统一推进。
	}
	else
	{
		float SinFace = 0.0f;
		float CosFace = 1.0f;
		WSFFloatMath::SinCosRad(Units.FacingRad[CasterUnitIdx], SinFace, CosFace);
		AimDir = FVector2f(CosFace, SinFace);
	}
	Units.AnimState[CasterUnitIdx] = EWSFUnitAnimState::Attack;

	const FText SkillLabel = Skill->DisplayName.IsEmpty() ? FText::FromString(TEXT("战法")) : Skill->DisplayName;
	AnnounceBanner(
		FText::Format(NSLOCTEXT("WSFBattle", "HeroCastCallout", "{0}施放了{1}"), Hero.DisplayName, SkillLabel), 2.8f);

	FWSFActiveSkillExecution Exec;
	Exec.SkillAsset = Skill;
	Exec.CasterHeroRuntimeIndex = HeroRuntimeIdx;
	Exec.CasterFactionId = Hero.FactionId;
	Exec.OriginPos2D = OriginPos;
	Exec.TargetPos2D = ClampedTarget;
	Exec.AimDir2D = AimDir;

	// 同刻沿用反馈、环境、判定的既有顺序，最后通知表现层。各轨内部保留策划编排顺序。
	Exec.Duration = Skill->TotalDuration;
	const auto CollectKeys = [&Exec](const auto& Keys)
	{
		for (const auto& Key : Keys)
		{
			if (Key.TimeSeconds >= 0.0f && Key.TimeSeconds <= Exec.Duration)
			{
				Exec.OrderedKeys.Emplace(Key);
			}
		}
	};
	CollectKeys(Skill->FeelTrack);
	CollectKeys(Skill->EnvironmentTrack);
	CollectKeys(Skill->HitboxTrack);
	CollectKeys(Skill->AnimTrack);
	Exec.OrderedKeys.StableSort([](const FWSFSkillKeySnapshot& A, const FWSFSkillKeySnapshot& B)
	{
		return A.TimeSeconds < B.TimeSeconds;
	});

	// 后构造的派发保护先退出。帧内由世界时钟在整步完成后处理，暂停时的战前施法无需等待下一帧。
	ON_SCOPE_EXIT
	{
		if (!bInFixedTick)
		{
			OnSkillDispatchComplete.ExecuteIfBound();
		}
	};

	// 载荷只在施放成功后触发一次。按资产顺序派发，未注册类型不得执行任意仿真逻辑。
	TGuardValue<bool> DispatchGuard(bDispatchingSkill, true);
	if (OnSkillMoment.IsBound())
	{
		OnSkillMoment.Broadcast({ObservationFrame, HeroId, EWSFSkillMoment::Cast, Skill->GetFName()});
	}
	for (const FInstancedStruct& Payload : Skill->CustomPayloads)
	{
		if (const auto* Effect = Payload.GetPtr<FWSFSkillScalingEffect>())
		{
			auto& Modifier = Hero.SkillModifiers.AddDefaulted_GetRef();
			Modifier.SourceTag = Effect->Status;
			Modifier.AttributeTag = Effect->Attribute;
			Modifier.Operation = Effect->Operation;
			Modifier.Magnitude = Effect->Magnitude;
			Modifier.ExpireAtTick = ObservationFrame + Effect->DurationSteps;
			const int32 Layers = Hero.SkillStatuses.AddTag(Effect->Status);
			OnSkillMoment.Broadcast({ObservationFrame, HeroId, EWSFSkillMoment::Granted, Effect->Status.GetTagName(), Layers});
			continue;
		}
		const UScriptStruct* Type = Payload.GetScriptStruct();
		const FPayloadHandler Handler = Type ? PayloadHandlers.FindRef(FObjectKey(Type)) : nullptr;
		if (Handler)
		{
			Handler(*this, HeroId, ClampedTarget, Payload);
		}
		else
		{
			UE_LOG(LogWSFBattle, Warning, TEXT("技能 %s 跳过未注册载荷 %s"), *Skill->GetName(), *GetNameSafe(Type));
		}
	}

	// 战前只快进本次施放，战中立即兑现零时刻。瞬发技能无需进入活动队列。
	AdvanceSkillTimeline(Exec, CurrentPhase == EWSFBattlePhase::PreBattleDeployment ? Exec.Duration : 0.0f);
	if (!Exec.bFinished)
	{
		ActiveSkills.Add(MoveTemp(Exec));
	}
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
	{
		// 战前施法可能发生在暂停期间。一次施放的全部伤亡落定后，再重排军团和更新原令。
		// 退出派发保护后宿主便能结束本局，不能把快照更新留到结束通知之后。
		UpdateOwnedMarches();
		RefreshVisibility();
	}
	return true;
}

void FWSFBattleSimulation::AdvanceSkillTimeline(FWSFActiveSkillExecution& Exec, float DeltaSeconds)
{
	// 施放时的零时刻不消耗逻辑帧。用帧数直接求当前时刻，避免逐帧累加使末尾键延后一帧。
	if (DeltaSeconds > 0.0f)
	{
		if (Exec.StepSeconds != DeltaSeconds)
		{
			Exec.SegmentStartSeconds += static_cast<double>(Exec.ElapsedSteps) * Exec.StepSeconds;
			Exec.ElapsedSteps = 0;
			Exec.StepSeconds = DeltaSeconds;
		}
		++Exec.ElapsedSteps;
		const double Time = Exec.SegmentStartSeconds + static_cast<double>(Exec.ElapsedSteps) * Exec.StepSeconds;
		Exec.ElapsedTimeSeconds = FMath::Min(static_cast<float>(Time), Exec.Duration);
	}
	while (Exec.NextKey < Exec.OrderedKeys.Num() && Exec.OrderedKeys[Exec.NextKey].TimeSeconds <= Exec.ElapsedTimeSeconds)
	{
		const auto& Value = Exec.OrderedKeys[Exec.NextKey++].Value;
		if (const auto* Feel = Value.TryGet<FWSFSkillFeelTrackKey>())
		{
			FeelFeedback.HitStopRemainingSeconds = FMath::Max(FeelFeedback.HitStopRemainingSeconds, Feel->HitStopDuration);
			FeelFeedback.EnvironmentDimmingWeight = FMath::Max(
				FeelFeedback.EnvironmentDimmingWeight, Feel->EnvironmentDimmingWeight);
			FeelFeedback.CameraZoomDelta = Feel->CameraZoomDelta;
			FeelFeedback.CameraShakeIntensity = FMath::Max(FeelFeedback.CameraShakeIntensity, Feel->ShakeIntensity);
		}
		else if (const auto* EnvironmentKey = Value.TryGet<FWSFSkillEnvironmentTrackKey>())
		{
			ExecuteSkillEnvironmentKey(Exec, *EnvironmentKey);
			if (OnSkillMoment.IsBound())
			{
				OnSkillMoment.Broadcast({ObservationFrame, Heroes[Exec.CasterHeroRuntimeIndex].HeroId,
					EWSFSkillMoment::Environment, Exec.SkillAsset->GetFName()});
			}
		}
		else if (const auto* Hitbox = Value.TryGet<FWSFSkillHitboxTrackKey>())
		{
			ExecuteSkillHitboxKey(Exec, *Hitbox);
		}
		else if (const auto* Animation = Value.TryGet<FWSFSkillAnimTrackKey>())
		{
			const auto Id = Heroes[Exec.CasterHeroRuntimeIndex].HeroId;
			OnSkillAnimation.Broadcast(Id, *Animation);
			OnSkillMoment.Broadcast({ObservationFrame, Id, EWSFSkillMoment::Animation, Animation->SectionOrSlotName});
		}
	}
	Exec.bFinished = Exec.ElapsedTimeSeconds >= Exec.Duration;
}

void FWSFBattleSimulation::StepActiveSkillTimelines(float FixedDt)
{
	TGuardValue<bool> DispatchGuard(bDispatchingSkill, true);
	// 增益寿命独立于施法动画。先清理本帧到期层，再处理同帧命中。只检查武将，绝不逐兵扫描状态。
	for (auto& Hero : Heroes)
	{
		if (Hero.SkillModifiers.IsEmpty()) { continue; }
		Hero.SkillModifiers.RemoveAll([&](const FWSFAttributeModifier& Modifier)
		{
			if (!Modifier.IsExpiredAtTick(ObservationFrame)) { return false; }
			const int32 Left = Hero.SkillStatuses.RemoveTag(Modifier.SourceTag);
			OnSkillMoment.Broadcast({ObservationFrame, Hero.HeroId, EWSFSkillMoment::Expired, Modifier.SourceTag.GetTagName(), Left});
			return true;
		});
	}
	if (ActiveSkills.IsEmpty()) { return; }
	for (FWSFActiveSkillExecution& Exec : ActiveSkills)
	{
		if (Exec.bFinished || Exec.SkillAsset == nullptr)
		{
			Exec.bFinished = true;
			continue;
		}

		// 施法者存活时，近身判定随其当前位置移动。
		if (Heroes.IsValidIndex(Exec.CasterHeroRuntimeIndex))
		{
			const int32 CasterUnitIdx = Heroes[Exec.CasterHeroRuntimeIndex].UnitSoAIndex;
			if (Units.bAlive.IsValidIndex(CasterUnitIdx) && Units.bAlive[CasterUnitIdx])
			{
				Exec.OriginPos2D = Units.Pos2D[CasterUnitIdx];
			}
		}

		AdvanceSkillTimeline(Exec, FixedDt);
	}

	// 保留仍在执行的技能的施放次序，避免无关技能结束后改变同刻结算结果。
	ActiveSkills.RemoveAll([](const FWSFActiveSkillExecution& Item)
	{
		return Item.bFinished;
	});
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
		const auto& Hero = Heroes[Exec.CasterHeroRuntimeIndex];
		const float Base = Hero.EvaluatedAttributes.GetBaseValue(Key.ScalingAttributeTag, 0.0f);
		const float AttrVal = Hero.SkillModifiers.IsEmpty() ? Base : FWSFAttributeSetData::EvaluateModifierStack(
			Base, Key.ScalingAttributeTag, Hero.SkillModifiers, -MAX_flt, ObservationFrame);
		ScaledDamage += AttrVal * Key.ScalingCoefficient;
	}
	ScaledDamage = FMath::Max(0.0f, ScaledDamage);

	const uint8 ElementIdx = FWSFElementalSurfaceSolver::ResolveElementTagToIndex(Key.ElementTagToApply);

	int32 NumHit = 0;
	TMap<int32, int32> HitCountBySquad;

	// 按单位索引顺序结算命中，军团士气在遍历结束后按命中覆盖率统一扣减。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx] || Units.FactionId[UnitIdx] == Exec.CasterFactionId)
		{
			continue;
		}

		const FVector2f UnitPos = Units.Pos2D[UnitIdx];
		if (!WSFBattleSimInternal::IsPointInSkillShape25D(
			UnitPos, ShapeCenter, Forward, Key.Shape, Key.BoxExtentsOrRadiusAngle))
		{
			continue;
		}

		++NumHit;
		const float ArmorMitigation = 100.0f / (100.0f + FMath::Max(0.0f, Units.Armor[UnitIdx]) * 1.5f);
		const float FinalDamage = ScaledDamage * ArmorMitigation;
		Units.Health[UnitIdx] -= FinalDamage;
		Units.HitFlashTimer[UnitIdx] = 0.20f;

		if (Key.KnockbackImpulse > KINDA_SMALL_NUMBER)
		{
			FVector2f PushDir = UnitPos - Exec.OriginPos2D;
			// 施放起点与单位中心重合时无法计算径向方向，沿本次技能的前向击退。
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
					50, Key.ElementTagToApply);
			}
		}

		// 先兑现命中附带的地表反应，再补交直接伤害造成的阵亡。技能不奖励普攻怒气或军团击杀。
		if (Units.Health[UnitIdx] <= 0.0f)
		{
			ResolveUnitDeath(UnitIdx, 1.0f);
		}
	}

	if (OnSkillMoment.IsBound())
	{
		OnSkillMoment.Broadcast({ObservationFrame, Heroes[Exec.CasterHeroRuntimeIndex].HeroId,
			EWSFSkillMoment::Hit, Exec.SkillAsset->GetFName(), NumHit});
	}
	// 按命中人数占初始编制的比例结算士气，同一军团的冲击限制在关键帧配置量的 25% 至 100%。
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
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return false;
	}
	// 水深、地表和抓地力都可能在本次逻辑步内改变。规划与出口验收须读取同一份最新代价。
	SynchronizeTerrainGeometry();
	RefreshNavigationCosts();
	EnvironmentSimulator.RefreshHazardCosts(BattleField);
	// 先在旧场上规划，全部成功后一次提交。只检查与本次形状真实相交的单位，
	// 防止地图另一端的既有嵌入或边界净空不足被误当作本次造墙造成的问题。
	FWSFObstacleShape25D Shape = Candidate;
	Shape.RefreshForField(BattleField);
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
		SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	}
	++TerrainRenderRevision;
	bFlowFieldsDirty = true;
	return true;
}

void FWSFBattleSimulation::ExecuteSkillEnvironmentKey(
	const FWSFActiveSkillExecution& Exec,
	const FWSFSkillEnvironmentTrackKey& Key)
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
		// 同一轨道关键帧按行收集反应，整片区域完成后只遍历一次单位。
		ReactionEvents.Reset();
		const FWSFElementalStepParams Params = EnvironmentSimulator.GetElementalStepParams();
		if (!bFreezeTag && BuiltinElem != EWSFBuiltinElementType::None)
		{
			bool bModified = false;
			if (Key.AreaShape == EWSFSkillShape25D::Circle)
			{
				bModified = EnvironmentSimulator.ApplySurfaceElementCircle(
					BattleField,
					Center,
					EffectiveRadius,
					BuiltinElem,
					Key.DurationTicks,
					ReactionMatrix,
					TerrainPalette,
					Params, &ReactionEvents, Key.TargetElementOrWeatherTag);
			}
			else
			{
				const FVector2f ShapeParam(EffectiveRadius, 60.0f);
				const FIntRect Bounds = WSFEnvironmentSkill::CandidateCells(BattleField, Center, Forward, Key.AreaShape, ShapeParam);
				for (int32 CellY = Bounds.Min.Y; CellY < Bounds.Max.Y; ++CellY)
				{
					for (int32 CellX = Bounds.Min.X; CellX < Bounds.Max.X; ++CellX)
					{
						const FVector2f CellPos = BattleField.CellToWorldCenter(CellX, CellY);
						if (WSFBattleSimInternal::IsPointInSkillShape25D(CellPos, Center, Forward, Key.AreaShape, ShapeParam))
						{
							bModified |= EnvironmentSimulator.ApplySurfaceElementCircle(
								BattleField,
								CellPos,
								BattleField.CellSize * 0.6f,
								BuiltinElem,
								Key.DurationTicks,
								ReactionMatrix,
								TerrainPalette,
								Params, &ReactionEvents, Key.TargetElementOrWeatherTag);
						}
					}
				}
			}

			if (bModified)
			{
				ResolveReactionEvents();
				EnvironmentSimulator.RefreshHazardCosts(BattleField);
				++TerrainRenderRevision;
				bFlowFieldsDirty = true;
			}
			break;
		}

		// 自定义标签同样优先使用矩阵，未命中时才执行默认结冰。
		bool bModifiedAnyCell = false;
		const FVector2f ShapeParam(EffectiveRadius, 90.0f);
		const FIntRect Bounds = WSFEnvironmentSkill::CandidateCells(BattleField, Center, Forward, Key.AreaShape, ShapeParam);
		for (int32 CellY = Bounds.Min.Y; CellY < Bounds.Max.Y; ++CellY)
		{
			for (int32 CellX = Bounds.Min.X; CellX < Bounds.Max.X; ++CellX)
			{
				const FVector2f CellPos = BattleField.CellToWorldCenter(CellX, CellY);
				if (!WSFBattleSimInternal::IsPointInSkillShape25D(CellPos, Center, Forward, Key.AreaShape, ShapeParam))
				{
					continue;
				}

				const int32 CellIndex = BattleField.GetCellIndex(CellX, CellY);
				const FWSFBattleCell& Cell = BattleField.Cells[CellIndex];
				FWSFCellElementState Elem = EnvironmentSimulator.GetCellElement(CellIndex);
				bool bHandledByMatrix = false;
				bool bCellChanged = false;

				if (ReactionMatrix != nullptr && Key.TargetElementOrWeatherTag.IsValid())
				{
					const UWSFTerrainProfile* Terrain = TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex)
						? TerrainPalette[Cell.TerrainPaletteIndex].Get() : nullptr;
					const FWSFElementReactionRule* MatchedRule = ReactionMatrix->FindCellRule(
						Key.TargetElementOrWeatherTag, FGameplayTag(), Elem, Terrain);
					if (MatchedRule != nullptr)
					{
						bHandledByMatrix = true;
						bCellChanged = FWSFElementalSurfaceSolver::ApplyReaction(
							Elem, CellIndex, EnvironmentSimulator.GetWaterDepth(CellIndex),
							Params, *MatchedRule,
							Key.DurationTicks, &ReactionEvents);
					}
				}

				if (!bHandledByMatrix && bFreezeTag && FWSFHydrologyStepConfig::CanFreezeDepth(
					EnvironmentSimulator.GetWaterDepth(BattleField, CellX, CellY),
					EnvironmentSimulator.HydrologyConfig.MaxFreezableDepth))
				{
					Elem.bFrozenSurface = 1;
					if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
					{
						Elem.ClearActiveElement();
						Elem.bObscuredBySmoke = 0;
					}
					bCellChanged = true;
				}
				if (bCellChanged)
				{
					EnvironmentSimulator.SetCellElement(CellIndex, Elem);
					bModifiedAnyCell = true;
				}
			}
		}

		if (bModifiedAnyCell)
		{
			ResolveReactionEvents();
			EnvironmentSimulator.RefreshHazardCosts(BattleField);
			++TerrainRenderRevision;
			bFlowFieldsDirty = true;
		}
		break;
	}

	case EWSFEnvironmentMutationOp::ShatterIce:
	{
		// 复用弹丸与外部冲击的破冰求解，不能在固定步内再次调用外部命令入口。
		if (ResolveIceImpact(Center, EffectiveRadius, [this](int32 Unit, float Damage)
			{ ApplyEnvironmentImpact(Unit, Damage, 0.0f); }))
		{
			RefreshVisibility();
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
		if (!EnvironmentSimulator.Toggles.bEnableWeather)
		{
			break;
		}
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

#if WITH_DEV_AUTOMATION_TESTS
namespace WSFEnvironmentSkill
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoundsTest, "WarSim.M2.Environment.SkillBounds",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FBoundsTest::RunTest(const FString&)
	{
		// 和全图逐格判断比较，覆盖大坐标、偏斜方向、外部相切、半格和超出整图的技能。
		FWSFBattleField25D Field;
		Field.Initialize(137, 91, 73.f, FVector2f(123456.f, -891234.f));
		const FVector2f Forward(.6f, -.8f);
		for (const auto Shape : {EWSFSkillShape25D::Circle, EWSFSkillShape25D::SectorCone,
			EWSFSkillShape25D::OrientedBox, EWSFSkillShape25D::GlobalField})
		{
			for (const auto Center : {Field.CellToWorldCenter(63, 20), Field.CellToWorldCenter(-1, 47),
				Field.CellToWorldCenter(137, 92), Field.Origin2D})
			{
				for (const float Radius : {36.5f, 73.f, 200.f, 32000.f})
				{
					const FVector2f Params(Radius, 90.f);
					const FIntRect Bounds = CandidateCells(Field, Center, Forward, Shape, Params);
					if (Shape != EWSFSkillShape25D::GlobalField && Radius <= 200.f
						&& !TestTrue(TEXT("小范围技能不会遍历全图"), Bounds.Area() < Field.GetNumCells() / 10))
					{
						return false;
					}
					for (int32 Y = 0; Y < Field.GridHeight; ++Y)
					{
						for (int32 X = 0; X < Field.GridWidth; ++X)
						{
							if (!Bounds.Contains(FIntPoint(X, Y)) && WSFBattleSimInternal::IsPointInSkillShape25D(
								Field.CellToWorldCenter(X, Y), Center, Forward, Shape, Params))
							{
								AddError(TEXT("候选范围漏掉技能命中的格子"));
								return false;
							}
						}
					}
				}
			}
		}
		return true;
	}
}
#endif

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
