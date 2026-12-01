// Pass 4: screen-facing icons. One instance per sprite; no depth (the app has
// already removed everything the Earth hides).
#include "common.hlsli"

Texture2D g_texture : register(t0);

struct VsIn
{
    float3 position : POSITION;   // relative to the eye
    float size : SIZE;            // edge length, pixels
    float rotation : ROTATION;    // radians, clockwise on screen
    float4 uvRect : TEXCOORD0;    // u0, v0, u1, v1
    float4 color : COLOR0;
    uint vertexId : SV_VertexID;
};

struct VsOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

VsOut VSMain(VsIn v)
{
    static const float2 kCorner[6] =
    {
        float2(0, 0), float2(1, 0), float2(1, 1),
        float2(0, 0), float2(1, 1), float2(0, 1)
    };
    float2 corner = kCorner[v.vertexId % 6];

    VsOut o;
    o.uv = lerp(v.uvRect.xy, v.uvRect.zw, corner);
    o.color = v.color;

    float4 centre = mul(g_viewProj, float4(v.position, 1.0));
    if (centre.w <= 1e-5 || centre.z < 0.0)
    {
        o.position = float4(0.0, 0.0, -1.0, 1.0);   // behind the eye: clipped
        return o;
    }
    // Rotate in pixel space (y down), then convert the offset to clip space.
    float2 local = (corner - 0.5) * v.size;
    float s = sin(v.rotation), c = cos(v.rotation);
    float2 px = float2(local.x * c - local.y * s, local.x * s + local.y * c);
    float2 ndc = centre.xy / centre.w + float2(px.x, -px.y) * 2.0 / g_viewport;
    o.position = float4(ndc, 0.0, 1.0);
    return o;
}

float4 PSMain(VsOut i) : SV_Target
{
    return g_texture.Sample(g_samplerLinear, i.uv) * i.color;
}
