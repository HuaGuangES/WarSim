// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Animation/AnimMontage.h"
#include "Battle/WSFBattleScenario.h"
#include "Dom/JsonObject.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Skills/WSFSkillDataAsset.h"

/**
 * @file WSFExampleScenario.cpp
 * @brief 从场地与剧本描述装配可编辑地图。布局坐标均为 UE 世界厘米，模型的米制换算只在网格生产时进行。
 *        最终资产直接引用运行时公开类型。运行时无需布局文件、内容浏览器或生产工具。
 */

namespace WSFExamples
{
	namespace Scenario
	{
		using FEntries = TArray<TSharedPtr<FJsonValue>>;

		/** 资源输入只接受插件内的相对包名，避免误将生产机上的外部引用写进范例。 */
		template<typename T>
		T* Resolve(const FString& Path)
		{
			return !Path.IsEmpty() && FPackageName::IsValidLongPackageName(PackageName(Path)) ? Load<T>(Path) : nullptr;
		}

		/** 地表顺序是场地数据的一部分。先解析全部地表，再用实际表长检查每个格子的索引。 */
		static bool ReadField(const FJsonObject& Data, UWSFBattleFieldAsset& Asset)
		{
			int32 Width = 0, Height = 0;
			float CellSize = 0;
			const FEntries* Cells = nullptr;
			TArray<FString> Profiles;
			if (!Data.TryGetNumberField(TEXT("width"), Width) || Width < 1
				|| !Data.TryGetNumberField(TEXT("height"), Height) || Height < 1
				|| !Data.TryGetNumberField(TEXT("cellSize"), CellSize) || !FMath::IsFinite(CellSize) || CellSize < 1.0f
				|| FMath::Max(Width, Height) * double(CellSize) > MAX_flt
				|| !Data.TryGetArrayField(TEXT("cells"), Cells) || int64(Width) * Height != Cells->Num()
				|| !Data.TryGetStringArrayField(TEXT("palette"), Profiles) || Profiles.IsEmpty() || Profiles.Num() > 256)
			{
				return false;
			}
			for (const auto& Path : Profiles)
			{
				auto* Profile = Resolve<UWSFTerrainProfile>(Path);
				if (!Profile)
				{
					return false;
				}
				Asset.Palette.Add(Profile);
			}

			auto& Field = Asset.Field;
			Field.Initialize(Width, Height, CellSize, FVector2f(-0.5f * Width, -0.5f * Height) * CellSize);
			if (!Field.IsValidGrid())
			{
				return false;
			}
			for (int32 I = 0; I < Cells->Num(); ++I)
			{
				const FEntries* Pair = nullptr;
				auto& Cell = Field.Cells[I];
				if (!(*Cells)[I]->TryGetArray(Pair) || Pair->Num() != 2
					|| !(*Pair)[0]->TryGetNumber(Cell.BaseHeight) || !FMath::IsFinite(Cell.BaseHeight)
					|| !(*Pair)[1]->TryGetNumber(Cell.TerrainPaletteIndex)
					|| !Asset.Palette.IsValidIndex(Cell.TerrainPaletteIndex))
				{
					UE_LOG(LogWSFEditor, Error, TEXT("第 %d 格的高程或地表索引无效"), I);
					return false;
				}
			}
			return true;
		}

		static bool ReadSamples(const FJsonObject& Data, const TCHAR* Key, TArray<FVector2D>& Samples)
		{
			const FEntries* List = nullptr;
			if (!Data.HasField(Key))
			{
				return true;
			}
			if (!Data.TryGetArrayField(Key, List))
			{
				return false;
			}
			for (const auto& Value : *List)
			{
				const FEntries* Pair = nullptr;
				FVector2D Point;
				if (!Value->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Point.X)
					|| !(*Pair)[1]->TryGetNumber(Point.Y) || Point.ContainsNaN())
				{
					return false;
				}
				Samples.Add(Point);
			}
			return true;
		}

		/** 由布局段生产阵型与战术编组。行为固定取自兵种表，手工制作的场景不经过本入口。 */
		static bool ReadTactics(const FJsonObject& Data, const FString& Name, UWSFBattleScenarioAsset& Preset)
		{
			if (!Data.HasField(TEXT("tactics")))
			{
				return true;
			}
			const TSharedPtr<FJsonObject>* Tactics = nullptr;
			const FEntries* Formations = nullptr;
			const FEntries* Groups = nullptr;
			if (!Data.TryGetObjectField(TEXT("tactics"), Tactics)
				|| !(*Tactics)->TryGetArrayField(TEXT("formations"), Formations)
				|| !(*Tactics)->TryGetArrayField(TEXT("groups"), Groups) || Groups->IsEmpty())
			{
				return false;
			}

			const FString Prefix = TEXT("Examples/Data/Tactics/DA_") + Name;
			for (const auto& Value : *Formations)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				FString Layout, Label;
				if (!Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("layout"), Layout)
					|| !(*Row)->TryGetStringField(TEXT("label"), Label))
				{
					return false;
				}
				const int64 Type = StaticEnum<EWSFSlotLayout>()->GetValueByNameString(Layout);
				auto* Formation = Create<UWSFFormationProfile>(Prefix + FString::Printf(TEXT("_Formation_%d"), Preset.FormationChoices.Num()));
				if (!Formation || Type < 0 || Type > static_cast<int64>(EWSFSlotLayout::Custom)
					|| !(*Row)->TryGetNumberField(TEXT("spacing"), Formation->Spacing)
					|| !(*Row)->TryGetNumberField(TEXT("rowSpacing"), Formation->RowSpacing)
					|| !ReadSamples(**Row, TEXT("slots"), Formation->CustomSlots))
				{
					return false;
				}
				(*Row)->TryGetNumberField(TEXT("columns"), Formation->Columns);
				(*Row)->TryGetBoolField(TEXT("fitUnitRadius"), Formation->bFitUnitRadius);
				Formation->Layout = static_cast<EWSFSlotLayout>(Type);
				Formation->DisplayName = FText::FromString(Label);
				Preset.FormationChoices.Add(Formation);
			}

			for (const auto& Value : *Groups)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				const FEntries* Squads = nullptr;
				auto* Group = Create<UWSFGroupDefinition>(Prefix + FString::Printf(TEXT("_Group_%d"), Preset.Groups.Num()));
				if (!Group || !Value->TryGetObject(Row) || !(*Row)->TryGetArrayField(TEXT("squads"), Squads)
					|| !(*Row)->TryGetNumberField(TEXT("leaderSquad"), Group->LeaderSquadNumber)
					|| !(*Row)->TryGetNumberField(TEXT("leaderMember"), Group->LeaderMember))
				{
					return false;
				}
				for (const auto& Item : *Squads)
				{
					const TSharedPtr<FJsonObject>* Entry = nullptr;
					int32 Formation = INDEX_NONE;
					auto& Member = Group->Squads.AddDefaulted_GetRef();
					if (!Item->TryGetObject(Entry) || !(*Entry)->TryGetNumberField(TEXT("number"), Member.SquadNumber)
						|| !(*Entry)->TryGetNumberField(TEXT("formation"), Formation) || !Preset.FormationChoices.IsValidIndex(Formation))
					{
						return false;
					}
					(*Entry)->TryGetNumberField(TEXT("offsetX"), Member.Offset.X);
					(*Entry)->TryGetNumberField(TEXT("offsetY"), Member.Offset.Y);
					Member.Formation = Preset.FormationChoices[Formation];
				}
				Preset.Groups.Add(Group);
			}
			return true;
		}

		static bool ReadPreset(const FJsonObject& Data, UWSFBattleScenarioAsset& Preset)
		{
			FString Title, Troops, Heroes, Rules, Reactions;
			TArray<FString> Choices;
			if (!Data.TryGetStringField(TEXT("title"), Title) || !Data.TryGetStringField(TEXT("troops"), Troops)
				|| !Data.TryGetStringField(TEXT("heroes"), Heroes) || !Data.TryGetStringField(TEXT("rules"), Rules)
				|| !Data.TryGetStringField(TEXT("reactions"), Reactions) || !Data.TryGetStringArrayField(TEXT("choices"), Choices)
				|| !Data.TryGetNumberField(TEXT("seed"), Preset.RandomSeed)
				|| !Data.TryGetBoolField(TEXT("dynamicTerrain"), Preset.bDynamicTerrain)
				|| !Data.TryGetBoolField(TEXT("startPaused"), Preset.bStartPaused)
				|| !Data.TryGetBoolField(TEXT("pauseOnArrival"), Preset.bPauseOnArrival))
			{
				return false;
			}
			// 格号必须为非负整数。避免 JSON 小数截断后悄悄移到相邻格。
			auto Integer = [](const TSharedPtr<FJsonObject>* Row, const TCHAR* Name, int32& Out)
			{
				double Number = 0;
				if (!(*Row)->TryGetNumberField(Name, Number) || !FMath::IsFinite(Number)
					|| Number < 0 || Number > MAX_int32) { return false; }
				Out = int32(Number);
				return Number == double(Out);
			};
			// 参战实例与武将表分开描述。同一行可在两侧多次出场，技能槽默认沿用模板。
			// 编号与等级要求严格正整数，阵营编号与场景装配对军团的左右侧映射一致。
			if (Data.HasField(TEXT("participants")))
			{
				const FEntries* People = nullptr;
				if (!Data.TryGetArrayField(TEXT("participants"), People)) { return false; }
				TSet<int32> Ids;
				for (const auto& Value : *People)
				{
					const TSharedPtr<FJsonObject>* Row = nullptr;
					int32 Id = 0, Level = 1;
					bool bRight = false;
					FString Name;
					if (!Value->TryGetObject(Row) || !Integer(Row, TEXT("id"), Id) || Id == 0 || Ids.Contains(Id)
						|| !(*Row)->TryGetStringField(TEXT("row"), Name) || Name.IsEmpty()
						|| !(*Row)->TryGetBoolField(TEXT("rightSide"), bRight)
						|| ((*Row)->HasField(TEXT("level")) && (!Integer(Row, TEXT("level"), Level) || Level == 0)))
					{
						return false;
					}
					Ids.Add(Id);
					auto& Hero = Preset.Heroes.AddDefaulted_GetRef();
					Hero.HeroId = FWSFHeroId(Id);
					Hero.HeroRowName = FName(*Name);
					Hero.FactionId = FWSFFactionId(bRight ? 2 : 1);
					Hero.Level = Level;
				}
			}
			if (Data.HasField(TEXT("extraSkills")))
			{
				TArray<FString> Paths;
				if (!Data.TryGetStringArrayField(TEXT("extraSkills"), Paths)) { return false; }
				for (const auto& Path : Paths)
				{
					auto* Skill = Resolve<UWSFSkillDataAsset>(Path);
					if (!Skill) { return false; }
					Preset.ExtraSkills.AddUnique(Skill);
				}
			}
			if (Data.HasField(TEXT("skillMontage")))
			{
				FString Path;
				if (!Data.TryGetStringField(TEXT("skillMontage"), Path)) { return false; }
				Preset.SkillMontage = Resolve<UAnimMontage>(Path);
				if (!Preset.SkillMontage) { return false; }
			}
			if (Data.HasField(TEXT("inspectionLights")))
			{
				const FEntries* Lights = nullptr;
				if (!Data.TryGetArrayField(TEXT("inspectionLights"), Lights)) { return false; }
				for (const auto& Value : *Lights)
				{
					const TSharedPtr<FJsonObject>* Row = nullptr;
					FIntPoint Cell;
					if (!Value->TryGetObject(Row) || !Integer(Row, TEXT("x"), Cell.X)
						|| !Integer(Row, TEXT("y"), Cell.Y)) { return false; }
					Preset.InspectionLightCells.Add(Cell);
				}
			}
			// 水区使用场地格号，保留可选的门标识。格号不可截断，范围、重叠和水深由剧本统一预检。
			if (Data.HasField(TEXT("ambientColdness"))
				&& (!Data.TryGetNumberField(TEXT("ambientColdness"), Preset.Environment.AmbientColdness)
					|| !FMath::IsFinite(Preset.Environment.AmbientColdness)
					|| !FMath::IsWithinInclusive(Preset.Environment.AmbientColdness, 0.f, 1.f)))
			{
				return false;
			}
			if (Data.HasField(TEXT("waterRegions")))
			{
				const FEntries* Regions = nullptr;
				if (!Data.TryGetArrayField(TEXT("waterRegions"), Regions)) { return false; }
				for (const auto& Value : *Regions)
				{
					const TSharedPtr<FJsonObject>* Row = nullptr;
					auto& Region = Preset.WaterRegions.AddDefaulted_GetRef();
					if (!Value->TryGetObject(Row)) { return false; }
					FString Gate;
					if (!Integer(Row, TEXT("x0"), Region.First.X) || !Integer(Row, TEXT("y0"), Region.First.Y)
						|| !Integer(Row, TEXT("x1"), Region.Last.X) || !Integer(Row, TEXT("y1"), Region.Last.Y)
						|| !(*Row)->TryGetNumberField(TEXT("depth"), Region.Depth)
						|| ((*Row)->HasField(TEXT("damGate")) && !(*Row)->TryGetStringField(TEXT("damGate"), Gate)))
					{
						return false;
					}
					Region.DamGate = FName(*Gate);
				}
			}
			Data.TryGetBoolField(TEXT("unlimitedCombat"), Preset.bUnlimitedCombat);
			Data.TryGetBoolField(TEXT("combatInspection"), Preset.bCombatInspection);
			Data.TryGetNumberField(TEXT("costPalette"), Preset.CostPaletteIndex);
			Data.TryGetNumberField(TEXT("tacticalContactDistance"), Preset.TacticalContactDistance);
			Preset.Title = FText::FromString(Title);
			Preset.TroopTable = Resolve<UDataTable>(Troops);
			Preset.HeroTable = Resolve<UDataTable>(Heroes);
			Preset.Rules = Resolve<UWSFBattleRuleConfig>(Rules);
			Preset.ReactionMatrix = Resolve<UWSFElementReactionMatrix>(Reactions);
			for (const auto& Choice : Choices)
			{
				Preset.TroopChoices.Emplace(*Choice);
			}
			return Preset.TroopTable && Preset.HeroTable && Preset.Rules && Preset.ReactionMatrix
				&& ReadSamples(Data, TEXT("terrainSamples"), Preset.TerrainSamples)
				&& ReadSamples(Data, TEXT("slopeSamples"), Preset.SlopeSamples);
		}

		static bool Configure(AWSFMarchTarget& Actor, const FJsonObject& Data)
		{
			FString Key;
			if (!Data.TryGetStringField(TEXT("key"), Key))
			{
				return false;
			}
			Actor.Key = FName(*Key);
			Actor.SetActorLabel(Key);
			return true;
		}

		static bool Configure(AWSFSquadSpawner& Actor, const FJsonObject& Data)
		{
			FString Troop, Target;
			if (!Data.TryGetNumberField(TEXT("number"), Actor.SquadNumber) || !Data.TryGetNumberField(TEXT("count"), Actor.Count)
				|| !Data.TryGetStringField(TEXT("troop"), Troop) || !Data.TryGetBoolField(TEXT("rightSide"), Actor.bRightSide))
			{
				return false;
			}
			Data.TryGetNumberField(TEXT("spacing"), Actor.SlotSpacing);
			Data.TryGetStringField(TEXT("target"), Target);
			Actor.TroopRow = FName(*Troop);
			Actor.InitialTarget = FName(*Target);
			Actor.SetActorLabel(FString::Printf(TEXT("%s %d"), *Troop, Actor.SquadNumber));
			return true;
		}

		static bool Configure(AWSFScenarioBarrier& Actor, const FJsonObject& Data)
		{
			const FEntries* Gates = nullptr;
			FString Mesh;
			if (!Data.TryGetNumberField(TEXT("number"), Actor.BarrierNumber)
				|| !Data.TryGetNumberField(TEXT("halfLength"), Actor.HalfLength)
				|| !Data.TryGetNumberField(TEXT("halfThickness"), Actor.HalfThickness)
				|| !Data.TryGetNumberField(TEXT("bottomZ"), Actor.BottomZ) || !Data.TryGetNumberField(TEXT("topZ"), Actor.TopZ)
				|| !Data.TryGetStringField(TEXT("mesh"), Mesh) || !Data.TryGetArrayField(TEXT("gates"), Gates))
			{
				return false;
			}
			Actor.FenceMesh = Resolve<UStaticMesh>(Mesh);
			if (Data.HasField(TEXT("channels")) && !Data.TryGetNumberField(TEXT("channels"), Actor.CollisionLayerMask))
			{
				return false;
			}
			Data.TryGetBoolField(TEXT("fitHeight"), Actor.bFitHeight);
			Actor.Gates.Reset(Gates->Num());
			for (const auto& Value : *Gates)
			{
				const TSharedPtr<FJsonObject>* Entry = nullptr;
				auto& Gate = Actor.Gates.AddDefaulted_GetRef();
				FString Key, Label;
				if (!Value->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("key"), Key)
					|| !(*Entry)->TryGetStringField(TEXT("label"), Label) || !(*Entry)->TryGetNumberField(TEXT("offset"), Gate.Offset)
					|| !(*Entry)->TryGetNumberField(TEXT("width"), Gate.Width) || !(*Entry)->TryGetBoolField(TEXT("closed"), Gate.bClosed))
				{
					return false;
				}
				Gate.Key = FName(*Key);
				Gate.Label = FText::FromString(Label);
			}
			return Actor.FenceMesh != nullptr;
		}

		/** 使用与手工拖放相同的场景类型。构造脚本只在描述字段写入后运行一次。 */
		template<typename T>
		static bool Place(UWorld& World, const FJsonObject& Data, const TCHAR* Group)
		{
			const FEntries* Rows = nullptr;
			if (!Data.TryGetArrayField(Group, Rows))
			{
				return false;
			}
			for (const auto& Value : *Rows)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				FVector Position = FVector::ZeroVector;
				double Yaw = 0;
				if (!Value->TryGetObject(Row) || !(*Row)->TryGetNumberField(TEXT("x"), Position.X)
					|| !(*Row)->TryGetNumberField(TEXT("y"), Position.Y) || Position.ContainsNaN())
				{
					return false;
				}
				(*Row)->TryGetNumberField(TEXT("yaw"), Yaw);
				const FTransform Pose(FRotator(0, Yaw, 0), Position);
				T* Actor = World.SpawnActorDeferred<T>(T::StaticClass(), Pose);
				if (!Actor || !Configure(*Actor, **Row))
				{
					return false;
				}
				Actor->FinishSpawning(Pose);
			}
			return true;
		}
	}

	bool AddScenario(UWorld& World, const FString& Name, const FJsonObject& Layout)
	{
		const TSharedPtr<FJsonObject>* Samples = nullptr;
		const TSharedPtr<FJsonObject>* Settings = nullptr;
		FString Mode;
		if (!Layout.TryGetObjectField(TEXT("field"), Samples) || !Layout.TryGetObjectField(TEXT("scenario"), Settings)
			|| !(*Settings)->TryGetStringField(TEXT("mode"), Mode)
			|| (!Mode.StartsWith(TEXT("/Script/WSF")) && !Mode.StartsWith(PackageName(TEXT("")))))
		{
			return false;
		}

		// 仅从布局解析可替换的游戏模式。场地、预设和摆放描述直接使用公开类型，重命名可由编译器检查。
		UClass* ModeClass = LoadClass<AGameModeBase>(nullptr, *Mode);
		auto* Field = Create<UWSFBattleFieldAsset>(TEXT("Examples/Data/DA_Field_") + Name);
		auto* Preset = Create<UWSFBattleScenarioAsset>(TEXT("Examples/Data/DA_Scenario_") + Name);
		if (!Field || !Preset || !ModeClass || ModeClass->HasAnyClassFlags(CLASS_Abstract))
		{
			return false;
		}
		World.GetWorldSettings()->DefaultGameMode = ModeClass;
		Preset->FieldAsset = Field;
		FString Error;
		if (!Scenario::ReadField(**Samples, *Field) || !Scenario::ReadPreset(**Settings, *Preset)
			|| !Scenario::ReadTactics(**Settings, Name, *Preset) || !Preset->ValidatePreset(Error))
		{
			UE_LOG(LogWSFEditor, Error, TEXT("布局 %s 的场地或剧本无效 %s"), *Name, *Error);
			return false;
		}

		auto* Entrance = World.SpawnActor<AWSFBattleScenario>();
		if (!Entrance || !Scenario::Place<AWSFMarchTarget>(World, **Settings, TEXT("targets"))
			|| !Scenario::Place<AWSFSquadSpawner>(World, **Settings, TEXT("squads"))
			|| !Scenario::Place<AWSFScenarioBarrier>(World, **Settings, TEXT("barriers")))
		{
			return false;
		}
		Entrance->Preset = Preset;
		int32 Trajectory = 0;
		if ((*Settings)->HasField(TEXT("trajectory")) && (!(*Settings)->TryGetNumberField(TEXT("trajectory"), Trajectory)
			|| Trajectory < 0 || Trajectory > static_cast<int32>(EWSFProjectileTrajectory::ParabolicArc)))
		{
			return false;
		}
		Entrance->Options.TrajectoryOverride = static_cast<EWSFProjectileTrajectory>(Trajectory);
		(*Settings)->TryGetBoolField(TEXT("disableScatter"), Entrance->Options.bDisableScatter);

		// 可选标签用于筛选一组场景。目录和自动化测试均可沿用标识，地图重命名无需修改代码。
		TArray<FString> Tags;
		if ((*Settings)->HasField(TEXT("tags")) && !(*Settings)->TryGetStringArrayField(TEXT("tags"), Tags))
		{
			return false;
		}
		for (const FString& Tag : Tags)
		{
			Entrance->Tags.AddUnique(FName(*Tag));
		}
		if (!Entrance->ValidateScenario(Error))
		{
			UE_LOG(LogWSFEditor, Error, TEXT("布局 %s 的场景校验失败 %s"), *Name, *Error);
			return false;
		}
		// 实际部署检查通过后才落盘。先保存阵型，再保存引用它的编组和剧本。
		const auto SaveList = [](const auto& Entries)
		{
			for (const auto& Item : Entries)
			{
				if (!Save(Item.Get()))
				{
					return false;
				}
			}
			return true;
		};
		return SaveList(Preset->FormationChoices) && SaveList(Preset->Groups) && Save(Field) && Save(Preset);
	}
}
