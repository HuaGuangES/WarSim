// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFBattleFieldSerialization.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/Class.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleFieldSerializationTest
{
	// 战局指纹不含独立底色与历史模式，且单格带对齐字节。只逐位比较实际持久化字段。
	static bool SameField(const FWSFBattleField25D& A, const FWSFBattleField25D& B)
	{
		if (A.GridWidth != B.GridWidth || A.GridHeight != B.GridHeight || A.Cells.Num() != B.Cells.Num()
			|| FMath::AsUInt(A.CellSize) != FMath::AsUInt(B.CellSize)
			|| FMath::AsUInt(A.Origin2D.X) != FMath::AsUInt(B.Origin2D.X)
			|| FMath::AsUInt(A.Origin2D.Y) != FMath::AsUInt(B.Origin2D.Y)) { return false; }
		for (int32 I = 0; I < A.Cells.Num(); ++I)
		{
			const auto& X = A.Cells[I];
			const auto& Y = B.Cells[I];
			if (FMath::AsUInt(X.BaseHeight) != FMath::AsUInt(Y.BaseHeight)
				|| X.TerrainPaletteIndex != Y.TerrainPaletteIndex || X.BaseSurfaceIndex != Y.BaseSurfaceIndex
				|| X.SurfaceMode != Y.SurfaceMode) { return false; }
		}
		return true;
	}

	static bool CheckFallback(FWSFBattleField25D& Field, bool bPersistent, bool bSaveGame)
	{
		// 绕过新入口，直接用 UE 逐属性写出旧布局，再由反射入口读取并回写。
		UScriptStruct* Type = FWSFBattleField25D::StaticStruct();
		TArray<uint8> Legacy, Current;
		FMemoryWriter OldWriter(Legacy, bPersistent);
		OldWriter.ArIsSaveGame = bSaveGame;
		Type->SerializeTaggedProperties(OldWriter, reinterpret_cast<uint8*>(&Field), Type, nullptr);
		if (OldWriter.IsError() || Legacy.IsEmpty()) { return false; }

		FMemoryReader Reader(Legacy, bPersistent);
		Reader.ArIsSaveGame = bSaveGame;
		FWSFBattleField25D Loaded;
		Type->SerializeItem(Reader, &Loaded, nullptr);
		if (Reader.IsError() || Reader.Tell() != Legacy.Num() || !SameField(Field, Loaded)) { return false; }

		FMemoryWriter Writer(Current, bPersistent);
		Writer.ArIsSaveGame = bSaveGame;
		Type->SerializeItem(Writer, &Loaded, nullptr);
		return !Writer.IsError() && Legacy == Current;
	}

	static bool RoundTrip(FWSFBattleField25D& Field, TArray<uint8>& Bytes)
	{
		FMemoryWriter Writer(Bytes, true);
		WSFBattleFieldSerialization::SerializePayload(FStructuredArchiveFromArchive(Writer).GetSlot(), Field);
		if (Writer.IsError() || Bytes.Num() != 28 + 7 * Field.Cells.Num()) { return false; }
		FWSFBattleField25D Loaded;
		Loaded.Initialize(1, 1);
		Loaded.SurfaceKeys.Add(256);
		Loaded.SurfaceRecipes.AddDefaulted();
		FMemoryReader Reader(Bytes, true);
		WSFBattleFieldSerialization::SerializePayload(FStructuredArchiveFromArchive(Reader).GetSlot(), Loaded);
		return !Reader.IsError() && Reader.Tell() == Bytes.Num() && SameField(Field, Loaded)
			&& Loaded.SurfaceKeys.IsEmpty() && Loaded.SurfaceRecipes.IsEmpty();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBattleFieldSerializationTest, "WarSim.M1.Spatial.FieldSerialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBattleFieldSerializationTest::RunTest(const FString&)
{
	using namespace WSFBattleFieldSerializationTest;
	FWSFBattleField25D Original;
	Original.Initialize(2, 1, 63.25f, FVector2f(-5.75f, 19.5f));
	Original.Cells[0].BaseHeight = -10.125f;
	Original.Cells[0].TerrainPaletteIndex = 7;
	Original.Cells[0].BaseSurfaceIndex = 3;
	Original.Cells[0].SurfaceMode = 2;
	TestTrue(TEXT("普通内存归档沿用旧逐属性格式"), CheckFallback(Original, false, false));
	TestTrue(TEXT("持久内存归档仍回退到逐属性读写"), CheckFallback(Original, true, false));
	TestTrue(TEXT("SaveGame 沿用旧逐属性格式"), CheckFallback(Original, true, true));

	FWSFBattleField25D Field;
	TArray<uint8> EmptyBytes, Bytes;
	TestTrue(TEXT("空场地也能完整覆盖已有网格"), RoundTrip(Field, EmptyBytes));
	// 超过 16384 格整块四格，块首尾使用不同的高度与地表记录。
	Field.Initialize(4097, 4, 87.25f, FVector2f(41.75f, -102.125f));
	for (int32 I = 0; I < Field.Cells.Num(); ++I)
	{
		auto& Cell = Field.Cells[I];
		Cell.BaseHeight = FMath::AsFloat(0xc1000001u + uint32(I));
		Cell.TerrainPaletteIndex = uint8(I);
		Cell.BaseSurfaceIndex = uint8(255 - (I & 255));
		Cell.SurfaceMode = uint8(I % 3);
	}
	Field.Cells[0].BaseHeight = -0.0f;
	Field.Cells[0].TerrainPaletteIndex = 37;
	Field.Cells[0].SurfaceMode = 1;
	Field.Cells[16384].SurfaceMode = 2;
	Field.SurfaceKeys.Init(256, Field.Cells.Num());
	Field.SurfaceRecipes.AddDefaulted();
	if (!TestTrue(TEXT("跨块逐位还原所有字段和历史模式，不保存运行时配方"), RoundTrip(Field, Bytes))) { return false; }
	const uint8 FirstCell[] = { 0, 0, 0, 0x80, 37, 255, 1 };
	TestTrue(TEXT("首格按小端保存负零和三个地表字节"), FMemory::Memcmp(Bytes.GetData() + 28, FirstCell, 7) == 0);

	// 只破坏生产代码生成的合法数据。任意失败都应保留原场地及其运行时索引。
	Original.SurfaceKeys.Init(256, Original.Cells.Num());
	Original.SurfaceRecipes.AddDefaulted();
	auto Rejects = [&Original](const TArray<uint8>& Damaged)
	{
		auto Loaded = Original;
		FMemoryReader Reader(Damaged, true);
		WSFBattleFieldSerialization::SerializePayload(FStructuredArchiveFromArchive(Reader).GetSlot(), Loaded);
		return Reader.IsError() && SameField(Original, Loaded)
			&& Original.SurfaceKeys == Loaded.SurfaceKeys && Original.SurfaceRecipes == Loaded.SurfaceRecipes;
	};
	auto Damaged = Bytes;
	Damaged[0] ^= 1;
	TestTrue(TEXT("文件标识损坏时拒绝替换"), Rejects(Damaged));
	Damaged = Bytes;
	Damaged[24] ^= 1;
	TestTrue(TEXT("格数与尺寸不符时拒绝替换"), Rejects(Damaged));
	Damaged = Bytes;
	Damaged[7] |= 0x40; // 宽度加 2^30，乘四后若用 int32 会恰好回绕到原格数。
	TestTrue(TEXT("尺寸乘积溢出时拒绝替换"), Rejects(Damaged));
	Bytes.Pop();
	TestTrue(TEXT("最后一块截断时保留整个原场地"), Rejects(Bytes));
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
