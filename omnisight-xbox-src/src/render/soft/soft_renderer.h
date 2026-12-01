// A CPU reference renderer. It implements the FrameScene contract exactly as
// documented in render/scene.h, with the same shading maths the HLSL shaders
// use (see shaders/common.hlsli), so a frame can be produced, inspected and
// compared on any machine — including ones with no GPU and no Windows.
//
// It is the renderer the automated end-to-end tests run against. It is not
// built into the Xbox package.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "render/scene.h"

namespace omni {

class SoftRenderer final : public IRenderer {
 public:
  SoftRenderer() = default;

  TextureId createTexture(int width, int height, const uint8_t* rgba) override;
  void destroyTexture(TextureId id) override;
  MeshId createMesh(const GlobeVertex* vertices, size_t vertexCount, const uint16_t* indices, size_t indexCount) override;
  void destroyMesh(MeshId id) override;
  void render(const FrameScene& scene) override;

  int width() const { return width_; }
  int height() const { return height_; }
  /** The last frame, RGBA8, top row first. */
  const std::vector<uint8_t>& pixels() const { return color_; }
  /** One pixel of the last frame. */
  Color pixel(int x, int y) const;
  bool savePng(const std::string& path) const;

  size_t liveTextures() const { return textures_.size(); }
  size_t liveMeshes() const { return meshes_.size(); }

 private:
  struct Texture {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
  };
  struct Mesh {
    std::vector<GlobeVertex> vertices;
    std::vector<uint16_t> indices;
  };
  struct RasterVertex {
    float x, y, z, w;        // clip space on input to clipping; screen x,y + depth + 1/w afterwards
    float u, v;
    float r, g, b, a;        // 0..1
    float haze;              // atmosphere blend at this vertex
  };
  enum Flags : unsigned {
    kDepthTest = 1u << 0,
    kDepthWrite = 1u << 1,
    kBlend = 1u << 2,
    kPerspective = 1u << 3,
  };

  void drawBackground(const FrameScene& scene);
  void drawTiles(const FrameScene& scene);
  void drawLines(const FrameScene& scene);
  void drawSprites(const FrameScene& scene);
  void applyStyle(const FrameScene& scene);
  void drawUi(const FrameScene& scene);

  /** Clip a clip-space triangle to the view volume's near side, then rasterise it. */
  void clipAndRaster(const RasterVertex tri[3], const Texture* texture, unsigned flags, const float hazeColor[3]);
  void rasterTriangle(const RasterVertex& a, const RasterVertex& b, const RasterVertex& c, const Texture* texture,
                      unsigned flags, const float hazeColor[3]);
  bool projectPoint(const FrameScene& scene, const Vec3f& p, RasterVertex* out) const;

  int width_ = 0, height_ = 0;
  std::vector<uint8_t> color_;
  std::vector<float> depth_;
  std::unordered_map<TextureId, Texture> textures_;
  std::unordered_map<MeshId, Mesh> meshes_;
  uint32_t nextId_ = 1;
};

}  // namespace omni
