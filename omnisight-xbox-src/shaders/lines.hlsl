// Pass 3: lines with a constant width in pixels. One instance per segment;
// the vertex shader builds the quad, so the CPU sends two points, not six.
#include "common.hlsli"

struct VsIn
{
    float3 a : POSITION0;       // segment start, relative to the eye
    float3 b : POSITION1;       // segment end
    float4 colorA : COLOR0;
    float4 colorB : COLOR1;
    float width : WIDTH;        // pixels
    uint vertexId : SV_VertexID;
};

struct VsOut
{
    float4 position : SV_Position;
    float4 color : COLOR0;
};

VsOut VSMain(VsIn v)
{
    static const float2 kCorner[6] =
    {
        float2(0, 1), float2(0, -1), float2(1, -1),
        float2(0, 1), float2(1, -1), float2(1, 1)
    };
    float2 corner = kCorner[v.vertexId % 6];

    float4 ca = mul(g_viewProj, float4(v.a, 1.0));
    float4 cb = mul(g_viewProj, float4(v.b, 1.0));

    VsOut o;
    o.color = lerp(v.colorA, v.colorB, corner.x);
    // Both ends behind the near plane: emit a vertex that is always clipped.
    if (ca.z < 0.0 && cb.z < 0.0)
    {
        o.position = float4(0.0, 0.0, -1.0, 1.0);
        return o;
    }
    // One end behind: slide it to the near plane so the projection stays finite.
    if (ca.z < 0.0) ca = lerp(ca, cb, ca.z / (ca.z - cb.z));
    else if (cb.z < 0.0) cb = lerp(cb, ca, cb.z / (cb.z - ca.z));
    ca.w = max(ca.w, 1e-5);
    cb.w = max(cb.w, 1e-5);

    float2 ndcA = ca.xy / ca.w;
    float2 ndcB = cb.xy / cb.w;
    float2 dirPx = (ndcB - ndcA) * g_viewport * 0.5;
    float len = max(length(dirPx), 1e-4);
    float2 normalPx = float2(-dirPx.y, dirPx.x) / len;
    float2 offsetNdc = normalPx * (v.width * 0.5) * 2.0 / g_viewport;

    float4 c = lerp(ca, cb, corner.x);
    float2 ndc = c.xy / c.w + offsetNdc * corner.y;
    o.position = float4(ndc * c.w, c.z, c.w);
    return o;
}

float4 PSMain(VsOut i) : SV_Target
{
    return i.color;
}
