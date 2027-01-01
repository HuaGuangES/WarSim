// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * 地形性能专项的独立进程计数器。资源归各自所有者，按实际存活期统计一次。
 * 生产构建保留空接口，未开启专项时也不访问计时器。各平台共用同一套渲染代码。
 */
namespace WSFTerrainMetrics
{
	/** Apply 包含其内部的 Ray。Gather 可能并行执行，只代表工作量，不能相加推断帧间隔。 */
	enum class EWork : uint8 { Apply, Upload, Ray, Gather, Count };
	enum class EPool : uint8 { Vertices, Indices, Height, Color, Ray, Count };

	class FScope final
	{
	public:
#if WITH_DEV_AUTOMATION_TESTS
		explicit FScope(EWork InWork);
		~FScope();

	private:
		const EWork Work;
		const uint64 Start;
#else
		explicit FScope(EWork) {}
#endif
	};

	/**
	 * 只算本插件直接申请的顶点、索引、纹理与光追辅助网格的有效容量。
	 * 不含 RHI 页对齐、描述符、底层加速结构、材质资产、驱动暂存或延迟释放的额外副本。
	 */
	class FAllocation final
	{
	public:
		FAllocation() = default;
		FAllocation(const FAllocation&) = delete;
		FAllocation& operator=(const FAllocation&) = delete;
		void SetVertices(uint64 Bytes) { Set(EPool::Vertices, Bytes); }
		void SetIndices(uint64 Bytes) { Set(EPool::Indices, Bytes); }
		void SetHeight(uint64 Bytes) { Set(EPool::Height, Bytes); }
		void SetColor(uint64 Bytes) { Set(EPool::Color, Bytes); }
		void SetRay(uint64 Bytes) { Set(EPool::Ray, Bytes); }
#if WITH_DEV_AUTOMATION_TESTS
		~FAllocation();

	private:
		void Set(EPool Pool, uint64 Bytes);
		uint64 Capacity[int32(EPool::Count)] = {};
#else
	private:
		void Set(EPool, uint64) {}
#endif
	};

#if WITH_DEV_AUTOMATION_TESTS
	/** 两个相邻帧末标记之间的渲染工作量和窗口末资源快照。 */
	struct FSample
	{
		double TimeMs[int32(EWork::Count)] = {};
		uint64 Calls[int32(EWork::Count)] = {};
		uint64 Bytes[int32(EPool::Count)] = {};
	};

	/**
	 * 仅供规模专项。第一帧标定起点，随后每个帧末依次向渲染队列插入一个采样标记。
	 * 只在停止墙钟和 GPU 收集之后同步一次。排队的标记只持有自身数据，不引用关卡或测试对象。
	 */
	class WSFBATTLEVIEW_API FWindow final
	{
	public:
		FWindow();
		~FWindow();
		FWindow(const FWindow&) = delete;
		FWindow& operator=(const FWindow&) = delete;
		void MarkFrame();
		TArray<FSample> Resolve();

	private:
		struct FData;
		TSharedRef<FData, ESPMode::ThreadSafe> Data;
	};
#endif
}
