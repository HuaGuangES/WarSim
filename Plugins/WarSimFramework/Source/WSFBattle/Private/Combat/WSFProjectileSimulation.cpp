// Copyright WarSim Team. All Rights Reserved.

// 投射物步进、连续碰撞与落点效果。先确定首次接触，再在命中处结算。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Combat/WSFCombatStep.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleSimInternal
{
	/** 高度在格心之间按双线性插值，材质在格边切换。按半格分段后，沿射线的净空是二次函数。
	 *  每段只检查端点与可能的内部极小值，首次穿越时才细分。射速不受固定采样次数限制。
	 *  此处还需按弹道选择水面或陆地，并检查地表配置，不改变通用视线射线的端点约定。 */
	static void SweepProjectileSurface(const FWSFBattleSimulation& Sim, const FWSFProjectileInstance& Shot,
		bool bFlat, FWSFSpatialRayHit3D& Hit)
	{
		const auto& Field = Sim.GetBattleField();
		const auto& Palette = Sim.GetTerrainPalette();
		const FVector3f Start = Shot.PrevPos3D;
		const FVector3f End = Shot.Pos3D;
		const float Step = Field.CellSize * 0.5f;
		const float Limit = Hit.HitFraction;
		if (!Field.IsValidGrid() || Limit <= 0.0f)
		{
			return;
		}
		const auto Gap = [&](float T)
		{
			const FVector3f P = FMath::Lerp(Start, End, T);
			const FVector2f XY(P.X, P.Y);
			return P.Z - (bFlat ? Field.SampleGroundHeight(XY) + 20.0f : Sim.SampleSurfaceHeight(XY));
		};
		const auto Stop = [&](float T)
		{
			if (!Hit.bBlocked || T < Hit.HitFraction)
			{
				Hit.bBlocked = true;
				Hit.HitFraction = T;
				Hit.HitObstacleId = FWSFObstacleId::Invalid();
			}
		};

		// 只需穿越场内格线。场外地表采样钳制在最外一行或一列，仍可沿另一轴改变。
		struct FAxis
		{
			float Next = MAX_flt;
			float Stride = 0;
			int32 Remaining = 0;
			void Advance() { Next = --Remaining > 0 ? Next + Stride : MAX_flt; }
		};
		const auto Axis = [Step](float A, float B, float Origin, int32 Count)
		{
			FAxis Result;
			if (A != B)
			{
				const float U = (A - Origin) / Step;
				const int32 Line = B > A ? FMath::Max(0, FMath::FloorToInt(U) + 1)
					: FMath::Min(Count, FMath::CeilToInt(U) - 1);
				if (Line >= 0 && Line <= Count)
				{
					Result.Next = FMath::Max(0.0f, (Origin + Line * Step - A) / (B - A));
					Result.Stride = Step / FMath::Abs(B - A);
					Result.Remaining = B > A ? Count - Line + 1 : Line + 1;
				}
			}
			return Result;
		};
		auto X = Axis(Start.X, End.X, Field.Origin2D.X, 2 * Field.GridWidth);
		auto Y = Axis(Start.Y, End.Y, Field.Origin2D.Y, 2 * Field.GridHeight);
		float T0 = 0.0f;
		float G0 = Gap(T0);
		if (G0 <= 0.0f)
		{
			// 技能可能直接生成贴地的范围弹。沿用该步终点结算，前方实体仍优先拦截。
			if (Gap(Limit) <= 0.0f)
			{
				Stop(Limit);
				return;
			}
		}
		while (T0 < Limit)
		{
			const float T1 = FMath::Min(Limit, FMath::Min(X.Next, Y.Next));
			if (T1 == X.Next) { X.Advance(); }
			if (T1 == Y.Next) { Y.Advance(); }
			if (T1 <= T0)
			{
				continue;
			}
			const float Mid = (T0 + T1) * 0.5f;
			if (bFlat && !Palette.IsEmpty())
			{
				const FVector3f P = FMath::Lerp(Start, End, Mid);
				const FIntPoint Cell = Field.WorldToCell({P.X, P.Y});
				if (Field.IsValidCell(Cell))
				{
					const int32 Index = Field.GetCell(Cell).TerrainPaletteIndex;
					const auto* Mixed = Sim.MixedProperties(Field.GetCellIndex(Cell));
					if (Mixed ? Mixed->bBlocksDirectProjectiles :
						(Palette.IsValidIndex(Index) && Palette[Index] && Palette[Index]->bBlocksDirectProjectiles))
					{
						Stop(T0);
						return;
					}
				}
			}
			const float G1 = Gap(T1);
			float Below = T1;
			bool bCrossed = G1 <= 0.0f;
			if (!bCrossed && G0 > 0.0f && Start.X != End.X && Start.Y != End.Y)
			{
				// 两端都在上方时仍可能掠过格内高点。用局部参数 u∈[0,1] 恢复净空 Au²+Bu+G0。
				const float A = 2.0f * (G0 + G1 - 2.0f * Gap(Mid));
				const float B = G1 - G0 - A;
				if (B < 0.0f && -B < 2.0f * A)
				{
					Below = FMath::Lerp(T0, T1, -B / (2.0f * A));
					bCrossed = Gap(Below) <= 0.0f;
				}
			}
			if (bCrossed && G0 > 0.0f)
			{
				float Above = T0;
				for (int32 I = 0; I < 10; ++I)
				{
					const float Probe = (Above + Below) * 0.5f;
					if (Gap(Probe) > 0.0f) { Above = Probe; }
					else { Below = Probe; }
				}
				Stop(Below);
				return;
			}
			T0 = T1;
			G0 = G1;
		}
	}
}

bool FWSFBattleSimulation::ShatterIceCircle(FVector2f Center, float Radius)
{
	if (CurrentPhase != EWSFBattlePhase::CombatActive || bInFixedTick || bDispatchingSkill
		|| !FMath::IsFinite(Radius) || Radius <= 0.0f || Center.ContainsNaN())
	{
		return false;
	}
	if (!ResolveIceImpact(Center, Radius, [this](int32 Unit, float Damage)
	{
		ApplyEnvironmentImpact(Unit, Damage, 0.0f);
	}))
	{
		return false;
	}
	RefreshVisibility();
	return true;
}

// 水文求解器返回达到落水风险线的破冰格。按格查询局部成员，位置归属格唯一，
// 不会因大圆盘横跨多个破口重复扣血。伤害归属交给调用方，保留弹体攻击者和阵营。
bool FWSFBattleSimulation::ResolveIceImpact(FVector2f ImpactXY, float ShatterRadius, TFunctionRef<void(int32, float)> OnFall)
{
	if (!BattleField.IsValidGrid() || !EnvironmentSimulator.Toggles.bEnableHydrology) { return false; }
	const float MinShatterDepth = EnvironmentSimulator.HydrologyConfig.IceShatterMinWaterDepth;

	EnvironmentSimulator.EnsureSized(BattleField.GetNumCells());
	if (EnvironmentSimulator.HydrologySolver.ShatterFrozenIceCircle(
		BattleField,
		EnvironmentSimulator.GetWaterDepthCells(),
		EnvironmentSimulator.GetElementCellsMutable(),
		ImpactXY,
		ShatterRadius,
		MinShatterDepth,
		ShatteredIceCellsScratch))
	{
		for (const FIntPoint& CellCoord : ShatteredIceCellsScratch)
		{
			const float ShatteredDepth = EnvironmentSimulator.GetWaterDepth(BattleField, CellCoord.X, CellCoord.Y);
			const FVector2f ShatteredCenter = BattleField.CellToWorldCenter(CellCoord);

			QueryNeighborScratch.Reset();
			SpatialHash.QueryRadius(ShatteredCenter, BattleField.CellSize * 0.85f, Units.Pos2D, QueryNeighborScratch);
			for (int32 PlungedUnit : QueryNeighborScratch)
			{
				if (Units.bAlive[PlungedUnit] && BattleField.WorldToCell(Units.Pos2D[PlungedUnit]) == CellCoord)
				{
					const float DrownDmg = (ShatteredDepth >= EnvironmentSimulator.DefaultDeepWaterThreshold)
						? (Units.MaxHealth[PlungedUnit] * 2.0f)
						: 95.0f;
					OnFall(PlungedUnit, DrownDmg);
				}
			}
		}

		EnvironmentSimulator.RefreshHazardCosts(BattleField);
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		return true;
	}
	return false;
}

void FWSFBattleSimulation::StepProjectiles(const FCombatStep& Step)
{
	// 同一步发射的弹丸也参加本轮。遍历完才移除失效项，保留原交换删除顺序。
	if (Projectiles.IsEmpty())
	{
		return;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D - FVector2f(200.0f, 200.0f);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth + 200.0f, WorldHeight + 200.0f);
	for (FWSFProjectileInstance& Proj : Projectiles)
	{
		if (!Proj.bActive)
		{
			continue;
		}
		AdvanceProjectile(Proj, Step, FieldMin, FieldMax);
	}

	Projectiles.RemoveAllSwap([](const FWSFProjectileInstance& Item)
	{
		return !Item.bActive;
	}, EAllowShrinking::No);
}

void FWSFBattleSimulation::AdvanceProjectile(
	FWSFProjectileInstance& Proj, const FCombatStep& Step, FVector2f FieldMin, FVector2f FieldMax)
{
	// 同一射手可同时有多枚在途投射物，只有当前观察序号的结算能写入记录。
	Proj.PrevPos3D = Proj.Pos3D;
	const bool bObservedImpact = Proj.Observation != 0 && Proj.Observation == CombatTrace.Serial;
	Proj.RemainingLifetime -= Step.FixedDt;
	if (Proj.RemainingLifetime <= 0.0f)
	{
		if (bObservedImpact)
		{
			CombatTrace.bExpired = true;
			CombatTrace.End = ObservationFrame;
		}
		Proj.bActive = false;
		return;
	}

	const bool bFlat = Proj.TrajectoryType == EWSFProjectileTrajectory::DirectFlat;
	if (!bFlat)
	{
		// 保持原有半隐式积分及风偏。碰撞检查使用本逻辑步刚刚走过的线段，不重新瞄准。
		Proj.Vel3D.X += Step.WindVector.X * (320.0f * Step.DownwindArcBonus) * Step.FixedDt;
		Proj.Vel3D.Y += Step.WindVector.Y * (320.0f * Step.DownwindArcBonus) * Step.FixedDt;
		Proj.Vel3D.Z -= WSFBattleSimInternal::ProjectileGravityZ * Step.FixedDt;
	}
	Proj.Pos3D += Proj.Vel3D * Step.FixedDt;
	const FVector2f CurXY(Proj.Pos3D.X, Proj.Pos3D.Y);
	const bool bOutside = CurXY.X < FieldMin.X || CurXY.X > FieldMax.X || CurXY.Y < FieldMin.Y || CurXY.Y > FieldMax.Y;

	// 两种弹道都按投射物通道扫掠全部高度。抛射上升段也可能撞墙或门楣。
	// 先确定最早遮挡的比例，再只从有效线段上选择敌人。不可先按终点越界丢弃高速弹。
	FWSFSpatialRayHit3D RayHit;
	ObstacleField.RaycastShapes3D(Proj.PrevPos3D, Proj.Pos3D, WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), RayHit);
	WSFBattleSimInternal::SweepProjectileSurface(*this, Proj, bFlat, RayHit);

	float FirstFraction = RayHit.HitFraction;
	const int32 HitEnemyIdx = SweepProjectileUnits(Proj, RayHit, FirstFraction);
	if (HitEnemyIdx == INDEX_NONE && !RayHit.bBlocked)
	{
		if (bObservedImpact)
		{
			CombatTrace.Path.Add(Proj.Pos3D);
			if (bOutside)
			{
				CombatTrace.End = ObservationFrame;
				CombatTrace.bExpired = true;
			}
		}
		Proj.bActive = !bOutside;
		return;
	}
	Proj.Pos3D = FMath::Lerp(Proj.PrevPos3D, Proj.Pos3D, FirstFraction);
	if (bObservedImpact)
	{
		CombatTrace.End = ObservationFrame;
		CombatTrace.Path.Add(Proj.Pos3D);
		CombatTrace.HitUnit = HitEnemyIdx;
		if (HitEnemyIdx == INDEX_NONE)
		{
			CombatTrace.Obstacle = RayHit.HitObstacleId;
		}
	}
	if (HitEnemyIdx == INDEX_NONE && RayHit.HitObstacleId.IsValid())
	{
		// 实体截停弹丸。撞到墙面或悬空门楣不会在脚下的地表引爆、破冰或伤害墙后目标。
		Proj.bActive = false;
		return;
	}

	ResolveProjectileHit(Proj, Step, HitEnemyIdx, bObservedImpact);
	Proj.bActive = false;
}

// 接触余量允许擦边命中，但不提供穿透力。仅在命中点处于余量带时，
// 检查从该点到真实圆盘最近边缘的短线段，避免薄墙背后的单位先于墙被判中。
bool FWSFBattleSimulation::IsProjectileMarginBlocked(int32 Unit, const FVector3f& Point) const
{
	const uint8 Mask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile);
	if (!ObstacleField.HasActiveShapeLayers(Mask))
	{
		return false;
	}
	const FVector2f Center = Units.Pos2D[Unit];
	const FVector2f Delta = Center - FVector2f(Point.X, Point.Y);
	const float DistSq = Delta.SizeSquared();
	if (DistSq <= FMath::Square(Units.Radius[Unit]))
	{
		return false;
	}
	const FVector2f Nearest = Center - Delta * (Units.Radius[Unit] / FMath::Sqrt(DistSq));
	FWSFSpatialRayHit3D Hit;
	return ObstacleField.RaycastShapes3D(Point, FVector3f(Nearest.X, Nearest.Y, Point.Z), Mask, Hit);
}

int32 FWSFBattleSimulation::SweepProjectileUnits(
	const FWSFProjectileInstance& Proj, const FWSFSpatialRayHit3D& RayHit, float& FirstFraction)
{
	// 粗筛只传入投射物自身的水平包络，空间哈希逐个叠加目标圆盘半径。
	// 同一分支的粗筛与精判共用接触余量，避免大体型单位在精判前被固定搜索半径排除。
	constexpr float FlatContactMargin = 10.0f;
	constexpr float DescendingContactMargin = 12.0f;
	const bool bFlat = Proj.TrajectoryType == EWSFProjectileTrajectory::DirectFlat;
	const FVector2f PrevXY(Proj.PrevPos3D.X, Proj.PrevPos3D.Y);
	const FVector2f CurXY(Proj.Pos3D.X, Proj.Pos3D.Y);
	int32 HitEnemyIdx = INDEX_NONE;
	if (bFlat || Proj.Vel3D.Z < 0.0f)
	{
		// 下落段和平射共用圆柱扫掠。水平粗筛仅访问短线段周围的两层空间哈希桶。
		// 余量、命中高度仍分别沿用两种弹道的取值，且用候选人脚下的实际高程。
		const float Margin = bFlat ? FlatContactMargin : DescendingContactMargin;
		const FVector2f EffectiveEndXY = FMath::Lerp(PrevXY, CurXY, FirstFraction);
		const FVector2f MidXY = (PrevXY + EffectiveEndXY) * 0.5f;
		const float HalfSeg = FVector2f::Distance(PrevXY, EffectiveEndXY) * 0.5f;
		QueryNeighborScratch.Reset();
		SpatialHash.QueryOverlappingDiscs(MidXY, HalfSeg + Margin, Units.Pos2D, Units.Radius, QueryNeighborScratch);

		const FVector2f Delta = CurXY - PrevXY;
		const float A = Delta.SizeSquared();
		const float DZ = Proj.Pos3D.Z - Proj.PrevPos3D.Z;
		for (int32 CandidateIdx : QueryNeighborScratch)
		{
			if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
			{
				continue;
			}

			// 取水平圆盘和垂直躯干两个参数区间的交集。用入射时刻排序，大体型的近缘可能更早命中。
			const FVector2f UnitPos = Units.Pos2D[CandidateIdx];
			const FVector2f Offset = PrevXY - UnitPos;
			const float C = Offset.SizeSquared() - FMath::Square(Units.Radius[CandidateIdx] + Margin);
			float Enter = 0.0f;
			float Leave = FirstFraction;
			if (A > 1.0e-8f)
			{
				const float B = FVector2f::DotProduct(Offset, Delta);
				const float Disc = B * B - A * C;
				if (Disc < 0.0f)
				{
					continue;
				}
				const float Root = FMath::Sqrt(Disc);
				Enter = FMath::Max(Enter, (-B - Root) / A);
				Leave = FMath::Min(Leave, (-B + Root) / A);
				if (Enter > Leave)
				{
					continue;
				}
			}
			else if (C > 0.0f)
			{
				continue;
			}

			const float UnitBaseZ = SampleSurfaceHeight(UnitPos);
			const float Low = UnitBaseZ - (bFlat ? 15.0f : 0.0f);
			const float High = UnitBaseZ + (bFlat ? 165.0f : 135.0f);
			if (FMath::Abs(DZ) > 1.0e-7f)
			{
				const float T0 = (Low - Proj.PrevPos3D.Z) / DZ;
				const float T1 = (High - Proj.PrevPos3D.Z) / DZ;
				Enter = FMath::Max(Enter, FMath::Min(T0, T1));
				Leave = FMath::Min(Leave, FMath::Max(T0, T1));
			}
			else if (Proj.PrevPos3D.Z < Low || Proj.PrevPos3D.Z > High)
			{
				continue;
			}

			// 同时到达则优先实体遮挡，重叠敌人以稳定单位索引破同分。
			if (Enter <= Leave && (Enter < FirstFraction
				|| (Enter == FirstFraction && (HitEnemyIdx != INDEX_NONE ? CandidateIdx < HitEnemyIdx : !RayHit.bBlocked))))
			{
				if (IsProjectileMarginBlocked(CandidateIdx, FMath::Lerp(Proj.PrevPos3D, Proj.Pos3D, Enter)))
				{
					continue;
				}
				FirstFraction = Enter;
				HitEnemyIdx = CandidateIdx;
			}
		}
	}
	return HitEnemyIdx;
}

void FWSFBattleSimulation::ResolveProjectileHit(
	const FWSFProjectileInstance& Proj, const FCombatStep& Step, int32 HitEnemyIdx, bool bObservedImpact)
{
	constexpr float GroundContactMargin = 18.0f;
	const bool bFlat = Proj.TrajectoryType == EWSFProjectileTrajectory::DirectFlat;
	if (bFlat)
	{
		if (HitEnemyIdx != INDEX_NONE)
		{
			float FlatBoltDamage = Proj.Damage;
			const bool bHitUnitBracing = IsUnitBracing(HitEnemyIdx);
			if (bHitUnitBracing)
			{
				// 驻定结阵时减免四成平射伤害。
				FlatBoltDamage *= 0.60f;
			}

			const int32 ValidAttacker = Units.bAlive.IsValidIndex(Proj.SourceUnitIndex) ? Proj.SourceUnitIndex : INDEX_NONE;
			const FVector2f BoltFlightDir = FVector2f(Proj.Vel3D.X, Proj.Vel3D.Y).GetSafeNormal();
			const FVector2f TrueAttackOrigin = Units.Pos2D[HitEnemyIdx] - BoltFlightDir * 250.0f;
			ApplyCombatDamageToUnit(Step, ValidAttacker, Proj.SourceFactionId, TrueAttackOrigin, HitEnemyIdx, FlatBoltDamage, true, bObservedImpact);

			if (Proj.ApplyElementIndex != 0)
			{
				ApplySurfaceElementCircle(
					Units.Pos2D[HitEnemyIdx],
					BattleField.CellSize * 0.7f,
					static_cast<EWSFBuiltinElementType>(Proj.ApplyElementIndex),
					45);
			}
		}
	}
	else
	{
		const int32 DirectHitUnit = HitEnemyIdx;
		const FVector2f ImpactXY = (DirectHitUnit != INDEX_NONE)
			? Units.Pos2D[DirectHitUnit] : FVector2f(Proj.Pos3D.X, Proj.Pos3D.Y);
		const FVector2f ArcHorizDir = FVector2f(Proj.Vel3D.X, Proj.Vel3D.Y).GetSafeNormal();
		const int32 ValidAttacker = Units.bAlive.IsValidIndex(Proj.SourceUnitIndex) ? Proj.SourceUnitIndex : INDEX_NONE;
		const FVector2f SourcePrevXY = !ArcHorizDir.IsNearlyZero()
			? (ImpactXY - ArcHorizDir * 300.0f)
			: ((ValidAttacker != INDEX_NONE) ? Units.Pos2D[ValidAttacker] : FVector2f(Proj.PrevPos3D.X, Proj.PrevPos3D.Y));

		// 1. 先结算破冰，避免后续元素覆盖提前清除冰面标记。
		if (Proj.bBreaksFrozenIce || Proj.ApplyElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
		{
			const float Radius = FMath::Max(BattleField.CellSize * 0.85f, Proj.SplashRadius);
			ResolveIceImpact(ImpactXY, Radius, [&](int32 Unit, float Damage)
			{
				ApplyCombatDamageToUnit(Step, ValidAttacker, Proj.SourceFactionId, ImpactXY, Unit, Damage, true, bObservedImpact);
			});
		}

		// 2. 在落点注入地表元素。
		if (Proj.ApplyElementIndex != 0)
		{
			ApplySurfaceElementCircle(
				ImpactXY,
				FMath::Max(BattleField.CellSize * 0.8f, Proj.SplashRadius),
				static_cast<EWSFBuiltinElementType>(Proj.ApplyElementIndex),
				50);
		}

		// 3. 分别处理范围伤害和单体命中。
		if (Proj.SplashRadius > 1.0f)
		{
			QueryNeighborScratch.Reset();
			SpatialHash.QueryOverlappingDiscs(ImpactXY, Proj.SplashRadius, Units.Pos2D, Units.Radius, QueryNeighborScratch);
			for (int32 HitIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[HitIdx] || Units.FactionId[HitIdx] == Proj.SourceFactionId)
				{
					continue;
				}
				const float Dist = FVector2f::Distance(ImpactXY, Units.Pos2D[HitIdx]);
				if (Dist <= (Proj.SplashRadius + Units.Radius[HitIdx]))
				{
					const float Falloff = FMath::Clamp(
						1.0f - (Dist / (Proj.SplashRadius + Units.Radius[HitIdx])) * 0.55f, 0.35f, 1.0f);
					ApplyCombatDamageToUnit(Step, ValidAttacker, Proj.SourceFactionId, SourcePrevXY, HitIdx, Proj.Damage * Falloff, true, bObservedImpact);

					if (Proj.KnockbackImpulse > 0.0f && Units.bAlive[HitIdx])
					{
						const FVector2f PushDir = (Units.Pos2D[HitIdx] - ImpactXY).GetSafeNormal();
						Units.Vel2D[HitIdx] += (PushDir.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : PushDir)
							* (Proj.KnockbackImpulse * Falloff);
						Units.StaggerTimer[HitIdx] = FMath::Max(Units.StaggerTimer[HitIdx], 0.30f);
					}
				}
			}
		}
		else
		{
			int32 VictimIdx = DirectHitUnit;
			if (VictimIdx == INDEX_NONE)
			{
				QueryNeighborScratch.Reset();
				SpatialHash.QueryOverlappingDiscs(ImpactXY, GroundContactMargin, Units.Pos2D, Units.Radius, QueryNeighborScratch);
				float ClosestSq = MAX_FLT;
				for (int32 CandidateIdx : QueryNeighborScratch)
				{
					if (Units.bAlive[CandidateIdx] && Units.FactionId[CandidateIdx] != Proj.SourceFactionId)
					{
						const float MaxArrowHit = Units.Radius[CandidateIdx] + GroundContactMargin;
						const float DSq = FVector2f::DistSquared(ImpactXY, Units.Pos2D[CandidateIdx]);
						if (DSq <= (MaxArrowHit * MaxArrowHit) && DSq < ClosestSq && !IsProjectileMarginBlocked(CandidateIdx, Proj.Pos3D))
						{
							ClosestSq = DSq;
							VictimIdx = CandidateIdx;
						}
					}
				}
			}

			if (VictimIdx != INDEX_NONE)
			{
				ApplyCombatDamageToUnit(Step, ValidAttacker, Proj.SourceFactionId, SourcePrevXY, VictimIdx, Proj.Damage, true, bObservedImpact);
			}
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
