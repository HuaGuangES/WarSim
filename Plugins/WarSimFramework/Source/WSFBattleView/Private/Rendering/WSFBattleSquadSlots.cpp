// Copyright WarSim Team. All Rights Reserved.

#include "Rendering/WSFBattleCrowdRendererActor.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Simulation/WSFBattleRoster.h"

/** 军团固定实例槽。生命周期只由表现层管理，永远不回写仿真的编制、阵亡和视野。 */
void AWSFBattleCrowdRendererActor::FSquadSlots::BeginFrame(
	const FWSFUnitSoA& Units, TConstArrayView<FSquadStyle> Styles)
{
	FirstVisible = INDEX_NONE;
	// 即使减员和补员发生在同一渲染帧内，也必须先释放阵亡者，避免不必要的扩容。
	for (int32 Slot = 0; Slot < Owners.Num(); ++Slot)
	{
		const int32 Unit = Owners[Slot];
		if (Unit == INDEX_NONE) { continue; }
		// 外部同步可切换至另一场仿真，复用同一单位序号。当前帧的样式表已经按兵种和
		// 军团完整句柄解析过槽池，可直接比较归属，避免在原队残留另一场战斗的姿态。
		if (!Units.bAlive.IsValidIndex(Unit) || !Units.bAlive[Unit] || Units.bIsHero[Unit]
			|| Units.AnimState[Unit] == EWSFUnitAnimState::Dead
			|| !Styles.IsValidIndex(Units.SquadIndex[Unit]) || Styles[Units.SquadIndex[Unit]].Slots != this)
		{
			Owners[Slot] = INDEX_NONE;
			Free.Add(Slot);
			Hide(Slot);
		}
	}
}

int32 AWSFBattleCrowdRendererActor::FSquadSlots::Claim(int32 Unit, int32& PreviousSlot)
{
	if (Owners.IsValidIndex(PreviousSlot) && Owners[PreviousSlot] == Unit) { return PreviousSlot; }

	// 同队的补员优先填回空槽，只有超过历史同时在场人数才增加实际实例数。
	// 同一帧的所有新增在收集结束后一起提交，不按单兵反复改变渲染场景分配。
	if (Free.IsEmpty())
	{
		PreviousSlot = Owners.Add(Unit);
		Transforms.Add(FTransform::Identity);
		Data.AddZeroed(FVertexBatch::FloatsPerInstance);
	}
	else
	{
		PreviousSlot = Free.Pop(EAllowShrinking::No);
		Owners[PreviousSlot] = Unit;
	}
	return PreviousSlot;
}

void AWSFBattleCrowdRendererActor::FSquadSlots::Hide(int32 Slot)
{
	// 迷雾只抹去表现数据，不把槽借给别人。阵亡时由 BeginFrame 另外收回所有权。
	float* Values = Data.GetData() + Slot * FVertexBatch::FloatsPerInstance;
	Values[0] = Values[1] = Values[2] = 0.f;
	Values[3] = -1.f;
}

void AWSFBattleCrowdRendererActor::SyncSquadSlots(FVertexBatch& Batch, float BattleSeconds)
{
	constexpr float RetireAfterSeconds = 1.f;
	for (auto It = Batch.Squads.CreateIterator(); It; ++It)
	{
		auto& Slots = *It.Value();
		auto* Component = Slots.Component.Get();
		if (Slots.Free.Num() == Slots.Owners.Num())
		{
			// 全灭后短暂保留整队容量，暂停不推进倒计时。只隐入迷雾的军团不会进入此分支。
			if (Slots.EmptySince < 0.f) { Slots.EmptySince = BattleSeconds; }
			if (BattleSeconds - Slots.EmptySince >= RetireAfterSeconds)
			{
				if (Component) { Component->DestroyComponent(); }
				It.RemoveCurrent();
				continue;
			}
		}
		else
		{
			Slots.EmptySince = -1.f;
		}

		if (!Component)
		{
			Component = CreateVertexComponent(Batch.FixedMesh.Get(), Batch.FixedMaterial.Get());
			Slots.Component = Component;
		}

		const bool bVisible = Slots.FirstVisible != INDEX_NONE;
		// UE 的 GPUScene 用零行列式标记隐藏实例。三轴精确归零，既不将目标藏到远处
		// 撑大包围盒，也不向表现层泄漏迷雾中的位置。隐藏槽折叠在本队一个可见点上。
		const FVector Anchor = bVisible ? Slots.Transforms[Slots.FirstVisible].GetLocation() : GetActorLocation();
		const FTransform Hidden(FQuat::Identity, Anchor, FVector::ZeroVector);
		for (int32 Slot = 0; Slot < Slots.Owners.Num(); ++Slot)
		{
			if (Slots.Data[Slot * FVertexBatch::FloatsPerInstance + 3] < 0.f) { Slots.Transforms[Slot] = Hidden; }
		}

		// 首次以全零变换进入场景时 Lumen 无法为该组件建组。整队消失时撤下渲染代理，
		// 再次露面先写入有效实例，再显示组件。部分减员始终复用原代理。
		if (!bVisible && Component->IsVisible()) { Component->SetVisibility(false); }
		SyncISMBatch(Component, Slots.Transforms, Slots.Data);
		if (bVisible && !Component->IsVisible()) { Component->SetVisibility(true); }
	}
}

void AWSFBattleCrowdRendererActor::FVertexBatch::ClearSquads()
{
	for (auto& Squad : Squads)
	{
		if (auto* Component = Squad.Value->Component.Get()) { Component->DestroyComponent(); }
	}
	Squads.Reset();
}
