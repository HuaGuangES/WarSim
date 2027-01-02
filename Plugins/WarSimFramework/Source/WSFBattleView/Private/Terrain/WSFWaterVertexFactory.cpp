// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFWaterVertexFactory.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalRenderResources.h"
#include "MaterialDomain.h"
#include "MeshBatch.h"
#include "MeshDrawShaderBindings.h"
#include "MeshMaterialShader.h"
#include "RenderUtils.h"

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FWSFWaterVFParameters, "WSFWaterVF");

/** 每个批次的 UserData 指向由代理持有的地图常量缓冲。多视图只读，同一工厂不保存当前块。 */
class FWSFWaterVertexShaderParameters final : public FLocalVertexFactoryShaderParametersBase
{
	DECLARE_TYPE_LAYOUT(FWSFWaterVertexShaderParameters, NonVirtual);
public:
	void GetElementShaderBindings(const FSceneInterface* Scene, const FSceneView* View,
		const FMeshMaterialShader* Shader, EVertexInputStreamType InputStreamType, ERHIFeatureLevel::Type FeatureLevel,
		const FVertexFactory* VertexFactory, const FMeshBatchElement& BatchElement, FMeshDrawSingleShaderBindings& ShaderBindings,
		FVertexInputStreamArray& VertexStreams) const
	{
		GetElementShaderBindingsBase(Scene, View, Shader, InputStreamType, FeatureLevel, VertexFactory, BatchElement,
			nullptr, ShaderBindings, VertexStreams);
		const auto* MapUniform = static_cast<const FRHIUniformBuffer*>(BatchElement.UserData);
		ShaderBindings.Add(Shader->GetUniformBufferParameter<FWSFWaterVFParameters>(), MapUniform);
	}
};

IMPLEMENT_TYPE_LAYOUT(FWSFWaterVertexShaderParameters);
IMPLEMENT_VERTEX_FACTORY_PARAMETER_TYPE(FWSFWaterVertexFactory, SF_Vertex, FWSFWaterVertexShaderParameters);

// 位置流记录的是格心坐标，不能走跳过水面求值的普通 PositionOnly 快捷路径。
// 水面组件不参与光追几何构建。
IMPLEMENT_VERTEX_FACTORY_TYPE(FWSFWaterVertexFactory, "/Plugin/WarSimFramework/Private/WSFWaterVertexFactory.ush",
	EVertexFactoryFlags::UsedWithMaterials
	| EVertexFactoryFlags::SupportsDynamicLighting
	| EVertexFactoryFlags::SupportsGPUScene
	| EVertexFactoryFlags::SupportsPSOPrecaching);

FWSFWaterVertexFactory::FWSFWaterVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
	: FLocalVertexFactory(InFeatureLevel, "WSFWater")
{
}

void FWSFWaterVertexFactory::SetGrid(const FVertexBuffer& Grid)
{
	check(!IsInitialized());
	Data.PositionComponent = FVertexStreamComponent(&Grid, 0, sizeof(FVector2f), VET_Float2);
}

// 本地工厂非手动提取时仍声明切线、颜色与各通道 UV 的输入语义。部分编译器保留未用语义，
// 让这些输入引用同一个刻度，不新增数据或顶点流。顶点着色器会在首次使用前覆盖所有附加属性。
static void AddWaterGridInputs(FVertexDeclarationElementList& Elements, FVertexElement Tick)
{
	for (uint8 Attribute = 0; Attribute <= 7; ++Attribute)
	{
		Tick.AttributeIndex = Attribute;
		Elements.Add(Tick);
	}
	Tick.AttributeIndex = 15;
	Elements.Add(Tick);
}

void FWSFWaterVertexFactory::InitRHI(FRHICommandListBase& RHICmdList)
{
	check(Data.PositionComponent.VertexBuffer);
	FVertexDeclarationElementList Elements;
	AddWaterGridInputs(Elements, AccessStreamComponent(Data.PositionComponent, 0));
	AddPrimitiveIdStreamElement(EVertexInputStreamType::Default, Elements, 13);
	InitDeclaration(Elements);

	// LocalVertexFactory.ush 即使没有手动提取，也会查询有效 UV 通道数。
	// 对应统一缓冲的未用字段必须绑定有效空资源，实际光栅属性全部由水面纹理计算。
	Data.NumTexCoords = 7;
	Data.LightMapCoordinateIndex = 0;
	Data.PositionComponentSRV = GNullVertexBuffer.VertexBufferSRV;
	Data.TangentsSRV = GNullColorVertexBuffer.VertexBufferSRV;
	Data.TextureCoordinatesSRV = GNullVertexBuffer.VertexBufferSRV;
	UniformBuffer = CreateLocalVFUniformBuffer(this, 0, nullptr, 0, 0);
}

bool FWSFWaterVertexFactory::ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters)
{
	// 包括编辑器选中、拾取、线框和阴影使用的特殊引擎材质。普通宿主限单层水材质。
	return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
		&& (Parameters.MaterialParameters.bIsSpecialEngineMaterial
			|| (Parameters.MaterialParameters.MaterialDomain == MD_Surface && Parameters.MaterialParameters.ShadingModels.HasShadingModel(MSM_SingleLayerWater)));
}

void FWSFWaterVertexFactory::ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters,
	FShaderCompilerEnvironment& OutEnvironment)
{
	// 禁止本地工厂再按 VertexId 读取一套不存在的网格属性，否则会覆盖已计算好的着色结果。
	OutEnvironment.SetDefine(TEXT("MANUAL_VERTEX_FETCH"), 0);
	OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_SPEEDTREE_WIND"), 0);
	FLocalVertexFactory::ModifyCompilationEnvironment(Parameters, OutEnvironment);
}

void FWSFWaterVertexFactory::GetPSOPrecacheVertexFetchElements(EVertexInputStreamType InputStreamType,
	FVertexDeclarationElementList& Elements)
{
	AddWaterGridInputs(Elements, FVertexElement(0, 0, VET_Float2, 0, sizeof(FVector2f), false));
	if (StaticType.SupportsGPUScene(GMaxRHIFeatureLevel) && !PlatformGPUSceneUsesUniformBufferView(GMaxRHIShaderPlatform))
	{
		Elements.Add(FVertexElement(1, 0, VET_UInt, 13, sizeof(uint32), true));
	}
}
