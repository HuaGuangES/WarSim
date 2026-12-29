// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainIO.h"

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "Terrain/WSFTerrainImage.h"
#include "Terrain/WSFTerrainLayers.h"

/**
 * @file WSFTerrainIO.cpp
 * @brief 格心重采样、离散编号与图层交换。源图高度拆成逻辑采样和视觉残差，
 *        以后即使手绘修高，导出也能跟随新的逻辑地面保留原图细节。
 */
namespace WSFTerrainImage
{
	static uint8& Component(FColor& Color, int32 Channel)
	{
		switch (Channel & 3)
		{
		case 0: return Color.R;
		case 1: return Color.G;
		case 2: return Color.B;
		default: return Color.A;
		}
	}

	/** 将目标像素中心映射到源图的连续像素编号。离散编号取最近中心，禁止插值虚构地表。 */
	static int32 Nearest(int32 Pixel, int32 TargetSize, int32 SourceSize)
	{
		return int32((2 * int64(Pixel) + 1) * SourceSize / (2 * int64(TargetSize)));
	}

	static FVector2f PixelCenter(const FWSFBattleField25D& Field, int32 X, int32 Y, int32 W, int32 H)
	{
		const FVector2f UV((X + .5f) / W, (Y + .5f) / H);
		return Field.Origin2D + UV * FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize;
	}

	static bool ReadHeights(const FRequest& R, FWSFBattleField25D& Field, FWSFTerrainLayers& Layers, FString& Error)
	{
		FImageData Image;
		Image.W = R.Width ? R.Width : Field.GridWidth;
		Image.H = R.HeightPixels ? R.HeightPixels : Field.GridHeight;
		if (!Image.Load(R.Height, EPlane::Elevation, Error)) { return false; }

		auto Height = [&](int32 X, int32 Y)
		{
			const int32 I = R.Offset(X, Y, Image.W, Image.H) * 2;
			const uint16 Code = Image.Bytes[I] | (uint16(Image.Bytes[I + 1]) << 8);
			return float(FMath::Lerp(R.MinCm, R.MaxCm, double(Code) / 65535.0));
		};
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			const double V = FMath::Clamp((Y + .5) * Image.H / Field.GridHeight - .5, 0., double(Image.H - 1));
			const int32 Y0 = int32(V), Y1 = FMath::Min(Y0 + 1, Image.H - 1);
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				const double U = FMath::Clamp((X + .5) * Image.W / Field.GridWidth - .5, 0., double(Image.W - 1));
				const int32 X0 = int32(U), X1 = FMath::Min(X0 + 1, Image.W - 1);
				Field.GetCellMutable(X, Y).BaseHeight = FMath::Lerp(
					FMath::Lerp(Height(X0, Y0), Height(X1, Y0), float(U - X0)),
					FMath::Lerp(Height(X0, Y1), Height(X1, Y1), float(U - X0)), float(V - Y0));
			}
		}

		Layers.DetailCm.Empty();
		Layers.DetailWidth = Layers.DetailHeight = 0;
		if (Image.W > Field.GridWidth || Image.H > Field.GridHeight)
		{
			Layers.DetailWidth = Image.W;
			Layers.DetailHeight = Image.H;
			Layers.DetailCm.SetNumUninitialized(Image.W * Image.H);
			for (int32 Y = 0; Y < Image.H; ++Y)
			{
				for (int32 X = 0; X < Image.W; ++X)
				{
					const float Base = Field.SampleGroundHeight(PixelCenter(Field, X, Y, Image.W, Image.H));
					Layers.DetailCm[Y * Image.W + X] = Height(X, Y) - Base;
				}
			}
		}
		return true;
	}

	static bool ReadIndices(const FRequest& R, FWSFBattleField25D& Field, int32 NumSlots, FString& Error)
	{
		FImageData Image;
		if (!Image.Load(R.Indices, EPlane::Scalar, Error)) { return false; }
		// 先检查整张输入，不能让降采样碰巧跳过不存在的地表编号。
		for (uint8 Slot : Image.Bytes)
		{
			if (Slot >= NumSlots)
			{
				Error = FString::Printf(TEXT("编号图引用了场地没有的地表 %d。"), int32(Slot));
				return false;
			}
		}
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				const int32 I = R.Offset(Nearest(X, Field.GridWidth, Image.W), Nearest(Y, Field.GridHeight, Image.H), Image.W, Image.H);
				Field.GetCellMutable(X, Y).TerrainPaletteIndex = Image.Bytes[I];
			}
		}
		return true;
	}

	static bool ReadWeights(const FRequest& R, FWSFTerrainLayers& Layers, FString& Error)
	{
		if (!R.Slots.IsEmpty()) { Layers.LayerSlots = R.Slots; }
		// 只有全部现有权重组都被覆盖时，才允许改变公共分辨率。单通道重导保留其余七层。
		if ((!R.Mask0.IsEmpty() || Layers.Weights0.IsEmpty()) && (!R.Mask1.IsEmpty() || Layers.Weights1.IsEmpty()))
		{
			Layers.MaskWidth = Layers.MaskHeight = 0;
		}
		auto Read = [&](const FString& Path, int32 Channel, bool bSingle)
		{
			if (Path.IsEmpty()) { return true; }
			FImageData Image;
			if (!Image.Load(Path, bSingle ? EPlane::Scalar : EPlane::Channels, Error)) { return false; }
			if (Layers.MaskWidth && (Layers.MaskWidth != Image.W || Layers.MaskHeight != Image.H))
			{
				Error = FString::Printf(TEXT("权重图尺寸须统一为 %d × %d。更改分辨率时请一起导入所有已有组。"),
					Layers.MaskWidth, Layers.MaskHeight);
				return false;
			}
			Layers.MaskWidth = Image.W;
			Layers.MaskHeight = Image.H;
			auto& Target = Channel < 4 ? Layers.Weights0 : Layers.Weights1;
			Target.SetNumZeroed(Image.W * Image.H);
			for (int32 Y = 0; Y < Image.H; ++Y)
			{
				for (int32 X = 0; X < Image.W; ++X)
				{
					const int32 I = R.Offset(X, Y, Image.W, Image.H);
					FColor& Pixel = Target[Y * Image.W + X];
					if (bSingle)
					{
						Component(Pixel, Channel) = Image.Bytes[I];
					}
					else
					{
						Pixel = FColor(Image.Bytes[I*4+2], Image.Bytes[I*4+1], Image.Bytes[I*4], Image.Bytes[I*4+3]);
					}
				}
			}
			return true;
		};
		return Read(R.Mask0, 0, false) && Read(R.Mask1, 4, false) && Read(R.Mask, R.Channel, true);
	}

	static void Bake(FWSFBattleField25D& Field, const FWSFTerrainLayers& Layers)
	{
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				float Weights[8] = {};
				Layers.SampleWeights((X + .5f) / Field.GridWidth, (Y + .5f) / Field.GridHeight, Weights);
				// 同权优先序号小的通道。完全透明则保留原编号，不把未绘制区域全部重置。
				float Best = 0;
				for (int32 K = 0; K < 8; ++K)
				{
					if (Weights[K] > Best)
					{
						Best = Weights[K];
						Field.GetCellMutable(X, Y).TerrainPaletteIndex = Layers.Slot(K);
					}
				}
			}
		}
	}

	/** 高度以厘米量化为无符号 16 位。显式范围外的值拒绝输出，避免静默削平山脊。 */
	static bool WriteHeights(FRequest& R, const UWSFBattleFieldAsset& Asset, FString& Error)
	{
		const auto& Field = Asset.Field;
		const auto& Layers = Asset.Layers;
		FImageData Image;
		Image.W = Layers.DetailCm.IsEmpty() ? Field.GridWidth : Layers.DetailWidth;
		Image.H = Layers.DetailCm.IsEmpty() ? Field.GridHeight : Layers.DetailHeight;
		auto Height = [&](int32 X, int32 Y) -> double
		{
			if (Layers.DetailCm.IsEmpty()) { return Field.GetCell(X, Y).BaseHeight; }
			return Field.SampleGroundHeight(PixelCenter(Field, X, Y, Image.W, Image.H)) + Layers.DetailCm[Y * Image.W + X];
		};
		if (R.bAutoRange)
		{
			R.MinCm = R.MaxCm = Height(0, 0);
			for (int32 Y = 0; Y < Image.H; ++Y)
			{
				for (int32 X = 0; X < Image.W; ++X)
				{
					const double Value = Height(X, Y);
					R.MinCm = FMath::Min(R.MinCm, Value);
					R.MaxCm = FMath::Max(R.MaxCm, Value);
				}
			}
			if (R.MinCm == R.MaxCm) { R.MaxCm += 1.; }
		}
		Image.Bytes.SetNumUninitialized(int64(Image.W) * Image.H * 2);
		for (int32 Y = 0; Y < Image.H; ++Y)
		{
			for (int32 X = 0; X < Image.W; ++X)
			{
				const double Value = Height(X, Y);
				if (!FMath::IsFinite(Value) || Value < R.MinCm - .0001 || Value > R.MaxCm + .0001)
				{
					Error = TEXT("导出高程超出给定范围，请调整 minCm、maxCm 或使用自动范围。");
					return false;
				}
				const int32 Code = FMath::RoundToInt(FMath::Clamp((Value - R.MinCm) / (R.MaxCm - R.MinCm), 0., 1.) * 65535.);
				const int32 I = R.Offset(X, Y, Image.W, Image.H) * 2;
				Image.Bytes[I] = uint8(Code);
				Image.Bytes[I + 1] = uint8(Code >> 8);
			}
		}
		R.Width = Image.W;
		R.HeightPixels = Image.H;
		return Image.Save(R.Height, EPlane::Elevation, Error);
	}

	static bool WritePlane(const FRequest& R, const UWSFBattleFieldAsset& Asset, const FString& Path, int32 Channel,
		bool bSingle, FString& Error)
	{
		if (Path.IsEmpty()) { return true; }
		const auto& Layers = Asset.Layers;
		const bool bIndices = Channel < 0;
		FImageData Image;
		Image.W = bIndices ? Asset.Field.GridWidth : Layers.MaskWidth;
		Image.H = bIndices ? Asset.Field.GridHeight : Layers.MaskHeight;
		if (Image.W <= 0 || Image.H <= 0)
		{
			Error = TEXT("没有可导出的权重图。");
			return false;
		}
		Image.Bytes.SetNumZeroed(int64(Image.W) * Image.H * (bSingle ? 1 : 4));
		const auto& Source = Channel < 4 ? Layers.Weights0 : Layers.Weights1;
		for (int32 Y = 0; Y < Image.H; ++Y)
		{
			for (int32 X = 0; X < Image.W; ++X)
			{
				const int32 I = R.Offset(X, Y, Image.W, Image.H);
				if (bIndices)
				{
					Image.Bytes[I] = Asset.Field.GetCell(X, Y).TerrainPaletteIndex;
				}
				else if (!Source.IsEmpty())
				{
					FColor Pixel = Source[Y * Image.W + X];
					if (bSingle)
					{
						Image.Bytes[I] = Component(Pixel, Channel);
					}
					else
					{
						Image.Bytes[I*4] = Pixel.B;
						Image.Bytes[I*4+1] = Pixel.G;
						Image.Bytes[I*4+2] = Pixel.R;
						Image.Bytes[I*4+3] = Pixel.A;
					}
				}
			}
		}
		return Image.Save(Path, bSingle ? EPlane::Scalar : EPlane::Channels, Error);
	}

	static bool WriteManifest(const FRequest& R, const UWSFBattleFieldAsset& Asset, const FString& Target, FString& Error)
	{
		if (R.Manifest.IsEmpty()) { return true; }
		auto Data = MakeShared<FJsonObject>();
		auto PathField = [&](const TCHAR* Key, FString Path)
		{
			if (!Path.IsEmpty())
			{
				FPaths::MakePathRelativeTo(Path, *R.Manifest);
				Data->SetStringField(Key, Path);
			}
		};
		PathField(TEXT("height"), R.Height);
		PathField(TEXT("indices"), R.Indices);
		PathField(TEXT("mask0"), R.Mask0);
		PathField(TEXT("mask1"), R.Mask1);
		PathField(TEXT("mask"), R.Mask);
		Data->SetNumberField(TEXT("gridWidth"), Asset.Field.GridWidth);
		Data->SetNumberField(TEXT("gridHeight"), Asset.Field.GridHeight);
		Data->SetNumberField(TEXT("cellSizeCm"), Asset.Field.CellSize);
		Data->SetBoolField(TEXT("flipY"), R.bFlipY);
		Data->SetBoolField(TEXT("flipX"), R.bFlipX);
		if (!R.Height.IsEmpty())
		{
			Data->SetNumberField(TEXT("width"), R.Width);
			Data->SetNumberField(TEXT("heightPixels"), R.HeightPixels);
			Data->SetNumberField(TEXT("minCm"), R.MinCm);
			Data->SetNumberField(TEXT("maxCm"), R.MaxCm);
		}
		if (R.HasWeights())
		{
			TArray<TSharedPtr<FJsonValue>> Slots;
			for (int32 K = 0; K < 8; ++K)
			{
				Slots.Add(MakeShared<FJsonValueNumber>(Asset.Layers.Slot(K)));
			}
			Data->SetArrayField(TEXT("slots"), Slots);
			if (!R.Mask.IsEmpty()) { Data->SetNumberField(TEXT("channel"), R.Channel); }
		}
		FString Json;
		if (FJsonSerializer::Serialize(Data, TJsonWriterFactory<>::Create(&Json))
			&& FFileHelper::SaveStringToFile(Json, *Target, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			return true;
		}
		Error = TEXT("无法写出地形描述文件。");
		return false;
	}
}

namespace WSFTerrainEditor
{
	bool ImportTerrain(UWSFBattleFieldAsset& Asset, const TSharedRef<FJsonObject>& Options, FString& Error)
	{
		using namespace WSFTerrainImage;
		FRequest R;
		if (!R.Parse(Options, false, Error) || !Asset.ValidateField(Error)) { return false; }

		// 所有读图、重采样、编号检查都在副本中完成。任意一张图失败时，原有格子和权重均不改变。
		auto Field = Asset.Field;
		auto Layers = Asset.Layers;
		if ((!R.Height.IsEmpty() && !ReadHeights(R, Field, Layers, Error))
			|| (!R.Indices.IsEmpty() && !ReadIndices(R, Field, Asset.Palette.Num(), Error))
			|| (R.HasWeights() && !ReadWeights(R, Layers, Error))
			|| !Layers.Validate(Asset.Palette.Num(), Error))
		{
			return false;
		}
		if (R.bBake) { Bake(Field, Layers); }
		Asset.Field = MoveTemp(Field);
		Asset.Layers = MoveTemp(Layers);
		return true;
	}

	bool ExportTerrain(const UWSFBattleFieldAsset& Asset, const TSharedRef<FJsonObject>& Options, FString& Error)
	{
		using namespace WSFTerrainImage;
		FRequest R;
		if (!R.Parse(Options, true, Error) || !Asset.ValidateField(Error)) { return false; }
		if (!R.Manifest.IsEmpty() && R.Height.IsEmpty() && R.Indices.IsEmpty() && !R.HasWeights())
		{
			const FString Prefix = FPaths::GetBaseFilename(R.Manifest, false);
			auto Files = MakeShared<FJsonObject>(*Options);
			Files->SetStringField(TEXT("height"), Prefix + TEXT("_height.png"));
			Files->SetStringField(TEXT("indices"), Prefix + TEXT("_indices.png"));
			if (!Asset.Layers.Weights0.IsEmpty()) { Files->SetStringField(TEXT("mask0"), Prefix + TEXT("_mask0.png")); }
			if (!Asset.Layers.Weights1.IsEmpty()) { Files->SetStringField(TEXT("mask1"), Prefix + TEXT("_mask1.png")); }
			if (!R.Parse(Files, true, Error)) { return false; }
		}
		// 先核对全套输出，再写入同目录临时文件。最后逐个发布，描述文件排在最后。
		// 只有调用方显式允许覆盖时才替换已有文件。发布失败时按反序恢复旧文件。
		bool bOverwrite = false;
		if (Options->HasTypedField<EJson::Boolean>(TEXT("overwrite")))
		{
			Options->TryGetBoolField(TEXT("overwrite"), bOverwrite);
		}
		struct FOutput
		{
			FString Target, Staged, Backup;
			bool bPublished = false;
		};
		auto& Files = IFileManager::Get();
		TArray<FOutput> Outputs;
		auto Pending = R;
		for (FString* Path : { &Pending.Height, &Pending.Indices, &Pending.Mask0, &Pending.Mask1, &Pending.Mask, &Pending.Manifest })
		{
			if (Path->IsEmpty()) { continue; }
			if ((!bOverwrite && Files.FileExists(**Path)) || Files.IsReadOnly(**Path) || Files.DirectoryExists(**Path)
				|| Outputs.ContainsByPredicate([Path](const FOutput& File)
				{
					return File.Target.Equals(*Path, ESearchCase::IgnoreCase);
				}))
			{
				Error = FString::Printf(TEXT("文件已存在、重复或不可写 %s，请换用新文件名或确认覆盖。"), **Path);
				return false;
			}
			FOutput& File = Outputs.AddDefaulted_GetRef();
			File.Target = *Path;
			File.Staged = FPaths::GetPath(*Path) / (FGuid::NewGuid().ToString() + FPaths::GetExtension(*Path, true));
			*Path = File.Staged;
		}
		bool bComplete = false;
		ON_SCOPE_EXIT
		{
			for (int32 Index = Outputs.Num() - 1; Index >= 0; --Index)
			{
				const FOutput& File = Outputs[Index];
				if (!File.bPublished) { Files.Delete(*File.Staged, false, false, true); }
				else if (!bComplete) { Files.Delete(*File.Target, false, false, true); }
				if (File.Backup.IsEmpty()) { continue; }
				if (bComplete) { Files.Delete(*File.Backup, false, false, true); }
				else if (!Files.Move(*File.Target, *File.Backup, false, false, false, true))
				{
					Error += TEXT(" 请从备份恢复原文件 ") + File.Backup;
				}
			}
		};
		if ((!Pending.Height.IsEmpty() && !WriteHeights(Pending, Asset, Error))
			|| !WritePlane(R, Asset, Pending.Indices, -1, true, Error)
			|| !WritePlane(R, Asset, Pending.Mask0, 0, false, Error)
			|| !WritePlane(R, Asset, Pending.Mask1, 4, false, Error)
			|| !WritePlane(R, Asset, Pending.Mask, R.Channel, true, Error))
		{
			return false;
		}
		R.Width = Pending.Width;
		R.HeightPixels = Pending.HeightPixels;
		R.MinCm = Pending.MinCm;
		R.MaxCm = Pending.MaxCm;
		if (!WriteManifest(R, Asset, Pending.Manifest, Error)) { return false; }
		for (FOutput& File : Outputs)
		{
			if (Files.FileExists(*File.Target))
			{
				const FString Backup = File.Staged + TEXT(".bak");
				if (!bOverwrite || !Files.Move(*Backup, *File.Target, false, false, false, true))
				{
					Error = TEXT("目标文件被占用或已有同名文件 ") + File.Target;
					return false;
				}
				File.Backup = Backup;
			}
			if (!Files.Move(*File.Target, *File.Staged, false, false, false, true))
			{
				Error = TEXT("无法发布地形文件 ") + File.Target;
				return false;
			}
			File.bPublished = true;
		}
		bComplete = true;
		return true;
	}
}
