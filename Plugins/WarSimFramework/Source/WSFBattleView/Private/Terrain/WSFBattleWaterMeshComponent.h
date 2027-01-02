// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Components/DynamicMeshComponent.h"
#include "WSFBattleWaterMeshComponent.generated.h"

/**
 * 水面仍是一份连续网格，渲染缓冲按地形块拆分。引擎的分组只持有材质裸指针，
 * 每次创建代理时都从受组件保护的材质槽取值，运行中替换水面材质也能同步到所有组。
 */
UCLASS()
class UWSFBattleWaterMeshComponent final : public UDynamicMeshComponent
{
	GENERATED_BODY()

public:
	/** 拓扑和分组一起换代，待调用方写完水位、法线和颜色后统一通知渲染端。 */
	void SetWaterGroups(TUniquePtr<FMeshRenderDecomposition> Groups)
	{
		Decomposition = MoveTemp(Groups);
	}

	/** 仅在销毁并注销后调用。分组三角索引和自动切线独立于网格，清空网格不会一并释放它们。 */
	void ReleaseWaterBuffers()
	{
		Decomposition.Reset();
		AutoCalculatedTangents = UE::Geometry::FMeshTangentsf();
		bAutoCalculatedTangentsValid = false;
	}

protected:
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override
	{
		if (Decomposition)
		{
			for (auto& Group : Decomposition->Groups) { Group->Material = GetMaterial(0); }
		}
		return Super::CreateSceneProxy();
	}
};
