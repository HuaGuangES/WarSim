// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "SpatialHash/WSFSpatialHash2D.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFActiveSpatialHashTest, "WarSim.M1.Spatial.ActiveHash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFActiveSpatialHashTest::RunTest(const FString&)
{
	FWSFSpatialHash2D All, Masked;
	constexpr int32 Population = 1600;
	constexpr int32 Capacity = Population * 4;
	for (auto* Index : {&All, &Masked})
	{
		Index->Initialize(FVector2f(-4000, -4000), 100, 80, 80);
		Index->ReserveAgents(Capacity, Capacity);
	}
	const auto* Heads = Masked.GetCellHeads().GetData();
	const auto* Links = Masked.GetNextAgentInCell().GetData();
	const auto* Large = Masked.GetLargeAgentIndices().GetData();

	// 首位和末位均为离场记录，仍保留在场对象的原始编号。掩码只以零与非零区分。
	TArray<FVector2f> Positions;
	Positions.Init(FVector2f::ZeroVector, 6);
	TArray<float> Radii{64, 12, 220, 18, 140, 320};
	TArray<uint8> Active{0, 2, 0, 1, 1, 0};
	Masked.RebuildWithActiveRadii(Positions, Radii, Active);
	TArray<int32> Hits{99};
	Masked.QueryOverlappingDiscs(FVector2f::ZeroVector, 0, Positions, Radii, Hits);
	TestTrue(TEXT("保留前缀，常规层逆序后接巨型层升序"), Hits == TArray<int32>{99, 3, 1, 4});
	TestEqual(TEXT("离场半径不扩大常规层包络"), Masked.GetMaxSmallTierRadius(), 18.f);
	Masked.RebuildWithActiveRadii(Positions, Radii, MakeArrayView(Active).Left(3), 10.f);
	TestTrue(TEXT("短掩码与自定义阈值"), Masked.GetIndexedAgentCount() == 1 && Masked.GetLargeTierAgentCount() == 1);
	Masked.RebuildWithActiveRadii(Positions, Radii, {});
	Hits.Reset();
	Masked.QueryRadius(FVector2f::ZeroVector, 1.f, Positions, Hits);
	TestTrue(TEXT("空掩码清除旧索引"), Hits.IsEmpty() && Masked.GetIndexedAgentCount() == 0
		&& Masked.GetLargeTierAgentCount() == 0 && Masked.GetNextAgentInCell().IsEmpty());

	// 固定在场对象的位置和半径，按原下标交错插入三倍历史记录。增加巨型占比时独立观察尾部扫描。
	for (int32 Stride : {1, 4})
	for (int32 LargePeriod : {50, 4})
	{
		const int32 Count = Population * Stride;
		Positions.Reset(Count);
		Radii.Reset(Count);
		Active.Reset(Count);
		FWSFDeterministicRng Live(281), History(375);
		for (int32 I = 0; I < Count; ++I)
		{
			const bool bActive = (I + 1) % Stride == 0;
			auto& Stream = bActive ? Live : History;
			const float X = Stream.RandRangeFloat(-4100.f, 4100.f);
			const float Y = Stream.RandRangeFloat(-4100.f, 4100.f);
			Positions.Emplace(X, Y);
			Radii.Add((I / Stride) % LargePeriod == 0 ? 195.f : 40.f);
			Active.Add(bActive ? 1 : 0);
		}
		All.RebuildWithRadii(Positions, Radii);
		Masked.RebuildWithActiveRadii(Positions, Radii, Active);
		TestEqual(TEXT("只索引在场圆盘"), Masked.GetIndexedAgentCount(), Population);
		TestEqual(TEXT("巨型层只保留在场索引"), Masked.GetLargeTierAgentCount(), Population / LargePeriod);

		// 逐个比较命中顺序，再用不依赖空间哈希的全扫描核对两种查询的集合及重复项。
		TArray<int32> Expected, Reference;
		for (int32 N = 0; N < 48; ++N)
		for (bool bDiscs : {false, true})
		{
			const int32 Ignore = Count - 1 - N * 31 * Stride;
			const FVector2f Center = Positions[Ignore];
			const float Reach = N == 0 ? 20000.f : 240.f;
			auto Query = [&](const FWSFSpatialHash2D& Index, TArray<int32>& Out)
			{
				Out.Reset();
				if (bDiscs) { Index.QueryOverlappingDiscs(Center, Reach, Positions, Radii, Out, Ignore); }
				else { Index.QueryRadius(Center, Reach, Positions, Out, Ignore); }
			};
			Query(All, Reference);
			Reference.RemoveAll([&](int32 I) { return !Active[I]; });
			Query(Masked, Hits);
			if (!TestTrue(TEXT("全量过滤与掩码入桶的访问顺序相同"), Hits == Reference)) { return false; }
			Expected.Reset();
			for (int32 I = 0; I < Count; ++I)
			{
				const float Radius = Reach + (bDiscs ? Radii[I] : 0.f);
				if (Active[I] && I != Ignore && FVector2f::DistSquared(Center, Positions[I]) <= Radius * Radius)
				{
					Expected.Add(I);
				}
			}
			Hits.Sort();
			if (!TestTrue(TEXT("暴力扫描核对无漏检、误检或重复命中"), Hits == Expected)) { return false; }
		}

		// 只比较同样的 1600 次相交遍历，计时不参与逻辑断言。已入桶后仍允许调用者复查实时在场状态。
		int32 Baseline = 0;
		for (bool bMasked : {false, true})
		{
			auto& Index = bMasked ? Masked : All;
			double Build = 0, Visits = 0;
			int32 Total = 0;
			constexpr int32 Repeats = 8;
			for (int32 Pass = 0; Pass < Repeats; ++Pass)
			{
				const double Begin = FPlatformTime::Seconds();
				if (bMasked) { Index.RebuildWithActiveRadii(Positions, Radii, Active); }
				else { Index.RebuildWithRadii(Positions, Radii); }
				const double Built = FPlatformTime::Seconds();
				for (int32 I = Stride - 1; I < Count; I += Stride)
				{
					Index.ForEachOverlappingDisc(Positions[I], Radii[I], Positions, Radii, I,
						[&](int32 J) { Total += Active[J] != 0; });
				}
				Visits += FPlatformTime::Seconds() - Built;
				Build += Built - Begin;
			}
			if (bMasked) { TestEqual(TEXT("热路径在场命中数不变"), Total, Baseline); }
			else { Baseline = Total; }
			AddInfo(FString::Printf(TEXT("空间索引 | %s 在场 %d 名册 %d 巨型 %d%% | 重建 %.4f 查询 %.4f ms 命中 %d"),
				bMasked ? TEXT("在场") : TEXT("全量"), Population, Count, 100 / LargePeriod,
				1000.0 * Build / Repeats, 1000.0 * Visits / Repeats, Total / Repeats));
		}
	}
	TestTrue(TEXT("预留后全部索引缓冲地址保持不变"), Heads == Masked.GetCellHeads().GetData()
		&& Links == Masked.GetNextAgentInCell().GetData() && Large == Masked.GetLargeAgentIndices().GetData());
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
