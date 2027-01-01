// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace WSFTerrainImage
{
	/** 数值栅格以格心对齐。行列翻转只发生在文件边界，编辑阶段数组索引始终与场地一致。 */
	struct FRequest
	{
		FString Manifest, Height, Indices, Surfaces, Mask0, Mask1, Mask;
		int32 Channel = 0;
		int32 Width = 0, HeightPixels = 0;
		double MinCm = 0, MaxCm = 1000;
		bool bFlipY = true, bFlipX = false, bBake = false, bAutoRange = false;
		TArray<uint8> Slots;

		bool Parse(const TSharedRef<FJsonObject>& Options, bool bExport, FString& Error);
		bool HasWeights() const { return !Mask.IsEmpty() || !Mask0.IsEmpty() || !Mask1.IsEmpty(); }
		int32 Offset(int32 X, int32 Y, int32 W, int32 H) const
		{
			return (bFlipY ? H - 1 - Y : Y) * W + (bFlipX ? W - 1 - X : X);
		}
	};

	/** 高程、地表状态使用 16 位灰度。编号和单层权重用 8 位灰度，成组权重用 8 位 RGBA。 */
	enum class EPlane : uint8 { Scalar16, Scalar, Channels };

	struct FImageData
	{
		int32 W = 0, H = 0;
		TArray64<uint8> Bytes;

		bool Load(const FString& Path, EPlane Plane, FString& Error);
		bool Save(const FString& Path, EPlane Plane, FString& Error);
	};
}
