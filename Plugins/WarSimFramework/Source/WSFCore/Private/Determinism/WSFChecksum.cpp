// Copyright WarSim Team. All Rights Reserved.

#include "Determinism/WSFChecksum.h"

#include "Determinism/WSFDeterministicRng.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Containers/StringConv.h"
#include "Misc/StringBuilder.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


void FWSFChecksum::AddBytes(const void* Data, SIZE_T NumBytes)
{
	if (Data == nullptr || NumBytes == 0)
	{
		return;
	}

	const uint8* BytePtr = static_cast<const uint8*>(Data);
	uint64 LocalHash = HashState;
	for (SIZE_T Index = 0; Index < NumBytes; ++Index)
	{
		LocalHash ^= static_cast<uint64>(BytePtr[Index]);
		LocalHash *= Prime;
	}
	HashState = LocalHash;
}

void FWSFChecksum::AddUInt16(uint16 Value)
{
	const uint8 Bytes[2] = {
		static_cast<uint8>(Value & 0xFFu),
		static_cast<uint8>((Value >> 8u) & 0xFFu)
	};
	AddBytes(Bytes, sizeof(Bytes));
}

void FWSFChecksum::AddUInt32(uint32 Value)
{
	const uint8 Bytes[4] = {
		static_cast<uint8>(Value & 0xFFu),
		static_cast<uint8>((Value >> 8u) & 0xFFu),
		static_cast<uint8>((Value >> 16u) & 0xFFu),
		static_cast<uint8>((Value >> 24u) & 0xFFu)
	};
	AddBytes(Bytes, sizeof(Bytes));
}

void FWSFChecksum::AddUInt64(uint64 Value)
{
	const uint8 Bytes[8] = {
		static_cast<uint8>(Value & 0xFFULL),
		static_cast<uint8>((Value >> 8ULL) & 0xFFULL),
		static_cast<uint8>((Value >> 16ULL) & 0xFFULL),
		static_cast<uint8>((Value >> 24ULL) & 0xFFULL),
		static_cast<uint8>((Value >> 32ULL) & 0xFFULL),
		static_cast<uint8>((Value >> 40ULL) & 0xFFULL),
		static_cast<uint8>((Value >> 48ULL) & 0xFFULL),
		static_cast<uint8>((Value >> 56ULL) & 0xFFULL)
	};
	AddBytes(Bytes, sizeof(Bytes));
}

void FWSFChecksum::AddFloat(float Value)
{
	AddUInt32(WSFFloatMath::ToCanonicalBits(Value));
}

void FWSFChecksum::AddVector2f(const FVector2f& Vec)
{
	AddFloat(Vec.X);
	AddFloat(Vec.Y);
}

void FWSFChecksum::AddVector3f(const FVector3f& Vec)
{
	AddFloat(Vec.X);
	AddFloat(Vec.Y);
	AddFloat(Vec.Z);
}

void FWSFChecksum::AddStringCaseInsensitive(FStringView Str)
{
	if (Str.IsEmpty())
	{
		AddInt32(0);
		return;
	}

	// 使用栈上内联缓冲（FTCHARToUTF8 默认 128 字节内零堆分配）统一转码为规范 UTF-8 字节序列：
	// 1. 彻底免疫跨平台不同编译配置（UTF-16 WIDECHAR vs USE_UTF8_TCHARS）导致的码元位宽与长度差异；
	// 2. 对于纯英文 GameplayTag / FName，字节数比 UTF-16 减少一半，哈希吞吐反而更快。
	FTCHARToUTF8 Utf8Converter(Str.GetData(), Str.Len());
	const int32 Utf8ByteLen = Utf8Converter.Length();
	const uint8* Utf8Bytes = reinterpret_cast<const uint8*>(Utf8Converter.Get());

	// 先写入 UTF-8 精确字节长度作为帧边界分隔符，防止 ("AB", "C") 与 ("A", "BC") 发生拼接碰撞
	AddInt32(Utf8ByteLen);

	uint64 LocalHash = HashState;
	for (int32 ByteIdx = 0; ByteIdx < Utf8ByteLen; ++ByteIdx)
	{
		uint8 Byte = Utf8Bytes[ByteIdx];
		// 仅对 ASCII 大写字母 ['A'..'Z'] 执行确定性无 Locale 折小写，不触碰 UTF-8 多字节高位（>= 0x80）
		if (Byte >= static_cast<uint8>('A') && Byte <= static_cast<uint8>('Z'))
		{
			Byte = static_cast<uint8>(Byte + 32u);
		}
		LocalHash ^= static_cast<uint64>(Byte);
		LocalHash *= Prime;
	}
	HashState = LocalHash;
}

void FWSFChecksum::AddName(FName Name)
{
	if (Name.IsNone())
	{
		AddInt32(0);
		return;
	}

	TStringBuilder<256> Builder;
	Name.AppendString(Builder);
	AddStringCaseInsensitive(Builder.ToView());
}

void FWSFChecksum::AddTag(const FGameplayTag& Tag)
{
	AddName(Tag.GetTagName());
}

uint64 FWSFChecksum::Finalize() const
{
	return FWSFDeterministicRng::SplitMix64(HashState);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
