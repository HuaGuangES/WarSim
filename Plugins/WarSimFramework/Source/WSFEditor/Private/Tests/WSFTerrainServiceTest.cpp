// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Base64.h"
#include "Misc/ScopeExit.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainLibrary.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetation.h"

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
	TestTrue(TEXT("新图使用自动 LOD 且不显示旧版参数"), Result.GetBoolField(TEXT("autoLod"))
		&& Result.GetNumberField(TEXT("renderScale")) == 2. && !Result.GetBoolField(TEXT("hasLegacyDetail"))
		&& !Result.HasField(TEXT("detailWidth")) && !Result.HasField(TEXT("lodDistanceCm")));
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
	Paint->SetNumberField(TEXT("strength"), .25);
	TestTrue(TEXT("轻刷自动混合，原底色仍占主导"), ExecuteTerrainCommand(*Asset, TEXT("paint"), Paint, Error)
		&& Asset->Layers.Weights0.Num() == 11 * 7 && Asset->Layers.Weights0[38].B == 64
		&& Asset->Field.Cells[38].TerrainPaletteIndex == 0 && Asset->Field.Cells[38].SurfaceMode == 1
		&& ExecuteTerrainCommand(*Asset, TEXT("sample"), Brush, Error, &Result)
		&& Result.GetArrayField(TEXT("surfaceMix")).Num() == 2 && Result.HasField(TEXT("traversalCosts")));
	const auto FirstMask = Asset->Layers.Weights0;
	TestTrue(TEXT("策划覆盖不改底色和权重"), ExecuteTerrainCommand(*Asset, TEXT("override_surface"), Paint, Error)
		&& Asset->Field.Cells[38].SurfaceMode == 2 && Asset->Field.Cells[38].VisualBase() == 0
		&& Asset->Field.Cells[38].TerrainPaletteIndex == 2 && FirstMask == Asset->Layers.Weights0);
	TestTrue(TEXT("重烘焙保留显式覆盖，解除后立即恢复实际主地表"),
		ExecuteTerrainCommand(*Asset, TEXT("bake_surfaces"), Empty, Error)
		&& Asset->Field.Cells[38].SurfaceMode == 2 && Asset->Field.Cells[38].TerrainPaletteIndex == 2
		&& ExecuteTerrainCommand(*Asset, TEXT("clear_override"), Brush, Error)
		&& Asset->Field.Cells[38].TerrainPaletteIndex == 0 && Asset->Field.Cells[38].SurfaceMode == 1);
	TestTrue(TEXT("分步撤销清除、重烘焙和手动覆盖"),
		ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error) && Asset->Field.Cells[38].SurfaceMode == 2
		&& ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error) && Asset->Field.Cells[0].SurfaceMode == 0
		&& ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error) && Asset->Field.Cells[38].SurfaceMode == 1);
	TestTrue(TEXT("涂绘可单独撤销并恢复原版本"), ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error)
		&& ExecuteTerrainCommand(*Asset, TEXT("validate"), Before, Error) && !Asset->Layers.HasImages());
	TestTrue(TEXT("手工操作随后入栈"), ResizeField(*Asset, {14, 8, 100.f}));
	TestFalse(TEXT("工具不能撤销上一笔手工调整"), ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error));
	TestEqual(TEXT("尺寸保持"), Asset->Field.GridWidth, 14);

	// 旧图的显式高度替换必须连同旧残差一起撤销，打开或保存旧图不触发迁移。
	Asset->Layers.RenderScale = 4;
	Asset->Layers.DetailWidth = Asset->Layers.DetailHeight = 1;
	Asset->Layers.DetailCm = {23.f};
	TestTrue(TEXT("旧倍率仅存档，不改变自动渲染策略"), ExecuteTerrainCommand(*Asset, TEXT("describe"), Empty, Error, &Result)
		&& Result.GetBoolField(TEXT("hasLegacyDetail")) && Result.GetNumberField(TEXT("renderScale")) == 2.
		&& Asset->Layers.RenderScale == 4);
	const FString RawPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (Name + TEXT(".r16")));
	const TArray64<uint8> Raw = {255, 255};
	if (!FFileHelper::SaveArrayToFile(Raw, *RawPath)) { return false; }
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*RawPath); };
	auto Import = MakeShared<FJsonObject>();
	Import->SetStringField(TEXT("height"), RawPath);
	Import->SetNumberField(TEXT("width"), 1);
	Import->SetNumberField(TEXT("heightPixels"), 1);
	Import->SetBoolField(TEXT("replaceLegacyDetail"), true);
	TestTrue(TEXT("确认重导高度后只保留逻辑高程"), ExecuteTerrainCommand(*Asset, TEXT("import"), Import, Error, &Result)
		&& Asset->Layers.DetailCm.IsEmpty() && !Result.HasField(TEXT("detailWidth"))
		&& Asset->Field.Cells[0].BaseHeight == 1000.f);
	TestTrue(TEXT("撤销高度替换恢复旧图原始数据"), ExecuteTerrainCommand(*Asset, TEXT("undo"), Empty, Error)
		&& Asset->Layers.DetailCm.Num() == 1 && Asset->Layers.DetailCm[0] == 23.f
		&& Asset->Layers.RenderScale == 4 && Asset->Field.Cells[0].BaseHeight == 0.f);

	auto UnsafeRequest = MakeShared<FJsonObject>();
	UnsafeRequest->SetStringField(TEXT("op"), TEXT("create"));
	UnsafeRequest->SetStringField(TEXT("asset"), TEXT("Terrain/Trial"));
	UnsafeRequest->SetStringField(TEXT("revision"), TEXT("trial"));
	TestTrue(TEXT("旧版按资产路径创建的请求不会修改当前关卡"), !DispatchTerrainRequest(UnsafeRequest, Result, Error)
		&& Error.Contains(TEXT("asset")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainRecoveryTest, "WarSim.M2.Editor.TerrainService.VegetationRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainRecoveryTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	TStrongObjectPtr<UWSFBattleFieldAsset> Asset(NewObject<UWSFBattleFieldAsset>());
	if (!InitializeFlatField(*Asset.Get(), {3, 2, 100.f})) { return false; }
	auto& Plants = Asset->Vegetation;
	Plants.Library = WSFVegetation::CreateDefaultLibrary(Asset.Get());
	auto& Layer = Plants.Layers.AddDefaulted_GetRef();
	Layer.TypeId = Plants.Library->Types[0]->Id;
	Layer.Density.Init(1, Asset->Field.Cells.Num());
	Asset->Layers.DetailWidth = Asset->Layers.DetailHeight = 1;
	Asset->Layers.DetailCm = {23.f};
	FString Error;
	FJsonObject Result;
	auto Args = MakeShared<FJsonObject>();
	auto Call = [&](const TCHAR* Op) { return ExecuteTerrainCommand(*Asset.Get(), Op, Args, Error, &Result); };
	if (!TestTrue(TEXT("正常查询包含植被元数据"), Call(TEXT("describe")) && Result.HasField(TEXT("vegetation")))) { return false; }
	Plants.Library->Types.Add(nullptr);
	TestTrue(TEXT("空类型不会被解引用，也不会残留旧植被列表"), Call(TEXT("describe")) && Error.IsEmpty()
		&& Result.HasField(TEXT("vegetationWarning")) && !Result.HasField(TEXT("vegetation"))
		&& !Result.HasField(TEXT("vegetationLibrary")) && !Result.HasField(TEXT("vegetationSeed")));
	Plants.Library->Types.Pop();
	Layer.Density.SetNum(1);
	TestTrue(TEXT("密度尺寸错误保留版本与旧高度信息"), Call(TEXT("describe"))
		&& Result.HasField(TEXT("vegetationWarning")) && Result.GetBoolField(TEXT("hasLegacyDetail")));
	Args->SetStringField(TEXT("revision"), Result.GetStringField(TEXT("revision")));
	Args->SetNumberField(TEXT("x"), 100.);
	Args->SetNumberField(TEXT("y"), 50.);
	TestFalse(TEXT("拒绝访问短密度数组末格"), Call(TEXT("sample")));
	Args->RemoveField(TEXT("x"));
	Args->RemoveField(TEXT("y"));
	TestTrue(TEXT("完整校验、预览和写操作保持拒绝"), !Call(TEXT("validate")) && !Call(TEXT("preview"))
		&& !Call(TEXT("resize")) && Error.Contains(TEXT("植被")));

	// 旧残差超过显示上限时，直接导出的 R16 仍须保留其未限幅的数值。
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / FGuid::NewGuid().ToString());
	const FString Raw = Path + TEXT(".r16");
	const FString Indices = Path + TEXT(".png");
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Raw); IFileManager::Get().Delete(*Indices); };
	Args->SetStringField(TEXT("height"), Raw);
	Args->SetNumberField(TEXT("minCm"), 0.);
	Args->SetNumberField(TEXT("maxCm"), 65535.);
	Args->SetStringField(TEXT("indices"), Indices);
	TestTrue(TEXT("拒绝包含其他输出的导出"), !Call(TEXT("export")) && !FPaths::FileExists(Raw) && !FPaths::FileExists(Indices));
	Args->RemoveField(TEXT("indices"));
	TArray<uint8> Bytes;
	TestTrue(TEXT("只导出高度且保留警告"), Call(TEXT("export")) && Result.HasField(TEXT("vegetationWarning"))
		&& FFileHelper::LoadFileToArray(Bytes, *Raw) && Bytes.Num() == 2 && Bytes[0] == 23 && Bytes[1] == 0);
	Args = MakeShared<FJsonObject>();
	Asset->Layers.DetailWidth = 2;
	TestFalse(TEXT("损坏的高度细节不可查询"), Call(TEXT("describe")));
	Asset->Layers.DetailWidth = 1;
	Layer.Density.Init(1, Asset->Field.Cells.Num());
	TestTrue(TEXT("修复后恢复完整描述且不残留警告"), Call(TEXT("describe"))
		&& !Result.HasField(TEXT("vegetationWarning")) && Result.HasField(TEXT("vegetation")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainGroundNormalsTest, "WarSim.M2.Editor.TerrainService.GroundNormals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainGroundNormalsTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	TStrongObjectPtr<UWSFBattleFieldAsset> Asset(NewObject<UWSFBattleFieldAsset>());
	if (!InitializeFlatField(*Asset.Get(), {3, 3, 100.f})) { return false; }
	auto* Library = NewObject<UWSFTerrainPalette>();
	FString Error;
	if (!CopyFieldLibrary(*Asset.Get(), *Library, Error) || !Asset->ApplyPalette(Library, Error)) { return false; }
	auto* Style = NewObject<UWSFTerrainSurfaceStyle>(Library);
	Library->Entries[1].Style = Style;
	Library->Entries.Swap(0, 1);
	Asset->Layers.LayerSlots = {2, 0, 1, 2, 0, 0, 0, 1};
	TestTrue(TEXT("无任何法线时不提供纹理覆盖"), Asset->ResolveGroundNormals().IsEmpty());
	FJsonObject Result;
	if (!ExecuteTerrainCommand(*Asset.Get(), TEXT("describe"), MakeShared<FJsonObject>(), Error, &Result)) { return false; }
	auto Prior = MakeShared<FJsonObject>();
	Prior->SetStringField(TEXT("revision"), Result.GetStringField(TEXT("revision")));
	auto Matches = [&]() { return ExecuteTerrainCommand(*Asset.Get(), TEXT("validate"), Prior, Error); };
	// 只验证引用和槽位，不要求测试环境提供宿主材质或纹理资源。
	Style->NormalMap = NewObject<UTexture2D>();
	const auto Normals = Asset->ResolveGroundNormals();
	TestTrue(TEXT("库重排后仍按本地标识和槽位解析两组通道"), Normals.Num() == 8
		&& Normals[2] == Style->NormalMap && Normals[7] == Style->NormalMap && !Normals[0] && !Normals[1]);
	TestFalse(TEXT("改法线引用使旧 MCP 版本失效"), Matches());
	auto* Copy = NewObject<UWSFTerrainPalette>();
	TestTrue(TEXT("从地形另建库保留原外观和法线"), CopyFieldLibrary(*Asset.Get(), *Copy, Error)
		&& Copy->Entries[1].Style && Copy->Entries[1].Style->NormalMap == Style->NormalMap);
	Style->NormalMap = nullptr;
	TestTrue(TEXT("移除法线恢复原版本"), Asset->ResolveGroundNormals().IsEmpty() && Matches());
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
	FJsonObject Removed;
	Removed.SetStringField(TEXT("op"), TEXT("render"));
	Removed.SetStringField(TEXT("revision"), TEXT("trial"));
	TestFalse(TEXT("移除旧版手动细分命令"), ValidateTerrainRequest(Removed, Error));
	auto Paint = MakeShared<FJsonObject>();
	Paint->SetStringField(TEXT("op"), TEXT("paint"));
	Paint->SetStringField(TEXT("revision"), TEXT("trial"));
	Paint->SetNumberField(TEXT("x"), 0);
	Paint->SetNumberField(TEXT("y"), 0);
	Paint->SetNumberField(TEXT("radiusCm"), 100);
	Paint->SetNumberField(TEXT("slot"), 1);
	Paint->SetBoolField(TEXT("weight"), true);
	TestFalse(TEXT("单笔命令拒绝拼错的权重参数"), ValidateTerrainRequest(*Paint, Error));
	Paint->RemoveField(TEXT("weight"));
	Paint->SetBoolField(TEXT("weights"), true);
	TestFalse(TEXT("已移除旧版绘制开关"), ValidateTerrainRequest(*Paint, Error));
	Paint->RemoveField(TEXT("weights"));
	TestTrue(TEXT("一笔涂绘自动推导地表"), ValidateTerrainRequest(*Paint, Error));
	FJsonObject Batch;
	Batch.SetStringField(TEXT("op"), TEXT("batch"));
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
	Paint->SetStringField(TEXT("asset"), TEXT("Terrain/Trial"));
	TestFalse(TEXT("拒绝旧客户端按资产路径跨关卡写入"), ValidateTerrainRequest(*Paint, Error));
	Paint->RemoveField(TEXT("asset"));
	Paint->RemoveField(TEXT("revision"));
	TestTrue(TEXT("批量导入拒绝拼错的选择字段并定位步骤"), !ValidateTerrainRequest(Batch, Error)
		&& Error.Contains(TEXT("第 2 步")) && Error.Contains(TEXT("onyl")));
	Import->RemoveField(TEXT("onyl"));
	Import->SetStringField(TEXT("only"), TEXT("weights"));
	TestTrue(TEXT("批量内的合法步骤可通过"), ValidateTerrainRequest(Batch, Error));
	Import->SetStringField(TEXT("only"), TEXT("height"));
	Import->SetBoolField(TEXT("replaceLegacyDetail"), true);
	TestTrue(TEXT("重导高度可显式替换旧图细节"), ValidateTerrainRequest(Batch, Error));
	Paint->RemoveField(TEXT("slot"));
	TestTrue(TEXT("批量缺必填参数时指出字段"), !ValidateTerrainRequest(Batch, Error) && Error.Contains(TEXT("slot")));
	return true;
}

#endif
