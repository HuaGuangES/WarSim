// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFWaterBoundaryActor.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/CollisionProfile.h"
#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterBoundaryActor)

AWSFWaterBoundaryActor::AWSFWaterBoundaryActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Section = CreateDefaultSubobject<UBoxComponent>(TEXT("Section"));
	Section->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	Section->SetGenerateOverlapEvents(false);
	Section->SetCanEverAffectNavigation(false);
	Section->SetHiddenInGame(true);
	Section->InitBoxExtent(FVector(30, 100, 50));
	SetRootComponent(Section);
#if WITH_EDITORONLY_DATA
	Direction = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("Direction"));
	if (Direction)
	{
		Direction->SetupAttachment(Section);
		Direction->ArrowSize = 4.f;
	}
#endif
}

void AWSFWaterBoundaryActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	Section->SetBoxExtent(FVector(30, FMath::Max(1.f, WidthCm) * .5, 50), false);
#if WITH_EDITORONLY_DATA
	const FColor Color = !bEnabled ? FColor::Silver : (bOutlet ? FColor::Orange : FColor::Cyan);
	Section->ShapeColor = Color;
	if (Direction) { Direction->SetArrowColor(Color); }
#endif
}

bool AWSFWaterBoundaryActor::Resolve(const FWSFBattleField25D& Field, FWSFWaterBoundary& Out, FString& Error) const
{
	auto Fail = [&]()
	{
		Error = FString::Printf(TEXT("水文边界 %d 的编号、位置、流量或横断面无效，请让断面覆盖场内格心"), BoundaryId);
		return false;
	};
	// 隐式加载的城市关卡在预部署时尚未可见，根组件的世界变换可能仍是单位变换。
	// 与预摆墙段保持一致，先更新变换再投影，否则两个河口会在流送副本中落到地图中心。
	if (!IsValid(Section)) { return Fail(); }
	Section->ConditionalUpdateComponentToWorld();
	const FVector P = GetActorLocation();
	const FVector Axis = GetActorForwardVector();
	const double Width = WidthCm * FMath::Abs(GetActorScale3D().Y);
	if (BoundaryId <= 0 || !Field.IsValidGrid() || !FMath::IsFinite(Field.CellSize) || Field.CellSize < 1
		|| Field.Origin2D.ContainsNaN() || P.ContainsNaN() || Axis.ContainsNaN() || !FMath::IsFinite(Width) || Width <= 0
		|| FlowM3PerSecond < 0 || !FMath::IsFinite(FlowM3PerSecond) || !FMath::IsFinite(WaterLevelCm)) { return Fail(); }
	const bool AlongX = FMath::Abs(Axis.X) >= FMath::Abs(Axis.Y);
	const FVector2D XY = (FVector2D(P) - FVector2D(Field.Origin2D)) / Field.CellSize;
	const double Half = Width * .5 / Field.CellSize;
	const double Center = AlongX ? XY.Y : XY.X;
	const int32 Size = AlongX ? Field.GridHeight : Field.GridWidth;
	// 正边界位于半开网格外，明确投影到最后一个格子。横向采用左闭右开使偶数宽度不多占一格。
	if (XY.X < 0 || XY.Y < 0 || XY.X > Field.GridWidth || XY.Y > Field.GridHeight
		|| Center - Half < -1.e-5 || Center + Half > Size + 1.e-5) { return Fail(); }
	const int32 First = FMath::CeilToInt(Center - Half - .5);
	const int32 Last = FMath::CeilToInt(Center + Half - .5) - 1;
	if (Last < First || First < 0 || Last >= Size) { return Fail(); }
	const int32 X = FMath::Min(FMath::FloorToInt(XY.X), Field.GridWidth - 1);
	const int32 Y = FMath::Min(FMath::FloorToInt(XY.Y), Field.GridHeight - 1);
	Out.First = AlongX ? FIntPoint(X, First) : FIntPoint(First, Y);
	Out.Last = AlongX ? FIntPoint(X, Last) : FIntPoint(Last, Y);
	Out.bOutlet = bOutlet;
	Out.FlowM3PerSecond = FlowM3PerSecond;
	Out.WaterLevelCm = WaterLevelCm;
	Out.bLimitLevel = bLimitLevel;
	return true;
}
