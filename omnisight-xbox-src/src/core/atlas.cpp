#include "core/atlas.h"

#include <cstring>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_truetype.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace omni {

uint32_t nextCodepoint(std::string_view s, size_t* i) {
  const auto byte = [&](size_t k) { return static_cast<uint8_t>(s[k]); };
  const uint8_t c = byte(*i);
  if (c < 0x80) {
    ++*i;
    return c;
  }
  int extra = 0;
  uint32_t cp = 0;
  if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1Fu; }
  else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0Fu; }
  else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07u; }
  else { ++*i; return 0xFFFD; }
  if (*i + static_cast<size_t>(extra) >= s.size()) {
    // Truncated sequence at the end of the string.
    *i = s.size();
    return 0xFFFD;
  }
  for (int k = 1; k <= extra; ++k) {
    const uint8_t n = byte(*i + static_cast<size_t>(k));
    if ((n & 0xC0) != 0x80) { ++*i; return 0xFFFD; }
    cp = (cp << 6) | (n & 0x3Fu);
  }
  *i += static_cast<size_t>(extra) + 1;
  return cp;
}

float Atlas::baseSize(FontFace face) {
  // Chosen for a television viewed from the sofa: Xbox guidance asks for text
  // no smaller than roughly 26 px at 1080p for body copy.
  switch (face) {
    case FontFace::Small: return 22.0f;
    case FontFace::Body: return 28.0f;
    case FontFace::Heading: return 38.0f;
    default: return 28.0f;
  }
}

// ---- Icons ----------------------------------------------------------------------

namespace {

struct P {
  float x, y;
};

bool inPolygon(const P* pts, int n, float x, float y) {
  bool inside = false;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    if (((pts[i].y > y) != (pts[j].y > y)) &&
        (x < (pts[j].x - pts[i].x) * (y - pts[i].y) / (pts[j].y - pts[i].y) + pts[i].x)) {
      inside = !inside;
    }
  }
  return inside;
}

/** A shape drawn for x >= 0 and mirrored across the vertical axis. */
bool inMirrored(const P* half, int n, float x, float y) {
  return inPolygon(half, n, std::fabs(x), y);
}

bool planeShape(float x, float y) {
  static const P half[] = {{0, -0.95f}, {0.12f, -0.6f}, {0.12f, -0.15f}, {0.94f, 0.32f}, {0.94f, 0.5f},
                           {0.12f, 0.28f}, {0.1f, 0.62f}, {0.4f, 0.86f}, {0.4f, 0.96f}, {0, 0.86f}};
  return inMirrored(half, 10, x, y);
}

bool jetShape(float x, float y) {
  static const P half[] = {{0, -0.95f}, {0.16f, -0.3f}, {0.88f, 0.55f}, {0.88f, 0.72f},
                           {0.26f, 0.62f}, {0.32f, 0.95f}, {0, 0.8f}};
  return inMirrored(half, 7, x, y);
}

}  // namespace

float iconCoverage(Icon icon, float x, float y) {
  const float r = std::sqrt(x * x + y * y);
  switch (icon) {
    case Icon::Plane:
      return planeShape(x, y) ? 1.0f : 0.0f;
    case Icon::Jet:
      return jetShape(x, y) ? 1.0f : 0.0f;
    case Icon::Satellite: {
      // Body with two solar panels, turned 35 degrees so it never reads as a plus sign.
      const float c = 0.8192f, s = 0.5736f;
      const float rx = x * c + y * s, ry = -x * s + y * c;
      const float ax = std::fabs(rx), ay = std::fabs(ry);
      const bool body = ax < 0.24f && ay < 0.24f;
      const bool boom = ax < 0.4f && ay < 0.05f;
      const bool panel = ax > 0.36f && ax < 0.96f && ay < 0.3f;
      return body || boom || panel ? 1.0f : 0.0f;
    }
    case Icon::Quake:
      return (r < 0.2f || (r > 0.44f && r < 0.58f) || (r > 0.8f && r < 0.94f)) ? 1.0f : 0.0f;
    case Icon::Datacenter: {
      if (std::fabs(x) > 0.8f) return 0.0f;
      const bool bar = (y > -0.78f && y < -0.36f) || (y > -0.21f && y < 0.21f) || (y > 0.36f && y < 0.78f);
      // A status light notched out of each rack bar.
      const float by = y < -0.3f ? y + 0.57f : (y > 0.3f ? y - 0.57f : y);
      const bool light = std::fabs(x - 0.55f) < 0.09f && std::fabs(by) < 0.09f;
      return bar && !light ? 1.0f : 0.0f;
    }
    case Icon::Dam: {
      static const P wall[] = {{-0.92f, 0.72f}, {-0.5f, -0.7f}, {0.5f, -0.7f}, {0.92f, 0.72f}};
      const bool gate = std::fabs(x) < 0.16f && y > 0.1f;
      return inPolygon(wall, 4, x, y) && !gate ? 1.0f : 0.0f;
    }
    case Icon::Airport:
      return r < 0.95f && !planeShape(x / 0.7f, y / 0.7f) ? 1.0f : 0.0f;
    case Icon::Dot:
      return r < 0.62f ? 1.0f : 0.0f;
    case Icon::Ring:
      return r > 0.76f && r < 0.95f ? 1.0f : 0.0f;
    case Icon::Diamond:
      return std::fabs(x) + std::fabs(y) < 0.9f ? 1.0f : 0.0f;
    case Icon::Glow: {
      const float t = clampValue(1.0f - r, 0.0f, 1.0f);
      return t * t;
    }
    case Icon::ChevronRight: {
      static const P pts[] = {{-0.35f, -0.8f}, {0.05f, -0.8f}, {0.6f, 0}, {0.05f, 0.8f}, {-0.35f, 0.8f}, {0.2f, 0}};
      return inPolygon(pts, 6, x, y) ? 1.0f : 0.0f;
    }
    case Icon::Check: {
      static const P pts[] = {{-0.85f, 0.05f}, {-0.55f, -0.25f}, {-0.2f, 0.15f}, {0.6f, -0.75f}, {0.9f, -0.45f}, {-0.2f, 0.8f}};
      return inPolygon(pts, 6, x, y) ? 1.0f : 0.0f;
    }
    case Icon::Reticle: {
      const bool ring = r > 0.62f && r < 0.72f;
      // Gaps at the diagonals keep the centre readable over busy imagery.
      const bool gap = std::fabs(std::fabs(x) - std::fabs(y)) < 0.22f;
      const bool tick = (std::fabs(x) < 0.045f || std::fabs(y) < 0.045f) && r > 0.72f && r < 0.98f;
      return (ring && !gap) || tick || r < 0.07f ? 1.0f : 0.0f;
    }
    default:
      return 0.0f;
  }
}

// ---- Atlas ----------------------------------------------------------------------

namespace {

const int kExtraCodepoints[] = {0x2013, 0x2014, 0x2026, 0x2022, 0x2190, 0x2191, 0x2192, 0x2193, 0x25B2, 0x25BC, 0x2713};
constexpr int kExtraCount = static_cast<int>(sizeof(kExtraCodepoints) / sizeof(kExtraCodepoints[0]));

}  // namespace

bool Atlas::build(const std::vector<uint8_t>& regularTtf, const std::vector<uint8_t>& boldTtf, float pixelScale,
                  float textScale, std::string* error) {
  const auto fail = [&](const char* message) {
    if (error) *error = message;
    return false;
  };
  if (regularTtf.empty() || boldTtf.empty()) return fail("font data missing");

  const int iconCell = std::max(32, static_cast<int>(std::lround(64.0f * pixelScale)));
  const int iconPad = 2;
  const int iconCount = static_cast<int>(Icon::Count);

  float sizes[3];
  for (int f = 0; f < 3; ++f) sizes[f] = baseSize(static_cast<FontFace>(f)) * pixelScale * textScale;

  static const int kCandidates[][2] = {{1024, 1024}, {2048, 1024}, {2048, 2048}, {4096, 2048}, {4096, 4096}};
  std::vector<uint8_t> coverage;
  // ASCII; Latin-1 Supplement and Latin Extended-A (place names); a few symbols.
  constexpr int kLatinCount = 224;  // U+00A0..U+017F
  static stbtt_packedchar ascii[3][95], latin[3][kLatinCount], extra[3][kExtraCount];
  bool packed = false;
  int fontRegionHeight = 0, iconsPerRow = 0, iconRows = 0;

  for (const auto& candidate : kCandidates) {
    width_ = candidate[0];
    height_ = candidate[1];
    iconsPerRow = std::max(1, (width_ - iconPad) / (iconCell + iconPad));
    iconRows = (iconCount + iconsPerRow - 1) / iconsPerRow;
    const int iconRegion = iconRows * (iconCell + iconPad) + iconPad + 4;  // +4 for the white block
    fontRegionHeight = height_ - iconRegion;
    if (fontRegionHeight < 64) continue;

    coverage.assign(static_cast<size_t>(width_) * static_cast<size_t>(fontRegionHeight), 0);
    stbtt_pack_context context;
    if (!stbtt_PackBegin(&context, coverage.data(), width_, fontRegionHeight, 0, 2, nullptr)) continue;
    stbtt_PackSetOversampling(&context, 2, 1);
    bool ok = true;
    for (int f = 0; f < 3 && ok; ++f) {
      const std::vector<uint8_t>& ttf = f == static_cast<int>(FontFace::Heading) ? boldTtf : regularTtf;
      stbtt_pack_range ranges[3] = {};
      ranges[0].font_size = STBTT_POINT_SIZE(sizes[f]);
      ranges[0].first_unicode_codepoint_in_range = 32;
      ranges[0].num_chars = 95;
      ranges[0].chardata_for_range = ascii[f];
      ranges[1].font_size = STBTT_POINT_SIZE(sizes[f]);
      ranges[1].first_unicode_codepoint_in_range = 160;
      ranges[1].num_chars = kLatinCount;
      ranges[1].chardata_for_range = latin[f];
      ranges[2].font_size = STBTT_POINT_SIZE(sizes[f]);
      ranges[2].array_of_unicode_codepoints = const_cast<int*>(kExtraCodepoints);
      ranges[2].num_chars = kExtraCount;
      ranges[2].chardata_for_range = extra[f];
      ok = stbtt_PackFontRanges(&context, ttf.data(), 0, ranges, 3) != 0;
    }
    stbtt_PackEnd(&context);
    if (ok) {
      packed = true;
      break;
    }
  }
  if (!packed) return fail("glyphs do not fit the largest atlas");

  pixels_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4, 0);
  // Fonts: white with coverage in alpha.
  for (int y = 0; y < fontRegionHeight; ++y) {
    for (int x = 0; x < width_; ++x) {
      const uint8_t a = coverage[static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)];
      uint8_t* p = &pixels_[(static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)) * 4];
      p[0] = p[1] = p[2] = 255;
      p[3] = a;
    }
  }

  const float invW = 1.0f / static_cast<float>(width_), invH = 1.0f / static_cast<float>(height_);
  for (int f = 0; f < 3; ++f) {
    Face& face = faces_[f];
    face.glyphs.clear();
    const std::vector<uint8_t>& ttf = f == static_cast<int>(FontFace::Heading) ? boldTtf : regularTtf;
    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0))) return fail("font is not readable");
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);
    const float scale = stbtt_ScaleForMappingEmToPixels(&info, sizes[f]);
    face.metrics.pixelSize = sizes[f];
    face.metrics.ascent = static_cast<float>(ascent) * scale;
    face.metrics.descent = static_cast<float>(-descent) * scale;
    face.metrics.lineHeight = static_cast<float>(ascent - descent + lineGap) * scale;

    const auto add = [&](uint32_t codepoint, const stbtt_packedchar& pc) {
      Glyph g;
      g.uv = {pc.x0 * invW, pc.y0 * invH, pc.x1 * invW, pc.y1 * invH};
      g.x0 = pc.xoff;
      g.y0 = pc.yoff;
      g.x1 = pc.xoff2;
      g.y1 = pc.yoff2;
      g.advance = pc.xadvance;
      face.glyphs[codepoint] = g;
    };
    for (int i = 0; i < 95; ++i) add(static_cast<uint32_t>(32 + i), ascii[f][i]);
    for (int i = 0; i < kLatinCount; ++i) add(static_cast<uint32_t>(160 + i), latin[f][i]);
    for (int i = 0; i < kExtraCount; ++i) {
      // Skip code points the font lacks so they fall back to '?' rather than a blank.
      if (stbtt_FindGlyphIndex(&info, kExtraCodepoints[i]) != 0) add(static_cast<uint32_t>(kExtraCodepoints[i]), extra[f][i]);
    }
    face.fallback = face.glyphs[static_cast<uint32_t>('?')];
  }

  // White block, 4x4, sampled at its centre so filtering never bleeds.
  const int whiteY = fontRegionHeight;
  for (int y = 0; y < 4; ++y) {
    for (int x = 0; x < 4; ++x) {
      uint8_t* p = &pixels_[(static_cast<size_t>(whiteY + y) * static_cast<size_t>(width_) + static_cast<size_t>(x)) * 4];
      p[0] = p[1] = p[2] = p[3] = 255;
    }
  }
  white_ = {2.0f * invW, (whiteY + 2.0f) * invH, 2.0f * invW, (whiteY + 2.0f) * invH};

  // Icons, supersampled 4x4.
  const int iconTop = fontRegionHeight + 4 + iconPad;
  for (int i = 0; i < iconCount; ++i) {
    const int cx = iconPad + (i % iconsPerRow) * (iconCell + iconPad);
    const int cy = iconTop + (i / iconsPerRow) * (iconCell + iconPad);
    for (int y = 0; y < iconCell; ++y) {
      for (int x = 0; x < iconCell; ++x) {
        float sum = 0;
        for (int sy = 0; sy < 4; ++sy) {
          for (int sx = 0; sx < 4; ++sx) {
            // Keep a one-pixel empty border inside the cell so bilinear sampling stays clean.
            const float fx = ((x + (sx + 0.5f) / 4.0f) / iconCell) * 2.0f - 1.0f;
            const float fy = ((y + (sy + 0.5f) / 4.0f) / iconCell) * 2.0f - 1.0f;
            const float margin = 1.0f - 2.0f / iconCell;
            sum += iconCoverage(static_cast<Icon>(i), fx / margin, fy / margin);
          }
        }
        uint8_t* p = &pixels_[(static_cast<size_t>(cy + y) * static_cast<size_t>(width_) + static_cast<size_t>(cx + x)) * 4];
        p[0] = p[1] = p[2] = 255;
        p[3] = static_cast<uint8_t>(std::lround(clampValue(sum / 16.0f, 0.0f, 1.0f) * 255.0f));
      }
    }
    icons_[i] = {cx * invW, cy * invH, (cx + iconCell) * invW, (cy + iconCell) * invH};
  }
  return true;
}

const Glyph& Atlas::glyph(FontFace face, uint32_t codepoint) const {
  const Face& f = faces_[static_cast<int>(face)];
  const auto it = f.glyphs.find(codepoint);
  return it != f.glyphs.end() ? it->second : f.fallback;
}

float Atlas::measure(FontFace face, std::string_view utf8) const {
  float width = 0;
  for (size_t i = 0; i < utf8.size();) width += glyph(face, nextCodepoint(utf8, &i)).advance;
  return width;
}

}  // namespace omni
