// The contract between the app and a renderer.
//
// Each frame the app fills one FrameScene: plain data, already culled, already
// relative to the eye. A renderer (Direct3D 12 on Xbox and Windows, the
// software rasteriser in tests) turns it into pixels and owns nothing else.
// Draw order is fixed and is part of the contract:
//
//   1. background: space colour plus the atmosphere halo around the limb
//   2. globe tiles: textured, depth written and tested
//   3. lines: depth tested against the globe, not written, alpha blended
//   4. sprites: screen-facing icons, no depth (the app has already removed
//      anything the Earth hides), alpha blended
//   5. colour grade: the visual style, applied to everything so far
//   6. UI: 2D triangles in output pixels, alpha blended, never graded
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"

namespace omni {

using TextureId = uint32_t;  // 0 is "no texture"
using MeshId = uint32_t;     // 0 is "no mesh"

/** Globe tile vertex: position relative to the tile's origin, metres. */
struct GlobeVertex {
  float px, py, pz;
  float u, v;
};

struct TileDraw {
  MeshId mesh = 0;
  TextureId texture = 0;
  /** Tile origin minus the eye, metres. */
  Vec3f originRelEye;
  /** Sample at uv * uvScale + uvOffset: a tile may borrow part of an ancestor's image. */
  float uvScale = 1, uvOffsetU = 0, uvOffsetV = 0;
};

/** A screen-facing textured quad anchored at a world point. */
struct Sprite {
  Vec3f posRelEye;
  float sizePx = 16;       // edge length in output pixels
  float rotation = 0;      // radians, clockwise on screen
  float u0 = 0, v0 = 0, u1 = 1, v1 = 1;  // rectangle in the atlas
  Color color;
};

struct LineVertex {
  Vec3f posRelEye;
  Color color;
};

/** A run of `count` vertices in FrameScene::lineVertices drawn as a connected strip. */
struct LineStrip {
  uint32_t first = 0, count = 0;
  float widthPx = 2;
};

struct UiVertex {
  float x, y;   // output pixels, origin top-left
  float u, v;
  uint32_t rgba;  // Color::packed()
};

enum class VisualStyle : int {
  Normal = 0,
  NightVision = 1,   // green phosphor with scanlines
  Thermal = 2,       // false-colour heat ramp
  Noir = 3,          // high-contrast monochrome
  Count = 4,
};

struct FrameScene {
  int width = 1920, height = 1080;

  /** proj * view for eye-relative positions, row-major. */
  float viewProj[16] = {};
  /** Camera basis in world space and frustum shape, for the background pass. */
  Vec3f camRight, camUp, camForward;
  float tanHalfFovY = 0.4142f, aspect = 16.0f / 9.0f;
  /** Eye in ECEF, metres (float is ample for shading). */
  Vec3f eyeEcef;

  Color spaceColor = Color::hex(0x05070b);
  Color atmosphereColor = Color::hex(0x5aa9ff);
  float atmosphereStrength = 1.0f;

  std::vector<TileDraw> tiles;
  std::vector<LineVertex> lineVertices;
  std::vector<LineStrip> lineStrips;
  std::vector<Sprite> sprites;

  /** The shared atlas: fonts, icons and a white texel. Used by sprites and UI. */
  TextureId atlas = 0;

  VisualStyle style = VisualStyle::Normal;
  /** Seconds, for animated style effects (scanline drift). Zero when motion is reduced. */
  float styleTime = 0;

  std::vector<UiVertex> uiVertices;
  std::vector<uint32_t> uiIndices;

  void clear() {
    tiles.clear();
    lineVertices.clear();
    lineStrips.clear();
    sprites.clear();
    uiVertices.clear();
    uiIndices.clear();
  }
};

enum class TextureFormat { Rgba8 };

class IRenderer {
 public:
  virtual ~IRenderer() = default;

  /** Create an immutable texture from tightly packed RGBA8 pixels (sRGB colour, straight alpha). */
  virtual TextureId createTexture(int width, int height, const uint8_t* rgba) = 0;
  /** Release a texture. Safe to call while a frame that used it is still in flight. */
  virtual void destroyTexture(TextureId id) = 0;

  virtual MeshId createMesh(const GlobeVertex* vertices, size_t vertexCount, const uint16_t* indices,
                            size_t indexCount) = 0;
  virtual void destroyMesh(MeshId id) = 0;

  virtual void render(const FrameScene& scene) = 0;
};

}  // namespace omni
