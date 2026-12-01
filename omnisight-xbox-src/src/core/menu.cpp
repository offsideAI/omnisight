#include "core/menu.h"

namespace omni {

Theme Theme::standard() {
  Theme t;
  t.panel = Color::hex(0x0a0f16, 235);
  t.panelEdge = Color::hex(0x2a3b4d);
  t.text = Color::hex(0xf2f6fa);
  t.textDim = Color::hex(0xa9b8c6);
  t.accent = Color::hex(0x4fe3ff);
  t.accentText = Color::hex(0x04141a);
  t.focusFill = Color::hex(0x12384a);
  t.focusEdge = Color::hex(0x4fe3ff);
  t.good = Color::hex(0x6fe39a);
  t.warn = Color::hex(0xffcf5c);
  t.bad = Color::hex(0xff7a7a);
  t.scrim = Color::hex(0x000000, 110);
  return t;
}

Theme Theme::highContrast() {
  Theme t;
  t.panel = Color::hex(0x000000, 255);
  t.panelEdge = Color::hex(0xffffff);
  t.text = Color::hex(0xffffff);
  t.textDim = Color::hex(0xffffff);
  t.accent = Color::hex(0xffff00);
  t.accentText = Color::hex(0x000000);
  t.focusFill = Color::hex(0x000000);
  t.focusEdge = Color::hex(0xffff00);
  t.good = Color::hex(0xffffff);
  t.warn = Color::hex(0xffff00);
  t.bad = Color::hex(0xffff00);
  t.scrim = Color::hex(0x000000, 200);
  t.focusEdgeWidth = 5.0f;
  return t;
}

std::string MenuItem::spoken(int index, int count) const {
  std::string text = label;
  switch (kind) {
    case Kind::Toggle:
      text += on ? ", switch, on" : ", switch, off";
      break;
    case Kind::Choice:
      text += ", " + value + ", choice, use left and right to change";
      break;
    case Kind::Slider:
      text += ", " + value + ", slider, use left and right to change";
      break;
    case Kind::Action:
      text += ", button";
      break;
    case Kind::Info:
      if (!value.empty()) text += ", " + value;
      break;
  }
  if (!enabled) text += ", unavailable";
  if (!detail.empty()) text += ". " + detail;
  if (count > 1) text += ". " + std::to_string(index + 1) + " of " + std::to_string(count);
  return text;
}

void MenuState::open() {
  focusedId_.clear();
  scroll_ = 0;
  announcedOpen_ = false;
}

int MenuState::focusedIndex(const Menu& menu) const {
  for (size_t i = 0; i < menu.items.size(); ++i) {
    if (menu.items[i].id == focusedId_) return static_cast<int>(i);
  }
  return menu.items.empty() ? -1 : 0;
}

std::string MenuState::openingAnnouncement(const Menu& menu) const {
  std::string text = menu.title;
  if (!menu.subtitle.empty()) text += ". " + menu.subtitle;
  const int index = focusedIndex(menu);
  if (index >= 0) text += ". " + menu.items[static_cast<size_t>(index)].spoken(index, static_cast<int>(menu.items.size()));
  return text;
}

MenuResult MenuState::handleInput(const Menu& menu, const InputFrame& input,
                                  const std::function<void(const std::string&)>& announce) {
  const int count = static_cast<int>(menu.items.size());
  int index = focusedIndex(menu);
  if (index >= 0 && focusedId_ != menu.items[static_cast<size_t>(index)].id) {
    // The focused row vanished (a list refreshed): settle on the nearest survivor.
    focusedId_ = menu.items[static_cast<size_t>(index)].id;
  }

  if (input.wasPressed(kButtonB)) return MenuResult::Back;
  if (count == 0) return MenuResult::None;

  if (input.navY != 0) {
    // Wrap at the ends: on a long list the other end is one press away.
    index = (index + input.navY + count) % count;
    focusedId_ = menu.items[static_cast<size_t>(index)].id;
    announce(menu.items[static_cast<size_t>(index)].spoken(index, count));
    return MenuResult::None;
  }

  const MenuItem& item = menu.items[static_cast<size_t>(index)];
  if (input.navX != 0 && item.enabled && item.adjust &&
      (item.kind == MenuItem::Kind::Choice || item.kind == MenuItem::Kind::Slider)) {
    item.adjust(input.navX);
    return MenuResult::None;  // the app announces the new value after it rebuilds the menu
  }
  if (input.wasPressed(kButtonA)) {
    if (!item.enabled) {
      announce(item.label + ", unavailable");
    } else if (item.kind == MenuItem::Kind::Choice && item.adjust) {
      item.adjust(+1);  // A steps a choice forward, so it never needs the D-pad
    } else if (item.activate) {
      item.activate();
    }
  }
  return MenuResult::None;
}

namespace {

constexpr float kPanelPad = 24.0f;
constexpr int kDetailLines = 3;

/** The panel widens with the text-size setting, up to about half the screen. */
float panelWidth(const DrawList& dl) {
  return clampValue(600.0f * dl.lineHeight(FontFace::Body) / 36.0f, 600.0f, 940.0f);
}

float detailWidth(const DrawList& dl) {
  return panelWidth(dl) - 2 * kPanelPad - 8.0f;
}

}  // namespace

float menuRowHeight(const DrawList& dl, const MenuItem& item) {
  float h = dl.lineHeight(FontFace::Body) + 20.0f;
  if (!item.detail.empty()) {
    const size_t lines = dl.wrap(FontFace::Small, item.detail, detailWidth(dl), kDetailLines).size();
    h += static_cast<float>(lines) * dl.lineHeight(FontFace::Small) + 2.0f;
  }
  return h;
}

void MenuState::draw(DrawList& dl, const Menu& menu, const Theme& theme, float safeLeft, float safeTop,
                     float safeBottom, bool reduceMotion) {
  (void)reduceMotion;  // scrolling is instant for everyone: rows never slide
  const float pad = kPanelPad;
  const float width = panelWidth(dl);
  const float x = safeLeft, y = safeTop;
  const float height = safeBottom - safeTop;

  dl.rect(x, y, width, height, theme.panel);
  dl.frame(x, y, width, height, 2.0f, theme.panelEdge);

  float cursor = y + pad;
  dl.textFit(FontFace::Heading, x + pad, cursor, width - 2 * pad, menu.title, theme.text);
  cursor += dl.lineHeight(FontFace::Heading) + 4.0f;
  if (!menu.subtitle.empty()) {
    for (const std::string& line : dl.wrap(FontFace::Small, menu.subtitle, width - 2 * pad, 2)) {
      dl.text(FontFace::Small, x + pad, cursor, line, theme.textDim);
      cursor += dl.lineHeight(FontFace::Small);
    }
    cursor += 4.0f;
  }
  cursor += 8.0f;
  dl.rect(x + pad, cursor, width - 2 * pad, 2.0f, theme.panelEdge);
  cursor += 10.0f;

  const float footerHeight = dl.lineHeight(FontFace::Small) + 2 * 14.0f;
  const float listTop = cursor;
  const float listBottom = y + height - footerHeight;
  const float listHeight = listBottom - listTop;

  // Keep the focused row inside the visible window. The list always scrolls by
  // whole rows, so the first visible row sits exactly at the top and no row is
  // ever shown cut in half.
  const int focused = focusedIndex(menu);
  std::vector<float> tops;
  float total = 0;
  for (const MenuItem& item : menu.items) {
    tops.push_back(total);
    total += menuRowHeight(dl, item);
  }
  if (focused >= 0) {
    const float focusTop = tops[static_cast<size_t>(focused)];
    const float focusBottom = static_cast<size_t>(focused) + 1 < tops.size() ? tops[static_cast<size_t>(focused) + 1] : total;
    if (focusTop < scroll_) {
      scroll_ = focusTop;
    } else if (focusBottom > scroll_ + listHeight) {
      // The earliest row that can be first while the focused row still fits.
      for (float top : tops) {
        if (focusBottom - top <= listHeight) {
          scroll_ = top;
          break;
        }
      }
    }
  }
  if (total <= listHeight) scroll_ = 0;

  float rowY = listTop - scroll_;
  for (size_t i = 0; i < menu.items.size(); ++i) {
    const MenuItem& item = menu.items[i];
    const float h = menuRowHeight(dl, item);
    const bool visible = rowY >= listTop - 0.5f && rowY + h <= listBottom + 0.5f;
    if (visible) {
      const bool isFocused = static_cast<int>(i) == focused;
      const float rowX = x + 10.0f, rowW = width - 20.0f;
      if (isFocused) {
        dl.rect(rowX, rowY, rowW, h - 4.0f, theme.focusFill);
        dl.frame(rowX, rowY, rowW, h - 4.0f, theme.focusEdgeWidth, theme.focusEdge);
      }
      const Color labelColor = item.enabled ? theme.text : theme.textDim;
      const float textX = x + pad + 4.0f;
      const float textY = rowY + 8.0f;

      // Right-hand value, measured first so the label can be clipped to what is left.
      std::string valueText;
      Color valueColor = theme.accent;
      if (item.kind == MenuItem::Kind::Toggle) {
        valueText = item.on ? "On" : "Off";
        valueColor = item.on ? theme.accent : theme.textDim;
      } else if (item.kind == MenuItem::Kind::Choice || item.kind == MenuItem::Kind::Slider) {
        valueText = isFocused ? "< " + item.value + " >" : item.value;
      } else if (item.kind == MenuItem::Kind::Info) {
        valueText = item.value;
        valueColor = theme.text;
      }
      const float valueWidth = valueText.empty() ? 0.0f : dl.textWidth(FontFace::Body, valueText);
      const float rightEdge = x + width - pad - 4.0f;
      float labelWidth = rightEdge - textX - (valueWidth > 0 ? valueWidth + 20.0f : 0.0f);
      if (item.kind == MenuItem::Kind::Toggle && item.on) labelWidth -= 34.0f;
      dl.textFit(FontFace::Body, textX, textY, std::max(80.0f, labelWidth), item.label, labelColor);
      if (!valueText.empty()) {
        dl.text(FontFace::Body, rightEdge, textY, valueText, valueColor, TextAlign::Right);
        if (item.kind == MenuItem::Kind::Toggle && item.on) {
          // A tick as well as the word: state is never carried by colour alone.
          dl.icon(Icon::Check, rightEdge - valueWidth - 20.0f, textY + dl.lineHeight(FontFace::Body) * 0.5f, 24.0f, valueColor);
        }
      } else if (item.kind == MenuItem::Kind::Action && isFocused) {
        dl.icon(Icon::ChevronRight, rightEdge - 10.0f, textY + dl.lineHeight(FontFace::Body) * 0.5f, 22.0f, theme.accent);
      }
      if (!item.detail.empty()) {
        Color tone = theme.textDim;
        if (item.tone == 1) tone = theme.good;
        else if (item.tone == 2) tone = theme.warn;
        else if (item.tone == 3) tone = theme.bad;
        float detailY = textY + dl.lineHeight(FontFace::Body) + 2.0f;
        for (const std::string& line : dl.wrap(FontFace::Small, item.detail, detailWidth(dl), kDetailLines)) {
          dl.text(FontFace::Small, textX, detailY, line, tone);
          detailY += dl.lineHeight(FontFace::Small);
        }
      }
    }
    rowY += h;
  }

  // Scroll position, when the list is longer than the panel.
  if (total > listHeight + 1.0f) {
    const float trackX = x + width - 8.0f;
    const float thumbH = std::max(30.0f, listHeight * listHeight / total);
    const float thumbY = listTop + (listHeight - thumbH) * (scroll_ / (total - listHeight));
    dl.rect(trackX, thumbY, 4.0f, thumbH, theme.textDim);
  }

  // Footer: what the face buttons do here.
  const float footerY = y + height - footerHeight;
  dl.rect(x + 2.0f, footerY, width - 4.0f, 2.0f, theme.panelEdge);
  std::string hints = "A  " + menu.hintA + "      B  " + menu.hintB;
  dl.textFit(FontFace::Small, x + pad, footerY + 14.0f, width - 2 * pad, hints, theme.textDim);
}

}  // namespace omni
