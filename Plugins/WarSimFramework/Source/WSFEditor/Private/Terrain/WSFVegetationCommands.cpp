// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetationCommands.h"

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFChecksum.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Terrain/WSFVegetation.h"

namespace WSFTerrainEditor::Plants
{
	static const TCHAR* KindName(EWSFVegetationKind Kind)
	{
		switch (Kind)
		{
		case EWSFVegetationKind::Solid: return TEXT("solid");
		case EWSFVegetationKind::Area: return TEXT("area");
		default: return TEXT("decorative");
		}
	}

	void AppendVersion(const FWSFVegetationData& Data, FWSFChecksum& Hash)
	{
		// 无植被的旧场地保持原有版本值。外部库的同路径配置变化也要拒绝旧请求。
		if (!Data.Library && Data.Seed == 1 && Data.Layers.IsEmpty()) { return; }
		Hash.AddStringCaseInsensitive(GetPathNameSafe(Data.Library.Get()));
		Hash.AddInt32(Data.Seed);
		auto Bytes = [&Hash](const TArray<uint8>& Array)
		{
			Hash.AddInt32(Array.Num());
			if (!Array.IsEmpty()) { Hash.AddBytes(Array.GetData(), Array.Num()); }
		};
		if (IsValid(Data.Library))
		{
			Hash.AddInt32(Data.Library->Types.Num());
			for (const auto& Type : Data.Library->Types)
			{
				if (!IsValid(Type)) { Hash.AddName(NAME_None); continue; }
				Hash.AddName(Type->Id);
				Hash.AddUInt8(uint8(Type->Kind));
				Hash.AddStringCaseInsensitive(GetPathNameSafe(Type->Mesh.Get()));
				Hash.AddStringCaseInsensitive(GetPathNameSafe(Type->Material.Get()));
				Hash.AddFloat(Type->DensityPerCell);
				Hash.AddFloat(Type->MinHeightCm);
				Hash.AddFloat(Type->MaxHeightCm);
				Hash.AddFloat(Type->MaxSlopeDegrees);
				Bytes(Type->AllowedSurfaces);
				Hash.AddFloat(Type->MinScale);
				Hash.AddFloat(Type->MaxScale);
				Hash.AddBool(Type->bRandomYaw);
				Hash.AddFloat(Type->CullDistanceCm);
				Hash.AddFloat(Type->RadiusCm);
				Hash.AddFloat(Type->HeightCm);
				Hash.AddBool(Type->bDestructible);
				Hash.AddBool(Type->bBurnable);
				Hash.AddFloat(Type->RangedEvasionBonus);
				Hash.AddInt32(Type->FuelTicks);
			}
		}
		Hash.AddInt32(Data.Layers.Num());
		for (const auto& Layer : Data.Layers)
		{
			Hash.AddName(Layer.TypeId);
			Bytes(Layer.Density);
		}
	}

	void Describe(const FWSFVegetationData& Data, FJsonObject& Out)
	{
		Out.SetNumberField(TEXT("vegetationSeed"), Data.Seed);
		TArray<TSharedPtr<FJsonValue>> Types;
		if (Data.Library)
		{
			Out.SetStringField(TEXT("vegetationLibrary"), Data.Library->GetPathName());
			for (const auto& Type : Data.Library->Types)
			{
				auto Item = MakeShared<FJsonObject>();
				Item->SetStringField(TEXT("id"), Type->Id.ToString());
				Item->SetStringField(TEXT("kind"), KindName(Type->Kind));
				Item->SetNumberField(TEXT("densityPerCell"), Type->DensityPerCell);
				Item->SetNumberField(TEXT("fuelTicks"), Type->FuelTicks);
				Item->SetNumberField(TEXT("evasionBonus"), Type->RangedEvasionBonus);
				Item->SetBoolField(TEXT("destructible"), Type->bDestructible);
				Item->SetBoolField(TEXT("burnable"), Type->bBurnable);
				Item->SetNumberField(TEXT("maxSlopeDegrees"), Type->MaxSlopeDegrees);
				Item->SetNumberField(TEXT("minHeightCm"), Type->MinHeightCm);
				Item->SetNumberField(TEXT("maxHeightCm"), Type->MaxHeightCm);
				TArray<TSharedPtr<FJsonValue>> Allowed;
				for (uint8 Surface : Type->AllowedSurfaces) { Allowed.Add(MakeShared<FJsonValueNumber>(Surface)); }
				Item->SetArrayField(TEXT("allowedSurfaces"), MoveTemp(Allowed));
				int32 Occupied = 0;
				if (const auto* Layer = Data.FindLayer(Type->Id))
				{
					for (uint8 Value : Layer->Density) { Occupied += int32(Value != 0); }
				}
				Item->SetNumberField(TEXT("paintedCells"), Occupied);
				Types.Add(MakeShared<FJsonValueObject>(Item));
			}
		}
		Out.SetArrayField(TEXT("vegetation"), MoveTemp(Types));
	}

	void Sample(const FWSFVegetationData& Data, int32 Cell, FJsonObject& Out)
	{
		auto Values = MakeShared<FJsonObject>();
		if (Data.Library)
		{
			for (const auto& Type : Data.Library->Types)
			{
				const auto* Layer = Data.FindLayer(Type->Id);
				Values->SetNumberField(Type->Id.ToString(), Layer ? Layer->Density[Cell] / 255.0 : 0.0);
			}
		}
		Out.SetObjectField(TEXT("density"), Values);
	}

	bool Select(const FWSFVegetationData& Data, const FJsonObject& Args, FName& Id, FString& Error)
	{
		FString Name;
		// 只匹配库中已有的标识，避免把无效的外部输入永久注册到全局名字表。
		if (Data.Library && Args.TryGetStringField(TEXT("type"), Name) && !Name.IsEmpty() && Name.Len() < NAME_SIZE)
		{
			Id = FName(*Name, FNAME_Find);
			if (!Id.IsNone() && Data.Library->Find(Id)) { return true; }
		}
		Error = TEXT("请先配置植被库，并指定其中已有的类型标识 type");
		return false;
	}

	bool Configure(UWSFBattleFieldAsset& Draft, const FJsonObject& Args, FString& Error)
	{
		auto& Data = Draft.Vegetation;
		const bool bLibrary = Args.HasField(TEXT("library"));
		const bool bSeed = Args.HasField(TEXT("seed"));
		bool bDefaults = false;
		if ((Args.HasField(TEXT("defaults")) && (!Args.HasTypedField<EJson::Boolean>(TEXT("defaults"))
			|| !Args.TryGetBoolField(TEXT("defaults"), bDefaults))) || (bLibrary && bDefaults) || (!bDefaults && !bLibrary && !bSeed))
		{
			Error = TEXT("可指定 seed，或从 defaults=true、library 中选择一种方式绑定植被库");
			return false;
		}
		if (bSeed)
		{
			double Seed;
			if (!Args.HasTypedField<EJson::Number>(TEXT("seed")) || !Args.TryGetNumberField(TEXT("seed"), Seed)
				|| !FMath::IsFinite(Seed) || Seed < MIN_int32 || Seed > MAX_int32 || int32(Seed) != Seed)
			{
				Error = TEXT("分布种子 seed 必须是 32 位有符号整数");
				return false;
			}
			Data.Seed = int32(Seed);
		}
		if (bDefaults)
		{
			// 临时库先归草稿所有。整批成功时才复制到正式场地，失败或取消不在原包留下孤儿对象。
			Data.Library = WSFVegetation::CreateDefaultLibrary(&Draft);
			if (!Data.Library) { Error = TEXT("无法创建默认植被库"); return false; }
		}
		if (bLibrary)
		{
			FString Path;
			if (!Args.TryGetStringField(TEXT("library"), Path) || !FPackageName::IsValidObjectPath(Path))
			{
				Error = TEXT("植被库对象路径无效");
				return false;
			}
			Data.Library = LoadObject<UWSFVegetationLibrary>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_NoRedirects);
			if (!Data.Library || Data.Library->GetPathName() != Path)
			{
				Error = TEXT("找不到对应植被库，或对象已移动");
				return false;
			}
		}
		// 换库时不自动删除旧密度层，类型无法对齐应先由作者清理对应图层。
		return Data.Validate(Draft.Field.GridWidth, Draft.Field.GridHeight, Error);
	}

	void Overlay(const UWSFBattleFieldAsset& Asset, TArray<FColor>& Pixels, int32 Width, int32 Height, FJsonObject& Out)
	{
		const auto& F = Asset.Field;
		const auto& Data = Asset.Vegetation;
		if (!Data.Library || Data.Layers.IsEmpty()) { return; }
		auto Counts = MakeShared<FJsonObject>();
		// 小地图先绘草，再绘树。分块生成保证即使整张图满密度也无需一次存下所有变换。
		TArray<FWSFVegetationInstance> Instances;
		for (auto Kind : {EWSFVegetationKind::Decorative, EWSFVegetationKind::Area, EWSFVegetationKind::Solid})
		{
			for (const auto& Layer : Data.Layers)
			{
				const auto* Type = Data.Library->Find(Layer.TypeId);
				if (!Type || Type->Kind != Kind) { continue; }
				const bool bSolid = Kind == EWSFVegetationKind::Solid;
				const bool bGrass = Kind == EWSFVegetationKind::Decorative;
				const FColor Ink = bSolid ? FColor(23, 71, 51) : bGrass ? FColor(152, 177, 75) : FColor(68, 120, 64);
				int64 Count = 0;
				for (int32 Y = 0; Y < F.GridHeight; Y += 64)
				{
					for (int32 X = 0; X < F.GridWidth; X += 64)
					{
						if (!WSFVegetation::Generate(Asset, *Type, FIntRect(X, Y, X + 64, Y + 64), Instances)) { continue; }
						Count += Instances.Num();
						for (const auto& Instance : Instances)
						{
							const int32 IX = int32((Instance.Location.X - F.Origin2D.X) * Width / (F.GridWidth * F.CellSize));
							const int32 IY = Height - 1 - int32((Instance.Location.Y - F.Origin2D.Y) * Height / (F.GridHeight * F.CellSize));
							if (uint32(IX) >= uint32(Width) || uint32(IY) >= uint32(Height)) { continue; }
							Pixels[IY * Width + IX] = Ink;
							if (bSolid && Width >= F.GridWidth * 2)
							{
								if (IX > 0) { Pixels[IY * Width + IX - 1] = Ink; }
								if (IY > 0) { Pixels[(IY - 1) * Width + IX] = FColor(51, 110, 67); }
							}
						}
					}
				}
				Counts->SetNumberField(Type->Id.ToString(), double(Count));
			}
		}
		Out.SetObjectField(TEXT("instances"), Counts);
	}
}
