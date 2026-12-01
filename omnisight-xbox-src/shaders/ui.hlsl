// Pass 6: HUD and menus. Positions arrive in output pixels.
#include "common.hlsli"

Texture2D g_texture : register(t0);

struct VsIn
{
    float2 position : POSITION;   // pixels, origin top-left
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct VsOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

VsOut VSMain(VsIn v)
{
    VsOut o;
    float2 ndc = v.position / g_viewport * 2.0 - 1.0;
    o.position = float4(ndc.x, -ndc.y, 0.0, 1.0);
    o.uv = v.uv;
    o.color = v.color;
    return o;
}

float4 PSMain(VsOut i) : SV_Target
{
    return g_texture.Sample(g_samplerLinear, i.uv) * i.color;
}
