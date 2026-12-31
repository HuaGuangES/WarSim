// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFBattleScenario.h"
#include "Battle/WSFScenarioPlan.h"
#include "Components/DynamicMeshComponent.h"
#include "Data/WSFTroopTypes.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Tags/WSFUnitTags.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFScenarioValidationTest.cpp
 * @brief 从无初始军令的场景核对候选表行、覆盖参数与第一次发令，预检不能依赖已建好的路线。
 */

namespace WSFScenarioValidationTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 单兵从平地中央出发，地表和兵种表只由本用例持有。 */
	struct FFixture
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		AWSFBattleScenario* Entry = World->SpawnActor<AWSFBattleScenario>();
		AWSFSquadSpawner* Start = World->SpawnActor<AWSFSquadSpawner>();
		UWSFBattleScenarioAsset* Preset = NewObject<UWSFBattleScenarioAsset>(Entry);

		FFixture()
		{
			// 重开和接管都会销毁旧表现，保持上下文有效直到最后一次清理结束。
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			Entry->Preset = Preset;
			Preset->bAllowFallbackVisuals = true;
			Preset->bStartPaused = true;
			Preset->bDynamicTerrain = false;
			Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
			Preset->FieldAsset->Field.Initialize(41, 17, 100, FVector2f(-2050, -850));
			Preset->FieldAsset->Palette.Add(NewObject<UWSFTerrainProfile>(Preset));
			Preset->CostPaletteIndex = 0;
			Preset->TroopTable = NewObject<UDataTable>(Preset);
			Preset->TroopTable->RowStruct = FWSFTroopTableRow::StaticStruct();
			Start->TroopRow = TEXT("First");
			Preset->TroopTable->AddRow(Start->TroopRow, FWSFTroopTableRow());
		}

		~FFixture()
		{
			Entry->StopScenario();
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}

		/** 只比较同场地、同兵种、相同路程的固定步数，与宿主帧率无关。 */
		int32 March(FWSFScenarioOptions Options, float ExpectedCost)
		{
			if (!Entry->RestartScenario(Options))
			{
				return INDEX_NONE;
			}
			const auto Id = Entry->GetPrimarySquad();
			FWSFNavTerrainCostProfile Costs;
			Entry->GetBattle()->GetSimulation().GetSquadMovementBody(Id, Costs);
			if (!Costs.PaletteTraversalCosts.IsValidIndex(0) || Costs.PaletteTraversalCosts[0] != ExpectedCost
				|| !Entry->RequestMarch(Id, FVector2D(900, 0)))
			{
				return INDEX_NONE;
			}
			for (int32 Frame = 1; Frame <= 450 && Entry->StepOnce(); ++Frame)
			{
				if (Entry->GetMarchProgress(Id).Status == EWSFMarchStatus::Arrived)
				{
					return Frame;
				}
			}
			return INDEX_NONE;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicGroundCapacity, "WarSim.M2.Scenario.DynamicGroundCapacity", Flags)

	bool FDynamicGroundCapacity::RunTest(const FString& Parameters)
	{
		FFixture Scene;
		// 加上首尾半格后的尺寸为 1500 × 1000，恰好占满三百万面。只做预检，不启动百万格战局。
		auto& Field = Scene.Preset->FieldAsset->Field;
		FString Error;
		FWSFScenarioPlan Plan;
		Scene.Preset->bDynamicTerrain = true;
		Field.Initialize(1499, 999);
		TestTrue(TEXT("边界容量允许动态地面"), Plan.BindField(*Scene.Preset, Error));
		Field.Initialize(1500, 999);
		TestFalse(TEXT("超出基础预算在创建网格前拒绝"), Plan.BindField(*Scene.Preset, Error));
		TestTrue(TEXT("提供具体尺寸与原因"), Error.Contains(TEXT("1500")) && Error.Contains(TEXT("预算")));
		Scene.Preset->bDynamicTerrain = false;
		TestFalse(TEXT("遭遇使用动态地面，不能通过剧本开关绕过"), Plan.BindField(*Scene.Preset, Error, true));
		TestTrue(TEXT("使用自有地面的普通剧本仍可装配"), Plan.BindField(*Scene.Preset, Error));
		return true;
	}

	/** 首次阶段通知允许宿主改动下一局外观，本局地形仍应使用装配时与地表一起取得的材质和配色。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroundAppearance, "WarSim.M2.Scenario.GroundAppearance", Flags)

	bool FGroundAppearance::RunTest(const FString&)
	{
		FFixture Scene;
		Scene.Preset->bDynamicTerrain = true;
		auto& Asset = *Scene.Preset->FieldAsset;
		auto* Material = UMaterial::GetDefaultMaterial(MD_Surface);
		Asset.GroundMaterial = Material;
		Asset.PaletteColors = { FLinearColor::Red };
		auto* Battle = Scene.Entry->GetBattle();
		const auto Listener = Battle->OnBattlePhaseChanged.AddLambda([&Asset](EWSFBattlePhase)
		{
			Asset.GroundMaterial = nullptr;
			Asset.PaletteColors.Reset();
		});
		const bool bStarted = Scene.Entry->RestartScenario({});
		Battle->OnBattlePhaseChanged.Remove(Listener);

		auto FindGround = [&Scene]() -> AWSFDynamicBattleTerrainActor*
		{
			TActorIterator<AWSFDynamicBattleTerrainActor> It(Scene.World);
			return It ? *It : nullptr;
		};
		auto* First = FindGround();
		if (!TestTrue(TEXT("动态地面创建，下一局已清除外观"), bStarted && First && !Asset.GroundMaterial
			&& Asset.PaletteColors.IsEmpty()))
		{
			return false;
		}
		// 临时世界未开始运行，显式触发首次网格构建，读取实际地面组件。
		First->DispatchBeginPlay();
		auto* Component = First->GetGroundMeshComponent();
		TestTrue(TEXT("当前地面仍绑定预设材质"), Material && Component->GetMaterial(0) == Material);
		const auto* Mesh = Component->GetMesh();
		TestTrue(TEXT("当前左下格仍为红色"), Mesh && Mesh->VertexCount() && Mesh->Attributes()
			&& Mesh->Attributes()->PrimaryColors() && Mesh->Attributes()->PrimaryColors()->GetElement(0) == FVector4f(1, 0, 0, 1));
		FWSFChecksum Before;
		Battle->GetSimulation().GetBattleField().AppendChecksum(Before);

		if (!TestTrue(TEXT("相同场地可以清除外观后重开"), Scene.Entry->RestartScenario({})))
		{
			return false;
		}
		auto* Next = FindGround();
		const auto* Defaults = GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent();
		TestTrue(TEXT("重新生成地面并恢复默认材质"), Next && Next != First
			&& Next->GetGroundMeshComponent()->GetMaterial(0) == Defaults->GetMaterial(0) && Defaults->GetMaterial(0) != Material);
		FWSFChecksum After;
		Battle->GetSimulation().GetBattleField().AppendChecksum(After);
		TestTrue(TEXT("清除外观不改变高度场指纹或地表配置"), Before.Finalize() == After.Finalize()
			&& Battle->GetSimulation().GetTerrainPalette() == Asset.Palette);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlacedTerrain, "WarSim.M2.Scenario.PlacedTerrain", Flags)

	bool FPlacedTerrain::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Entry = *Scene.Entry;
		auto* Battle = Entry.GetBattle();
		// 关卡摆放场地与剧本刻意使用不同尺寸，确认接管显示不会篡改任一资产或更换仿真场地。
		auto* Field = NewObject<UWSFBattleFieldAsset>(Scene.Preset);
		Field->Field.Initialize(7, 5, 100, FVector2f(-350, -250));
		Field->Palette.Add(NewObject<UWSFTerrainProfile>(Field));
		auto Place = [&Scene, Field]()
		{
			auto* Actor = Scene.World->SpawnActor<AWSFTerrainActor>();
			Actor->SetFieldAsset(Field);
			Actor->DispatchBeginPlay();
			return Actor;
		};
		auto HasOneGround = [&Scene]()
		{
			int32 Count = 0;
			for (TActorIterator<AWSFDynamicBattleTerrainActor> It(Scene.World); It; ++It) { ++Count; }
			return Count == 1;
		};
		auto* Placed = Place();
		auto* Initial = Placed->GetTerrainRenderer();
		if (!TestTrue(TEXT("单独摆放即可看到静态地形"), IsValid(Initial) && HasOneGround())) { return false; }
		TestTrue(TEXT("关闭动态地形的剧本沿用静态显示"), Entry.RestartScenario({})
			&& !Entry.HasDynamicTerrain() && Placed->GetTerrainRenderer() == Initial && HasOneGround());
		Scene.Preset->bDynamicTerrain = true;
		if (!TestTrue(TEXT("动态战场接管后仅保留一份地面"), Entry.RestartScenario({}) && Entry.HasDynamicTerrain()
			&& !Placed->GetTerrainRenderer() && HasOneGround()
			&& Battle->GetSimulation().GetBattleField().GridWidth == Scene.Preset->FieldAsset->Field.GridWidth))
		{
			return false;
		}
		TestTrue(TEXT("动态重开不重复生成地面"), Entry.RestartScenario({}) && HasOneGround() && !Placed->GetTerrainRenderer());
		Entry.StopScenario();
		TestTrue(TEXT("停止后恢复原场地"), !Entry.HasDynamicTerrain() && HasOneGround()
			&& IsValid(Placed->GetTerrainRenderer()) && Placed->FieldAsset == Field && Field->Field.GridWidth == 7);

		// 首次阶段通知中止战局，覆盖已撤下静态地面、尚未创建战场表现的失败路径。
		const auto Ticket = Battle->OnBattlePhaseChanged.AddLambda([Battle](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::PreBattleDeployment) { Battle->EndBattleSession(); }
		});
		const bool bStarted = Entry.RestartScenario({});
		Battle->OnBattlePhaseChanged.Remove(Ticket);
		TestTrue(TEXT("接管中断后恢复静态地面"), !bStarted && !Entry.HasDynamicTerrain()
			&& IsValid(Placed->GetTerrainRenderer()) && HasOneGround());

		// 模拟先开战、后加载关卡地形。释放时也应恢复后来加入的摆放实例。
		Placed->Destroy();
		if (!TestTrue(TEXT("无关卡地形也可启动"), Entry.RestartScenario({}))) { return false; }
		auto* Late = Place();
		TestTrue(TEXT("后加载的地形让出显示权"), !Late->GetTerrainRenderer() && HasOneGround());
		Battle->EndBattleSession();
		TestTrue(TEXT("外部结束会话也释放接管"), !Entry.HasDynamicTerrain()
			&& IsValid(Late->GetTerrainRenderer()) && HasOneGround());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlacedTerrainRuntimeLod, "WarSim.M2.Scenario.PlacedTerrainLod", Flags)

	bool FPlacedTerrainRuntimeLod::RunTest(const FString&)
	{
		FFixture Scene;
		// 城建地面和关卡地面都通过同一个静态实例生成。故意偏离世界原点，
		// 让遗漏初次取景或恢复视角时的错误必然退回一倍网格。
		auto* Asset = Scene.Preset->FieldAsset.Get();
		Asset->Field.Initialize(41, 17, 100.f, FVector2f(48000, 46000));
		Asset->Layers.bChunked = true;
		Asset->Layers.RenderScale = 4;
		Asset->Layers.LodDistanceCm = 1000.f;
		auto& Eyes = Scene.World->ViewLocationsRenderedLastFrame;
		Eyes = { FVector(50000, 47000, 500) };
		auto* Placed = Scene.World->SpawnActor<AWSFTerrainActor>();
		Placed->SetFieldAsset(Asset);
		Placed->DispatchBeginPlay();
		auto Triangles = [&]() -> int32
		{
			auto* Ground = Placed->GetTerrainRenderer();
			if (!Ground) { return INDEX_NONE; }
			TInlineComponentArray<UDynamicMeshComponent*> Meshes(Ground);
			int32 Result = 0;
			for (auto* Mesh : Meshes)
			{
				if (Mesh->IsVisible()) { Result += Mesh->GetMesh()->TriangleCount(); }
			}
			return Result;
		};
		constexpr int32 Base = 2 * 42 * 18;
		TestTrue(TEXT("运行时静态地面第一次建图使用当前近景"), Placed->IsActorTickEnabled() && Triangles() == Base * 16);
		Eyes[0].Z = 1500;
		Placed->Tick(.03f);
		TestEqual(TEXT("拉远到中景改为二倍网格"), Triangles(), Base * 4);
		Eyes[0].X = 100;
		Placed->Tick(.03f);
		TestEqual(TEXT("平移到场地外改为一倍网格"), Triangles(), Base);
		Placed->SetBattleActive(true);
		TestTrue(TEXT("战斗接管后停止更新静态地形"), !Placed->IsActorTickEnabled() && !Placed->GetTerrainRenderer());
		Eyes[0] = FVector(50000, 47000, 500);
		Placed->SetBattleActive(false);
		TestTrue(TEXT("恢复时重新读取近景位置"), Placed->IsActorTickEnabled() && Triangles() == Base * 16);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerrainCost, "WarSim.M2.Scenario.TerrainCost", Flags)

	bool FTerrainCost::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Entry = *Scene.Entry;
		if (!TestTrue(TEXT("未覆盖代价时允许默认移动类型"), Entry.RestartScenario({})))
		{
			return false;
		}
		const uint64 Initial = Entry.GetBattle()->GetSessionRevision();
		FString Error;
		FWSFScenarioOptions Override;
		Override.TerrainCost = 3;
		Entry.Options = Override;
		TestTrue(TEXT("单类地表覆盖要求有效移动标签"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("First")) && Error.Contains(TEXT("MovementTypeTag")));
		Override.bUniformCost = true;
		TestTrue(TEXT("统一代价同样拒绝空标签且保留原局"), !Entry.RestartScenario(Override)
			&& Entry.LastMessage.Contains(TEXT("MovementTypeTag")) && Entry.IsReady()
			&& Entry.GetBattle()->GetSessionRevision() == Initial);

		FWSFTroopTableRow Row;
		Row.MovementTypeTag = WSFTags::MoveType::Infantry;
		Scene.Preset->TroopTable->AddRow(Scene.Start->TroopRow, Row);
		FWSFScenarioOptions Options;
		const int32 Normal = Scene.March(Options, 1);
		Options.TerrainCost = 3;
		const int32 Selected = Scene.March(Options, 3);
		Options.bUniformCost = true;
		const int32 Uniform = Scene.March(Options, 3);
		TestTrue(TEXT("导航与实际行进时间都反映地表代价"), Normal > 0 && Selected > Normal && Uniform == Selected);
		TestTrue(TEXT("代价覆盖不修改共享地表"), !Scene.Preset->FieldAsset->Palette[0]->TraversalCostByMoveType.Contains(Row.MovementTypeTag));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchRadius, "WarSim.M2.Scenario.MarchRadius", Flags)

	bool FMarchRadius::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Entry = *Scene.Entry;
		auto& Preset = *Scene.Preset;
		Preset.FieldAsset->Field.Initialize(64, 64, 8, FVector2f(-256, -256));
		FString Error;
		TestTrue(TEXT("无初始目标也检查半径"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("First")) && Error.Contains(TEXT("CollisionRadius")));
		TestFalse(TEXT("启动与预检共用半径上限"), Entry.RestartScenario({}));
		Preset.bAllowMarch = false;
		TestTrue(TEXT("禁用布阵行军不受战术寻路半径限制"), Entry.ValidateScenario(Error));
		Preset.bAllowMarch = true;

		FWSFTroopTableRow Row;
		Row.CollisionRadius = 32;
		Preset.TroopTable->AddRow(Scene.Start->TroopRow, Row);
		Preset.TroopChoices.Add(Scene.Start->TroopRow);
		TestTrue(TEXT("恰好四格半径支持首次行军"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})
			&& Entry.RequestMarch(Entry.GetPrimarySquad(), FVector2D(100, 0)));
		FWSFScenarioOptions Options;
		Options.CollisionRadius = 33;
		TestTrue(TEXT("半径覆盖同样预检，失败不覆盖旧目标"), !Entry.RestartScenario(Options)
			&& Entry.LastMessage.Contains(TEXT("CollisionRadius"))
			&& Entry.GetMarchProgress(Entry.GetPrimarySquad()).Goal == FVector2D(100, 0));

		Preset.TroopTable->AddRow(TEXT("Large"), FWSFTroopTableRow());
		Preset.TroopChoices.Add(TEXT("Large"));
		TestTrue(TEXT("显式候选尚未上场也检查半径"), !Preset.ValidatePreset(Error)
			&& Error.Contains(TEXT("Large")) && Error.Contains(TEXT("CollisionRadius")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCandidateVisual, "WarSim.M2.Scenario.CandidateVisual", Flags)

	bool FCandidateVisual::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Preset = *Scene.Preset;
		FString Error;
		Preset.TroopChoices = { Scene.Start->TroopRow, TEXT("Reserve") };
		FWSFTroopTableRow Row;
		Preset.TroopTable->AddRow(TEXT("Reserve"), Row);
		TestTrue(TEXT("允许原型不指定表现"), Scene.Entry->ValidateScenario(Error));
		Row.VisualAsset = NewObject<UWSFTroopVisualAsset>(&Preset);
		Preset.TroopTable->AddRow(TEXT("Reserve"), Row);
		TestTrue(TEXT("原型不允许指定不完整的表现"), !Preset.ValidatePreset(Error)
			&& Error.Contains(TEXT("Reserve")) && Error.Contains(TEXT("VATStaticMesh"))
			&& Error.Contains(Preset.TroopTable->GetPathName()));
		TestTrue(TEXT("场景预检检查未选中的显式候选"), !Scene.Entry->ValidateScenario(Error)
			&& Error.Contains(TEXT("Reserve")));
		Preset.TroopChoices.Reset();
		TestTrue(TEXT("隐式候选与界面枚举的整张表一致"), !Preset.ValidatePreset(Error)
			&& !Scene.Entry->ValidateScenario(Error) && Error.Contains(TEXT("Reserve")));
		TestTrue(TEXT("实际开局只解析出阵兵种"), Scene.Entry->RestartScenario({}));
		FWSFScenarioOptions Switch;
		Switch.TroopRow = TEXT("Reserve");
		TestTrue(TEXT("切换时拒绝不完整表现并保留原军团"), !Scene.Entry->RestartScenario(Switch)
			&& Scene.Entry->LastMessage.Contains(TEXT("Reserve")) && Scene.Entry->IsReady()
			&& Scene.Entry->GetTroopName() == Scene.Start->TroopRow);
		Preset.TroopChoices.Add(Scene.Start->TroopRow);
		TestTrue(TEXT("候选范围外未部署的表行不影响本局"), Scene.Entry->ValidateScenario(Error));
		Preset.bAllowFallbackVisuals = false;
		TestTrue(TEXT("正式表现要求显式引用"), !Preset.ValidatePreset(Error) && Error.Contains(TEXT("VisualAsset")));

		Preset.bAllowFallbackVisuals = true;
		Preset.HeroTable = NewObject<UDataTable>(&Preset);
		Preset.HeroTable->RowStruct = FWSFHeroTableRow::StaticStruct();
		FWSFHeroTableRow Hero;
		Hero.VisualAsset = NewObject<UWSFHeroVisualAsset>(&Preset);
		Preset.HeroTable->AddRow(TEXT("Leader"), Hero);
		Preset.Heroes.AddDefaulted_GetRef().HeroRowName = TEXT("Leader");
		TestTrue(TEXT("武将已指定表现时须有骨骼模型"), !Preset.ValidatePreset(Error)
			&& Error.Contains(TEXT("Leader")) && Error.Contains(TEXT("HeroSkeletalMesh")));
		return true;
	}
}

#endif
