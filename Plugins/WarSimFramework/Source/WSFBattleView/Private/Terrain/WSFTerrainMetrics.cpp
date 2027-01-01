// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainMetrics.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include <atomic>

namespace WSFTerrainMetrics
{
	// 异步收集网格批次和延迟释放资源的线程都可能改变计数。每个计数互不依赖，
	// 所有者释放顺序由渲染队列保证，不通过统计器跨线程发布渲染数据。
	static std::atomic<uint32> ActiveWindows{0};
	static std::atomic<uint64> WorkCycles[int32(EWork::Count)]{};
	static std::atomic<uint64> WorkCalls[int32(EWork::Count)]{};
	static std::atomic<uint64> LiveBytes[int32(EPool::Count)]{};

	FScope::FScope(EWork InWork)
		: Work(InWork), Start(ActiveWindows.load(std::memory_order_relaxed) ? FPlatformTime::Cycles64() : 0)
	{
	}

	FScope::~FScope()
	{
		if (!Start) { return; }
		WorkCycles[int32(Work)].fetch_add(FPlatformTime::Cycles64() - Start, std::memory_order_relaxed);
		WorkCalls[int32(Work)].fetch_add(1, std::memory_order_relaxed);
	}

	void FAllocation::Set(EPool Pool, uint64 Bytes)
	{
		uint64& Old = Capacity[int32(Pool)];
		if (Bytes == Old) { return; }
		auto& Total = LiveBytes[int32(Pool)];
		if (Bytes > Old) { Total.fetch_add(Bytes - Old, std::memory_order_relaxed); }
		else { Total.fetch_sub(Old - Bytes, std::memory_order_relaxed); }
		Old = Bytes;
	}

	FAllocation::~FAllocation()
	{
		for (int32 I = 0; I < int32(EPool::Count); ++I) { Set(EPool(I), 0); }
	}

	struct FWindow::FData
	{
		TArray<FSample> Samples;
		uint64 LastCycles[int32(EWork::Count)] = {};
		uint64 LastCalls[int32(EWork::Count)] = {};
		bool bStarted = false;

		void Capture()
		{
			check(IsInRenderingThread());
			FSample Frame;
			for (int32 I = 0; I < int32(EWork::Count); ++I)
			{
				const uint64 Cycles = WorkCycles[I].load(std::memory_order_relaxed);
				const uint64 Calls = WorkCalls[I].load(std::memory_order_relaxed);
				Frame.TimeMs[I] = FPlatformTime::ToMilliseconds64(Cycles - LastCycles[I]);
				Frame.Calls[I] = Calls - LastCalls[I];
				LastCycles[I] = Cycles;
				LastCalls[I] = Calls;
			}
			for (int32 I = 0; I < int32(EPool::Count); ++I)
			{
				Frame.Bytes[I] = LiveBytes[I].load(std::memory_order_relaxed);
			}
			if (bStarted) { Samples.Add(Frame); }
			bStarted = true;
		}
	};

	FWindow::FWindow() : Data(MakeShared<FData, ESPMode::ThreadSafe>())
	{
		ActiveWindows.fetch_add(1, std::memory_order_relaxed);
	}

	FWindow::~FWindow()
	{
		ActiveWindows.fetch_sub(1, std::memory_order_relaxed);
	}

	void FWindow::MarkFrame()
	{
		ENQUEUE_RENDER_COMMAND(WSFTerrainSampleFrame)([CaptureData = Data](FRHICommandListImmediate&)
		{
			CaptureData->Capture();
		});
	}

	TArray<FSample> FWindow::Resolve()
	{
		check(IsInGameThread());
		FlushRenderingCommands();
		return MoveTemp(Data->Samples);
	}
}

#endif
