// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace WSFTerrainBrush
{
	/**
	 * 权重图与植被密度图共用的 3 × 3 平滑窗口。按 Y 递增处理，每次写入当前行前
	 * 先读取下一行，上一行尚保留盖章前的数据。内存只和笔刷宽度有关，与图高无关。
	 */
	template<typename T>
	class TMaskRows
	{
	public:
		void Initialize(FIntRect Bounds, int32 Width, int32 Height)
		{
			Area = FIntRect(FMath::Max(0, Bounds.Min.X - 1), FMath::Max(0, Bounds.Min.Y - 1),
				FMath::Min(Width, Bounds.Max.X + 1), FMath::Min(Height, Bounds.Max.Y + 1));
			NextY = Area.Min.Y;
			for (auto& Row : Rows) { Row.SetNumUninitialized(Area.Width()); }
		}

		template<typename FRead>
		void Prepare(int32 Y, FRead&& Read)
		{
			for (; NextY <= Y + 1 && NextY < Area.Max.Y; ++NextY)
			{
				auto& Row = Rows[NextY % 3];
				for (int32 X = Area.Min.X; X < Area.Max.X; ++X) { Row[X - Area.Min.X] = Read(X, NextY); }
			}
		}

		/** 返回实际邻域的总权重。地图边缘不补零，使平坦区域在最外圈也保持常量。 */
		template<typename FAccumulate>
		int32 Accumulate(int32 X, int32 Y, FAccumulate&& Add) const
		{
			int32 Total = 0;
			for (int32 J = FMath::Max(Area.Min.Y, Y - 1); J <= FMath::Min(Area.Max.Y - 1, Y + 1); ++J)
			{
				const auto& Row = Rows[J % 3];
				for (int32 I = FMath::Max(Area.Min.X, X - 1); I <= FMath::Min(Area.Max.X - 1, X + 1); ++I)
				{
					const int32 Weight = (J == Y ? 2 : 1) * (I == X ? 2 : 1);
					Add(Row[I - Area.Min.X], Weight);
					Total += Weight;
				}
			}
			return Total;
		}

	private:
		FIntRect Area;
		int32 NextY = 0;
		TArray<T, TInlineAllocator<16>> Rows[3];
	};
}
