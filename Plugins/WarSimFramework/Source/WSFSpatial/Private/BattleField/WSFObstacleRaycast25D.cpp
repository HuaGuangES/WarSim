// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "BattleField/WSFObstacleGeometryInternal.h"
#include "Determinism/WSFFloatDeterminism.h"

/** 三维射线查询。分桶与全量扫描共用命中裁决。地形命中由高度场计算，在末尾与形状结果合并。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFObstacleGeometryInternal
{
	FORCEINLINE FVector3f NormalizeSafe3D(const FVector3f& Vec, const FVector3f& Fallback = FVector3f(0.0f, 0.0f, 1.0f))
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= 1.0e-8f)
		{
			return Fallback;
		}
		return Vec * (1.0f / FMath::Sqrt(LenSq));
	}
}

namespace WSFObstacleRayInternal
{
	/**
	 * 单次求交只借用射线和当前形状。高度裁剪区间由该形状的全部子部件共享，
	 * 命中顺序由距离和障碍槽位决定，局部坐标下的法线在提交时转回世界坐标。
	 */
	struct FShapeTest
	{
		const FVector3f& Start3D;
		const FVector3f& RayDelta;
		const FWSFObstacleShape25D& Shape;
		FWSFObstacleId Handle;
		FWSFSpatialRayHit3D& OutHit;
		float& BestHitT;
		float TZMin = 0.0f;
		float TZMax = 1.0f;
		float ZEnterNormalSign = 0.0f;

		// 分桶顺序与对象池顺序不同。命中距离相等时仍选槽位较小者，形状内部沿用原分解顺序。
		bool IsEarlier(float T) const
		{
			return T < BestHitT || (T == BestHitT && Handle.Value < OutHit.HitObstacleId.Value);
		}

		void RecordHit(float TEnter)
		{
			BestHitT = TEnter;
			OutHit.bBlocked = true;
			OutHit.HitFraction = TEnter;
			OutHit.HitLocation = Start3D + RayDelta * TEnter;
			OutHit.HitObstacleId = Handle;
		}

		void Test()
		{
			if (FMath::Abs(RayDelta.Z) <= 1.0e-7f)
			{
				if (Start3D.Z < Shape.BottomZ || Start3D.Z > Shape.TopZ)
				{
					return;
				}
			}
			else
			{
				const float InvDZ = 1.0f / RayDelta.Z;
				float T0 = (Shape.BottomZ - Start3D.Z) * InvDZ;
				float T1 = (Shape.TopZ - Start3D.Z) * InvDZ;
				float EnterSign = -1.0f;
				if (T0 > T1)
				{
					const float Tmp = T0;
					T0 = T1;
					T1 = Tmp;
					EnterSign = 1.0f;
				}
				if (T0 > TZMin)
				{
					TZMin = T0;
					ZEnterNormalSign = EnterSign;
				}
				TZMax = FMath::Min(TZMax, T1);
				if (TZMin > TZMax)
				{
					return;
				}
			}
			if (!IsEarlier(TZMin))
			{
				return;
			}

			if (Shape.Kind == EWSFObstacleShapeKind::Circle)
			{
				TestCircle();
			}
			else
			{
				TestBox();
			}
		}

		// 世界圆柱与箱体的局部端帽使用同一组二次方程。侧面与顶底面同时进入时沿用先前的高度裁剪结果。
		bool IntersectCylinder(FVector2f O, FVector2f D, float Radius, float& TEnter, bool& bHitCap) const
		{
			const float A = D.SizeSquared();
			const float C = O.SizeSquared() - (Radius * Radius);

			TEnter = TZMin;
			float TExit = TZMax;
			bHitCap = (ZEnterNormalSign != 0.0f);

			if (A <= 1.0e-8f)
			{
				if (C > 0.0f)
				{
					return false;
				}
			}
			else
			{
				const float HalfB = FVector2f::DotProduct(O, D);
				const float Disc = (HalfB * HalfB) - (A * C);
				if (Disc < 0.0f)
				{
					return false;
				}
				const float SqrtDisc = FMath::Sqrt(Disc);
				const float InvA = 1.0f / A;
				const float TCyl0 = (-HalfB - SqrtDisc) * InvA;
				const float TCyl1 = (-HalfB + SqrtDisc) * InvA;

				if (TCyl0 > TEnter)
				{
					TEnter = TCyl0;
					bHitCap = false;
				}
				TExit = FMath::Min(TExit, TCyl1);
			}
			return TEnter <= TExit && IsEarlier(TEnter);
		}

		void TestCircle()
		{
			const FVector2f O(Start3D.X - Shape.Center2D.X, Start3D.Y - Shape.Center2D.Y);
			const FVector2f D(RayDelta.X, RayDelta.Y);
			float TEnter;
			bool bHitCap;
			if (IntersectCylinder(O, D, Shape.Radius, TEnter, bHitCap))
			{
				RecordHit(TEnter);
				if (bHitCap && ZEnterNormalSign != 0.0f)
				{
					OutHit.HitNormal = FVector3f(0.0f, 0.0f, ZEnterNormalSign);
				}
				else
				{
					const FVector2f Radial = WSFObstacleGeometryInternal::NormalizeSafe2D(
						FVector2f(OutHit.HitLocation.X, OutHit.HitLocation.Y) - Shape.Center2D);
					OutHit.HitNormal = FVector3f(Radial.X, Radial.Y, 0.0f);
				}
			}
		}

		void TestBox()
		{
			FVector2f CoreHalf;
			float CoreR = 0.0f;
			Shape.GetEffectiveCoreBoxAndRadius(CoreHalf, CoreR);

			const FVector2f RelStart(Start3D.X - Shape.Center2D.X, Start3D.Y - Shape.Center2D.Y);
			const FVector2f Delta2D(RayDelta.X, RayDelta.Y);

			const float LocalStartX = FVector2f::DotProduct(RelStart, Shape.CachedAxisX);
			const float LocalStartY = FVector2f::DotProduct(RelStart, Shape.CachedAxisY);
			const float LocalDirX = FVector2f::DotProduct(Delta2D, Shape.CachedAxisX);
			const float LocalDirY = FVector2f::DotProduct(Delta2D, Shape.CachedAxisY);

			auto TestLocalRectPrism = [&](float HalfX, float HalfY)
			{
				float TEnter = TZMin;
				float TExit = TZMax;
				FVector3f EnterNormal = (ZEnterNormalSign != 0.0f)
					? FVector3f(0.0f, 0.0f, ZEnterNormalSign)
					: WSFObstacleGeometryInternal::NormalizeSafe3D(-RayDelta);

				auto ClipAxis = [&](float StartVal, float DirVal, float HalfExtent, FVector2f WorldAxis) -> bool
				{
					if (FMath::Abs(DirVal) <= 1.0e-7f)
					{
						return (StartVal >= -HalfExtent) && (StartVal <= HalfExtent);
					}
					const float InvD = 1.0f / DirVal;
					float T0 = (-HalfExtent - StartVal) * InvD;
					float T1 = (HalfExtent - StartVal) * InvD;
					float Sign = -1.0f;
					if (T0 > T1)
					{
						const float Tmp = T0;
						T0 = T1;
						T1 = Tmp;
						Sign = 1.0f;
					}
					if (T0 > TEnter)
					{
						TEnter = T0;
						EnterNormal = FVector3f(WorldAxis.X * Sign, WorldAxis.Y * Sign, 0.0f);
					}
					TExit = FMath::Min(TExit, T1);
					return TEnter <= TExit;
				};

				if (!ClipAxis(LocalStartX, LocalDirX, HalfX, Shape.CachedAxisX)
					|| !ClipAxis(LocalStartY, LocalDirY, HalfY, Shape.CachedAxisY))
				{
					return;
				}

				if (TEnter <= TExit && IsEarlier(TEnter))
				{
					RecordHit(TEnter);
					OutHit.HitNormal = EnterNormal;
				}
			};

			auto TestLocalCylinder = [&](float LocalCenterX, float LocalCenterY, float CylRadius)
			{
				const FVector2f O(LocalStartX - LocalCenterX, LocalStartY - LocalCenterY);
				const FVector2f D(LocalDirX, LocalDirY);
				float TEnter;
				bool bHitCap;
				if (IntersectCylinder(O, D, CylRadius, TEnter, bHitCap))
				{
					RecordHit(TEnter);
					if (bHitCap && ZEnterNormalSign != 0.0f)
					{
						OutHit.HitNormal = FVector3f(0.0f, 0.0f, ZEnterNormalSign);
					}
					else
					{
						const FVector2f LocalHit(LocalStartX + LocalDirX * TEnter - LocalCenterX, LocalStartY + LocalDirY * TEnter - LocalCenterY);
						const FVector2f LocalRadial = WSFObstacleGeometryInternal::NormalizeSafe2D(LocalHit);
						const FVector2f WorldRadial = Shape.CachedAxisX * LocalRadial.X + Shape.CachedAxisY * LocalRadial.Y;
						OutHit.HitNormal = FVector3f(WorldRadial.X, WorldRadial.Y, 0.0f);
					}
				}
			};

			if (CoreR <= 1.0e-5f)
			{
				// 标准直角 Box（AABB / OBB）
				TestLocalRectPrism(CoreHalf.X, CoreHalf.Y);
			}
			else
			{
				// 圆角矩形（Box + Radius > 0）或胶囊体（Capsule）：精确分解为 1~2 个轴向矩形柱 + 1~4 个角/端帽圆柱之并集，取最早命中 TEnter
				const bool bHasX = (CoreHalf.X > 1.0e-5f);
				const bool bHasY = (CoreHalf.Y > 1.0e-5f);
				if (bHasX)
				{
					TestLocalRectPrism(CoreHalf.X, CoreHalf.Y + CoreR);
				}
				if (bHasY)
				{
					TestLocalRectPrism(CoreHalf.X + CoreR, CoreHalf.Y);
				}
				if (bHasX && bHasY)
				{
					TestLocalCylinder(CoreHalf.X, CoreHalf.Y, CoreR);
					TestLocalCylinder(CoreHalf.X, -CoreHalf.Y, CoreR);
					TestLocalCylinder(-CoreHalf.X, CoreHalf.Y, CoreR);
					TestLocalCylinder(-CoreHalf.X, -CoreHalf.Y, CoreR);
				}
				else if (bHasX)
				{
					TestLocalCylinder(-CoreHalf.X, 0.0f, CoreR);
					TestLocalCylinder(CoreHalf.X, 0.0f, CoreR);
				}
				else if (bHasY)
				{
					TestLocalCylinder(0.0f, -CoreHalf.Y, CoreR);
					TestLocalCylinder(0.0f, CoreHalf.Y, CoreR);
				}
				else
				{
					TestLocalCylinder(0.0f, 0.0f, CoreR);
				}
			}
		}
	};
}

bool FWSFObstacleField25D::RaycastShapes3D(
	const FVector3f& Start3D,
	const FVector3f& End3D,
	uint8 BlockingLayerMask,
	FWSFSpatialRayHit3D& OutHit) const
{
	OutHit = FWSFSpatialRayHit3D();

	const FVector3f RayDelta = End3D - Start3D;
	FIntRect Bounds(0, 0, 0, 0);
	if (!HasActiveShapeLayers(BlockingLayerMask) || RayDelta.SizeSquared() <= 1.0e-10f
		|| HasUnobstructedInteractionRect({Start3D.X, Start3D.Y}, {End3D.X, End3D.Y}, &Bounds))
	{
		return false;
	}

	float BestHitT = 2.0f;

	auto TestSingleShape3D = [&](FWSFObstacleId Handle, const FWSFObstacleShape25D& Shape)
	{
		if (!Shape.bEnabled || (Shape.CollisionLayerMask & BlockingLayerMask) == 0)
		{
			return;
		}

		WSFObstacleRayInternal::FShapeTest Candidate{Start3D, RayDelta, Shape, Handle, OutHit, BestHitT};
		Candidate.Test();
	};

	// 形状桶按行连续。短射线只读其包围盒覆盖的各段，无需分配候选数组。
	// 对场外射线、形状很少或跨格重复过多的场地回退一次有序扫描，限制最坏开销。
	// 长墙会在多个相邻格反复出现。读取桶下标和跳过重复句柄的成本低于一次三维求交，
	// 分别限制读桶数与精判次数，既能处理门洞两侧长墙，也避免在巨大重复区域扫描整张图。
	int32 ShapeBudget = AliveObstacleHandles.Num();
	int32 ReadBudget = 4 * ShapeBudget;
	if (ShapeBudget > 1 && Bounds.Height() > 0 && Bounds.Height() < ReadBudget)
	{
		FWSFObstacleId Previous;
		for (int32 Y = Bounds.Min.Y; Y < Bounds.Max.Y; ++Y)
		{
			const int32 Start = ShapeCellOffsets[Y * GridWidth + Bounds.Min.X];
			const int32 End = ShapeCellOffsets[Y * GridWidth + Bounds.Max.X];
			ReadBudget -= End - Start;
			if (ReadBudget < 0)
			{
				ShapeBudget = 0;
				break;
			}
			for (int32 I = Start; I < End; ++I)
			{
				const FWSFObstacleId Handle = ShapeCellHandles[I];
				if (Handle != Previous)
				{
					TestSingleShape3D(Handle, *Obstacles.TryGet(Handle));
					Previous = Handle;
					if (--ShapeBudget == 0)
					{
						break;
					}
				}
			}
			if (ShapeBudget == 0)
			{
				break;
			}
		}
	}
	else
	{
		ShapeBudget = 0;
	}
	if (ShapeBudget == 0)
	{
		ForEachObstacle(TestSingleShape3D);
	}

	if (OutHit.bBlocked && GridWidth > 0 && GridHeight > 0 && CellSize > KINDA_SMALL_NUMBER)
	{
		const float InvCell = 1.0f / CellSize;
		const int32 CX = FMath::FloorToInt((OutHit.HitLocation.X - Origin2D.X) * InvCell);
		const int32 CY = FMath::FloorToInt((OutHit.HitLocation.Y - Origin2D.Y) * InvCell);
		if (CX >= 0 && CX < GridWidth && CY >= 0 && CY < GridHeight)
		{
			OutHit.BlockedCell = FIntPoint(CX, CY);
		}
	}

	return OutHit.bBlocked;
}

bool FWSFObstacleField25D::RaycastBattleFieldAndShapes3D(
	const FWSFBattleField25D& Field,
	const FVector3f& Start3D,
	const FVector3f& End3D,
	float TerrainRidgeClearanceCm,
	uint8 ShapeBlockingLayerMask,
	FWSFSpatialRayHit3D& OutHit) const
{
	OutHit = FWSFSpatialRayHit3D();

	float TerrainHitFraction = 1.0f;
	FIntPoint TerrainBlockedCell(INDEX_NONE, INDEX_NONE);
	const bool bHitTerrain = Field.RaycastHeightField25D(
		Start3D,
		End3D,
		TerrainRidgeClearanceCm,
		TerrainHitFraction,
		TerrainBlockedCell);

	FWSFSpatialRayHit3D ShapeHit;
	const bool bHitShape = RaycastShapes3D(Start3D, End3D, ShapeBlockingLayerMask, ShapeHit);

	if (!bHitTerrain && !bHitShape)
	{
		return false;
	}

	// 同距离时保留实体障碍的句柄和法线，地形只在更早命中时取代它。
	if (bHitShape && (!bHitTerrain || ShapeHit.HitFraction <= TerrainHitFraction))
	{
		OutHit = ShapeHit;
		return true;
	}

	OutHit.bBlocked = true;
	OutHit.HitFraction = TerrainHitFraction;
	OutHit.HitLocation = FMath::Lerp(Start3D, End3D, TerrainHitFraction);
	OutHit.BlockedCell = TerrainBlockedCell;
	OutHit.HitObstacleId = FWSFObstacleId::Invalid();

	const FVector2f SlopeGrad = Field.SampleSlopeGradient(FVector2f(OutHit.HitLocation.X, OutHit.HitLocation.Y));
	OutHit.HitNormal = WSFObstacleGeometryInternal::NormalizeSafe3D(FVector3f(-SlopeGrad.X, -SlopeGrad.Y, 1.0f));
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
