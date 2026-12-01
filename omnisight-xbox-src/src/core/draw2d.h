// 2D drawing for the HUD and menus. Callers work in "virtual" units — a
// 1920x1080 canvas — and the list converts to output pixels, so layout code is
// the same on a 1440p Series S and a 4K Series X.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/atlas.h"
#include "render/scene.h"

namespace omni {

enum class TextAlign { Left, Center, Right };

class DrawList {
 public:
  /** Start a frame. `scale` is output height / 1080. */
  void begin(FrameScene* scene, const Atlas* atlas, float scale);

  float scale() const { return scale_; }
  const Atlas& atlas() const { return *atlas_; }

  /** Solid rectangle; x, y, w, h in virtual units. */
  void rect(float x, float y, float w, float h, Color color);
  /** Rectangle outline drawn inside the given bounds. */
  void frame(float x, float y, float w, float h, float thickness, Color color);
  /** An icon centred at (cx, cy), `size` virtual units across, optionally rotated (radians clockwise). */
  void icon(Icon icon, float cx, float cy, float size, Color color, float rotation = 0.0f);

  /**
   * One line of text. (x, y) is the left/centre/right end of the baseline's
   * top: y is the top of the line box. Returns the advance in virtual units.
   */
  float text(FontFace face, float x, float y, std::string_view utf8, Color color, TextAlign align = TextAlign::Left);
  /** Like `text`, but truncates with an ellipsis to fit `maxWidth` virtual units. */
  float textFit(FontFace face, float x, float y, float maxWidth, std::string_view utf8, Color color);

  /**
   * Break text into at most `maxLines` lines no wider than `maxWidth` virtual
   * units, at spaces. The last line ends with an ellipsis when text is left over.
   */
  std::vector<std::string> wrap(FontFace face, std::string_view utf8, float maxWidth, int maxLines) const;

  /** Text width / line height in virtual units. */
  float textWidth(FontFace face, std::string_view utf8) const;
  float lineHeight(FontFace face) const;

 private:
  void quad(float x0, float y0, float x1, float y1, const UvRect& uv, Color color);  // output pixels

  FrameScene* scene_ = nullptr;
  const Atlas* atlas_ = nullptr;
  float scale_ = 1.0f;
};

}  // namespace omni
