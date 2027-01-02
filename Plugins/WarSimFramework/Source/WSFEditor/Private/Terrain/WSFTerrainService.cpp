// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainService.h"

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFChecksum.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EditorModeManager.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Base64.h"
#include "Misc/ITransaction.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainIO.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFSurfaceBlend.h"
#include "Terrain/WSFTerrainStrokeChange.h"
#include "Terrain/WSFVegetationCommands.h"

namespace WSFTerrainEditor::Commands
{
	using FArgs = TSharedRef<FJsonObject>;

	/** 命令入口不接受截断整数或用字符串冒充数字，避免错误尺寸造成大面积裁剪。 */
	template<typename T>
	bool Number(const FArgs& Args, const TCHAR* Key, T& Target, bool bRequired = false)
	{
		if (!Args->HasField(Key))
		{
			return !bRequired;
		}
		double Value;
		return Args->HasTypedField<EJson::Number>(Key) && Args->TryGetNumberField(Key, Value)
			&& FMath::IsFinite(Value) && Args->TryGetNumberField(Key, Target) && FMath::IsFinite(double(Target))
			&& (!TIsIntegral<T>::Value || double(Target) == Value);
	}

	bool Flag(const FArgs& Args, const TCHAR* Key, bool& Target)
	{
		return !Args->HasField(Key) || (Args->HasTypedField<EJson::Boolean>(Key) && Args->TryGetBoolField(Key, Target));
	}

	/** 同一路径的共享配置也能在编辑器里原地修改。将地表名称和全部玩法输入纳入版本，
	 * 避免外部工具依据过期的地表含义修改逻辑格。映射只按标签文本排序，不依赖 TMap 的物理顺序。 */
	static void AppendSurfaceVersion(FWSFChecksum& Hash, const UWSFTerrainProfile& Profile)
	{
		const FString Name = Profile.DisplayName.ToString();
		Hash.AddInt32(Name.Len());
		Hash.AddBytes(*Name, SIZE_T(Name.Len()) * sizeof(TCHAR));
		Hash.AddTag(Profile.TerrainTag);
		TArray<FGameplayTag> Tags;
		Profile.TraversalCostByMoveType.GenerateKeyArray(Tags);
		Tags.Sort([](const FGameplayTag& A, const FGameplayTag& B)
		{
			return A.GetTagName().LexicalLess(B.GetTagName());
		});
		Hash.AddInt32(Tags.Num());
		for (const auto& Tag : Tags)
		{
			Hash.AddTag(Tag);
			Hash.AddFloat(Profile.TraversalCostByMoveType.FindChecked(Tag));
		}
		Hash.AddFloat(Profile.MaxClimbScale);
		Hash.AddFloat(Profile.MeleeDefenseMultiplier);
		Hash.AddFloat(Profile.RangedEvasionBonus);
		Hash.AddFloat(Profile.CavalryChargeMomentumMultiplier);
		Hash.AddBool(Profile.bBlocksDirectProjectiles);
		Hash.AddBool(Profile.bFlammable);
		Hash.AddInt32(Profile.DefaultFuelTicks);
	}

	/** 版本用于本次编辑乐观并发检查，包含视觉输入，但与战局指纹完全独立。 */
	FString Revision(const UWSFBattleFieldAsset& Asset)
	{
		FWSFChecksum Hash;
		Asset.Field.AppendChecksum(Hash);
		// 主编号相同的格子可能露出不同的底色，版本只跟随实际数据。
		for (const auto& Cell : Asset.Field.Cells)
		{
			Hash.AddUInt8(Cell.VisualBase());
		}
		Hash.AddStringCaseInsensitive(GetPathNameSafe(Asset.PaletteLibrary.Get()));
		Hash.AddStringCaseInsensitive(GetPathNameSafe(Asset.ResolveGroundMaterial()));
		// 使用与视口相同的绘制通道顺序，库重排不影响版本。地表外观资产即使路径不变，
		// 换贴图或调整平铺尺寸也会改变下一笔的显示，必须让旧版本的写请求失效。
		for (const auto& Layer : Asset.ResolveGroundLayerMaterials())
		{
			Hash.AddStringCaseInsensitive(GetPathNameSafe(Layer.BaseColorMap.Get()));
			Hash.AddStringCaseInsensitive(GetPathNameSafe(Layer.NormalMap.Get()));
			Hash.AddStringCaseInsensitive(GetPathNameSafe(Layer.ORMMap.Get()));
			Hash.AddFloat(Layer.TileSizeCm);
		}
		TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
		TArray<FLinearColor> Colors;
		FString Error;
		Asset.ResolveSurfaces(Profiles, Colors, Error);
		for (FName Id : Asset.PaletteIds) { Hash.AddName(Id); }
		for (const auto& Profile : Profiles)
		{
			Hash.AddStringCaseInsensitive(GetPathNameSafe(Profile.Get()));
			if (IsValid(Profile.Get())) { AppendSurfaceVersion(Hash, *Profile); }
		}
		auto Blob = [&Hash](const auto& Bytes)
		{
			Hash.AddInt32(Bytes.Num());
			if (Bytes.Num())
			{
				Hash.AddBytes(Bytes.GetData(), SIZE_T(Bytes.Num()) * Bytes.GetTypeSize());
			}
		};
		Blob(Colors);
		const auto& L = Asset.Layers;
		Hash.AddInt32(L.DetailWidth);
		Hash.AddInt32(L.DetailHeight);
		Hash.AddInt32(L.MaskWidth);
		Hash.AddInt32(L.MaskHeight);
		Hash.AddInt32(L.RenderScale);
		Hash.AddBool(L.bChunked);
		Hash.AddFloat(L.LodDistanceCm);
		Hash.AddFloat(L.DetailLimitCm);
		Blob(L.LayerSlots);
		Blob(L.Weights0);
		Blob(L.Weights1);
		Blob(L.DetailCm);
		Plants::AppendVersion(Asset.Vegetation, Hash);
		return FString::Printf(TEXT("%016llx"), static_cast<unsigned long long>(Hash.Finalize()));
	}

	void Describe(const UWSFBattleFieldAsset& Asset, FJsonObject& Out, const FString& VegetationWarning)
	{
		const auto& F = Asset.Field;
		Out.SetStringField(TEXT("objectPath"), Asset.GetPathName());
		Out.SetStringField(TEXT("revision"), Revision(Asset));
		Out.SetBoolField(TEXT("dirty"), Asset.GetPackage()->IsDirty());
		Out.SetNumberField(TEXT("width"), F.GridWidth);
		Out.SetNumberField(TEXT("height"), F.GridHeight);
		Out.SetNumberField(TEXT("cellCm"), F.CellSize);
		Out.SetNumberField(TEXT("originX"), F.Origin2D.X);
		Out.SetNumberField(TEXT("originY"), F.Origin2D.Y);
		const auto& L = Asset.Layers;
		Out.SetNumberField(TEXT("maskWidth"), L.MaskWidth);
		Out.SetNumberField(TEXT("maskHeight"), L.MaskHeight);
		// 旧数据可能保留手动倍率和视距，仅报告实际近景上限，避免误导外部客户端。
		Out.SetNumberField(TEXT("renderScale"), 2);
		Out.SetBoolField(TEXT("autoLod"), true);
		Out.SetBoolField(TEXT("hasLegacyDetail"), !L.DetailCm.IsEmpty());
		if (!L.DetailCm.IsEmpty())
		{
			Out.SetNumberField(TEXT("detailWidth"), L.DetailWidth);
			Out.SetNumberField(TEXT("detailHeight"), L.DetailHeight);
		}
		else
		{
			Out.RemoveField(TEXT("detailWidth"));
			Out.RemoveField(TEXT("detailHeight"));
		}
		float Minimum = MAX_flt;
		float Maximum = -MAX_flt;
		for (const auto& Cell : F.Cells)
		{
			Minimum = FMath::Min(Minimum, Cell.BaseHeight);
			Maximum = FMath::Max(Maximum, Cell.BaseHeight);
		}
		Out.SetNumberField(TEXT("minCm"), Minimum);
		Out.SetNumberField(TEXT("maxCm"), Maximum);
		TArray<TObjectPtr<UWSFTerrainProfile>> Resolved;
		TArray<FLinearColor> Colors;
		FString Error;
		Asset.ResolveSurfaces(Resolved, Colors, Error);
		TArray<TSharedPtr<FJsonValue>> Profiles;
		for (const auto& Profile : Resolved)
		{
			Profiles.Add(MakeShared<FJsonValueString>(Profile->DisplayName.ToString()));
		}
		Out.SetArrayField(TEXT("palette"), MoveTemp(Profiles));
		TArray<TSharedPtr<FJsonValue>> Slots;
		for (int32 Channel = 0; Channel < 8; ++Channel)
		{
			Slots.Add(MakeShared<FJsonValueNumber>(L.Slot(Channel)));
		}
		Out.SetArrayField(TEXT("slots"), MoveTemp(Slots));
		if (VegetationWarning.IsEmpty())
		{
			Out.RemoveField(TEXT("vegetationWarning"));
			Plants::Describe(Asset.Vegetation, Out);
		}
		else
		{
			// 损坏的库可能有空类型或错误长度的密度数组。版本仍覆盖原始数据，不尝试解释植被。
			Out.RemoveField(TEXT("vegetation"));
			Out.RemoveField(TEXT("vegetationLibrary"));
			Out.RemoveField(TEXT("vegetationSeed"));
			Out.SetStringField(TEXT("vegetationWarning"), VegetationWarning);
		}
	}

	/** 纯 CPU 制图预览。沿正 Y 向上绘制，可在无视口的编辑器自动化中返回图像。 */
	void Preview(const UWSFBattleFieldAsset& Asset, FJsonObject& Out, bool bVegetation)
	{
		const auto& F = Asset.Field;
		const float Scale = FMath::Min(4.f, 768.f / FMath::Max(F.GridWidth, F.GridHeight));
		const int32 W = FMath::Max(1, FMath::RoundToInt(F.GridWidth * Scale));
		const int32 H = FMath::Max(1, FMath::RoundToInt(F.GridHeight * Scale));
		const auto& L = Asset.Layers;
		TArray<FColor> Pixels;
		Pixels.Reserve(W * H);
		TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
		TArray<FLinearColor> Colors;
		FString Error;
		Asset.ResolveSurfaces(Profiles, Colors, Error);
		auto BaseColor = [&Colors](int32 Index)
		{
			return Colors.IsValidIndex(Index) && Colors[Index].A >= 0.f ? Colors[Index] : FLinearColor(0.42f, 0.42f, 0.42f);
		};
		for (int32 Y = H - 1; Y >= 0; --Y)
		{
			for (int32 X = 0; X < W; ++X)
			{
				const float U = (X + .5f) / W, V = (Y + .5f) / H;
				const int32 Col = FMath::Min(F.GridWidth - 1, int32(U * F.GridWidth));
				const int32 Row = FMath::Min(F.GridHeight - 1, int32(V * F.GridHeight));
				const auto& Cell = F.GetCell(Col, Row);
				float Weights[8] = {};
				L.SampleWeights(U, V, Weights);
				float Total = 0.f;
				FLinearColor Color = FLinearColor::Black;
				for (int32 Channel = 0; Channel < 8; ++Channel)
				{
					if (Weights[Channel] > 0.f)
					{
						Color += BaseColor(L.Slot(Channel)) * Weights[Channel];
						Total += Weights[Channel];
					}
				}
				Color = Total > 1.f ? Color / Total : Color + BaseColor(Cell.VisualBase()) * (1.f - Total);
				const float Slope = (F.GetCell(FMath::Max(0, Col - 1), Row).BaseHeight
					- F.GetCell(Col, FMath::Min(F.GridHeight - 1, Row + 1)).BaseHeight) / F.CellSize;
				Color *= FMath::Clamp(.95f + Slope * .55f, .38f, 1.6f);
				Color.A = 1.f;
				Pixels.Add(Color.ToFColorSRGB());
			}
		}
		if (bVegetation) { Plants::Overlay(Asset, Pixels, W, H, Out); }
		TArray64<uint8> Bytes;
		FImageUtils::PNGCompressImageArray(W, H, Pixels, Bytes);
		Out.SetStringField(TEXT("png"), FBase64::Encode(Bytes.GetData(), uint32(Bytes.Num())));
	}

	bool Edit(UWSFBattleFieldAsset& Draft, const FString& Op, const FArgs& Args, FString& Error,
		const UWSFTerrainEdMode* Mode, WSFTerrainEditor::FStrokeChange* Stroke = nullptr)
	{
		if (Op == TEXT("vegetation_setup"))
		{
			return Plants::Configure(Draft, *Args, Error);
		}
		if (Op == TEXT("vegetation_clear"))
		{
			FName Id;
			if (!Plants::Select(Draft.Vegetation, *Args, Id, Error)) { return false; }
			if (Mode && Mode->LockedPlants.Contains(Id))
			{
				Error = TEXT("请先在植被页解锁当前层");
				return false;
			}
			if (!Draft.Vegetation.Layers.RemoveAll([Id](const FWSFVegetationLayer& Layer) { return Layer.TypeId == Id; }))
			{
				Error = TEXT("该植被类型还没有密度层");
				return false;
			}
			return true;
		}
		if (Op == TEXT("import"))
		{
			return ImportTerrain(Draft, Args, Error);
		}
		if (Op == TEXT("apply_palette"))
		{
			FString Path;
			if (Args->TryGetStringField(TEXT("palette"), Path) && FPackageName::IsValidObjectPath(Path))
			{
				auto* Library = LoadObject<UWSFTerrainPalette>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_NoRedirects);
				if (Library && Library->GetPathName() == Path)
				{
					return Draft.ApplyPalette(Library, Error);
				}
			}
			Error = TEXT("找不到指定的共享地表库");
			return false;
		}
		const auto& F = Draft.Field;
		if (Op == TEXT("resize"))
		{
			FFieldSize Size{F.GridWidth, F.GridHeight, F.CellSize};
			if (Number(Args, TEXT("width"), Size.Width) && Number(Args, TEXT("height"), Size.Height)
				&& Number(Args, TEXT("cellCm"), Size.CellSize) && Size.Validate(Error) && ResizeField(Draft, Size, false))
			{
				return true;
			}
			if (Error.IsEmpty()) { Error = TEXT("尺寸无效、未变化或超出预算"); }
			return false;
		}

		WSFTerrainBrush::FSettings Settings;
		if (Op == TEXT("vegetation"))
		{
			Settings.Tool = WSFTerrainBrush::ETool::Vegetation;
			if (!Plants::Select(Draft.Vegetation, *Args, Settings.VegetationId, Error)) { return false; }
			if (Mode && Mode->LockedPlants.Contains(Settings.VegetationId))
			{
				Error = TEXT("请先在植被页解锁当前层");
				return false;
			}
		}
		else if (Op == TEXT("paint"))
		{
			Settings.Tool = WSFTerrainBrush::ETool::Paint;
			if (Mode) { Settings.LockedSurfaces = Mode->LockedSurfaces; }
			if (Args->HasField(TEXT("weights")))
			{
				Error = TEXT("paint 已自动推导地表，请移除 weights 参数");
				return false;
			}
		}
		else if (Op == TEXT("flatten")) { Settings.Tool = WSFTerrainBrush::ETool::Flatten; }
		else if (Op == TEXT("smooth")) { Settings.Tool = WSFTerrainBrush::ETool::Smooth; }
		else if (Op != TEXT("sculpt"))
		{
			Error = TEXT("不支持的编辑操作 ") + Op;
			return false;
		}
		FVector2f Center = FVector2f::ZeroVector;
		bool bLower = false;
		float Height = 0;
		if (Number(Args, TEXT("x"), Center.X, true) && Number(Args, TEXT("y"), Center.Y, true)
			&& Number(Args, TEXT("radiusCm"), Settings.Radius, true) && Number(Args, TEXT("strength"), Settings.Strength)
			&& Number(Args, TEXT("falloff"), Settings.Falloff) && Flag(Args, TEXT("lower"), bLower)
			&& Number(Args, TEXT("slot"), Settings.PaletteIndex, Op == TEXT("paint"))
			&& Flag(Args, TEXT("erase"), Settings.bErase) && Flag(Args, TEXT("smooth"), Settings.bSmooth)
			&& Number(Args, TEXT("density"), Settings.VegetationDensity)
			&& Settings.VegetationDensity >= 0.f && Settings.VegetationDensity <= 1.f
			&& Number(Args, TEXT("targetCm"), Height, Op == TEXT("flatten")))
		{
			if ((Settings.bErase && Settings.bSmooth) || ((Settings.bErase || Settings.bSmooth)
				&& !(Op == TEXT("vegetation") || Op == TEXT("paint"))))
			{
				Error = TEXT("擦除和平滑互斥，且只适用于视觉权重或植被密度");
				return false;
			}
			if (Settings.LockedSurfaces.Contains(Settings.PaletteIndex))
			{
				Error = TEXT("请先在绘制页解锁当前层");
				return false;
			}
			FIntRect Dirty;
			if (WSFTerrainBrush::Apply(Draft, Settings, Center, bLower, Height, Dirty, nullptr, Stroke))
			{
				return true;
			}
		}
		if (Op == TEXT("paint") && !Settings.bErase && !Settings.bSmooth
			&& Draft.Palette.IsValidIndex(Settings.PaletteIndex) && !WSFTerrainBrush::CanPaintSurface(Draft, Settings.PaletteIndex))
		{
			Error = TEXT("没有空闲绘制层，请先擦空一个不再使用的图层");
			return false;
		}
		Error = Op == TEXT("paint") ? TEXT("请检查地表、笔刷参数及覆盖范围，权重没有变化")
			: TEXT("笔刷参数无效、未覆盖格心或没有变化");
		return false;
	}
}

bool WSFTerrainEditor::ExecuteTerrainCommand(UWSFBattleFieldAsset& Asset, const FString& Command,
	const TSharedRef<FJsonObject>& Options, FString& Error, FJsonObject* Result, const TArray<FName>* FirstPaletteIds)
{
	using namespace Commands;
	Error.Reset();
	if (FirstPaletteIds && (Command != TEXT("apply_palette") || Asset.PaletteLibrary || !Asset.PaletteIds.IsEmpty()
		|| FirstPaletteIds->IsEmpty() || FirstPaletteIds->Num() > 256))
	{
		Error = TEXT("仅首次绑定共享地表库允许指定编号顺序。请重新选择地表库。");
		return false;
	}
	if (!IsInGameThread() || !GEditor || GEditor->PlayWorld || GEditor->IsTransactionActive() || GIsTransacting || IsGarbageCollecting())
	{
		Error = TEXT("编辑器事务、PIE 或垃圾回收期间暂不可调用地形服务");
		return false;
	}
	if (Options->HasField(TEXT("revision")))
	{
		FString Expected;
		if (!Options->TryGetStringField(TEXT("revision"), Expected) || Revision(Asset) != Expected)
		{
			Error = TEXT("场地版本已经改变，请重新读取后再提交");
			return false;
		}
	}
	FString VegetationWarning;
	if (!Asset.ValidateField(Error))
	{
		// 允许旧图先查版本、迁移原数据或单独备份高度。导出种类由图像服务解析后严格限制。
		// 其余操作一律保留完整校验，尤其不能读取损坏的密度、覆盖原图或保存未修复的关卡。
		if (Command != TEXT("describe") && Command != TEXT("export")) { return false; }
		VegetationWarning = Error;
		if (!Asset.ValidateGround(Error)) { return false; }
	}
	// 锁只属于当前关卡的编辑会话。批处理的草稿和原图共用这份锁，导入与替换整图仍按各自的确认流程处理。
	const auto* Mode = Cast<UWSFTerrainEdMode>(GLevelEditorModeTools().GetActiveScriptableMode(UWSFTerrainEdMode::ModeId));
	if (Mode && Mode->GetField() != &Asset) { Mode = nullptr; }
	const TCHAR* Context = TEXT("WSFTerrainCommand");
	if (Command == TEXT("undo"))
	{
		const auto Last = GEditor->Trans->GetUndoContext();
		if (Last.Context != Context || Last.PrimaryObject != &Asset || !GEditor->UndoTransaction())
		{
			Error = TEXT("撤销栈顶不是该场地的编辑服务操作，已保留其他编辑");
			return false;
		}
	}
	else if (Command == TEXT("export"))
	{
		if (!ExportTerrain(Asset, Options, Error)) { return false; }
	}
	else if (Command == TEXT("sample"))
	{
		FVector2f P = FVector2f::ZeroVector;
		const auto& F = Asset.Field;
		if (!Number(Options, TEXT("x"), P.X, true) || !Number(Options, TEXT("y"), P.Y, true)
			|| P.X < F.Origin2D.X || P.Y < F.Origin2D.Y
			|| P.X >= F.Origin2D.X + F.GridWidth * F.CellSize || P.Y >= F.Origin2D.Y + F.GridHeight * F.CellSize
			|| !F.IsValidCell(F.WorldToCell(P)))
		{
			Error = TEXT("请提供场地内的世界厘米坐标 x、y");
			return false;
		}
		if (Result)
		{
			const auto Cell = F.WorldToCell(P);
			Result->SetNumberField(TEXT("col"), Cell.X);
			Result->SetNumberField(TEXT("row"), Cell.Y);
			Result->SetNumberField(TEXT("heightCm"), F.SampleGroundHeight(P));
			const auto Recipe = Asset.Layers.SurfaceAt(F, F.GetCellIndex(Cell));
			Result->SetNumberField(TEXT("slot"), Recipe.Slots[0]);
			Result->SetNumberField(TEXT("baseSlot"), F.GetCell(Cell).VisualBase());
			auto DescribeMix = [](const FWSFSurfaceRecipe& Values)
			{
				TArray<TSharedPtr<FJsonValue>> Components;
				for (int32 I = 0; I < Values.Count; ++I)
				{
					auto Item = MakeShared<FJsonObject>();
					Item->SetNumberField(TEXT("slot"), Values.Slots[I]);
					Item->SetNumberField(TEXT("weight"), double(Values.Weights[I]) / 255.);
					Components.Add(MakeShared<FJsonValueObject>(Item));
				}
				return Components;
			};
			Result->SetArrayField(TEXT("surfaceMix"), DescribeMix(Recipe));
			TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
			TArray<FLinearColor> Colors;
			if (!Asset.ResolveSurfaces(Profiles, Colors, Error)) { return false; }
			const auto Mixed = WSFSurfaceBlend::Resolve(Recipe, Profiles);
			Result->SetNumberField(TEXT("defense"), Mixed.Defense);
			Result->SetNumberField(TEXT("evasion"), Mixed.Evasion);
			Result->SetNumberField(TEXT("charge"), Mixed.Charge);
			Result->SetNumberField(TEXT("fuelTicks"), Mixed.FuelTicks);
			Result->SetBoolField(TEXT("flammable"), Mixed.bFlammable);
			Result->SetBoolField(TEXT("blocksDirectProjectiles"), Mixed.bBlocksDirectProjectiles);
			TArray<float> Costs;
			for (const auto& Profile : Profiles) { Costs.Add(Profile ? Profile->MaxClimbScale : 1.f); }
			Result->SetNumberField(TEXT("climb"), WSFSurfaceBlend::Climb(Recipe, Costs));
			auto Travel = MakeShared<FJsonObject>();
			// 只列出实际配置的移动标签，其他标签采用通行配置的默认值。
			TArray<FGameplayTag> Tags;
			for (const auto& Profile : Profiles)
			{
				if (!Profile) { continue; }
				for (const auto& Pair : Profile->TraversalCostByMoveType)
				{
					if (Pair.Key.IsValid()) { Tags.AddUnique(Pair.Key); }
				}
			}
			Tags.Sort([](const FGameplayTag& A, const FGameplayTag& B) { return A.GetTagName().LexicalLess(B.GetTagName()); });
			Result->SetNumberField(TEXT("defaultTraversalCost"), 1.);
			for (const FGameplayTag& Tag : Tags)
			{
				Costs.Reset();
				for (const auto& Profile : Profiles) { Costs.Add(Profile ? Profile->GetTraversalCostForMoveType(Tag) : 1.f); }
				Travel->SetNumberField(Tag.ToString(), WSFSurfaceBlend::Traversal(Recipe, Costs));
			}
			Result->SetObjectField(TEXT("traversalCosts"), Travel);
			Plants::Sample(Asset.Vegetation, F.GetCellIndex(Cell.X, Cell.Y), *Result);
			float Values[8] = {};
			Asset.Layers.SampleWeights((P.X - F.Origin2D.X) / (F.GridWidth * F.CellSize),
				(P.Y - F.Origin2D.Y) / (F.GridHeight * F.CellSize), Values);
			TArray<TSharedPtr<FJsonValue>> Weights;
			for (float Value : Values) { Weights.Add(MakeShared<FJsonValueNumber>(Value)); }
			Result->SetArrayField(TEXT("weights"), MoveTemp(Weights));
			const float R = F.CellSize * .5f;
			const float Dx = F.SampleGroundHeight(P + FVector2f(R, 0)) - F.SampleGroundHeight(P - FVector2f(R, 0));
			const float Dy = F.SampleGroundHeight(P + FVector2f(0, R)) - F.SampleGroundHeight(P - FVector2f(0, R));
			Result->SetNumberField(TEXT("slopeDegrees"), FMath::RadiansToDegrees(FMath::Atan2(FVector2f(Dx, Dy).Size(), F.CellSize)));
		}
	}
	else if (Command == TEXT("preview"))
	{
		bool bVegetation = true;
		if (!Flag(Options, TEXT("vegetation"), bVegetation)) { Error = TEXT("vegetation 应为布尔值"); return false; }
		if (Result) { Preview(Asset, *Result, bVegetation); }
	}
	else if (Command == TEXT("sculpt") || Command == TEXT("flatten") || Command == TEXT("smooth")
		|| Command == TEXT("paint") || Command == TEXT("vegetation"))
	{
		// 单笔只可能改变高度、通行编号、权重或密度。沿用视口的按块撤销，
		// 不为几十个格子的修改深拷贝整张底图。批处理和改尺寸仍在隔离草稿上原子执行。
		Asset.SetFlags(RF_Transactional);
		FScopedTransaction Transaction(Context, NSLOCTEXT("WSFEditor", "TerrainSingleStroke", "地形服务笔画"), &Asset);
		if (!Transaction.IsOutstanding() || !GUndo)
		{
			Error = TEXT("无法启动地形笔画撤销事务");
			return false;
		}
		auto Stroke = MakeUnique<FStrokeChange>(Asset);
		if (!Edit(Asset, Command, Options, Error, Mode, Stroke.Get()) || !Asset.ValidateField(Error))
		{
			Stroke->Revert(&Asset);
			Transaction.Cancel();
			return false;
		}
		GUndo->StoreUndo(&Asset, MoveTemp(Stroke));
		Asset.MarkPackageDirty();
		Asset.PostEditChange();
	}
	else if (Command != TEXT("describe") && Command != TEXT("validate"))
	{
		// 不能 DuplicateObject。新建平地的内嵌地表配置应继续归属于原资产；仅复制可变数组，保留对象引用。
		TStrongObjectPtr<UWSFBattleFieldAsset> Draft(NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transient));
		Draft->Field = Asset.Field;
		Draft->Layers = Asset.Layers;
		Draft->Vegetation = Asset.Vegetation;
		Draft->GroundMaterial = Asset.GroundMaterial;
		Draft->Palette = Asset.Palette;
		// 用户在确认窗口交换的是槽位与标识的对应关系，禁止迁移格号和权重像素。
		Draft->PaletteIds = FirstPaletteIds ? *FirstPaletteIds : Asset.PaletteIds;
		Draft->PaletteColors = Asset.PaletteColors;
		Draft->PaletteLibrary = Asset.PaletteLibrary;
		if (Command == TEXT("batch"))
		{
			const TArray<TSharedPtr<FJsonValue>>* Steps = nullptr;
			if (!Options->TryGetArrayField(TEXT("steps"), Steps) || Steps->IsEmpty() || Steps->Num() > 128)
			{
				Error = TEXT("批量编辑需要 1～128 个 steps");
				return false;
			}
			for (int32 I = 0; I < Steps->Num(); ++I)
			{
				const TSharedPtr<FJsonObject>* Step = nullptr;
				FString Op;
				if (!(*Steps)[I]->TryGetObject(Step) || !(*Step)->TryGetStringField(TEXT("op"), Op)
					|| !Edit(*Draft, Op, Step->ToSharedRef(), Error, Mode) || !Draft->ValidateField(Error))
				{
					Error = FString::Printf(TEXT("第 %d 步无效，整批取消。%s"), I + 1, *Error);
					return false;
				}
			}
		}
		else if (!Edit(*Draft, Command, Options, Error, Mode) || !Draft->ValidateField(Error))
		{
			return false;
		}
		// 仅新创建的内嵌库需要转移所有权。外部共享库与原场地的内嵌对象始终保留引用。
		if (auto* Library = Draft->Vegetation.Library.Get(); Library && Library->GetOuter() == Draft.Get())
		{
			Draft->Vegetation.Library = WSFVegetation::CreateDefaultLibrary(&Asset);
			if (!Draft->Vegetation.Library) { Error = TEXT("无法在场地中保存默认植被库"); return false; }
		}
		Asset.SetFlags(RF_Transactional);
		const FScopedTransaction Transaction(Context, NSLOCTEXT("WSFEditor", "TerrainCommand", "地形编辑服务"), &Asset);
		Asset.Modify();
		Asset.Field = MoveTemp(Draft->Field);
		Asset.Layers = MoveTemp(Draft->Layers);
		Asset.Vegetation = MoveTemp(Draft->Vegetation);
		Asset.Palette = MoveTemp(Draft->Palette);
		Asset.PaletteIds = MoveTemp(Draft->PaletteIds);
		Asset.PaletteColors = MoveTemp(Draft->PaletteColors);
		Asset.GroundMaterial = Draft->GroundMaterial;
		Asset.PaletteLibrary = Draft->PaletteLibrary;
		Asset.PostEditChange();
	}
	if (Result) { Describe(Asset, *Result, VegetationWarning); }
	return true;
}
