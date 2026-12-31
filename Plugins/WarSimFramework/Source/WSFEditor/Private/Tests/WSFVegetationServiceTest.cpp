// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationTypeDialog.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFVegetationServiceTest, "WarSim.M2.Editor.TerrainVegetationService",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFVegetationServiceTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	if (!GEditor || GEditor->IsTransactionActive()) { return false; }
	TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
	auto* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> Scope(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
	TStrongObjectPtr<UWSFBattleFieldAsset> Asset(NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transactional));
	if (!TestTrue(TEXT("建立植被场地"), InitializeFlatField(*Asset, {11, 7, 100.f}))) { return false; }
	FString Error;
	FJsonObject Result;
	auto Empty = MakeShared<FJsonObject>();
	auto Run = [&](const TCHAR* Op, const TSharedRef<FJsonObject>& Args)
	{
		return ExecuteTerrainCommand(*Asset, Op, Args, Error, &Result);
	};
	auto Setup = MakeShared<FJsonObject>();
	Setup->SetStringField(TEXT("op"), TEXT("vegetation_setup"));
	Setup->SetBoolField(TEXT("defaults"), true);
	Setup->SetNumberField(TEXT("seed"), -77);
	auto Stamp = MakeShared<FJsonObject>();
	Stamp->SetStringField(TEXT("op"), TEXT("vegetation"));
	Stamp->SetStringField(TEXT("type"), TEXT("UnknownType"));
	Stamp->SetNumberField(TEXT("x"), 0);
	Stamp->SetNumberField(TEXT("y"), 0);
	Stamp->SetNumberField(TEXT("radiusCm"), 305);
	Stamp->SetNumberField(TEXT("strength"), 1);
	Stamp->SetNumberField(TEXT("density"), .5);
	auto Batch = MakeShared<FJsonObject>();
	Batch->SetArrayField(TEXT("steps"), {MakeShared<FJsonValueObject>(Setup), MakeShared<FJsonValueObject>(Stamp)});
	auto& Data = Asset->Vegetation;
	const int32 Before = Buffer->GetQueueLength();
	TestTrue(TEXT("未知类型取消整批且不留下库或撤销记录"), !Run(TEXT("batch"), Batch)
		&& !Data.Library && Data.Seed == 1 && Buffer->GetQueueLength() == Before);
	Stamp->SetStringField(TEXT("type"), TEXT("Grass"));
	if (!TestTrue(TEXT("建库及喷刷可用一笔事务提交"), Run(TEXT("batch"), Batch)
		&& Buffer->GetQueueLength() == Before + 1 && Data.Library && Data.Library->GetOuter() == Asset.Get()
		&& Data.Library->Find(TEXT("Grass")) && Data.Layers.Num() == 1 && Data.Seed == -77))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("首笔密度上限按字节保存"), Run(TEXT("sample"), Stamp)
		&& FMath::IsNearlyEqual(Result.GetObjectField(TEXT("density"))->GetNumberField(TEXT("Grass")), 128.0 / 255.0, .0001));
	auto Version = MakeShared<FJsonObject>();
	Version->SetStringField(TEXT("revision"), Result.GetStringField(TEXT("revision")));
	TestTrue(TEXT("俯视图按相同规则计算可见实例"), Run(TEXT("preview"), Version)
		&& Result.GetObjectField(TEXT("instances"))->GetNumberField(TEXT("Grass")) > 0);
	auto* Grass = Data.Library->Find(TEXT("Grass"));
	const float MaxSlope = Grass->MaxSlopeDegrees;
	Grass->MaxSlopeDegrees = 0;
	TestFalse(TEXT("引用库参数改变时拒绝过期请求"), Run(TEXT("validate"), Version));
	Grass->MaxSlopeDegrees = MaxSlope;
	TestTrue(TEXT("同一版本可再次读取"), Run(TEXT("validate"), Version));
	auto Resize = MakeShared<FJsonObject>();
	Resize->SetNumberField(TEXT("width"), 17);
	Resize->SetNumberField(TEXT("height"), 10);
	TestTrue(TEXT("调大场地保留左下坐标，新增格为空"), Run(TEXT("resize"), Resize)
		&& Data.Layers[0].Density.Num() == 170 && Data.Layers[0].Density[3 * 17 + 5] == 128
		&& !Data.Layers[0].Density.Last());
	TestTrue(TEXT("撤销尺寸同时恢复原密度图"), Run(TEXT("undo"), Empty) && Run(TEXT("validate"), Version));
	Stamp->SetBoolField(TEXT("erase"), true);
	Stamp->SetBoolField(TEXT("smooth"), true);
	TestFalse(TEXT("不能同时平滑和擦除"), Run(TEXT("vegetation"), Stamp));
	Stamp->SetBoolField(TEXT("smooth"), false);
	TestTrue(TEXT("擦除目标格"), Run(TEXT("vegetation"), Stamp) && Run(TEXT("sample"), Stamp)
		&& Result.GetObjectField(TEXT("density"))->GetNumberField(TEXT("Grass")) == 0);
	TestTrue(TEXT("擦除可撤销"), Run(TEXT("undo"), Empty) && Run(TEXT("validate"), Version));
	TestTrue(TEXT("指定类型清层"), Run(TEXT("vegetation_clear"), Stamp) && Data.Layers.IsEmpty() && Data.Library);
	TestTrue(TEXT("清层可撤销"), Run(TEXT("undo"), Empty) && Run(TEXT("validate"), Version));
	TestTrue(TEXT("建库和首次绘制可整体撤销"), Run(TEXT("undo"), Empty) && !Data.Library && Data.Layers.IsEmpty() && Data.Seed == 1);
	TestTrue(TEXT("整批重做仍然指向原包中的默认库"), Buffer->Redo() && Data.Library && Data.Library->GetOuter() == Asset.Get()
		&& Run(TEXT("validate"), Version));
	if (!Data.Library || Data.Library->Find(TEXT("Grass")) != Grass) { return false; }
	auto* Settings = DuplicateObject<UWSFVegetationType>(Grass, GetTransientPackage());
	FString Reason;
	Settings->Id = TEXT("Other");
	TestFalse(TEXT("参数面板保护已绘制类型的标识"), WSFTerrainEditor::Plants::ApplyTypeSettings(*Grass, *Settings, Reason));
	Settings->Id = Grass->Id;
	Settings->MinHeightCm = Settings->MaxHeightCm + 5.f;
	TestFalse(TEXT("未完成的筛选区间不影响原类型"), WSFTerrainEditor::Plants::ApplyTypeSettings(*Grass, *Settings, Reason));
	Settings->MinHeightCm = Grass->MinHeightCm;
	Settings->MaxSlopeDegrees = 23.f;
	Settings->AllowedSurfaces = { 0, 2 };
	TestTrue(TEXT("类型设置写回原对象并通知版本变化"), WSFTerrainEditor::Plants::ApplyTypeSettings(*Grass, *Settings, Reason)
		&& Grass->MaxSlopeDegrees == 23.f && Grass->AllowedSurfaces == Settings->AllowedSurfaces
		&& Data.Library->Find(TEXT("Grass")) == Grass && !Run(TEXT("validate"), Version));
	TestTrue(TEXT("一次撤销恢复整套参数和版本"), Buffer->Undo() && Grass->MaxSlopeDegrees == MaxSlope
		&& Grass->AllowedSurfaces.IsEmpty() && Run(TEXT("validate"), Version));
	return true;
}

#endif
