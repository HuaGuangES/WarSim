// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Materials/Material.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFWaterBlockComponent.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "WSFEnvironmentSimulator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterHistoryTest, "WarSim.M2.BattleView.WaterHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterHistoryTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	auto* Surface = Terrain->GetWaterSurfaceComponent();
	auto* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	FWSFBattleField25D Field;
	Field.Initialize(97, 65, 200.f);
	FWSFEnvironmentSimulator Env;
	Env.EnsureSized(Field.GetNumCells());
	const int32 Corner = Field.GetCellIndex(31, 31);
	Field.Cells[Corner].BaseHeight = 80.f;
	auto Sync = [&](float Seconds) { return Surface->UpdateEnvironment(Field, Env, Material, nullptr, Seconds); };
	auto Read = [&](FIntPoint Key)
	{
		const auto* Block = Cast<UWSFWaterBlockComponent>(Surface->GetDisplayBlock(Key));
		return Block ? Block->GetWaterFrame() : WSFWaterSurface::FSnapshot{};
	};

	// 左边一格先有水，原岸线跨到共边上的高床。右块尚未创建，也必须从同一个旧岸高起步。
	World->TimeSeconds = 4.;
	Env.SetWaterDepth(Corner - 1, 40.f);
	if (!TestTrue(TEXT("初始水面立即落位"), Sync(.25f) && Read({0, 1}) && Read({0, 1})->PreviousZ.IsEmpty()
		&& !Read({1, 1}))) { return false; }
	World->TimeSeconds = 4.25;
	Env.SetWaterDepth(Corner, 60.f);
	Sync(.25f);
	const auto A = Read({1, 1});
	const auto West = Read({0, 1});
	if (!TestTrue(TEXT("跨块漫滩产生完整过渡流"), A && West && A->BlendSeconds == .25f
		&& A->StartSeconds == 4.25f && A->PreviousZ.Num() == A->Positions.Num()
		&& A->PreviousColors.Num() == A->Positions.Num() && A->PreviousNormals.Num() == A->Positions.Num()
		&& A->PreviousZ.Num() >= 5 && West->PreviousZ.Num() == West->Positions.Num())) { return false; }
	const int32 Shared = West->Grid->VertexIds.IndexOfByKey(32);
	TestTrue(TEXT("新块共边复用原先的河岸高度、流向及法线"), Shared != INDEX_NONE && A->PreviousZ[0] == 40.f
		&& West->PreviousZ[Shared] == A->PreviousZ[0] && West->PreviousNormals[Shared] == A->PreviousNormals[0]
		&& West->PreviousColors[Shared] == A->PreviousColors[0] && A->Positions[0].Z == 140.f);
	TestTrue(TEXT("纯干格从地下进入且运动两端都在包围盒内"), A->PreviousZ[1] == -64.f
		&& A->Bounds.Min.Z <= -64. && A->Bounds.Max.Z >= 140.);
	const int32 Mid = A->Grid->VertexIds.IndexOfByKey(33 * 33);
	TestTrue(TEXT("格内鞍点使用旧四角同一组双线性坐标"), Mid != INDEX_NONE && A->PreviousZ[Mid] == -23.5f);

	// 不依赖编辑器帧率，在原过渡一半时改目标。历史必须取正在显示的水头，而非已预先提交的终点。
	World->TimeSeconds = 4.375;
	Env.SetWaterDepth(Corner, 20.f);
	Sync(.25f);
	const auto B = Read({1, 1});
	if (!TestTrue(TEXT("同一拓扑复用索引"), B && B->Grid == A->Grid && B->PreviousZ.Num() == A->Positions.Num()))
	{
		return false;
	}
	TestTrue(TEXT("中途接续并保持原始历史不变"), B->PreviousZ[0] == 90.f && B->Positions[0].Z == 100.f
		&& A->PreviousZ[0] == 40.f && B->PreviousNormals[0].Equals((A->PreviousNormals[0] + A->Normals[0]).GetSafeNormal())
		&& B->PreviousColors[0].B == (int32(A->PreviousColors[0].B) + A->Colors[0].B + 1) / 2);
	const uint64 Stable = Surface->GetSampledBlockCount();
	Sync(.25f);
	TestEqual(TEXT("重复提交相同状态不重启过渡"), Surface->GetSampledBlockCount(), Stable);
	Sync(0.f);
	const auto Reset = Read({1, 1});
	TestTrue(TEXT("原目标未变也允许瞬时复位"), Reset && !Reset->BlendSeconds && Reset->PreviousZ.IsEmpty()
		&& Reset->PreviousColors.IsEmpty() && Reset->PreviousNormals.IsEmpty());

	World->TimeSeconds = 5.;
	Env.SetWaterDepth(Corner, 0.f);
	Env.SetWaterDepth(Corner - 1, 0.f);
	Sync(.25f);
	const auto Retreat = Read({1, 1});
	TestTrue(TEXT("最后一格水退去时保留一刻旧岸"), Surface->HasPendingShoreline() && Retreat
		&& !Retreat->PreviousZ.IsEmpty() && Retreat->PreviousZ[0] == 100.f
		&& Retreat->Positions[0].Z == 16.f && Retreat->Bounds.Max.Z >= 100.);
	World->TimeSeconds = 5.25;
	Sync(0.f);
	TestTrue(TEXT("休眠收尾清除临时面片"), !Surface->HasPendingShoreline() && !Surface->GetBlockCount());
	Env.SetWaterDepth(Corner, 50.f);
	Sync(.25f);
	Env.GetCellElementMutable(Corner).bFrozenSurface = true;
	Sync(.25f);
	TestTrue(TEXT("结冰立即切至原多材质几何"), !Read({1, 1}) && !Surface->HasPendingShoreline()
		&& Surface->SampleIceHeight(Field.CellToWorldCenter(31, 31), 80.f) == 130.f);
	Env.GetCellElementMutable(Corner).bFrozenSurface = false;
	Sync(.25f);
	TestTrue(TEXT("融冰时不借用液态冰前历史"), Read({1, 1}) && Read({1, 1})->PreviousZ.IsEmpty());
	Env.SetWaterDepth(Corner, 0.f);
	Sync(.25f);
	World->TimeSeconds = 5.5;
	Sync(.25f);
	TestTrue(TEXT("连续推进时下一刻自行回收已退面片"), !Surface->HasPendingShoreline() && !Surface->GetBlockCount());

	// 边缘半格与最近的格心取同一个高度。旧岸线只引用了格心，外沿新面也要从这个高度开始。
	Env.SetWaterDepth(Field.GetCellIndex(1, 1), 40.f);
	Sync(0.f);
	Env.SetWaterDepth(0, 40.f);
	Sync(.25f);
	const auto Edge = Read({0, 0});
	const int32 FirstCell = Edge ? Edge->Grid->VertexIds.IndexOfByKey(34) : INDEX_NONE;
	TestTrue(TEXT("地图外沿复用首格旧岸高"), Edge && Edge->PreviousZ.IsValidIndex(FirstCell)
		&& Edge->PreviousZ[0] == -6.f && Edge->PreviousZ[0] == Edge->PreviousZ[FirstCell]);
	const FIntRect Remote(90, 60, 91, 61);
	Surface->UpdateEnvironment(Field, Env, Material, &Remote, 0.f);
	TestTrue(TEXT("显式复位也清除更新矩形外的历史"), Read({0, 0}) && Read({0, 0})->PreviousZ.IsEmpty());
	return true;
}

#endif
