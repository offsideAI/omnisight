#include "render/soft/soft_renderer.h"

#include <cstring>

#include "render/shading.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_image_write.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace omni {

namespace {

inline float edge(float ax, float ay, float bx, float by, float px, float py) {
  return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

inline uint8_t toByte(float v) {
  return static_cast<uint8_t>(std::lround(shading::saturate(v) * 255.0f));
}

}  // namespace

TextureId SoftRenderer::createTexture(int width, int height, const uint8_t* rgba) {
  const TextureId id = nextId_++;
  Texture& t = textures_[id];
  t.width = width;
  t.height = height;
  t.rgba.assign(rgba, rgba + static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
  return id;
}

void SoftRenderer::destroyTexture(TextureId id) { textures_.erase(id); }

MeshId SoftRenderer::createMesh(const GlobeVertex* vertices, size_t vertexCount, const uint16_t* indices,
                                size_t indexCount) {
  const MeshId id = nextId_++;
  Mesh& m = meshes_[id];
  m.vertices.assign(vertices, vertices + vertexCount);
  m.indices.assign(indices, indices + indexCount);
  return id;
}

void SoftRenderer::destroyMesh(MeshId id) { meshes_.erase(id); }

Color SoftRenderer::pixel(int x, int y) const {
  if (x < 0 || y < 0 || x >= width_ || y >= height_) return Color(0, 0, 0, 0);
  const uint8_t* p = &color_[(static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)) * 4];
  return Color(p[0], p[1], p[2], p[3]);
}

bool SoftRenderer::savePng(const std::string& path) const {
  if (color_.empty()) return false;
  return stbi_write_png(path.c_str(), width_, height_, 4, color_.data(), width_ * 4) != 0;
}

void SoftRenderer::render(const FrameScene& scene) {
  if (scene.width != width_ || scene.height != height_) {
    width_ = scene.width;
    height_ = scene.height;
    color_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4, 0);
    depth_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_), 1.0f);
  }
  std::fill(depth_.begin(), depth_.end(), 1.0f);
  drawBackground(scene);
  drawTiles(scene);
  drawLines(scene);
  drawSprites(scene);
  applyStyle(scene);
  drawUi(scene);
}

// 1. Background ------------------------------------------------------------------------

void SoftRenderer::drawBackground(const FrameScene& scene) {
  const float space[3] = {scene.spaceColor.r / 255.0f, scene.spaceColor.g / 255.0f, scene.spaceColor.b / 255.0f};
  const float air[3] = {scene.atmosphereColor.r / 255.0f, scene.atmosphereColor.g / 255.0f, scene.atmosphereColor.b / 255.0f};
  for (int y = 0; y < height_; ++y) {
    const float ndcY = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(height_) * 2.0f;
    uint8_t* row = &color_[static_cast<size_t>(y) * static_cast<size_t>(width_) * 4];
    for (int x = 0; x < width_; ++x) {
      const float ndcX = (static_cast<float>(x) + 0.5f) / static_cast<float>(width_) * 2.0f - 1.0f;
      const float kx = ndcX * scene.tanHalfFovY * scene.aspect, ky = ndcY * scene.tanHalfFovY;
      float dx = scene.camForward.x + scene.camRight.x * kx + scene.camUp.x * ky;
      float dy = scene.camForward.y + scene.camRight.y * kx + scene.camUp.y * ky;
      float dz = scene.camForward.z + scene.camRight.z * kx + scene.camUp.z * ky;
      const float inv = 1.0f / std::sqrt(dx * dx + dy * dy + dz * dz);
      dx *= inv; dy *= inv; dz *= inv;
      const float glow = scene.atmosphereStrength *
                         shading::atmosphereHalo(scene.eyeEcef.x, scene.eyeEcef.y, scene.eyeEcef.z, dx, dy, dz);
      row[x * 4 + 0] = toByte(space[0] + air[0] * glow);
      row[x * 4 + 1] = toByte(space[1] + air[1] * glow);
      row[x * 4 + 2] = toByte(space[2] + air[2] * glow);
      row[x * 4 + 3] = 255;
    }
  }
}

// Rasteriser ---------------------------------------------------------------------------

void SoftRenderer::clipAndRaster(const RasterVertex tri[3], const Texture* texture, unsigned flags,
                                 const float hazeColor[3]) {
  // Clip against the near plane (clip z >= 0) and a small positive w, in clip space.
  RasterVertex polygon[8], scratch[8];
  int count = 3;
  std::memcpy(polygon, tri, sizeof(RasterVertex) * 3);
  for (int plane = 0; plane < 2; ++plane) {
    const auto distance = [plane](const RasterVertex& v) { return plane == 0 ? v.z : v.w - 1e-5f; };
    int out = 0;
    for (int i = 0; i < count; ++i) {
      const RasterVertex& a = polygon[i];
      const RasterVertex& b = polygon[(i + 1) % count];
      const float da = distance(a), db = distance(b);
      if (da >= 0) scratch[out++] = a;
      if ((da >= 0) != (db >= 0)) {
        const float t = da / (da - db);
        RasterVertex m;
        const float* pa = &a.x;
        const float* pb = &b.x;
        float* pm = &m.x;
        for (int k = 0; k < 11; ++k) pm[k] = pa[k] + (pb[k] - pa[k]) * t;
        scratch[out++] = m;
      }
    }
    count = out;
    if (count < 3) return;
    std::memcpy(polygon, scratch, sizeof(RasterVertex) * static_cast<size_t>(count));
  }
  // To screen space: x,y pixels, z depth, w becomes 1/w for perspective-correct interpolation.
  for (int i = 0; i < count; ++i) {
    RasterVertex& v = polygon[i];
    const float invW = 1.0f / v.w;
    v.x = (v.x * invW * 0.5f + 0.5f) * static_cast<float>(width_);
    v.y = (0.5f - v.y * invW * 0.5f) * static_cast<float>(height_);
    v.z = v.z * invW;
    v.w = invW;
  }
  for (int i = 1; i + 1 < count; ++i) rasterTriangle(polygon[0], polygon[i], polygon[i + 1], texture, flags, hazeColor);
}

void SoftRenderer::rasterTriangle(const RasterVertex& a, const RasterVertex& b, const RasterVertex& c,
                                  const Texture* texture, unsigned flags, const float hazeColor[3]) {
  float area = edge(a.x, a.y, b.x, b.y, c.x, c.y);
  if (area == 0.0f || !std::isfinite(area)) return;
  const int minX = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
  const int maxX = std::min(width_ - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
  const int minY = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
  const int maxY = std::min(height_ - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
  if (minX > maxX || minY > maxY) return;
  const float invArea = 1.0f / area;
  const bool perspective = (flags & kPerspective) != 0;

  for (int y = minY; y <= maxY; ++y) {
    // Sample a hair off the pixel centre. UI quads have whole-pixel corners, so
    // their diagonal runs exactly through pixel centres; the offset puts every
    // sample strictly inside one of the two triangles, so translucent quads are
    // never blended twice along the seam.
    const float py = static_cast<float>(y) + 0.5f + 1.0f / 2048.0f;
    for (int x = minX; x <= maxX; ++x) {
      const float px = static_cast<float>(x) + 0.5f + 1.0f / 1024.0f;
      float w0 = edge(b.x, b.y, c.x, c.y, px, py) * invArea;
      float w1 = edge(c.x, c.y, a.x, a.y, px, py) * invArea;
      float w2 = edge(a.x, a.y, b.x, b.y, px, py) * invArea;
      if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
      const size_t at = static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x);
      const float z = w0 * a.z + w1 * b.z + w2 * c.z;
      if ((flags & kDepthTest) && z > depth_[at]) continue;

      if (perspective) {
        // Weight by 1/w, then renormalise.
        w0 *= a.w; w1 *= b.w; w2 *= c.w;
        const float sum = w0 + w1 + w2;
        if (sum <= 0.0f) continue;
        const float inv = 1.0f / sum;
        w0 *= inv; w1 *= inv; w2 *= inv;
      }
      float r = w0 * a.r + w1 * b.r + w2 * c.r;
      float g = w0 * a.g + w1 * b.g + w2 * c.g;
      float bl = w0 * a.b + w1 * b.b + w2 * c.b;
      float alpha = w0 * a.a + w1 * b.a + w2 * c.a;

      if (texture) {
        const float u = w0 * a.u + w1 * b.u + w2 * c.u, v = w0 * a.v + w1 * b.v + w2 * c.v;
        // Bilinear, clamped at the edges.
        const float fx = shading::saturate(u) * static_cast<float>(texture->width) - 0.5f;
        const float fy = shading::saturate(v) * static_cast<float>(texture->height) - 0.5f;
        const int x0 = std::max(0, static_cast<int>(std::floor(fx))), y0 = std::max(0, static_cast<int>(std::floor(fy)));
        const int x1 = std::min(texture->width - 1, x0 + 1), y1 = std::min(texture->height - 1, y0 + 1);
        const float tx = shading::saturate(fx - static_cast<float>(x0)), ty = shading::saturate(fy - static_cast<float>(y0));
        const uint8_t* t00 = &texture->rgba[(static_cast<size_t>(y0) * static_cast<size_t>(texture->width) + static_cast<size_t>(x0)) * 4];
        const uint8_t* t10 = &texture->rgba[(static_cast<size_t>(y0) * static_cast<size_t>(texture->width) + static_cast<size_t>(x1)) * 4];
        const uint8_t* t01 = &texture->rgba[(static_cast<size_t>(y1) * static_cast<size_t>(texture->width) + static_cast<size_t>(x0)) * 4];
        const uint8_t* t11 = &texture->rgba[(static_cast<size_t>(y1) * static_cast<size_t>(texture->width) + static_cast<size_t>(x1)) * 4];
        float sample[4];
        for (int k = 0; k < 4; ++k) {
          const float top = t00[k] + (t10[k] - t00[k]) * tx, bottom = t01[k] + (t11[k] - t01[k]) * tx;
          sample[k] = (top + (bottom - top) * ty) / 255.0f;
        }
        r *= sample[0]; g *= sample[1]; bl *= sample[2]; alpha *= sample[3];
      }
      if (hazeColor) {
        const float haze = w0 * a.haze + w1 * b.haze + w2 * c.haze;
        r += (hazeColor[0] - r) * haze;
        g += (hazeColor[1] - g) * haze;
        bl += (hazeColor[2] - bl) * haze;
      }

      uint8_t* dst = &color_[at * 4];
      if (flags & kBlend) {
        if (alpha <= 0.0f) continue;
        const float ia = 1.0f - shading::saturate(alpha);
        dst[0] = toByte(r * alpha + dst[0] / 255.0f * ia);
        dst[1] = toByte(g * alpha + dst[1] / 255.0f * ia);
        dst[2] = toByte(bl * alpha + dst[2] / 255.0f * ia);
      } else {
        dst[0] = toByte(r);
        dst[1] = toByte(g);
        dst[2] = toByte(bl);
      }
      if (flags & kDepthWrite) depth_[at] = z;
    }
  }
}

bool SoftRenderer::projectPoint(const FrameScene& scene, const Vec3f& p, RasterVertex* out) const {
  const float* m = scene.viewProj;
  const float cx = m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3];
  const float cy = m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7];
  const float cz = m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11];
  const float cw = m[12] * p.x + m[13] * p.y + m[14] * p.z + m[15];
  out->x = cx; out->y = cy; out->z = cz; out->w = cw;
  return cw > 1e-5f;
}

// 2. Globe tiles -----------------------------------------------------------------------

void SoftRenderer::drawTiles(const FrameScene& scene) {
  const float haze[3] = {scene.atmosphereColor.r / 255.0f, scene.atmosphereColor.g / 255.0f, scene.atmosphereColor.b / 255.0f};
  std::vector<RasterVertex> transformed;
  for (const TileDraw& draw : scene.tiles) {
    const auto meshIt = meshes_.find(draw.mesh);
    if (meshIt == meshes_.end()) continue;
    const auto textureIt = textures_.find(draw.texture);
    const Texture* texture = textureIt != textures_.end() ? &textureIt->second : nullptr;
    const Mesh& mesh = meshIt->second;
    transformed.resize(mesh.vertices.size());
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
      const GlobeVertex& v = mesh.vertices[i];
      const Vec3f rel{draw.originRelEye.x + v.px, draw.originRelEye.y + v.py, draw.originRelEye.z + v.pz};
      RasterVertex& out = transformed[i];
      projectPoint(scene, rel, &out);
      out.u = v.u * draw.uvScale + draw.uvOffsetU;
      out.v = v.v * draw.uvScale + draw.uvOffsetV;
      out.r = out.g = out.b = out.a = 1.0f;
      // Rim haze: the surface normal is close enough to the direction from the Earth's centre.
      const Vec3f world{scene.eyeEcef.x + rel.x, scene.eyeEcef.y + rel.y, scene.eyeEcef.z + rel.z};
      const Vec3f n = normalize(world);
      const Vec3f toEye = normalize(Vec3f{-rel.x, -rel.y, -rel.z});
      out.haze = scene.atmosphereStrength * shading::rimHaze(dot(n, toEye));
    }
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
      const RasterVertex tri[3] = {transformed[mesh.indices[i]], transformed[mesh.indices[i + 1]], transformed[mesh.indices[i + 2]]};
      clipAndRaster(tri, texture, kDepthTest | kDepthWrite | kPerspective, haze);
    }
  }
}

// 3. Lines -----------------------------------------------------------------------------

void SoftRenderer::drawLines(const FrameScene& scene) {
  for (const LineStrip& strip : scene.lineStrips) {
    for (uint32_t i = 0; i + 1 < strip.count; ++i) {
      const LineVertex& la = scene.lineVertices[strip.first + i];
      const LineVertex& lb = scene.lineVertices[strip.first + i + 1];
      RasterVertex a, b;
      projectPoint(scene, la.posRelEye, &a);
      projectPoint(scene, lb.posRelEye, &b);
      // Clip the segment to the near plane.
      if (a.z < 0 && b.z < 0) continue;
      if (a.w <= 1e-5f && b.w <= 1e-5f) continue;
      const auto clipTo = [](RasterVertex& behind, const RasterVertex& front) {
        const float t = behind.z / (behind.z - front.z);
        behind.x += (front.x - behind.x) * t;
        behind.y += (front.y - behind.y) * t;
        behind.w += (front.w - behind.w) * t;
        behind.z = 0.0f;
      };
      if (a.z < 0) clipTo(a, b);
      else if (b.z < 0) clipTo(b, a);
      if (a.w <= 1e-5f || b.w <= 1e-5f) continue;

      const auto toScreen = [this](RasterVertex& v, Color c) {
        const float invW = 1.0f / v.w;
        v.x = (v.x * invW * 0.5f + 0.5f) * static_cast<float>(width_);
        v.y = (0.5f - v.y * invW * 0.5f) * static_cast<float>(height_);
        v.z *= invW;
        v.w = invW;
        v.u = v.v = 0;
        v.r = c.r / 255.0f; v.g = c.g / 255.0f; v.b = c.b / 255.0f; v.a = c.a / 255.0f;
        v.haze = 0;
      };
      toScreen(a, la.color);
      toScreen(b, lb.color);
      float nx = -(b.y - a.y), ny = b.x - a.x;
      const float len = std::sqrt(nx * nx + ny * ny);
      if (len < 1e-4f) continue;
      const float half = strip.widthPx * 0.5f / len;
      nx *= half; ny *= half;
      RasterVertex q[4] = {a, a, b, b};
      q[0].x += nx; q[0].y += ny;
      q[1].x -= nx; q[1].y -= ny;
      q[2].x -= nx; q[2].y -= ny;
      q[3].x += nx; q[3].y += ny;
      rasterTriangle(q[0], q[1], q[2], nullptr, kDepthTest | kBlend, nullptr);
      rasterTriangle(q[0], q[2], q[3], nullptr, kDepthTest | kBlend, nullptr);
    }
  }
}

// 4. Sprites ---------------------------------------------------------------------------

void SoftRenderer::drawSprites(const FrameScene& scene) {
  const auto textureIt = textures_.find(scene.atlas);
  const Texture* atlas = textureIt != textures_.end() ? &textureIt->second : nullptr;
  for (const Sprite& sprite : scene.sprites) {
    RasterVertex centre;
    if (!projectPoint(scene, sprite.posRelEye, &centre) || centre.z < 0) continue;
    const float sx = (centre.x / centre.w * 0.5f + 0.5f) * static_cast<float>(width_);
    const float sy = (0.5f - centre.y / centre.w * 0.5f) * static_cast<float>(height_);
    const float half = sprite.sizePx * 0.5f;
    const float c = std::cos(sprite.rotation), s = std::sin(sprite.rotation);
    const float corners[4][2] = {{-half, -half}, {half, -half}, {half, half}, {-half, half}};
    const float uvs[4][2] = {{sprite.u0, sprite.v0}, {sprite.u1, sprite.v0}, {sprite.u1, sprite.v1}, {sprite.u0, sprite.v1}};
    RasterVertex q[4];
    for (int i = 0; i < 4; ++i) {
      q[i].x = sx + corners[i][0] * c - corners[i][1] * s;
      q[i].y = sy + corners[i][0] * s + corners[i][1] * c;
      q[i].z = 0; q[i].w = 1;
      q[i].u = uvs[i][0]; q[i].v = uvs[i][1];
      q[i].r = sprite.color.r / 255.0f; q[i].g = sprite.color.g / 255.0f;
      q[i].b = sprite.color.b / 255.0f; q[i].a = sprite.color.a / 255.0f;
      q[i].haze = 0;
    }
    rasterTriangle(q[0], q[1], q[2], atlas, kBlend, nullptr);
    rasterTriangle(q[0], q[2], q[3], atlas, kBlend, nullptr);
  }
}

// 5. Visual style ----------------------------------------------------------------------

void SoftRenderer::applyStyle(const FrameScene& scene) {
  const int style = static_cast<int>(scene.style);
  if (style == 0) return;
  for (int y = 0; y < height_; ++y) {
    const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(height_);
    uint8_t* row = &color_[static_cast<size_t>(y) * static_cast<size_t>(width_) * 4];
    for (int x = 0; x < width_; ++x) {
      const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(width_);
      float r = row[x * 4] / 255.0f, g = row[x * 4 + 1] / 255.0f, b = row[x * 4 + 2] / 255.0f;
      shading::grade(style, u, v, scene.styleTime, static_cast<float>(height_), &r, &g, &b);
      row[x * 4] = toByte(r);
      row[x * 4 + 1] = toByte(g);
      row[x * 4 + 2] = toByte(b);
    }
  }
}

// 6. UI --------------------------------------------------------------------------------

void SoftRenderer::drawUi(const FrameScene& scene) {
  const auto textureIt = textures_.find(scene.atlas);
  const Texture* atlas = textureIt != textures_.end() ? &textureIt->second : nullptr;
  const auto convert = [](const UiVertex& v) {
    RasterVertex out;
    out.x = v.x; out.y = v.y; out.z = 0; out.w = 1;
    out.u = v.u; out.v = v.v;
    out.r = (v.rgba & 0xFF) / 255.0f;
    out.g = ((v.rgba >> 8) & 0xFF) / 255.0f;
    out.b = ((v.rgba >> 16) & 0xFF) / 255.0f;
    out.a = ((v.rgba >> 24) & 0xFF) / 255.0f;
    out.haze = 0;
    return out;
  };
  for (size_t i = 0; i + 2 < scene.uiIndices.size(); i += 3) {
    rasterTriangle(convert(scene.uiVertices[scene.uiIndices[i]]), convert(scene.uiVertices[scene.uiIndices[i + 1]]),
                   convert(scene.uiVertices[scene.uiIndices[i + 2]]), atlas, kBlend, nullptr);
  }
}

}  // namespace omni
