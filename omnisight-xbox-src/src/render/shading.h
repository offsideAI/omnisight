// The shading maths, written once in C++.
//
// shaders/common.hlsli is a line-for-line transcription of this file. The
// software renderer calls these functions directly; the Direct3D 12 backend
// runs the HLSL. Change one, change the other — tests/test_shader_parity.cpp
// fails when the constants drift apart.
#pragma once

#include <algorithm>
#include <cmath>

namespace omni {
namespace shading {

inline constexpr float kEarthRadius = 6371000.0f;
/** Exaggerated scale height: the real one (8 km) is thinner than a pixel from orbit. */
inline constexpr float kHaloScaleHeight = 160000.0f;
inline constexpr float kHaloStrength = 0.85f;
inline constexpr float kRimPower = 4.0f;
inline constexpr float kRimStrength = 0.55f;

inline float saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

/**
 * Glow of the atmosphere along a view ray that misses the Earth: 0..1.
 * `eye` is ECEF metres, `dir` is unit length.
 */
inline float atmosphereHalo(float ex, float ey, float ez, float dx, float dy, float dz) {
  const float along = -(ex * dx + ey * dy + ez * dz);
  if (along <= 0.0f) return 0.0f;  // looking away from the planet
  const float cx = ex + dx * along, cy = ey + dy * along, cz = ez + dz * along;
  const float height = std::sqrt(cx * cx + cy * cy + cz * cz) - kEarthRadius;
  if (height < 0.0f) return 0.0f;  // the ray hits the ground: the globe draws there
  return kHaloStrength * std::exp(-height / kHaloScaleHeight);
}

/** How much atmosphere colour to mix into the surface, from the cosine between normal and view. */
inline float rimHaze(float nDotV) {
  return kRimStrength * std::pow(1.0f - saturate(nDotV), kRimPower);
}

inline float luminance(float r, float g, float b) { return 0.299f * r + 0.587f * g + 0.114f * b; }

/**
 * The visual style applied to the finished 3D image.
 * @param style  0 normal, 1 night vision, 2 thermal, 3 noir
 * @param u,v    position on screen, 0..1 with v down
 * @param rows   output height in pixels
 */
inline void grade(int style, float u, float v, float time, float rows, float* r, float* g, float* b) {
  if (style == 0) return;
  const float lum = luminance(*r, *g, *b);
  const float dx = u - 0.5f, dy = v - 0.5f;
  const float vignette = 1.0f - 0.9f * (dx * dx + dy * dy);
  if (style == 1) {
    // Green phosphor, lifted shadows, drifting scanlines.
    const float l = saturate(std::pow(lum, 0.8f) * 1.35f);
    const float line = 0.86f + 0.14f * std::sin((v * rows * 0.5f + time * 20.0f) * 3.14159265f);
    const float k = l * line * vignette;
    *r = k * 0.16f;
    *g = k;
    *b = k * 0.22f;
  } else if (style == 2) {
    // False-colour heat ramp: black, blue, magenta, orange, yellow, white.
    const float t = saturate(lum * 1.15f);
    static const float kRamp[6][3] = {{0.0f, 0.0f, 0.02f}, {0.05f, 0.05f, 0.55f}, {0.62f, 0.08f, 0.62f},
                                      {0.98f, 0.45f, 0.05f}, {1.0f, 0.9f, 0.2f},  {1.0f, 1.0f, 1.0f}};
    const float scaled = t * 5.0f;
    const int i = std::min(4, static_cast<int>(scaled));
    const float f = scaled - static_cast<float>(i);
    *r = kRamp[i][0] + (kRamp[i + 1][0] - kRamp[i][0]) * f;
    *g = kRamp[i][1] + (kRamp[i + 1][1] - kRamp[i][1]) * f;
    *b = kRamp[i][2] + (kRamp[i + 1][2] - kRamp[i][2]) * f;
  } else {
    // Noir: monochrome with the contrast pushed.
    const float k = saturate((lum - 0.5f) * 1.6f + 0.5f) * vignette;
    *r = k;
    *g = k;
    *b = k;
  }
}

}  // namespace shading
}  // namespace omni
