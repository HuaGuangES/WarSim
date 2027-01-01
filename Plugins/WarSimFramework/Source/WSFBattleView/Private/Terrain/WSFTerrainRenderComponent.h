// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Components/MeshComponent.h"
#include "WSFTerrainRenderComponent.generated.h"

struct FWSFTerrainRenderPacket;

/** 可见性、材质和包围盒的最小管理单元。拾取只使用底层地床，这里没有碰撞或独立网格。 */
UCLASS(Transient, NotBlueprintable)
class UWSFTerrainRenderComponent final : public UMeshComponent
{
	GENERATED_BODY()

public:
	/** 发布完整描述。光追几何只在首次提交和真实形变时替换，返回光追流提交字节数。 */
	uint64 PublishTerrain(FWSFTerrainRenderPacket&& Packet);
	virtual int32 GetNumMaterials() const override { return 1; }
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

protected:
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual void SendRenderDynamicData_Concurrent() override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FWSFTerrainRenderSnapshotTest;
#endif
	TSharedPtr<const FWSFTerrainRenderPacket, ESPMode::ThreadSafe> Snapshot;
	FBoxSphereBounds LocalBounds = FBoxSphereBounds(ForceInit);
};
