// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainLayers.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainLayers)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFLayerGrid
{
	/** 合法图像的乘积必须能安全转换为数组下标，和编辑器解码上限保持一致。 */
	static bool ValidGrid(int32 Width, int32 Height)
	{
		return Width > 0 && Height > 0 && Width <= 16384 && Height <= 16384
			&& int64(Width) * Height <= 16777216;
	}

	/** 同一采样位置的各权重共用四个像素地址，避免通道之间产生半格偏移。 */
	struct FSample
	{
		int32 A, B, C, D;
		float Tx, Ty;

		FSample(int32 W, int32 H, float U, float V)
		{
			const float X = FMath::Clamp(U * W - .5f, 0.f, float(W - 1));
			const float Y = FMath::Clamp(V * H - .5f, 0.f, float(H - 1));
			const int32 X0 = int32(X), Y0 = int32(Y);
			Tx = X - X0;
			Ty = Y - Y0;
			A = Y0 * W + X0;
			B = A + int32(X0 + 1 < W);
			C = A + (Y0 + 1 < H ? W : 0);
			D = C + B - A;
		}

		float Blend(float V00, float V10, float V01, float V11) const
		{
			return FMath::Lerp(FMath::Lerp(V00, V10, Tx), FMath::Lerp(V01, V11, Tx), Ty);
		}
	};
}

bool FWSFTerrainLayers::Validate(int32 PaletteSize, FString& Error) const
{
	Error.Reset();
	if (!FMath::IsFinite(DetailLimitCm) || DetailLimitCm < 0.f)
	{
		Error = TEXT("旧图细节上限须为非负有限值");
		return false;
	}
	if (!LayerSlots.IsEmpty() && LayerSlots.Num() != 8)
	{
		Error = TEXT("图层映射须留空或提供 8 个本地地表编号");
		return false;
	}
	if (DetailCm.IsEmpty() ? (DetailWidth || DetailHeight)
		: (!WSFLayerGrid::ValidGrid(DetailWidth, DetailHeight) || DetailWidth * DetailHeight != DetailCm.Num()
			|| DetailCm.ContainsByPredicate([](float Value) { return !FMath::IsFinite(Value); })))
	{
		Error = TEXT("高度细节图尺寸、长度或高程无效");
		return false;
	}
	if (Weights0.IsEmpty() && Weights1.IsEmpty())
	{
		if (MaskWidth == 0 && MaskHeight == 0) { return true; }
		Error = TEXT("空权重图仍保留尺寸");
		return false;
	}
	if (!WSFLayerGrid::ValidGrid(MaskWidth, MaskHeight))
	{
		Error = TEXT("权重图尺寸无效");
		return false;
	}
	for (int32 Group = 0; Group < 2; ++Group)
	{
		const auto& Pixels = Group ? Weights1 : Weights0;
		if (Pixels.IsEmpty()) { continue; }
		if (Pixels.Num() != MaskWidth * MaskHeight)
		{
			Error = TEXT("权重图数据长度与尺寸不符");
			return false;
		}
		// 只校验有值的通道。两种地表也可以使用 RGBA 图片，其余通道留黑即可。
		FColor Invalid(0, 0, 0, 0);
		const int32 K = Group * 4;
		if (Slot(K) >= PaletteSize) { Invalid.R = 255; }
		if (Slot(K + 1) >= PaletteSize) { Invalid.G = 255; }
		if (Slot(K + 2) >= PaletteSize) { Invalid.B = 255; }
		if (Slot(K + 3) >= PaletteSize) { Invalid.A = 255; }
		if (Invalid.ToPackedRGBA() && Pixels.ContainsByPredicate([Invalid](FColor Pixel)
			{ return (Invalid.ToPackedRGBA() & Pixel.ToPackedRGBA()) != 0; }))
		{
			Error = FString::Printf(TEXT("权重图 %d 含未绑定地表的非零通道，请检查 RGBA 和图层映射"), Group);
			return false;
		}
	}
	return true;
}

float FWSFTerrainLayers::SampleDetail(float U, float V) const
{
	if (DetailCm.IsEmpty() || !WSFLayerGrid::ValidGrid(DetailWidth, DetailHeight)
		|| DetailWidth * DetailHeight != DetailCm.Num() || !FMath::IsFinite(U) || !FMath::IsFinite(V)) { return 0.f; }
	const WSFLayerGrid::FSample P(DetailWidth, DetailHeight, U, V);
	return P.Blend(DetailCm[P.A], DetailCm[P.B], DetailCm[P.C], DetailCm[P.D]);
}

void FWSFTerrainLayers::SampleWeights(float U, float V, float* Out8) const
{
	FMemory::Memzero(Out8, 8 * sizeof(float));
	if (!WSFLayerGrid::ValidGrid(MaskWidth, MaskHeight) || !FMath::IsFinite(U) || !FMath::IsFinite(V)) { return; }
	const WSFLayerGrid::FSample P(MaskWidth, MaskHeight, U, V);
	auto Read = [&P, Out8, this](const TArray<FColor>& Pixels, int32 First)
	{
		if (Pixels.Num() != MaskWidth * MaskHeight) { return; }
		const FColor& A = Pixels[P.A];
		// 等分辨率格心和钳制后的角点只取一个像素。非二次幂图幅往返 UV 若有偏差，仍按原顺序插值。
		if (P.Tx == 0.f && P.Ty == 0.f)
		{
			Out8[First] = A.R / 255.f;
			Out8[First + 1] = A.G / 255.f;
			Out8[First + 2] = A.B / 255.f;
			Out8[First + 3] = A.A / 255.f;
			return;
		}
		const FColor& B = Pixels[P.B];
		const FColor& C = Pixels[P.C];
		const FColor& D = Pixels[P.D];
		Out8[First] = P.Blend(A.R, B.R, C.R, D.R) / 255.f;
		Out8[First + 1] = P.Blend(A.G, B.G, C.G, D.G) / 255.f;
		Out8[First + 2] = P.Blend(A.B, B.B, C.B, D.B) / 255.f;
		Out8[First + 3] = P.Blend(A.A, B.A, C.A, D.A) / 255.f;
	};
	Read(Weights0, 0);
	Read(Weights1, 4);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
