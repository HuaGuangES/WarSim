// Copyright WarSim Team. All Rights Reserved.

#include "Determinism/WSFDeterministicRng.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFDeterministicRng)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

uint64 FWSFDeterministicRng::SplitMix64(uint64 Value)
{
	uint64 Z = Value + 0x9E3779B97F4A7C15ULL;
	Z = (Z ^ (Z >> 30)) * 0xBF58476D1CE4E5B9ULL;
	Z = (Z ^ (Z >> 27)) * 0x94D049BB133111EBULL;
	return Z ^ (Z >> 31);
}

void FWSFDeterministicRng::Initialize(uint64 InSeed, uint64 InStreamId)
{
	const uint64 MixedSeed = SplitMix64(InSeed);
	const uint64 MixedStream = SplitMix64(InStreamId ^ 0x517CC1B727220A95ULL);

	State = 0ULL;
	// PCG 规范要求增量常数最低位必须为 1（奇数）
	StreamInc = (MixedStream << 1ULL) | 1ULL;
	NextUInt32();
	State += MixedSeed;
	NextUInt32();
}

FWSFDeterministicRng FWSFDeterministicRng::ForkStream(uint64 ChannelSalt) const
{
	const uint64 DerivedSeed = SplitMix64(State ^ ChannelSalt);
	const uint64 DerivedStream = SplitMix64(StreamInc + ChannelSalt);
	return FWSFDeterministicRng(DerivedSeed, DerivedStream);
}

uint32 FWSFDeterministicRng::NextUInt32()
{
	const uint64 OldState = State;
	// PCG 标准 64 位线性同余乘数
	State = OldState * 6364136223846793005ULL + StreamInc;
	const uint32 XorShifted = static_cast<uint32>(((OldState >> 18ULL) ^ OldState) >> 27ULL);
	const uint32 Rot = static_cast<uint32>(OldState >> 59ULL);
	// 32 位循环右移（规避 Rot == 0 时的 32 位移位未定义行为）
	return (XorShifted >> Rot) | (XorShifted << ((0u - Rot) & 31u));
}

uint64 FWSFDeterministicRng::NextUInt64()
{
	const uint64 High = static_cast<uint64>(NextUInt32());
	const uint64 Low = static_cast<uint64>(NextUInt32());
	return (High << 32ULL) | Low;
}

int32 FWSFDeterministicRng::RandRangeInt32(int32 MinInclusive, int32 MaxInclusive)
{
	if (MinInclusive > MaxInclusive)
	{
		Swap(MinInclusive, MaxInclusive);
	}
	if (MinInclusive == MaxInclusive)
	{
		return MinInclusive;
	}

	// 计算无符号跨度 Span = Max - Min（避免有符号减法溢出）
	const uint32 Span = static_cast<uint32>(static_cast<uint64>(static_cast<int64>(MaxInclusive) - static_cast<int64>(MinInclusive)));
	if (Span == MAX_uint32)
	{
		return static_cast<int32>(NextUInt32());
	}

	const uint32 Bound = Span + 1u;
	// 无偏拒绝采样阈值：(2^32 - Bound) % Bound
	const uint32 Threshold = (0u - Bound) % Bound;
	for (;;)
	{
		const uint32 Candidate = NextUInt32();
		if (Candidate >= Threshold)
		{
			const uint32 Offset = Candidate % Bound;
			return static_cast<int32>(static_cast<int64>(MinInclusive) + static_cast<int64>(Offset));
		}
	}
}

bool FWSFDeterministicRng::RollPermille(int32 PermilleChance)
{
	if (PermilleChance <= 0)
	{
		return false;
	}
	if (PermilleChance >= 1000)
	{
		return true;
	}
	return RandRangeInt32(0, 999) < PermilleChance;
}

float FWSFDeterministicRng::NextFloat01()
{
	// IEEE-754 float 拥有 24 位有效尾数，2^-24 = 1.0f / 16777216.0f 为精确 2 的负幂次，二进制无任何舍入误差
	constexpr float Inv2Pow24 = 1.0f / 16777216.0f;
	return static_cast<float>(NextUInt32() >> 8u) * Inv2Pow24;
}

float FWSFDeterministicRng::RandRangeFloat(float MinValue, float MaxValue)
{
	if (MinValue > MaxValue)
	{
		Swap(MinValue, MaxValue);
	}
	const float Alpha = NextFloat01();
	// 显式拆分运算步骤，配合 fp_contract(off) 保证无隐式 FMA 分叉
	const float Span = MaxValue - MinValue;
	const float Scaled = Span * Alpha;
	return MinValue + Scaled;
}

FVector2f FWSFDeterministicRng::NextUnitVector2f()
{
	// 采用单位圆盘内拒绝采样 + 硬件确定性平方根归一化，彻底绕开跨平台三角函数库（sin/cos）实现差异
	for (int32 Attempt = 0; Attempt < 32; ++Attempt)
	{
		const float X = RandRangeFloat(-1.0f, 1.0f);
		const float Y = RandRangeFloat(-1.0f, 1.0f);
		const float LenSq = (X * X) + (Y * Y);
		if (LenSq >= 1e-4f && LenSq <= 1.0f)
		{
			const float InvLen = 1.0f / FMath::Sqrt(LenSq);
			return FVector2f(X * InvLen, Y * InvLen);
		}
	}
	return FVector2f(1.0f, 0.0f);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
