// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFFloatDeterminism.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFSurfaceBlend.h"
#include "Terrain/WSFTerrainLayers.h"
#include "Terrain/WSFTerrainProfile.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFSurfaceTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecipeTest, "WarSim.M2.Environment.SurfaceRecipes", Flags)
	bool FRecipeTest::RunTest(const FString&)
	{
		FWSFBattleField25D Field;
		Field.Initialize(4, 2, 100.f);
		FWSFTerrainLayers L;
		L.MaskWidth = 4;
		L.MaskHeight = 2;
		L.LayerSlots = {1, 2, 1, 4, 5, 6, 7, 8};
		L.Weights0.SetNumZeroed(8);
		L.Weights0[0] = FColor(26, 0, 0, 0);
		L.Weights0[1] = L.Weights0[2] = FColor(70, 110, 70, 0);
		L.Weights0[3] = FColor(255, 255, 0, 0);
		L.Weights0[4] = FColor(20, 20, 20, 20);
		L.Weights1.SetNumZeroed(8);
		L.Weights1[4] = FColor(20, 20, 20, 20);
		FString Error;
		TestTrue(TEXT("原始底色和权重直接生成自动配方，无须手动激活"), L.CompileSurfaces(Field, Error)
			&& !Field.SurfaceKeys.IsEmpty() && L.SurfaceAt(Field, 1).Slots[0] == 1);
		L.BakeSurfaces(Field, FIntRect(0, 0, 4, 2));
		const auto Light = L.SurfaceAt(Field, 0);
		TestTrue(TEXT("弱笔画保留底层与少量岩石"), Light.Count == 2 && Light.Slots[0] == 0 && Light.Weights[0] == 229);
		const auto Full = L.SurfaceAt(Field, 1);
		TestTrue(TEXT("同槽位叠加后超过更强的单个通道"), Full.Count == 3 && Full.Slots[0] == 1
			&& Full.Weights[0] == 140 && Full.Weights[1] == 110 && Full.Weights[2] == 5);
		const auto Tie = L.SurfaceAt(Field, 3);
		TestTrue(TEXT("超量等权固定选择较小地表槽位"), Tie.Count == 2 && Tie.Slots[0] == 1
			&& Tie.Weights[0] == 128 && Tie.Weights[1] == 127);
		const auto Many = L.SurfaceAt(Field, 4);
		TestTrue(TEXT("两张图的全部通道均进入配方"), Many.Count == 8 && Many.Slots[0] == 0
			&& Many.Weights[0] == 95 && Many.Weights[1] == 40);
		if (!TestTrue(TEXT("重复配方只存一次且纯格继续用原编号"), L.CompileSurfaces(Field, Error)
			&& Field.SurfaceRecipes.Num() == 4 && Field.SurfaceKey(1) == Field.SurfaceKey(2)
			&& Field.SurfaceKey(1) >= 256 && Field.SurfaceKey(6) == 0)) { return false; }
		FWSFChecksum Before, After;
		Field.AppendChecksum(Before);
		L.BakeSurfaces(Field, FIntRect(0, 0, 4, 2));
		TestTrue(TEXT("重复烘焙成功"), L.CompileSurfaces(Field, Error));
		Field.AppendChecksum(After);
		TestTrue(TEXT("重复编译逐格稳定"), Before.Finalize() == After.Finalize());
		L.Weights0[1] = FColor(0, 0, 0, 0);
		TestTrue(TEXT("清空像素后自动退回原底色"), L.CompileSurfaces(Field, Error) && Field.SurfaceKey(1) == 0);
		L.BakeSurface(Field, 1);
		TestTrue(TEXT("擦除返回初始底层"), Field.Cells[1].TerrainPaletteIndex == 0 && Field.Cells[2].TerrainPaletteIndex == 1);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayTest, "WarSim.M2.Environment.SurfaceProperties", Flags)
	bool FGameplayTest::RunTest(const FString&)
	{
		FWSFBattleField25D Field;
		Field.Initialize(2, 2, 100.f);
		FWSFTerrainLayers L;
		L.MaskWidth = L.MaskHeight = 2;
		L.Weights0 = {FColor(0, 74, 54, 0), FColor(0, 74, 53, 0), FColor(0, 0, 0, 0), FColor(0, 0, 0, 0)};
		L.BakeSurfaces(Field, FIntRect(0, 0, 2, 2));
		FString Error;
		if (!TestTrue(TEXT("生成混合表"), L.CompileSurfaces(Field, Error))) { return false; }
		TArray<TObjectPtr<UWSFTerrainProfile>> Palette;
		for (int32 I = 0; I < 3; ++I)
		{
			auto* P = NewObject<UWSFTerrainProfile>();
			P->DefaultFuelTicks = I ? 265 : 10;
			P->bFlammable = I > 0;
			P->bBlocksDirectProjectiles = I > 0;
			P->MeleeDefenseMultiplier = I ? 2.f : 1.f;
			P->RangedEvasionBonus = I ? .5f : 0.f;
			P->CavalryChargeMomentumMultiplier = I ? 0.f : 1.f;
			Palette.Add(P);
		}
		const auto A = WSFSurfaceBlend::At(Field, 0, Palette), B = WSFSurfaceBlend::At(Field, 1, Palette);
		FWSFSurfaceRecipe Broken;
		Broken.Count = 10;
		TestTrue(TEXT("无效格子和异常配方长度安全拒绝"), WSFSurfaceBlend::At(Field, INDEX_NONE, Palette).FuelTicks == 0
			&& WSFSurfaceBlend::Traversal(Broken, {}) == 0.f && WSFSurfaceBlend::Climb(Broken, {}) == 0.f
			&& WSFSurfaceBlend::Resolve(Broken, Palette).FuelTicks == 0);
		TestTrue(TEXT("主槽均为0，两个次层的拦射与引燃覆盖独立越过阈值"), Field.Cells[0].TerrainPaletteIndex == 0
			&& Field.Cells[1].TerrainPaletteIndex == 0 && A.bBlocksDirectProjectiles && A.bFlammable
			&& !B.bBlocksDirectProjectiles && !B.bFlammable);
		TestTrue(TEXT("防御、闪避、冲锋、燃料按比例"), FMath::IsNearlyEqual(A.Defense, 383.f / 255.f)
			&& FMath::IsNearlyEqual(A.Evasion, 64.f / 255.f) && FMath::IsNearlyEqual(A.Charge, 127.f / 255.f)
			&& A.FuelTicks == 138 && B.FuelTicks == 137);
		TArray<FWSFCellElementState> Elements;
		Elements.SetNum(Field.Cells.Num());
		TestTrue(TEXT("实际点火按混合燃料计时，邻格不受影响"), FWSFElementalSurfaceSolver::ApplySurfaceElementCircle(
			Field, {}, Elements, Field.CellToWorldCenter(0, 0), 40.f, EWSFBuiltinElementType::Fire, 0, nullptr, Palette)
			&& Elements[0].RemainingTicks == 138 && Elements[1].RemainingTicks == 0);
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
