#include "core/draw2d.h"

#include <string>

namespace omni {

void DrawList::begin(FrameScene* scene, const Atlas* atlas, float scale) {
  scene_ = scene;
  atlas_ = atlas;
  scale_ = scale;
}

void DrawList::quad(float x0, float y0, float x1, float y1, const UvRect& uv, Color color) {
  const uint32_t base = static_cast<uint32_t>(scene_->uiVertices.size());
  const uint32_t rgba = color.packed();
  scene_->uiVertices.push_back({x0, y0, uv.u0, uv.v0, rgba});
  scene_->uiVertices.push_back({x1, y0, uv.u1, uv.v0, rgba});
  scene_->uiVertices.push_back({x1, y1, uv.u1, uv.v1, rgba});
  scene_->uiVertices.push_back({x0, y1, uv.u0, uv.v1, rgba});
  for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) scene_->uiIndices.push_back(base + i);
}

void DrawList::rect(float x, float y, float w, float h, Color color) {
  if (w <= 0 || h <= 0 || color.a == 0) return;
  // Snap to whole pixels: panel edges stay crisp at every output resolution.
  const float x0 = std::round(x * scale_), y0 = std::round(y * scale_);
  const float x1 = std::round((x + w) * scale_), y1 = std::round((y + h) * scale_);
  quad(x0, y0, x1, y1, atlas_->white(), color);
}

void DrawList::frame(float x, float y, float w, float h, float t, Color color) {
  rect(x, y, w, t, color);
  rect(x, y + h - t, w, t, color);
  rect(x, y + t, t, h - 2 * t, color);
  rect(x + w - t, y + t, t, h - 2 * t, color);
}

void DrawList::icon(Icon icon, float cx, float cy, float size, Color color, float rotation) {
  const UvRect uv = atlas_->icon(icon);
  const float half = size * 0.5f * scale_;
  const float px = cx * scale_, py = cy * scale_;
  if (rotation == 0.0f) {
    quad(px - half, py - half, px + half, py + half, uv, color);
    return;
  }
  const float c = std::cos(rotation), s = std::sin(rotation);
  const uint32_t base = static_cast<uint32_t>(scene_->uiVertices.size());
  const uint32_t rgba = color.packed();
  const float corners[4][2] = {{-half, -half}, {half, -half}, {half, half}, {-half, half}};
  const float uvs[4][2] = {{uv.u0, uv.v0}, {uv.u1, uv.v0}, {uv.u1, uv.v1}, {uv.u0, uv.v1}};
  for (int i = 0; i < 4; ++i) {
    const float rx = corners[i][0] * c - corners[i][1] * s;
    const float ry = corners[i][0] * s + corners[i][1] * c;
    scene_->uiVertices.push_back({px + rx, py + ry, uvs[i][0], uvs[i][1], rgba});
  }
  for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) scene_->uiIndices.push_back(base + i);
}

float DrawList::textWidth(FontFace face, std::string_view utf8) const {
  return atlas_->measure(face, utf8) / scale_;
}

float DrawList::lineHeight(FontFace face) const {
  return atlas_->metrics(face).lineHeight / scale_;
}

float DrawList::text(FontFace face, float x, float y, std::string_view utf8, Color color, TextAlign align) {
  const float widthPx = atlas_->measure(face, utf8);
  float penX = x * scale_;
  if (align == TextAlign::Center) penX -= widthPx * 0.5f;
  else if (align == TextAlign::Right) penX -= widthPx;
  penX = std::round(penX);
  const float baseline = std::round(y * scale_ + atlas_->metrics(face).ascent);
  for (size_t i = 0; i < utf8.size();) {
    const Glyph& g = atlas_->glyph(face, nextCodepoint(utf8, &i));
    if (g.x1 > g.x0 && color.a != 0) quad(penX + g.x0, baseline + g.y0, penX + g.x1, baseline + g.y1, g.uv, color);
    penX += g.advance;
  }
  return widthPx / scale_;
}

std::vector<std::string> DrawList::wrap(FontFace face, std::string_view utf8, float maxWidth, int maxLines) const {
  std::vector<std::string> lines;
  std::string current;
  size_t at = 0;
  while (at < utf8.size()) {
    size_t end = utf8.find(' ', at);
    if (end == std::string_view::npos) end = utf8.size();
    const std::string word(utf8.substr(at, end - at));
    at = end + 1;
    if (word.empty()) continue;
    const std::string candidate = current.empty() ? word : current + " " + word;
    if (current.empty() || textWidth(face, candidate) <= maxWidth) {
      current = candidate;
      continue;
    }
    lines.push_back(current);
    current = word;
    if (static_cast<int>(lines.size()) == maxLines) {
      // Out of lines with words left over: mark the cut on the last line kept.
      lines.back() += "\xE2\x80\xA6";
      return lines;
    }
  }
  if (!current.empty()) lines.push_back(current);
  return lines;
}

float DrawList::textFit(FontFace face, float x, float y, float maxWidth, std::string_view utf8, Color color) {
  if (textWidth(face, utf8) <= maxWidth) return text(face, x, y, utf8, color);
  static constexpr std::string_view kEllipsis = "\xE2\x80\xA6";
  const float budget = maxWidth * scale_ - atlas_->measure(face, kEllipsis);
  float width = 0;
  size_t end = 0;
  for (size_t i = 0; i < utf8.size();) {
    const size_t start = i;
    const float advance = atlas_->glyph(face, nextCodepoint(utf8, &i)).advance;
    if (width + advance > budget) break;
    width += advance;
    end = i;
    (void)start;
  }
  std::string clipped(utf8.substr(0, end));
  while (!clipped.empty() && clipped.back() == ' ') clipped.pop_back();
  clipped += kEllipsis;
  return text(face, x, y, clipped, color);
}

}  // namespace omni
