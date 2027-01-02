// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCampaignScenario.h"

#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"

namespace
{
	const TCHAR* DescribePlacement(EWSFBuildCheck Result)
	{
		switch (Result)
		{
		case EWSFBuildCheck::Allowed: return TEXT("可建");
		case EWSFBuildCheck::Bounds: return TEXT("占地越界");
		case EWSFBuildCheck::Occupied: return TEXT("占地冲突");
		case EWSFBuildCheck::Terrain: return TEXT("地形禁建");
		case EWSFBuildCheck::Materials: return TEXT("建材不足");
		case EWSFBuildCheck::Encounter: return TEXT("接敌中");
		default: return TEXT("无法开工");
		}
	}

	/** 直接读上一个完整时段。离城时持续结算，切换城市无需倒推收支，更不会二次推进水文。 */
	FString DescribeCityWater(const FWSFCampaignSimulation& Simulation, FWSFSettlementId Id)
	{
		const auto* Water = Simulation.GetCityWaterReceipt(Id);
		if (!Water) { return {}; }
		FString Text;
		if (!Water->Growth.IsEmpty())
		{
			Text = FString::Printf(TEXT("灌溉 %.3g m³    根系用水 %.3g / %.3g m³    农粮 %lld / %lld"),
				Water->IrrigationM3, Water->TranspirationM3, Water->PotentialTranspirationM3,
				Water->HarvestedGrain, Water->PotentialGrain);
		}
		double Outflow = 0., Arrived = 0., Delivered = 0., InTransit = 0., Waiting = 0.;
		int64 Next = INDEX_NONE;
		bool bUpstream = false, bDownstream = false;
		for (const auto& River : Simulation.GetRiverReceipts())
		{
			if (River.Upstream == Id)
			{
				bUpstream = true;
				Outflow += River.ReleasedM3;
			}
			if (River.Downstream != Id) { continue; }
			bDownstream = true;
			Arrived += River.ArrivedM3;
			Delivered += River.DeliveredM3;
			Waiting += River.WaitingM3;
			InTransit += River.InTransitM3;
			if (River.NextArrivalPhase != INDEX_NONE && (Next == INDEX_NONE || River.NextArrivalPhase < Next))
			{
				Next = River.NextArrivalPhase;
			}
		}
		if (bUpstream) { Text += FString::Printf(TEXT("    放水 %.3g m³"), Outflow); }
		if (bDownstream)
		{
			Text += FString::Printf(TEXT("    来水(m³)    到岸 %.3g    入城 %.3g    待排 %.3g    在途 %.3g"),
				Arrived, Delivered, Waiting, InTransit);
			if (Next != INDEX_NONE) { Text += FString::Printf(TEXT("    %lld 段后到岸"), Next - Water->Phase); }
		}
		return Text;
	}
}

/** 内政视图只展示已提交项目和视图当前的预检结果。扣费、工期、邻接与产出统一在战略仿真内结算。 */
void AWSFCampaignScenario::DrawCityStatus(AHUD* HUD, UCanvas* Canvas, const FWSFCampaignCity& City)
{
	const float W = Canvas->ClipX;
	const float H = Canvas->ClipY;
	const float S = FMath::Clamp(FMath::Min(W / 1280.f, H / 720.f), .65f, 2.f);
	const FLinearColor Ink(.009f, .025f, .042f, .94f);
	const FLinearColor Gold(1.f, .73f, .26f);
	const FLinearColor Mint(.32f, .95f, .7f);
	const FLinearColor Sky(.28f, .84f, 1.f);
	auto* Font = GEngine->GetMediumFont();
	const auto& Clock = GetSimulation().GetState().Clock;
	const auto Water = DescribeCityWater(GetSimulation(), City.Id);
	const float Footer = (Water.IsEmpty() ? 74.f : 104.f) * S;
	const auto Label = [&](const FString& Text, float Y, FLinearColor Color)
	{
		HUD->DrawText(Text, Color, 22*S, Y, Font, S);
	};

	// 沿施工顺序计算排队先后。工期按队列剩余时段累加，不受暂停和倍速影响。
	int64 Duration = 0;
	const auto Cursor = GetHoveredCell();
	const int32 Inspected = City.Grid.GetBuildingAtCell(Cursor.X, Cursor.Y);
	// 高密度视图优先显示鼠标指向的建筑和队首，避免为上千栋建筑逐帧投影、排字、提交绘制。
	const bool bCompact = City.Buildings.Num() > 64;
	int32 Pending = 0;
	FString Queue;
	for (const auto& Item : City.Buildings)
	{
		const bool bWorking = Item.Remaining > 0;
		Duration += Item.Remaining;
		if (bWorking && ++Pending == 1)
		{
			Queue = FString::Printf(TEXT("施工中  %s    剩余 %d 段"), *Item.Spec.Type.ToString(), Item.Remaining);
		}
		if (bCompact && Item.Id != Inspected && !(bWorking && Pending == 1)) { continue; }
		const auto* Placement = City.Grid.FindPlacedBuilding(Item.Id);
		if (!Placement) { continue; }
		const FVector World = GetActorTransform().TransformPosition(CityCellCenter(City.Grid, Placement->AnchorCell,
			Placement->GetRotatedSize(), bWorking ? 28.f : 88.f));
		const FVector P = Canvas->Project(World, false);
		if (P.Z <= 0 || P.X < 0 || P.X > W || P.Y < 125*S || P.Y > H - Footer - 11*S) { continue; }
		FString Text = FString::Printf(TEXT("%s %d"), *Item.Spec.Type.ToString(), Item.Id);
		// 狭长占地分两行显示，避免工期盖住邻栋名称。
		const auto Tag = [&](const FString& Line, float Y)
		{
			float Width, Height;
			HUD->GetTextSize(Line, Width, Height, Font, S);
			HUD->DrawRect(Ink, P.X - Width/2 - 4*S, Y - Height/2 - 2*S, Width + 8*S, Height + 4*S);
			HUD->DrawText(Line, bWorking ? Gold : Mint, P.X - Width/2, Y - Height/2, Font, S);
		};
		Tag(Text, bWorking ? P.Y - 11*S : P.Y);
		if (bWorking) { Tag(FString::Printf(TEXT("#%d  %lld段后"), Pending, Duration), P.Y + 11*S); }
	}
	if (Pending == 0) { Queue = TEXT("施工队空闲"); }
	else if (Pending > 1) { Queue += FString::Printf(TEXT("    等待 %d 项    全部完工还需 %lld 段"), Pending - 1, Duration); }

	HUD->DrawRect(Ink, 0, 0, W, 106*S);
	HUD->DrawRect(Ink, 0, H - Footer, W, Footer);
	if (!Water.IsEmpty()) { Label(Water, H - 92*S, Sky); }
	Label(FString::Printf(TEXT("%s    /    %s      已推进 %lld 段    %s      粮食 %d      建材 %d"),
		*Settings.Title, *SettlementName(City.Id), Clock.TotalElapsedPhases, Clock.IsPaused() ? TEXT("暂停") : TEXT("推进中"),
		City.Grain, City.Materials), 12*S, Gold);
	if (const auto* Plan = GetActivePlan())
	{
		const auto Size = FWSFCityGrid2D::GetRotatedFootprintSize(Plan->Size, GetPlanRotation());
		const auto Cell = GetHoveredCell();
		const FString Placement = !City.Grid.IsValidCell(Cell.X, Cell.Y) ? TEXT("移入网格预览") :
			FString::Printf(TEXT("第 %d 列  第 %d 行    %s"), Cell.X + 1, Cell.Y + 1,
				DescribePlacement(GetBuildCheck()));
		Label(FString::Printf(TEXT("%s    %d × %d 格    造价 %d    工期 %d 段      每段  粮 +%d  建材 +%d  每邻接 +%d 粮      %s"),
			*Plan->Type.ToString(), Size.X, Size.Y, Plan->Cost, Plan->Phases, Plan->Grain, Plan->Materials,
			Plan->NeighborBonus, *Placement), 42*S, FLinearColor::White);
	}
	Label(Queue + TEXT("      ") + (!Notice.IsEmpty() && GetWorld()->GetTimeSeconds() < NoticeUntil ? Notice : Settings.OpeningHint), 73*S, Sky);
	// 收支只展示仿真已确认的最近一段。读档后等下一段出账，绝不根据当前建筑倒推。
	const auto& Bill = GetSimulation().GetCityReceipt();
	FString Summary = TEXT("下一段结算后显示收支");
	if (Bill.Phase != INDEX_NONE)
	{
		Summary = FString::Printf(TEXT("第 %lld 段    基础粮 +%d    邻接 +%d    调出粮 %d    建材 +%d"),
			Bill.Phase, Bill.BaseGrain, Bill.BonusGrain, Bill.Supplied, Bill.Materials);
		// 限制单行长度。指向建筑时优先列出涉及该实例的来源。
		int32 Shown = 0;
		for (const auto& Bonus : Bill.Bonuses)
		{
			if (Inspected != INDEX_NONE && Bonus.Source != Inspected && Bonus.Recipient != Inspected) { continue; }
			if (++Shown > 3) { Summary += TEXT("  …"); break; }
			Summary += FString::Printf(TEXT("    %d号 → %d号 +%d粮"), Bonus.Source, Bonus.Recipient, Bonus.Grain);
		}
	}
	Label(Summary, H - 62*S, Gold);
	Label(GetActivePlan() ? TEXT("Tab 换建筑    R 旋转    左键 开工    右键 拆除    空格 暂停 / 继续    Backspace 返回地图")
		: TEXT("Backspace 返回地图    空格 暂停 / 继续"), H - 32*S, Mint);
}
