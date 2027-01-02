// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "WSFCampaignState.h"

/** 已结算的单个水程时段。释放、到达、入城是本段流量积分，在途和待排是本段末库存。 */
struct FWSFRiverReceipt
{
	FWSFSettlementId Upstream;
	FWSFSettlementId Downstream;
	int64 Phase = INDEX_NONE;
	int64 NextArrivalPhase = INDEX_NONE;
	double ReleasedM3 = 0.;
	double ArrivedM3 = 0.;
	double DeliveredM3 = 0.;
	double InTransitM3 = 0.;
	double WaitingM3 = 0.;
};

/**
 * 城池最近一个完整时段的用水与产粮明细。离城仍记录，读档后从下一时段重新生成。
 * 两项产量均限于灌溉覆盖的产粮建筑，按入库前的产量统计，以便区分缺水减产和仓满损耗。
 */
struct FWSFCityWaterReceipt
{
	int64 Phase = INDEX_NONE;
	double IrrigationM3 = 0.;
	double TranspirationM3 = 0.;
	double PotentialTranspirationM3 = 0.;
	int64 PotentialGrain = 0;
	int64 HarvestedGrain = 0;
	/** 与取水点数组同序。每项是本时段实际根系耗水与潜在需求之比，无需求取一。 */
	TArray<double> Growth;
};

namespace WSFCampaignWater
{
	/** 按本时段而非历史累计供水结算，零需求不减产。已知覆盖比例时也可传等效满足面积和全部面积。 */
	WSFCAMPAIGN_API int32 Harvest(int32 PotentialGrain, double ActualM3, double DemandM3);

	/** 单一上游的有限水量逐期分流。输入已从上游实际释放的体积，按各下游进口限速到岸交付。
	 *  预演不持有下游地形，不能配置水位限高。正式城池还按格心可接纳量限制交付。
	 *  成功时按下游句柄排序并输出同序回执，失败不改变河网和上次回执。
	 */
	WSFCAMPAIGN_API bool AdvanceRiver(TArray<FWSFCampaignWaterRoute>& Routes, FWSFSettlementId Upstream,
		double OutflowM3, double Seconds, TArray<FWSFRiverReceipt>& Out);
}
