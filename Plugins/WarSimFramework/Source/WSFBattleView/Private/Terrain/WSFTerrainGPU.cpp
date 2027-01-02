// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainGPU.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "Misc/App.h"
#include "PixelFormat.h"
#include "PixelShaderUtils.h"
#include "RHICommandList.h"
#include "RHIStaticStates.h"
#include "RenderingThread.h"
#include "ShaderParameterStruct.h"
#include "Terrain/WSFTerrainRenderData.h"
#include "Terrain/WSFTerrainVertexFactory.h"

/** 整步用像素着色器覆盖原值，追步用相同的读写路径按进度更新历史。 */
class FWSFTerrainColorHistoryPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FWSFTerrainColorHistoryPS);
	SHADER_USE_PARAMETER_STRUCT(FWSFTerrainColorHistoryPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_TEXTURE(Texture2D, TargetColors)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(FWSFTerrainColorHistoryPS, "/Plugin/WarSimFramework/Private/WSFTerrainColorHistory.usf",
	"BlendHistoryPS", SF_Pixel);

namespace WSFTerrainGPU
{
	bool IsSupported(FIntPoint Size, FIntPoint Detail)
	{
		if (!GIsRHIInitialized || GUsingNullRHI || !FApp::CanEverRender()
			|| GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || !GPixelFormats[PF_R32_FLOAT].Supported) { return false; }
		return Size.X > 0 && Size.Y > 0 && FMath::Max(Size.GetMax(), Detail.GetMax()) <= int32(GetMax2DTextureDimension());
	}

	FResource Create(FIntPoint Size, bool bFineColors, FIntPoint Detail, float Limit)
	{
		if (!IsSupported(Size, Detail)) { return nullptr; }
		// 非对齐的视觉权重按半格保留，普通地面只需一张格心颜色图。尺寸超限时仍可按格心显示。
		const int32 Scale = bFineColors && 2 * Size.GetMax() + 1 <= int32(GetMax2DTextureDimension()) ? 2 : 1;
		return MakeShared<FWSFTerrainHeightResource, ESPMode::ThreadSafe>(Size, Scale, Detail, Limit);
	}

	/** 首次按完整范围创建，后续只提交精确矩形。上传和后续绑定由同一渲染命令队列保序。 */
	template<typename T>
	static void Write(FRHICommandListImmediate& Cmd, FTextureRHIRef& Target, const TCHAR* Name,
		FIntPoint Size, EPixelFormat Format, FIntRect Rect, const TArray<T>& Values)
	{
		check(Rect.Min.X >= 0 && Rect.Min.Y >= 0 && Rect.Max.X <= Size.X && Rect.Max.Y <= Size.Y);
		check(Values.Num() && Values.Num() == Rect.Width() * Rect.Height());
		if (!Target)
		{
			check(Rect.Min == FIntPoint::ZeroValue && Rect.Max == Size);
			const auto Desc = FRHITextureCreateDesc::Create2D(Name, Size, Format)
				.SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::SRVMask);
			Target = Cmd.CreateTexture(Desc);
		}
		const FUpdateTextureRegion2D Region(Rect.Min.X, Rect.Min.Y, 0, 0, Rect.Width(), Rect.Height());
		Cmd.UpdateTexture2D(Target, 0, Region, Rect.Width() * sizeof(T), reinterpret_cast<const uint8*>(Values.GetData()));
	}

	void Upload(const FResource& Resource, FIntRect Rect, TArray<float>&& HeightCm, TArray<uint8>&& Wet)
	{
		ENQUEUE_RENDER_COMMAND(WSFUploadTerrainHeight)(
			[Resource, Rect, Data = MoveTemp(HeightCm), Water = MoveTemp(Wet)](FRHICommandListImmediate& Cmd)
		{
			WSFTerrainMetrics::FScope Timer(WSFTerrainMetrics::EWork::Upload);
			auto& R = *Resource;
			Write(Cmd, R.Heights, TEXT("WSF.Terrain.Height"), R.Size, PF_R32_FLOAT, Rect, Data);
			if (Water.Num()) { Write(Cmd, R.Wet, TEXT("WSF.Terrain.Wet"), R.Size, PF_G8, Rect, Water); }
			R.Memory.SetHeight(uint64(R.Size.X) * R.Size.Y * (R.Wet ? 5 : 4) + uint64(R.DetailSize.X) * R.DetailSize.Y * 4);
		});
	}

	void UploadColors(const FResource& Resource, FIntRect Rect, TArray<FColor>&& Colors)
	{
		ENQUEUE_RENDER_COMMAND(WSFUploadTerrainColor)(
			[Resource, Rect, Data = MoveTemp(Colors)](FRHICommandListImmediate& Cmd)
		{
			WSFTerrainMetrics::FScope Timer(WSFTerrainMetrics::EWork::Upload);
			auto& R = *Resource;
			Write(Cmd, R.Colors, TEXT("WSF.Terrain.Color"), R.ColorSize, PF_B8G8R8A8, Rect, Data);
			if (R.PreviousColors)
			{
				// 合并到一个 GPU 同步区，半格纹理的相邻矩形可能重叠，追步时不可重复混色。
				if (R.PendingColors.IsEmpty()) { R.PendingColors = Rect; }
				else { R.PendingColors.Union(Rect); }
			}
			R.Memory.SetColor(uint64(R.ColorSize.X) * R.ColorSize.Y * sizeof(FColor) * (R.PreviousColors ? 2 : 1));
		});
	}

	void BeginColorBlend(const FResource& Resource, float PreviousAlpha)
	{
		ENQUEUE_RENDER_COMMAND(WSFBeginTerrainColorBlend)(
			[Resource, PreviousAlpha](FRHICommandListImmediate& Cmd)
		{
			WSFTerrainMetrics::FScope Timer(WSFTerrainMetrics::EWork::Upload);
			auto& R = *Resource;
			const bool bFirst = !R.PreviousColors;
			if (bFirst)
			{
				const auto Desc = FRHITextureCreateDesc::Create2D(TEXT("WSF.Terrain.PreviousColor"), R.ColorSize, PF_B8G8R8A8)
					.SetFlags(ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable)
					.SetInitialState(ERHIAccess::SRVMask);
				R.PreviousColors = Cmd.CreateTexture(Desc);
				R.PendingColors = FIntRect(FIntPoint::ZeroValue, R.ColorSize);
			}
			const FIntRect Rect = R.PendingColors;
			const bool bReplace = bFirst || PreviousAlpha >= 1.f;
			if (Rect.IsEmpty() || (!bReplace && PreviousAlpha <= 0.f)) { return; }
			// 旧色必须在下一次 UpdateTexture2D 覆盖之前完成采样。用图形管线的纹理读取和颜色输出建立依赖，
			// 避免 D3D12 连续纹理拷贝在同一上传批次中取到新目标，不插入游戏线程或 GPU 等待。
			auto* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
			const auto Shader = ShaderMap->GetShader<FWSFTerrainColorHistoryPS>();
			FWSFTerrainColorHistoryPS::FParameters Params;
			Params.TargetColors = R.Colors;
			Cmd.Transition(FRHITransitionInfo(R.PreviousColors, ERHIAccess::SRVMask, ERHIAccess::RTV));
			const FRHIRenderPassInfo Pass(R.PreviousColors, bFirst ? ERenderTargetActions::DontLoad_Store : ERenderTargetActions::Load_Store);
			Cmd.BeginRenderPass(Pass, TEXT("WSF.Terrain.BlendSoilHistory"));
			if (!bReplace) { Cmd.SetBlendFactor(FLinearColor(PreviousAlpha, PreviousAlpha, PreviousAlpha, PreviousAlpha)); }
			FPixelShaderUtils::DrawFullscreenPixelShader(Cmd, ShaderMap, Shader, Params, Rect,
				bReplace ? TStaticBlendState<>::GetRHI()
					: TStaticBlendState<CW_RGBA, BO_Add, BF_ConstantBlendFactor, BF_InverseConstantBlendFactor,
						BO_Add, BF_ConstantBlendFactor, BF_InverseConstantBlendFactor>::GetRHI());
			if (!bReplace) { Cmd.SetBlendFactor(FLinearColor::White); }
			Cmd.EndRenderPass();
			Cmd.Transition(FRHITransitionInfo(R.PreviousColors, ERHIAccess::RTV, ERHIAccess::SRVMask));
			// 未完成的过渡保留旧同步区，直至它和本步的新目标完全一致。
			if (bReplace)
			{
				R.PendingColors = FIntRect(0, 0, 0, 0);
			}
		});
	}

	void EndColorBlend(const FResource& Resource)
	{
		ENQUEUE_RENDER_COMMAND(WSFEndTerrainColorBlend)([Resource](FRHICommandListImmediate&)
		{
			auto& R = *Resource;
			R.PreviousColors.SafeRelease();
			R.PendingColors = FIntRect(0, 0, 0, 0);
			R.Memory.SetColor(uint64(R.ColorSize.X) * R.ColorSize.Y * sizeof(FColor));
		});
	}

	void UploadDetail(const FResource& Resource, const TArray<float>& Detail)
	{
		ENQUEUE_RENDER_COMMAND(WSFUploadTerrainDetail)(
			[Resource, Detail](FRHICommandListImmediate& Cmd)
		{
			WSFTerrainMetrics::FScope Timer(WSFTerrainMetrics::EWork::Upload);
			auto& R = *Resource;
			Write(Cmd, R.Detail, TEXT("WSF.Terrain.Detail"), R.DetailSize, PF_R32_FLOAT,
				FIntRect(FIntPoint::ZeroValue, R.DetailSize), Detail);
		});
	}

	void Bind(const FWSFTerrainRenderPacket& Packet, FWSFTerrainVFParameters& Params)
	{
		const auto& R = *Packet.Height;
		check(R.Heights && R.Colors);
		Params.GridSize = R.Size;
		Params.TileStart = Packet.Start;
		Params.TileSize = Packet.Grid->Size;
		Params.Level = Packet.Grid->Level;
		Params.EdgeMask = Packet.Grid->Mask;
		Params.MapOrigin = Packet.Origin;
		Params.CellSize = Packet.CellSize;
		Params.InteriorMorph = Packet.Morph;
		Params.EdgeMorph = Packet.EdgeMorph;
		Params.CellHeights = R.Heights;
		Params.CellColors = R.Colors;
		Params.SoilBlend = Packet.SoilBlend;
		Params.PreviousColors = Packet.SoilBlend.Y > 0.f && R.PreviousColors ? R.PreviousColors : R.Colors;
		Params.LinearClamp = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Params.DetailTexture = R.Detail ? R.Detail : R.Heights;
		Params.WetTexture = R.Wet ? R.Wet : R.Heights;
		Params.DetailLimitCm = R.Detail ? R.DetailLimit : 0.f;
		Params.ColorScale = float(R.ColorScale);
		Params.PreviewLight = Packet.bPreviewLight ? 1.f : 0.f;
	}
}
