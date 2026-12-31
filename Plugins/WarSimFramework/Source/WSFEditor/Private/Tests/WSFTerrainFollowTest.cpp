// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EditorModeManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainActorFactory.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainService.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainFollowTest, "WarSim.M2.Editor.TerrainFollowMCP",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainFollowTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("切换模式与视口仅在无人值守关卡编辑器运行"));
		return true;
	}
	auto& Manager = GLevelEditorModeTools();
	auto* Client = GCurrentLevelEditingViewportClient;
	const FEditorModeID Id = UWSFTerrainEdMode::ModeId;
	if (!TestTrue(TEXT("关卡视口可用且没有正在编辑的场地"), GEditor && Client && Manager.GetToolkitHost().IsValid()
		&& !GEditor->IsTransactionActive() && !Manager.IsModeActive(Id))) { return false; }

	// 直接从桥接层派发，覆盖外部请求的完整执行路径，不启用磁盘队列，不接触当前工程的真实场地。
	TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
	auto* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> Scope(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
	const FVector Eye = Client->GetViewLocation();
	const FRotator Rotation = Client->GetViewRotation();
	const FString Name = TEXT("WSFFollow_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UWSFBattleFieldAsset* Remote = nullptr;
	AWSFTerrainActor* Placed = nullptr;
	auto* World = Manager.GetWorld();
	const bool bDirty = World->GetPackage()->IsDirty();
	ON_SCOPE_EXIT
	{
		if (Manager.IsModeActive(Id)) { Manager.DeactivateMode(Id); }
		Manager.Tick(Client, 0.f);
		if (IsValid(Placed))
		{
			GEditor->SelectNone(false, true, false);
			World->EditorDestroyActor(Placed, false);
			World->GetPackage()->SetDirtyFlag(bDirty);
		}
		Client->SetViewLocation(Eye);
		Client->SetViewRotation(Rotation);
		if (IsValid(Remote))
		{
			FAssetRegistryModule::AssetDeleted(Remote);
			Remote->ClearFlags(RF_Public | RF_Standalone);
			Remote->GetPackage()->SetDirtyFlag(false);
		}
	};

	auto Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("asset"), Name);
	FString Revision;
	auto Send = [&](const TCHAR* Op, bool bExpected = true)
	{
		Request->SetStringField(TEXT("op"), Op);
		FJsonObject Result;
		FString Error;
		const bool bSuccess = DispatchTerrainRequest(Request, Result, Error);
		if (bSuccess != bExpected)
		{
			AddError(FString::Printf(TEXT("MCP 命令 %s 结果不符。%s"), Op, *Error));
			return false;
		}
		if (bSuccess)
		{
			Revision = Result.GetStringField(TEXT("revision"));
			if (!Remote)
			{
				Remote = FindObject<UWSFBattleFieldAsset>(nullptr, *Result.GetStringField(TEXT("objectPath")));
			}
		}
		return true;
	};

	Manager.ActivateMode(Id);
	auto* Mode = Cast<UWSFTerrainEdMode>(Manager.GetActiveScriptableMode(Id));
	if (!TestNotNull(TEXT("激活地形编辑模式"), Mode)) { return false; }
	Request->SetNumberField(TEXT("width"), 11);
	Request->SetNumberField(TEXT("height"), 7);
	if (!Send(TEXT("create")) || !TestNotNull(TEXT("真实创建的未保存场地"), Remote)) { return false; }
	Request->RemoveField(TEXT("width"));
	Request->RemoveField(TEXT("height"));
	Mode->ModeTick(0.f);
	TestTrue(TEXT("配置页也能跟随新场地"), Mode->IsReady() && Mode->GetField() == Remote
		&& Mode->GetPanelTab() == EPanelTab::Config);

	auto* Local = NewObject<UWSFBattleFieldAsset>();
	if (!InitializeFlatField(*Local)) { return false; }
	Mode->SetField(Local);
	Mode->SetPanelTab(EPanelTab::Paint);
	const FVector DetailEye(177., 233., 1357.);
	Client->SetViewLocation(DetailEye);
	if (!Send(TEXT("describe"))) { return false; }
	Request->SetNumberField(TEXT("x"), 0.);
	Request->SetNumberField(TEXT("y"), 0.);
	Request->SetNumberField(TEXT("radiusCm"), 100.);
	Request->SetNumberField(TEXT("strength"), 1.);
	Request->SetStringField(TEXT("revision"), TEXT("stale"));
	if (!Send(TEXT("sculpt"), false)) { return false; }
	Mode->ModeTick(0.f);
	TestTrue(TEXT("只读与过期写入均不切图或移动镜头"), Mode->IsReady() && Mode->GetField() == Local
		&& Client->GetViewLocation().Equals(DetailEye));

	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("sculpt"))) { return false; }
	Mode->ModeTick(0.f);
	TestTrue(TEXT("异图雕刻刷新预览，保留用户当前绘制页"), Mode->IsReady() && Mode->GetField() == Remote
		&& Remote->Field.GetCell(5, 3).BaseHeight == 50.f && Mode->GetPanelTab() == EPanelTab::Paint
		&& Mode->Brush.Tool == WSFTerrainBrush::ETool::Paint);
	Mode->Brush.PaletteIndex = 1;
	Client->SetViewLocation(DetailEye);
	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("sculpt"))) { return false; }
	Mode->ModeTick(0.f);
	TestTrue(TEXT("同图第二笔可见且保留镜头和笔刷选择"), Mode->IsReady() && Mode->GetField() == Remote
		&& Remote->Field.GetCell(5, 3).BaseHeight == 100.f && Mode->Brush.PaletteIndex == 1
		&& Client->GetViewLocation().Equals(DetailEye));

	TestTrue(TEXT("自动切图后能看到来源并返回"), Mode->CanReturnFromMCP() && !Mode->GetMCPNotice().IsEmpty());
	Mode->ReturnFromMCP();
	TestTrue(TEXT("返回并锁定先前的场地"), Mode->GetField() == Local && Mode->bLockMCPField);
	WSFTerrainEditor::OnMCPFieldEdited().Broadcast(Remote);
	TestTrue(TEXT("锁定后外部更新不抢占笔刷目标"), Mode->GetField() == Local && !Mode->GetMCPNotice().IsEmpty());
	Mode->bLockMCPField = false;
	const auto Sculpt = Request;
	Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("asset"), Name);
	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("undo"))) { return false; }
	Request = Sculpt;
	Mode->ModeTick(0.f);
	TestTrue(TEXT("撤销重新显示被修改的场地"), Mode->IsReady() && Mode->GetField() == Remote
		&& Remote->Field.GetCell(5, 3).BaseHeight == 50.f);

	// 关闭后直到模式管理器下一帧 Tick 才会执行 Exit，期间到达的请求也不能抢镜头。
	Mode->SetField(Local);
	Client->SetViewLocation(DetailEye);
	Manager.DeactivateMode(Id);
	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("sculpt"))) { return false; }
	TestFalse(TEXT("关闭模式后外部编辑不会抢占视口"), Manager.IsModeActive(Id));
	TestTrue(TEXT("退出尚未完成时仍保持镜头"), Client->GetViewLocation().Equals(DetailEye));
	Manager.Tick(Client, 0.f);
	Manager.ActivateMode(Id);
	Mode = Cast<UWSFTerrainEdMode>(Manager.GetActiveScriptableMode(Id));
	if (!TestNotNull(TEXT("重新激活模式"), Mode)) { return false; }
	Mode->ModeTick(0.f);
	TestTrue(TEXT("重新进入时不追溯旧请求"), Mode->GetField() != Remote);

	// 由面板放置函数触发真实的大纲选择通知。切换、编辑和退出均不可产生第二份地面。
	Mode->SetField(Local);
	auto CountGrounds = [World]()
	{
		int32 Count = 0;
		for (TActorIterator<AWSFDynamicBattleTerrainActor> It(World); It; ++It) { ++Count; }
		return Count;
	};
	const int32 OriginalCount = CountGrounds();
	Placed = PlaceTerrainActor(*World, *Remote);
	if (!TestNotNull(TEXT("关卡放置成功"), Placed)) { return false; }
	Mode->ModeTick(0.f);
	auto* Ground = Placed->GetTerrainRenderer();
	if (!TestTrue(TEXT("选中实例后面板关联并复用网格"), IsValid(Ground) && Mode->IsReady()
		&& Mode->GetField() == Remote && CountGrounds() == OriginalCount)) { return false; }
	const double OldZ = Ground->GetComponentsBoundingBox(true).Max.Z;
	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("sculpt"))) { return false; }
	Mode->ModeTick(0.f);
	TestTrue(TEXT("MCP 雕刻同步至原有关卡网格"), Placed->GetTerrainRenderer() == Ground
		&& Ground->GetComponentsBoundingBox(true).Max.Z > OldZ && CountGrounds() == OriginalCount);
	Manager.DeactivateMode(Id);
	Manager.Tick(Client, 0.f);
	TestTrue(TEXT("退出地形编辑保留关卡实例和网格"), IsValid(Placed) && IsValid(Ground)
		&& Placed->GetTerrainRenderer() == Ground && CountGrounds() == OriginalCount);
	return true;
}

#endif
