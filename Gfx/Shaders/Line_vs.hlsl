#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"

struct VS_OUTPUT
{
    float4 pos : SV_Position;
    float3 worldPos : WORLDPOS;
    float4 color : COLOR;
};

ConstantBuffer<interop::LineStageConstants> Constants : register(b0);

[RootSignature(BindlessRootSignature)]
VS_OUTPUT main(uint vertexID : SV_VertexID)
{
    ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[Constants.sceneDI];
    StructuredBuffer<interop::LineVertex> lineVertices = ResourceDescriptorHeap[Constants.lineVerticesDI];

    interop::LineVertex vertex = lineVertices[vertexID];

    VS_OUTPUT o;
    o.pos = mul(sceneData.CamViewProjMatrix, float4(vertex.pos, 1.0));
    o.worldPos = vertex.pos;
    o.color = vertex.color;
    return o;
}
