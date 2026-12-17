// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Battle/WSFBattleScenario.h"
#include "Dom/JsonObject.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "Terrain/WSFTerrainProfile.h"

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
			Data.TryGetNumberField(TEXT("costPalette"), Preset.CostPaletteIndex);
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
			|| !Preset->ValidatePreset(Error))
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
		return Save(Field) && Save(Preset);
	}
}
