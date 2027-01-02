// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "WSFWaterSurfaceComponent.generated.h"

class FWSFBattleSimulation;
class FWSFEnvironmentSimulator;
namespace WSFWaterSurface { struct FSource; struct FMap; struct FInputChanges; }
class UDynamicMeshComponent;
class UMaterialInterface;
struct FWSFBattleField25D;
struct FWSFBattleTerrainChanges;

/**
 * 关卡和战局共用的水面。按世界厘米在宿主上创建独立的可裁剪分块，不参与导航、碰撞和仿真。
 * 顶点 RG 为按水位坡度估算的相对流速，B 为水深，A 为浅岸。冰和烟幕另用不透明顶点色。
 */
UCLASS(Transient, NotBlueprintable)
class WSFBATTLEVIEW_API UWSFWaterSurfaceComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	/** 动态水材质显式声明历史 UV 契约，旧材质仍按原来的单组 UV 绘制。 */
	static bool SupportsInterpolation(const UMaterialInterface* Material);
	/** 声明 WSFIceStrength 的水材质从 UV6 读取冰厚（厘米）与冻结掩码。 */
	static bool SupportsIce(const UMaterialInterface* Material);

	/** 关卡或城建快照。冻结标记与水深一一对应，缺省为无冰。更新矩形按格号左闭右开，自动包含邻域。 */
	bool Update(const FWSFBattleField25D& Field, TConstArrayView<float> Depth,
		UMaterialInterface* Material, const FIntRect* DirtyCells = nullptr, TConstArrayView<uint8> Frozen = {},
		TConstArrayView<double> IceCm = {});

	/** 直接借用环境的水深和元素层。零秒立即提交并清除历史；永不插值的战斗代显关闭历史分配。 */
	bool UpdateEnvironment(const FWSFBattleField25D& Field, const FWSFEnvironmentSimulator& Environment,
		UMaterialInterface* Material, const FIntRect* DirtyCells = nullptr, float BlendSeconds = 0.f, bool bAllowHistory = true);

	/** 前一刻已退水的面片还在做过渡。停止推进时，宿主须在过渡结束后以零秒提交一次。 */
	bool HasPendingShoreline() const { return bPendingShoreline; }

	/** 独立撤下水面，保留宿主和地面。 */
	void ResetSurface();
	int32 GetBlockCount() const { return Blocks.Num(); }
	int32 GetTriangleCount() const { return TriangleCount; }

	/** 读取本帧实际显示的冰面三角形。只在仿真确认冻结后使用，岸边不低于脚下地面。 */
	float SampleIceHeight(FVector2f XY, float Floor) const;

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
	/** 借用当前分块，重新提交或退水后须再次查询。GPU 纯液态分块不保留动态网格副本。 */
	const UDynamicMeshComponent* GetDisplayBlock(FIntPoint Key) const;
	/** 本组件生命周期内实际重新采样的块数，未变化的输入不计入。 */
	uint64 GetSampledBlockCount() const { return SampledBlocks; }
#endif

protected:
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class AWSFDynamicBattleTerrainActor;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FWSFWaterShorelineTest;
#endif
	struct FBlock
	{
		// 宿主管理已注册的组件。布局按格间面片记录，首三角用于常数时间定位冰面。
		TWeakObjectPtr<UDynamicMeshComponent> Mesh;
		// 非战时没有战局的变更表。只缓存有水块及边缘一圈的实际采样输入，保留原始精度。
		struct FInput
		{
			float Bed;
			float Depth;
			uint8 Effects;
			uint8 Ice;
		};
		TArray<FInput> Inputs;
		bool Capture(const WSFWaterSurface::FSource& Source, const FIntRect& Area);
		void CaptureGPU(const WSFWaterSurface::FSource& Source, const FIntRect& Area, WSFWaterSurface::FInputChanges& Changes);
		TArray<uint8> Layout;
		// 仅记录目标时刻湿面。临时保留的退水面不能传给下一个时刻再次取并集。
		TBitArray<> WetFaces;
		bool bPending = false;
		bool bHasIce = false;
		TArray<int32> FirstTriangle;
		int32 Triangles = 0;
		// 仅 GPU 路径使用。掩码是本块所有引用格心所在的 3 × 3 个候选页。
		uint16 PageMask = 0;
		int32 GeometryBytes = 0;
	};
	TMap<FIntPoint, FBlock> Blocks;
	/** 仅新水材质的纯液态场景持有一组共享资源。退水过渡结束后下一次提交回收临时面片。 */
	TSharedPtr<WSFWaterSurface::FMap, ESPMode::ThreadSafe> WaterMap;
	float BlendEndSeconds = 0.f;
	TWeakObjectPtr<UMaterialInterface> LastMaterial;
	FIntPoint Size = FIntPoint::ZeroValue;
	FVector2f Origin = FVector2f::ZeroVector;
	float Spacing = 0.f;
	int32 TriangleCount = 0;
	bool bPendingShoreline = false;
	/** 已提交全干状态但未分配 GPU 图，下一次注水仍须从干岸平滑升起。 */
	bool bDryGPU = false;
#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
	uint64 SampledBlocks = 0;
#endif

	/** 战局复用现有的分块输入变化记录，避免为了显示水体再扫描整张深度图。 */
	bool UpdateBattle(const FWSFBattleSimulation& Simulation, UMaterialInterface* Material,
		const FWSFBattleTerrainChanges& Changes);
	bool Submit(const WSFWaterSurface::FSource& Source, UMaterialInterface* Material,
		TConstArrayView<FIntRect> Regions, bool bFull, float BlendSeconds = 0.f);
	void ClearBlocks();
	bool SubmitGPU(const WSFWaterSurface::FSource& Source, UMaterialInterface* Material,
		const TBitArray<>& Dirty, float Now, float Duration);
};
