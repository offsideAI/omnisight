// Pass 1: space, plus the atmosphere halo around the limb.
#include "common.hlsli"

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
    float2 ndc = float2(i.uv.x * 2.0 - 1.0, 1.0 - i.uv.y * 2.0);
    float3 dir = normalize(g_camForward + g_camRight * (ndc.x * g_tanHalfFovY * g_aspect) + g_camUp * (ndc.y * g_tanHalfFovY));
    float glow = g_atmosphereStrength * atmosphereHalo(g_eyeEcef, dir);
    return float4(g_spaceColor + g_atmosphereColor * glow, 1.0);
}
