// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFBattleFieldSerialization.h"

#include "BattleField/WSFBattleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/ByteSwap.h"
#include "Serialization/CustomVersion.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleFieldSerialization
{
	/** 未登记此版本的包仍包含逐属性标签。只在保存新包时登记，不能在读旧包前补写版本。 */
	static constexpr FGuid VersionId(0x1482560A, 0xFFCB4416, 0xA6FE7633, 0x5C67BC69);
	static constexpr int32 CompactGrid = 1;
	static FCustomVersionRegistration Registration(VersionId, CompactGrid, TEXT("WSFBattleField"));

	/**
	 * V1 头部使用归档的标量字节序。后面是连续的行优先格子，每格固定七字节。
	 * 高度为小端 IEEE 754 原始位，随后是主地表、底色、兼容标记。无需量化或写入 C++ 对齐字节。
	 * 暂存区只容纳一批格子，分批不写分隔符，批大小不影响文件格式。
	 */
	void SerializePayload(FStructuredArchive::FSlot Slot, FWSFBattleField25D& Field)
	{
		constexpr uint32 Magic = 0x31465357; // 小端文件中的 WSF1
		constexpr int32 CellBytes = 7;
		constexpr int32 BatchCells = 16384;
		static_assert(sizeof(float) == 4);

		FArchive& Ar = Slot.GetUnderlyingArchive();
		auto Stream = Slot.EnterStream();
		const bool bReading = Ar.IsLoading();
		FWSFBattleField25D Loaded;
		FWSFBattleField25D& Data = bReading ? Loaded : Field;
		uint32 Tag = Magic;
		int32 Count = Data.Cells.Num();
		Stream << Tag << Data.GridWidth << Data.GridHeight << Data.CellSize
			<< Data.Origin2D.X << Data.Origin2D.Y << Count;

		// 空模板允许 0×0。先校验乘积和剩余字节，再为读入的网格分配内存。
		const int32 Expected = WSFGridDimensions::CheckedBattleCellCount(Data.GridWidth, Data.GridHeight);
		const bool bEmpty = Data.GridWidth == 0 && Data.GridHeight == 0;
		if (Ar.IsError() || Tag != Magic || Count != Expected || (!bEmpty && Expected == 0))
		{
			Ar.SetError();
			return;
		}
		if (bReading)
		{
			const int64 Start = Ar.Tell();
			const int64 End = Ar.TotalSize();
			if (Start < 0 || End < Start || int64(Count) * CellBytes > End - Start)
			{
				Ar.SetError();
				return;
			}
			Data.Cells.SetNumUninitialized(Count);
		}

		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(FMath::Min(Count, BatchCells) * CellBytes);
		for (int32 First = 0; First < Count; )
		{
			const int32 Num = FMath::Min(Count - First, BatchCells);
			if (bReading)
			{
				Stream.EnterElement().Serialize(Buffer.GetData(), Num * CellBytes);
				if (Ar.IsError()) { return; }
			}
			for (int32 I = 0; I < Num; ++I)
			{
				FWSFBattleCell& Cell = Data.Cells[First + I];
				uint8* Bytes = Buffer.GetData() + I * CellBytes;
				// 七字节步长无法保证浮点对齐，禁止将 Bytes 强转为 float 指针。
				if (bReading)
				{
					uint32 Bits;
					FMemory::Memcpy(&Bits, Bytes, sizeof(Bits));
					Cell.BaseHeight = FMath::AsFloat(INTEL_ORDER32(Bits));
					Cell.TerrainPaletteIndex = Bytes[4];
					Cell.BaseSurfaceIndex = Bytes[5];
					Cell.SurfaceMode = Bytes[6];
				}
				else
				{
					const uint32 Bits = INTEL_ORDER32(FMath::AsUInt(Cell.BaseHeight));
					FMemory::Memcpy(Bytes, &Bits, sizeof(Bits));
					Bytes[4] = Cell.TerrainPaletteIndex;
					Bytes[5] = Cell.BaseSurfaceIndex;
					Bytes[6] = Cell.SurfaceMode;
				}
			}
			if (!bReading)
			{
				Stream.EnterElement().Serialize(Buffer.GetData(), Num * CellBytes);
				if (Ar.IsError()) { return; }
			}
			First += Num;
		}
		// 整体替换同时清掉旧战局的配方和索引，保留原始地表标记给场地 PostLoad 处理。
		if (bReading) { Field = MoveTemp(Loaded); }
	}
}

bool FWSFBattleField25D::Serialize(FStructuredArchive::FSlot Slot)
{
	using namespace WSFBattleFieldSerialization;
	FArchive& Ar = Slot.GetUnderlyingArchive();
	if (!Ar.IsPersistent() || Ar.IsTextFormat() || Ar.IsTransacting() || Ar.IsSaveGame()
		|| Ar.IsCooking() || Ar.IsLoadingFromCookedPackage())
	{
		return false;
	}
	if (Ar.IsSaving() && Ar.GetSavePackageData())
	{
		// 包预扫描同样要登记版本。高度场不含 UObject 引用，收集阶段无需逐格访问。
		Ar.UsingCustomVersion(VersionId);
		if (Ar.IsObjectReferenceCollector())
		{
			Slot.EnterStream();
			return true;
		}
	}
	else if (Ar.IsLoading() && Ar.GetLinker())
	{
		// 在消耗任何字节前返回 false，UE 可用原属性路径反序列化旧关卡和地形模板。
		const int32 Version = Ar.CustomVer(VersionId);
		if (Version < CompactGrid) { return false; }
		if (Version > CompactGrid)
		{
			Slot.EnterStream();
			Ar.SetError();
			return true;
		}
	}
	else
	{
		// 内存归档也可能是持久的，且默认可见当前版本，不能仅凭 IsPersistent 判断包格式。
		return false;
	}
	SerializePayload(Slot, *this);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
