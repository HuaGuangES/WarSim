// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/** 画布坐标以像素计。只传入观察方可见的名牌，避免隐藏单位挤开名牌泄露位置。 */
namespace WSFBattlePlates
{
	struct FPlate
	{
		FVector2D Anchor;
		int32 Index;
		bool bHero;
		bool bSelected;
		FVector2D Corner = FVector2D::ZeroVector;

		double Width() const { return bHero ? 158.0 : 114.0; }
		double Height() const { return bHero ? 50.0 : 34.0; }
	};

	// 两侧各自保存可见对象的索引，常规会战无需为名牌布局逐帧分配堆内存。
	using FColumn = TArray<FPlate, TInlineAllocator<16>>;

	/** 先向下排开，再自底向上回收越界部分。相同高度用原始索引决定顺序，防止两行相互穿插。 */
	inline void Pack(FColumn& Plates, bool bLeft, double Edge, double Top, double Bottom)
	{
		constexpr double Gap = 6.0;
		double Space = Bottom - Top + Gap;
		// 超出画布容量时优先保留选中军团和主将。先筛选再排序，耗时仅随可显示行数增长。
		FColumn Visible;
		for (int32 Priority = 0; Priority < 3; ++Priority)
		{
			for (const auto& Plate : Plates)
			{
				const double Cost = Plate.Height() + Gap;
				if (Cost <= Space && (Plate.bSelected ? 0 : Plate.bHero ? 1 : 2) == Priority)
				{
					Space -= Cost;
					Visible.Add(Plate);
				}
			}
		}
		Plates = MoveTemp(Visible);
		Plates.Sort([](const FPlate& A, const FPlate& B)
		{
			if (A.Anchor.Y != B.Anchor.Y) { return A.Anchor.Y < B.Anchor.Y; }
			if (A.bHero != B.bHero) { return A.bHero; }
			return A.Index < B.Index;
		});
		for (auto& Plate : Plates)
		{
			Plate.Corner.X = bLeft ? Edge - Plate.Width() : Edge;
			Plate.Corner.Y = FMath::Max(Top, Plate.Anchor.Y - Plate.Height() * 0.5);
			Top = Plate.Corner.Y + Plate.Height() + Gap;
		}
		for (int32 I = Plates.Num() - 1; I >= 0; --I)
		{
			auto& Plate = Plates[I];
			Plate.Corner.Y = FMath::Min(Plate.Corner.Y, Bottom - Plate.Height());
			Bottom = Plate.Corner.Y - Gap;
		}
	}

	/** 稀疏且无碰撞时保留原投影。密集时两军分列在交战区外沿，给瞄准和观察接触面留出空间。 */
	inline bool Arrange(FColumn& Left, FColumn& Right, double Width, double Height, bool bDrawer)
	{
		const double RightLimit = Width - (bDrawer ? 304.0 : 8.0);
		const double Bottom = Height - 86.0;
		if (RightLimit < 340.0 || Bottom < 100.0)
		{
			Left.Reset();
			Right.Reset();
			return false;
		}
		double MinX = RightLimit, MaxX = 0;
		bool bSeparate = Left.Num() + Right.Num() > 6;
		TArray<FBox2D, TInlineAllocator<6>> Bounds;
		for (auto* Column : { &Left, &Right })
		{
			for (auto& Plate : *Column)
			{
				MinX = FMath::Min(MinX, Plate.Anchor.X);
				MaxX = FMath::Max(MaxX, Plate.Anchor.X);
				if (bSeparate) { continue; }
				const FVector2D Size(Plate.Width(), Plate.Height());
				Plate.Corner = Plate.Anchor - FVector2D(Size.X * .5, Plate.bHero ? Size.Y + 30 : Size.Y * .5);
				const FBox2D Box(Plate.Corner - FVector2D(3, 3), Plate.Corner + Size + FVector2D(3, 3));
				bSeparate = Box.Min.X < 0 || Box.Max.X > RightLimit || Box.Min.Y < 46 || Box.Max.Y > Bottom
					|| Bounds.ContainsByPredicate([&](const FBox2D& Other) { return Other.Intersect(Box); });
				Bounds.Add(Box);
			}
		}
		if (bSeparate)
		{
			const double Center = FMath::Clamp((MinX + MaxX) * .5, 172.0, RightLimit - 164.0);
			const double L = FMath::Clamp(MinX - 68, 166.0, Center - 6);
			const double R = FMath::Clamp(MaxX + 68, Center + 6, RightLimit - 158);
			const double CompassLeft = Width - (bDrawer ? 418.0 : 126.0);
			Pack(Left, true, L, L > CompassLeft ? 158.0 : 46.0, Bottom);
			Pack(Right, false, R, R + 158 > CompassLeft ? 158.0 : 46.0, Bottom);
		}
		return bSeparate;
	}
}
