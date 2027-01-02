// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Components/DynamicMeshComponent.h"
#include "WSFWaterBlockComponent.generated.h"

namespace WSFWaterSurface
{
	struct FMap;
	/** 同一拓扑只准备一次索引和纹理坐标。稀疏岸边只把真正参与绘制的点送给顶点工厂。 */
	struct FTopology
	{
		TArray<int32> VertexIds;
		TArray<uint32> Indices;
		TArray<FVector2f> UVs;
		// GPU 路径的静态顶点。首格心为 (0,0)，外缘另占半格，细分点保持模板的亚格坐标。
		TArray<FVector2f> GridXY;
		// 细分点只读取原四角，不会额外跨页。边界半格复用相邻格心。
		uint16 PageMask = 0;
	};

	/** 工作线程生成完整不可变快照，渲染线程自行比对上一次实际收到的数据，允许同帧合并多次提交。 */
	struct FFrame
	{
		TSharedPtr<const FTopology, ESPMode::ThreadSafe> Grid;
		// 同一水面所有分块引用同一地图。GPU 使用下方包围盒，省去逐点位置、法线、颜色和历史。
		TSharedPtr<FMap, ESPMode::ThreadSafe> Map;
		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<FColor> Colors;
		TArray<FVector2f> IceLayer;
		// 历史端点按当前索引顺序重排。XY 固定在格心或格内细分点，仅水面 Z 随时间移动。
		// 没有过渡的创建、跳步和复位帧保留空数组，不能继续沿用上一批上传的历史。
		float StartSeconds = 0.f;
		float BlendSeconds = 0.f;
		TArray<float> PreviousZ;
		TArray<FVector3f> PreviousNormals;
		TArray<FColor> PreviousColors;
		UE::Geometry::FAxisAlignedBox3d Bounds = UE::Geometry::FAxisAlignedBox3d::Empty();
	};
	using FSnapshot = TSharedPtr<const FFrame, ESPMode::ThreadSafe>;
}

/**
 * 纯液态水的法线、颜色、UV 和位置一一对应，可直接按共享顶点绘制。
 * GPU 分支仅保存稀疏索引和格心坐标。旧材质保留完整的动态网格，冰烟使用引擎多材质代理。
 */
UCLASS(Transient)
class UWSFWaterBlockComponent final : public UDynamicMeshComponent
{
	GENERATED_BODY()
public:
	void Publish(WSFWaterSurface::FSnapshot Next, bool bRebuild, EMeshRenderAttributeFlags Flags);
	WSFWaterSurface::FSnapshot GetWaterFrame() const { return Frame; }

protected:
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual void SendRenderDynamicData_Concurrent() override;

private:
	WSFWaterSurface::FSnapshot Frame;
};
