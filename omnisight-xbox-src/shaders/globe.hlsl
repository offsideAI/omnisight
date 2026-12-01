// Pass 2: imagery tiles on the ellipsoid.
#include "common.hlsli"

Texture2D g_texture : register(t0);

struct VsIn
{
    float3 position : POSITION;   // relative to the tile origin, metres
    float2 uv : TEXCOORD0;
};

struct VsOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float haze : TEXCOORD1;
};

VsOut VSMain(VsIn v)
{
    VsOut o;
    float3 rel = g_tileOrigin + v.position;          // relative to the eye
    o.position = mul(g_viewProj, float4(rel, 1.0));
    o.uv = v.uv * g_uvScale + g_uvOffset;
    // Rim haze: the surface normal is close enough to the direction from the Earth's centre.
    float3 n = normalize(g_eyeEcef + rel);
    float3 toEye = normalize(-rel);
    o.haze = g_atmosphereStrength * rimHaze(dot(n, toEye));
    return o;
}

float4 PSMain(VsOut i) : SV_Target
{
    float3 c = g_texture.Sample(g_samplerAniso, i.uv).rgb;
    return float4(lerp(c, g_atmosphereColor, i.haze), 1.0);
}
