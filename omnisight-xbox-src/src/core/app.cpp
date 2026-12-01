#include "core/app.h"

#include <algorithm>

#include "core/fileio.h"
#include "core/strings.h"
#include "core/timeutil.h"

namespace omni {

namespace {

constexpr float kSelectRadius = 110.0f;  // virtual units around the reticle that A reaches
constexpr int kStarCount = 1400;

}  // namespace

App::App(const AppServices& services) : services_(services) {
  jobs_ = std::make_unique<JobSystem>(services_.profile.workerThreads);
  // Order must match LayerId.
  layers_.push_back(std::make_unique<FlightsLayer>(false));
  layers_.push_back(std::make_unique<FlightsLayer>(true));
  layers_.push_back(std::make_unique<SatellitesLayer>());
  layers_.push_back(std::make_unique<EarthquakesLayer>());
  layers_.push_back(std::make_unique<StaticLayer>(LayerId::Airports, "Airports", "Large and medium airports worldwide",
                                                  "airports.tsv", Icon::Airport, Color::hex(0xffb14a), 6.0e6,
                                                  "Airports: OurAirports (public domain)"));
  layers_.push_back(std::make_unique<StaticLayer>(LayerId::Datacenters, "Datacenters", "Datacenters mapped in OpenStreetMap",
                                                  "datacenters.tsv", Icon::Datacenter, Color::hex(0x3fe0b0), 4.0e6,
                                                  "Datacenters, dams: OpenStreetMap contributors (ODbL)"));
  layers_.push_back(std::make_unique<StaticLayer>(LayerId::Dams, "Dams", "Major dams mapped in OpenStreetMap", "dams.tsv",
                                                  Icon::Dam, Color::hex(0xe9eef3), 8.0e6,
                                                  "Datacenters, dams: OpenStreetMap contributors (ODbL)"));
}

App::~App() {
  // Stop async producers before the queue and workers they post to go away.
  layers_.clear();
  globe_.reset();
  jobs_.reset();
  if (atlasTexture_ && services_.renderer) services_.renderer->destroyTexture(atlasTexture_);
}

bool App::initialize(std::string* error) {
  const std::string fonts = services_.paths.assetsDir + "/fonts/";
  if (!readFileBytes(fonts + "JetBrainsMono-Regular.ttf", &regularFont_) ||
      !readFileBytes(fonts + "JetBrainsMono-Bold.ttf", &boldFont_)) {
    if (error) *error = "Fonts are missing from " + fonts;
    return false;
  }
  if (!gazetteer_.load(services_.paths.assetsDir)) {
    if (error) *error = "The places data pack is missing from " + services_.paths.assetsDir + "/data";
    return false;
  }

  if (!settings_.load(services_.paths.settingsPath)) {
    // First run: start from what the console is already set to.
    settings_.highContrast = services_.systemHighContrast;
  }
  applyLayerSettings();

  globe_ = std::make_unique<GlobeTiles>(services_.renderer, services_.http, jobs_.get(), &mainQueue_, services_.profile,
                                        services_.paths);
  if (!rebuildAtlas()) {
    if (error) *error = "The font atlas could not be built";
    return false;
  }

  // A fixed pseudo-random sky: the same stars every run, no asset needed.
  uint32_t seed = 0x9E3779B9u;
  const auto next = [&seed]() {
    seed = seed * 1664525u + 1013904223u;
    return static_cast<double>(seed >> 8) / 16777216.0;
  };
  stars_.reserve(kStarCount);
  for (int i = 0; i < kStarCount; ++i) {
    const double z = next() * 2.0 - 1.0, a = next() * kTwoPi;
    const double r = std::sqrt(1.0 - z * z);
    stars_.push_back({r * std::cos(a), r * std::sin(a), z});
    const double brightness = next();
    starSizes_.push_back(static_cast<float>(2.5 + 6.0 * brightness * brightness * brightness));
  }

  CameraPose home;
  home.lat = 25.0 * kDegToRad;
  home.lon = -40.0 * kDegToRad;
  home.range = 2.1e7;
  camera_.setPose(home);

  if (!settings_.firstRunDone) {
    openScreen(Screen::Welcome);
    // Spoken even though narration is off: this is how a player who cannot
    // see the screen finds out that it exists.
    say("Welcome to Omnisight. Screen narration is off. Press A to turn it on.", true, true);
  }
  return true;
}

void App::applyLayerSettings() {
  for (size_t i = 0; i < layers_.size(); ++i) layers_[i]->setEnabled(settings_.layerEnabled[i]);
  auto& sats = static_cast<SatellitesLayer&>(*layers_[static_cast<size_t>(LayerId::Satellites)]);
  if (sats.set() != settings_.satelliteSet) sats.setSet(settings_.satelliteSet);
}

bool App::rebuildAtlas() {
  if (!services_.renderer) return false;
  if (!atlas_.build(regularFont_, boldFont_, uiScale(), settings_.textScale)) return false;
  if (atlasTexture_) services_.renderer->destroyTexture(atlasTexture_);
  atlasTexture_ = services_.renderer->createTexture(atlas_.width(), atlas_.height(), atlas_.pixels().data());
  atlasTextScale_ = settings_.textScale;
  atlasPixelScale_ = uiScale();
  return atlasTexture_ != 0;
}

void App::resize(int width, int height) {
  width_ = std::max(320, width);
  height_ = std::max(180, height);
  if (atlasTexture_ && std::fabs(atlasPixelScale_ - uiScale()) > 1e-3f) rebuildAtlas();
}

void App::settingsChanged(bool rebakeAtlas) {
  if (rebakeAtlas && std::fabs(atlasTextScale_ - settings_.textScale) > 1e-3f) rebuildAtlas();
  applyLayerSettings();
  settings_.save(services_.paths.settingsPath);
}

void App::onSuspend() {
  settings_.save(services_.paths.settingsPath);
  if (services_.narrator) services_.narrator->stop();
}

LayerContext App::layerContext() const {
  LayerContext ctx;
  ctx.nowMs = nowMs_;
  ctx.nowSeconds = appSeconds_;
  ctx.camera = camera_.pose();
  ctx.http = services_.http;
  ctx.jobs = jobs_.get();
  ctx.mainQueue = const_cast<MainQueue*>(&mainQueue_);
  ctx.paths = &services_.paths;
  return ctx;
}

bool App::busy() const {
  if (!globe_ || globe_->busy() || camera_.isFlying() || jobs_->pending() > 0) return true;
  for (const auto& layer : layers_) {
    if (layer->enabled() && layer->busy()) return true;
  }
  return false;
}

// ---- Output ------------------------------------------------------------------------

void App::say(const std::string& text, bool interrupt, bool force) {
  if (text.empty()) return;
  narrationLog_.push_back(text);
  if (narrationLog_.size() > 400) narrationLog_.erase(narrationLog_.begin(), narrationLog_.begin() + 200);
  if ((settings_.narration || force) && services_.narrator) services_.narrator->speak(text, interrupt);
}

void App::showToast(const std::string& text, bool narrate) {
  toastText_ = text;
  // Long enough to read twice; longer with large text, which is read more slowly.
  toastUntil_ = appSeconds_ + 3.5 + 1.5 * (settings_.textScale - 1.0);
  if (narrate) say(text, false);
}

// ---- Flow --------------------------------------------------------------------------

void App::openScreen(Screen screen) {
  screen_ = screen;
  menuState_.open();
  rebuildMenu();
  if (screen != Screen::Globe) say(menuState_.openingAnnouncement(menu_));
}

void App::closeToGlobe() {
  screen_ = Screen::Globe;
  menu_ = {};
}

void App::rebuildMenu() {
  switch (screen_) {
    case Screen::Welcome: menu_ = buildWelcomeMenu(); break;
    case Screen::Layers: menu_ = buildLayersMenu(); break;
    case Screen::Search: menu_ = buildSearchMenu(); break;
    case Screen::Settings: menu_ = buildSettingsMenu(); break;
    case Screen::Help: menu_ = buildHelpMenu(); break;
    case Screen::About: menu_ = buildAboutMenu(); break;
    case Screen::Globe: menu_ = {}; break;
  }
}

void App::update(double dtSeconds, const GamepadState& pad, int64_t unixMs) {
  const double dt = clampValue(dtSeconds, 0.0, 0.1);
  appSeconds_ += dt;
  nowMs_ = unixMs;
  if (dt > 0) fpsSmoothed_ = fpsSmoothed_ <= 0 ? 1.0 / dt : lerp(fpsSmoothed_, 1.0 / dt, 0.05);

  mainQueue_.drain();

  const InputFrame input = inputMapper_.update(pad, dt, settings_.input());
  if (input.connected != hadController_) {
    if (!input.connected && hadController_) showToast("Controller disconnected");
    hadController_ = input.connected;
  }

  if (screen_ == Screen::Globe) {
    updateGlobeInput(input, dt);
  } else {
    rebuildMenu();
    const MenuResult result = menuState_.handleInput(menu_, input, [this](const std::string& text) { say(text); });
    const bool menuButton = input.wasPressed(kButtonMenu);
    if (result == MenuResult::Back || menuButton) {
      if (screen_ == Screen::Welcome) {
        settings_.firstRunDone = true;
        settingsChanged(false);
        closeToGlobe();
        say("Globe view. Press Menu for settings and controls.");
      } else if ((screen_ == Screen::Help || screen_ == Screen::About) && !menuButton) {
        openScreen(Screen::Settings);
      } else {
        closeToGlobe();
        say("Globe view");
      }
    } else if (screen_ != Screen::Globe) {
      // Handlers may have changed values or the list itself: rebuild so this
      // frame draws, and narrates, the new state.
      rebuildMenu();
      if (!pendingValueAnnouncement_.empty()) {
        for (const MenuItem& item : menu_.items) {
          if (item.id != pendingValueAnnouncement_) continue;
          if (item.kind == MenuItem::Kind::Toggle) say(item.label + (item.on ? ", on" : ", off"));
          else say(item.label + ", " + item.value);
        }
      }
    }
    pendingValueAnnouncement_.clear();
  }

  camera_.update(dt);

  const LayerContext ctx = layerContext();
  for (auto& layer : layers_) {
    if (layer->enabled()) layer->update(ctx);
  }

  resolveSelection();
  if (hasSelection_ && selectedIndex_ >= 0) {
    const Layer& layer = *layers_[static_cast<size_t>(selectedLayer_)];
    const Entity& entity = layer.entities()[static_cast<size_t>(selectedIndex_)];
    if (following_ && !camera_.isFlying()) {
      const LatLon at = ecefToGeodetic(entity.ecef);
      camera_.trackPoint(at.lat, at.lon);
    }
    cardFields_.clear();
    layer.describe(entity, ctx, &cardFields_);
    if (selectedLayer_ == LayerId::Satellites && appSeconds_ - orbitComputedAt_ > 2.0) {
      orbit_ = static_cast<const SatellitesLayer&>(layer).orbitFor(entity, nowMs_, 180);
      orbitComputedAt_ = appSeconds_;
    }
  }

  // Name the place under the reticle a couple of times a second.
  if (appSeconds_ - localityAt_ > 0.5) {
    localityAt_ = appSeconds_;
    const CameraPose& pose = camera_.pose();
    locality_.clear();
    if (pose.range < 6.0e6) {
      const double reach = clampValue(pose.range * 0.6, 30000.0, 400000.0);
      const int64_t minPopulation = pose.range > 1.5e6 ? 1000000 : (pose.range > 4.0e5 ? 200000 : 0);
      if (const City* city = gazetteer_.nearest(pose.lat, pose.lon, reach, minPopulation)) {
        locality_ = "Near " + city->name + (city->country.empty() ? "" : ", " + city->country);
      }
    }
  }

  if (!toastText_.empty() && appSeconds_ > toastUntil_) toastText_.clear();
}

void App::updateGlobeInput(const InputFrame& input, double dt) {
  if (!input.connected) return;
  const bool panning = input.move.x != 0.0f || input.move.y != 0.0f;
  if (panning && following_) {
    following_ = false;
    showToast("Follow off");
  }
  camera_.applyInput(input.move, input.look, input.zoom, dt, settings_.sensitivity);

  // Digital alternatives to the analogue sticks and triggers.
  if (input.wasPressed(kButtonDUp) || input.wasPressed(kButtonDDown) || input.wasPressed(kButtonDLeft) ||
      input.wasPressed(kButtonDRight)) {
    CameraPose pose = camera_.pose();
    if (input.wasPressed(kButtonDUp)) pose.range /= 1.8;
    if (input.wasPressed(kButtonDDown)) pose.range *= 1.8;
    if (input.wasPressed(kButtonDLeft)) pose.heading -= 30.0 * kDegToRad;
    if (input.wasPressed(kButtonDRight)) pose.heading += 30.0 * kDegToRad;
    camera_.flyTo(pose, settings_.reduceMotion);
  }
  if (input.wasPressed(kButtonLStick)) {
    CameraPose pose = camera_.pose();
    pose.heading = 0;
    pose.tilt = 0;
    camera_.flyTo(pose, settings_.reduceMotion);
    showToast("North up");
  }

  if (input.wasPressed(kButtonA)) selectNearestToReticle();
  if (input.wasPressed(kButtonB) && hasSelection_) deselect();
  if (input.wasPressed(kButtonRB)) cycleContact(+1);
  if (input.wasPressed(kButtonLB)) cycleContact(-1);
  if (input.wasPressed(kButtonRStick)) {
    if (hasSelection_) {
      following_ = !following_;
      showToast(following_ ? "Following " + selectedTitle_ : "Follow off");
    } else {
      showToast("Select something to follow first");
    }
  }
  if (input.wasPressed(kButtonView)) {
    const int count = static_cast<int>(VisualStyle::Count);
    settings_.style = static_cast<VisualStyle>((static_cast<int>(settings_.style) + 1) % count);
    settingsChanged(false);
    showToast(std::string("Visual style: ") + visualStyleName(settings_.style));
  }
  if (input.wasPressed(kButtonX)) openScreen(Screen::Layers);
  else if (input.wasPressed(kButtonY)) openScreen(Screen::Search);
  else if (input.wasPressed(kButtonMenu)) openScreen(Screen::Settings);
}

// ---- Selection ---------------------------------------------------------------------

const Entity* App::selected() const {
  if (!hasSelection_ || selectedIndex_ < 0) return nullptr;
  return &layers_[static_cast<size_t>(selectedLayer_)]->entities()[static_cast<size_t>(selectedIndex_)];
}

void App::resolveSelection() {
  if (!hasSelection_) return;
  const Layer& layer = *layers_[static_cast<size_t>(selectedLayer_)];
  if (!layer.enabled()) {
    deselect();
    return;
  }
  const std::vector<Entity>& entities = layer.entities();
  if (selectedIndex_ >= 0 && static_cast<size_t>(selectedIndex_) < entities.size() &&
      entities[static_cast<size_t>(selectedIndex_)].id == selectedId_) {
    return;
  }
  selectedIndex_ = -1;
  for (size_t i = 0; i < entities.size(); ++i) {
    if (entities[i].id == selectedId_) {
      selectedIndex_ = static_cast<int>(i);
      return;
    }
  }
  // Gone from a feed that has data: it left coverage. (An empty list just means a refresh is in flight.)
  if (!entities.empty() && !layer.busy()) {
    const std::string title = selectedTitle_;
    deselect();
    showToast("Lost contact with " + title);
  }
}

void App::select(int layerIndex, uint32_t index, bool announce) {
  const Layer& layer = *layers_[static_cast<size_t>(layerIndex)];
  if (index >= layer.entities().size()) return;
  const Entity& entity = layer.entities()[index];
  hasSelection_ = true;
  selectedLayer_ = static_cast<LayerId>(layerIndex);
  selectedId_ = entity.id;
  selectedTitle_ = entity.title;
  selectedIndex_ = static_cast<int>(index);
  orbit_.clear();
  orbitComputedAt_ = -1e9;
  if (announce) {
    say("Selected " + entity.title + ". " + entity.subtitle + ". " + layer.name() +
        ". Press A again to fly to it, or click the right stick to follow.");
  }
}

void App::deselect() {
  hasSelection_ = false;
  selectedIndex_ = -1;
  following_ = false;
  cardFields_.clear();
  orbit_.clear();
  say("Selection cleared");
}

void App::selectNearestToReticle() {
  const float cx = width_ * 0.5f, cy = height_ * 0.5f;
  const float reach = kSelectRadius * uiScale();
  const ScreenContact* best = nullptr;
  float bestDistance = reach * reach;
  for (const ScreenContact& c : contacts_) {
    const float dx = c.sx - cx, dy = c.sy - cy;
    const float d = dx * dx + dy * dy;
    if (d < bestDistance) {
      bestDistance = d;
      best = &c;
    }
  }
  if (!best) {
    say("Nothing under the reticle. Use the bumpers to step through what is on screen.");
    return;
  }
  const bool same = hasSelection_ && static_cast<int>(selectedLayer_) == best->layer &&
                    selectedIndex_ == static_cast<int>(best->index);
  if (same) flyToSelected();
  else select(best->layer, best->index, true);
}

void App::cycleContact(int direction) {
  if (contacts_.empty()) {
    say("Nothing on screen to select");
    return;
  }
  const float cx = width_ * 0.5f, cy = height_ * 0.5f;
  std::vector<const ScreenContact*> order;
  order.reserve(contacts_.size());
  for (const ScreenContact& c : contacts_) order.push_back(&c);
  const auto distance = [cx, cy](const ScreenContact* c) {
    const float dx = c->sx - cx, dy = c->sy - cy;
    return dx * dx + dy * dy;
  };
  std::sort(order.begin(), order.end(), [&](const ScreenContact* a, const ScreenContact* b) {
    const float da = distance(a), db = distance(b);
    if (da != db) return da < db;
    return a->layer != b->layer ? a->layer < b->layer : a->index < b->index;  // stable order for ties
  });
  int current = -1;
  for (size_t i = 0; i < order.size(); ++i) {
    if (hasSelection_ && order[i]->layer == static_cast<int>(selectedLayer_) &&
        static_cast<int>(order[i]->index) == selectedIndex_) {
      current = static_cast<int>(i);
      break;
    }
  }
  const int count = static_cast<int>(order.size());
  const int next = current < 0 ? 0 : (current + direction + count) % count;
  select(order[static_cast<size_t>(next)]->layer, order[static_cast<size_t>(next)]->index, true);
}

void App::flyToSelected() {
  const Entity* entity = selected();
  if (!entity) return;
  const LatLon at = ecefToGeodetic(entity->ecef);
  CameraPose pose = camera_.pose();
  pose.lat = at.lat;
  pose.lon = at.lon;
  // Close enough to see the surroundings; satellites are framed from above their altitude.
  pose.range = clampValue(at.height * 3.0 + 25000.0, 25000.0, 2.5e7);
  pose.tilt = pose.range < 1.0e6 ? 35.0 * kDegToRad : 0.0;
  camera_.flyTo(pose, settings_.reduceMotion);
  showToast("Flying to " + entity->title);
}

void App::setSearchQuery(const std::string& query) {
  searchQuery_ = trimCopy(query);
  searchResults_ = gazetteer_.search(searchQuery_, 20);
  if (searchQuery_.empty()) return;
  if (searchResults_.empty()) say("No places match " + searchQuery_);
  else say(std::to_string(searchResults_.size()) + (searchResults_.size() == 1 ? " place found" : " places found"));
}

// ---- Frame building ----------------------------------------------------------------

void App::emitStars(const ViewState& view, FrameScene* scene) {
  // Stars sit in inertial space: turn them against the Earth's rotation.
  const double gmst = greenwichSiderealTime(nowMs_);
  const double c = std::cos(gmst), s = std::sin(gmst);
  const UvRect uv = atlas_.icon(Icon::Glow);
  const double distance = view.zFar * 0.5;
  const float scale = uiScale();
  for (size_t i = 0; i < stars_.size(); ++i) {
    const Vec3d& d = stars_[i];
    const Vec3d dir{d.x * c + d.y * s, -d.x * s + d.y * c, d.z};
    if (dot(dir, view.forward) < 0.2) continue;
    if (rayEllipsoid(view.eye, dir, nullptr)) continue;  // behind the Earth
    Sprite sprite;
    sprite.posRelEye = Vec3f(dir * distance);
    sprite.sizePx = starSizes_[i] * scale;
    sprite.u0 = uv.u0; sprite.v0 = uv.v0; sprite.u1 = uv.u1; sprite.v1 = uv.v1;
    sprite.color = Color(255, 255, 255, 200);
    scene->sprites.push_back(sprite);
  }
}

void App::emitEntities(const ViewState& view, FrameScene* scene) {
  contacts_.clear();
  const CameraPose& pose = camera_.pose();
  const float scale = uiScale();
  // Symbols shrink a little as the view pulls back to the whole globe.
  const double pullback = smoothstep((std::log10(pose.range) - 5.8) / (7.3 - 5.8));
  const float distanceFactor = static_cast<float>(lerp(1.0, 0.6, pullback));
  const float margin = 40.0f * scale;
  const size_t maxSprites = static_cast<size_t>(services_.profile.maxSprites);

  for (size_t li = 0; li < layers_.size(); ++li) {
    const Layer& layer = *layers_[li];
    if (!layer.enabled()) continue;
    if (layer.maxCameraRange() > 0 && pose.range > layer.maxCameraRange()) continue;
    const std::vector<Entity>& entities = layer.entities();
    for (size_t i = 0; i < entities.size(); ++i) {
      const Entity& e = entities[i];
      if (e.ecef.x == 0.0 && e.ecef.y == 0.0 && e.ecef.z == 0.0) continue;
      // Minor sites appear only once the view is close enough to tell them apart.
      if (e.size < 0.75f && layer.maxCameraRange() > 0 && pose.range > layer.maxCameraRange() * 0.3) continue;
      if (isOccludedByEarth(view.eye, e.ecef)) continue;
      float sx, sy;
      if (!view.project(e.ecef, &sx, &sy)) continue;
      if (sx < -margin || sy < -margin || sx > width_ + margin || sy > height_ + margin) continue;
      if (scene->sprites.size() >= maxSprites) break;

      Sprite sprite;
      sprite.posRelEye = Vec3f(e.ecef - view.eye);
      sprite.sizePx = layer.baseSymbolSize() * e.size * distanceFactor * scale;
      const UvRect uv = atlas_.icon(e.icon);
      sprite.u0 = uv.u0; sprite.v0 = uv.v0; sprite.u1 = uv.u1; sprite.v1 = uv.v1;
      sprite.color = e.color;
      if (!std::isnan(e.headingDeg)) {
        // Point the symbol where the aircraft is going on screen, whatever the camera is doing.
        const LatLon at = ecefToGeodetic(e.ecef);
        const LatLon ahead = destinationPoint(at.lat, at.lon, e.headingDeg * kDegToRad, 2000.0);
        float ax, ay;
        if (view.project(geodeticToEcef(ahead.lat, ahead.lon, at.height), &ax, &ay)) {
          sprite.rotation = std::atan2(ax - sx, -(ay - sy));
        }
      }
      scene->sprites.push_back(sprite);
      if (sx >= 0 && sy >= 0 && sx <= width_ && sy <= height_) {
        contacts_.push_back({static_cast<int>(li), static_cast<uint32_t>(i), sx, sy});
      }
    }
  }
}

void App::emitSelection(const ViewState& view, FrameScene* scene) {
  const Entity* entity = selected();
  if (!entity) return;
  const float scale = uiScale();
  const Theme t = theme();

  const auto addStrip = [&](const std::vector<Vec3d>& points, Color color, float width) {
    if (points.size() < 2) return;
    LineStrip strip;
    strip.first = static_cast<uint32_t>(scene->lineVertices.size());
    strip.count = static_cast<uint32_t>(points.size());
    strip.widthPx = width * scale;
    for (const Vec3d& p : points) scene->lineVertices.push_back({Vec3f(p - view.eye), color});
    scene->lineStrips.push_back(strip);
  };

  if (selectedLayer_ == LayerId::Satellites) addStrip(orbit_, t.accent.withAlpha(170), 2.5f);
  // A plumb line shows where something in the air or in orbit is over the ground.
  const LatLon at = ecefToGeodetic(entity->ecef);
  if (at.height > 200.0) addStrip({entity->ecef, geodeticToEcef(at.lat, at.lon, 0.0)}, t.accent.withAlpha(150), 2.0f);

  if (isOccludedByEarth(view.eye, entity->ecef)) return;
  const Layer& layer = *layers_[static_cast<size_t>(selectedLayer_)];
  Sprite ring;
  ring.posRelEye = Vec3f(entity->ecef - view.eye);
  const double pulse = settings_.reduceMotion ? 0.0 : 0.08 * std::sin(appSeconds_ * 4.0);
  ring.sizePx = static_cast<float>(std::max(48.0, layer.baseSymbolSize() * entity->size * 2.1) * (1.0 + pulse)) * scale;
  const UvRect uv = atlas_.icon(Icon::Ring);
  ring.u0 = uv.u0; ring.v0 = uv.v0; ring.u1 = uv.u1; ring.v1 = uv.v1;
  ring.color = t.accent;
  scene->sprites.push_back(ring);
}

void App::buildFrame(FrameScene* scene) {
  scene->clear();
  scene->width = width_;
  scene->height = height_;
  scene->atlas = atlasTexture_;
  scene->style = settings_.style;
  scene->styleTime = settings_.reduceMotion ? 0.0f : static_cast<float>(std::fmod(appSeconds_, 3600.0));

  const ViewState view = camera_.viewState(width_, height_);
  view.viewProj.toFloats(scene->viewProj);
  scene->camRight = Vec3f(Vec3d{view.view.m[0][0], view.view.m[0][1], view.view.m[0][2]});
  scene->camUp = Vec3f(Vec3d{view.view.m[1][0], view.view.m[1][1], view.view.m[1][2]});
  scene->camForward = Vec3f(view.forward);
  scene->tanHalfFovY = static_cast<float>(std::tan(view.fovY * 0.5));
  scene->aspect = static_cast<float>(view.aspect);
  scene->eyeEcef = Vec3f(view.eye);

  emitStars(view, scene);
  globe_->update(view, appSeconds_, scene);
  emitEntities(view, scene);
  emitSelection(view, scene);

  DrawList dl;
  dl.begin(scene, &atlas_, uiScale());
  const Theme t = theme();
  if (screen_ == Screen::Globe) {
    if (settings_.showLabels) drawLabels(dl, view);
    hintsWidth_ = settings_.showHints ? drawHints(dl) : 0.0f;
    drawHud(dl, view);
    if (hasSelection_) drawCard(dl);
  } else {
    const float vw = static_cast<float>(width_) / uiScale();
    dl.rect(0, 0, vw, 1080.0f, t.scrim);
    const float safeX = vw * settings_.safeArea, safeY = 1080.0f * settings_.safeArea;
    menuState_.draw(dl, menu_, t, safeX, safeY, 1080.0f - safeY, settings_.reduceMotion);
  }

  // Toasts sit above everything, in both modes.
  if (!toastText_.empty()) {
    const float vw = static_cast<float>(width_) / uiScale();
    const std::vector<std::string> lines = dl.wrap(FontFace::Body, toastText_, vw * 0.7f, 3);
    float textWidth = 0;
    for (const std::string& line : lines) textWidth = std::max(textWidth, dl.textWidth(FontFace::Body, line));
    const float lineHeight = dl.lineHeight(FontFace::Body);
    const float w = textWidth + 56.0f, h = lineHeight * static_cast<float>(lines.size()) + 28.0f;
    const float x = (vw - w) * 0.5f, y = 1080.0f * (1.0f - settings_.safeArea) - h - 170.0f;
    dl.rect(x, y, w, h, t.panel);
    dl.frame(x, y, w, h, 2.0f, t.accent);
    float ty = y + 14.0f;
    for (const std::string& line : lines) {
      dl.text(FontFace::Body, vw * 0.5f, ty, line, t.text, TextAlign::Center);
      ty += lineHeight;
    }
  }
}

}  // namespace omni
