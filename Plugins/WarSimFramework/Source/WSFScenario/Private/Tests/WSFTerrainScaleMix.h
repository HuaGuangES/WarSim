// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleWorkloads.h"
#include "Determinism/WSFChecksum.h"
#include "Terrain/WSFTerrainLayers.h"

namespace WSFTerrainScale
{
	enum class EMixCase : uint8 { Off, Control, Mixed };

	/**
	 * 两轮使用相同的两槽配置、权重图、主地表和原千人战部署。对照组把两个通道都映射到底色，混合组用两个不同编号。
	 * 每格次地表占 7～112 / 255，两种默认地表的移动和战斗属性相同，便于识别额外查询成本。
	 * 采样后再检查运行实例上的完整索引、属性缓存与部队轨迹，不把全图核验计入装配或帧耗时。
	 */
	struct FMixTrial
	{
		explicit FMixTrial(EMixCase InCase) : Mode(InCase) {}
		bool Enabled() const { return Mode != EMixCase::Off; }

		bool Prepare(FAutomationTestBase& Test, UWSFBattleFieldAsset& Asset)
		{
			const int32 N = Asset.Field.GridWidth;
			auto& Layers = Asset.Layers;
			Asset.Palette.Add(NewObject<UWSFTerrainProfile>(&Asset));
			Layers.MaskWidth = Layers.MaskHeight = N;
			Layers.Weights0.SetNumUninitialized(N * N);
			for (int32 I = 0; I < N * N; ++I)
			{
				const uint8 Weight = Secondary(I);
				Layers.Weights0[I] = FColor(255 - Weight, Weight, 0, 0);
			}
			FString Error;
			if (!Asset.ValidateField(Error)) { Test.AddError(Error); return false; }
			if (Mode == EMixCase::Control) { Layers.LayerSlots = {0, 0, 2, 3, 4, 5, 6, 7}; }
			{
				const double Start = FPlatformTime::Seconds();
				Layers.BakeSurfaces(Asset.Field, FIntRect(0, 0, N, N));
				BakeMs = ElapsedMs(Start);
			}
			return true;
		}

		/** 仿照战局入口，编译操作只修改临时副本。复制、编译均在战局装配总计时内。 */
		bool Compile(FAutomationTestBase& Test, const UWSFBattleFieldAsset& Asset, FWSFBattleField25D& Runtime)
		{
			Runtime = Asset.Field;
			FString Error;
			const double Start = FPlatformTime::Seconds();
			if (!Asset.Layers.CompileSurfaces(Runtime, Error)) { Test.AddError(Error); return false; }
			CompileMs = ElapsedMs(Start);
			return true;
		}

		/** 每次完整逻辑步结束后取样，涵盖预热。只比较实际位置，避免两种地表的有意数据差异。 */
		void Observe(const FWSFBattleSimulation& Sim)
		{
			const auto& Units = Sim.GetUnits();
			Path.AddInt32(Units.NumUnits);
			for (int32 I = 0; I < Units.NumUnits; ++I) { Path.AddVector2f(Units.Pos2D[I]); }
			++Ticks;
		}

		bool Report(FAutomationTestBase& Test, const UWSFBattleFieldAsset& Asset, const FWSFBattleSimulation& Sim) const
		{
			const bool bMix = Mode == EMixCase::Mixed;
			const auto& Field = Sim.GetBattleField();
			const int32 Count = Field.GetNumCells();
			if (!Test.TestTrue(TEXT("实际千人战使用预期的地表索引表与配方数"),
				Sim.GetTerrainPalette().Num() == 2 && Sim.GetUnits().NumUnits == 1000
				&& Count == Asset.Field.GetNumCells() && Field.SurfaceKeys.Num() == (bMix ? Count : 0)
				&& Field.SurfaceRecipes.Num() == (bMix ? RecipeCount : 0))) { return false; }
			for (int32 I = 0; I < Count; ++I)
			{
				const auto* Recipe = Field.SurfaceRecipe(I);
				const auto* Cached = Sim.MixedProperties(I);
				if (Field.Cells[I].TerrainPaletteIndex != 0 || Field.Cells[I].VisualBase() != 0
					|| (bMix ? (!Recipe || !Cached || Recipe->Count != 2 || Recipe->Slots[0] != 0 || Recipe->Slots[1] != 1
						|| Recipe->Weights[1] != Secondary(I) || Recipe->Weights[0] != 255 - Secondary(I))
						: (Recipe || Cached)))
				{
					Test.AddError(FString::Printf(TEXT("千人战第 %d 格的主地表、权重或属性缓存不匹配"), I));
					return false;
				}
			}
			FWSFChecksum Image;
			const auto& Pixels = Asset.Layers.Weights0;
			Image.AddBytes(Pixels.GetData(), SIZE_T(Pixels.Num()) * sizeof(FColor));
			Test.AddInfo(FString::Printf(TEXT("T18|%d|Mix|enabled=%d ticks=%d path=%llu image=%llu recipes=%d keys=%d ")
				TEXT("keyBytes=%llu recipeBytes=%llu bakeMs=%.5f compileMs=%.5f"),
				Field.GridWidth, int32(bMix), Ticks, Path.Finalize(), Image.Finalize(), Field.SurfaceRecipes.Num(),
				Field.SurfaceKeys.Num(), uint64(Field.SurfaceKeys.GetAllocatedSize()), uint64(Field.SurfaceRecipes.GetAllocatedSize()),
				BakeMs, CompileMs));
			return true;
		}

	private:
		static constexpr int32 RecipeCount = 16;
		static uint8 Secondary(int32 Index) { return uint8(7 * (1 + Index % RecipeCount)); }
		EMixCase Mode;
		int32 Ticks = 0;
		FWSFChecksum Path;
		double BakeMs = 0., CompileMs = 0.;
	};
}

#endif
