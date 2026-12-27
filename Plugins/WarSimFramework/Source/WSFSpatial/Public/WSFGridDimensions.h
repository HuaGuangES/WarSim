// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/**
 * @file WSFGridDimensions.h
 * @brief 统一校验二维网格的线性索引范围。只在初始化、预分配和反射数据校验处检查，
 *        合法网格内部的逐格遍历继续使用 int32 索引。
 */
namespace WSFGridDimensions
{
	/** 无效尺寸返回 0。乘法前先扩展到 int64，防止乘积回绕后误分配较小的缓冲区。 */
	constexpr int32 CheckedCellCount(int32 Width, int32 Height)
	{
		const int64 Count = static_cast<int64>(Width) * Height;
		return Width > 0 && Height > 0 && Count <= MAX_int32 ? static_cast<int32>(Count) : 0;
	}

	/**
	 * 障碍场的二维前缀和在右边与下边各多一格，还需为分桶偏移表预留尾哨兵。
	 * 先检查更大的前缀和表，成功后原网格和偏移表的长度也必然能用 int32 表示。
	 */
	constexpr int32 CheckedBattleCellCount(int32 Width, int32 Height)
	{
		if (Width <= 0 || Height <= 0 || (static_cast<int64>(Width) + 1) * (static_cast<int64>(Height) + 1) > MAX_int32)
		{
			return 0;
		}
		return Width * Height;
	}
}
