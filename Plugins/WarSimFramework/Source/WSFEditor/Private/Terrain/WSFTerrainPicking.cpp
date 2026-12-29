// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"
#include "BattleField/WSFBattleField25D.h"

/**
 * @file WSFTerrainPicking.cpp
 * @brief 视口拾取只访问射线穿过的格间曲面。外围半格沿用最近格心，
 *        与战场采样一致。正交顶视和透视共用同一入口。
 */

namespace WSFTerrainEditor
{
	/** 距离按射线参数计量，平行于某个坐标轴时该方向永不换格。 */
	struct FAxis
	{
		double Next = TNumericLimits<double>::Max();
		double Step = TNumericLimits<double>::Max();

		void Init(double Position, double Direction, double Begin)
		{
			if (Direction == 0)
			{
				return;
			}
			const double Local = Position + Direction * Begin - 0.5;
			const double Edge = Direction > 0 ? FMath::FloorToDouble(Local) + 1 : FMath::CeilToDouble(Local) - 1;
			Next = Begin + (Edge - Local) / Direction;
			Step = 1.0 / FMath::Abs(Direction);
		}
	};

	bool Trace(const FWSFBattleField25D& Field, const FRay& Ray, double& OutDepth)
	{
		if (!Field.IsValidGrid() || !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN() || Ray.Direction.ContainsNaN()
			|| Ray.Origin.ContainsNaN() || Ray.Direction.IsNearlyZero())
		{
			return false;
		}

		// 先裁剪 XY，避免从视口远平面一直遍历到地形。竖直射线只需一次采样。
		double Begin = 0;
		double End = TNumericLimits<double>::Max();
		const FVector2D P = (FVector2D(Ray.Origin) - FVector2D(Field.Origin2D)) / Field.CellSize;
		const FVector2D D = FVector2D(Ray.Direction) / Field.CellSize;
		auto Clip = [&](double Start, double Delta, int32 Limit)
		{
			if (Delta == 0)
			{
				return Start >= 0 && Start < Limit;
			}
			const double A = -Start / Delta;
			const double B = (Limit - Start) / Delta;
			Begin = FMath::Max(Begin, FMath::Min(A, B));
			End = FMath::Min(End, FMath::Max(A, B));
			return Begin <= End;
		};
		if (!Clip(P.X, D.X, Field.GridWidth) || !Clip(P.Y, D.Y, Field.GridHeight))
		{
			return false;
		}
		if (D.X == 0 && D.Y == 0)
		{
			OutDepth = (Field.SampleGroundHeight(FVector2f(Ray.Origin.X, Ray.Origin.Y)) - Ray.Origin.Z) / Ray.Direction.Z;
			return OutDepth >= 0;
		}

		FAxis X, Y;
		X.Init(P.X, D.X, Begin);
		Y.Init(P.Y, D.Y, Begin);
		auto Difference = [&](double T)
		{
			const FVector Point = Ray.PointAt(T);
			return Point.Z - Field.SampleGroundHeight(FVector2f(Point.X, Point.Y));
		};

		// 同一格间曲面上的高差是二次式。过鞍面时两端可能同号，在极值处分段，
		// 逐段按前后顺序二分，可拾取第一处交点，避免笔刷跳到山脊背面。
		double Left = Difference(Begin);
		for (int64 Count = int64(Field.GridWidth) + Field.GridHeight + 2; Count > 0; --Count)
		{
			const double Next = FMath::Min3(End, X.Next, Y.Next);
			const double Right = Difference(Next);
			const double Mid = Difference((Begin + Next) * 0.5);
			const double A = 2 * (Left + Right - 2 * Mid);
			const double Turn = A != 0 ? (A + Left - Right) / (2 * A) : 0;
			auto Find = [&](double From, double To, double Start, double Finish)
			{
				if ((Start > 0 && Finish > 0) || (Start < 0 && Finish < 0))
				{
					return false;
				}
				if (Start == 0)
				{
					OutDepth = From;
					return true;
				}
				for (int32 Step = 0; Step < 36 && To - From > 0.001; ++Step)
				{
					const double Half = (From + To) * 0.5;
					if (Difference(Half) * Start > 0)
					{
						From = Half;
					}
					else
					{
						To = Half;
					}
				}
				OutDepth = To;
				return true;
			};
			if (Turn > 0 && Turn < 1)
			{
				const double Cut = Begin + (Next - Begin) * Turn;
				const double Value = Difference(Cut);
				if (Find(Begin, Cut, Left, Value) || Find(Cut, Next, Value, Right))
				{
					return true;
				}
			}
			else if (Find(Begin, Next, Left, Right))
			{
				return true;
			}
			if (Next >= End)
			{
				break;
			}
			if (X.Next <= Next)
			{
				X.Next += X.Step;
			}
			if (Y.Next <= Next)
			{
				Y.Next += Y.Step;
			}
			Begin = Next;
			Left = Right;
		}
		return false;
	}
}
