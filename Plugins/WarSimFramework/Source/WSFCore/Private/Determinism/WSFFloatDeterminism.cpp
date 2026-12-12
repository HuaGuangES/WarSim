// Copyright WarSim Team. All Rights Reserved.

#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFFloatMath
{
	float WrapAnglePi(float AngleRad)
	{
		if (!FMath::IsFinite(AngleRad))
		{
			return 0.0f;
		}

		// 若已在 [-Pi, +Pi] 常用主值区间内，直接零开销返回
		if (AngleRad >= -Pi && AngleRad <= Pi)
		{
			return CanonicalizeFloat(AngleRad);
		}

		// Cody-Waite 双分段常数：TwoPiHi = 6.28125f 在 IEEE-754 二进制中低 15 位尾数全为 0，乘法零舍入误差
		constexpr float TwoPiHi = 6.28125f;
		constexpr float TwoPiLo = 0.00193530718f;

		const float Scaled = AngleRad * InvTwoPi;
		float WholeTurns = 0.0f;
		// 对常规角度范围采用硬件单指令截断取整；超界极大角退化为双精度整数步进保底
		if (Scaled > -8388608.0f && Scaled < 8388608.0f)
		{
			const float Biased = (Scaled >= 0.0f) ? (Scaled + 0.5f) : (Scaled - 0.5f);
			WholeTurns = static_cast<float>(static_cast<int32>(Biased));
		}
		else
		{
			const int64 LargeTurns = static_cast<int64>(static_cast<double>(AngleRad) * 0.15915494309189535);
			WholeTurns = static_cast<float>(LargeTurns);
		}

		float Reduced = AngleRad - (WholeTurns * TwoPiHi);
		Reduced = Reduced - (WholeTurns * TwoPiLo);

		if (Reduced > Pi)
		{
			Reduced -= TwoPi;
		}
		else if (Reduced < -Pi)
		{
			Reduced += TwoPi;
		}

		return CanonicalizeFloat(FMath::Clamp(Reduced, -Pi, Pi));
	}

	void SinCosRad(float AngleRad, float& OutSin, float& OutCos)
	{
		float X = WrapAnglePi(AngleRad);

		// 象限对称折叠至 [-HalfPi, +HalfPi]，同时记录余弦符号
		float CosSign = 1.0f;
		if (X > HalfPi)
		{
			X = Pi - X;
			CosSign = -1.0f;
		}
		else if (X < -HalfPi)
		{
			X = -Pi - X;
			CosSign = -1.0f;
		}

		const float X2 = X * X;

		// 9 阶奇次 Minimax 多项式逼近 sin(X)，显式分步杜绝隐式 FMA
		float SinPoly = -0.00019840874f + (X2 * 0.0000027525562f);
		SinPoly = 0.0083333310f + (X2 * SinPoly);
		SinPoly = -0.16666667f + (X2 * SinPoly);
		SinPoly = 1.0f + (X2 * SinPoly);
		OutSin = CanonicalizeFloat(FMath::Clamp(X * SinPoly, -1.0f, 1.0f));

		// 10 阶偶次 Minimax 多项式逼近 cos(X)
		float CosPoly = 0.000024760495f + (X2 * -0.00000026051615f);
		CosPoly = -0.0013888378f + (X2 * CosPoly);
		CosPoly = 0.041666638f + (X2 * CosPoly);
		CosPoly = -0.5f + (X2 * CosPoly);
		CosPoly = 1.0f + (X2 * CosPoly);
		OutCos = CanonicalizeFloat(FMath::Clamp(CosSign * CosPoly, -1.0f, 1.0f));
	}

	float Atan2Rad(float Y, float X)
	{
		if (!FMath::IsFinite(Y) || !FMath::IsFinite(X))
		{
			return 0.0f;
		}

		if (X == 0.0f && Y == 0.0f)
		{
			return 0.0f;
		}

		const float AbsX = (X < 0.0f) ? -X : X;
		const float AbsY = (Y < 0.0f) ? -Y : Y;

		// 八分圆折叠：确保比值 T = min(|X|, |Y|) / max(|X|, |Y|) 严格落在 [0.0f, 1.0f]
		const bool bSwapped = (AbsY > AbsX);
		const float Numerator = bSwapped ? AbsX : AbsY;
		const float Denominator = bSwapped ? AbsY : AbsX;
		const float T = Numerator / Denominator;
		const float T2 = T * T;

		// [0, 1] 区间上的 11 阶奇次 Remez Minimax 多项式（最大误差 < 1.7e-6 rad）
		float Poly = 0.05265332f + (T2 * -0.01172120f);
		Poly = -0.11643287f + (T2 * Poly);
		Poly = 0.19354346f + (T2 * Poly);
		Poly = -0.33262347f + (T2 * Poly);
		Poly = 0.99997726f + (T2 * Poly);
		float Angle = T * Poly;

		if (bSwapped)
		{
			Angle = HalfPi - Angle;
		}
		if (X < 0.0f)
		{
			Angle = Pi - Angle;
		}
		if (Y < 0.0f)
		{
			Angle = -Angle;
		}

		return CanonicalizeFloat(Angle);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
