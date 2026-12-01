// Pass 5: copy the 3D image to the back buffer through the visual style.
#include "common.hlsli"

Texture2D g_texture : register(t0);

struct VsOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VsOut VSMain(uint vertexId : SV_VertexID)
{
    VsOut o;
    o.position = fullscreenTriangle(vertexId, o.uv);
    return o;
}

float4 PSMain(VsOut i) : SV_Target
{
    float3 c = g_texture.Sample(g_samplerLinear, i.uv).rgb;
    return float4(grade(g_style, i.uv, g_styleTime, g_viewport.y, c), 1.0);
}
