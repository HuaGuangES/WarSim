// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainImage.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "IImageWrapperModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"

namespace WSFTerrainImage
{
	// 外部工具可传入受信的根目录。先展开相对路径，再检查符号链接和目录边界，
	// 防止外部描述文件替换根目录或通过相对跳转让外部工具读写工程以外的文件。
	static bool Resolve(FString& Path, const FString& Base, const FString& Root, const TCHAR* Extension, FString& Error)
	{
		if (Path.IsEmpty())
		{
			return true;
		}
		FPaths::NormalizeFilename(Path);
		if (FPaths::IsRelative(Path))
		{
			if (Base.IsEmpty())
			{
				Error = TEXT("请使用绝对文件路径，或把相对路径写进描述文件。");
				return false;
			}
			Path = Base / Path;
		}
		FPaths::RemoveDuplicateSlashes(Path);
		if (!FPaths::CollapseRelativeDirectories(Path) || !Path.EndsWith(Extension)
			|| Path.Contains(TEXT("/../")) || Path.RightChop(2).Contains(TEXT(":"))
			|| Path.Contains(TEXT(" /")) || Path.Contains(TEXT("./")))
		{
			Error = FString::Printf(TEXT("无效的地形文件路径或扩展名 %s"), *Path);
			return false;
		}
		if (!Root.IsEmpty())
		{
			if (!FPaths::IsUnderDirectory(Path, Root))
			{
				Error = TEXT("地形文件必须位于指定的交换目录。");
				return false;
			}
			for (FString Parent = Path; Parent.Len() >= Root.Len();)
			{
				if (IFileManager::Get().IsSymlink(*Parent))
				{
					Error = TEXT("地形文件路径不能包含符号链接。");
					return false;
				}
				const FString Next = FPaths::GetPath(Parent);
				if (Next.Len() >= Parent.Len())
				{
					break;
				}
				Parent = Next;
			}
		}
		return true;
	}

	bool FRequest::Parse(const TSharedRef<FJsonObject>& Options, bool bExport, FString& Error)
	{
		// 整套导出会在确定全部配套文件名后重新解析，避免旧路径和映射混入第二次校验。
		*this = FRequest{};
		Error.Reset();
		FString Root;
		if (Options->HasField(TEXT("allowedRoot")))
		{
			if (!Options->TryGetStringField(TEXT("allowedRoot"), Root) || Root.IsEmpty() || FPaths::IsRelative(Root))
			{
				Error = TEXT("无效的地形交换目录。");
				return false;
			}
			Root = FPaths::ConvertRelativePathToFull(Root);
			FPaths::NormalizeDirectoryName(Root);
		}
		TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
		if (Options->HasField(TEXT("manifest")))
		{
			if (!Options->TryGetStringField(TEXT("manifest"), Manifest) || Manifest.IsEmpty())
			{
				Error = TEXT("需要有效的 JSON 描述文件路径。");
				return false;
			}
			if (!Resolve(Manifest, Root, Root, TEXT(".json"), Error))
			{
				return false;
			}
			if (!bExport)
			{
				FString Json;
				const int64 Size = IFileManager::Get().FileSize(*Manifest);
				if (Size <= 0 || Size > 1024 * 1024 || !FFileHelper::LoadFileToString(Json, *Manifest)
					|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Data) || !Data)
				{
					Error = FString::Printf(TEXT("无法读取地形描述文件 %s（最多 1 MiB）。"), *Manifest);
					return false;
				}
			}
		}
		// 旧开关只在读取历史清单时识别。拒绝调用方继续使用已移除的接口，避免旧脚本看似成功却改变语义。
		if (Options->HasField(TEXT("bake")) || Options->HasField(TEXT("surfaces")) || Options->HasField(TEXT("surfaceVersion")))
		{
			Error = TEXT("请移除命令中的 bake、surfaces 或 surfaceVersion 参数，地表属性已随底色和权重自动更新。");
			return false;
		}
		// 显式参数优先于描述文件，避免修改共享描述才能重新导入其中一层。
		Data->Values.Append(Options->Values);
		auto String = [&](const TCHAR* Key, FString& Value)
		{
			return !Data->HasField(Key) || (Data->HasTypedField<EJson::String>(Key)
				&& Data->TryGetStringField(Key, Value) && !Value.IsEmpty());
		};
		auto Flag = [&](const TCHAR* Key, bool& Value)
		{
			return !Data->HasField(Key) || (Data->HasTypedField<EJson::Boolean>(Key) && Data->TryGetBoolField(Key, Value));
		};
		auto Number = [&](const TCHAR* Key, double& Value)
		{
			return !Data->HasField(Key) || (Data->HasTypedField<EJson::Number>(Key)
				&& Data->TryGetNumberField(Key, Value) && FMath::IsFinite(Value));
		};
		auto Integer = [&](const TCHAR* Key, int32& Value)
		{
			double Num = Value;
			if (!Number(Key, Num) || Num < 0 || Num > MAX_int32 || Num != int32(Num))
			{
				return false;
			}
			Value = int32(Num);
			return true;
		};
		FString Only;
		int32 SurfaceVersion = 0;
		bool bLegacyBake = true;
		bAutoRange = bExport && !Data->HasField(TEXT("minCm")) && !Data->HasField(TEXT("maxCm"));
		if (!String(TEXT("height"), Height) || !String(TEXT("indices"), Indices)
			|| !String(TEXT("surfaces"), LegacySurfaces) || !String(TEXT("mask0"), Mask0)
			|| !String(TEXT("mask1"), Mask1) || !String(TEXT("mask"), Mask) || !String(TEXT("only"), Only)
			|| !Integer(TEXT("width"), Width) || !Integer(TEXT("heightPixels"), HeightPixels)
			|| !Integer(TEXT("channel"), Channel) || Channel > 7 || !Number(TEXT("minCm"), MinCm)
			|| !Number(TEXT("maxCm"), MaxCm) || MinCm >= MaxCm || FMath::Abs(MinCm) > 1.e9 || FMath::Abs(MaxCm) > 1.e9
			|| !Flag(TEXT("flipY"), bFlipY) || !Flag(TEXT("flipX"), bFlipX) || !Flag(TEXT("bake"), bLegacyBake)
			|| !Integer(TEXT("surfaceVersion"), SurfaceVersion))
		{
			Error = TEXT("地形描述参数类型、通道或高程范围无效。要求 0～7 通道，minCm 小于 maxCm。");
			return false;
		}
		if (!bLegacyBake)
		{
			Error = TEXT("旧清单的 bake=false 会冻结玩法地表。请核对底色与权重，确认允许自动推导后删除该字段。");
			return false;
		}
		if (Data->HasField(TEXT("surfaceVersion")) && (SurfaceVersion != 2 || !LegacySurfaces.IsEmpty() || Indices.IsEmpty()))
		{
			Error = TEXT("完整地表快照需指定 surfaceVersion=2 和底色图 indices，不能混用旧状态图 surfaces。");
			return false;
		}
		if (!LegacySurfaces.IsEmpty() && Indices.IsEmpty())
		{
			Error = TEXT("旧版地表状态图缺少配套编号图。");
			return false;
		}
		bReplaceWeights = (Only.IsEmpty() || Only == TEXT("weights")) && (SurfaceVersion == 2 || !LegacySurfaces.IsEmpty());
		if (!Only.IsEmpty())
		{
			if (bExport || (Only != TEXT("height") && Only != TEXT("indices") && Only != TEXT("weights")))
			{
				Error = TEXT("仅导入支持 only，可选 height、indices 或 weights。");
				return false;
			}
			if (Only != TEXT("height")) { Height.Reset(); }
			// 旧版编号图存储的是派生编号，单独重导底色时也要配合状态图读取原底色。
			if (Only != TEXT("indices")) { Indices.Reset(); LegacySurfaces.Reset(); }
			if (Only != TEXT("weights")) { Mask.Reset(); Mask0.Reset(); Mask1.Reset(); }
		}
		if ((HasWeights() || bReplaceWeights) && Data->HasField(TEXT("slots")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
			if (!Data->TryGetArrayField(TEXT("slots"), Array) || Array->Num() != 8)
			{
				Error = TEXT("slots 必须包含八个本地地表编号。");
				return false;
			}
			for (const auto& Item : *Array)
			{
				double Value = 0;
				if (!Item || Item->Type != EJson::Number || !Item->TryGetNumber(Value)
					|| !FMath::IsFinite(Value) || Value < 0 || Value > 255 || Value != uint8(Value))
				{
					Error = TEXT("地表编号必须是 0～255 的整数。");
					return false;
				}
				Slots.Add(uint8(Value));
			}
		}
		if (Height.IsEmpty() && Indices.IsEmpty() && !HasWeights() && (!bExport || Manifest.IsEmpty()))
		{
			Error = TEXT("缺少选定的地形文件。");
			return false;
		}
		if (!Mask.IsEmpty() && !(Channel < 4 ? Mask0 : Mask1).IsEmpty())
		{
			Error = TEXT("请勿同时指定单层权重和包含该层的权重组。");
			return false;
		}
		const FString Base = Manifest.IsEmpty() ? Root : FPaths::GetPath(Manifest);
		return Resolve(Height, Base, Root, Height.EndsWith(TEXT(".r16")) ? TEXT(".r16") : TEXT(".png"), Error)
			&& Resolve(Indices, Base, Root, TEXT(".png"), Error) && Resolve(LegacySurfaces, Base, Root, TEXT(".png"), Error)
			&& Resolve(Mask0, Base, Root, TEXT(".png"), Error)
			&& Resolve(Mask1, Base, Root, TEXT(".png"), Error) && Resolve(Mask, Base, Root, TEXT(".png"), Error);
	}

	static bool ValidSize(int32 W, int32 H)
	{
		return W > 0 && H > 0 && W <= 16384 && H <= 16384 && int64(W) * H <= 16777216;
	}

	static ERawImageFormat::Type FormatFor(EPlane Plane)
	{
		if (Plane == EPlane::Scalar16) { return ERawImageFormat::G16; }
		return Plane == EPlane::Channels ? ERawImageFormat::BGRA8 : ERawImageFormat::G8;
	}

	bool FImageData::Load(const FString& Path, EPlane Plane, FString& Error)
	{
		const int64 Size = IFileManager::Get().FileSize(*Path);
		TArray64<uint8> Encoded;
		if (Size <= 0 || Size > 128 * 1024 * 1024 || !FFileHelper::LoadFileToArray(Encoded, *Path))
		{
			Error = FString::Printf(TEXT("无法读取图像 %s（最多 128 MiB）。"), *Path);
			return false;
		}
		if (Path.EndsWith(TEXT(".r16")))
		{
			if (ValidSize(W, H) && Encoded.Num() == int64(W) * H * 2)
			{
				Bytes = MoveTemp(Encoded);
				return true;
			}
			Error = TEXT("R16 文件大小应为 width × heightPixels × 2 字节。");
			return false;
		}

		// 限定原生 IHDR 颜色类型，拒绝把 RGB 自动补上的不透明 Alpha 当作第四层。
		// 先核对声明的尺寸和精度，再解压原始字节，禁止纹理导入管线做伽马或预乘。
		const uint8 Depth = Plane == EPlane::Scalar16 ? 16 : 8;
		const bool bColor = Plane == EPlane::Channels;
		auto& Codec = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		if (Encoded.Num() >= 33 && Encoded[24] == Depth && Encoded[25] == (bColor ? 6 : 0)
			&& Codec.DetectImageFormat(Encoded.GetData(), Encoded.Num()) == EImageFormat::PNG)
		{
			auto ReadBigEndian = [&](int32 I)
			{
				return int32(uint32(Encoded[I]) << 24 | uint32(Encoded[I+1]) << 16
					| uint32(Encoded[I+2]) << 8 | uint32(Encoded[I+3]));
			};
			W = ReadBigEndian(16);
			H = ReadBigEndian(20);
			FImage Image;
			if (ValidSize(W, H) && Codec.DecompressImage(Encoded.GetData(), Encoded.Num(), Image)
				&& Image.SizeX == W && Image.SizeY == H && Image.Format == FormatFor(Plane)
				&& Image.RawData.Num() == int64(W) * H * (bColor ? 4 : Depth / 8))
			{
				Bytes = MoveTemp(Image.RawData);
				return true;
			}
		}
		Error = FString::Printf(TEXT("图像 %s 需为 %d 位%s PNG，单边不超过 16384 且总像素不超过 16777216。"),
			*Path, int32(Depth), bColor ? TEXT("RGBA") : TEXT("灰度"));
		return false;
	}

	bool FImageData::Save(const FString& Path, EPlane Plane, FString& Error)
	{
		if (Path.EndsWith(TEXT(".r16")))
		{
			if (FFileHelper::SaveArrayToFile(Bytes, *Path)) { return true; }
		}
		else
		{
			auto& Codec = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
			TArray64<uint8> Encoded;
			if (ValidSize(W, H) && Codec.CompressImage(Encoded, EImageFormat::PNG,
				FImageView(Bytes.GetData(), W, H, FormatFor(Plane))))
			{
				if (!Encoded.IsEmpty() && FFileHelper::SaveArrayToFile(Encoded, *Path)) { return true; }
			}
		}
		Error = FString::Printf(TEXT("无法写出地形图像 %s，请检查路径、权限和尺寸。"), *Path);
		return false;
	}
}
