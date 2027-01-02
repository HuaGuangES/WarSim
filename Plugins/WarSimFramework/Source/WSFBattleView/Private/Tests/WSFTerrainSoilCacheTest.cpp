// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Hydrology/WSFWaterCycle.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainRenderCache.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "WSFEnvironmentSimulator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainSoilCacheTest, "WarSim.M2.BattleView.TerrainSoilCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainSoilCacheTest::RunTest(const FString&)
{
	// 用四个不同像素核对格心、图外钳制、半格和非对齐采样。保留双线性插值后再除的顺序。
	FWSFTerrainLayers Layers;
	Layers.MaskWidth = Layers.MaskHeight = 2;
	Layers.Weights0 = {FColor(5, 7, 11, 13), FColor(97, 23, 83, 139), FColor(111, 16, 71, 1), FColor(36, 51, 19, 191)};
	Layers.Weights1 = {Layers.Weights0[3], Layers.Weights0[0], Layers.Weights0[1], Layers.Weights0[2]};
	for (const FVector2f UV : {FVector2f(.25f, .25f), FVector2f(.75f, .75f), FVector2f(1.f, 0.f),
		FVector2f(.5f, .25f), FVector2f(.31f, .61f), FVector2f(.250001f, .25f)})
	{
		float Values[8];
		Layers.SampleWeights(UV.X, UV.Y, Values);
		const float X = FMath::Clamp(2.f * UV.X - .5f, 0.f, 1.f);
		const float Y = FMath::Clamp(2.f * UV.Y - .5f, 0.f, 1.f);
		for (int32 K = 0; K < 8; ++K)
		{
			auto Read = [&](int32 I)
			{
				const auto& P = (K < 4 ? Layers.Weights0 : Layers.Weights1)[I];
				const uint8 Channels[] = {P.R, P.G, P.B, P.A};
				return float(Channels[K % 4]);
			};
			const float Expected = FMath::Lerp(FMath::Lerp(Read(0), Read(1), X), FMath::Lerp(Read(2), Read(3), X), Y) / 255.f;
			TestTrue(TEXT("八通道权重次序和精度不变"), Values[K] == Expected);
		}
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Ground = World->SpawnActor<AWSFDynamicBattleTerrainActor>()->GetTerrainSurfaceComponent();
	FWSFBattleField25D Field;
	Field.Initialize(193, 131, 100.f);
	const int32 Count = Field.GetNumCells();
	const int32 I = Field.GetCellIndex(17, 18);
	Layers.MaskWidth = Field.GridWidth;
	Layers.MaskHeight = Field.GridHeight;
	Layers.Weights0.Init(FColor(5, 7, 11, 13), Count);
	Layers.Weights1.Init(FColor(17, 19, 23, 29), Count);
	Layers.LayerSlots = {0, 1, 2, 0, 1, 2, 0, 1};
	Ground->SetGroundAppearance(nullptr, {FLinearColor::Red, FLinearColor::Green, FLinearColor::Blue});
	Ground->SetTerrainLayers(Layers);
	Ground->PreviewField(Field, {});
	auto Color = [&]()
	{
		float Height;
		FVector4f Value;
		FVector3f Normal;
		Ground->InspectDisplayPoint(Field, FVector2f(17.5f, 18.5f), Height, Value, Normal);
		return Value;
	};
	const FVector4f Dry = Color();
	TestTrue(TEXT("未启用水文时没有底色副本"), Ground->DryCellValid.IsEmpty() && !Ground->DryCellRGB);
	TestTrue(TEXT("未铺满的权重由底色补齐"), Dry.Equals(FVector4f(172.f / 255.f, 53.f / 255.f, 30.f / 255.f, 1.f), .000001f));

	FWSFWaterState State;
	State.Config.bEnabled = true;
	State.GridWidth = Field.GridWidth;
	State.GridHeight = Field.GridHeight;
	State.CellSize = Field.CellSize;
	State.Origin2D = Field.Origin2D;
	State.SoilMm.Init(0.f, Count);
	State.RetainedMm.Init(0.f, Count);
	auto Sync = [&]() { return Ground->SyncSoil(Field, &State.Config, State.SoilMm, State.RetainedMm); };
	State.SoilMm[I] = State.Config.SoilCapacityMm;
	if (!TestTrue(TEXT("首次湿色定位单个格心"), Sync() && Ground->RenderCache.IsValid())) { return false; }
	auto& Rects = Ground->RenderCache->ColorRects;
	const FIntRect Pixel(17, 18, 18, 19);
	TestTrue(TEXT("块内单格湿色没有扩至整块或相邻块"), Rects.Num() == 1 && Rects.FindRef(FIntPoint(0, 0)) == Pixel
		&& Ground->ChangedChunks[0] && !Ground->ChangedChunks[1] && !Ground->ChangedChunks[4]);
	Ground->UpdateChunks(Field, {}, nullptr, nullptr, false);
	TestTrue(TEXT("同址同色不重复提交"), !Sync() && Rects.IsEmpty());
	if (Ground->GetTerrainRenderStats().bGPU && !TestTrue(TEXT("只填充本次更新的未量化格心底色"), Ground->DryCellValid.Num() == Count
		&& Ground->DryCellValid[I] && !Ground->DryCellValid[I + 1] && Ground->DryCellRGB
		&& (*Ground->DryCellRGB)[I] == FVector3f(Dry.X, Dry.Y, Dry.Z)))
	{
		return false;
	}
	const auto* Storage = Ground->DryCellRGB.Get();
	State.SoilMm[I] = 0.f;
	State.RetainedMm[I] = State.Config.RetentionMm;
	Ground->UpdateSoilMoisture(Field, State);
	constexpr float Wet = 12.f / 32.f;
	TestTrue(TEXT("原址切换到截留水复用底色且不累积压暗"), Storage == Ground->DryCellRGB.Get()
		&& Color() == Dry * FVector4f(1.f - .33f * Wet, 1.f - .30f * Wet, 1.f - .24f * Wet, 1.f - .32f));
	Ground->MarkChunkCells(23, 24, false);
	State.SoilMm[Field.GetCellIndex(63, 63)] = State.Config.SoilCapacityMm;
	State.SoilMm.Last() = State.Config.SoilCapacityMm;
	TestTrue(TEXT("保留同块的环境更新，远端尾块独立提交"), Sync() && Rects.Num() == 2
		&& Rects.FindRef(FIntPoint(0, 0)) == FIntRect(23, 24, 64, 64)
		&& Rects.FindRef(FIntPoint(3, 2)) == FIntRect(192, 130, 193, 131));
	TestTrue(TEXT("交点的四侧光追块全部更新"), Ground->ChangedChunks[0] && Ground->ChangedChunks[1]
		&& Ground->ChangedChunks[4] && Ground->ChangedChunks[5]);
	Ground->UpdateChunks(Field, {}, nullptr, nullptr, false);

	Layers.Weights0[I] = FColor(0, 255, 0, 0);
	Layers.Weights1[I] = FColor(0, 0, 0, 0);
	Ground->PreviewWeights(Layers, Pixel);
	TestTrue(TEXT("涂绘立即作废旧底色"), Ground->DryCellValid.IsEmpty() && !Ground->DryCellRGB);
	Ground->PreviewField(Field, {}, &Pixel);
	State.RetainedMm[I] = 0.f;
	Ground->UpdateSoilMoisture(Field, State);
	TestTrue(TEXT("干燥后恢复改画的新底色"), Color().Equals(FVector4f(0, 1, 0, 1), .00001f));
	Ground->UpdateSoilMoisture(Field, nullptr);
	TestTrue(TEXT("关闭水文恢复干地并释放浮点副本"), Ground->SoilTint.IsEmpty() && !Ground->DryCellRGB);
	// 控制命令可能与刚显示的目标同色，仍需立即撤下历史。查询颜色始终返回最新权威值。
	FWSFEnvironmentSimulator Env;
	Env.ReserveBuffers(Count);
	State.Config.InitialSaturation = 1.f;
	FString Error;
	if (!Env.ConfigureWaterCycle(Field, State.Config, Error)) { AddError(Error); return false; }
	Ground->UpdateSoilMoisture(Field, &Env, .2f);
	const auto TargetColor = Color();
	const auto BeforeReset = Ground->GetTerrainRenderStats().AttributeBytes;
	TestTrue(TEXT("正常步启用过渡，查询立即命中湿色"), TargetColor.Y < .71f
		&& (!Ground->GetTerrainRenderStats().bGPU || Ground->RenderCache->SoilBlend.Y == .2f));
	Ground->UpdateSoilMoisture(Field, &Env, 0.f);
	TestTrue(TEXT("同色复位清除所有分块时钟，不重复上传颜色"), Ground->RenderCache->SoilBlend.Y == 0.f
		&& !Ground->RenderCache->Tiles.ContainsByPredicate([](const auto& Tile) { return Tile.SoilBlend.Y > 0.f; })
		&& Ground->GetTerrainRenderStats().AttributeBytes == BeforeReset && Color() == TargetColor);

	// 在同一份场地上比对后台准备、连续修订与完整重算。故意选取非整块宽度，让一行跨越多个线性标记。
	FWSFBattleEnvironmentState Climate;
	FWSFWaterWeather Weather;
	Weather.EvaporationMmPerHour = 12.f;
	auto Job = Ground->BeginSoilPreparation();
	TestTrue(TEXT("整图底色冻结后释放有效字节"), Ground->DryCellValid.GetAllocatedSize() == 0);
	if (!TestTrue(TEXT("准备任务持有独立湿色快照"), Job && Job->GetBufferBytes() >= uint64(Count))) { return false; }
	if (!Env.SetWaterWeather(Weather) || !Env.AdvanceWaterPeriod(Field, Climate, 3600.f, Error))
	{
		AddError(Error);
		return false;
	}
	Job->Prepare(Env);
	TestTrue(TEXT("准备未提交时湿色仍为旧值"), Color() == TargetColor);
	Job->Accept();
	Ground->UpdateSoilMoisture(Field, &Env, .2f, true);
	const auto Drier = Ground->SoilTint;
	TestTrue(TEXT("发布消耗准备好的色阶和上传缓冲"), Job->GetBufferBytes() == 0);
	TestTrue(TEXT("蒸发后显示新的湿色"), Color().Y > TargetColor.Y && Ground->LastSoilScanned == Count);
	Ground->UpdateSoilMoisture(Field, &Env, .2f, true);
	TestTrue(TEXT("重复修订直接复用湿色"), Ground->LastSoilScanned == 0);
	Ground->UpdateSoilMoisture(Field, &Env);
	TestTrue(TEXT("显式刷新全量重算结果相同"), Drier == Ground->SoilTint && Ground->LastSoilScanned == Count);

	State.Config.InitialSaturation = .25f;
	if (!Env.ConfigureWaterCycle(Field, State.Config, Error)) { AddError(Error); return false; }
	Ground->UpdateSoilMoisture(Field, &Env, 0.f, true);
	TestTrue(TEXT("重新配置强制完整刷新"), Ground->LastSoilScanned == Count);
	auto Obsolete = Ground->BeginSoilPreparation();
	if (!TestTrue(TEXT("可为新环境准备湿色"), Obsolete.IsValid())) { return false; }
	Env.SetWaterDepth(I, 5.f);
	if (!Env.AdvanceWaterPeriod(Field, Climate, 3600.f, Error)) { AddError(Error); return false; }
	Obsolete->Prepare(Env);
	// 在同一修订、相同环境上取消旧任务再启动新任务。迟到的旧结果不可越过已更换的邮箱。
	if (!TestTrue(TEXT("新任务可取代未发布的旧任务"), Ground->BeginSoilPreparation().IsValid())) { return false; }
	Obsolete->Accept();
	Ground->UpdateSoilMoisture(Field, &Env, .2f, true);
	const auto Local = Ground->SoilTint;
	TestTrue(TEXT("被替换的任务未参与显示"), Obsolete->GetBufferBytes() >= uint64(Count));
	TestTrue(TEXT("局部入渗只访问受影响的行段"), Ground->LastSoilScanned > 0
		&& Ground->LastSoilScanned < Count && Local[I] > 0);
	Ground->UpdateSoilMoisture(Field, &Env);
	TestTrue(TEXT("局部入渗与完整重算逐格相同"), Local == Ground->SoilTint);
	Ground->UpdateSoilMoisture(Field, nullptr);
	Layers.MaskWidth = 2;
	Layers.MaskHeight = 1;
	Layers.Weights0 = {FColor(255, 0, 0, 0), FColor(0, 255, 0, 0)};
	Layers.Weights1.Reset();
	Ground->SetTerrainLayers(Layers);
	Ground->PreviewField(Field, {});
	Ground->UpdateSoilMoisture(Field, State);
	TestTrue(TEXT("独立分辨率仍走半格采样"), Ground->RenderCache->bFineColors && !Ground->DryCellRGB);
	const auto BeforeSnow = Ground->TerrainStats.AttributeBytes;
	State.Season.SnowMm = 7.5;
	Ground->UpdateSoilMoisture(Field, State);
	TestTrue(TEXT("城建积雪单独改变，不重传地形属性"), Ground->SnowMm == 7.5f
		&& Ground->TerrainStats.AttributeBytes == BeforeSnow);
	State.Season.SnowMm = 0.0;
	Ground->UpdateSoilMoisture(Field, State);
	TestTrue(TEXT("融雪归零时清除旧积雪"), Ground->SnowMm == 0.f);
	State.Season.SnowMm = 3.0;
	Ground->UpdateSoilMoisture(Field, State);
	Ground->UpdateSoilMoisture(Field, nullptr);
	TestTrue(TEXT("退出城建时清除场地雪量"), Ground->SnowMm == 0.f);
	// 不依赖宿主材质。用同批三个相邻实例检查根区取样、局部改色和关闭水文后的原色标记。
	auto* Plants = NewObject<UWSFVegetationRenderer>(Ground->GetOwner());
	auto* Mesh = NewObject<UInstancedStaticMeshComponent>(Ground->GetOwner());
	Mesh->SetNumCustomDataFloats(1);
	for (int32 X = 0; X < 3; ++X)
	{
		const FVector2f P = Field.CellToWorldCenter(X, 0);
		Mesh->AddInstance(FTransform(FVector(P.X, P.Y, 0.0)));
		State.SoilMm[X] = X * .5f * State.Config.SoilCapacityMm;
	}
	auto& Roots = Plants->Blocks.FindOrAdd(TPair<FName, FIntPoint>(NAME_None, FIntPoint::ZeroValue));
	Roots.Mesh = Mesh;
	Roots.bMoisture = true;
	Plants->UpdateMoisture(Field, &State);
	const auto& Values = Mesh->PerInstanceSMCustomData;
	if (!TestTrue(TEXT("每株使用自己的根区水分"), Values.Num() == 3 && Values[0] == 1.f
		&& Values[1] == 1.5f && Values[2] == 2.f)) { return false; }
	State.SoilMm[1] = .25f * State.Config.SoilCapacityMm;
	Plants->UpdateMoisture(Field, &State);
	TestTrue(TEXT("只更新中间一株不影响同批邻株"), Values[0] == 1.f && Values[1] == 1.25f && Values[2] == 2.f);
	Plants->UpdateMoisture(Field, nullptr, false);
	TestTrue(TEXT("关闭水文恢复作者原色"), Values[0] == 0.f && Values[1] == 0.f && Values[2] == 0.f);

	// 连续大面积降雨分四个显示帧下发。先检查首次绑定，再模拟暂停水文和复位打断。
	Plants->RegisterComponent();
	TArray<FTransform> Transforms;
	const FVector2f Root = Field.CellToWorldCenter(3, 0);
	Transforms.Init(FTransform(FVector(Root.X, Root.Y, 0.0)), 2048);
	TArray<UInstancedStaticMeshComponent*> Meadows;
	for (int32 Tile = 1; Tile <= 8; ++Tile)
	{
		auto* Grass = NewObject<UInstancedStaticMeshComponent>(Ground->GetOwner());
		Grass->SetNumCustomDataFloats(1);
		Grass->AddInstances(Transforms, false, false, false);
		Meadows.Add(Grass);
		auto& Block = Plants->Blocks.FindOrAdd(TPair<FName, FIntPoint>(NAME_None, FIntPoint(Tile, 0)));
		Block.Mesh = Grass;
		Block.bMoisture = true;
	}
	auto Matching = [&](float Expected)
	{
		int32 Total = 0;
		for (const auto* Grass : Meadows)
		{
			if (Grass->PerInstanceSMCustomData.Num() == 2048
				&& !Grass->PerInstanceSMCustomData.ContainsByPredicate([&](float V) { return V != Expected; })) { ++Total; }
		}
		return Total;
	};
	auto Continuous = [&](float Ratio)
	{
		State.SoilMm[3] = Ratio * State.Config.SoilCapacityMm;
		Plants->ApplyMoisture(Field, State.SoilMm, State.Config.SoilCapacityMm, {}, true);
	};
	State.SoilMm[3] = 0.f;
	Plants->UpdateMoisture(Field, &State);
	TestEqual(TEXT("首次同步立即应用全部根区"), Matching(1.f), 8);
	Continuous(1.f);
	if (!TestTrue(TEXT("连续大图只保留待显示目标"), Plants->PendingMoisture.Num() == 8
		&& Plants->MoistureTicker.IsValid() && Matching(1.f) == 8)) { return false; }
	// 不推进全局时钟，直接驱动本组件的同一回调。改变源数组证明分帧不读取借用指针。
	FTSTicker::RemoveTicker(Plants->MoistureTicker);
	State.SoilMm[3] = 0.f;
	for (int32 Slice = 1; Slice <= 4; ++Slice)
	{
		TestTrue(TEXT("零时间增量也能按帧收尾"), Plants->PublishMoisture(0.f) == (Slice < 4)
			&& Matching(2.f) == Slice * 2);
	}
	Continuous(.5f);
	Plants->UpdateMoisture(Field, nullptr, false);
	TestTrue(TEXT("复位即时清空，旧目标不能迟到覆盖"), !Plants->MoistureTicker.IsValid()
		&& !Plants->PublishMoisture(0.f) && Matching(0.f) == 8);
	Plants->BeginUpdate(false, true);
	Continuous(.75f);
	TestTrue(TEXT("战斗始终同步更新根区"), !Plants->MoistureSlices && Matching(1.75f) == 8);
	Plants->BeginUpdate(false, false);
	Continuous(1.f);
	Plants->DestroyComponent();
	TestTrue(TEXT("撤销组件后不再访问实例"), !Plants->MoistureTicker.IsValid() && !Plants->PublishMoisture(0.f));
	return true;
}

#endif
