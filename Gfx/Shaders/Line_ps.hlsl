#include "Interop/RenderResources.h"
#include "BindlessRS.hlsli"

struct PS_INPUT
{
    float4 pos : SV_Position;
    float3 worldPos : WORLDPOS;
    float4 color : COLOR;
};

ConstantBuffer<interop::LineStageConstants> Constants : register(b0);

[RootSignature(BindlessRootSignature)]
float4 main(PS_INPUT input) : SV_Target
{
    if (Constants.cutDistance > 0.f)
    {
        ConstantBuffer<interop::SceneConstants> sceneData = ResourceDescriptorHeap[Constants.sceneDI];
        if (distance(input.worldPos, sceneData.CamWorldPos) > Constants.cutDistance)
            discard;
    }

    return input.color;
}
