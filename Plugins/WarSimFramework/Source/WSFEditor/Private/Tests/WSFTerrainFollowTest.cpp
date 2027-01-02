// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EditorModeManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainLevel.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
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

	// 验证磁盘会话与实际模式同步。测试请求直接派发，便于检查模式切换与下一帧之间的窗口。
	const FString Active = FPaths::ProjectSavedDir() / TEXT("WSFTerrainMCP/active");
	auto ReadSession = [&Active]()
	{
		FString Session;
		if (FPaths::FileExists(Active)) { FFileHelper::LoadFileToString(Session, *Active); }
		return Session;
	};
	TestFalse(TEXT("未进入模式时不接收 MCP 请求"), IsTerrainMCPEnabled());
	TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
	auto* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> Scope(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
	const FVector Eye = Client->GetViewLocation();
	const FRotator Rotation = Client->GetViewRotation();
	AWSFTerrainActor* Placed = nullptr;
	auto* World = Manager.GetWorld();
	FString LookupError;
	if (!TestTrue(TEXT("测试只在空关卡中创建地形"), !FindLevelTerrain(CurrentTerrainLevel(), LookupError)
		&& LookupError.IsEmpty())) { return false; }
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
	};

	auto Request = MakeShared<FJsonObject>();
	FString Revision, State;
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
			State = Result.GetStringField(TEXT("state"));
		}
		return true;
	};

	Manager.ActivateMode(Id);
	auto* Mode = Cast<UWSFTerrainEdMode>(Manager.GetActiveScriptableMode(Id));
	const FString FirstSession = ReadSession();
	TestTrue(TEXT("进入空关卡地形模式自动发布会话"), IsTerrainMCPEnabled() && FirstSession.Len() == 32);
	if (!TestNotNull(TEXT("激活地形编辑模式"), Mode)) { return false; }
	if (!Send(TEXT("describe")) || !TestTrue(TEXT("无地形时先获取空关卡版本"), State == TEXT("empty")
		&& !Revision.IsEmpty() && Mode->CanInitializeTerrain())) { return false; }
	Request->SetStringField(TEXT("revision"), Revision);
	Request->SetNumberField(TEXT("width"), 11);
	Request->SetNumberField(TEXT("height"), 7);
	if (!Send(TEXT("create"))) { return false; }
	Placed = FindLevelTerrain(CurrentTerrainLevel(), LookupError);
	if (!TestTrue(TEXT("新建地形由关卡唯一 Actor 持有"), State == TEXT("owned") && Placed && Placed->OwnsField())) { return false; }
	auto* Remote = Placed->FieldAsset.Get();
	Request->RemoveField(TEXT("revision"));
	Request->RemoveField(TEXT("width"));
	Request->RemoveField(TEXT("height"));
	Mode->ModeTick(0.f);
	TestTrue(TEXT("配置页同步到关卡内新地形"), Mode->IsReady() && Mode->GetField() == Remote
		&& Mode->GetPanelTab() == EPanelTab::Config);

	auto* Local = NewObject<UWSFBattleFieldAsset>();
	if (!InitializeFlatField(*Local)) { return false; }
	// 过期客户端的资产参数和旧通知不能把面板切到关卡以外。
	Request->SetStringField(TEXT("asset"), TEXT("OldAsset"));
	if (!Send(TEXT("describe"), false)) { return false; }
	Request->RemoveField(TEXT("asset"));
	OnMCPFieldEdited().Broadcast(Local);
	Mode->ModeTick(0.f);
	TestTrue(TEXT("忽略外部模板的通知"), Mode->GetField() == Remote && Mode->IsReady());
	Mode->SetPanelTab(EPanelTab::Paint);
	TestEqual(TEXT("切换标签页保留当前会话"), ReadSession(), FirstSession);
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
	TestTrue(TEXT("只读与过期写入均不切图或移动镜头"), Mode->IsReady() && Mode->GetField() == Remote && Remote->Field.GetCell(5, 3).BaseHeight == 0.f
		&& Client->GetViewLocation().Equals(DetailEye));

	Request->SetStringField(TEXT("revision"), Revision);
	// 远程单笔和草稿批处理同样受视口锁保护，失败不应改变关卡版本或留下撤销项。
	Mode->LockedSurfaces.Add(1);
	Request->SetNumberField(TEXT("slot"), 1.);
	if (!Send(TEXT("paint"), false)) { return false; }
	const auto Paint = Request;
	Paint->RemoveField(TEXT("revision"));
	Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("revision"), Revision);
	Request->SetArrayField(TEXT("steps"), TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueObject>(Paint) });
	if (!Send(TEXT("batch"), false)) { return false; }
	Mode->LockedSurfaces.Remove(1);
	Request = Paint;
	Request->RemoveField(TEXT("slot"));
	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("sculpt"))) { return false; }
	Mode->ModeTick(0.f);
	TestTrue(TEXT("雕刻刷新关卡预览，保留用户当前绘制页"), Mode->IsReady() && Mode->GetField() == Remote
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

	OnMCPFieldEdited().Broadcast(Local);
	Mode->ModeTick(0.f);
	TestTrue(TEXT("无关通知不改变选中图层和镜头"), Mode->GetField() == Remote && Mode->Brush.PaletteIndex == 1
		&& Client->GetViewLocation().Equals(DetailEye));
	const auto Sculpt = Request;
	Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("undo"))) { return false; }
	Request = Sculpt;
	Mode->ModeTick(0.f);
	TestTrue(TEXT("撤销重新显示被修改的场地"), Mode->IsReady() && Mode->GetField() == Remote
		&& Remote->Field.GetCell(5, 3).BaseHeight == 50.f);

	// 管理器在下一帧才执行 Exit，同帧切回还会复用旧对象且不调用 Enter。
	Client->SetViewLocation(DetailEye);
	Manager.DeactivateMode(Id);
	Request->SetStringField(TEXT("revision"), Revision);
	TestTrue(TEXT("关闭当帧撤销会话，拒绝外部写入"), !IsTerrainMCPEnabled() && ReadSession().IsEmpty()
		&& Send(TEXT("sculpt"), false) && Remote->Field.GetCell(5, 3).BaseHeight == 50.f);
	Manager.ActivateMode(Id);
	const FString SecondSession = ReadSession();
	TestTrue(TEXT("同帧切回创建新会话，不能重放旧笔画"), IsTerrainMCPEnabled() && SecondSession.Len() == 32
		&& FirstSession != SecondSession && Send(TEXT("sculpt"), false) && Client->GetViewLocation().Equals(DetailEye));
	Manager.DeactivateMode(Id);
	Manager.Tick(Client, 0.f);
	Manager.ActivateMode(Id);
	Mode = Cast<UWSFTerrainEdMode>(Manager.GetActiveScriptableMode(Id));
	if (!TestNotNull(TEXT("重新激活模式"), Mode)) { return false; }
	TestTrue(TEXT("正常重新进入后旧版本也失效"), IsTerrainMCPEnabled() && ReadSession() != SecondSession
		&& Send(TEXT("sculpt"), false));
	Request = MakeShared<FJsonObject>();
	if (!Send(TEXT("describe"))) { return false; }
	Request = Sculpt;
	Mode->ModeTick(0.f);
	TestTrue(TEXT("重新进入直接绑定当前地形并保留镜头"), Mode->GetField() == Remote
		&& Mode->IsReady() && Client->GetViewLocation().Equals(DetailEye));

	// 大纲选择变化和 MCP 连续编辑都应复用同一份关卡网格。
	auto HasOneSurface = [World, Placed]()
	{
		const TInlineComponentArray<UWSFTerrainSurfaceComponent*> Surfaces(Placed);
		return Surfaces.Num() == 1 && Surfaces[0] == Placed->GetTerrainSurfaceComponent()
			&& Surfaces[0]->IsRegistered() && !TActorIterator<AWSFDynamicBattleTerrainActor>(World);
	};
	auto* Ground = Placed->GetTerrainSurfaceComponent();
	GEditor->SelectNone(false, true, false);
	GEditor->SelectActor(Placed, true, true);
	Mode->ModeTick(0.f);
	if (!TestTrue(TEXT("选中实例后面板关联并复用地表组件"), Placed->IsSelected() && IsValid(Ground) && Mode->IsReady()
		&& Mode->GetField() == Remote && Placed->GetTerrainSurfaceComponent() == Ground && HasOneSurface())) { return false; }
	const double OldZ = Placed->GetComponentsBoundingBox(true).Max.Z;
	Request->SetStringField(TEXT("revision"), Revision);
	if (!Send(TEXT("sculpt"))) { return false; }
	Mode->ModeTick(0.f);
	TestTrue(TEXT("MCP 雕刻同步至原有关卡网格"), Placed->GetTerrainSurfaceComponent() == Ground
		&& Placed->GetComponentsBoundingBox(true).Max.Z > OldZ && HasOneSurface());
	Manager.DeactivateMode(Id);
	Manager.Tick(Client, 0.f);
	TestTrue(TEXT("退出后不再发布会话"), !IsTerrainMCPEnabled() && ReadSession().IsEmpty());
	TestTrue(TEXT("退出地形编辑保留关卡实例和网格"), IsValid(Placed) && IsValid(Ground)
		&& Placed->GetTerrainSurfaceComponent() == Ground && HasOneSurface());
	return true;
}

#endif
