// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "LocalVertexFactory.h"
#include "ShaderParameterMacros.h"

/**
 * 仅本次绘制使用的分块参数。不可把分块状态塞到顶点工厂中，同一份刻度流会同时绘制多种精度的分块。
 * 高度、地表颜色和旧图兼容纹理由整张地图共享。旧图纹理未使用时也须提供有效的资源引用。
 */
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FWSFTerrainVFParameters, )
	SHADER_PARAMETER(FIntPoint, GridSize)          // 全图逻辑格数，格心位于 0.5、1.5……
	SHADER_PARAMETER(FIntPoint, TileStart)         // 分块首个区间的全图序号
	SHADER_PARAMETER(FIntPoint, TileSize)          // 区间数，包含地图边界独立半格
	SHADER_PARAMETER(uint32, Level)                // 每轴步长为 1 << Level 个半区间
	SHADER_PARAMETER(uint32, EdgeMask)             // 西东南北四个低位，置位表示该边邻块更细
	SHADER_PARAMETER(FVector2f, MapOrigin)
	SHADER_PARAMETER(float, CellSize)              // 逻辑格长，厘米
	SHADER_PARAMETER(float, InteriorMorph)
	SHADER_PARAMETER(FVector4f, EdgeMorph)         // 西东南北各自与邻块共享的过渡系数
	SHADER_PARAMETER(float, DetailLimitCm)         // 仅兼容旧图的独立残差，为零时跳过读取
	SHADER_PARAMETER(float, ColorScale)            // 1 为格心采样，2 为含地图两端点的半格采样
	SHADER_PARAMETER(float, PreviewLight)          // 仅在默认预览材质下把预览光照乘入顶点色
	SHADER_PARAMETER(FVector2f, SoilBlend)         // 湿色过渡的世界起始秒和持续秒，零时长不采样历史
	SHADER_PARAMETER_TEXTURE(Texture2D, CellHeights)
	SHADER_PARAMETER_TEXTURE(Texture2D, CellColors)
	SHADER_PARAMETER_TEXTURE(Texture2D, PreviousColors)
	SHADER_PARAMETER_TEXTURE(Texture2D, DetailTexture)
	SHADER_PARAMETER_TEXTURE(Texture2D, WetTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, LinearClamp)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

/**
 * 地形顶点工厂只绑定一份不可变的 FVector3f 刻度流。X/Y 是分块内半区间序号，
 * Z 为 1 时取对应单元的实际扇心。着色器在采样高度后复用 UE 本地顶点工厂的材质和场景变换。
 */
class FWSFTerrainVertexFactory final : public FLocalVertexFactory
{
	DECLARE_VERTEX_FACTORY_TYPE(FWSFTerrainVertexFactory);

public:
	explicit FWSFTerrainVertexFactory(ERHIFeatureLevel::Type InFeatureLevel);
	void SetGrid(const FVertexBuffer& Grid);
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	static bool ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment);
	static void GetPSOPrecacheVertexFetchElements(EVertexInputStreamType InputStreamType,
		FVertexDeclarationElementList& Elements);
};
