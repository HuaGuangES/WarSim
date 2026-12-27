// Copyright WarSim Team. All Rights Reserved.

#include "Camera/WSFBattleTerrainPicking.h"

#include "BattleField/WSFBattleField25D.h"

/**
 * @file WSFBattleTerrainPicking.cpp
 * @brief 以格心线为界遍历双线性面片，按射线先后顺序求首个交点。边缘半格沿用最近的格心高度。
 */
namespace WSFBattleGroundPicking
{
	/** 转入以第一个格心为零点的连续坐标。射线参数是沿 Z 轴下降的厘米数。 */
	struct FSamplingAxis
	{
		double Start;
		double Delta;
		int32 Lower = 0;

		bool Clip(int32 Count, double& Near, double& Far) const
		{
			if (Delta == 0.0)
			{
				return Start >= -0.5 && Start < Count - 0.5;
			}
			const double A = (-0.5 - Start) / Delta;
			const double B = (Count - 0.5 - Start) / Delta;
			Near = FMath::Max(Near, FMath::Min(A, B));
			Far = FMath::Min(Far, FMath::Max(A, B));
			return Near < Far;
		}

		double NextBoundary() const
		{
			return Delta == 0.0 ? WORLD_MAX : (Lower + (Delta > 0.0 ? 1 : 0) - Start) / Delta;
		}

		double Fraction(double T) const
		{
			return FMath::Clamp(Start + T * Delta - Lower, 0.0, 1.0);
		}
	};

	/**
	 * 面片内高度差为 A·t² + B·t + C，t 是当前段上的比例。若两个端点都在地表上方，
	 * 段内仍可能先入后出。按一次项的符号选择等价的求根形式，避免两个接近的数相减。
	 */
	static bool FirstContact(double A, double B, double C, double& Fraction)
	{
		constexpr double Tolerance = 1.e-7;
		if (C <= Tolerance)
		{
			Fraction = 0.0;
			return true;
		}
		// 垂直视线、沿格轴观察或平面地表均为一次方程，竖直射线无需在整个世界高度上二分。
		if (A == 0.0)
		{
			if (B >= 0.0 || C > -B)
			{
				return false;
			}
			Fraction = -C / B;
			return true;
		}
		// 两端都在上方时，只有开口向上且极小值落在段内才可能相交。
		if (A + B + C > Tolerance && (A < 0.0 || B >= 0.0 || -B >= 2.0 * A))
		{
			return false;
		}
		const double Product = 4.0 * A * C;
		const double Discriminant = B * B - Product;
		if (Discriminant < -1.e-13 * (B * B + FMath::Abs(Product)))
		{
			return false;
		}
		const double Root = FMath::Sqrt(FMath::Max(0.0, Discriminant));
		Fraction = B < 0.0 ? 2.0 * C / (Root - B) : (-B - Root) / (2.0 * A);
		return Fraction >= 0.0 && Fraction <= 1.0;
	}

	bool IntersectHeightField(const FWSFBattleField25D& Field, const FVector& Start,
		const FVector& Direction, FVector& OutHit)
	{
		if (!Field.IsValidGrid() || Start.ContainsNaN() || Direction.ContainsNaN() || Direction.Z >= -UE_DOUBLE_SMALL_NUMBER)
		{
			return false;
		}
		const FVector Ray = Direction / -Direction.Z;
		FSamplingAxis X{ (Start.X - Field.Origin2D.X) / Field.CellSize - 0.5, Ray.X / Field.CellSize };
		FSamplingAxis Y{ (Start.Y - Field.Origin2D.Y) / Field.CellSize - 0.5, Ray.Y / Field.CellSize };
		double Near = 0.0, Far = WORLD_MAX;
		if (!X.Clip(Field.GridWidth, Near, Far) || !Y.Clip(Field.GridHeight, Near, Far))
		{
			return false;
		}
		X.Lower = FMath::FloorToInt(X.Start + X.Delta * Near);
		Y.Lower = FMath::FloorToInt(Y.Start + Y.Delta * Near);
		const int32 Limit = Field.GridWidth + Field.GridHeight + 4;
		for (int32 I = 0; I < Limit && Near < Far; ++I)
		{
			const double NextX = X.NextBoundary();
			const double NextY = Y.NextBoundary();
			const double End = FMath::Min3(Far, NextX, NextY);
			if (End > Near)
			{
				const int32 X0 = FMath::Clamp(X.Lower, 0, Field.GridWidth - 1);
				const int32 X1 = FMath::Clamp(X.Lower + 1, 0, Field.GridWidth - 1);
				const int32 Y0 = FMath::Clamp(Y.Lower, 0, Field.GridHeight - 1);
				const int32 Y1 = FMath::Clamp(Y.Lower + 1, 0, Field.GridHeight - 1);
				const double H = Field.GetCell(X0, Y0).BaseHeight;
				const double HX = Field.GetCell(X1, Y0).BaseHeight - H;
				const double HY = Field.GetCell(X0, Y1).BaseHeight - H;
				const double HXY = Field.GetCell(X1, Y1).BaseHeight - H - HX - HY;
				const double U = X.Fraction(Near), V = Y.Fraction(Near);
				const double DU = X.Fraction(End) - U, DV = Y.Fraction(End) - V;
				const double A = -HXY * DU * DV;
				const double B = Near - End - HX * DU - HY * DV - HXY * (U * DV + V * DU);
				const double C = Start.Z - Near - (H + HX * U + HY * V + HXY * U * V);
				if (C < -1.e-7)
				{
					return false;
				}
				double Fraction;
				if (FirstContact(A, B, C, Fraction))
				{
					const FVector Point = Start + Ray * FMath::Lerp(Near, End, Fraction);
					if (!Field.IsValidCell(Field.WorldToCell(FVector2f(Point.X, Point.Y))))
					{
						return false;
					}
					OutHit = Point;
					return true;
				}
				Near = End;
			}

			// 射线经过格心交点时两个方向同时跨界，起点恰在格心线且向负方向时跳过零长度段。
			if (NextX <= End)
			{
				X.Lower += X.Delta > 0.0 ? 1 : -1;
			}
			if (NextY <= End)
			{
				Y.Lower += Y.Delta > 0.0 ? 1 : -1;
			}
		}
		return false;
	}
}
