// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFWaterWorks.h"

#include "BattleField/WSFBattleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterWorks)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFWaterWorks::Validate(const FWSFBattleField25D& Field, FString& Error) const
{
	if (!Field.IsValidGrid())
	{
		Error = TEXT("水利设施需要有效的场地");
		return false;
	}
	return Validate(Field.GridWidth, Field.GridHeight, Error);
}

bool FWSFWaterWorks::Validate(int32 Width, int32 Height, FString& Error) const
{
	Error.Reset();
	if (!WSFGridDimensions::CheckedBattleCellCount(Width, Height))
	{
		Error = TEXT("水利设施的场地尺寸无效");
		return false;
	}
	auto Inside = [Width, Height](FIntPoint P)
	{
		return P.X >= 0 && P.Y >= 0 && P.X < Width && P.Y < Height;
	};
	// 统一用两侧格号较小的一侧登记，反向铺设不能绕过冲突校验。按段比较，不按场地分配掩码。
	struct FSpan { FIntPoint First, Last; bool bAcrossX; int32 Id; };
	TArray<FSpan> Spans;
	int64 EdgeCount = 0;
	for (const auto& Item : Items)
	{
		const FIntPoint D = Item.Direction;
		const bool bAcrossX = (D.X == 1 || D.X == -1) && D.Y == 0;
		const bool bAcrossY = (D.Y == 1 || D.Y == -1) && D.X == 0;
		const bool bAlongX = Item.Kind == EWSFWaterWorkKind::Drain ? bAcrossX : bAcrossY;
		if ((!bAcrossX && !bAcrossY) || !Inside(Item.First) || !Inside(Item.Last)
			|| !Inside(Item.First + D) || !Inside(Item.Last + D)
			|| Item.First.X > Item.Last.X || Item.First.Y > Item.Last.Y
			|| (bAlongX ? Item.First.Y != Item.Last.Y : Item.First.X != Item.Last.X))
		{
			Error = FString::Printf(TEXT("水利设施 %d 的格号、跨度或过水方向无效"), Item.Id);
			return false;
		}
		EdgeCount += int64(Item.Last.X - Item.First.X) + (Item.Last.Y - Item.First.Y) + 1;
		if (Item.Id <= 0 || Item.Kind > EWSFWaterWorkKind::Gate || EdgeCount > MAX_int32 / 2
			|| !FMath::IsFinite(Item.CrestHeightCm) || Item.CrestHeightCm < 0.f
			|| (Item.Kind != EWSFWaterWorkKind::Drain && Item.CrestHeightCm == 0.f)
			|| !FMath::IsFinite(Item.Opening) || Item.Opening < 0.f || Item.Opening > 1.f
			|| !FMath::IsFinite(Item.CapacityM3PerSecond) || Item.CapacityM3PerSecond < 0.f
			|| (Item.bBreached && Item.Kind != EWSFWaterWorkKind::Dam))
		{
			Error = FString::Printf(TEXT("水利设施 %d 的编号、类型、长度、堰高、开度、容量或决口状态无效"), Item.Id);
			return false;
		}
		const FIntPoint Shift(FMath::Min(0, D.X), FMath::Min(0, D.Y));
		const FSpan Span{ Item.First + Shift, Item.Last + Shift, bAcrossX, Item.Id };
		for (const auto& Other : Spans)
		{
			if (Span.Id == Other.Id || (Span.bAcrossX == Other.bAcrossX
				&& Span.First.X <= Other.Last.X && Other.First.X <= Span.Last.X
				&& Span.First.Y <= Other.Last.Y && Other.First.Y <= Span.Last.Y))
			{
				Error = FString::Printf(TEXT("水利设施 %d 与 %d 重复使用编号或占用同一条格边"), Item.Id, Other.Id);
				return false;
			}
		}
		Spans.Add(Span);
	}
	return true;
}

void FWSFWaterWorks::AppendChecksum(FWSFChecksum& Sum) const
{
	// 未配置设施的历史关卡仍产生原指纹。
	if (Items.IsEmpty()) { return; }
	Sum.AddInt32(Items.Num());
	for (const auto& Item : Items)
	{
		Sum.AddInt32(Item.Id);
		Sum.AddUInt8(uint8(Item.Kind));
		Sum.AddInt32(Item.First.X);
		Sum.AddInt32(Item.First.Y);
		Sum.AddInt32(Item.Last.X);
		Sum.AddInt32(Item.Last.Y);
		Sum.AddInt32(Item.Direction.X);
		Sum.AddInt32(Item.Direction.Y);
		Sum.AddFloat(Item.CrestHeightCm);
		Sum.AddFloat(Item.Opening);
		Sum.AddFloat(Item.CapacityM3PerSecond);
		Sum.AddBool(Item.bBreached);
	}
}

bool FWSFWaterWorks::SetGateOpening(int32 Id, float Opening)
{
	if (!FMath::IsFinite(Opening) || Opening < 0.f || Opening > 1.f) { return false; }
	for (auto& Item : Items)
	{
		if (Item.Id == Id && Item.Kind == EWSFWaterWorkKind::Gate && Item.Opening != Opening)
		{
			Item.Opening = Opening;
			return true;
		}
	}
	return false;
}

bool FWSFWaterWorks::BreachDam(int32 Id)
{
	for (auto& Item : Items)
	{
		if (Item.Id == Id && Item.Kind == EWSFWaterWorkKind::Dam && !Item.bBreached)
		{
			Item.bBreached = true;
			return true;
		}
	}
	return false;
}

bool FWSFWaterWorks::BreachDams(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax)
{
	if (WorldMin.ContainsNaN() || WorldMax.ContainsNaN() || WorldMin.X > WorldMax.X || WorldMin.Y > WorldMax.Y
		|| !Field.IsValidGrid()) { return false; }
	bool bChanged = false;
	for (auto& Item : Items)
	{
		if (Item.Kind != EWSFWaterWorkKind::Dam || Item.bBreached) { continue; }
		// 取正交线段的两个端点。使用实际原点与格长，可直接与技能影响的世界坐标范围相交。
		const FIntPoint D = Item.Direction;
		const FVector2f A = Field.Origin2D + Field.CellSize * FVector2f(Item.First.X + int32(D.X > 0), Item.First.Y + int32(D.Y > 0));
		const FVector2f B = Field.Origin2D + Field.CellSize * FVector2f(Item.Last.X + int32(D.X >= 0), Item.Last.Y + int32(D.Y >= 0));
		if (A.X <= WorldMax.X && A.Y <= WorldMax.Y && B.X >= WorldMin.X && B.Y >= WorldMin.Y)
		{
			Item.bBreached = true;
			bChanged = true;
		}
	}
	return bChanged;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
