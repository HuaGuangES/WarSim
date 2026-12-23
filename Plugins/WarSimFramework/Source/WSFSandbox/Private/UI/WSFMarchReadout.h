// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Battle/WSFBattleScenario.h"
#include "Data/WSFTroopTypes.h"
#include "Debug/WSFSandboxNavigation.h"
#include "Tags/WSFUnitTags.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFMarchReadout.h
 * @brief 在一帧内只读场景当前军令、地表与通行参数，避免重开后保留旧地表、通行组或成员引用。
 */
namespace WSFMarchSandbox
{
	/** 观察对象失锁时只提供位置参照，不参与仿真索敌或武器选择。只在绘制单人面板或操控实验时查询。 */
	inline int32 ReferenceEnemy(const FWSFUnitSoA& Units, int32 Source)
	{
		if (!Units.bAlive.IsValidIndex(Source) || !Units.bAlive[Source])
		{
			return INDEX_NONE;
		}
		const int32 Locked = Units.LastTargetUnitIndex[Source];
		if (Units.bAlive.IsValidIndex(Locked) && Units.bAlive[Locked])
		{
			return Locked;
		}
		int32 Target = INDEX_NONE;
		float Best = MAX_flt;
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			if (Units.bAlive[I] && Units.FactionId[I] != Units.FactionId[Source])
			{
				const float D = FVector2f::DistSquared(Units.Pos2D[I], Units.Pos2D[Source]);
				if (D < Best)
				{
					Target = I;
					Best = D;
				}
			}
		}
		return Target;
	}

	/** 仅给内置战斗动作提供中文短名。是否显示及能否开关，以战局对当前成员的实际授权为准。 */
	struct FCapability
	{
		FGameplayTag Tag;
		const TCHAR* Name;
	};

	/** 按钮、操作记录与增减差额统一使用当前在场人数，不把已阵亡和撤离的成员算入。 */
	inline int32 ActiveMemberCount(const AWSFBattleScenario& Scene, FWSFSquadId Selected = {})
	{
		const auto Id = Selected.IsValid() ? Selected : Scene.GetPrimarySquad();
		const auto& Squads = Scene.GetBattle()->GetSimulation().GetSquads();
		const auto* Squad = Squads.FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
		return Squad ? Squad->AliveCount : 0;
	}

	inline TConstArrayView<FCapability> CombatCapabilities()
	{
		using namespace WSFTags::Capability;
		static const FCapability Choices[] = {
			{ MovingFire, TEXT("移动射击") }, { Ranged, TEXT("射击") }, { Charge, TEXT("冲锋") },
			{ Brace, TEXT("架枪") }, { Shield, TEXT("举盾") }, { Melee, TEXT("近战") }
		};
		return MakeArrayView(Choices);
	}

	/** 持久化的部分只有值。场景、队伍、行为配置和地表的引用均由读数对象在本帧重新取得。 */
	struct FTacticalSnapshot
	{
		using FMembers = TArray<FWSFTacticalStatus, TInlineAllocator<8>>;
		FMembers Members;
		int32 Leader = INDEX_NONE;
		int32 Observer = INDEX_NONE;
		int32 Close = 0;
		float Distance = 0;
		bool bStaggered = false;

		uint64 Session = MAX_uint64;
		int64 Tick = INDEX_NONE;
		EWSFBattlePhase Phase = {};
		int32 Revision = INDEX_NONE;
		FWSFSquadId Id;
		int32 Requested = INDEX_NONE;
		int32 Alive = 0;
		int32 Slots = 0;
		bool bExpanded = false;
		bool bRecovery = false;
	};

	/**
	 * 观察编号始终是编制下标。普通操作读取独立完整快照，只有 HUD 提供跨渲染帧的存储。
	 * 折叠时保留领袖与观察成员。战中多军团需要的归槽统计仍覆盖全队，每个逻辑步只计算一次。
	 */
	struct FTacticalView
	{
	private:
		FTacticalSnapshot Local;

	public:
		const FWSFSquadRuntime* Squad = nullptr;
		FWSFTacticStatus Tactic;
		const UWSFBehaviorProfile* Profile = nullptr;
		const FTacticalSnapshot& Sample;
		const FTacticalSnapshot::FMembers& Members;
		const int32& Leader;
		const int32& Observer;
#if WITH_DEV_AUTOMATION_TESTS
		int32 StatusQueries = 0;
		bool bCacheHit = false;
#endif
		FTacticalView(const FTacticalView&) = delete;
		FTacticalView& operator=(const FTacticalView&) = delete;

		explicit FTacticalView(const AWSFBattleScenario& Scene, int32 ObservedMember = INDEX_NONE, FWSFSquadId Selected = {},
			FTacticalSnapshot* Cache = nullptr, bool bExpanded = true, bool bMultiple = false)
			: Sample(Cache ? *Cache : Local), Members(Sample.Members), Leader(Sample.Leader), Observer(Sample.Observer)
		{
			auto& Out = Cache ? *Cache : Local;
			const auto Id = Selected.IsValid() ? Selected : Scene.GetPrimarySquad();
			const auto& Battle = *Scene.GetBattle();
			const auto& Sim = Battle.GetSimulation();
			Squad = Sim.GetSquads().FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
			Profile = Scene.GetBehaviorProfile(Id);
			if (!Squad || !Profile)
			{
				Out = {};
				return;
			}
			Scene.GetSquadTactic(Id, Tactic);
			const int64 Tick = Battle.GetStepAccumulator().CurrentTickIndex;
			const bool bRecovery = bMultiple && Sim.GetPhase() != EWSFBattlePhase::PreBattleDeployment;
			// 暂停换帅、增减员、改令等不一定推进逻辑钟。另按会话和场景修订号失效。
			if (Cache && Out.Session == Battle.GetSessionRevision() && Out.Tick == Tick && Out.Phase == Sim.GetPhase()
				&& Out.Revision == Scene.Revision && Out.Id == Id && Out.Requested == ObservedMember
				&& Out.Alive == Squad->AliveCount && Out.Slots == Squad->MemberUnitIndices.Num()
				&& Out.bExpanded == bExpanded && Out.bRecovery == bRecovery)
			{
#if WITH_DEV_AUTOMATION_TESTS
				bCacheHit = true;
#endif
				return;
			}
			Out.Session = Battle.GetSessionRevision();
			Out.Tick = Tick;
			Out.Phase = Sim.GetPhase();
			Out.Revision = Scene.Revision;
			Out.Id = Id;
			Out.Requested = ObservedMember;
			Out.Alive = Squad->AliveCount;
			Out.Slots = Squad->MemberUnitIndices.Num();
			Out.bExpanded = bExpanded;
			Out.bRecovery = bRecovery;
			Out.Leader = Out.Observer = INDEX_NONE;
			Out.Close = 0;
			Out.Distance = 0;
			Out.bStaggered = false;
			Out.Members.Reset();
			if (bExpanded)
			{
				Out.Members.Reserve(Out.Alive);
			}
			const auto& Units = Sim.GetUnits();
			int32 Requested = INDEX_NONE;
			for (int32 I = 0; I < Out.Slots; ++I)
			{
				const int32 Unit = Squad->MemberUnitIndices[I];
				if (!Units.bAlive[Unit])
				{
					continue;
				}
				// 已有首位普通成员后，只查指定成员和可能的领袖。位置只做初筛，重叠时仍以 bLeaderSelf 为准。
				if (!bExpanded && !bRecovery && I != ObservedMember && Focus() && !Focus()->bLeaderSelf
					&& (Leader != INDEX_NONE || FVector2D(Units.Pos2D[Unit]) != Focus()->LeaderPosition))
				{
					continue;
				}
				FWSFTacticalStatus Status;
#if WITH_DEV_AUTOMATION_TESTS
				++StatusQueries;
#endif
				if (!Sim.GetTacticalStatus(Id, I, Status))
				{
					continue;
				}
				if (bRecovery)
				{
					Out.Close += Status.SlotDistance <= 100.0f;
					Out.Distance = FMath::Max(Out.Distance, Status.SlotDistance);
					Out.bStaggered |= Status.bStaggered;
				}
				const bool bDefault = Observer == INDEX_NONE || (!Status.bLeaderSelf && Members[Observer].bLeaderSelf);
				if (!bExpanded && !bDefault && !Status.bLeaderSelf && I != ObservedMember)
				{
					continue;
				}
				const int32 At = Out.Members.Add(Status);
				if (I == ObservedMember)
				{
					Requested = At;
				}
				if (Status.bLeaderSelf)
				{
					Out.Leader = At;
				}
				if (bDefault)
				{
					Out.Observer = At;
				}
			}
			if (Requested != INDEX_NONE)
			{
				Out.Observer = Requested;
			}
		}

		const FWSFTacticalStatus* Focus() const
		{
			return Members.IsValidIndex(Observer) ? &Members[Observer] : nullptr;
		}

		int32 NextLeader() const
		{
			return Members.IsEmpty() ? INDEX_NONE : Members[(Leader + 1) % Members.Num()].Member;
		}

		FString LeaderLabel() const
		{
			if (!Focus())
			{
				return TEXT("无人留场");
			}
			switch (Focus()->Leader)
			{
			case EWSFLeaderState::Unassigned: return TEXT("无领袖");
			case EWSFLeaderState::Fallen: return TEXT("领袖阵亡");
			case EWSFLeaderState::Separated: return TEXT("领袖失联");
			default:
				return Leader == INDEX_NONE ? TEXT("外队领袖")
					: FString::Printf(TEXT("领袖 %d 号"), Members[Leader].Member + 1);
			}
		}

		/** 区分求值时给出的意图和本步实际动作，尤其是战中收到整队行军令期间。 */
		FString IntentLabel() const;
		FString ExecutionLabel() const;
		static FString ExecutionLabel(const FWSFTacticalStatus& Status);

		/** 从原始条件表和上次决策命中序号读取，显示层不再次调用条件处理器。 */
		/** 只读策略进入时的采样。既有单兵规则仍按本次执行对应的阶段查找。 */
		FString TacticReason() const;
		FString ConditionLabel() const;
		void DescribeConditions(FString& All, FString& Any) const;
	};

	struct FReadout
	{
		const AWSFBattleScenario& Scenario;
		const UWSFBattleWorldSubsystem& Battle;
		const FWSFBattleField25D& Field;
		WSFSandboxNavigation::FFlowView Navigation;
		FTacticalView Tactics;

		explicit FReadout(const AWSFBattleScenario& InScenario, int32 ObservedMember = INDEX_NONE, FWSFSquadId Selected = {},
			FTacticalSnapshot* Cache = nullptr, bool bExpanded = true, bool bMultiple = false)
			: Scenario(InScenario)
			, Battle(*InScenario.GetBattle())
			, Field(Battle.GetSimulation().GetBattleField())
			, Navigation(Battle.GetSimulation(), Selected.IsValid() ? Selected : InScenario.GetPrimarySquad())
			, Tactics(InScenario, ObservedMember, Selected, Cache, bExpanded, bMultiple)
		{
		}

		/** 兵种表的本地化名称优先，允许新建表行还未填写显示名。 */
		FString TroopLabel(FName Name) const
		{
			const auto* Table = Scenario.GetActivePreset()->TroopTable.Get();
			const auto* Row = Table ? Table->FindRow<FWSFTroopTableRow>(Name, TEXT("WSFMarchSandbox"), false) : nullptr;
			return Row && !Row->DisplayName.IsEmpty() ? Row->DisplayName.ToString() : Name.ToString();
		}

		float GroundCost(FIntPoint Cell) const
		{
			bool bPassable = false;
			return Navigation.Costs.EvaluateCellCost(Field, Field.GetCellIndex(Cell), bPassable);
		}

		FString TerrainName(int32 Index) const
		{
			const auto& Palette = Navigation.Simulation.GetTerrainPalette();
			return Palette.IsValidIndex(Index) && Palette[Index] ? Palette[Index]->DisplayName.ToString() : TEXT("未指定");
		}

		FString GroundName(FIntPoint Cell) const
		{
			return TerrainName(Field.GetCell(Cell).TerrainPaletteIndex);
		}

		float SlopeDegrees(FVector2f Point) const
		{
			return FMath::RadiansToDegrees(FMath::Atan(Field.SampleSlopeGradient(Point).Size()));
		}

		/** 判断采样点沿最陡格边能否爬坡。全程是否可达仍须查看实际路线，门体不影响地表读数。 */
		bool CanClimb(FVector2f Point) const
		{
			const FIntPoint Cell = Field.WorldToCell(Point);
			const FVector2f Gradient = Field.SampleSlopeGradient(Point);
			const FIntPoint Offset = FMath::Abs(Gradient.X) >= FMath::Abs(Gradient.Y)
				? FIntPoint(Gradient.X >= 0 ? 1 : -1, 0) : FIntPoint(0, Gradient.Y >= 0 ? 1 : -1);
			const FIntPoint Next = Field.IsValidCell(Cell + Offset) ? Cell + Offset : Cell - Offset;
			return Navigation.Costs.CanTraverseSlopeBetweenCells(Field, Cell.X, Cell.Y, Next.X, Next.Y,
				Navigation.Body.MaxClimbHeightDelta);
		}
	};
}
