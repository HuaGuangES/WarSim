// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "BattleField/WSFBattleField25D.h"
#include "HAL/UnrealMemory.h"

/**
 * 单次水文或元素更新的半开区间。每行合并为一段，包含可能写到的邻格。
 * 跨行的连续块按整行放宽，行内相隔的活动点保留中间走廊。依旧先 Y 后 X，
 * 不会因分块顺序改变漫灌的浮点累加顺序或火焰传播的随机数消耗顺序。
 * 独立使用求解器时没有外部写入记录，默认沿用全图路径。
 */
struct FWSFEnvironmentRows
{
	explicit FWSFEnvironmentRows(const FWSFBattleField25D& Field, TArray<FIntPoint>* InSpans = nullptr)
		: Width(Field.GridWidth), Height(Field.GridHeight), First(InSpans ? Height : 0),
		  End(InSpans ? 0 : Height), Spans(InSpans)
	{
	}

	const int32 Width;
	const int32 Height;
	int32 First;
	int32 End;

	bool IsEmpty() const { return First >= End; }
	bool IsFull() const { return Spans == nullptr; }
	void UseFullGrid()
	{
		First = 0;
		End = Height;
		Spans = nullptr;
	}

	/** BeginIndex、LastIndex 均含端点。扩展至多 16 格，扩展前先裁剪剩余空间。 */
	void Include(int32 BeginIndex, int32 LastIndex, int32 Margin)
	{
		if (IsFull()) { return; }
		const int32 Y0 = BeginIndex / Width;
		const int32 Y1 = LastIndex / Width;
		const int32 Top = FMath::Max(0, Y0 - Margin);
		const int32 Bottom = Y1 + 1 + FMath::Min(Margin, Height - Y1 - 1);
		const int32 Left = Y0 == Y1 ? FMath::Max(0, BeginIndex % Width - Margin) : 0;
		const int32 Right = Y0 == Y1 ? FMath::Min(Width, LastIndex % Width + 1 + Margin) : Width;
		// 极窄高图逐行索引比实际格子更贵。连续活动覆盖整图时也直接使用原来的循环。
		if (Width < 8 || (Top == 0 && Bottom == Height && Left == 0 && Right == Width))
		{
			UseFullGrid();
			return;
		}
		if (IsEmpty())
		{
			Spans->Reset(Height);
			Spans->AddZeroed(Height);
		}
		First = FMath::Min(First, Top);
		End = FMath::Max(End, Bottom);
		for (int32 Y = Top; Y < Bottom; ++Y)
		{
			FIntPoint& Range = (*Spans)[Y];
			Range.X = Range.Y == 0 ? Left : FMath::Min(Range.X, Left);
			Range.Y = FMath::Max(Range.Y, Right);
		}
	}

	FORCEINLINE FIntPoint Range(int32 Y) const
	{
		return Spans ? (*Spans)[Y] : FIntPoint(0, Width);
	}

	/** 水量差分或待点火请求只在本次可读写的区间内使用。 */
	template<typename T>
	void Clear(TArray<T>& Buffer) const
	{
		if (IsFull())
		{
			FMemory::Memzero(Buffer.GetData(), SIZE_T(Width) * Height * sizeof(T));
			return;
		}
		for (int32 Y = First; Y < End; ++Y)
		{
			const FIntPoint Span = Range(Y);
			if (Span.X < Span.Y)
			{
				FMemory::Memzero(Buffer.GetData() + Y * Width + Span.X, SIZE_T(Span.Y - Span.X) * sizeof(T));
			}
		}
	}

private:
	TArray<FIntPoint>* Spans;
};
