// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainServiceTest, "WarSim.M2.Editor.TerrainService.Commands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainServiceTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	if (!GEditor || GEditor->IsTransactionActive()) { return false; }
	// 这一组验证实际的编辑器撤销栈及面板共享的命令入口，不向用户的历史记录写入测试操作。
	TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
	auto* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> Scope(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
	const FString Name = TEXT("WSFTerrainCommands_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	auto* Package = CreatePackage(*(TEXT("/Temp/") + Name));
	ON_SCOPE_EXIT { Package->SetDirtyFlag(false); };
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Package, FName(*Name), RF_Transactional);
	if (!TestTrue(TEXT("创建非方形内存场地"), InitializeFlatField(*Asset, {11, 7, 100.f}))) { return false; }

	FString Error;
	FJsonObject Result;
	auto Empty = MakeShared<FJsonObject>();
	if (!TestTrue(TEXT("查询版本"), ExecuteTerrainCommand(*Asset, TEXT("describe"), Empty, Error, &Result))) { return false; }
	auto Before = MakeShared<FJsonObject>();
	Before->SetStringField(TEXT("revision"), Result.GetStringField(TEXT("revision")));
	auto Brush = MakeShared<FJsonObject>();
	Brush->SetStringField(TEXT("op"), TEXT("sculpt"));
	Brush->SetNumberField(TEXT("x"), 0.);
	Brush->SetNumberField(TEXT("y"), 0.);
	Brush->SetNumberField(TEXT("radiusCm"), 100.);
	Brush->SetNumberField(TEXT("strength"), 1.);
	auto Paint = MakeShared<FJsonObject>();
	Paint->Values = Brush->Values;
	Paint->SetStringField(TEXT("op"), TEXT("paint"));
	Paint->SetNumberField(TEXT("slot"), 256.);
	TArray<TSharedPtr<FJsonValue>> Steps;
	Steps.Add(MakeShared<FJsonValueObject>(Brush));
	Steps.Add(MakeShared<FJsonValueObject>(Paint));
	auto Batch = MakeShared<FJsonObject>();
	Batch->SetArrayField(TEXT("steps"), Steps);
	const int32 Initial = Buffer->GetQueueLength();
	TestFalse(TEXT("末步越界整批放弃"), ExecuteTerrainCommand(*Asset, TEXT("batch"), Batch, Error));
	TestTrue(TEXT("草稿未污染高度与事务"), Asset->Field.GetCell(5, 3).BaseHeight == 0 && Buffer->GetQueueLength() == Initial);
	Paint->SetNumberField(TEXT("slot"), 2.);
	if (!TestTrue(TEXT("一次性提交"), ExecuteTerrainCommand(*Asset, TEXT("batch"), Batch, Error))) { AddError(Error); return false; }
	TestTrue(TEXT("作用于原始资产，地表子对象不迁移"), Buffer->GetQueueLength() == Initial + 1
		&& Asset->Palette[2]->GetOuter() == Asset);
	TestTrue(TEXT("按厘米采样"), ExecuteTerrainCommand(*Asset, TEXT("sample"), Brush, Error, &Result)
		&& Result.GetNumberField(TEXT("heightCm")) == 50. && Result.GetNumberField(TEXT("slot")) == 2.);
	TestFalse(TEXT("旧版本不能再修改"), ExecuteTerrainCommand(*Asset, TEXT("undo"), Before, Error));
	TArray<uint8> PNG;
	TestTrue(TEXT("外部预览提供 PNG"), ExecuteTerrainCommand(*Asset, TEXT("preview"), Empty, Error, &Result)
		&& FBase64::Decode(Result.GetStringField(TEXT("png")), PNG) && PNG.Num() > 8 && PNG[0] == 137 && PNG[1] == 'P');
	TestTrue(TEXT("整批撤销"), ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error)
		&& ExecuteTerrainCommand(*Asset, TEXT("validate"), Before, Error));
	Paint->SetBoolField(TEXT("weights"), true);
	Paint->SetNumberField(TEXT("strength"), .25);
	TestTrue(TEXT("显式视觉涂绘保留逻辑编号"), ExecuteTerrainCommand(*Asset, TEXT("paint"), Paint, Error)
		&& Asset->Layers.Weights0.Num() == 11 * 7 && Asset->Layers.Weights0[38].B == 64
		&& Asset->Field.Cells[38].TerrainPaletteIndex == 0);
	TestTrue(TEXT("涂绘可单独撤销并恢复原版本"), ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error)
		&& ExecuteTerrainCommand(*Asset, TEXT("validate"), Before, Error) && !Asset->Layers.HasImages());
	TestTrue(TEXT("手工操作随后入栈"), ResizeField(*Asset, {14, 8, 100.f}));
	TestFalse(TEXT("工具不能撤销上一笔手工调整"), ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error));
	TestEqual(TEXT("尺寸保持"), Asset->Field.GridWidth, 14);

	auto UnsafeRequest = MakeShared<FJsonObject>();
	UnsafeRequest->SetStringField(TEXT("op"), TEXT("create"));
	UnsafeRequest->SetStringField(TEXT("asset"), TEXT("../Traversal"));
	TestFalse(TEXT("拒绝在内容目录之外建图"), DispatchTerrainRequest(UnsafeRequest, Result, Error));
	return true;
}

#endif
