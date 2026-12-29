// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFEncounterRoster.h"
#include "WSFBattleContracts.h"

namespace WSFEncounterRoster
{
	/** 战略相遇顺序只用于稳定结算。默认战术视野观察左方，自动指挥接管右方，
	 *  因此仅在玩家确实属于右方时对调入场位。旁观遭遇和原本在左的玩家保持原序。 */
	static void AlignPlayerSide(FWSFBattleInitContext& Context, FWSFFactionId Player)
	{
		if (!Player.IsValid() || Player != Context.RightSideFactionId)
		{
			return;
		}

		Swap(Context.LeftSideFactionId, Context.RightSideFactionId);
		auto& Squads = Context.ParticipatingSquads;
		Squads.Swap(0, 1);
		// 锚点和朝向属于战场位置，军团句柄、兵种、人数和阵型随军。之后的分队偏移按新侧计算。
		Swap(Squads[0].DeployOffset2D, Squads[1].DeployOffset2D);
		Swap(Squads[0].InitialFacingYaw, Squads[1].InitialFacingYaw);

		// 武将出生点由同阵营军团计算。恢复左军在前的顺序，保留各军内部的武将出场顺序及句柄。
		Context.ParticipatingHeroes.StableSort([Player](const FWSFHeroInstance& A, const FWSFHeroInstance& B)
		{
			return A.FactionId == Player && B.FactionId != Player;
		});
	}
}

bool FWSFEncounterRoster::Expand(FWSFBattleInitContext& Context, const TArray<FWSFEncounterDetachment>& Layout,
	FWSFFactionId Player)
{
	Parts.Reset();
	Owners.Reset();
	bHasExplicitLayout = false;
	TArray<FWSFSquadSpawnSnapshot> Squads;
	if (Context.ParticipatingSquads.Num() != 2) { return false; }
	WSFEncounterRoster::AlignPlayerSide(Context, Player);
	for (const auto& Army : Context.ParticipatingSquads)
	{
		if (Army.InitialSoldierCount <= 0 || Owners.Contains(Army.SquadId)) { return false; }
		Owners.Add(Army.SquadId);
		TArray<const FWSFEncounterDetachment*> Active;
		int64 Total = 0;
		for (const auto& Entry : Layout)
		{
			if (Entry.Source != Army.TroopRowName) { continue; }
			if (Entry.Weight <= 0 || Entry.Troop.IsNone() || Entry.Offset.ContainsNaN()) { return false; }
			if (Active.Num() < Army.InitialSoldierCount)
			{
				Active.Add(&Entry);
				Total += Entry.Weight;
			}
		}
		if (Active.IsEmpty())
		{
			Squads.Add(Army);
			Parts.Add(Army.SquadId, {Army.SquadId, Army.InitialSoldierCount});
			continue;
		}
		// 即使只匹配一支同兵种分队、偏移为零，也应尊重作者指定的阵位。
		bHasExplicitLayout = true;
		// 各分队至少一人。剩余兵力按累计权重整除，避免逐队取整丢兵。限制权重和，保证乘积不溢出。
		if (Total > MAX_int32) { return false; }
		int64 Prefix = 0;
		int32 Assigned = 0;
		for (const auto* Entry : Active)
		{
			Prefix += Entry->Weight;
			const int32 Target = static_cast<int32>((Army.InitialSoldierCount - Active.Num()) * Prefix / Total);
			auto& Spawn = Squads.Add_GetRef(Army);
			Spawn.TroopRowName = Entry->Troop;
			Spawn.InitialSoldierCount = 1 + Target - Assigned;
			Assigned = Target;
			Spawn.DeployOffset2D += FVector2f(Army.FactionId == Context.LeftSideFactionId ? Entry->Offset.X : -Entry->Offset.X, Entry->Offset.Y);
			// 优先沿用首队原始句柄，额外编号避开双方的原编制及已分配编号。
			if (Parts.Contains(Spawn.SquadId))
			{
				int32 Index = Squads.Num();
				while (Context.ParticipatingSquads.ContainsByPredicate([Index](const auto& S) { return S.SquadId.Value == Index; })
					|| Parts.Contains(FWSFSquadId(Index))) { ++Index; }
				Spawn.SquadId = FWSFSquadId(Index);
			}
			Parts.Add(Spawn.SquadId, {Army.SquadId, Spawn.InitialSoldierCount});
		}
	}
	Context.ParticipatingSquads = MoveTemp(Squads);
	return true;
}

bool FWSFEncounterRoster::Merge(const FWSFBattleResult& Report, FWSFBattleResult& Out) const
{
	if (Owners.Num() != 2 || Parts.Num() != Report.SquadOutcomes.Num()) { return false; }
	TSet<FWSFSquadId> Seen;
	TArray<FWSFSquadBattleOutcome> Combined;
	for (const auto Owner : Owners) { Combined.AddDefaulted_GetRef().SquadId = Owner; }
	for (const auto& Item : Report.SquadOutcomes)
	{
		const auto* Part = Parts.Find(Item.SquadId);
		if (!Part || Seen.Contains(Item.SquadId) || Item.SurvivingCount < 0 || Item.KilledCount < 0 || Item.CapturedCount < 0 ||
			int64(Item.SurvivingCount) + Item.KilledCount + Item.CapturedCount != Part->Count) { return false; }
		Seen.Add(Item.SquadId);
		auto& Army = Combined[Part->Owner == Owners[0] ? 0 : 1];
		Army.SurvivingCount += Item.SurvivingCount;
		Army.KilledCount += Item.KilledCount;
		Army.CapturedCount += Item.CapturedCount;
		Army.bRouted |= Item.bRouted;
	}
	Out = Report;
	Out.SquadOutcomes = MoveTemp(Combined);
	return true;
}
