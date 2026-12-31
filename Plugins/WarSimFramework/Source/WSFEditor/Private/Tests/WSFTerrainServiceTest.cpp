// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/ScopeExit.h"
#include "Tags/WSFEnvironmentTags.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainProfileRevisionTest, "WarSim.M2.Editor.TerrainService.ProfileRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainProfileRevisionTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	TStrongObjectPtr<UWSFBattleFieldAsset> Asset(NewObject<UWSFBattleFieldAsset>());
	if (!InitializeFlatField(*Asset.Get(), {3, 3, 100.f})) { return false; }
	// 保持对象路径和格子不变，只修改同一份配置，确认外部写请求仍会失效。
	auto& Profile = *Asset->Palette[0];
	auto& Costs = Profile.TraversalCostByMoveType;
	const FGameplayTag First = WSFTags::Terrain::Plain;
	const FGameplayTag Second = WSFTags::Terrain::Forest;
	Costs.Add(First, 1.f);
	Costs.Add(Second, 2.f);
	FString Error;
	FJsonObject Result;
	if (!ExecuteTerrainCommand(*Asset.Get(), TEXT("describe"), MakeShared<FJsonObject>(), Error, &Result)) { return false; }
	auto Prior = MakeShared<FJsonObject>();
	Prior->SetStringField(TEXT("revision"), Result.GetStringField(TEXT("revision")));
	auto Matches = [&]() { return ExecuteTerrainCommand(*Asset.Get(), TEXT("validate"), Prior, Error); };
	Costs.Empty();
	Costs.Add(Second, 2.f);
	Costs.Add(First, 1.f);
	TestTrue(TEXT("通行代价插入顺序不改变版本"), Matches());
	Costs[First] = 0.f;
	TestFalse(TEXT("同一配置改禁行后拒绝旧版本"), Matches());
	Costs[First] = 1.f;
	Profile.MaxClimbScale = .2f;
	TestFalse(TEXT("地表抓地力变化使旧版本失效"), Matches());
	Profile.MaxClimbScale = 1.f;
	Profile.bFlammable = true;
	TestFalse(TEXT("燃烧属性变化使旧版本失效"), Matches());
	Profile.bFlammable = false;
	TestTrue(TEXT("玩法恢复后再次匹配原版本"), Matches());
	Profile.DisplayName = FText::FromString(TEXT("调整后的地表"));
	TestFalse(TEXT("同一路径修改地表名称后需要重新读取"), Matches());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainRequestFieldsTest, "WarSim.M2.Editor.TerrainService.RequestFields",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainRequestFieldsTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	FString Error;
	auto Paint = MakeShared<FJsonObject>();
	Paint->SetStringField(TEXT("op"), TEXT("paint"));
	Paint->SetStringField(TEXT("asset"), TEXT("Terrain/Trial"));
	Paint->SetStringField(TEXT("revision"), TEXT("trial"));
	Paint->SetNumberField(TEXT("x"), 0);
	Paint->SetNumberField(TEXT("y"), 0);
	Paint->SetNumberField(TEXT("radiusCm"), 100);
	Paint->SetNumberField(TEXT("slot"), 1);
	Paint->SetBoolField(TEXT("weight"), true);
	TestFalse(TEXT("单笔命令拒绝拼错的权重参数"), ValidateTerrainRequest(*Paint, Error));
	Paint->RemoveField(TEXT("weight"));
	Paint->SetBoolField(TEXT("weights"), true);
	TestTrue(TEXT("单笔允许显式修改权重"), ValidateTerrainRequest(*Paint, Error));
	FJsonObject Batch;
	Batch.SetStringField(TEXT("op"), TEXT("batch"));
	Batch.SetStringField(TEXT("asset"), TEXT("Terrain/Trial"));
	Batch.SetStringField(TEXT("revision"), TEXT("trial"));
	auto Import = MakeShared<FJsonObject>();
	Import->SetStringField(TEXT("op"), TEXT("import"));
	Import->SetStringField(TEXT("manifest"), TEXT("trial.json"));
	Import->SetStringField(TEXT("onyl"), TEXT("weights"));
	TArray<TSharedPtr<FJsonValue>> Steps;
	Steps.Add(MakeShared<FJsonValueObject>(Paint));
	Steps.Add(MakeShared<FJsonValueObject>(Import));
	Batch.SetArrayField(TEXT("steps"), Steps);
	TestFalse(TEXT("批量步骤不能覆盖所属场地或版本"), ValidateTerrainRequest(Batch, Error));
	Paint->RemoveField(TEXT("asset"));
	Paint->RemoveField(TEXT("revision"));
	TestTrue(TEXT("批量导入拒绝拼错的选择字段并定位步骤"), !ValidateTerrainRequest(Batch, Error)
		&& Error.Contains(TEXT("第 2 步")) && Error.Contains(TEXT("onyl")));
	Import->RemoveField(TEXT("onyl"));
	Import->SetStringField(TEXT("only"), TEXT("weights"));
	TestTrue(TEXT("批量内的合法步骤可通过"), ValidateTerrainRequest(Batch, Error));
	Paint->RemoveField(TEXT("slot"));
	TestTrue(TEXT("批量缺必填参数时指出字段"), !ValidateTerrainRequest(Batch, Error) && Error.Contains(TEXT("slot")));
	return true;
}

#endif
