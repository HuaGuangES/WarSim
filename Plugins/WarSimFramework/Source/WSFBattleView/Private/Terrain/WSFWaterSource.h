// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Terrain/WSFBattleTerrainChanges.h"
#include "Terrain/WSFBattleWaterTint.h"

/** 共享的水面输入约定。只在一次同步提交中借用，不把仿真或场地指针交给渲染线程。 */
namespace WSFWaterSurface
{
	// 一块对应一个独立场景代理。格间面片按左下角归属，外圈半格沿用最近格心。
	constexpr int32 Side = 32;
	constexpr uint8 TintBit = 0x80;
	constexpr float Neutral = 128.f / 255.f;
	constexpr float DryDropCm = 64.f;

	struct FVertex
	{
		FVector3d Position;
		FVector3f Normal = FVector3f(0, 0, 1);
		FVector4f Water = FVector4f(Neutral, Neutral, 0.f, 1.f);
		FVector4f Tint = FVector4f::Zero();
		FVector2f IceLayer = FVector2f::ZeroVector;
		bool bWet = false;
		bool bTint = false;
	};

	/** 借用本次提交的数据。快照直接给出冻结标记，有环境实例时改读元素层，战局另读照明。 */
	struct FSource
	{
		const FWSFBattleField25D& Field;
		TConstArrayView<float> Depth;
		TConstArrayView<uint8> Frozen;
		TConstArrayView<FWSFCellElementState> Elements;
		const FWSFBattleSimulation* Sim = nullptr;
		const FWSFEnvironmentSimulator* Activity = nullptr;
		// 空地图演示会在立即复位后再次插值，不能仅凭本次时长为零决定是否保存第二个端点。
		bool bAllowHistory = true;
		TConstArrayView<double> IceCm = {};
		bool bIceUV = false;

		/** 仅表现层使用十分之一厘米色阶，最高位独立编码实际冻结状态。逻辑冰厚仍由环境保存。 */
		uint8 IceByte(int32 I) const
		{
			if (!bIceUV) { return 0; }
			const int32 Tenths = FWSFBattleTerrainChanges::IceTenths(IceCm[I]);
			return uint8(Tenths | (Ice(I) ? 128 : 0));
		}

		bool KeepsHistory() const { return bAllowHistory && Activity && !Sim; }

		bool Ice(int32 I) const
		{
			return Elements.IsEmpty() ? !Frozen.IsEmpty() && Frozen[I] != 0 : Elements[I].bFrozenSurface != 0;
		}

		bool Smoke(int32 I) const
		{
			return !Elements.IsEmpty() && WSFBattleWaterTint::HasSmoke(Elements[I]);
		}

		bool Wet(int32 I) const
		{
			return Depth[I] > FWSFBattleTerrainChanges::WetDepthThresholdCm || Ice(I);
		}

		/** 活动段按线性格号合并，允许跨行。端点在整块交界时左右（或上下）两个面片都要覆盖。 */
		void AddWetCandidates(TBitArray<>& Candidates, int32 Columns) const
		{
			const int32 W = Field.GridWidth;
			Activity->VisitWaterCellRanges([&](int32 Begin, int32 End)
			{
				if (Begin == 0 && End == Depth.Num())
				{
					// 水层或元素层借出可写视图时，完整比对原图，不能只检查上一次的有水区。
					Candidates.SetRange(0, Candidates.Num(), true);
					return;
				}
				while (Begin < End)
				{
					const int32 Y = Begin / W;
					const int32 Row = Y * W;
					const int32 X0 = (Begin - Row) / Side;
					Begin = FMath::Min(End, Row + W);
					const int32 Num = (Begin - Row) / Side - X0 + 1;
					Candidates.SetRange((Y / Side) * Columns + X0, Num, true);
					if ((Y + 1) % Side == 0)
					{
						Candidates.SetRange(((Y + 1) / Side) * Columns + X0, Num, true);
					}
				}
			});
		}

		bool HasWater(FIntRect Area, bool* HasTint) const
		{
			bool bWet = false;
			const int32 W = Field.GridWidth;
			const int32 End = FMath::Min(Area.Max.X, W);
			for (int32 Y = FMath::Max(0, Area.Min.Y - 1); Y < FMath::Min(Area.Max.Y, Field.GridHeight); ++Y)
			{
				for (int32 X = FMath::Max(0, Area.Min.X - 1); X < End; ++X)
				{
					const int32 I = Y * W + X;
					if (!Wet(I)) { continue; }
					if (!HasTint) { return true; }
					bWet = true;
					if ((!bIceUV && Ice(I)) || Smoke(I))
					{
						*HasTint = true;
						return true;
					}
				}
			}
			return bWet;
		}

		// 只在有水的面片附近使用干格。水位向岸外延伸一圈，让实际地形裁出边缘。
		// 正交邻格权重加倍，避免斜向水湾的岸线断开。水面始终限制在干格地床之下。
		float Bank(int32 X, int32 Y, float Bed) const
		{
			float Sum = 0.f;
			int32 Weight = 0;
			for (int32 Row = FMath::Max(0, Y - 1); Row <= FMath::Min(Field.GridHeight - 1, Y + 1); ++Row)
			{
				for (int32 Col = FMath::Max(0, X - 1); Col <= FMath::Min(Field.GridWidth - 1, X + 1); ++Col)
				{
					const int32 J = Row * Field.GridWidth + Col;
					if (!Wet(J)) { continue; }
					const int32 Influence = (Col == X || Row == Y) ? 2 : 1;
					Sum += (Field.Cells[J].BaseHeight + Depth[J]) * Influence;
					Weight += Influence;
				}
			}
			return Weight ? FMath::Min(Bed - 6.f, Sum / Weight) : Bed - DryDropCm;
		}

		FVertex Sample(int32 VX, int32 VY) const
		{
			const int32 W = Field.GridWidth;
			const int32 H = Field.GridHeight;
			const int32 X = FMath::Clamp(VX - 1, 0, W - 1);
			const int32 Y = FMath::Clamp(VY - 1, 0, H - 1);
			const int32 I = Y * W + X;
			const float Bed = Field.Cells[I].BaseHeight;
			const float D = Depth[I];
			FVertex Out;
			Out.bWet = Wet(I);
			const bool bFrozen = Ice(I);
			const bool bSmoke = Smoke(I);
			Out.bTint = Out.bWet && ((!bIceUV && bFrozen) || bSmoke);
			if (bIceUV) { Out.IceLayer = FVector2f((IceByte(I) & 127) * .1f, bFrozen ? 1.f : 0.f); }
			const float Level = Out.bWet ? Bed + (bFrozen ? FMath::Max(6.f, D) : D) : Bank(X, Y, Bed);
			Out.Position = FVector3d(Field.Origin2D.X + FMath::Clamp(VX - .5f, 0.f, float(W)) * Field.CellSize,
				Field.Origin2D.Y + FMath::Clamp(VY - .5f, 0.f, float(H)) * Field.CellSize, Level);
			if (Sim) { Out.Tint = WSFBattleWaterTint::Resolve(*Sim, I, D, 0.f); }
			else if (!Frozen.IsEmpty() || !Elements.IsEmpty())
			{
				// 一块冰面的四角包括未冻邻格，邻格也需要普通水色，避免边沿插值到黑色。
				const auto Color = WSFBattleWaterTint::BaseColor(D, bFrozen, bSmoke, 0.f);
				Out.Tint = FVector4f(Color.R, Color.G, Color.B, Color.A);
			}
			if (!Out.bWet) { return Out; }

			// 材质契约为线性顶点色。浅岸保留 0、32、86 厘米三个锚点。
			Out.Water.Z = FMath::Clamp(D / 230.f, 0.f, 1.f);
			Out.Water.W = D < 32.f ? FMath::Lerp(1.f, .19f, FMath::SmoothStep(0.f, 32.f, D))
				: .19f * (1.f - FMath::SmoothStep(32.f, 86.f, D));
			if (bFrozen || X == 0 || Y == 0 || X == W - 1 || Y == H - 1) { return Out; }

			// 以自由水面的高差估计相对流速，平水面不会因为河床起伏而产生流动。
			// 高处干岸不能作为入流源，低处干岸允许出流。10% 坡度对应半幅。
			const auto Head = [&](int32 J)
			{
				const float Floor = Field.Cells[J].BaseHeight;
				return Wet(J) ? Floor + Depth[J] : FMath::Min(Floor, Level);
			};
			const FVector2f Downhill(Head(I - 1) - Head(I + 1), Head(I - W) - Head(I + W));
			const float Span = 2.f * Field.CellSize;
			Out.Normal = FVector3f(Downhill.X, Downhill.Y, Span).GetSafeNormal();
			const FVector2f Velocity = Downhill / (Downhill.Size() + .1f * Span);
			Out.Water.X = (128.f + 127.f * Velocity.X) / 255.f;
			Out.Water.Y = (128.f + 127.f * Velocity.Y) / 255.f;
			return Out;
		}
	};
}
