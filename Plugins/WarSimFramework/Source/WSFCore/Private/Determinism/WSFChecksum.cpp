// Copyright WarSim Team. All Rights Reserved.

#include "Determinism/WSFChecksum.h"

#include "Determinism/WSFDeterministicRng.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/StringBuilder.h"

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
	// 先写入字符长度作为帧边界分隔符，防止 ("AB", "C") 与 ("A", "BC") 发生拼接碰撞
	AddInt32(Str.Len());

	uint64 LocalHash = HashState;
	for (TCHAR Ch : Str)
	{
		const TCHAR LowerCh = FChar::ToLower(Ch);
		const uint16 CodeUnit = static_cast<uint16>(LowerCh);
		LocalHash ^= static_cast<uint64>(CodeUnit & 0xFFu);
		LocalHash *= Prime;
		LocalHash ^= static_cast<uint64>((CodeUnit >> 8u) & 0xFFu);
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
