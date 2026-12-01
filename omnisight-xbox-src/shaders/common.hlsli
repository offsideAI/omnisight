// Shared constants and shading maths.
//
// This file is a line-for-line transcription of src/render/shading.h, which is
// what the software reference renderer runs. Keep the two identical:
// tests/unit/shader_parity.cpp compares the constants and fails on drift.
//
// Written to compile as Shader Model 5.1 (fxc / D3DCompile) and 6.x (dxc).

cbuffer FrameConstants : register(b0)
{
    row_major float4x4 g_viewProj;   // proj * view for eye-relative positions
    float3 g_camRight;   float g_tanHalfFovY;
    float3 g_camUp;      float g_aspect;
    float3 g_camForward; float g_atmosphereStrength;
    float3 g_eyeEcef;    float g_styleTime;
    float3 g_spaceColor; int   g_style;
    float3 g_atmosphereColor; float g_pad0;
    float2 g_viewport;   float2 g_pad1;   // output size in pixels
};

// Per-draw values for globe tiles, passed as root constants.
cbuffer DrawConstants : register(b1)
{
    float3 g_tileOrigin; float g_uvScale;   // tile origin minus the eye, metres
    float2 g_uvOffset;   float2 g_padDraw;
};

SamplerState g_samplerAniso : register(s0);   // imagery: anisotropic, clamped
SamplerState g_samplerLinear : register(s1);  // atlas and post: bilinear, clamped

static const float kEarthRadius = 6371000.0;
static const float kHaloScaleHeight = 160000.0;
static const float kHaloStrength = 0.85;
static const float kRimPower = 4.0;
static const float kRimStrength = 0.55;

// Glow of the atmosphere along a view ray that misses the Earth: 0..1.
float atmosphereHalo(float3 eye, float3 dir)
{
    float along = -dot(eye, dir);
    if (along <= 0.0) return 0.0;              // looking away from the planet
    float3 closest = eye + dir * along;
    float height = length(closest) - kEarthRadius;
    if (height < 0.0) return 0.0;              // the ray hits the ground: the globe draws there
    return kHaloStrength * exp(-height / kHaloScaleHeight);
}

// How much atmosphere colour to mix into the surface.
float rimHaze(float nDotV)
{
    return kRimStrength * pow(1.0 - saturate(nDotV), kRimPower);
}

float luminance(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}

static const float3 kThermalRamp[6] =
{
    float3(0.0, 0.0, 0.02), float3(0.05, 0.05, 0.55), float3(0.62, 0.08, 0.62),
    float3(0.98, 0.45, 0.05), float3(1.0, 0.9, 0.2), float3(1.0, 1.0, 1.0)
};

// The visual style applied to the finished 3D image.
// style: 0 normal, 1 night vision, 2 thermal, 3 noir. uv: 0..1, v down. rows: output height in pixels.
float3 grade(int style, float2 uv, float time, float rows, float3 c)
{
    if (style == 0) return c;
    float lum = luminance(c);
    float2 d = uv - 0.5;
    float vignette = 1.0 - 0.9 * dot(d, d);
    if (style == 1)
    {
        float l = saturate(pow(lum, 0.8) * 1.35);
        float scan = 0.86 + 0.14 * sin((uv.y * rows * 0.5 + time * 20.0) * 3.14159265);
        float k = l * scan * vignette;
        return float3(k * 0.16, k, k * 0.22);
    }
    if (style == 2)
    {
        float t = saturate(lum * 1.15);
        float scaled = t * 5.0;
        int i = min(4, (int)scaled);
        float f = scaled - (float)i;
        return lerp(kThermalRamp[i], kThermalRamp[i + 1], f);
    }
    float k = saturate((lum - 0.5) * 1.6 + 0.5) * vignette;
    return float3(k, k, k);
}

// A triangle that covers the screen, from the vertex index alone.
float4 fullscreenTriangle(uint vertexId, out float2 uv)
{
    uv = float2((vertexId << 1) & 2, vertexId & 2);
    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}
