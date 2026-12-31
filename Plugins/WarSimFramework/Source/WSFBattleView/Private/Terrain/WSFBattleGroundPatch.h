// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "BattleField/WSFBattleField25D.h"

/**
 * @file WSFBattleGroundPatch.h
 * @brief 根据格心之间的双线性高度差选择局部三角剖分，四条外边保持完整。
 */

namespace WSFBattleGroundPatch
{
	/** 每档将允许的边长乘积缩小为上档的四分之一。限制极端形变下单格的几何开销。 */
	constexpr int32 MaxLevel = 3;
	constexpr double MidpointToleranceCm = 10.0;

	/** 四角按左下、右下、左上、右上排列。双线性曲面与对角线中点的高差恰为混合差的四分之一。 */
	inline uint8 ChooseLevel(const FWSFBattleField25D& Field, int32 X, int32 Y)
	{
		const double H00 = Field.GetCell(X, Y).BaseHeight;
		const double H10 = Field.GetCell(X + 1, Y).BaseHeight;
		const double H01 = Field.GetCell(X, Y + 1).BaseHeight;
		const double H11 = Field.GetCell(X + 1, Y + 1).BaseHeight;
		double Error = FMath::Abs(H00 + H11 - H10 - H01) * 0.25;
		uint8 Level = 0;
		while (Error > MidpointToleranceCm && Level < MaxLevel)
		{
			Error *= 0.25;
			++Level;
		}
		return Level;
	}

	/** 同档格子共用只读模板。前四个点引用已有格心，后续点全部在格内，不产生跨格悬挂顶点。 */
	struct FPattern
	{
		TArray<FVector2f> Points;
		TArray<FIntVector> Triangles;

		explicit FPattern(int32 Level)
		{
			Points = { FVector2f(0, 0), FVector2f(1, 0), FVector2f(0, 1), FVector2f(1, 1) };
			TMap<FIntPoint, int32> Midpoints;
			const float Limit = 1.0f / static_cast<float>(1 << (2 * Level));
			Split(0, 3, 1, Limit, Midpoints);
			Split(0, 2, 3, Limit, Midpoints);
		}

	private:
		/** 边中点误差与 |Δu × Δv| 成正比。优先二分误差最大的边，水平和竖直边误差恒为零。 */
		void Split(int32 A, int32 B, int32 C, float Limit, TMap<FIntPoint, int32>& Midpoints)
		{
			const int32 Corners[] = { A, B, C };
			int32 Edge = INDEX_NONE;
			float Largest = Limit;
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const FVector2f Delta = Points[Corners[Index]] - Points[Corners[(Index + 1) % 3]];
				const float Weight = FMath::Abs(Delta.X * Delta.Y);
				if (Weight > Largest)
				{
					Largest = Weight;
					Edge = Index;
				}
			}

			if (Edge == INDEX_NONE)
			{
				Triangles.Emplace(A, B, C);
				return;
			}

			// 相邻三角形沿同一条边拆分时复用中点，循环置换顶点保持原始绕序。
			const int32 From = Corners[Edge];
			const int32 To = Corners[(Edge + 1) % 3];
			const int32 Opposite = Corners[(Edge + 2) % 3];
			const FIntPoint Key(FMath::Min(From, To), FMath::Max(From, To));
			int32& Slot = Midpoints.FindOrAdd(Key, INDEX_NONE);
			if (Slot == INDEX_NONE)
			{
				Slot = Points.Add((Points[From] + Points[To]) * 0.5f);
			}
			const int32 Middle = Slot;
			Split(From, Middle, Opposite, Limit, Midpoints);
			Split(Middle, To, Opposite, Limit, Midpoints);
		}
	};

	inline const FPattern& GetPattern(uint8 Level)
	{
		static const FPattern Patterns[] = { FPattern(0), FPattern(1), FPattern(2), FPattern(3) };
		static_assert(UE_ARRAY_COUNT(Patterns) == MaxLevel + 1);
		return Patterns[Level];
	}

	/** 单份全图网格预算。预览和战斗共用同一上限，战局有冰水时最多各一份地面与水面。 */
	constexpr int64 MeshTriangleBudget = 3000000;

	inline bool CanPreviewGrid(int32 Width, int32 Height)
	{
		return Width > 0 && Height > 0 && (int64(Width) + 1) * (int64(Height) + 1) <= MeshTriangleBudget / 2;
	}

	/** 使用真实模板和外圈半格计数。仅访问四档直方图，在分配顶点、法线和碰撞前测算极端地图。 */
	inline int64 CountTriangles(int32 Width, int32 Height, TConstArrayView<int32> Counts, int32 Limit)
	{
		check(Counts.Num() == MaxLevel + 1 && Limit >= 0 && Limit <= MaxLevel);
		int64 Triangles = 4 * (int64(Width) + Height);
		for (int32 Level = 0; Level <= MaxLevel; ++Level)
		{
			const auto& Pattern = GetPattern(static_cast<uint8>(FMath::Min(Level, Limit)));
			Triangles += int64(Counts[Level]) * Pattern.Triangles.Num();
		}
		return Triangles;
	}

	/**
	 * 传入每档请求的格间面片数，从最高精度开始试算，选出预算内的最高全局上限。
	 * 外圈半格合计 2 × (宽 + 高) 个四边形。内部按模板实际面数计费，不对平地预留高档开销。
	 * 调用前已核对基础网格容量，因此即使全部回退到第零档也能完整覆盖地图。
	 */
	inline uint8 ChooseMeshLimit(int32 Width, int32 Height, TConstArrayView<int32> Counts)
	{
		check(Counts.Num() == MaxLevel + 1);
		for (int32 Limit = MaxLevel; Limit > 0; --Limit)
		{
			if (CountTriangles(Width, Height, Counts, Limit) <= MeshTriangleBudget)
			{
				return static_cast<uint8>(Limit);
			}
		}
		return 0;
	}
}
