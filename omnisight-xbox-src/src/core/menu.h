// Controller-driven menus.
//
// A menu is a titled, scrolling list of rows. Exactly one row has focus; the
// D-pad or left stick moves it, A activates, left/right adjust a value, B goes
// back. Every row can describe itself in words, which is what screen narration
// reads — so anything reachable is also speakable.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/draw2d.h"
#include "core/input.h"

namespace omni {

struct Theme {
  Color panel, panelEdge, text, textDim, accent, accentText, focusFill, focusEdge, good, warn, bad, scrim;
  float focusEdgeWidth = 3.0f;

  static Theme standard();
  /** Pure black and white with a yellow focus: for the high-contrast setting. */
  static Theme highContrast();
};

struct MenuItem {
  enum class Kind { Action, Toggle, Choice, Slider, Info };

  Kind kind = Kind::Action;
  std::string id;      // stable across rebuilds; focus follows the id
  std::string label;
  std::string detail;  // optional second line (status, explanation)
  std::string value;   // shown at the right for Choice / Slider / Info
  bool on = false;     // Toggle state
  bool enabled = true;
  /** Tints the detail line: 0 normal, 1 good, 2 warning, 3 error. */
  int tone = 0;
  /** A pressed. For toggles this flips the value. */
  std::function<void()> activate;
  /** Left (-1) or right (+1) on a Choice or Slider. */
  std::function<void(int)> adjust;

  /** The row as a sentence for narration. */
  std::string spoken(int index, int count) const;
};

struct Menu {
  std::string title;
  std::string subtitle;
  std::vector<MenuItem> items;
  /** Shown in the footer: what A and B do here. */
  std::string hintA = "Select", hintB = "Back";
};

enum class MenuResult { None, Back };

class MenuState {
 public:
  /** Reset for a newly opened menu. */
  void open();
  /** The id of the focused row (empty when the menu has none). */
  const std::string& focusedId() const { return focusedId_; }
  void focus(const std::string& id) { focusedId_ = id; }

  /**
   * Apply one frame of input to `menu`. Returns Back when the player pressed B.
   * `announce` receives text to narrate when the focus or a value changes.
   */
  MenuResult handleInput(const Menu& menu, const InputFrame& input, const std::function<void(const std::string&)>& announce);

  /** Draw the menu as a panel anchored to the left of the safe area. */
  void draw(DrawList& dl, const Menu& menu, const Theme& theme, float safeLeft, float safeTop, float safeBottom,
            bool reduceMotion);

  /** Text to narrate when the menu first appears. */
  std::string openingAnnouncement(const Menu& menu) const;

 private:
  int focusedIndex(const Menu& menu) const;

  std::string focusedId_;
  float scroll_ = 0;        // virtual units scrolled
  bool announcedOpen_ = false;
};

/** Height of one row for the given text metrics, in virtual units. */
float menuRowHeight(const DrawList& dl, const MenuItem& item);

}  // namespace omni
