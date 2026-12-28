// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/WSFSkillViewportClient.h"

#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "SceneManagement.h"
#include "Simulation/WSFBattleSimulation.h"
#include "SEditorViewport.h"

/**
 * @file WSFSkillViewportClient.cpp
 * @brief 使用编辑器预览场景显示骨骼姿态、施法方向和局部判定。采样不派发动画通知。
 */

FWSFSkillViewportClient::FWSFSkillViewportClient(const TSharedRef<SEditorViewport>& Widget)
	: FEditorViewportClient(nullptr, &Scene, Widget)
{
	SetRealtime(false);
	SetViewMode(VMI_Lit);
	EngineShowFlags.SetGrid(false);
	ResetCamera();
}

void FWSFSkillViewportClient::ResetCamera()
{
	const FVector Focus(300, 0, 0);
	const FVector Eye(300, 1350, 1250);
	SetViewLocation(Eye);
	SetViewRotation((Focus - Eye).Rotation());
	SetLookAtLocation(Focus);
	Invalidate();
}

void FWSFSkillViewportClient::SetMontage(UAnimMontage* Asset)
{
	if (Model.IsValid())
	{
		Scene.RemoveComponent(Model.Get());
		Model.Reset();
	}
	Montage.Reset(Asset);
	USkeletalMesh* Mesh = Asset ? Asset->GetPreviewMesh() : nullptr;
	if (Mesh)
	{
		Model.Reset(NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient));
		Model->SetSkeletalMesh(Mesh);
		Model->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		Model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Scene.AddComponent(Model.Get(), FTransform::Identity);
		Model->SetAnimation(Asset);
		Model->Stop();
	}
	Invalidate();
}

FString FWSFSkillViewportClient::GetMontagePath() const
{
	return Montage.IsValid() ? Montage->GetPathName() : FString();
}

FString FWSFSkillViewportClient::Update(UWSFSkillDataAsset& Skill, float Time, float Distance, bool bSimulate)
{
	Sample.Sample(Skill, Time, Distance);
	FString Message = FString::Printf(TEXT("%.3f 秒    目标 %.0f cm    范围 %d"), Time, Sample.TargetX, Sample.Areas.Num());
	if (bSimulate)
	{
		RequestedFrame = FWSFSkillRehearsal::FrameAt(Time, Time >= Skill.TotalDuration);
		if (!Rehearsal || RequestedFrame < Rehearsal->GetFrame())
		{
			Rehearsal = MakeUnique<FWSFSkillRehearsal>();
			Rehearsal->Start(Skill, Distance);
		}
		Rehearsal->AdvanceTo(RequestedFrame, 12);
		Message += TEXT("    ") + Rehearsal->GetMessage();
		if (const auto* Battle = Rehearsal->GetBattle())
		{
			const auto& Units = Battle->GetUnits();
			int32 Alive = 0;
			float Health = 0;
			for (int32 Index = 0; Index < Units.NumUnits; ++Index)
			{
				if (Units.bAlive[Index] && Units.FactionId[Index] == FWSFFactionId(2))
				{
					++Alive;
					Health += Units.Health[Index];
				}
			}
			Message += FString::Printf(TEXT("    帧 %d/%d    对方存活 %d    生命合计 %.1f    风速 %.2f"),
				Rehearsal->GetFrame(), RequestedFrame, Alive, Health, Battle->GetEnvironment().GetWindVector().Size());
			if (Battle->GetPhase() == EWSFBattlePhase::Settlement)
			{
				Message += TEXT("    已结算");
			}
		}
	}
	else
	{
		ResetBattle();
	}
	if (Sample.Feel != INDEX_NONE)
	{
		const auto& Key = Skill.FeelTrack[Sample.Feel];
		Message += FString::Printf(TEXT("    顿帧 %.2f 秒    压暗 %.0f%%    震动 %.2f    推镜 %.0f"),
			Key.HitStopDuration, Key.EnvironmentDimmingWeight * 100.0f, Key.ShakeIntensity, Key.CameraZoomDelta);
	}
	if (Montage.IsValid() && !Model.IsValid())
	{
		Message += TEXT("    蒙太奇没有预览网格");
	}
	if (Model.IsValid())
	{
		Model->SetVisibility(Sample.Animation != INDEX_NONE);
	}
	if (Sample.Animation != INDEX_NONE)
	{
		const auto& Key = Skill.AnimTrack[Sample.Animation];
		Message += FString::Printf(TEXT("    动画 %s ×%.2f"), *Key.SectionOrSlotName.ToString(), Key.PlayRate);
		if (Model.IsValid())
		{
			float Start = 0.0f;
			float End = Montage->GetPlayLength();
			const int32 Section = Montage->GetSectionIndex(Key.SectionOrSlotName);
			if (Section != INDEX_NONE)
			{
				Montage->GetSectionStartAndEndTime(Section, Start, End);
			}
			else if (!Key.SectionOrSlotName.IsNone() && !Montage->IsValidSlot(Key.SectionOrSlotName))
			{
				Message += TEXT("    未找到对应段落或插槽");
				Model->SetVisibility(false);
			}
			if (FMath::IsFinite(Key.PlayRate) && Key.PlayRate > 0.0f)
			{
				const float Position = FMath::Clamp(Start + (Time - Key.TimeSeconds) * Key.PlayRate, Start, End);
				Model->SetPosition(Position, false);
				Model->RefreshBoneTransforms();
			}
			else
			{
				Model->SetVisibility(false);
			}
		}
	}
	Invalidate();
	return Message;
}

bool FWSFSkillViewportClient::IsCatchingUp() const
{
	return Rehearsal && Rehearsal->GetBattle() && Rehearsal->GetFrame() < RequestedFrame
		&& Rehearsal->GetBattle()->GetPhase() != EWSFBattlePhase::Settlement;
}

void FWSFSkillViewportClient::Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	FEditorViewportClient::Draw(View, PDI);
	const FLinearColor Grid(0.12f, 0.15f, 0.18f);
	const FLinearColor Origin(0.25f, 0.7f, 1.0f);
	const FLinearColor Target(1.0f, 0.8f, 0.15f);
	auto Line = [PDI](FVector A, FVector B, FLinearColor Color, float Thickness = 2.0f)
	{
		PDI->DrawLine(A, B, Color, SDPG_World, Thickness, 0.0f, true);
	};
	for (int32 Index = -12; Index <= 12; ++Index)
	{
		const float Axis = 100.0f * Index;
		Line(FVector(-900, Axis, 0), FVector(1500, Axis, 0), Grid, 0.5f);
		Line(FVector(300 + Axis, -1200, 0), FVector(300 + Axis, 1200, 0), Grid, 0.5f);
	}
	Line(FVector(0, 0, 2), FVector(0, 0, 180), Origin, 4);
	Line(FVector(0, 0, 3), FVector(Sample.TargetX, 0, 3), Target);
	Line(FVector(Sample.TargetX, -30, 4), FVector(Sample.TargetX, 30, 4), Target);
	Line(FVector(Sample.TargetX - 30, 0, 4), FVector(Sample.TargetX + 30, 0, 4), Target);

	// 真实仿真坐标减去施法瞬间的位置，与时间轴的局部坐标对齐。仅绘制有变化的地格。
	if (Rehearsal && Rehearsal->GetBattle())
	{
		const FWSFBattleSimulation& Battle = *Rehearsal->GetBattle();
		const auto& Field = Battle.GetBattleField();
		const auto& Units = Battle.GetUnits();
		const FVector2f Anchor = Rehearsal->GetOrigin();
		for (int32 Index = 0; Index < Units.NumUnits; ++Index)
		{
			if (!Units.bAlive[Index] || Units.bWithdrawn[Index])
			{
				continue;
			}
			const FVector2f Point = Units.Pos2D[Index] - Anchor;
			const FVector Base(Point.X, Point.Y, Field.SampleGroundHeight(Units.Pos2D[Index]));
			const FLinearColor Team = Units.FactionId[Index] == FWSFFactionId(1) ? Origin : FLinearColor(1, 0.25f, 0.16f);
			const FVector Top = Base + FVector(0, 0, Units.bIsHero[Index] ? 180 : 130);
			Line(Base, Top, Team, 5);
			const float Ratio = Units.Health[Index] / FMath::Max(1.0f, Units.MaxHealth[Index]);
			Line(Top - FVector(30, 0, 0), Top + FVector(60 * Ratio - 30, 0, 0), FLinearColor::Green);
		}
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				const float Height = Field.GetCell(X, Y).BaseHeight;
				const bool bElement = Battle.GetCellElement(X, Y).HasActiveElement();
				if (Height != 0.0f || bElement)
				{
					const FVector2f XY = Field.CellToWorldCenter(X, Y) - Anchor;
					const FVector Point(XY.X, XY.Y, Height);
					Line(Point - FVector(48, 0, 0), Point + FVector(48, 0, 0), bElement ? Target : Origin, 3);
					Line(FVector(XY.X, XY.Y, 0), Point, Origin, 1);
				}
			}
		}
	}

	for (const FWSFPreviewArea& Area : Sample.Areas)
	{
		const FLinearColor Color = Area.bEnvironment ? FLinearColor(0.12f, 0.9f, 0.65f) : FLinearColor(1, 0.27f, 0.1f);
		const bool bGlobal = Area.Shape == EWSFSkillShape25D::GlobalField;
		const FVector Center = bGlobal ? FVector(300, 0, 6) : FVector(Area.Center.X, Area.Center.Y, 6);
		if (bGlobal || Area.Shape == EWSFSkillShape25D::OrientedBox)
		{
			const FVector X(bGlobal ? 1200 : Area.Extents.X, 0, 0);
			const FVector Y(0, bGlobal ? 1200 : Area.Extents.Y, 0);
			for (int32 Side : { -1, 1 })
			{
				Line(Center + Side * X - Y, Center + Side * X + Y, Color);
				Line(Center + Side * Y - X, Center + Side * Y + X, Color);
			}
			continue;
		}

		const float HalfAngle = Area.Shape == EWSFSkillShape25D::SectorCone
			? FMath::DegreesToRadians(FMath::Clamp(Area.Extents.Y, 0.0f, 180.0f)) : PI;
		const float Radius = FMath::Max(0.0f, Area.Extents.X);
		FVector Previous = Center;
		for (int32 Step = 0; Step <= 64; ++Step)
		{
			const float Angle = HalfAngle * (Step / 32.0f - 1.0f);
			const FVector Point = Center + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0) * Radius;
			if (Step > 0 || HalfAngle < PI)
			{
				Line(Previous, Point, Color);
			}
			Previous = Point;
		}
		if (HalfAngle < PI)
		{
			Line(Previous, Center, Color);
		}
	}
}
