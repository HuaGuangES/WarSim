// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace WSFCityProjection
{
	/** 原点为首格左下角，格子边界左闭右开。鼠标落在负侧时不能向零截断。 */
	inline FIntPoint CellAt(FVector2f Local, FVector2f Origin, float Spacing)
	{
		const FVector2f Index = (Local - Origin) / Spacing;
		return FIntPoint(FMath::FloorToInt(Index.X), FMath::FloorToInt(Index.Y));
	}

	inline FVector2f Center(FVector2f Origin, float Spacing, FIntPoint Anchor, FIntPoint Size)
	{
		return Origin + FVector2f(Anchor.X + Size.X * .5f, Anchor.Y + Size.Y * .5f) * Spacing;
	}

	/** 同一张城市地形可放在任意世界位置。先将地面首交点转回 Pawn 局部坐标，再检查建设区域。 */
	inline FIntPoint HitCell(const FVector& WorldHit, const FTransform& PawnTransform,
		FVector2f Origin, float Spacing, FIntPoint Size)
	{
		const FVector Local = PawnTransform.InverseTransformPosition(WorldHit);
		if (Local.ContainsNaN()) { return FIntPoint(-1, -1); }
		const FIntPoint Cell = CellAt(FVector2f(Local.X, Local.Y), Origin, Spacing);
		return Cell.X >= 0 && Cell.Y >= 0 && Cell.X < Size.X && Cell.Y < Size.Y ? Cell : FIntPoint(-1, -1);
	}

	/** 单条格边的斜率变化超过线宽时继续细分。平坦区域只需一个细长实例，起伏处两端分别贴地。 */
	inline void AddEdge(TArray<FTransform>& Lines, FVector2f From, FVector2f To, float Width, float Lift,
		TFunctionRef<float(FVector2f)> Sample)
	{
		auto Point = [&](FVector2f XY) { return FVector(XY.X, XY.Y, Sample(XY) + Lift); };
		auto Segment = [&](auto&& Self, FVector A, FVector B, int32 Depth) -> void
		{
			const FVector Mid = (A + B) * .5;
			if (Depth > 0)
			{
				const FVector Ground = Point(FVector2f(Mid.X, Mid.Y));
				if (FMath::Abs(Ground.Z - Mid.Z) > Width * .5)
				{
					Self(Self, A, Ground, Depth - 1);
					Self(Self, Ground, B, Depth - 1);
					return;
				}
			}
			const FVector Delta = B - A;
			Lines.Emplace(Delta.Rotation(), Mid, FVector(Delta.Size() + Width * .25, Width, Width) / 100.);
		};
		Segment(Segment, Point(From), Point(To), 5);
	}

	/** 大城只绘制当前操作区域的细网格，保留内部余量以免鼠标每移动一格便重建实例。 */
	inline FIntRect Window(FIntRect Current, FIntPoint Size, FIntPoint Target)
	{
		constexpr int32 Span = 32;
		constexpr int32 Margin = 4;
		FIntRect Inner = Current;
		Inner.InflateRect(-Margin);
		if (Inner.Contains(Target)) { return Current; }
		const FIntPoint Extent(FMath::Min(Size.X, Span), FMath::Min(Size.Y, Span));
		const FIntPoint Min(FMath::Clamp(Target.X - Span / 2, 0, Size.X - Extent.X),
			FMath::Clamp(Target.Y - Span / 2, 0, Size.Y - Extent.Y));
		return FIntRect(Min, Min + Extent);
	}
}
