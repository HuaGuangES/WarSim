// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "LocalVertexFactory.h"
#include "ShaderParameterMacros.h"
#include "Terrain/WSFWaterGPU.h"

/** 所有分块共享地图坐标、过渡时钟和格心两端点。仅顶点工厂和测试用计算着色器读取。 */
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FWSFWaterVFParameters, )
	SHADER_PARAMETER(FIntPoint, GridSize)
	SHADER_PARAMETER(FVector2f, MapOrigin)
	SHADER_PARAMETER(float, CellSize)
	SHADER_PARAMETER(FVector2f, Blend)
	SHADER_PARAMETER(uint32, PageColumns)
	SHADER_PARAMETER(uint32, Endpoints)
	SHADER_PARAMETER_TEXTURE(Texture2D<float>, Bed)
	SHADER_PARAMETER(uint32, HasIce)
	SHADER_PARAMETER_TEXTURE(Texture2D<float>, IceLayer)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, Pages)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint4>, Points)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

namespace WSFWaterSurface
{
	/** 渲染线程取得地图本次绘制使用的统一缓冲。代理持有地图引用，时间更新不需要逐块重绑。 */
	const TUniformBufferRef<FWSFWaterVFParameters>& GetParameters(const FMapRef& Map);
}

/** 稀疏顶点流仅含以格心为原点的浮点坐标，地床与水文变化不重建顶点流。 */
class FWSFWaterVertexFactory final : public FLocalVertexFactory
{
	DECLARE_VERTEX_FACTORY_TYPE(FWSFWaterVertexFactory);

public:
	explicit FWSFWaterVertexFactory(ERHIFeatureLevel::Type InFeatureLevel);
	void SetGrid(const FVertexBuffer& Grid);
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	static bool ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment);
	static void GetPSOPrecacheVertexFetchElements(EVertexInputStreamType InputStreamType,
		FVertexDeclarationElementList& Elements);
};
