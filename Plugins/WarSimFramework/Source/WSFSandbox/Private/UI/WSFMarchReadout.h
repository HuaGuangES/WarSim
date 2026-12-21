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

	/**
	 * 从主军团收集在场成员与其本次命中规则。成员号始终使用编制下标，不能把伤亡后紧凑的显示序号传给战局。
	 * 主面板优先观察普通士兵，便于换帅时对照跟随、独立行动及索敌。全队只有领袖时仍能观察本人。
	 */
	struct FTacticalView
	{
		const FWSFSquadRuntime* Squad = nullptr;
		FWSFTacticStatus Tactic;
		const UWSFBehaviorProfile* Profile = nullptr;
		TArray<FWSFTacticalStatus, TInlineAllocator<8>> Members;
		int32 Leader = INDEX_NONE;
		int32 Observer = INDEX_NONE;

		explicit FTacticalView(const AWSFBattleScenario& Scene, int32 ObservedMember = INDEX_NONE, FWSFSquadId Selected = {})
		{
			const auto Id = Selected.IsValid() ? Selected : Scene.GetPrimarySquad();
			Profile = Scene.GetBehaviorProfile(Id);
			if (!Profile)
			{
				return;
			}
			const auto& Sim = Scene.GetBattle()->GetSimulation();
			Squad = Sim.GetSquads().FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
			if (!Squad)
			{
				return;
			}
			Scene.GetSquadTactic(Id, Tactic);
			const auto& Units = Sim.GetUnits();
			Members.Reserve(Squad->AliveCount);
			int32 Requested = INDEX_NONE;
			for (int32 I = 0; I < Squad->MemberUnitIndices.Num(); ++I)
			{
				const int32 Unit = Squad->MemberUnitIndices[I];
				FWSFTacticalStatus Status;
				if (!Units.bAlive[Unit] || !Scene.GetTacticalStatus(Id, I, Status))
				{
					continue;
				}
				const int32 At = Members.Add(Status);
				if (I == ObservedMember)
				{
					Requested = At;
				}
				if (Status.bLeaderSelf)
				{
					Leader = At;
				}
				if (Observer == INDEX_NONE || (!Status.bLeaderSelf && Members[Observer].bLeaderSelf))
				{
					Observer = At;
				}
			}
			if (Requested != INDEX_NONE)
			{
				Observer = Requested;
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

		explicit FReadout(const AWSFBattleScenario& InScenario, int32 ObservedMember = INDEX_NONE, FWSFSquadId Selected = {})
			: Scenario(InScenario)
			, Battle(*InScenario.GetBattle())
			, Field(Battle.GetSimulation().GetBattleField())
			, Navigation(Battle.GetSimulation(), Selected.IsValid() ? Selected : InScenario.GetPrimarySquad())
			, Tactics(InScenario, ObservedMember, Selected)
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
