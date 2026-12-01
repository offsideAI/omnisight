// The one texture the UI and the map symbols share: three font faces, the
// icon set, and a white texel for solid fills. Baked on the CPU at start-up
// (and again when the text-size setting or output resolution changes), so the
// same pixels reach every renderer.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/math.h"

namespace omni {

enum class FontFace : int { Small = 0, Body = 1, Heading = 2, Count = 3 };

enum class Icon : int {
  Plane = 0,     // civil aircraft, nose up
  Jet,           // military aircraft, nose up
  Satellite,
  Quake,
  Datacenter,
  Dam,
  Airport,
  Dot,           // filled disc
  Ring,          // selection ring
  Diamond,
  Glow,          // soft star
  ChevronRight,
  Check,
  Reticle,
  Count,
};

struct UvRect {
  float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};

struct Glyph {
  UvRect uv;
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // quad offsets from the pen position, pixels
  float advance = 0;                     // pixels
};

struct FontMetrics {
  float pixelSize = 0;
  float ascent = 0, descent = 0, lineHeight = 0;  // pixels; descent is positive
};

class Atlas {
 public:
  /**
   * Bake the atlas. `regularTtf` / `boldTtf` are whole font files. `pixelScale`
   * is output height / 1080; `textScale` is the accessibility text-size
   * setting (1.0 to 2.0). Returns false when a font cannot be read.
   */
  bool build(const std::vector<uint8_t>& regularTtf, const std::vector<uint8_t>& boldTtf, float pixelScale,
             float textScale, std::string* error = nullptr);

  int width() const { return width_; }
  int height() const { return height_; }
  const std::vector<uint8_t>& pixels() const { return pixels_; }  // RGBA8

  const FontMetrics& metrics(FontFace face) const { return faces_[static_cast<int>(face)].metrics; }
  /** The glyph for a code point, or the fallback box when the font lacks it. */
  const Glyph& glyph(FontFace face, uint32_t codepoint) const;
  /** Width of a UTF-8 string in pixels. */
  float measure(FontFace face, std::string_view utf8) const;

  UvRect icon(Icon icon) const { return icons_[static_cast<int>(icon)]; }
  /** A texel that is opaque white, for untextured fills. */
  UvRect white() const { return white_; }

  /** Virtual font sizes at 1080p and 100% text, in pixels. */
  static float baseSize(FontFace face);

 private:
  struct Face {
    FontMetrics metrics;
    std::unordered_map<uint32_t, Glyph> glyphs;
    Glyph fallback;
  };

  int width_ = 0, height_ = 0;
  std::vector<uint8_t> pixels_;
  Face faces_[static_cast<int>(FontFace::Count)];
  UvRect icons_[static_cast<int>(Icon::Count)];
  UvRect white_;
};

/** Decode the next UTF-8 code point, advancing `i`. Malformed bytes yield U+FFFD. */
uint32_t nextCodepoint(std::string_view s, size_t* i);

/** Coverage (0..1) of an icon at a point in its [-1,1] square; exposed for tests. */
float iconCoverage(Icon icon, float x, float y);

}  // namespace omni
