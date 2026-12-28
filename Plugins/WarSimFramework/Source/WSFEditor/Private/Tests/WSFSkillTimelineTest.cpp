// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Tests/AutomationCommon.h"
#include "Widgets/Docking/SDockTab.h"
#include "Editor/TransBuffer.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Timeline/WSFSkillTimeline.h"
#include "Timeline/WSFSkillPreview.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Timeline/WSFSkillRehearsal.h"
#include "Tags/WSFBattleTags.h"
#include "Timeline/SWSFSkillTimeline.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"

/**
 * @file WSFSkillTimelineTest.cpp
 * @brief 用独立事务缓冲区验证真实的资产撤销与重做，避免污染用户的编辑历史。
 */

namespace WSFSkillTimelineTests
{
	struct FSession
	{
		TStrongObjectPtr<UTransactor> Original{ GEditor->Trans.Get() };
		UTransBuffer* Buffer = NewObject<UTransBuffer>();
		TGuardValue<TObjectPtr<UTransactor>> Scope{ GEditor->Trans, TObjectPtr<UTransactor>(Buffer) };
		TStrongObjectPtr<UWSFSkillDataAsset> Skill{ NewObject<UWSFSkillDataAsset>() };

		FSession()
		{
			Buffer->Initialize(4 * 1024 * 1024);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillTimelineHistoryTest, "WarSim.M2.Editor.TimelineHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillTimelineHistoryTest::RunTest(const FString& Parameters)
{
	if (!TestFalse(TEXT("测试不能嵌入其他编辑事务"), GEditor->IsTransactionActive()))
	{
		return false;
	}
	WSFSkillTimelineTests::FSession Session;
	auto& Skill = *Session.Skill.Get();
	TArray<float> Times;
	for (int32 Lane = 0; Lane < static_cast<int32>(EWSFSkillTrack::Count); ++Lane)
	{
		FWSFSkillKey Key{ static_cast<EWSFSkillTrack>(Lane) };
		TestTrue(TEXT("添加首帧"), WSFSkillTimeline::Edit(Skill, Key, EWSFKeyEdit::Add, 0.0f));
		TestTrue(TEXT("移动到末帧"), WSFSkillTimeline::Edit(Skill, Key, EWSFKeyEdit::Move, Skill.TotalDuration));
		TestTrue(TEXT("撤销移动"), Session.Buffer->Undo());
		WSFSkillTimeline::ReadTimes(Skill, Key.Track, Times);
		TestTrue(TEXT("恢复首帧"), Times.Num() == 1 && Times[0] == 0.0f);
		TestTrue(TEXT("重做移动"), Session.Buffer->Redo());
		WSFSkillTimeline::ReadTimes(Skill, Key.Track, Times);
		TestTrue(TEXT("恢复末帧"), Times.Num() == 1 && Times[0] == Skill.TotalDuration);
		TestTrue(TEXT("删除关键帧"), WSFSkillTimeline::Edit(Skill, Key, EWSFKeyEdit::Remove));
		WSFSkillTimeline::ReadTimes(Skill, Key.Track, Times);
		TestTrue(TEXT("删除清空选择"), Key.Index == INDEX_NONE && Times.IsEmpty());
	}
	TestEqual(TEXT("四轨各三次提交"), Session.Buffer->GetQueueLength(), 12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillTimelineOrderTest, "WarSim.M2.Editor.TimelineOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillTimelineOrderTest::RunTest(const FString& Parameters)
{
	if (!TestFalse(TEXT("无外层事务"), GEditor->IsTransactionActive()))
	{
		return false;
	}
	WSFSkillTimelineTests::FSession Session;
	auto& Skill = *Session.Skill.Get();
	Skill.AnimTrack.AddDefaulted_GetRef().SectionOrSlotName = TEXT("First");
	Skill.AnimTrack.AddDefaulted_GetRef().SectionOrSlotName = TEXT("Second");
	Skill.FeelTrack.AddDefaulted_GetRef().TimeSeconds = 1.0f;
	Skill.FeelTrack.AddDefaulted_GetRef().TimeSeconds = 0.0f;
	FWSFSkillKey Key{ EWSFSkillTrack::Animation, 0 };
	using namespace WSFSkillTimeline;
	TestTrue(TEXT("同刻复制"), Edit(Skill, Key, EWSFKeyEdit::Duplicate));
	TestTrue(TEXT("克隆载荷并排在最后"), Key.Index == 2 && Skill.AnimTrack.IsValidIndex(2)
		&& Skill.AnimTrack[2].SectionOrSlotName == TEXT("First"));
	TestTrue(TEXT("同刻提前"), Edit(Skill, Key, EWSFKeyEdit::Earlier));
	TestEqual(TEXT("同刻前移后跟随选择"), Key.Index, 1);
	TestTrue(TEXT("同刻延后"), Edit(Skill, Key, EWSFKeyEdit::Later));
	Key.Index = 0;
	TestTrue(TEXT("跨越其他键"), Edit(Skill, Key, EWSFKeyEdit::Move, 1.0f));
	TestTrue(TEXT("同刻前驱相对顺序不变"), Key.Index == 2 && Skill.AnimTrack[0].SectionOrSlotName == TEXT("Second"));
	TestEqual(TEXT("其他轨不被排序"), Skill.FeelTrack[0].TimeSeconds, 1.0f);
	const int32 Before = Session.Buffer->GetQueueLength();
	TestFalse(TEXT("相同时间不重复提交"), Edit(Skill, Key, EWSFKeyEdit::Move, 1.0f));
	TestFalse(TEXT("拒绝越界"), Edit(Skill, Key, EWSFKeyEdit::Add, -1.0f));
	TestFalse(TEXT("禁止跨时刻交换"), Edit(Skill, Key, EWSFKeyEdit::Earlier));
	Key.Index = 99;
	TestFalse(TEXT("拒绝过期选择"), Edit(Skill, Key, EWSFKeyEdit::Remove));
	TestEqual(TEXT("失败不产生事务"), Session.Buffer->GetQueueLength(), Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillRulerTest, "WarSim.M2.Editor.TimelineRuler",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillRulerTest::RunTest(const FString& Parameters)
{
	if (!TestFalse(TEXT("无外层事务"), GEditor->IsTransactionActive()))
	{
		return false;
	}
	WSFSkillTimelineTests::FSession Session;
	auto& Skill = *Session.Skill.Get();
	const auto Ruler = SNew(SWSFSkillRuler).Skill(&Skill);
	Ruler->Seek(Skill.TotalDuration + 1.0f);
	TestEqual(TEXT("游标夹到末帧"), Ruler->GetTime(), Skill.TotalDuration);
	TestTrue(TEXT("从时间尺新增"), Ruler->Apply(EWSFKeyEdit::Add));
	TestTrue(TEXT("从时间尺复制"), Ruler->Apply(EWSFKeyEdit::Duplicate));
	Ruler->SelectNext(1);
	TestEqual(TEXT("重叠键循环选择"), Ruler->GetSelection().Index, 0);
	Ruler->Seek(-1.0f);
	TestTrue(TEXT("移至首帧"), Ruler->Apply(EWSFKeyEdit::Move));
	TestTrue(TEXT("更新资产与轨道缓存"), Skill.AnimTrack.Num() == 2 && Skill.AnimTrack[0].TimeSeconds == 0.0f
		&& Ruler->Times[0].Num() == 2 && Ruler->Times[0][0] == 0.0f);
	Skill.TotalDuration = 0.0f;
	Ruler->Refresh();
	TestFalse(TEXT("外部刷新丢弃旧选择"), Ruler->Apply(EWSFKeyEdit::Remove));
	Ruler->Seek(3.0f);
	TestEqual(TEXT("零时长只能定位到首帧"), Ruler->GetTime(), 0.0f);
	return true;
}

/** 仅在显式指定截图时等待首帧布局，不给常规无头回归引入渲染依赖。 */
DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FWSFCaptureSkillEditor, FAutomationTestBase*, Test, UWSFSkillDataAsset*, Asset);

bool FWSFCaptureSkillEditor::Update()
{
	auto* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	IAssetEditorInstance* Editor = Editors->FindEditorForAsset(Asset, false);
	const auto Manager = Editor ? Editor->GetAssociatedTabManager() : nullptr;
	const auto Tab = Manager ? Manager->FindExistingLiveTab(FName(TEXT("WSFSkillTimeline"))) : nullptr;
	TArray<FColor> Pixels;
	FIntVector Size = FIntVector::ZeroValue;
	if (Test->TestTrue(TEXT("技能面板可离屏绘制"), Tab.IsValid()
		&& FSlateApplication::Get().TakeScreenshot(Tab->GetContent(), Pixels, Size) && Size.X > 0 && Size.Y > 0))
	{
		TArray64<uint8> Bytes;
		FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
		Test->TestTrue(TEXT("写入校验截图"), FFileHelper::SaveArrayToFile(Bytes,
			*(FPaths::ProjectSavedDir() / TEXT("WSFSkillEditor.png"))));
	}
	Editors->CloseAllEditorsForAsset(Asset);
	Asset->ClearFlags(RF_Standalone | RF_Public);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillToolkitTest, "WarSim.M2.Editor.TimelineToolkit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillToolkitTest::RunTest(const FString& Parameters)
{
	// 通过资产编辑子系统走真实的双击分发路径。临时包不写盘，结束时只关闭本用例创建的编辑器。
	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	const FString Name = TEXT("WSFSkill_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Package = CreatePackage(*(TEXT("/Temp/") + Name));
	auto* Asset = NewObject<UWSFSkillDataAsset>(Package, FName(*Name), RF_Public | RF_Standalone);
	Asset->AnimTrack.AddDefaulted_GetRef().SectionOrSlotName = TEXT("Start");
	Asset->HitboxTrack.AddDefaulted_GetRef().Shape = EWSFSkillShape25D::SectorCone;
	Asset->HitboxTrack.AddDefaulted_GetRef().TimeSeconds = 0.75f;
	Asset->EnvironmentTrack.AddDefaulted_GetRef().TimeSeconds = 0.0f;
	Asset->FeelTrack.AddDefaulted_GetRef().TimeSeconds = 1.0f;
	TestTrue(TEXT("打开独立编辑器"), Editors->OpenEditorForAsset(Asset, EToolkitMode::Standalone, nullptr, false));
	IAssetEditorInstance* Editor = Editors->FindEditorForAsset(Asset, false);
	TestTrue(TEXT("技能分发给时间轴工具"), Editor && Editor->GetEditorName() == TEXT("WSFSkillEditor"));
	TestFalse(TEXT("仅打开不会改脏资产"), Package->IsDirty());
	if (Editor && FParse::Param(FCommandLine::Get(), TEXT("WSFCaptureSkill")))
	{
		ADD_LATENT_AUTOMATION_COMMAND(FWaitForEngineFramesCommand(12));
		ADD_LATENT_AUTOMATION_COMMAND(FWSFCaptureSkillEditor(this, Asset));
		return true;
	}
	TestEqual(TEXT("仅关闭测试资产的编辑器"), Editors->CloseAllEditorsForAsset(Asset), 1);
	Asset->ClearFlags(RF_Standalone | RF_Public);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillPreviewWindowTest, "WarSim.M2.Editor.PreviewWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillPreviewWindowTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("非循环停留末帧"), FWSFSkillPreview::Advance(0.75f, 0.5f, 1.0f, false), 1.0f);
	TestEqual(TEXT("精确末帧仍可见"), FWSFSkillPreview::Advance(0.75f, 0.25f, 1.0f, true), 1.0f);
	TestEqual(TEXT("循环保留跨周期余量"), FWSFSkillPreview::Advance(0.75f, 2.5f, 1.0f, true), 0.25f);
	TestEqual(TEXT("零时长不会取模"), FWSFSkillPreview::Advance(0.0f, 1.0f, 0.0f, true), 0.0f);
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = 0.5f;
	Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = 0.5f;
	Skill->FeelTrack.AddDefaulted_GetRef().TimeSeconds = 0.5f;
	Skill->HitboxTrack.AddDefaulted_GetRef().TimeSeconds = -0.01f;
	FWSFSkillPreview Sample;
	Sample.Sample(*Skill, 0.5f, 0.0f);
	TestEqual(TEXT("同刻使用最后的动作"), Sample.Animation, 1);
	TestEqual(TEXT("演出键已生效"), Sample.Feel, 0);
	Sample.Sample(*Skill, 0.0f, 0.0f);
	TestTrue(TEXT("倒放清除未来状态且跳过负时间"), Sample.Animation == INDEX_NONE
		&& Sample.Feel == INDEX_NONE && Sample.Areas.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillPreviewAreaTest, "WarSim.M2.Editor.PreviewArea",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillPreviewAreaTest::RunTest(const FString& Parameters)
{
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->CastRange = 40.0f;
	auto& Circle = Skill->HitboxTrack.AddDefaulted_GetRef();
	Circle.LocalOffset2D = FVector2f(10, 20);
	Circle.BoxExtentsOrRadiusAngle.X = 35.0f;
	auto& Cone = Skill->HitboxTrack.AddDefaulted_GetRef();
	Cone.Shape = EWSFSkillShape25D::SectorCone;
	Cone.LocalOffset2D = FVector2f(-10, 20);
	auto& Terrain = Skill->EnvironmentTrack.AddDefaulted_GetRef();
	Terrain.Operation = EWSFEnvironmentMutationOp::DeformTerrainHeight;
	Terrain.Radius = 0.0f;
	FWSFSkillPreview Sample;
	Sample.Sample(*Skill, 0.0f, 800.0f);
	if (!TestEqual(TEXT("同刻三个范围同时保留"), Sample.Areas.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("短射程圆保留真实尺寸与偏移"), Sample.Areas[0].Center == FVector2f(50, 20)
		&& Sample.Areas[0].Extents.X == 35.0f);
	TestTrue(TEXT("扇形从施法原点偏移"), Sample.Areas[1].Center == FVector2f(-10, 20));
	TestTrue(TEXT("地形操作至少覆盖半格"), Sample.Areas[2].bEnvironment && Sample.Areas[2].Extents.X == 50.0f);
	Skill->CastRange = 0.0f;
	Sample.Sample(*Skill, 0.0f, 800.0f);
	TestEqual(TEXT("自身施放"), Sample.TargetX, 0.0f);
	Skill->bInfiniteCastRange = true;
	Sample.Sample(*Skill, 0.0f, 800.0f);
	TestEqual(TEXT("无限射程"), Sample.TargetX, 800.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillBattleTest, "WarSim.M2.Editor.RehearsalIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillBattleTest::RunTest(const FString& Parameters)
{
	auto* Source = NewObject<UWSFSkillDataAsset>();
	Source->ManaCost = 500.0f;
	Source->RageCost = 50.0f;
	Source->AllowedPhaseTags.AddTag(WSFTags::Phase::CombatActive);
	auto& Key = Source->EnvironmentTrack.AddDefaulted_GetRef();
	Key.Operation = EWSFEnvironmentMutationOp::DeformTerrainHeight;
	Key.HeightDelta = 60.0f;
	Key.Radius = 250.0f;
	Key.TimeSeconds = 0.25f;
	FWSFSkillRehearsal Preview;
	if (!TestTrue(TEXT("零怒气开局可以试演"), Preview.Start(*Source, 600.0f)))
	{
		return false;
	}
	TestTrue(TEXT("源资产消耗保持不变"), Source->ManaCost == 500.0f && Source->RageCost == 50.0f);
	TestTrue(TEXT("使用交战阶段"), Preview.GetBattle()->GetPhase() == EWSFBattlePhase::CombatActive);
	const int32 End = FWSFSkillRehearsal::FrameAt(0.5f);
	TestEqual(TEXT("半秒对应十五帧"), End, 15);
	TestEqual(TEXT("游标不提前执行下一帧"), FWSFSkillRehearsal::FrameAt(0.049f), 1);
	TestEqual(TEXT("非整帧终点覆盖末尾键"), FWSFSkillRehearsal::FrameAt(0.049f, true), 2);
	Preview.AdvanceTo(End, 3);
	TestEqual(TEXT("单次追帧遵守预算"), Preview.GetFrame(), 3);
	auto Peak = [&Preview]()
	{
		float Height = 0;
		for (const auto& Cell : Preview.GetBattle()->GetBattleField().Cells)
		{
			Height = FMath::Max(Height, Cell.BaseHeight);
		}
		return Height;
	};
	TestEqual(TEXT("尚未到达形变键"), Peak(), 0.0f);
	Preview.AdvanceTo(End, 20);
	const float First = Peak();
	TestTrue(TEXT("正式仿真执行地形形变"), First > 0.0f);
	if (!TestTrue(TEXT("倒拖时重新初始化"), Preview.Start(*Source, 600.0f)))
	{
		return false;
	}
	TestEqual(TEXT("重建不会保留上轮高程"), Peak(), 0.0f);
	Preview.AdvanceTo(End, End);
	TestEqual(TEXT("不同分批方式产生同一结果"), Peak(), First);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSkillBattlePhaseTest, "WarSim.M2.Editor.RehearsalPhase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFSkillBattlePhaseTest::RunTest(const FString& Parameters)
{
	auto* Source = NewObject<UWSFSkillDataAsset>();
	Source->AllowedPhaseTags.AddTag(WSFTags::Phase::PreBattle);
	auto& Key = Source->EnvironmentTrack.AddDefaulted_GetRef();
	Key.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
	Key.NewWindVector = FVector2f(0, 0.75f);
	FWSFSkillRehearsal Preview;
	if (!TestTrue(TEXT("支持战前技能"), Preview.Start(*Source, 0)))
	{
		return false;
	}
	Preview.AdvanceTo(1, 1);
	TestTrue(TEXT("布阵阶段不消耗战斗时长"), Preview.GetBattle()->GetPhase() == EWSFBattlePhase::PreBattleDeployment
		&& Preview.GetBattle()->GetElapsedCombatSeconds() == 0.0f);
	TestEqual(TEXT("环境键写入真实风场"), Preview.GetBattle()->GetEnvironment().GetWindVector().Y, 0.75f);
	Source->AllowedPhaseTags.Reset();
	Source->AllowedPhaseTags.AddTag(WSFTags::Phase::Pursuit);
	TestFalse(TEXT("拒绝缺少可用阶段的技能"), Preview.Start(*Source, 0));
	TestTrue(TEXT("失败清除旧战局并保留原因"), !Preview.GetBattle() && !Preview.GetMessage().IsEmpty());
	return true;
}

#endif
