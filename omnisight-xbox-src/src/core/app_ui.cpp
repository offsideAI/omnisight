// Menu contents and HUD drawing for App.
#include <algorithm>

#include "core/app.h"
#include "core/strings.h"
#include "core/timeutil.h"

namespace omni {

namespace {

const float kTextScales[] = {1.0f, 1.25f, 1.5f, 1.75f, 2.0f};
constexpr int kTextScaleCount = 5;

int textScaleIndex(float scale) {
  int best = 0;
  for (int i = 0; i < kTextScaleCount; ++i) {
    if (std::fabs(kTextScales[i] - scale) < std::fabs(kTextScales[best] - scale)) best = i;
  }
  return best;
}

struct Place {
  const char* name;
  double latDeg, lonDeg, rangeM;
};

// Shown before anything is typed: a spread of places worth a first look.
const Place kSuggestedPlaces[] = {
    {"New York", 40.7128, -74.0060, 90000},   {"London", 51.5074, -0.1278, 90000},
    {"Tokyo", 35.6762, 139.6503, 110000},     {"Paris", 48.8566, 2.3522, 70000},
    {"Dubai", 25.2048, 55.2708, 80000},       {"Singapore", 1.3521, 103.8198, 70000},
    {"Sydney", -33.8688, 151.2093, 90000},    {"S\xC3\xA3o Paulo", -23.5505, -46.6333, 110000},
    {"Cairo", 30.0444, 31.2357, 90000},       {"Los Angeles", 34.0522, -118.2437, 120000},
    {"Strait of Hormuz", 26.57, 56.25, 420000}, {"Whole Earth", 20.0, 0.0, 2.1e7},
};

}  // namespace

// ---- Menus -------------------------------------------------------------------------

Menu App::buildWelcomeMenu() {
  Menu menu;
  menu.title = "Welcome to Omnisight";
  menu.subtitle = "A live view of the planet. Set it up the way you like.";
  menu.hintB = "Start";

  MenuItem narration;
  narration.kind = MenuItem::Kind::Toggle;
  narration.id = "narration";
  narration.label = "Screen narration";
  narration.detail = "Reads menus and selections aloud";
  narration.on = settings_.narration;
  narration.activate = [this] {
    settings_.narration = !settings_.narration;
    settingsChanged(false);
    // Confirm out loud in both directions: turning it off should not be silent.
    say(settings_.narration ? "Screen narration on" : "Screen narration off", true, true);
  };
  menu.items.push_back(narration);

  MenuItem text;
  text.kind = MenuItem::Kind::Choice;
  text.id = "textScale";
  text.label = "Text size";
  text.value = strFormat("%d%%", static_cast<int>(std::lround(settings_.textScale * 100)));
  text.adjust = [this](int delta) {
    const int index = (textScaleIndex(settings_.textScale) + delta + kTextScaleCount) % kTextScaleCount;
    settings_.textScale = kTextScales[index];
    settingsChanged(true);
    pendingValueAnnouncement_ = "textScale";
  };
  menu.items.push_back(text);

  MenuItem contrast;
  contrast.kind = MenuItem::Kind::Toggle;
  contrast.id = "highContrast";
  contrast.label = "High contrast";
  contrast.detail = "Black and white panels with a yellow focus";
  contrast.on = settings_.highContrast;
  contrast.activate = [this] {
    settings_.highContrast = !settings_.highContrast;
    settingsChanged(false);
    pendingValueAnnouncement_ = "highContrast";
  };
  menu.items.push_back(contrast);

  MenuItem motion;
  motion.kind = MenuItem::Kind::Toggle;
  motion.id = "reduceMotion";
  motion.label = "Reduce motion";
  motion.detail = "Cuts between views instead of flying";
  motion.on = settings_.reduceMotion;
  motion.activate = [this] {
    settings_.reduceMotion = !settings_.reduceMotion;
    settingsChanged(false);
    pendingValueAnnouncement_ = "reduceMotion";
  };
  menu.items.push_back(motion);

  MenuItem start;
  start.kind = MenuItem::Kind::Action;
  start.id = "start";
  start.label = "Start exploring";
  start.activate = [this] {
    settings_.firstRunDone = true;
    settingsChanged(false);
    closeToGlobe();
    say("Globe view. Left stick moves, right stick rotates and tilts, triggers zoom. A selects what is under the "
        "reticle. X opens layers, Y searches for a place, Menu opens settings.");
  };
  menu.items.push_back(start);
  return menu;
}

Menu App::buildLayersMenu() {
  Menu menu;
  menu.title = "Layers";
  menu.subtitle = "Choose what is drawn on the globe";
  menu.hintA = "Turn on or off";

  for (size_t i = 0; i < layers_.size(); ++i) {
    const Layer& layer = *layers_[i];
    MenuItem item;
    item.kind = MenuItem::Kind::Toggle;
    item.id = std::string("layer.") + layerKey(layer.id());
    item.label = layer.name();
    item.on = layer.enabled();
    item.detail = layer.enabled() && !layer.status().empty() ? layer.status() : layer.description();
    switch (layer.health()) {
      case LayerHealth::Live: item.tone = 1; break;
      case LayerHealth::Loading: item.tone = 2; break;
      case LayerHealth::Error: item.tone = 3; break;
      default: item.tone = 0; break;
    }
    const size_t index = i;
    const std::string id = item.id;
    item.activate = [this, index, id] {
      settings_.layerEnabled[index] = !settings_.layerEnabled[index];
      settingsChanged(false);
      pendingValueAnnouncement_ = id;
    };
    menu.items.push_back(std::move(item));
  }

  MenuItem set;
  set.kind = MenuItem::Kind::Choice;
  set.id = "satelliteSet";
  set.label = "Satellite catalogue";
  set.value = satelliteSetName(settings_.satelliteSet);
  set.detail = settings_.satelliteSet == SatelliteSet::AllActive ? "Over 10,000 objects" : "";
  set.adjust = [this](int delta) {
    const int count = static_cast<int>(SatelliteSet::Count);
    settings_.satelliteSet = static_cast<SatelliteSet>((static_cast<int>(settings_.satelliteSet) + delta + count) % count);
    settingsChanged(false);
    pendingValueAnnouncement_ = "satelliteSet";
  };
  menu.items.push_back(set);

  MenuItem labels;
  labels.kind = MenuItem::Kind::Toggle;
  labels.id = "showLabels";
  labels.label = "Place and contact labels";
  labels.on = settings_.showLabels;
  labels.activate = [this] {
    settings_.showLabels = !settings_.showLabels;
    settingsChanged(false);
    pendingValueAnnouncement_ = "showLabels";
  };
  menu.items.push_back(labels);
  return menu;
}

Menu App::buildSearchMenu() {
  Menu menu;
  menu.title = "Go to a place";
  menu.subtitle = searchQuery_.empty() ? "Suggested places" : "Results for \"" + searchQuery_ + "\"";
  menu.hintA = "Go";

  MenuItem type;
  type.kind = MenuItem::Kind::Action;
  type.id = "search.type";
  type.label = searchQuery_.empty() ? "Type a place name" : "Change search";
  type.enabled = services_.textInput != nullptr;
  type.detail = type.enabled ? "Opens the keyboard" : "No keyboard is available on this device";
  type.activate = [this] {
    services_.textInput->request("Search for a city", searchQuery_, [this](bool accepted, std::string text) {
      if (!accepted) return;
      setSearchQuery(text);
      if (screen_ == Screen::Search && !searchResults_.empty()) menuState_.focus("search.result.0");
    });
  };
  menu.items.push_back(type);

  const auto goTo = [this](double lat, double lon, double range, std::string name) {
    CameraPose pose = camera_.pose();
    pose.lat = lat;
    pose.lon = lon;
    pose.range = range;
    pose.tilt = 0;
    pose.heading = 0;
    following_ = false;
    camera_.flyTo(pose, settings_.reduceMotion);
    closeToGlobe();
    showToast("Going to " + name);
  };

  if (searchQuery_.empty()) {
    int index = 0;
    for (const Place& place : kSuggestedPlaces) {
      MenuItem item;
      item.kind = MenuItem::Kind::Action;
      item.id = "search.place." + std::to_string(index++);
      item.label = place.name;
      const Place copy = place;
      item.activate = [goTo, copy] { goTo(copy.latDeg * kDegToRad, copy.lonDeg * kDegToRad, copy.rangeM, copy.name); };
      menu.items.push_back(std::move(item));
    }
  } else if (searchResults_.empty()) {
    MenuItem none;
    none.kind = MenuItem::Kind::Info;
    none.id = "search.none";
    none.label = "No places match";
    none.detail = "Try a shorter name, or the name in English";
    menu.items.push_back(none);
  } else {
    for (size_t i = 0; i < searchResults_.size(); ++i) {
      const City* city = searchResults_[i];
      MenuItem item;
      item.kind = MenuItem::Kind::Action;
      item.id = "search.result." + std::to_string(i);
      item.label = city->name + (city->country.empty() ? "" : ", " + city->country);
      item.detail = "Population " + withThousands(city->population);
      const double range = city->population > 5000000 ? 120000.0 : (city->population > 1000000 ? 80000.0 : 45000.0);
      const City copy = *city;
      item.activate = [goTo, copy, range] { goTo(copy.lat, copy.lon, range, copy.name); };
      menu.items.push_back(std::move(item));
    }
  }
  return menu;
}

Menu App::buildSettingsMenu() {
  // The welcome screen's rows are the first settings; reuse them so the two never drift apart.
  Menu menu = buildWelcomeMenu();
  menu.title = "Settings";
  menu.subtitle = "Accessibility, controls and display";
  menu.hintB = "Back";
  menu.items.pop_back();  // "Start exploring"

  const auto toggle = [&menu, this](const char* id, const char* label, const char* detail, bool Settings::*field) {
    MenuItem item;
    item.kind = MenuItem::Kind::Toggle;
    item.id = id;
    item.label = label;
    item.detail = detail;
    item.on = settings_.*field;
    const std::string idCopy = id;
    item.activate = [this, field, idCopy] {
      settings_.*field = !(settings_.*field);
      settingsChanged(false);
      pendingValueAnnouncement_ = idCopy;
    };
    menu.items.push_back(std::move(item));
  };

  MenuItem style;
  style.kind = MenuItem::Kind::Choice;
  style.id = "style";
  style.label = "Visual style";
  style.value = visualStyleName(settings_.style);
  style.adjust = [this](int delta) {
    const int count = static_cast<int>(VisualStyle::Count);
    settings_.style = static_cast<VisualStyle>((static_cast<int>(settings_.style) + delta + count) % count);
    settingsChanged(false);
    pendingValueAnnouncement_ = "style";
  };
  menu.items.push_back(style);

  MenuItem speed;
  speed.kind = MenuItem::Kind::Slider;
  speed.id = "sensitivity";
  speed.label = "Camera speed";
  speed.value = strFormat("%d%%", static_cast<int>(std::lround(settings_.sensitivity * 100)));
  speed.adjust = [this](int delta) {
    settings_.sensitivity = clampValue(std::round((settings_.sensitivity + 0.25f * static_cast<float>(delta)) * 4.0f) / 4.0f, 0.25f, 2.0f);
    settingsChanged(false);
    pendingValueAnnouncement_ = "sensitivity";
  };
  menu.items.push_back(speed);

  toggle("invertTiltY", "Invert tilt", "Pushing the right stick up tilts the view down", &Settings::invertTiltY);
  toggle("swapSticks", "Swap sticks", "Right stick moves, left stick rotates", &Settings::swapSticks);
  toggle("showHints", "Button hints", "Shows what each button does at the bottom of the screen", &Settings::showHints);

  MenuItem safe;
  safe.kind = MenuItem::Kind::Slider;
  safe.id = "safeArea";
  safe.label = "Screen margin";
  safe.value = strFormat("%d%%", static_cast<int>(std::lround(settings_.safeArea * 100)));
  safe.detail = "Increase if the edges of the picture are cut off";
  safe.adjust = [this](int delta) {
    settings_.safeArea = clampValue(std::round((settings_.safeArea + 0.01f * static_cast<float>(delta)) * 100.0f) / 100.0f, 0.0f, 0.10f);
    settingsChanged(false);
    pendingValueAnnouncement_ = "safeArea";
  };
  menu.items.push_back(safe);

  MenuItem help;
  help.kind = MenuItem::Kind::Action;
  help.id = "help";
  help.label = "Controls";
  help.activate = [this] { openScreen(Screen::Help); };
  menu.items.push_back(help);

  MenuItem about;
  about.kind = MenuItem::Kind::Action;
  about.id = "about";
  about.label = "About and data sources";
  about.activate = [this] { openScreen(Screen::About); };
  menu.items.push_back(about);
  return menu;
}

Menu App::buildHelpMenu() {
  Menu menu;
  menu.title = "Controls";
  menu.subtitle = "Everything can be done from the controller";
  menu.hintA = "Read";
  static const std::pair<const char*, const char*> kRows[] = {
      {"Left stick", "Move across the globe"},
      {"Right stick", "Rotate and tilt"},
      {"Right trigger / left trigger", "Zoom in / out"},
      {"D-pad up / down", "Zoom in steps"},
      {"D-pad left / right", "Rotate in steps"},
      {"A", "Select; again to fly there"},
      {"B", "Clear selection; go back"},
      {"Left bumper / right bumper", "Previous / next thing on screen"},
      {"Right stick click", "Follow the selection"},
      {"Left stick click", "North up, look straight down"},
      {"X", "Layers"},
      {"Y", "Go to a place"},
      {"View", "Change visual style"},
      {"Menu", "Settings"},
  };
  int index = 0;
  for (const auto& row : kRows) {
    MenuItem item;
    item.kind = MenuItem::Kind::Info;
    item.id = "help." + std::to_string(index++);
    item.label = row.first;
    item.detail = row.second;
    menu.items.push_back(std::move(item));
  }
  return menu;
}

Menu App::buildAboutMenu() {
  Menu menu;
  menu.title = "About Omnisight";
  menu.subtitle = "Xbox edition 0.1";
  menu.hintA = "Read";
  const auto info = [&menu](const std::string& label, const std::string& detail) {
    MenuItem item;
    item.kind = MenuItem::Kind::Info;
    item.id = "about." + std::to_string(menu.items.size());
    item.label = label;
    item.detail = detail;
    menu.items.push_back(std::move(item));
  };
  info("Not for navigation", "Data may be delayed, incomplete or wrong. Do not use it for flight, maritime or emergency decisions.");
  info("Imagery", globe_ ? globe_->config().attribution : "");
  std::vector<std::string> seen;
  for (const auto& layer : layers_) {
    if (layer->attribution().empty() || std::find(seen.begin(), seen.end(), layer->attribution()) != seen.end()) continue;
    seen.push_back(layer->attribution());
    info("Data", layer->attribution());
  }
  info("Places", "City names: Wikidata (CC0)");
  info("Typeface", "JetBrains Mono (SIL Open Font License 1.1)");
  info("Origin", "A fork of God's Eye View by Bilawal Sidhu, used under the MIT License");
  info("Device", services_.profile.name + strFormat(", rendering at %d x %d", width_, height_));
  return menu;
}

// ---- HUD ---------------------------------------------------------------------------

void App::drawHud(DrawList& dl, const ViewState& view) {
  const Theme t = theme();
  const float vw = static_cast<float>(width_) / uiScale();
  const float sx = vw * settings_.safeArea, sy = 1080.0f * settings_.safeArea;
  const CameraPose& pose = camera_.pose();

  // Reticle: what A acts on.
  dl.icon(Icon::Reticle, vw * 0.5f, 540.0f, 72.0f, settings_.highContrast ? t.accent : t.accent.withAlpha(210));

  // Top left: where we are.
  const float lineBody = dl.lineHeight(FontFace::Body), lineSmall = dl.lineHeight(FontFace::Small);
  const std::string coords = formatLatLon(pose.lat, pose.lon);
  const std::string altitude = "Eye altitude " + formatDistance(view.eyeAltitude);
  const std::string place = locality_.empty() ? std::string("Omnisight") : locality_;
  float blockWidth = std::max(dl.textWidth(FontFace::Heading, place), dl.textWidth(FontFace::Small, coords));
  blockWidth = std::min(std::max(blockWidth, dl.textWidth(FontFace::Small, altitude)) + 40.0f, vw * 0.5f);
  const float blockHeight = dl.lineHeight(FontFace::Heading) + 2 * lineSmall + 28.0f;
  dl.rect(sx, sy, blockWidth, blockHeight, t.panel);
  dl.rect(sx, sy, 5.0f, blockHeight, t.accent);
  float y = sy + 10.0f;
  dl.textFit(FontFace::Heading, sx + 20.0f, y, blockWidth - 30.0f, place, t.text);
  y += dl.lineHeight(FontFace::Heading) + 2.0f;
  dl.text(FontFace::Small, sx + 20.0f, y, coords, t.textDim);
  y += lineSmall;
  dl.text(FontFace::Small, sx + 20.0f, y, altitude, t.textDim);

  // Top right: the time everything on the globe is shown at.
  const std::string clock = formatUtcTime(nowMs_);
  const CivilTime civil = civilFromUnixMs(nowMs_);
  const std::string date = strFormat("%04d-%02d-%02d UTC", civil.year, civil.month, civil.day);
  std::string mode = settings_.style != VisualStyle::Normal ? visualStyleName(settings_.style) : "";
  const float clockWidth = std::max(std::max(dl.textWidth(FontFace::Heading, clock), dl.textWidth(FontFace::Small, date)),
                                    dl.textWidth(FontFace::Small, mode)) + 40.0f;
  const float clockHeight = dl.lineHeight(FontFace::Heading) + lineSmall * (mode.empty() ? 1.0f : 2.0f) + 26.0f;
  const float cx = vw - sx - clockWidth;
  dl.rect(cx, sy, clockWidth, clockHeight, t.panel);
  dl.text(FontFace::Heading, vw - sx - 20.0f, sy + 10.0f, clock, t.text, TextAlign::Right);
  dl.text(FontFace::Small, vw - sx - 20.0f, sy + 12.0f + dl.lineHeight(FontFace::Heading), date, t.textDim, TextAlign::Right);
  if (!mode.empty()) {
    dl.text(FontFace::Small, vw - sx - 20.0f, sy + 12.0f + dl.lineHeight(FontFace::Heading) + lineSmall, mode, t.accent, TextAlign::Right);
  }

  // Under the place block: anything still arriving, in words.
  std::string status;
  if (globe_->stats().loading > 0) status = "Loading imagery\xE2\x80\xA6";
  for (const auto& layer : layers_) {
    if (layer->enabled() && layer->health() == LayerHealth::Error) status = layer->name() + ": " + layer->status();
  }
  if (!status.empty()) {
    const float w = std::min(dl.textWidth(FontFace::Small, status) + 40.0f, vw * 0.5f);
    dl.rect(sx, sy + blockHeight + 8.0f, w, lineSmall + 14.0f, t.panel);
    dl.textFit(FontFace::Small, sx + 20.0f, sy + blockHeight + 15.0f, w - 30.0f, status, t.warn);
  }

  // Bottom left: attribution the imagery and data licences require.
  std::string credits = globe_->config().attribution;
  std::vector<std::string> seen;
  for (const auto& layer : layers_) {
    if (!layer->enabled() || layer->attribution().empty()) continue;
    if (std::find(seen.begin(), seen.end(), layer->attribution()) != seen.end()) continue;
    seen.push_back(layer->attribution());
    credits += "  \xC2\xB7  " + layer->attribution();
  }
  // Licences require the credit to be readable in full, so it wraps rather than truncates.
  const float creditsRoom = vw - 2 * sx - (hintsWidth_ > 0 ? hintsWidth_ + 16.0f : 0.0f);
  const std::vector<std::string> creditLines = dl.wrap(FontFace::Small, credits, creditsRoom - 24.0f, 4);
  float creditsWidth = 0;
  for (const std::string& line : creditLines) creditsWidth = std::max(creditsWidth, dl.textWidth(FontFace::Small, line));
  creditsWidth += 24.0f;
  const float creditsHeight = lineSmall * static_cast<float>(creditLines.size()) + 12.0f;
  float creditsY = 1080.0f - sy - creditsHeight;
  dl.rect(sx, creditsY, creditsWidth, creditsHeight, t.panel);
  creditsY += 6.0f;
  for (const std::string& line : creditLines) {
    dl.text(FontFace::Small, sx + 12.0f, creditsY, line, t.textDim);
    creditsY += lineSmall;
  }

  if (!hadController_) {
    const std::string message = "Connect a controller to explore";
    const float w = dl.textWidth(FontFace::Heading, message) + 80.0f, h = dl.lineHeight(FontFace::Heading) + 50.0f;
    dl.rect((vw - w) * 0.5f, 540.0f - h * 0.5f + 150.0f, w, h, t.panel);
    dl.frame((vw - w) * 0.5f, 540.0f - h * 0.5f + 150.0f, w, h, 2.0f, t.accent);
    dl.text(FontFace::Heading, vw * 0.5f, 540.0f - h * 0.5f + 175.0f, message, t.text, TextAlign::Center);
  }
  (void)lineBody;
}

void App::drawLabels(DrawList& dl, const ViewState& view) {
  const Theme t = theme();
  const float scale = uiScale();
  const float vw = static_cast<float>(width_) / scale;
  const float line = dl.lineHeight(FontFace::Small);
  const CameraPose& pose = camera_.pose();

  struct Box {
    float x0, y0, x1, y1;
  };
  std::vector<Box> placed;
  const auto tryPlace = [&](float x, float y, const std::string& text, Color color, bool force) {
    const float w = dl.textWidth(FontFace::Small, text) + 12.0f;
    const Box box{x, y, x + w, y + line + 4.0f};
    if (box.x0 < 0 || box.x1 > vw || box.y0 < 0 || box.y1 > 1080.0f) return false;
    if (!force) {
      for (const Box& other : placed) {
        if (box.x0 < other.x1 + 6.0f && box.x1 > other.x0 - 6.0f && box.y0 < other.y1 + 2.0f && box.y1 > other.y0 - 2.0f) return false;
      }
    }
    placed.push_back(box);
    dl.rect(box.x0, box.y0, w, line + 4.0f, t.panel.withAlpha(settings_.highContrast ? 255 : 190));
    dl.text(FontFace::Small, x + 6.0f, y + 2.0f, text, color);
    return true;
  };

  // Keep labels out from under the selection card.
  if (hasSelection_) {
    const float sxSafe = vw * settings_.safeArea;
    const float cardWidth = clampValue(520.0f * dl.lineHeight(FontFace::Body) / 36.0f, 520.0f, 820.0f);
    placed.push_back({vw - sxSafe - cardWidth - 8.0f, 0.0f, vw, 1080.0f});
  }

  // The selection is always named, wherever it is on screen.
  if (const Entity* entity = selected()) {
    float sx, sy;
    if (!isOccludedByEarth(view.eye, entity->ecef) && view.project(entity->ecef, &sx, &sy)) {
      tryPlace(sx / scale + 30.0f, sy / scale - line * 0.5f, entity->title, t.accent, true);
    }
  }

  // Contacts close to the reticle, nearest first.
  const float cx = width_ * 0.5f, cy = height_ * 0.5f;
  std::vector<const ScreenContact*> near;
  const float reach = 320.0f * scale;
  for (const ScreenContact& c : contacts_) {
    const float dx = c.sx - cx, dy = c.sy - cy;
    if (dx * dx + dy * dy < reach * reach) near.push_back(&c);
  }
  std::sort(near.begin(), near.end(), [cx, cy](const ScreenContact* a, const ScreenContact* b) {
    const float da = (a->sx - cx) * (a->sx - cx) + (a->sy - cy) * (a->sy - cy);
    const float db = (b->sx - cx) * (b->sx - cx) + (b->sy - cy) * (b->sy - cy);
    return da < db;
  });
  int contactLabels = 0;
  for (const ScreenContact* c : near) {
    if (contactLabels >= 10) break;
    const Entity& e = layers_[static_cast<size_t>(c->layer)]->entities()[c->index];
    if (hasSelection_ && c->layer == static_cast<int>(selectedLayer_) && static_cast<int>(c->index) == selectedIndex_) continue;
    if (tryPlace(c->sx / scale + 22.0f, c->sy / scale - line * 0.5f, e.title, t.text, false)) ++contactLabels;
  }

  // Cities, biggest first, with a population floor that falls as the view closes in.
  int64_t minPopulation = 15000;
  if (pose.range > 1.2e7) minPopulation = 8000000;
  else if (pose.range > 6.0e6) minPopulation = 4000000;
  else if (pose.range > 3.0e6) minPopulation = 1500000;
  else if (pose.range > 1.2e6) minPopulation = 600000;
  else if (pose.range > 5.0e5) minPopulation = 200000;
  else if (pose.range > 1.5e5) minPopulation = 60000;
  int cityLabels = 0;
  for (const City& city : gazetteer_.cities()) {
    if (city.population < minPopulation || cityLabels >= 28) break;
    // A cheap angular reject before any trigonometry-heavy work.
    if (pose.range < 4.0e6 && std::fabs(city.lat - pose.lat) > 0.9) continue;
    const Vec3d p = geodeticToEcef(city.lat, city.lon, 0.0);
    if (isOccludedByEarth(view.eye, p)) continue;
    float sx, sy;
    if (!view.project(p, &sx, &sy)) continue;
    if (sx < 0 || sy < 0 || sx > width_ || sy > height_) continue;
    if (tryPlace(sx / scale + 10.0f, sy / scale - line * 0.5f, city.name, t.text, false)) {
      dl.icon(Icon::Dot, sx / scale, sy / scale, 12.0f, t.text);
      ++cityLabels;
    }
  }
}

void App::drawCard(DrawList& dl) {
  const Entity* entity = selected();
  const Theme t = theme();
  const float vw = static_cast<float>(width_) / uiScale();
  const float sx = vw * settings_.safeArea, sy = 1080.0f * settings_.safeArea;
  const float growth = dl.lineHeight(FontFace::Body) / 36.0f;
  const float width = clampValue(520.0f * growth, 520.0f, 820.0f);
  const float x = vw - sx - width;
  const float top = sy + dl.lineHeight(FontFace::Heading) + 3 * dl.lineHeight(FontFace::Small) + 40.0f;  // below the clock
  const float lineSmall = dl.lineHeight(FontFace::Small), lineBody = dl.lineHeight(FontFace::Body);

  const float bottomLimit = 1080.0f - sy - (settings_.showHints ? 150.0f : 60.0f);
  const float header = dl.lineHeight(FontFace::Heading) + lineSmall * 2 + 36.0f;
  const float rowHeight = lineSmall + lineBody + 6.0f;
  const size_t maxRows = static_cast<size_t>(std::max(0.0f, (bottomLimit - top - header) / rowHeight));
  const size_t rows = std::min(cardFields_.size(), maxRows);
  const float height = header + rows * rowHeight + 12.0f;

  dl.rect(x, top, width, height, t.panel);
  dl.frame(x, top, width, height, 2.0f, t.panelEdge);
  dl.rect(x, top, width, 5.0f, t.accent);
  float y = top + 16.0f;
  const std::string title = entity ? entity->title : selectedTitle_;
  dl.textFit(FontFace::Heading, x + 22.0f, y, width - 44.0f, title, t.text);
  y += dl.lineHeight(FontFace::Heading) + 2.0f;
  const Layer& layer = *layers_[static_cast<size_t>(selectedLayer_)];
  std::string kind = layer.name();
  if (entity && !entity->subtitle.empty()) kind = entity->subtitle;
  dl.textFit(FontFace::Small, x + 22.0f, y, width - 44.0f, kind, t.textDim);
  y += lineSmall;
  dl.textFit(FontFace::Small, x + 22.0f, y, width - 44.0f,
             !entity ? "Waiting for the next report\xE2\x80\xA6" : (following_ ? "Following" : layer.name()),
             following_ ? t.accent : t.textDim);
  y += lineSmall + 10.0f;
  for (size_t i = 0; i < rows; ++i) {
    dl.text(FontFace::Small, x + 22.0f, y, cardFields_[i].label, t.textDim);
    y += lineSmall;
    dl.textFit(FontFace::Body, x + 22.0f, y, width - 44.0f, cardFields_[i].value, t.text);
    y += lineBody + 6.0f;
  }
}

float App::drawHints(DrawList& dl) {
  const Theme t = theme();
  const float vw = static_cast<float>(width_) / uiScale();
  const float sx = vw * settings_.safeArea, sy = 1080.0f * settings_.safeArea;
  const float line = dl.lineHeight(FontFace::Small);

  std::vector<std::string> lines;
  if (hasSelection_) {
    lines.push_back("A  Fly to    B  Clear    R-click  " + std::string(following_ ? "Stop following" : "Follow"));
    lines.push_back("LB / RB  Previous / next");
  } else {
    lines.push_back("A  Select    LB / RB  Step through");
    lines.push_back("L  Move    R  Look    LT / RT  Zoom");
  }
  lines.push_back("X  Layers    Y  Go to    Menu  Settings");

  float width = 0;
  for (const std::string& text : lines) width = std::max(width, dl.textWidth(FontFace::Small, text));
  width = std::min(width + 32.0f, vw - 2 * sx);
  const float height = lines.size() * line + 16.0f;
  const float x = vw - sx - width, y = 1080.0f - sy - height;
  dl.rect(x, y, width, height, t.panel);
  float ty = y + 8.0f;
  for (const std::string& text : lines) {
    dl.textFit(FontFace::Small, x + 16.0f, ty, width - 32.0f, text, t.text);
    ty += line;
  }
  return width;
}

}  // namespace omni
